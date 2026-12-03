use sha2::{Digest, Sha256};

pub const PROTOCOL_VERSION: u16 = 2;
pub const MAX_FRAME_BYTES: usize = 256 * 1024;
pub const MAX_COMMAND_PAYLOAD_BYTES: usize = 128 * 1024;
pub const MAX_CIPHERTEXT_BYTES: usize = 192 * 1024;
pub const X25519_ENCAPSULATED_KEY_BYTES: usize = 32;

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
#[repr(u16)]
pub enum ProtocolError {
    InvalidVersion = 0x0101,
    UnknownCommandType = 0x0102,
    UnknownPrivateContentType = 0x0103,
    UnknownHpkeSuite = 0x0104,
    Truncated = 0x0105,
    InvalidLength = 0x0106,
    ResourceLimit = 0x0107,
    TrailingBytes = 0x0108,
    NonCanonical = 0x0109,
    InvalidEpochConfig = 0x010a,
    DuplicateValidator = 0x010b,
    DuplicateSeat = 0x010c,
    InvalidHandBinding = 0x010d,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
#[repr(u16)]
pub enum CommandType {
    EpochProposal = 0x0101,
    EpochApproval = 0x0102,
    EpochCancel = 0x0103,
    DkgStart = 0x0201,
    DkgCommitment = 0x0202,
    DkgComplaint = 0x0203,
    DkgJustification = 0x0204,
    DkgFinalize = 0x0205,
    DkgAbort = 0x0206,
    StartHand = 0x0301,
    Shuffle = 0x0401,
    ShuffleSkip = 0x0402,
    FinalizeDeck = 0x0403,
    Deal = 0x0501,
    PrivateDealReady = 0x0502,
    PlayerAction = 0x0601,
    TimeoutAction = 0x0701,
    RevealPublic = 0x0801,
    PublicDecryptShare = 0x0802,
    ShowdownReveal = 0x0901,
    Muck = 0x0902,
    Settlement = 0x0a01,
    AbortHand = 0x0a02,
}

impl TryFrom<u16> for CommandType {
    type Error = ProtocolError;

    fn try_from(value: u16) -> Result<Self, Self::Error> {
        Ok(match value {
            0x0101 => Self::EpochProposal,
            0x0102 => Self::EpochApproval,
            0x0103 => Self::EpochCancel,
            0x0201 => Self::DkgStart,
            0x0202 => Self::DkgCommitment,
            0x0203 => Self::DkgComplaint,
            0x0204 => Self::DkgJustification,
            0x0205 => Self::DkgFinalize,
            0x0206 => Self::DkgAbort,
            0x0301 => Self::StartHand,
            0x0401 => Self::Shuffle,
            0x0402 => Self::ShuffleSkip,
            0x0403 => Self::FinalizeDeck,
            0x0501 => Self::Deal,
            0x0502 => Self::PrivateDealReady,
            0x0601 => Self::PlayerAction,
            0x0701 => Self::TimeoutAction,
            0x0801 => Self::RevealPublic,
            0x0802 => Self::PublicDecryptShare,
            0x0901 => Self::ShowdownReveal,
            0x0902 => Self::Muck,
            0x0a01 => Self::Settlement,
            0x0a02 => Self::AbortHand,
            _ => return Err(ProtocolError::UnknownCommandType),
        })
    }
}

impl CommandType {
    pub fn is_epoch_level(self) -> bool {
        let value = self as u16;
        (0x0101..=0x0103).contains(&value) || (0x0201..=0x0206).contains(&value)
    }
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Command {
    pub protocol_version: u16,
    pub chain_id: [u8; 32],
    pub epoch_id: u64,
    pub hand_id: u64,
    pub signer_id: [u8; 32],
    pub signer_sequence: u64,
    pub expires_at_height: u64,
    pub command_type: CommandType,
    pub payload: Vec<u8>,
    pub signature: [u8; 64],
}

impl Command {
    fn validate(&self) -> Result<(), ProtocolError> {
        if self.protocol_version != PROTOCOL_VERSION {
            return Err(ProtocolError::InvalidVersion);
        }
        if self.expires_at_height == 0 {
            return Err(ProtocolError::NonCanonical);
        }
        if (self.command_type.is_epoch_level() && self.hand_id != 0)
            || (!self.command_type.is_epoch_level() && self.hand_id == 0)
        {
            return Err(ProtocolError::InvalidHandBinding);
        }
        if self.payload.len() > MAX_COMMAND_PAYLOAD_BYTES {
            return Err(ProtocolError::ResourceLimit);
        }
        Ok(())
    }

