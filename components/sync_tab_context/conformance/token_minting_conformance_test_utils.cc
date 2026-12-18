// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_tab_context/conformance/token_minting_conformance_test_utils.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/base_paths.h"
#include "base/check.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/path_service.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/test_proto_loader.h"
#include "base/threading/thread_restrictions.h"
#include "components/sync/protocol/tab_context_container_access_token.pb.h"
#include "components/sync_tab_context/conformance/token_minting_conformance_test.pb.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/tink/src/tink/aead.h"
#include "third_party/tink/src/tink/aead/config_2026.h"
#include "third_party/tink/src/tink/insecure_secret_key_access.h"
#include "third_party/tink/src/tink/keyset_handle.h"
#include "third_party/tink/src/tink/proto_keyset_format.h"

namespace sync_tab_context {

TokenMintingConformanceTestSuite LoadTokenMintingConformanceTestSuite() {
  static constexpr base::FilePath::CharType kDescriptorRelativePath[] =
      FILE_PATH_LITERAL(
          "components/sync_tab_context/conformance/"
          "token_minting_conformance_test.descriptor");
  static constexpr base::FilePath::CharType kVectorsRelativePath[] =
      FILE_PATH_LITERAL(
          "components/sync_tab_context/conformance/"
          "token_minting_conformance_tests.textproto");
  static constexpr char kSuiteTypeName[] =
      "sync_tab_context.TokenMintingConformanceTestSuite";

  base::ScopedAllowBlockingForTesting allow_blocking;
  const base::FilePath descriptor_path =
      base::PathService::CheckedGet(base::DIR_GEN_TEST_DATA_ROOT)
          .Append(kDescriptorRelativePath);
  const base::FilePath vectors_path =
      base::PathService::CheckedGet(base::DIR_SRC_TEST_DATA_ROOT)
          .Append(kVectorsRelativePath);

  std::string proto_text;
  CHECK(base::ReadFileToString(vectors_path, &proto_text))
      << "Failed to read conformance vectors from " << vectors_path;

  base::TestProtoLoader loader(descriptor_path, kSuiteTypeName);
  std::string serialized_suite;
  loader.ParseFromText(proto_text, serialized_suite);

  TokenMintingConformanceTestSuite suite;
  CHECK(suite.ParseFromString(serialized_suite))
      << "Failed to parse serialized conformance test suite";
  return suite;
}

std::optional<std::string> SerializeConformanceServerResponse(
    const TokenMintingConformanceTestCase::Input& input) {
  switch (input.server_response_case()) {
    case TokenMintingConformanceTestCase::Input::kEphemeralKey:
      return input.ephemeral_key().SerializeAsString();
    case TokenMintingConformanceTestCase::Input::kRawCorruptResponseBytes:
      return input.raw_corrupt_response_bytes();
    case TokenMintingConformanceTestCase::Input::SERVER_RESPONSE_NOT_SET:
      return std::nullopt;
  }
}

testing::AssertionResult VerifyConformanceTokenResult(
    std::optional<std::string_view> minted_token,
    const TokenMintingConformanceTestCase::Expectation& expectation) {
  if (expectation.has_failure()) {
    if (minted_token.has_value()) {
      return testing::AssertionFailure()
             << "Expected token minting to fail, but got "
             << minted_token->size() << " bytes";
    }
    return testing::AssertionSuccess();
  }

  CHECK(expectation.has_success())
      << "Conformance test case missing expectation outcome";
  const TokenMintingConformanceTestCase::Expectation::Success& success =
      expectation.success();

  if (!minted_token.has_value()) {
    return testing::AssertionFailure()
           << "Expected a minted token, but got std::nullopt";
  }

  if (success.has_exact_token()) {
    if (*minted_token != success.exact_token()) {
      return testing::AssertionFailure()
             << "Unexpected token bytes: got " << base::HexEncode(*minted_token)
             << ", expected " << base::HexEncode(success.exact_token());
    }
    return testing::AssertionSuccess();
  }

  CHECK(success.has_decrypted_token())
      << "Conformance test case missing success matcher";
  const TokenMintingConformanceTestCase::Expectation::Success::DecryptedToken&
      expected = success.decrypted_token();

  sync_pb::TabContextContainerAccessToken token;
  if (!token.ParseFromString(*minted_token)) {
    return testing::AssertionFailure()
           << "Failed to parse minted TabContextContainerAccessToken";
  }

  if (!token.has_name() || token.name() != expected.token_name()) {
    return testing::AssertionFailure()
           << "Unexpected token name: got \"" << token.name()
           << "\", expected \"" << expected.token_name() << "\"";
  }

  if (token.has_expire_time() != expected.has_token_expire_time()) {
    return testing::AssertionFailure()
           << "Unexpected expire_time presence: got " << token.has_expire_time()
           << ", expected " << expected.has_token_expire_time();
  }
  if (expected.has_token_expire_time() &&
      (token.expire_time().seconds() !=
           expected.token_expire_time().seconds() ||
       token.expire_time().nanos() != expected.token_expire_time().nanos())) {
    return testing::AssertionFailure()
           << "Unexpected expire_time: got (" << token.expire_time().seconds()
           << "s, " << token.expire_time().nanos() << "ns), expected ("
           << expected.token_expire_time().seconds() << "s, "
           << expected.token_expire_time().nanos() << "ns)";
  }

  if (!token.has_encrypted_payload() || token.encrypted_payload().empty()) {
    return testing::AssertionFailure()
           << "Minted token has missing or empty encrypted_payload";
  }

  // `auto` avoids naming StatusOr, which is banned by Chromium presubmit.
  auto keyset_handle = crypto::tink::ParseKeysetFromProtoKeysetFormat(
      expected.payload_decryption_key(),
      crypto::tink::InsecureSecretKeyAccess::Get());
  CHECK(keyset_handle.ok())
      << "Invalid payload_decryption_key in test expectation: "
      << keyset_handle.status();
  std::unique_ptr<crypto::tink::Aead> aead =
      keyset_handle
          ->GetPrimitive<crypto::tink::Aead>(crypto::tink::ConfigAead2026())
          .value();

  // `auto` avoids naming StatusOr, which is banned by Chromium presubmit.
  auto decrypted_bytes =
      aead->Decrypt(token.encrypted_payload(), /*associated_data=*/"");
  if (!decrypted_bytes.ok()) {
    return testing::AssertionFailure()
           << "Failed to decrypt encrypted_payload with empty AAD: "
           << decrypted_bytes.status();
  }

  sync_pb::TabContextContainerAccessToken::Payload payload;
  if (!payload.ParseFromString(*decrypted_bytes)) {
    return testing::AssertionFailure()
           << "Failed to parse decrypted Payload proto";
  }

  if (payload.has_deprecated_container_key()) {
    return testing::AssertionFailure()
           << "Decrypted payload unexpectedly set deprecated_container_key";
  }

  const sync_pb::TabContextContainerAccessToken::Payload& expected_payload =
      expected.decrypted_payload();
  if (!payload.has_container_key() ||
      payload.container_key() != expected_payload.container_key()) {
    return testing::AssertionFailure()
           << "Unexpected payload container_key: got "
           << base::HexEncode(payload.container_key()) << ", expected "
           << base::HexEncode(expected_payload.container_key());
  }

  if (!payload.has_obfuscated_gaia_id() ||
      payload.obfuscated_gaia_id() != expected_payload.obfuscated_gaia_id()) {
    return testing::AssertionFailure()
           << "Unexpected payload obfuscated_gaia_id: got \""
           << payload.obfuscated_gaia_id() << "\", expected \""
           << expected_payload.obfuscated_gaia_id() << "\"";
  }

  if (!payload.has_container_id() ||
      payload.container_id() != expected_payload.container_id()) {
    return testing::AssertionFailure()
           << "Unexpected payload container_id: got \""
           << payload.container_id() << "\", expected \""
           << expected_payload.container_id() << "\"";
  }

  return testing::AssertionSuccess();
}

}  // namespace sync_tab_context
