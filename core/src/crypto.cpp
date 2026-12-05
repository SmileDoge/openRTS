#include <openrts/core/crypto.hpp>

#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstring>
#include <random>

#if defined(_WIN32)
#include <windows.h>
#include <bcrypt.h>
#endif

namespace openrts::core {
namespace {

constexpr std::array<std::uint32_t, 64> sha256_k{
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u,
    0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu,
    0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu,
    0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau, 0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu,
    0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
    0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u, 0x19a4c116u,
    0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u,
    0xc67178f2u};

constexpr std::uint32_t rotr(std::uint32_t value, int bits) noexcept {
    return (value >> bits) | (value << (32 - bits));
}

constexpr std::uint32_t choose(std::uint32_t x, std::uint32_t y, std::uint32_t z) noexcept {
    return (x & y) ^ (~x & z);
}
constexpr std::uint32_t majority(std::uint32_t x, std::uint32_t y, std::uint32_t z) noexcept {
    return (x & y) ^ (x & z) ^ (y & z);
}
constexpr std::uint32_t big_sigma0(std::uint32_t x) noexcept {
    return rotr(x, 2) ^ rotr(x, 13) ^ rotr(x, 22);
}
constexpr std::uint32_t big_sigma1(std::uint32_t x) noexcept {
    return rotr(x, 6) ^ rotr(x, 11) ^ rotr(x, 25);
}
constexpr std::uint32_t small_sigma0(std::uint32_t x) noexcept {
    return rotr(x, 7) ^ rotr(x, 18) ^ (x >> 3);
}
constexpr std::uint32_t small_sigma1(std::uint32_t x) noexcept {
    return rotr(x, 17) ^ rotr(x, 19) ^ (x >> 10);
}

void sha256_transform(std::array<std::uint32_t, 8>& state,
                      std::span<const std::uint8_t> block) noexcept {
    std::array<std::uint32_t, 64> w{};
    for (std::size_t i = 0; i < 16; ++i) {
        w[i] = (static_cast<std::uint32_t>(block[i * 4]) << 24) |
               (static_cast<std::uint32_t>(block[i * 4 + 1]) << 16) |
               (static_cast<std::uint32_t>(block[i * 4 + 2]) << 8) |
               static_cast<std::uint32_t>(block[i * 4 + 3]);
    }
    for (std::size_t i = 16; i < 64; ++i) {
        w[i] = w[i - 16] + small_sigma0(w[i - 15]) + w[i - 7] + small_sigma1(w[i - 2]);
    }

    std::uint32_t a = state[0];
    std::uint32_t b = state[1];
    std::uint32_t c = state[2];
    std::uint32_t d = state[3];
    std::uint32_t e = state[4];
    std::uint32_t f = state[5];
    std::uint32_t g = state[6];
    std::uint32_t h = state[7];

    for (std::size_t i = 0; i < 64; ++i) {
        const std::uint32_t t1 = h + big_sigma1(e) + choose(e, f, g) + sha256_k[i] + w[i];
        const std::uint32_t t2 = big_sigma0(a) + majority(a, b, c);
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }

    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
    state[5] += f;
    state[6] += g;
    state[7] += h;
}

void sha256_finalize(std::array<std::uint32_t, 8>& state, std::array<std::uint8_t, 64>& buffer,
                     std::size_t buffered, std::uint64_t length) noexcept {
    const std::uint64_t bit_length = length * 8;
    buffer[buffered++] = 0x80;
    if (buffered > 56) {
        while (buffered < 64) {
            buffer[buffered++] = 0;
        }
        sha256_transform(state, buffer);
        buffered = 0;
    }
    while (buffered < 56) {
        buffer[buffered++] = 0;
    }
    for (int i = 7; i >= 0; --i) {
        buffer[buffered++] = static_cast<std::uint8_t>(bit_length >> (i * 8));
    }
    sha256_transform(state, buffer);
}

// The AES tables. The cipher is the standard FIPS-197 one, written out
// rather than delegated to a platform API so the format is the same
// everywhere openRTS runs.
constexpr std::array<std::uint8_t, 256> sbox{
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
    0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
    0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
    0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
    0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
    0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
    0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
    0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
    0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
    0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
    0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16};

constexpr std::array<std::uint8_t, 256> inv_sbox{
    0x52, 0x09, 0x6a, 0xd5, 0x30, 0x36, 0xa5, 0x38, 0xbf, 0x40, 0xa3, 0x9e, 0x81, 0xf3, 0xd7, 0xfb,
    0x7c, 0xe3, 0x39, 0x82, 0x9b, 0x2f, 0xff, 0x87, 0x34, 0x8e, 0x43, 0x44, 0xc4, 0xde, 0xe9, 0xcb,
    0x54, 0x7b, 0x94, 0x32, 0xa6, 0xc2, 0x23, 0x3d, 0xee, 0x4c, 0x95, 0x0b, 0x42, 0xfa, 0xc3, 0x4e,
    0x08, 0x2e, 0xa1, 0x66, 0x28, 0xd9, 0x24, 0xb2, 0x76, 0x5b, 0xa2, 0x49, 0x6d, 0x8b, 0xd1, 0x25,
    0x72, 0xf8, 0xf6, 0x64, 0x86, 0x68, 0x98, 0x16, 0xd4, 0xa4, 0x5c, 0xcc, 0x5d, 0x65, 0xb6, 0x92,
    0x6c, 0x70, 0x48, 0x50, 0xfd, 0xed, 0xb9, 0xda, 0x5e, 0x15, 0x46, 0x57, 0xa7, 0x8d, 0x9d, 0x84,
    0x90, 0xd8, 0xab, 0x00, 0x8c, 0xbc, 0xd3, 0x0a, 0xf7, 0xe4, 0x58, 0x05, 0xb8, 0xb3, 0x45, 0x06,
    0xd0, 0x2c, 0x1e, 0x8f, 0xca, 0x3f, 0x0f, 0x02, 0xc1, 0xaf, 0xbd, 0x03, 0x01, 0x13, 0x8a, 0x6b,
    0x3a, 0x91, 0x11, 0x41, 0x4f, 0x67, 0xdc, 0xea, 0x97, 0xf2, 0xcf, 0xce, 0xf0, 0xb4, 0xe6, 0x73,
    0x96, 0xac, 0x74, 0x22, 0xe7, 0xad, 0x35, 0x85, 0xe2, 0xf9, 0x37, 0xe8, 0x1c, 0x75, 0xdf, 0x6e,
    0x47, 0xf1, 0x1a, 0x71, 0x1d, 0x29, 0xc5, 0x89, 0x6f, 0xb7, 0x62, 0x0e, 0xaa, 0x18, 0xbe, 0x1b,
    0xfc, 0x56, 0x3e, 0x4b, 0xc6, 0xd2, 0x79, 0x20, 0x9a, 0xdb, 0xc0, 0xfe, 0x78, 0xcd, 0x5a, 0xf4,
    0x1f, 0xdd, 0xa8, 0x33, 0x88, 0x07, 0xc7, 0x31, 0xb1, 0x12, 0x10, 0x59, 0x27, 0x80, 0xec, 0x5f,
    0x60, 0x51, 0x7f, 0xa9, 0x19, 0xb5, 0x4a, 0x0d, 0x2d, 0xe5, 0x7a, 0x9f, 0x93, 0xc9, 0x9c, 0xef,
    0xa0, 0xe0, 0x3b, 0x4d, 0xae, 0x2a, 0xf5, 0xb0, 0xc8, 0xeb, 0xbb, 0x3c, 0x83, 0x53, 0x99, 0x61,
    0x17, 0x2b, 0x04, 0x7e, 0xba, 0x77, 0xd6, 0x26, 0xe1, 0x69, 0x14, 0x63, 0x55, 0x21, 0x0c, 0x7d};

constexpr std::uint8_t rcon(std::size_t index) noexcept {
    constexpr std::array<std::uint8_t, 15> values{0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40,
                                                  0x80, 0x1b, 0x36, 0x6c, 0xd8, 0xab, 0x4d, 0x9a};
    return index < values.size() ? values[index] : 0;
}

constexpr std::uint8_t xtime(std::uint8_t value) noexcept {
    return static_cast<std::uint8_t>((value << 1) ^ ((value & 0x80) ? 0x1b : 0x00));
}

std::uint8_t gf_mul(std::uint8_t a, std::uint8_t b) noexcept {
    std::uint8_t result = 0;
    while (b != 0) {
        if ((b & 1) != 0) {
            result ^= a;
        }
        a = xtime(a);
        b >>= 1;
    }
    return result;
}

class Aes256 {
public:
    explicit Aes256(std::span<const std::uint8_t> key) noexcept {
        expand(key);
    }

