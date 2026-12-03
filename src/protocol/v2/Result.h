#pragma once

#include "protocol/v2/ErrorCode.h"

#include <optional>
#include <type_traits>
#include <utility>
#include <variant>

namespace mpv2::protocol {

template <typename T>
class Result {
public:
    [[nodiscard]] static Result Success(T value) noexcept(
        std::is_nothrow_move_constructible_v<T>) {
        return Result(std::move(value));
    }

    [[nodiscard]] static Result Failure(ProtocolError error) noexcept {
        return Result(error);
    }

    [[nodiscard]] bool has_value() const noexcept {
        return std::holds_alternative<T>(storage_);
    }
    [[nodiscard]] explicit operator bool() const noexcept { return has_value(); }

    // Callers must check has_value() first. These accessors deliberately do
    // not throw std::bad_variant_access across the protocol boundary.
    [[nodiscard]] T& value() & noexcept { return *std::get_if<T>(&storage_); }
    [[nodiscard]] const T& value() const& noexcept {
        return *std::get_if<T>(&storage_);
    }
    [[nodiscard]] T&& value() && noexcept {
        return std::move(*std::get_if<T>(&storage_));
    }
    [[nodiscard]] ProtocolError error() const noexcept {
        return *std::get_if<ProtocolError>(&storage_);
    }

private:
    explicit Result(T value) noexcept(std::is_nothrow_move_constructible_v<T>)
        : storage_(std::in_place_type<T>, std::move(value)) {}
    explicit Result(ProtocolError error) noexcept : storage_(error) {}

    std::variant<T, ProtocolError> storage_;
};

template <>
class Result<void> {
public:
    [[nodiscard]] static Result Success() noexcept { return Result(std::nullopt); }
    [[nodiscard]] static Result Failure(ProtocolError error) noexcept {
        return Result(error);
    }

    [[nodiscard]] bool has_value() const noexcept { return !error_.has_value(); }
    [[nodiscard]] explicit operator bool() const noexcept { return has_value(); }
    [[nodiscard]] ProtocolError error() const noexcept { return *error_; }

private:
    explicit Result(std::optional<ProtocolError> error) noexcept : error_(error) {}
    std::optional<ProtocolError> error_;
};

} // namespace mpv2::protocol
