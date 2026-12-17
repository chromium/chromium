// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/webid/delegation/sd_jwt.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

#include "base/base64url.h"
#include "base/check.h"
#include "base/containers/span.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/string_split.h"
#include "base/types/optional_ref.h"
#include "base/values.h"
#include "crypto/random.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content::sdjwt {

namespace {

std::optional<std::string> Base64UrlDecode(const std::string_view& base64) {
  std::string str;
  if (!base::Base64UrlDecode(
          base64, base::Base64UrlDecodePolicy::IGNORE_PADDING, &str)) {
    return std::nullopt;
  }

  return str;
}

Base64String Base64UrlEncode(const std::string_view& str) {
  return Base64String(
      base::Base64UrlEncode(str, base::Base64UrlEncodePolicy::OMIT_PADDING));
}

std::string Base64UrlEncodeBytes(base::span<const uint8_t> bytes) {
  return base::Base64UrlEncode(bytes,
                               base::Base64UrlEncodePolicy::OMIT_PADDING);
}

}  // namespace

Jwk::Jwk(base::DictValue dict) : dict_(std::move(dict)) {}
Jwk::Jwk(const Jwk& other) : dict_(other.dict_.Clone()) {}
Jwk& Jwk::operator=(const Jwk& other) {
  if (this != &other) {
    dict_ = other.dict_.Clone();
  }
  return *this;
}
Jwk::Jwk(Jwk&& other) noexcept = default;
Jwk& Jwk::operator=(Jwk&& other) = default;
Jwk::~Jwk() = default;

// static
Jwk Jwk::Es256(base::span<const uint8_t> x, base::span<const uint8_t> y) {
  CHECK(!x.empty());
  CHECK(!y.empty());
  return Jwk(base::DictValue()
                 .Set("kty", "EC")
                 .Set("crv", "P-256")
                 .Set("alg", "ES256")
                 .Set("x", Base64UrlEncodeBytes(x))
                 .Set("y", Base64UrlEncodeBytes(y)));
}

// static
Jwk Jwk::Rs256(base::span<const uint8_t> n, base::span<const uint8_t> e) {
  CHECK(!n.empty());
  CHECK(!e.empty());
  return Jwk(base::DictValue()
                 .Set("kty", "RSA")
                 .Set("alg", "RS256")
                 .Set("n", Base64UrlEncodeBytes(n))
                 .Set("e", Base64UrlEncodeBytes(e)));
}

// static
Jwk Jwk::Ed25519(base::span<const uint8_t> x) {
  CHECK(!x.empty());
  // RFC 9864 deprecated the polymorphic "EdDSA" in favour of naming the curve.
  return Jwk(base::DictValue()
                 .Set("kty", "OKP")
                 .Set("crv", "Ed25519")
                 .Set("alg", "Ed25519")
                 .Set("x", Base64UrlEncodeBytes(x)));
}

// static
Jwk Jwk::Mldsa44(base::span<const uint8_t> pub) {
  CHECK(!pub.empty());
  return Jwk(base::DictValue()
                 .Set("kty", "AKP")
                 .Set("alg", "ML-DSA-44")
                 .Set("pub", Base64UrlEncodeBytes(pub)));
}

// static
Jwk Jwk::Mldsa65(base::span<const uint8_t> pub) {
  CHECK(!pub.empty());
  return Jwk(base::DictValue()
                 .Set("kty", "AKP")
                 .Set("alg", "ML-DSA-65")
                 .Set("pub", Base64UrlEncodeBytes(pub)));
}

// static
Jwk Jwk::Mldsa87(base::span<const uint8_t> pub) {
  CHECK(!pub.empty());
  return Jwk(base::DictValue()
                 .Set("kty", "AKP")
                 .Set("alg", "ML-DSA-87")
                 .Set("pub", Base64UrlEncodeBytes(pub)));
}