    void encrypt_block(std::uint8_t (&state)[16]) const noexcept {
        add_round_key(state, 0);
        for (int round = 1; round < 14; ++round) {
            sub_bytes(state);
            shift_rows(state);
            mix_columns(state);
            add_round_key(state, round);
        }
        sub_bytes(state);
        shift_rows(state);
        add_round_key(state, 14);
    }

    void decrypt_block(std::uint8_t (&state)[16]) const noexcept {
        add_round_key(state, 14);
        for (int round = 13; round > 0; --round) {
            inverse_shift_rows(state);
            inverse_sub_bytes(state);
            add_round_key(state, round);
            inverse_mix_columns(state);
        }
        inverse_shift_rows(state);
        inverse_sub_bytes(state);
        add_round_key(state, 0);
    }

private:
    void expand(std::span<const std::uint8_t> key) noexcept {
        std::copy(key.begin(), key.begin() + 32, round_keys_.begin());
        for (std::size_t i = 32; i < 240; i += 4) {
            std::array<std::uint8_t, 4> temp{
                round_keys_[i - 4], round_keys_[i - 3], round_keys_[i - 2], round_keys_[i - 1]};
            if (i % 32 == 0) {
                const std::uint8_t first = temp[0];
                temp[0] = static_cast<std::uint8_t>(sbox[temp[1]] ^ rcon(i / 32 - 1));
                temp[1] = sbox[temp[2]];
                temp[2] = sbox[temp[3]];
                temp[3] = sbox[first];
            } else if (i % 32 == 16) {
                for (auto& byte : temp) {
                    byte = sbox[byte];
                }
            }
            for (std::size_t j = 0; j < 4; ++j) {
                round_keys_[i + j] =
                    static_cast<std::uint8_t>(round_keys_[i - 32 + j] ^ temp[j]);
            }
        }
    }

