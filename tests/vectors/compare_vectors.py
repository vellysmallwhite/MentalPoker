#!/usr/bin/env python3
"""Three-way MPV2 command-vector validation using only Python's stdlib."""

from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
from pathlib import Path


COMMAND_DOMAIN = b"MPV2/COMMAND"


def u16(value: int) -> bytes:
    return value.to_bytes(2, "big")


def u32(value: int) -> bytes:
    return value.to_bytes(4, "big")


def u64(value: str) -> bytes:
    parsed = int(value, 10)
    if not 0 <= parsed <= (1 << 64) - 1:
        raise ValueError(f"u64 out of range: {value}")
    return parsed.to_bytes(8, "big")


def python_result(vector: dict[str, object]) -> dict[str, str]:
    payload = bytes.fromhex(str(vector["payload"]))
    unsigned = b"".join(
        (
            u16(int(vector["protocol_version"])),
            bytes.fromhex(str(vector["chain_id"])),
            u64(str(vector["epoch_id"])),
            u64(str(vector["hand_id"])),
            bytes.fromhex(str(vector["signer_id"])),
            u64(str(vector["signer_sequence"])),
            u64(str(vector["expires_at_height"])),
            u16(int(vector["command_type"])),
            u32(len(payload)),
            payload,
        )
    )
    expected = vector["expected"]
    assert isinstance(expected, dict)
    signature = bytes.fromhex(str(expected["signature"]))
    signed = unsigned + signature
    return {
        "name": str(vector["name"]),
        "public_key": str(expected["public_key"]),
        "unsigned": unsigned.hex(),
        "sign_bytes": (COMMAND_DOMAIN + unsigned).hex(),
        "signature": signature.hex(),
        "signed": signed.hex(),
        "command_hash": hashlib.sha256(COMMAND_DOMAIN + signed).hexdigest(),
    }


def run(executable: Path, vectors: Path) -> dict[str, object]:
    process = subprocess.run(
        [str(executable), str(vectors)],
        check=True,
        capture_output=True,
        text=True,
    )
    return json.loads(process.stdout)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--vectors", type=Path, required=True)
    parser.add_argument("--cpp", type=Path, required=True)
    parser.add_argument("--rust", type=Path, required=True)
    args = parser.parse_args()

    document = json.loads(args.vectors.read_text(encoding="utf-8"))
    if document.get("schema_version") != 1:
        raise AssertionError("unknown vector schema")
    python_outputs = {item["name"]: python_result(item) for item in document["commands"]}
    expected_outputs = {
        item["name"]: {"name": item["name"], **item["expected"]}
        for item in document["commands"]
    }
    cpp_document = run(args.cpp, args.vectors)
    rust_document = run(args.rust, args.vectors)
    cpp_outputs = {item["name"]: item for item in cpp_document["commands"]}
    rust_outputs = {item["name"]: item for item in rust_document["commands"]}
    if not (python_outputs == cpp_outputs == rust_outputs == expected_outputs):
        raise AssertionError(
            json.dumps(
                {
                    "python": python_outputs,
                    "cpp": cpp_outputs,
                    "rust": rust_outputs,
                    "expected": expected_outputs,
                },
                indent=2,
                sort_keys=True,
            )
        )
    card_layout = bytearray()
    for suit in range(4):
        for legacy_rank in range(1, 14):
            index = suit * 13 + legacy_rank - 1
            evaluation_rank = 14 if legacy_rank == 1 else legacy_rank
            card_layout.extend((index, suit, legacy_rank, evaluation_rank))
    expected_layout = document["card_layout"]["expected"]
    if not (
        card_layout.hex()
        == cpp_document["card_layout"]
        == rust_document["card_layout"]
        == expected_layout
    ):
        raise AssertionError("C++/Rust/Python card layouts differ")
    print(
        f"validated {len(python_outputs)} MPV2 vectors and 52 cards "
        "across C++/Rust/Python"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