// static
std::optional<Jwk> Jwk::From(base::DictValue dict) {
  std::optional<std::string_view> kty = dict.FindStr("kty");
  if (!kty) {
    return std::nullopt;
  }

  if (*kty == "EC") {
    if (!dict.FindStr("crv") || !dict.FindStr("x") || !dict.FindStr("y")) {
      return std::nullopt;
    }
  } else if (*kty == "RSA") {
    if (!dict.FindStr("n") || !dict.FindStr("e")) {
      return std::nullopt;
    }
  } else if (*kty == "OKP") {
    if (!dict.FindStr("crv") || !dict.FindStr("x")) {
      return std::nullopt;
    }
  } else if (*kty == "AKP") {
    // RFC 9964 Section 3: AKP keys require both "alg" and "pub".
    std::optional<std::string_view> alg = dict.FindStr("alg");
    std::optional<std::string_view> pub = dict.FindStr("pub");
    if (!alg || alg->empty() || !pub || pub->empty()) {
      return std::nullopt;
    }
  } else {
    return std::nullopt;
  }

  return Jwk(std::move(dict));
}

std::string_view Jwk::GetKty() const {
  std::optional<std::string_view> kty = dict_.FindStr("kty");
  CHECK(kty);
  return *kty;
}

std::optional<std::string_view> Jwk::GetCrv() const {
  return dict_.FindStr("crv");
}

std::optional<std::string_view> Jwk::GetX() const {
  return dict_.FindStr("x");
}

std::optional<std::string_view> Jwk::GetY() const {
  return dict_.FindStr("y");
}

std::optional<std::string_view> Jwk::GetD() const {
  return dict_.FindStr("d");
}

std::optional<std::string_view> Jwk::GetAlg() const {
  return dict_.FindStr("alg");
}

std::optional<std::string_view> Jwk::GetN() const {
  return dict_.FindStr("n");
}

std::optional<std::string_view> Jwk::GetE() const {
  return dict_.FindStr("e");
}

std::optional<std::string_view> Jwk::GetPub() const {
  return dict_.FindStr("pub");
}

bool operator==(const Jwk& lhs, const Jwk& rhs) {
  if (lhs.GetKty() != rhs.GetKty()) {
    return false;
  }
  if (lhs.GetKty() == "AKP" && lhs.GetAlg() != rhs.GetAlg()) {
    return false;
  }
  return lhs.GetCrv() == rhs.GetCrv() && lhs.GetX() == rhs.GetX() &&
         lhs.GetY() == rhs.GetY() && lhs.GetD() == rhs.GetD() &&
         lhs.GetN() == rhs.GetN() && lhs.GetE() == rhs.GetE() &&
         lhs.GetPub() == rhs.GetPub();
}

base::DictValue Jwk::ToDict() const {
  return dict_.Clone();
}

std::optional<std::string> Jwk::Serialize() const {
  return base::WriteJson(dict_);
}

Disclosure::Disclosure() = default;
Disclosure::~Disclosure() = default;
Disclosure::Disclosure(const Disclosure& other) = default;

// static
std::optional<Disclosure> Disclosure::From(const base::ListValue& list) {
  // https://www.ietf.org/archive/id/draft-ietf-oauth-selective-disclosure-jwt-13.html#name-disclosures
  if (list.size() != 3) {
    return std::nullopt;
  }

  if (!list[0].is_string()) {
    return std::nullopt;
  }

  if (!list[1].is_string()) {
    return std::nullopt;
  }

  if (!list[2].is_string()) {
    return std::nullopt;
  }

  Disclosure result;
  result.salt = Base64String(list[0].GetString());
  result.name = list[1].GetString();
  result.value = list[2].GetString();
  return result;
}

std::optional<JSONString> Disclosure::ToJson() const {
  base::ListValue list;

  list.Append(salt.value());
  list.Append(name);
  list.Append(value);

  auto result = base::WriteJson(list);

  if (!result) {
    return std::nullopt;
  }

  return JSONString(*result);
}

Base64String Disclosure::Serialize() const {
  return Base64UrlEncode(ToJson()->value());
}

std::optional<Base64String> Disclosure::Digest(Hasher hasher) const {
  Base64String disclosure = Serialize();
  return Base64String(
      base::Base64UrlEncode(hasher.Run(disclosure.value()),
                            base::Base64UrlEncodePolicy::OMIT_PADDING));
}