    pub fn encode_unsigned(&self) -> Result<Vec<u8>, ProtocolError> {
        self.validate()?;
        let mut encoder = Encoder::new();
        encoder.u16(self.protocol_version)?;
        encoder.fixed(&self.chain_id)?;
        encoder.u64(self.epoch_id)?;
        encoder.u64(self.hand_id)?;
        encoder.fixed(&self.signer_id)?;
        encoder.u64(self.signer_sequence)?;
        encoder.u64(self.expires_at_height)?;
        encoder.u16(self.command_type as u16)?;
        encoder.variable(&self.payload, MAX_COMMAND_PAYLOAD_BYTES)?;
        Ok(encoder.finish())
    }

    pub fn encode_signed(&self) -> Result<Vec<u8>, ProtocolError> {
        let mut result = self.encode_unsigned()?;
        append_checked(&mut result, &self.signature)?;
        Ok(result)
    }

    pub fn decode_signed(bytes: &[u8]) -> Result<Self, ProtocolError> {
        if bytes.len() > MAX_FRAME_BYTES {
            return Err(ProtocolError::ResourceLimit);
        }
        let mut reader = Reader::new(bytes);
        let protocol_version = reader.u16()?;
        if protocol_version != PROTOCOL_VERSION {
            return Err(ProtocolError::InvalidVersion);
        }
        let chain_id = reader.fixed()?;
        let epoch_id = reader.u64()?;
        let hand_id = reader.u64()?;
        let signer_id = reader.fixed()?;
        let signer_sequence = reader.u64()?;
        let expires_at_height = reader.u64()?;
        if expires_at_height == 0 {
            return Err(ProtocolError::NonCanonical);
        }
        let command_type = CommandType::try_from(reader.u16()?)?;
        if (command_type.is_epoch_level() && hand_id != 0)
            || (!command_type.is_epoch_level() && hand_id == 0)
        {
            return Err(ProtocolError::InvalidHandBinding);
        }
        let payload = reader.variable(MAX_COMMAND_PAYLOAD_BYTES)?;
        let signature = reader.fixed()?;
        reader.end()?;
        Ok(Self {
            protocol_version,
            chain_id,
            epoch_id,
            hand_id,
            signer_id,
            signer_sequence,
            expires_at_height,
            command_type,
            payload,
            signature,
        })
    }
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
#[repr(u16)]
pub enum PrivateContentType {
    DkgShare = 1,
    DecryptShare = 2,
}

impl TryFrom<u16> for PrivateContentType {
    type Error = ProtocolError;
    fn try_from(value: u16) -> Result<Self, Self::Error> {
        match value {
            1 => Ok(Self::DkgShare),
            2 => Ok(Self::DecryptShare),
            _ => Err(ProtocolError::UnknownPrivateContentType),
        }
    }
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
#[repr(u16)]
pub enum HpkeSuiteId {
    X25519HkdfSha256ChaCha20Poly1305 = 1,
}

impl TryFrom<u16> for HpkeSuiteId {
    type Error = ProtocolError;
    fn try_from(value: u16) -> Result<Self, Self::Error> {
        match value {
            1 => Ok(Self::X25519HkdfSha256ChaCha20Poly1305),
            _ => Err(ProtocolError::UnknownHpkeSuite),
        }
    }
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct PrivateEnvelope {
    pub protocol_version: u16,
    pub chain_id: [u8; 32],
    pub epoch_id: u64,
    pub hand_id: u64,
    pub sender_id: [u8; 32],
    pub recipient_id: [u8; 32],
    pub sender_sequence: u64,
    pub related_command_hash: [u8; 32],
    pub content_type: PrivateContentType,
    pub hpke_suite: HpkeSuiteId,
    pub encapsulated_key: Vec<u8>,
    pub ciphertext: Vec<u8>,
    pub sender_signature: [u8; 64],
}

impl PrivateEnvelope {
    fn validate(&self) -> Result<(), ProtocolError> {
        if self.protocol_version != PROTOCOL_VERSION {
            return Err(ProtocolError::InvalidVersion);
        }
        let dkg = self.content_type == PrivateContentType::DkgShare;
        if (dkg && self.hand_id != 0) || (!dkg && self.hand_id == 0) {
            return Err(ProtocolError::InvalidHandBinding);
        }
        if self.encapsulated_key.len() != X25519_ENCAPSULATED_KEY_BYTES {
            return Err(ProtocolError::InvalidLength);
        }
        if self.ciphertext.len() > MAX_CIPHERTEXT_BYTES {
            return Err(ProtocolError::ResourceLimit);
        }
        Ok(())
    }

