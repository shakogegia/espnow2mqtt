#include "espnow2mqtt/cpace.h"

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <string_view>

namespace e2m {
namespace {

constexpr std::string_view kDomain = "CPace255";
constexpr std::string_view kSecretDomain = "CPace255_ISK";
constexpr std::string_view kConfirmDomain = "CPaceMac";
constexpr size_t kHashBlock = 128;  // of SHA-512

ByteView view(std::string_view s) {
  return ByteView(reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

// Each string after its length, which fits in one byte here.
void add_with_lengths(Bytes& out, std::initializer_list<ByteView> strings) {
  for (const ByteView& s : strings) {
    out.push_back(static_cast<uint8_t>(s.size()));
    out.insert(out.end(), s.begin(), s.end());
  }
}

// Numbers modulo p = 2^255 - 19, in 16 digits of 16 bits with the lowest first. A number can
// be p or more until to_bytes(). No step depends on the value, because it comes from the
// password. Products of 16 bits are what the ESP8266 has in hardware.
using Field = std::array<uint16_t, 16>;

constexpr Field kOne = {1};
constexpr Field kTwo = {2};
constexpr Field kA = {0x6d06, 0x7};  // 486662, of Curve25519
constexpr Field kMinusOne = {0xffec, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff,
                             0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0x7fff};

// Adds what is left above 2^256, which is worth 38. After the second round nothing is left.
void fold(Field& x, uint64_t above) {
  for (int round = 0; round < 2; ++round) {
    uint64_t carry = above * 38;
    for (uint16_t& digit : x) {
      carry += digit;
      digit = static_cast<uint16_t>(carry);
      carry >>= 16;
    }
    above = carry;
  }
}

Field add(const Field& a, const Field& b) {
  Field out;
  uint64_t carry = 0;
  for (size_t i = 0; i < out.size(); ++i) {
    carry += uint32_t{a[i]} + b[i];
    out[i] = static_cast<uint16_t>(carry);
    carry >>= 16;
  }
  fold(out, carry);
  return out;
}

Field multiply(const Field& a, const Field& b) {
  Field out;
  uint64_t carry = 0;
  for (size_t k = 0; k < out.size(); ++k) {
    uint64_t low = 0;
    uint64_t high = 0;  // of the digit 16 places up
    for (size_t i = 0; i < a.size(); ++i) {
      if (i <= k) {
        low += uint32_t{a[i]} * b[k - i];
      } else {
        high += uint32_t{a[i]} * b[16 + k - i];
      }
    }
    carry += low + 38 * high;
    out[k] = static_cast<uint16_t>(carry);
    carry >>= 16;
  }
  fold(out, carry);
  return out;
}

// x to the power of 2^bits - 1, but without two of the bits.
Field power(const Field& x, int bits, int without, int and_without) {
  Field out = kOne;
  for (int bit = bits - 1; bit >= 0; --bit) {
    out = multiply(out, out);
    if (bit != without && bit != and_without) out = multiply(out, x);
  }
  return out;
}

Field inverse(const Field& x) { return power(x, 255, 2, 4); }          // p - 2
Field square_symbol(const Field& x) { return power(x, 254, 0, 3); }  // (p - 1) / 2

// Below p.
Field reduced(Field x) {
  // Twice, because the first round can leave a number from p to 2^255 - 1
  for (int round = 0; round < 2; ++round) {
    Field plus = x;
    uint32_t carry = 19;
    for (uint16_t& digit : plus) {
      carry += digit;
      digit = static_cast<uint16_t>(carry);
      carry >>= 16;
    }
    // x + 19 reaches 2^255 for each p in x
    const uint32_t times = carry << 1 | plus.back() >> 15;
    carry = 19 * times;
    for (uint16_t& digit : x) {
      carry += digit;
      digit = static_cast<uint16_t>(carry);
      carry >>= 16;
    }
    x.back() &= 0x7fff;
  }
  return x;
}

// Elligator 2 of RFC 9380 for Curve25519, without the second coordinate.
PublicKey map_to_curve(const uint8_t* hash) {
  Field r;
  for (size_t i = 0; i < r.size(); ++i) {
    r[i] = static_cast<uint16_t>(hash[2 * i] | hash[2 * i + 1] << 8);
  }
  r.back() &= 0x7fff;

  const Field minus_a = multiply(kA, kMinusOne);
  const Field v = multiply(minus_a, inverse(add(kOne, multiply(kTwo, multiply(r, r)))));
  // v^3 + A v^2 + v
  const Field on_curve = multiply(v, add(multiply(v, add(v, kA)), kOne));
  const Field other = add(multiply(v, kMinusOne), minus_a);
  // 1 for a square and p - 1 for the rest, so this digit is 0 or 0xffff
  const uint16_t take_other = reduced(square_symbol(on_curve))[1];
  Field x;
  for (size_t i = 0; i < x.size(); ++i) {
    x[i] = static_cast<uint16_t>((v[i] & ~take_other) | (other[i] & take_other));
  }
  x = reduced(x);

  PublicKey out;
  for (size_t i = 0; i < x.size(); ++i) {
    out[2 * i] = static_cast<uint8_t>(x[i]);
    out[2 * i + 1] = static_cast<uint8_t>(x[i] >> 8);
  }
  return out;
}

}  // namespace

Result<PublicKey> cpace_generator(ByteView password, ByteView channel, ByteView session) {
  if (password.size() > 100 || channel.size() > 100 || session.size() > 100) return Error::TooLarge;
  Bytes text;
  text.reserve(2 * kHashBlock);
  // The password is alone in the first block of the hash
  add_with_lengths(text, {view(kDomain), password});
  const Bytes padding(kHashBlock - 1 - text.size());
  add_with_lengths(text, {padding, channel, session});
  const Result<LongDigest> hash = sha512(text);
  if (!hash) return hash.error();
  return map_to_curve(hash->data());
}

Result<KeyPair> cpace_key_pair(const PublicKey& generator) {
  const Result<PrivateKey> own = generate_private_key();
  if (!own) return own.error();
  const Result<SharedSecret> point = shared_secret(*own, generator);
  if (!point) return point.error();
  return KeyPair{*own, *point};
}

Result<CpaceResult> cpace_finish(const SharedSecret& shared, const CpaceTranscript& t) {
  if (t.session.size() > 100 || t.first_data.size() > 100 || t.second_data.size() > 100) {
    return Error::TooLarge;
  }
  Bytes text;
  text.reserve(2 * kHashBlock);
  add_with_lengths(text, {view(kSecretDomain), t.session, shared, t.first, t.first_data, t.second,
                          t.second_data});
  const Result<LongDigest> secret = sha512(text);
  if (!secret) return secret.error();

  text.assign(kConfirmDomain.begin(), kConfirmDomain.end());
  text.insert(text.end(), t.session.begin(), t.session.end());
  text.insert(text.end(), secret->begin(), secret->end());
  const Result<LongDigest> confirm_key = sha512(text);
  if (!confirm_key) return confirm_key.error();
  text.clear();
  add_with_lengths(text, {t.second, t.second_data});
  const Result<Digest> confirm = hmac_sha256(*confirm_key, text);
  if (!confirm) return confirm.error();
  return CpaceResult{*secret, *confirm};
}

}  // namespace e2m
