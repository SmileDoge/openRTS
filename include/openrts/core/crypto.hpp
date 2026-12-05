#pragma once

// The small cryptographic toolkit the registration cassette needs
// (docs/cassette.md): SHA-256, HMAC-SHA-256, AES-256-CBC with PKCS#7
// padding, and random bytes. It is deliberately self-contained: the
// project has no crypto library, and a cassette must be readable on
// every platform openRTS builds on. Windows uses BCryptGenRandom for
// randomness; everything else uses /dev/urandom. The cipher itself is
// portable so a file written on one platform is read on another.
//
// The functions here are not a general-purpose security API: they exist
// to protect a cassette's integrity and to keep its channels unreadable
// without the key. They make no attempt at side-channel resistance.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace openrts::core {

using Sha256Digest = std::array<std::uint8_t, 32>;
using Aes256Key = std::array<std::uint8_t, 32>;
using Aes128Iv = std::array<std::uint8_t, 16>;

// Incremental SHA-256: a cassette's master hash covers the whole file
// before its integrity block, so hashing it must not need a second copy.
class Sha256 {
public:
    Sha256() noexcept;

    void update(std::span<const std::uint8_t> bytes) noexcept;
    void update(std::string_view text) noexcept;

    // Finishes a copy of the state; the object may be updated again.
    [[nodiscard]] Sha256Digest finish() const noexcept;

private:
    std::array<std::uint32_t, 8> state_{};
    std::array<std::uint8_t, 64> buffer_{};
    std::size_t buffered_ = 0;
    std::uint64_t length_ = 0;
};

[[nodiscard]] Sha256Digest sha256(std::span<const std::uint8_t> bytes) noexcept;
[[nodiscard]] Sha256Digest sha256(std::string_view text) noexcept;

[[nodiscard]] Sha256Digest hmac_sha256(std::span<const std::uint8_t> key,
                                       std::span<const std::uint8_t> data) noexcept;

// AES-256-CBC always pads with PKCS#7, so encryption output is a
// multiple of 16 bytes and never empty. Decryption returns nothing for
// a wrong key, a damaged ciphertext, or bad padding.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> aes256_cbc_encrypt(
    std::span<const std::uint8_t> key, std::span<const std::uint8_t> iv,
    std::span<const std::uint8_t> plaintext) noexcept;
[[nodiscard]] std::optional<std::vector<std::uint8_t>> aes256_cbc_decrypt(
    std::span<const std::uint8_t> key, std::span<const std::uint8_t> iv,
    std::span<const std::uint8_t> ciphertext) noexcept;

// Fills out with random bytes; false when the platform source failed.
[[nodiscard]] bool random_bytes(std::span<std::uint8_t> out) noexcept;

// Compares without an early exit, for MACs and key fingerprints.
[[nodiscard]] bool equal_constant_time(std::span<const std::uint8_t> a,
                                       std::span<const std::uint8_t> b) noexcept;

} // namespace openrts::core
