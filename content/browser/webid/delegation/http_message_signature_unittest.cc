// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/webid/delegation/http_message_signature.h"

#include <optional>
#include <string>

#include "base/base64.h"
#include "base/strings/string_util.h"
#include "crypto/hash.h"
#include "crypto/keypair.h"
#include "net/http/http_request_headers.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace content::webid {

TEST(HttpMessageSignatureTest, CreatesSignatureHeaders) {
  const GURL endpoint("https://issuer.example/issue");
  const std::string post_data = R"({"format":"hvt+jwt"})";
  crypto::keypair::PrivateKey private_key =
      crypto::keypair::PrivateKey::GenerateEcP256();

  net::HttpRequestHeaders headers =
      CreateMessageSignatureHeaders(endpoint, post_data, private_key);

  // The content digest is the SHA-256 of the body.
  EXPECT_EQ(
      headers.GetHeader("Content-Digest"),
      "sha-256=:" + base::Base64Encode(crypto::hash::Sha256(post_data)) + ":");

  // The signature key carries the public key with the `hwk` scheme, and its
  // fully specified algorithm.
  std::optional<std::string> signature_key = headers.GetHeader("Signature-Key");
  ASSERT_TRUE(signature_key);
  EXPECT_TRUE(base::StartsWith(*signature_key, "sig=hwk;"));
  EXPECT_NE(signature_key->find(R"(alg="ES256")"), std::string::npos);
  EXPECT_EQ(signature_key->find("d="), std::string::npos);

  // The signature covers the method, the authority, the path, the content
  // digest, and the signature key.
  std::optional<std::string> signature_input =
      headers.GetHeader("Signature-Input");
  ASSERT_TRUE(signature_input);
  EXPECT_TRUE(base::StartsWith(
      *signature_input,
      R"(sig=("@method" "@authority" "@path" "content-digest" )"
      R"("signature-key");created=)"));

  std::optional<std::string> signature = headers.GetHeader("Signature");
  ASSERT_TRUE(signature);
  EXPECT_TRUE(base::StartsWith(*signature, "sig=:"));
}

}  // namespace content::webid
