// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/webid/delegation/http_message_signature.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/notreached.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/time/time.h"
#include "content/browser/webid/delegation/jwt_signer.h"
#include "content/browser/webid/delegation/sd_jwt.h"
#include "crypto/hash.h"
#include "crypto/keypair.h"
#include "net/http/http_request_headers.h"
#include "net/http/structured_headers.h"
#include "url/gurl.h"
#include "url/url_canon.h"

namespace content::webid {

namespace {

std::string CreateContentDigestHeader(std::string_view post_data) {
  std::array<uint8_t, crypto::hash::kSha256Size> digest =
      crypto::hash::Sha256(post_data);
  net::structured_headers::Dictionary dict;
  dict["sha-256"] = net::structured_headers::ParameterizedMember(
      net::structured_headers::Item(
          net::structured_headers::Item::byte_sequence,
          base::as_string_view(digest)));
  std::optional<std::string> val =
      net::structured_headers::SerializeDictionary(dict);
  CHECK(val);
  return *std::move(val);
}

std::string SerializeSigDictionary(
    net::structured_headers::ParameterizedMember member) {
  net::structured_headers::Dictionary dict;
  dict["sig"] = std::move(member);
  std::optional<std::string> val =
      net::structured_headers::SerializeDictionary(dict);
  CHECK(val);
  return *std::move(val);
}

std::string CreateMessageSignatureKey(const sdjwt::Jwk& public_key) {
  // draft-hardt-httpbis-signature-key-08 Section 3.4 requires `alg` to be
  // present and fully specified: the verifier takes the algorithm from it
  // rather than deriving it from `kty` and `crv`. `ExportPublicKey()` populates
  // it, so the whole JWK is emitted verbatim here, less the private parameter.
  CHECK(public_key.GetAlg() && !public_key.GetAlg()->empty())
      << "Missing alg for the hwk scheme: " << public_key.GetKty();
  net::structured_headers::Parameters params;
  for (auto [key, value] : public_key.ToDict()) {
    if (key == "d" || key == "priv") {
      continue;
    }
    std::string* str = value.GetIfString();
    if (!str) {
      continue;
    }
    params.emplace_back(
        key, net::structured_headers::Item(
                 net::structured_headers::Item::string, std::move(*str)));
  }

  return SerializeSigDictionary(net::structured_headers::ParameterizedMember(
      net::structured_headers::Item(net::structured_headers::Item::token,
                                    "hwk"),
      std::move(params)));
}

net::structured_headers::ParameterizedMember CreateMessageSignatureParams(
    base::Time created_time) {
  std::vector<net::structured_headers::ParameterizedItem> list_items;
  list_items.emplace_back(net::structured_headers::Item(
                              net::structured_headers::Item::string, "@method"),
                          net::structured_headers::Parameters());
  list_items.emplace_back(
      net::structured_headers::Item(net::structured_headers::Item::string,
                                    "@authority"),
      net::structured_headers::Parameters());
  list_items.emplace_back(net::structured_headers::Item(
                              net::structured_headers::Item::string, "@path"),
                          net::structured_headers::Parameters());
  list_items.emplace_back(
      net::structured_headers::Item(net::structured_headers::Item::string,
                                    "content-digest"),
      net::structured_headers::Parameters());
  list_items.emplace_back(
      net::structured_headers::Item(net::structured_headers::Item::string,
                                    "signature-key"),
      net::structured_headers::Parameters());

  net::structured_headers::Parameters params_input;
  params_input.emplace_back("created",
                            net::structured_headers::Item(
                                static_cast<int64_t>(created_time.ToTimeT())));

  return net::structured_headers::ParameterizedMember(std::move(list_items),
                                                      std::move(params_input));
}

std::string CreateMessageSignature(
    const GURL& url,
    const std::string& content_digest_val,
    const std::string& signature_key_val,
    net::structured_headers::ParameterizedMember signature_params,
    const crypto::keypair::PrivateKey& private_key) {
  std::string authority = std::string(url.host());
  // RFC 9421 Section 2.2.3 specifies that the @authority component must be
  // normalized and therefore that the port MUST be omitted if it is the default
  // port for the scheme.
  if (url.has_port() &&
      url.EffectiveIntPort() != url::DefaultPortForScheme(url.scheme())) {
    authority += ":";
    authority += url.port();
  }

  const net::structured_headers::InnerList* inner_list =
      signature_params.GetIfInnerList();
  CHECK(inner_list);

  // We should include the cookie header, but it is not available at this point
  // in time.
  // https://github.com/dickhardt/email-verification/issues/11
  std::string signature_base;
  for (const net::structured_headers::ParameterizedItem& param :
       inner_list->items) {
    const std::string* component_name = param.item.GetIfString();
    CHECK(component_name);
    std::string_view component_value;
    if (*component_name == "@method") {
      component_value = "POST";
    } else if (*component_name == "@authority") {
      component_value = authority;
    } else if (*component_name == "@path") {
      component_value = url.path();
    } else if (*component_name == "content-digest") {
      component_value = content_digest_val;
    } else if (*component_name == "signature-key") {
      component_value = signature_key_val;
    } else {
      NOTREACHED();
    }
    base::StringAppendF(&signature_base, "\"%s\": %s\n", *component_name,
                        component_value);
  }

  net::structured_headers::List list_wrapper;
  list_wrapper.push_back(std::move(signature_params));
  std::optional<std::string> serialized_params =
      net::structured_headers::SerializeList(list_wrapper);
  CHECK(serialized_params);
  // Note that per the spec, the signature-params line does not include a
  // trailing newline:
  // https://datatracker.ietf.org/doc/html/rfc9421#create-sig-input
  base::StringAppendF(&signature_base, "\"@signature-params\": %s",
                      *serialized_params);

  sdjwt::Signer http_signer = sdjwt::CreateJwtSigner(private_key);
  std::optional<std::vector<uint8_t>> signature_opt =
      std::move(http_signer).Run(signature_base);
  CHECK(signature_opt);

  return SerializeSigDictionary(net::structured_headers::ParameterizedMember(
      net::structured_headers::Item(
          net::structured_headers::Item::byte_sequence,
          base::as_string_view(*signature_opt))));
}

}  // namespace

net::HttpRequestHeaders CreateMessageSignatureHeaders(
    const GURL& url,
    std::string_view post_data,
    const crypto::keypair::PrivateKey& private_key) {
  base::Time created_time = base::Time::Now();

  std::optional<sdjwt::Jwk> public_key = sdjwt::ExportPublicKey(private_key);
  CHECK(public_key);

  std::string content_digest_val = CreateContentDigestHeader(post_data);
  std::string signature_key_val = CreateMessageSignatureKey(*public_key);
  net::structured_headers::ParameterizedMember signature_params =
      CreateMessageSignatureParams(created_time);
  std::string signature_input_val = SerializeSigDictionary(signature_params);
  std::string signature_val =
      CreateMessageSignature(url, content_digest_val, signature_key_val,
                             std::move(signature_params), private_key);

  net::HttpRequestHeaders extra_headers;
  extra_headers.SetHeader("Content-Digest", std::move(content_digest_val));
  extra_headers.SetHeader("Signature-Key", std::move(signature_key_val));
  extra_headers.SetHeader("Signature-Input", std::move(signature_input_val));
  extra_headers.SetHeader("Signature", std::move(signature_val));
  return extra_headers;
}

}  // namespace content::webid
