#include "espnow2mqtt/pairing.h"

#include <algorithm>
#include <string_view>

#include "espnow2mqtt/cpace.h"

namespace e2m {
namespace {

constexpr std::string_view kContext = "espnow2mqtt pair v1";
constexpr std::string_view kCodeContext = "espnow2mqtt pair v2";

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

Bytes encode(const CodePairReq& request) {
  Bytes out(request.session.begin(), request.session.end());
  out.insert(out.end(), request.device.begin(), request.device.end());
  return out;
}

Bytes encode(const CodePairResp& response) {
  Bytes out(response.device.begin(), response.device.end());
  out.insert(out.end(), response.bridge.begin(), response.bridge.end());
  out.insert(out.end(), response.confirm.begin(), response.confirm.end());
  return out;
}

Result<CodePairReq> decode_code_pair_req(ByteView payload) {
  Reader r(payload);
  CodePairReq request{r.array<16>(), r.array<32>()};
  if (Result<void> status = r.finish(); !status) return status.error();
  return request;
}

Result<CodePairResp> decode_code_pair_resp(ByteView payload) {
  Reader r(payload);
  CodePairResp response{r.array<32>(), r.array<32>(), r.array<16>()};
  if (Result<void> status = r.finish(); !status) return status.error();
  return response;
}

Result<KeyPair> code_key_pair(const std::string& code, const SessionId& session,
                              const Mac& device) {
  if (code.size() > kMaxPairingCode) return Error::TooLarge;
  Bytes channel(kCodeContext.begin(), kCodeContext.end());
  channel.insert(channel.end(), device.begin(), device.end());
  Result<PublicKey> generator = cpace_generator(view(code), channel, session);
  if (!generator) return generator.error();
  return cpace_key_pair(*generator);
}

Result<CodePairingResult> derive_code_pairing(const SharedSecret& shared,
                                              const CodePairReq& request,
                                              const PublicKey& bridge_key, const Mac& bridge) {
  Result<CpaceResult> result = cpace_finish(
      shared, CpaceTranscript{request.session, request.device, {}, bridge_key, bridge});
  if (!result) return result.error();
  Bytes label(kCodeContext.begin(), kCodeContext.end());
  for (const char c : std::string_view("key")) label.push_back(static_cast<uint8_t>(c));
  Result<Digest> key = hmac_sha256(result->secret, label);
  if (!key) return key.error();
  return CodePairingResult{Key{leading<16>(*key)}, leading<16>(result->second_confirm)};
}

}  // namespace e2m