// static
Base64String Disclosure::CreateSalt() {
  return Base64String(
      base::Base64UrlEncode(crypto::RandBytesAsArray<32>(),
                            base::Base64UrlEncodePolicy::OMIT_PADDING));
}

std::optional<SdJwt> SdJwt::From(const base::ListValue& list) {
  if (list.size() != 2) {
    return std::nullopt;
  }

  if (!list[0].is_list() || !list[1].is_list()) {
    return std::nullopt;
  }

  auto jwt = Jwt::From(list[0].GetList());
  if (!jwt) {
    return std::nullopt;
  }

  std::vector<JSONString> disclosures;

  for (auto& disclosure : list[1].GetList()) {
    if (!disclosure.is_string()) {
      return std::nullopt;
    }
    disclosures.push_back(JSONString(disclosure.GetString()));
  }

  SdJwt result;
  result.jwt = *jwt;
  result.disclosures = disclosures;

  return result;
}

// static
std::optional<base::ListValue> SdJwt::Parse(const std::string_view& sdjwt) {
  // First, split the token into the issued JWT and the disclosures.
  auto pair = base::SplitStringOnce(sdjwt, "~");
  if (!pair) {
    return std::nullopt;
  }

  auto jwt = Jwt::Parse(pair->first);
  if (!jwt) {
    return std::nullopt;
  }

  base::ListValue disclosures;

  if (!pair->second.empty()) {
    if (pair->second.back() != '~') {
      return std::nullopt;
    }

    auto list = pair->second.substr(0, pair->second.length() - 1);

    auto parts = base::SplitString(list, "~", base::KEEP_WHITESPACE,
                                   base::SPLIT_WANT_ALL);
    if (parts.empty()) {
      return std::nullopt;
    }

    for (auto disclosure : parts) {
      if (disclosure.empty()) {
        return std::nullopt;
      }

      auto json = Base64UrlDecode(disclosure);
      if (!json) {
        // Failed to decode base64url.
        return std::nullopt;
      }
      disclosures.Append(*json);
    }
  }

  base::ListValue result;
  result.Append(std::move(*jwt));
  result.Append(std::move(disclosures));

  return result;
}

Header::Header(std::string_view alg,
               std::string_view typ,
               std::optional<std::string_view> kid,
               base::optional_ref<const Jwk> jwk) {
  dict_.Set("alg", alg);
  dict_.Set("typ", typ);
  if (kid) {
    dict_.Set("kid", *kid);
  }
  if (jwk) {
    dict_.Set("jwk", jwk->ToDict());
  }
}
Header::Header(base::DictValue dict) : dict_(std::move(dict)) {}
Header::Header(const Header& other) : dict_(other.dict_.Clone()) {}
Header& Header::operator=(const Header& other) {
  if (this != &other) {
    dict_ = other.dict_.Clone();
  }
  return *this;
}
Header::Header(Header&& other) noexcept = default;
Header& Header::operator=(Header&& other) = default;
Header::~Header() = default;

// static
std::optional<Header> Header::From(base::DictValue dict) {
  if (!dict.FindStr("typ")) {
    return std::nullopt;
  }

  if (!dict.FindStr("alg")) {
    return std::nullopt;
  }

  return Header(std::move(dict));
}

std::string_view Header::GetTyp() const {
  std::optional<std::string_view> typ = dict_.FindStr("typ");
  CHECK(typ);
  return *typ;
}

std::string_view Header::GetAlg() const {
  std::optional<std::string_view> alg = dict_.FindStr("alg");
  CHECK(alg);
  return *alg;
}

std::optional<std::string_view> Header::GetKid() const {
  return dict_.FindStr("kid");
}

std::optional<Jwk> Header::GetJwk() const {
  const base::DictValue* jwk = dict_.FindDict("jwk");
  if (!jwk) {
    return std::nullopt;
  }
  return Jwk::From(jwk->Clone());
}