    pub fn encode_unsigned(&self) -> Result<Vec<u8>, ProtocolError> {
        self.validate()?;
        let mut encoder = Encoder::new();
        encoder.u16(self.protocol_version)?;
        encoder.fixed(&self.chain_id)?;
        encoder.u64(self.epoch_id)?;
        encoder.u64(self.hand_id)?;
        encoder.fixed(&self.sender_id)?;
        encoder.fixed(&self.recipient_id)?;
        encoder.u64(self.sender_sequence)?;
        encoder.fixed(&self.related_command_hash)?;
        encoder.u16(self.content_type as u16)?;
        encoder.u16(self.hpke_suite as u16)?;
        encoder.variable(&self.encapsulated_key, 64)?;
        encoder.variable(&self.ciphertext, MAX_CIPHERTEXT_BYTES)?;
        Ok(encoder.finish())
    }

    pub fn encode_signed(&self) -> Result<Vec<u8>, ProtocolError> {
        let mut result = self.encode_unsigned()?;
        append_checked(&mut result, &self.sender_signature)?;
        Ok(result)
    }

    pub fn decode_signed(bytes: &[u8]) -> Result<Self, ProtocolError> {
        if bytes.len() > MAX_FRAME_BYTES {
            return Err(ProtocolError::ResourceLimit);
        }
        let mut reader = Reader::new(bytes);
        let protocol_version = reader.u16()?;
        if protocol_version != PROTOCOL_VERSION {
            return Err(ProtocolError::InvalidVersion);
        }
        let chain_id = reader.fixed()?;
        let epoch_id = reader.u64()?;
        let hand_id = reader.u64()?;
        let sender_id = reader.fixed()?;
        let recipient_id = reader.fixed()?;
        let sender_sequence = reader.u64()?;
        let related_command_hash = reader.fixed()?;
        let content_type = PrivateContentType::try_from(reader.u16()?)?;
        let hpke_suite = HpkeSuiteId::try_from(reader.u16()?)?;
        let encapsulated_key = reader.variable(64)?;
        if encapsulated_key.len() != X25519_ENCAPSULATED_KEY_BYTES {
            return Err(ProtocolError::InvalidLength);
        }
        let ciphertext = reader.variable(MAX_CIPHERTEXT_BYTES)?;
        let sender_signature = reader.fixed()?;
        reader.end()?;
        let result = Self {
            protocol_version,
            chain_id,
            epoch_id,
            hand_id,
            sender_id,
            recipient_id,
            sender_sequence,
            related_command_hash,
            content_type,
            hpke_suite,
            encapsulated_key,
            ciphertext,
            sender_signature,
        };
        result.validate()?;
        Ok(result)
    }
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct ValidatorConfig {
    pub validator_id: [u8; 32],
    pub seat_id: u8,
    pub voting_power: u64,
    pub comet_public_key: [u8; 32],
    pub application_public_key: [u8; 32],
    pub transport_public_key: [u8; 32],
    pub hpke_public_key: [u8; 32],
    pub shamir_index: u16,
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct EpochConfig {
    pub epoch_id: u64,
    pub validators: Vec<ValidatorConfig>,
    pub validator_count: u8,
    pub max_byzantine: u8,
    pub quorum: u8,
    pub crypto_suite_id: u16,
    pub dkg_transcript_root: [u8; 32],
    pub joint_public_key: [u8; 33],
    pub verification_shares: Vec<[u8; 33]>,
    pub validator_set_hash: [u8; 32],
    pub activation_height: u64,
}

fn encode_validator(
    encoder: &mut Encoder,
    validator: &ValidatorConfig,
) -> Result<(), ProtocolError> {
    encoder.fixed(&validator.validator_id)?;
    encoder.u8(validator.seat_id)?;
    encoder.u64(validator.voting_power)?;
    encoder.fixed(&validator.comet_public_key)?;
    encoder.fixed(&validator.application_public_key)?;
    encoder.fixed(&validator.transport_public_key)?;
    encoder.fixed(&validator.hpke_public_key)?;
    encoder.u16(validator.shamir_index)
}

fn decode_validator(reader: &mut Reader<'_>) -> Result<ValidatorConfig, ProtocolError> {
    Ok(ValidatorConfig {
        validator_id: reader.fixed()?,
        seat_id: reader.u8()?,
        voting_power: reader.u64()?,
        comet_public_key: reader.fixed()?,
        application_public_key: reader.fixed()?,
        transport_public_key: reader.fixed()?,
        hpke_public_key: reader.fixed()?,
        shamir_index: reader.u16()?,
    })
}

impl EpochConfig {
    pub fn encode_validator_set(validators: &[ValidatorConfig]) -> Result<Vec<u8>, ProtocolError> {
        if !(4..=10).contains(&validators.len()) {
            return Err(ProtocolError::InvalidEpochConfig);
        }
        let mut encoder = Encoder::new();
        encoder.u32(validators.len() as u32)?;
        for validator in validators {
            encode_validator(&mut encoder, validator)?;
        }
        Ok(encoder.finish())
    }

    pub fn compute_validator_set_hash(
        validators: &[ValidatorConfig],
    ) -> Result<[u8; 32], ProtocolError> {
        let bytes = Self::encode_validator_set(validators)?;
        let mut hasher = Sha256::new();
        hasher.update(b"MPV2/EPOCH");
        hasher.update(bytes);
        Ok(hasher.finalize().into())
    }

    pub fn validate(&self) -> Result<(), ProtocolError> {
        let count = self.validators.len();
        if !(4..=10).contains(&count)
            || self.validator_count as usize != count
            || self.verification_shares.len() != count
            || self.epoch_id == 0
            || self.activation_height == 0
            || self.crypto_suite_id != 1
            || self.max_byzantine as usize != (count - 1) / 3
            || self.quorum as usize != (2 * count) / 3 + 1
        {
            return Err(ProtocolError::InvalidEpochConfig);
        }
        for (index, validator) in self.validators.iter().enumerate() {
            for prior in &self.validators[..index] {
                if prior.validator_id == validator.validator_id {
                    return Err(ProtocolError::DuplicateValidator);
                }
                if prior.seat_id == validator.seat_id {
                    return Err(ProtocolError::DuplicateSeat);
                }
                if prior.shamir_index == validator.shamir_index {
                    return Err(ProtocolError::NonCanonical);
                }
            }
            if validator.seat_id as usize != index
                || validator.voting_power != 1
                || validator.shamir_index == 0
            {
                return Err(ProtocolError::NonCanonical);
            }
        }
        if Self::compute_validator_set_hash(&self.validators)? != self.validator_set_hash {
            return Err(ProtocolError::InvalidEpochConfig);
        }
        Ok(())
    }

    pub fn encode(&self) -> Result<Vec<u8>, ProtocolError> {
        self.validate()?;
        let mut encoder = Encoder::new();
        encoder.u64(self.epoch_id)?;
        encoder.u32(self.validators.len() as u32)?;
        for validator in &self.validators {
            encode_validator(&mut encoder, validator)?;
        }
        encoder.u8(self.validator_count)?;
        encoder.u8(self.max_byzantine)?;
        encoder.u8(self.quorum)?;
        encoder.u16(self.crypto_suite_id)?;
        encoder.fixed(&self.dkg_transcript_root)?;
        encoder.fixed(&self.joint_public_key)?;
        encoder.u32(self.verification_shares.len() as u32)?;
        for share in &self.verification_shares {
            encoder.fixed(share)?;
        }
        encoder.fixed(&self.validator_set_hash)?;
        encoder.u64(self.activation_height)?;
        Ok(encoder.finish())
    }

    pub fn decode(bytes: &[u8]) -> Result<Self, ProtocolError> {
        if bytes.len() > MAX_FRAME_BYTES {
            return Err(ProtocolError::ResourceLimit);
        }
        let mut reader = Reader::new(bytes);
        let epoch_id = reader.u64()?;
        let validator_count = reader.u32()? as usize;
        if !(4..=10).contains(&validator_count) {
            return Err(ProtocolError::InvalidEpochConfig);
        }
        let mut validators = Vec::new();
        validators
            .try_reserve(validator_count)
            .map_err(|_| ProtocolError::ResourceLimit)?;
        for _ in 0..validator_count {
            validators.push(decode_validator(&mut reader)?);
        }
        let declared_count = reader.u8()?;
        let max_byzantine = reader.u8()?;
        let quorum = reader.u8()?;
        let crypto_suite_id = reader.u16()?;
        let dkg_transcript_root = reader.fixed()?;
        let joint_public_key = reader.fixed()?;
        let share_count = reader.u32()? as usize;
        if share_count != validator_count {
            return Err(ProtocolError::InvalidEpochConfig);
        }
        let mut verification_shares = Vec::new();
        verification_shares
            .try_reserve(share_count)
            .map_err(|_| ProtocolError::ResourceLimit)?;
        for _ in 0..share_count {
            verification_shares.push(reader.fixed()?);
        }
        let validator_set_hash = reader.fixed()?;
        let activation_height = reader.u64()?;
        reader.end()?;
        let result = Self {
            epoch_id,
            validators,
            validator_count: declared_count,
            max_byzantine,
            quorum,
            crypto_suite_id,
            dkg_transcript_root,
            joint_public_key,
            verification_shares,
            validator_set_hash,
            activation_height,
        };
        result.validate()?;
        Ok(result)
    }
}

struct Encoder {
    bytes: Vec<u8>,
}

impl Encoder {
    fn new() -> Self {
        Self { bytes: Vec::new() }
    }
    fn reserve(&mut self, count: usize) -> Result<(), ProtocolError> {
        if count > MAX_FRAME_BYTES.saturating_sub(self.bytes.len()) {
            return Err(ProtocolError::ResourceLimit);
        }
        self.bytes
            .try_reserve(count)
            .map_err(|_| ProtocolError::ResourceLimit)
    }
    fn u8(&mut self, value: u8) -> Result<(), ProtocolError> {
        self.reserve(1)?;
        self.bytes.push(value);
        Ok(())
    }
    fn u16(&mut self, value: u16) -> Result<(), ProtocolError> {
        self.fixed(&value.to_be_bytes())
    }
    fn u32(&mut self, value: u32) -> Result<(), ProtocolError> {
        self.fixed(&value.to_be_bytes())
    }
    fn u64(&mut self, value: u64) -> Result<(), ProtocolError> {
        self.fixed(&value.to_be_bytes())
    }
    fn fixed(&mut self, bytes: &[u8]) -> Result<(), ProtocolError> {
        self.reserve(bytes.len())?;
        self.bytes.extend_from_slice(bytes);
        Ok(())
    }
    fn variable(&mut self, bytes: &[u8], limit: usize) -> Result<(), ProtocolError> {
        if bytes.len() > limit || bytes.len() > u32::MAX as usize {
            return Err(ProtocolError::ResourceLimit);
        }
        self.u32(bytes.len() as u32)?;
        self.fixed(bytes)
    }
    fn finish(self) -> Vec<u8> {
        self.bytes
    }
}

fn append_checked(target: &mut Vec<u8>, bytes: &[u8]) -> Result<(), ProtocolError> {
    if bytes.len() > MAX_FRAME_BYTES.saturating_sub(target.len()) {
        return Err(ProtocolError::ResourceLimit);
    }
    target
        .try_reserve(bytes.len())
        .map_err(|_| ProtocolError::ResourceLimit)?;
    target.extend_from_slice(bytes);
    Ok(())
}

struct Reader<'a> {
    bytes: &'a [u8],
    offset: usize,
}

impl<'a> Reader<'a> {
    fn new(bytes: &'a [u8]) -> Self {
        Self { bytes, offset: 0 }
    }
    fn take(&mut self, size: usize) -> Result<&'a [u8], ProtocolError> {
        if size > self.bytes.len().saturating_sub(self.offset) {
            return Err(ProtocolError::Truncated);
        }
        let result = &self.bytes[self.offset..self.offset + size];
        self.offset += size;
        Ok(result)
    }
    fn u8(&mut self) -> Result<u8, ProtocolError> {
        Ok(self.take(1)?[0])
    }
    fn u16(&mut self) -> Result<u16, ProtocolError> {
        Ok(u16::from_be_bytes(self.fixed()?))
    }
    fn u32(&mut self) -> Result<u32, ProtocolError> {
        Ok(u32::from_be_bytes(self.fixed()?))
    }
    fn u64(&mut self) -> Result<u64, ProtocolError> {
        Ok(u64::from_be_bytes(self.fixed()?))
    }
    fn fixed<const N: usize>(&mut self) -> Result<[u8; N], ProtocolError> {
        self.take(N)?
            .try_into()
            .map_err(|_| ProtocolError::Truncated)
    }
    fn variable(&mut self, limit: usize) -> Result<Vec<u8>, ProtocolError> {
        let length = self.u32()? as usize;
        if length > limit {
            return Err(ProtocolError::ResourceLimit);
        }
        let bytes = self.take(length)?;
        let mut result = Vec::new();
        result
            .try_reserve(length)
            .map_err(|_| ProtocolError::ResourceLimit)?;
        result.extend_from_slice(bytes);
        Ok(result)
    }
    fn end(&self) -> Result<(), ProtocolError> {
        if self.offset == self.bytes.len() {
            Ok(())
        } else {
            Err(ProtocolError::TrailingBytes)
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn command() -> Command {
        Command {
            protocol_version: 2,
            chain_id: [1; 32],
            epoch_id: 2,
            hand_id: 3,
            signer_id: [4; 32],
            signer_sequence: 1,
            expires_at_height: 9,
            command_type: CommandType::PlayerAction,
            payload: vec![5, 6],
            signature: [7; 64],
        }
    }

    #[test]
    fn command_round_trip_and_strict_tail() {
        let value = command();
        let bytes = value.encode_signed().unwrap();
        assert_eq!(Command::decode_signed(&bytes).unwrap(), value);
        let mut trailing = bytes;
        trailing.push(0);
        assert_eq!(
            Command::decode_signed(&trailing),
            Err(ProtocolError::TrailingBytes)
        );
    }

    #[test]
    fn envelope_round_trip() {
        let value = PrivateEnvelope {
            protocol_version: 2,
            chain_id: [1; 32],
            epoch_id: 2,
            hand_id: 3,
            sender_id: [4; 32],
            recipient_id: [5; 32],
            sender_sequence: 1,
            related_command_hash: [6; 32],
            content_type: PrivateContentType::DecryptShare,
            hpke_suite: HpkeSuiteId::X25519HkdfSha256ChaCha20Poly1305,
            encapsulated_key: vec![7; 32],
            ciphertext: vec![8; 5],
            sender_signature: [9; 64],
        };
        let bytes = value.encode_signed().unwrap();
        assert_eq!(PrivateEnvelope::decode_signed(&bytes).unwrap(), value);
    }

    #[test]
    fn epoch_round_trip_and_threshold_validation() {
        let mut validators = Vec::new();
        for index in 0..4_u8 {
            validators.push(ValidatorConfig {
                validator_id: [0x10 + index; 32],
                seat_id: index,
                voting_power: 1,
                comet_public_key: [0x20 + index; 32],
                application_public_key: [0x30 + index; 32],
                transport_public_key: [0x40 + index; 32],
                hpke_public_key: [0x50 + index; 32],
                shamir_index: u16::from(index) + 1,
            });
        }
        let validator_set_hash = EpochConfig::compute_validator_set_hash(&validators).unwrap();
        let value = EpochConfig {
            epoch_id: 1,
            validators,
            validator_count: 4,
            max_byzantine: 1,
            quorum: 3,
            crypto_suite_id: 1,
            dkg_transcript_root: [6; 32],
            joint_public_key: [7; 33],
            verification_shares: vec![[8; 33]; 4],
            validator_set_hash,
            activation_height: 9,
        };
        let bytes = value.encode().unwrap();
        assert_eq!(EpochConfig::decode(&bytes).unwrap(), value);
        let mut wrong_threshold = value;
        wrong_threshold.quorum = 2;
        assert_eq!(
            wrong_threshold.validate(),
            Err(ProtocolError::InvalidEpochConfig)
        );
    }
}