    void add_round_key(std::uint8_t (&state)[16], int round) const noexcept {
        for (std::size_t i = 0; i < 16; ++i) {
            state[i] ^= round_keys_[static_cast<std::size_t>(round) * 16 + i];
        }
    }

    static void sub_bytes(std::uint8_t (&state)[16]) noexcept {
        for (auto& byte : state) {
            byte = sbox[byte];
        }
    }
    static void inverse_sub_bytes(std::uint8_t (&state)[16]) noexcept {
        for (auto& byte : state) {
            byte = inv_sbox[byte];
        }
    }

    static void shift_rows(std::uint8_t (&state)[16]) noexcept {
        std::array<std::uint8_t, 16> copy{};
        std::copy(std::begin(state), std::end(state), copy.begin());
        for (std::size_t column = 0; column < 4; ++column) {
            for (std::size_t row = 0; row < 4; ++row) {
                state[column * 4 + row] = copy[((column + row) % 4) * 4 + row];
            }
        }
    }
    static void inverse_shift_rows(std::uint8_t (&state)[16]) noexcept {
        std::array<std::uint8_t, 16> copy{};
        std::copy(std::begin(state), std::end(state), copy.begin());
        for (std::size_t column = 0; column < 4; ++column) {
            for (std::size_t row = 0; row < 4; ++row) {
                state[((column + row) % 4) * 4 + row] = copy[column * 4 + row];
            }
        }
    }

