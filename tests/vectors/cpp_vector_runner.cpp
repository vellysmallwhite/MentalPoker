#include "protocol/v2/CanonicalEncoder.h"
#include "protocol/v2/DomainHash.h"
#include "poker/CardLayout.h"
#include "protocol/v2/Limits.h"

#include <json/json.h>
#include <sodium.h>

#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace mpv2;

int HexNibble(char value) {
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    return -1;
}

std::vector<std::uint8_t> FromHex(std::string_view value) {
    if ((value.size() % 2U) != 0U) throw std::runtime_error("odd hex length");
    std::vector<std::uint8_t> bytes;
    bytes.reserve(value.size() / 2U);
    for (std::size_t index = 0; index < value.size(); index += 2U) {
        const int high = HexNibble(value[index]);
        const int low = HexNibble(value[index + 1U]);
        if (high < 0 || low < 0) throw std::runtime_error("invalid lowercase hex");
        bytes.push_back(static_cast<std::uint8_t>((high << 4) | low));
    }
    return bytes;
}

template <typename Fixed>
Fixed FixedFromHex(std::string_view value) {
    const auto bytes = FromHex(value);
    if (bytes.size() != Fixed{}.bytes.size()) throw std::runtime_error("fixed length mismatch");
    Fixed result{};
    std::copy(bytes.begin(), bytes.end(), result.bytes.begin());
    return result;
}

std::string ToHex(std::span<const std::uint8_t> bytes) {
    constexpr char kHex[] = "0123456789abcdef";
    std::string result;
    result.reserve(bytes.size() * 2U);
    for (const auto byte : bytes) {
        result.push_back(kHex[byte >> 4U]);
        result.push_back(kHex[byte & 0x0FU]);
    }
    return result;
}

std::uint64_t ParseU64(const Json::Value& value) {
    const auto text = value.asString();
    std::size_t consumed = 0U;
    const auto parsed = std::stoull(text, &consumed, 10);
    if (consumed != text.size()) throw std::runtime_error("invalid u64 string");
    return parsed;
}

Json::Value Run(const Json::Value& root) {
    Json::Value output(Json::objectValue);
    std::vector<std::uint8_t> card_layout;
    card_layout.reserve(protocol::limits::kDeckCards * 4U);
    for (std::size_t index = 0; index < protocol::limits::kDeckCards; ++index) {
        const auto decoded = poker::DecodeCardIndex(
            protocol::CardIndex{static_cast<std::uint8_t>(index)});
        if (!decoded) throw std::runtime_error("card layout failed");
        card_layout.push_back(static_cast<std::uint8_t>(index));
        card_layout.push_back(static_cast<std::uint8_t>(decoded.value().suit));
        card_layout.push_back(decoded.value().legacy_rank);
        card_layout.push_back(decoded.value().evaluation_rank);
    }
    output["card_layout"] = ToHex(card_layout);
    output["commands"] = Json::Value(Json::arrayValue);
    for (const auto& input : root["commands"]) {
        protocol::SignedCommand command{};
        command.protocol_version = protocol::ProtocolVersion{
            static_cast<std::uint16_t>(input["protocol_version"].asUInt())};
        command.chain_id = FixedFromHex<protocol::ChainId>(input["chain_id"].asString());
        command.epoch_id = protocol::EpochId{ParseU64(input["epoch_id"])};
        command.hand_id = protocol::HandId{ParseU64(input["hand_id"])};
        command.signer_id = FixedFromHex<protocol::ValidatorId>(input["signer_id"].asString());
        command.signer_sequence = protocol::Sequence{ParseU64(input["signer_sequence"])};
        command.expires_at_height = protocol::Height{ParseU64(input["expires_at_height"])};
        command.command_type = static_cast<protocol::CommandType>(input["command_type"].asUInt());
        command.payload = FromHex(input["payload"].asString());

        const auto seed = FromHex(input["seed"].asString());
        if (seed.size() != crypto_sign_SEEDBYTES) throw std::runtime_error("seed length");
        std::array<unsigned char, crypto_sign_PUBLICKEYBYTES> public_key{};
        std::array<unsigned char, crypto_sign_SECRETKEYBYTES> secret_key{};
        if (crypto_sign_seed_keypair(public_key.data(), secret_key.data(), seed.data()) != 0) {
            throw std::runtime_error("key derivation failed");
        }
        const auto unsigned_bytes = protocol::EncodeUnsignedCommand(command);
        const auto sign_bytes = protocol::CommandSignBytes(command);
        if (!unsigned_bytes || !sign_bytes) throw std::runtime_error("command encoding failed");
        unsigned long long signature_length = 0U;
        if (crypto_sign_detached(command.signature.bytes.data(), &signature_length,
                                 sign_bytes.value().data(), sign_bytes.value().size(),
                                 secret_key.data()) != 0 ||
            signature_length != command.signature.bytes.size()) {
            sodium_memzero(secret_key.data(), secret_key.size());
            throw std::runtime_error("signature failed");
        }
        sodium_memzero(secret_key.data(), secret_key.size());
        const auto signed_bytes = protocol::EncodeSignedCommand(command);
        const auto command_hash = protocol::CommandHash(command);
        if (!signed_bytes || !command_hash) throw std::runtime_error("signed encoding failed");

        Json::Value result(Json::objectValue);
        result["name"] = input["name"];
        result["public_key"] = ToHex(public_key);
        result["unsigned"] = ToHex(unsigned_bytes.value());
        result["sign_bytes"] = ToHex(sign_bytes.value());
        result["signature"] = ToHex(command.signature.bytes);
        result["signed"] = ToHex(signed_bytes.value());
        result["command_hash"] = ToHex(command_hash.value().bytes);
        output["commands"].append(std::move(result));
    }
    return output;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: mpv2-vector-cpp <vectors.json>\n";
        return 2;
    }
    try {
        if (sodium_init() < 0) throw std::runtime_error("sodium initialization failed");
        std::ifstream source(argv[1]);
        Json::Value root;
        Json::CharReaderBuilder reader;
        std::string errors;
        if (!Json::parseFromStream(reader, source, &root, &errors)) {
            throw std::runtime_error(errors);
        }
        Json::StreamWriterBuilder writer;
        writer["indentation"] = "";
        std::cout << Json::writeString(writer, Run(root)) << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