std::optional<JSONString> Header::ToJson() const {
  auto result = base::WriteJson(dict_);

  if (!result) {
    return std::nullopt;
  }

  return JSONString(*result);
}

std::optional<Base64String> Header::Serialize() const {
  auto header_json = ToJson();
  if (!header_json) {
    return std::nullopt;
  }
  return Base64UrlEncode(header_json->value());
}

ConfirmationKey::ConfirmationKey(Jwk jwk) : jwk(std::move(jwk)) {}
ConfirmationKey::~ConfirmationKey() = default;
ConfirmationKey::ConfirmationKey(const ConfirmationKey& other) = default;

Payload::Payload() = default;
Payload::~Payload() = default;
Payload::Payload(const Payload& other) = default;

// static
std::optional<Payload> Payload::From(const base::DictValue& json) {
  Payload result;

  auto* aud = json.FindString("aud");
  if (aud) {
    result.aud = *aud;
  }

  // We use doubles and cast for longs for "iat", so that this
  // can still work past 2038.
  auto iat = json.FindDouble("iat");
  if (iat) {
    result.iat = base::Time::FromSecondsSinceUnixEpoch(*iat);
  }

  auto exp = json.FindInt("exp");
  if (exp) {
    result.exp = base::Time::FromTimeT(*exp);
  }

  auto* iss = json.FindString("iss");
  if (iss) {
    result.iss = *iss;
  }

  auto* sub = json.FindString("sub");
  if (sub) {
    result.sub = *sub;
  }

  auto* nonce = json.FindString("nonce");
  if (nonce) {
    result.nonce = *nonce;
  }

  auto* vct = json.FindString("vct");
  if (vct) {
    result.vct = *vct;
  }

  auto* cnf = json.FindDictByDottedPath("cnf.jwk");
  if (cnf) {
    auto jwk = Jwk::From(cnf->Clone());
    if (jwk) {
      result.cnf = ConfirmationKey(std::move(*jwk));
    }
  }

  auto* sd_hash = json.FindString("sd_hash");
  if (sd_hash) {
    result.sd_hash = Base64String(*sd_hash);
  }

  auto* _sd_alg = json.FindString("_sd_alg");
  if (_sd_alg) {
    result._sd_alg = *_sd_alg;
  }

  if (json.FindList("_sd")) {
    for (const base::Value& el : *json.FindList("_sd")) {
      if (!el.is_string()) {
        return std::nullopt;
      }
      result._sd.push_back(Base64String(el.GetString()));
    }
  }

  auto* email = json.FindString("email");
  if (email) {
    result.email = *email;
  }

  auto email_verified = json.FindBool("email_verified");
  if (email_verified) {
    result.email_verified = *email_verified;
  }
  return result;
}

std::optional<JSONString> Payload::ToJson() const {
  base::DictValue payload_dict;

  if (!iss.empty()) {
    payload_dict.Set("iss", iss);
  }

  if (!aud.empty()) {
    payload_dict.Set("aud", aud);
  }

  if (!sub.empty()) {
    payload_dict.Set("sub", sub);
  }

  if (cnf) {
    base::DictValue cnf_dict;
    cnf_dict.Set("jwk", cnf->jwk.ToDict());
    payload_dict.Set("cnf", std::move(cnf_dict));
  }

  if (!nonce.empty()) {
    payload_dict.Set("nonce", nonce);
  }

  if (!vct.empty()) {
    payload_dict.Set("vct", vct);
  }

  if (iat) {
    payload_dict.Set("iat", static_cast<int>(iat->ToTimeT()));
  }

  if (exp) {
    payload_dict.Set("exp", static_cast<int>(exp->ToTimeT()));
  }

  if (!sd_hash.value().empty()) {
    payload_dict.Set("sd_hash", sd_hash.value());
  }

  if (_sd.size() > 0) {
    base::ListValue list;
    for (const auto& disclosure : _sd) {
      list.Append(disclosure.value());
    }
    payload_dict.Set("_sd", std::move(list));
  }

  if (!_sd_alg.empty()) {
    payload_dict.Set("_sd_alg", _sd_alg);
  }

  if (!email.empty()) {
    payload_dict.Set("email", email);
  }

  if (email_verified) {
    payload_dict.Set("email_verified", email_verified);
  }
  auto result = base::WriteJson(payload_dict);

  if (!result) {
    return std::nullopt;
  }

  return JSONString(*result);
}

