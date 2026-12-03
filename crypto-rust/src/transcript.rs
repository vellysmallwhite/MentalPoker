use crate::encoding::{Command, PrivateEnvelope, ProtocolError};
use sha2::{Digest, Sha256};

pub const COMMAND_DOMAIN: &[u8] = b"MPV2/COMMAND";
pub const PRIVATE_ENVELOPE_DOMAIN: &[u8] = b"MPV2/PRIVATE_ENVELOPE";
pub const RECEIPT_DOMAIN: &[u8] = b"MPV2/RECEIPT";

pub fn command_sign_bytes(command: &Command) -> Result<Vec<u8>, ProtocolError> {
    let unsigned = command.encode_unsigned()?;
    let mut result = Vec::new();
    result
        .try_reserve(COMMAND_DOMAIN.len() + unsigned.len())
        .map_err(|_| ProtocolError::ResourceLimit)?;
    result.extend_from_slice(COMMAND_DOMAIN);
    result.extend_from_slice(&unsigned);
    Ok(result)
}

pub fn command_hash(command: &Command) -> Result<[u8; 32], ProtocolError> {
    let signed = command.encode_signed()?;
    let mut hasher = Sha256::new();
    hasher.update(COMMAND_DOMAIN);
    hasher.update(signed);
    Ok(hasher.finalize().into())
}

pub fn private_envelope_sign_bytes(envelope: &PrivateEnvelope) -> Result<Vec<u8>, ProtocolError> {
    let unsigned = envelope.encode_unsigned()?;
    let mut result = Vec::new();
    result
        .try_reserve(PRIVATE_ENVELOPE_DOMAIN.len() + unsigned.len())
        .map_err(|_| ProtocolError::ResourceLimit)?;
    result.extend_from_slice(PRIVATE_ENVELOPE_DOMAIN);
    result.extend_from_slice(&unsigned);
    Ok(result)
}

pub fn receipt_hash(envelope: &PrivateEnvelope) -> Result<[u8; 32], ProtocolError> {
    let signed = envelope.encode_signed()?;
    let mut hasher = Sha256::new();
    hasher.update(RECEIPT_DOMAIN);
    hasher.update(signed);
    Ok(hasher.finalize().into())
}
