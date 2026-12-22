#include "espnow2mqtt/pairing.h"

#include <algorithm>
#include <string_view>

namespace e2m {
namespace {

constexpr std::string_view kContext = "espnow2mqtt pair v1";

ByteView view(std::string_view s) {
  return ByteView(reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

template <size_t N>
std::array<uint8_t, N> leading(const Digest& digest) {
  std::array<uint8_t, N> out;
  std::copy_n(digest.begin(), N, out.begin());
  return out;
}

Result<Digest> derive(const SharedSecret& shared, std::string_view label,
                      const PairingTranscript& t) {
  Writer w(256);
  w.bytes(view(kContext));
  w.bytes(view(label));
  w.u8(0);
  w.bytes(t.device_key);
  w.bytes(t.bridge_key);
  w.bytes(t.device);
  w.bytes(t.bridge);
  w.u8(static_cast<uint8_t>(t.code.size()));
  w.bytes(view(t.code));
  return hmac_sha256(shared, w.written());
}

}  // namespace

Bytes encode(const PairResp& response) {
  Bytes out(response.device.begin(), response.device.end());
  out.insert(out.end(), response.bridge.begin(), response.bridge.end());
  out.insert(out.end(), response.confirm.begin(), response.confirm.end());
  return out;
}

Result<PairResp> decode_pair_resp(ByteView payload) {
  Reader r(payload);
  PairResp response{r.array<32>(), r.array<32>(), r.array<8>()};
  if (Result<void> status = r.finish(); !status) return status.error();
  return response;
}

Result<PublicKey> decode_pair_req(ByteView payload) {
  Reader r(payload);
  PublicKey key = r.array<32>();
  if (Result<void> status = r.finish(); !status) return status.error();
  return key;
}

Result<PairingResult> derive_pairing(const SharedSecret& shared,
                                     const PairingTranscript& transcript) {
  if (transcript.code.size() > kMaxPairingCode) return Error::TooLarge;
  Result<Digest> key = derive(shared, "key", transcript);
  Result<Digest> confirm = derive(shared, "confirm", transcript);
  if (!key || !confirm) return Error::CryptoFailed;
  return PairingResult{Key{leading<16>(*key)}, leading<8>(*confirm)};
}

bool same_confirm(const Confirm& a, const Confirm& b) {
  uint8_t difference = 0;
  for (size_t i = 0; i < a.size(); ++i) difference |= a[i] ^ b[i];
  return difference == 0;
}

}  // namespace e2m