std::optional<Base64String> Payload::Serialize() const {
  auto payload_json = ToJson();
  if (!payload_json) {
    return std::nullopt;
  }
  return Base64UrlEncode(payload_json->value());
}

Jwt::Jwt() = default;
Jwt::~Jwt() = default;
Jwt::Jwt(const Jwt& other) = default;

JSONString Jwt::Serialize() const {
  std::string result;
  result += Base64UrlEncode(header.value()).value();
  result += ".";
  result += Base64UrlEncode(payload.value()).value();
  result += ".";
  result += signature.value();
  return JSONString(result);
}

// static
std::optional<Jwt> Jwt::From(const base::ListValue& list) {
  if (list.size() != 3) {
    return std::nullopt;
  }

  if (!list[0].is_string() || !list[1].is_string() || !list[2].is_string()) {
    return std::nullopt;
  }

  Jwt result;
  result.header = JSONString(list[0].GetString());
  result.payload = JSONString(list[1].GetString());
  result.signature = Base64String(list[2].GetString());

  return result;
}

// static
std::optional<base::ListValue> Jwt::Parse(const std::string_view& jwt) {
  // TODO: implement the validations described here:
  // https://www.rfc-editor.org/rfc/rfc7519.html#section-7.2

  auto parts = base::SplitStringPiece(jwt, ".", base::KEEP_WHITESPACE,
                                      base::SPLIT_WANT_ALL);

  if (parts.size() != 3 || parts[0].empty() || parts[1].empty() ||
      parts[2].empty()) {
    return std::nullopt;
  }

  auto header = Base64UrlDecode(parts[0]);
  if (!header) {
    return std::nullopt;
  }

  base::ListValue result;
  result.Append(*header);

  auto payload = Base64UrlDecode(parts[1]);
  if (!payload) {
    return std::nullopt;
  }

  result.Append(*payload);
  result.Append(parts[2]);

  return result;
}

bool Jwt::Sign(Signer signer) {
  std::string message = Base64UrlEncode(header.value()).value() + "." +
                        Base64UrlEncode(payload.value()).value();

  auto sig = std::move(signer).Run(message);
  if (!sig) {
    return false;
  }

  signature = Base64String(
      base::Base64UrlEncode(*sig, base::Base64UrlEncodePolicy::OMIT_PADDING));

  return true;
}

bool Jwt::Verify(Verifier verifier) const {
  std::string message = Base64UrlEncode(header.value()).value() + "." +
                        Base64UrlEncode(payload.value()).value();

  std::optional<std::vector<uint8_t>> sig_bytes = base::Base64UrlDecode(
      signature.value(), base::Base64UrlDecodePolicy::IGNORE_PADDING);
  if (!sig_bytes) {
    return false;
  }

  return std::move(verifier).Run(message, *sig_bytes);
}

SdJwt::SdJwt() = default;
SdJwt::~SdJwt() = default;
SdJwt::SdJwt(const SdJwt& other) = default;

std::string SdJwt::Serialize() const {
  std::string result;
  result += jwt.Serialize().value();

  result += "~";

  for (const JSONString& disclosure : disclosures) {
    result += Base64UrlEncode(disclosure.value()).value();
    result += "~";
  }

  return result;
}

std::string SdJwtKb::Serialize() const {
  std::string result;
  result += sd_jwt.Serialize();
  result += kb_jwt.Serialize().value();

  return result;
}

SdJwtKb::SdJwtKb() = default;
SdJwtKb::~SdJwtKb() = default;
SdJwtKb::SdJwtKb(const SdJwtKb& other) = default;