    static void mix_columns(std::uint8_t (&state)[16]) noexcept {
        for (std::size_t column = 0; column < 4; ++column) {
            std::uint8_t* s = state + column * 4;
            const std::uint8_t all = static_cast<std::uint8_t>(s[0] ^ s[1] ^ s[2] ^ s[3]);
            const std::uint8_t first = s[0];
            s[0] ^= static_cast<std::uint8_t>(all ^ xtime(static_cast<std::uint8_t>(s[0] ^ s[1])));
            s[1] ^= static_cast<std::uint8_t>(all ^ xtime(static_cast<std::uint8_t>(s[1] ^ s[2])));
            s[2] ^= static_cast<std::uint8_t>(all ^ xtime(static_cast<std::uint8_t>(s[2] ^ s[3])));
            s[3] ^= static_cast<std::uint8_t>(all ^ xtime(static_cast<std::uint8_t>(s[3] ^ first)));
        }
    }
    static void inverse_mix_columns(std::uint8_t (&state)[16]) noexcept {
        for (std::size_t column = 0; column < 4; ++column) {
            std::uint8_t* s = state + column * 4;
            const std::uint8_t a0 = s[0];
            const std::uint8_t a1 = s[1];
            const std::uint8_t a2 = s[2];
            const std::uint8_t a3 = s[3];
            s[0] = static_cast<std::uint8_t>(gf_mul(a0, 14) ^ gf_mul(a1, 11) ^
                                             gf_mul(a2, 13) ^ gf_mul(a3, 9));
            s[1] = static_cast<std::uint8_t>(gf_mul(a0, 9) ^ gf_mul(a1, 14) ^
                                             gf_mul(a2, 11) ^ gf_mul(a3, 13));
            s[2] = static_cast<std::uint8_t>(gf_mul(a0, 13) ^ gf_mul(a1, 9) ^
                                             gf_mul(a2, 14) ^ gf_mul(a3, 11));
            s[3] = static_cast<std::uint8_t>(gf_mul(a0, 11) ^ gf_mul(a1, 13) ^
                                             gf_mul(a2, 9) ^ gf_mul(a3, 14));
        }
    }

    std::array<std::uint8_t, 240> round_keys_{};
};

bool valid_key_iv(std::span<const std::uint8_t> key, std::span<const std::uint8_t> iv) noexcept {
    return key.size() == 32 && iv.size() == 16;
}

} // namespace

Sha256::Sha256() noexcept
    : state_{0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au, 0x510e527fu,
             0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u} {}

void Sha256::update(std::span<const std::uint8_t> bytes) noexcept {
    length_ += bytes.size();
    for (const std::uint8_t byte : bytes) {
        buffer_[buffered_++] = byte;
        if (buffered_ == 64) {
            sha256_transform(state_, buffer_);
            buffered_ = 0;
        }
    }
}

void Sha256::update(std::string_view text) noexcept {
    update(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(text.data()),
                                         text.size()));
}

Sha256Digest Sha256::finish() const noexcept {
    auto state = state_;
    auto buffer = buffer_;
    sha256_finalize(state, buffer, buffered_, length_);
    Sha256Digest digest{};
    for (std::size_t i = 0; i < 8; ++i) {
        digest[i * 4] = static_cast<std::uint8_t>(state[i] >> 24);
        digest[i * 4 + 1] = static_cast<std::uint8_t>(state[i] >> 16);
        digest[i * 4 + 2] = static_cast<std::uint8_t>(state[i] >> 8);
        digest[i * 4 + 3] = static_cast<std::uint8_t>(state[i]);
    }
    return digest;
}

Sha256Digest sha256(std::span<const std::uint8_t> bytes) noexcept {
    Sha256 hash;
    hash.update(bytes);
    return hash.finish();
}

Sha256Digest sha256(std::string_view text) noexcept {
    Sha256 hash;
    hash.update(text);
    return hash.finish();
}

Sha256Digest hmac_sha256(std::span<const std::uint8_t> key,
                         std::span<const std::uint8_t> data) noexcept {
    std::array<std::uint8_t, 64> normalized{};
    if (key.size() > normalized.size()) {
        const auto digest = sha256(key);
        std::copy(digest.begin(), digest.end(), normalized.begin());
    } else {
        std::copy(key.begin(), key.end(), normalized.begin());
    }

    std::array<std::uint8_t, 64> inner_pad{};
    std::array<std::uint8_t, 64> outer_pad{};
    for (std::size_t i = 0; i < 64; ++i) {
        inner_pad[i] = static_cast<std::uint8_t>(normalized[i] ^ 0x36);
        outer_pad[i] = static_cast<std::uint8_t>(normalized[i] ^ 0x5c);
    }

    Sha256 inner;
    inner.update(inner_pad);
    inner.update(data);
    const auto inner_digest = inner.finish();

    Sha256 outer;
    outer.update(outer_pad);
    outer.update(inner_digest);
    return outer.finish();
}

