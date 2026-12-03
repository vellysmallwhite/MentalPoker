use ed25519_dalek::{Signer, SigningKey};
use mpv2_crypto::{Command, CommandType, command_hash, command_sign_bytes};
use serde::{Deserialize, Serialize};
use std::env;
use std::fs;
use std::process::ExitCode;

#[derive(Deserialize)]
struct VectorFile {
    commands: Vec<CommandInput>,
}

#[derive(Deserialize)]
struct CommandInput {
    name: String,
    seed: String,
    protocol_version: u16,
    chain_id: String,
    epoch_id: String,
    hand_id: String,
    signer_id: String,
    signer_sequence: String,
    expires_at_height: String,
    command_type: u16,
    payload: String,
}

#[derive(Serialize)]
struct OutputFile {
    card_layout: String,
    commands: Vec<CommandOutput>,
}

#[derive(Serialize)]
struct CommandOutput {
    name: String,
    public_key: String,
    unsigned: String,
    sign_bytes: String,
    signature: String,
    signed: String,
    command_hash: String,
}

fn fixed<const N: usize>(value: &str) -> Result<[u8; N], String> {
    let decoded = hex::decode(value).map_err(|error| error.to_string())?;
    decoded
        .try_into()
        .map_err(|bytes: Vec<u8>| format!("expected {N} bytes, got {}", bytes.len()))
}

fn run(path: &str) -> Result<OutputFile, String> {
    let source = fs::read_to_string(path).map_err(|error| error.to_string())?;
    let vectors: VectorFile = serde_json::from_str(&source).map_err(|error| error.to_string())?;
    let mut outputs = Vec::with_capacity(vectors.commands.len());
    for input in vectors.commands {
        let seed = fixed::<32>(&input.seed)?;
        let signing_key = SigningKey::from_bytes(&seed);
        let mut command = Command {
            protocol_version: input.protocol_version,
            chain_id: fixed(&input.chain_id)?,
            epoch_id: input
                .epoch_id
                .parse::<u64>()
                .map_err(|error| error.to_string())?,
            hand_id: input
                .hand_id
                .parse::<u64>()
                .map_err(|error| error.to_string())?,
            signer_id: fixed(&input.signer_id)?,
            signer_sequence: input
                .signer_sequence
                .parse::<u64>()
                .map_err(|error| error.to_string())?,
            expires_at_height: input
                .expires_at_height
                .parse::<u64>()
                .map_err(|error| error.to_string())?,
            command_type: CommandType::try_from(input.command_type)
                .map_err(|error| format!("protocol error {error:?}"))?,
            payload: hex::decode(input.payload).map_err(|error| error.to_string())?,
            signature: [0; 64],
        };
        let unsigned = command
            .encode_unsigned()
            .map_err(|error| format!("protocol error {error:?}"))?;
        let sign_bytes =
            command_sign_bytes(&command).map_err(|error| format!("protocol error {error:?}"))?;
        let signature = signing_key.sign(&sign_bytes);
        command.signature = signature.to_bytes();
        let signed = command
            .encode_signed()
            .map_err(|error| format!("protocol error {error:?}"))?;
        let hash = command_hash(&command).map_err(|error| format!("protocol error {error:?}"))?;
        outputs.push(CommandOutput {
            name: input.name,
            public_key: hex::encode(signing_key.verifying_key().as_bytes()),
            unsigned: hex::encode(unsigned),
            sign_bytes: hex::encode(sign_bytes),
            signature: hex::encode(signature.to_bytes()),
            signed: hex::encode(signed),
            command_hash: hex::encode(hash),
        });
    }
    Ok(OutputFile {
        card_layout: hex::encode(mpv2_crypto::card_layout::canonical_card_layout()),
        commands: outputs,
    })
}

fn main() -> ExitCode {
    let Some(path) = env::args().nth(1) else {
        eprintln!("usage: mpv2-vector-rust <vectors.json>");
        return ExitCode::FAILURE;
    };
    match run(&path)
        .and_then(|output| serde_json::to_string(&output).map_err(|error| error.to_string()))
    {
        Ok(json) => {
            println!("{json}");
            ExitCode::SUCCESS
        }
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}