// static
std::optional<std::vector<JSONString>> SdJwt::Disclose(
    const std::vector<std::pair<std::string, JSONString>>& disclosures,
    const std::vector<std::string>& selector) {
  // Implements the selective disclosure:
  // https://www.ietf.org/archive/id/draft-ietf-oauth-selective-disclosure-jwt-13.html#name-disclosing-to-a-verifier

  const absl::flat_hash_map<std::string, JSONString> disclosures_by_name = {
      disclosures.begin(), disclosures.end()};

  std::vector<JSONString> result;
  result.reserve(selector.size());
  for (const std::string& name : selector) {
    if (auto it = disclosures_by_name.find(name);
        it != disclosures_by_name.end()) {
      result.push_back(it->second);
    } else {
      return std::nullopt;
    }
  }

  return result;
}

std::optional<SdJwtKb> SdJwt::Present(const std::vector<std::string>& fields,
                                      const std::string& aud,
                                      const std::string& nonce,
                                      const base::Time& iat,
                                      Hasher hasher,
                                      Signer signer) const {
  std::vector<std::pair<std::string, JSONString>> named_disclosures;
  for (const JSONString& json : disclosures) {
    std::optional<base::ListValue> list =
        base::JSONReader::ReadList(json.value(), base::JSON_PARSE_RFC);
    if (!list) {
      continue;
    }
    std::optional<Disclosure> disclosure = Disclosure::From(*list);
    if (!disclosure) {
      continue;
    }
    named_disclosures.emplace_back(disclosure->name, json);
  }

  std::optional<std::vector<JSONString>> selected =
      Disclose(named_disclosures, fields);
  if (!selected) {
    return std::nullopt;
  }

  SdJwt presentation;
  presentation.jwt = jwt;
  presentation.disclosures = *std::move(selected);
  return SdJwtKb::Create(presentation, aud, nonce, iat, std::move(hasher),
                         std::move(signer));
}

// static
std::optional<SdJwtKb> SdJwtKb::Create(const SdJwt& presentation,
                                       const std::string& aud,
                                       const std::string& nonce,
                                       const base::Time& iat,
                                       Hasher hasher,
                                       Signer signer) {
  std::string serialization = presentation.Serialize();

  Header header("ES256", "kb+jwt");

  Payload payload;
  payload.aud = aud;
  payload.nonce = nonce;
  payload.iat = iat;
  payload.sd_hash = Base64String(base::Base64UrlEncode(
      hasher.Run(serialization), base::Base64UrlEncodePolicy::OMIT_PADDING));

  Jwt kb_jwt;
  auto header_json = header.ToJson();
  if (!header_json) {
    return std::nullopt;
  }

  kb_jwt.header = *header_json;

  auto payload_json = payload.ToJson();
  if (!payload_json) {
    return std::nullopt;
  }

  kb_jwt.payload = *payload_json;
  bool success = kb_jwt.Sign(std::move(signer));

  if (!success) {
    return std::nullopt;
  }

  SdJwtKb sd_jwt_kb;
  sd_jwt_kb.sd_jwt = presentation;
  sd_jwt_kb.kb_jwt = kb_jwt;

  return sd_jwt_kb;
}

std::optional<SdJwtKb> SdJwtKb::Parse(const std::string_view& sdjwtkb) {
  SdJwtKb result;

  auto pair = base::RSplitStringOnce(sdjwtkb, "~");
  if (!pair) {
    return std::nullopt;
  }

  // The first part of the string is separate by "~", but then separator
  // is also part of the SD-JWT, so we concatenate it back.
  auto list = SdJwt::Parse(std::string(pair->first) + "~");

  if (!list) {
    // Poorly formed string.
    return std::nullopt;
  }

  auto sd_jwt = SdJwt::From(*list);
  if (!sd_jwt) {
    return std::nullopt;
  }

  result.sd_jwt = *sd_jwt;

  auto jwt = Jwt::Parse(pair->second);
  if (!jwt) {
    return std::nullopt;
  }

  auto kb = Jwt::From(*jwt);
  if (!kb) {
    return std::nullopt;
  }

  result.kb_jwt = *kb;

  return result;
}

}  // namespace content::sdjwt