std::optional<std::vector<std::uint8_t>> aes256_cbc_encrypt(
    std::span<const std::uint8_t> key, std::span<const std::uint8_t> iv,
    std::span<const std::uint8_t> plaintext) noexcept {
    if (!valid_key_iv(key, iv)) {
        return std::nullopt;
    }

    const std::size_t padding = 16 - (plaintext.size() % 16);
    std::vector<std::uint8_t> out(plaintext.size() + padding);
    std::copy(plaintext.begin(), plaintext.end(), out.begin());
    for (std::size_t i = plaintext.size(); i < out.size(); ++i) {
        out[i] = static_cast<std::uint8_t>(padding);
    }

    const Aes256 aes(key);
    std::array<std::uint8_t, 16> previous{};
    std::copy(iv.begin(), iv.end(), previous.begin());

    for (std::size_t offset = 0; offset < out.size(); offset += 16) {
        std::uint8_t state[16]{};
        for (std::size_t i = 0; i < 16; ++i) {
            state[i] = static_cast<std::uint8_t>(out[offset + i] ^ previous[i]);
        }
        aes.encrypt_block(state);
        for (std::size_t i = 0; i < 16; ++i) {
            out[offset + i] = state[i];
            previous[i] = state[i];
        }
    }
    return out;
}

std::optional<std::vector<std::uint8_t>> aes256_cbc_decrypt(
    std::span<const std::uint8_t> key, std::span<const std::uint8_t> iv,
    std::span<const std::uint8_t> ciphertext) noexcept {
    if (!valid_key_iv(key, iv) || ciphertext.empty() || ciphertext.size() % 16 != 0) {
        return std::nullopt;
    }

    const Aes256 aes(key);
    std::array<std::uint8_t, 16> previous{};
    std::copy(iv.begin(), iv.end(), previous.begin());

    std::vector<std::uint8_t> out(ciphertext.size());
    for (std::size_t offset = 0; offset < ciphertext.size(); offset += 16) {
        std::uint8_t state[16]{};
        std::copy(ciphertext.begin() + static_cast<std::ptrdiff_t>(offset),
                  ciphertext.begin() + static_cast<std::ptrdiff_t>(offset + 16), state);
        aes.decrypt_block(state);
        for (std::size_t i = 0; i < 16; ++i) {
            out[offset + i] = static_cast<std::uint8_t>(state[i] ^ previous[i]);
            previous[i] = ciphertext[offset + i];
        }
    }

    const std::uint8_t padding = out.back();
    if (padding == 0 || padding > 16 || padding > out.size()) {
        return std::nullopt;
    }
    for (std::size_t i = out.size() - padding; i < out.size(); ++i) {
        if (out[i] != padding) {
            return std::nullopt;
        }
    }
    out.resize(out.size() - padding);
    return out;
}

bool random_bytes(std::span<std::uint8_t> out) noexcept {
    if (out.empty()) {
        return true;
    }
#if defined(_WIN32)
    if (BCryptGenRandom(nullptr, out.data(), static_cast<ULONG>(out.size()),
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0) {
        return true;
    }
    std::random_device fallback;
    for (auto& byte : out) {
        byte = static_cast<std::uint8_t>(fallback());
    }
    return true;
#else
    std::FILE* file = std::fopen("/dev/urandom", "rb");
    if (file == nullptr) {
        std::random_device fallback;
        for (auto& byte : out) {
            byte = static_cast<std::uint8_t>(fallback());
        }
        return true;
    }
    const std::size_t read = std::fread(out.data(), 1, out.size(), file);
    std::fclose(file);
    return read == out.size();
#endif
}

bool equal_constant_time(std::span<const std::uint8_t> a,
                         std::span<const std::uint8_t> b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    std::uint8_t difference = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        difference = static_cast<std::uint8_t>(difference | (a[i] ^ b[i]));
    }
    return difference == 0;
}

} // namespace openrts::core
