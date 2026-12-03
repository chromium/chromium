// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/device_trust/attestation/android/android_attestation_token_client.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/test/gtest_util.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/enterprise/connectors/device_trust/attestation/android/test/scoped_fake_attestation_token_generator.h"
#include "components/policy/core/common/policy_logger.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace enterprise_connectors {

namespace {

using TokenFuture = base::test::TestFuture<std::optional<std::vector<uint8_t>>>;

constexpr char kFailurePrefix[] = "Attestation token generation failed";

// Arbitrary 32-byte content binding hash.
std::vector<uint8_t> ContentBindingHash() {
  return std::vector<uint8_t>(32, 0xab);
}

// Returns true if any chrome://policy/logs entry contains `substring`.
bool HasPolicyLogMessage(std::string_view substring) {
  base::test::TestFuture<base::ListValue> future;
  policy::PolicyLogger::GetInstance()->GetAsList(future.GetCallback());
  base::ListValue logs = future.Take();
  for (const auto& log : logs) {
    if (!log.is_dict()) {
      continue;
    }
    const std::string* message = log.GetDict().FindString("message");
    if (message && message->find(substring) != std::string::npos) {
      return true;
    }
  }
  return false;
}

}  // namespace

class AndroidAttestationTokenClientTest : public testing::Test {
 protected:
  void SetUp() override {
    policy::PolicyLogger::GetInstance()->ResetLoggerForTesting();
  }

  void TearDown() override {
    policy::PolicyLogger::GetInstance()->ResetLoggerForTesting();
  }

  base::test::TaskEnvironment task_environment_;
  AndroidAttestationTokenClient client_;
};

// Tests that a valid token returned by Java is passed to the callback, that
// the callback runs asynchronously, and that no failure is logged.
TEST_F(AndroidAttestationTokenClientTest, GenerateTokenSuccess) {
  const std::vector<uint8_t> kToken = {0x01, 0x02, 0x03};
  ScopedFakeAttestationTokenGenerator fake_generator(
      kToken, /*error_message=*/std::nullopt);

  TokenFuture future;
  client_.GenerateToken(ContentBindingHash(), future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  EXPECT_EQ(future.Get(), kToken);
  EXPECT_FALSE(HasPolicyLogMessage(kFailurePrefix));
}

// Tests that std::nullopt is returned and logged when Java returns a null
// result object, which violates the delegate contract.
TEST_F(AndroidAttestationTokenClientTest, GenerateTokenNullResult) {
  ScopedFakeAttestationTokenGenerator fake_generator(
      /*token=*/std::nullopt, /*error_message=*/std::nullopt,
      /*return_null_result=*/true);

  TokenFuture future;
  client_.GenerateToken(ContentBindingHash(), future.GetCallback());

  EXPECT_EQ(future.Get(), std::nullopt);
  EXPECT_TRUE(HasPolicyLogMessage(
      "Attestation token generation failed: no result returned."));
}

// Tests that std::nullopt is returned when Java returns no token along with an
// error message, and that the Java error message is logged.
TEST_F(AndroidAttestationTokenClientTest, GenerateTokenErrorWithMessage) {
  ScopedFakeAttestationTokenGenerator fake_generator(/*token=*/std::nullopt,
                                                     "Token generation error");

  TokenFuture future;
  client_.GenerateToken(ContentBindingHash(), future.GetCallback());

  EXPECT_EQ(future.Get(), std::nullopt);
  EXPECT_TRUE(HasPolicyLogMessage(
      "Attestation token generation failed: Token generation error"));
}

// Tests that std::nullopt is returned when Java returns neither a token nor an
// error message, and that an unknown error is logged.
TEST_F(AndroidAttestationTokenClientTest, GenerateTokenErrorWithoutMessage) {
  ScopedFakeAttestationTokenGenerator fake_generator(
      /*token=*/std::nullopt, /*error_message=*/std::nullopt);

  TokenFuture future;
  client_.GenerateToken(ContentBindingHash(), future.GetCallback());

  EXPECT_EQ(future.Get(), std::nullopt);
  EXPECT_TRUE(HasPolicyLogMessage(
      "Attestation token generation failed with unknown error."));
}

// Tests that an empty token is treated as a failure and logged.
TEST_F(AndroidAttestationTokenClientTest, GenerateTokenEmptyToken) {
  ScopedFakeAttestationTokenGenerator fake_generator(
      std::vector<uint8_t>(), /*error_message=*/std::nullopt);

  TokenFuture future;
  client_.GenerateToken(ContentBindingHash(), future.GetCallback());

  EXPECT_EQ(future.Get(), std::nullopt);
  EXPECT_TRUE(HasPolicyLogMessage(
      "Attestation token generation failed with unknown error."));
}

// Tests that a content binding hash that is not 32 bytes long is rejected.
TEST_F(AndroidAttestationTokenClientTest, GenerateTokenInvalidHashSize) {
  EXPECT_CHECK_DEATH(
      client_.GenerateToken(std::vector<uint8_t>(31, 0xab), base::DoNothing()));
}

}  // namespace enterprise_connectors
