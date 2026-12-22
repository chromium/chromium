// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>

#include "base/base64.h"
#include "base/containers/span.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "net/base/features.h"
#include "net/base/net_errors.h"
#include "net/base/network_anonymization_key.h"
#include "net/base/test_completion_callback.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_auth_challenge_tokenizer.h"
#include "net/http/http_auth_handler_ntlm.h"
#include "net/http/http_auth_ntlm_mechanism.h"
#include "net/http/http_request_info.h"
#include "net/http/mock_allow_http_auth_preferences.h"
#include "net/log/net_log_event_type.h"
#include "net/log/net_log_source_type.h"
#include "net/log/net_log_with_source.h"
#include "net/log/test_net_log.h"
#include "net/ntlm/ntlm.h"
#include "net/ntlm/ntlm_buffer_reader.h"
#include "net/ntlm/ntlm_buffer_writer.h"
#include "net/ntlm/ntlm_constants.h"
#include "net/ntlm/ntlm_test_data.h"
#include "net/ssl/ssl_info.h"
#include "net/test/gtest_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/platform_test.h"
#include "url/gurl.h"
#include "url/scheme_host_port.h"

namespace net {

class HttpAuthHandlerNtlmPortableTest : public PlatformTest {
 public:
  // Test input value defined in [MS-NLMP] Section 4.2.1.
  HttpAuthHandlerNtlmPortableTest() {
    http_auth_preferences_ = std::make_unique<MockAllowHttpAuthPreferences>();
    // Disable NTLMv2 for this end to end test because it's not possible
    // to mock all the required dependencies for NTLMv2 from here. These
    // tests are only of the overall flow, and the detailed tests of the
    // contents of the protocol messages are in ntlm_client_unittest.cc
    http_auth_preferences_->set_ntlm_v2_enabled(false);
    factory_ = std::make_unique<HttpAuthHandlerNTLM::Factory>();
    factory_->set_http_auth_preferences(http_auth_preferences_.get());
    creds_ = AuthCredentials(
        base::StrCat({ntlm::test::kNtlmDomain, u"\\", ntlm::test::kUser}),
        ntlm::test::kPassword);
  }

  int CreateHandler(const GURL& url = GURL("https://foo.com")) {
    url::SchemeHostPort scheme_host_port(url);
    SSLInfo null_ssl_info;

    return factory_->CreateAuthHandlerFromString(
        "NTLM", HttpAuth::AUTH_SERVER, null_ssl_info, NetworkAnonymizationKey(),
        scheme_host_port, NetLogWithSource::Make(NetLogSourceType::NONE),
        nullptr, &auth_handler_);
  }

  MockAllowHttpAuthPreferences& http_auth_preferences() {
    return *http_auth_preferences_;
  }

  // Runs a full NTLM handshake up through Type 3 generation using deterministic
  // time, randomness, and hostname hooks. On OK, decodes the Type 3 payload
  // into `decoded_authenticate_msg` if non-null.
  int CompleteNtlmHandshake(base::span<const uint8_t> challenge_msg,
                            std::string* decoded_authenticate_msg,
                            const GURL& url = GURL("https://foo.com")) {
    HttpAuthNtlmMechanism::ScopedProcSetter proc_setter(
        MockGetMSTime, MockRandom, MockGetHostName);
    EXPECT_EQ(OK, CreateHandler(url));
    EXPECT_EQ(OK, GetGenerateAuthTokenResult());
    EXPECT_EQ(HttpAuth::AUTHORIZATION_RESULT_ACCEPT,
              HandleAnotherChallenge(CreateNtlmAuthHeader(challenge_msg)));

    std::string token;
    int rv = GenerateAuthToken(&token);
    if (rv == OK && decoded_authenticate_msg != nullptr) {
      EXPECT_TRUE(DecodeChallenge(token, decoded_authenticate_msg));
    }
    return rv;
  }

  // Verifies that `decoded_msg` is a Type 3 Authenticate message formatted as
  // NTLMv1 (64-byte V1 header and 24-byte LM/NTLM response fields).
  void ExpectNtlmV1AuthenticateMessage(base::span<const uint8_t> decoded_msg) {
    ntlm::NtlmBufferReader reader(decoded_msg);
    ASSERT_TRUE(reader.MatchMessageHeader(ntlm::MessageType::kAuthenticate));
    ntlm::SecurityBuffer lm_sec_buf;
    ntlm::SecurityBuffer ntlm_sec_buf;
    ASSERT_TRUE(reader.ReadSecurityBuffer(&lm_sec_buf));
    ASSERT_TRUE(reader.ReadSecurityBuffer(&ntlm_sec_buf));
    EXPECT_EQ(ntlm::kAuthenticateHeaderLenV1, lm_sec_buf.offset);
    EXPECT_EQ(ntlm::kResponseLenV1, lm_sec_buf.length);
    EXPECT_EQ(ntlm::kResponseLenV1, ntlm_sec_buf.length);
  }

  // Verifies that `decoded_msg` is a Type 3 Authenticate message formatted as
  // NTLMv2 (88-byte V2 header with MIC, zeroed 24-byte LM response, and
  // >24-byte NTLMv2 response).
  void ExpectNtlmV2AuthenticateMessage(base::span<const uint8_t> decoded_msg) {
    ntlm::NtlmBufferReader reader(decoded_msg);
    ASSERT_TRUE(reader.MatchMessageHeader(ntlm::MessageType::kAuthenticate));
    ntlm::SecurityBuffer lm_sec_buf;
    ntlm::SecurityBuffer ntlm_sec_buf;
    ASSERT_TRUE(reader.ReadSecurityBuffer(&lm_sec_buf));
    ASSERT_TRUE(reader.ReadSecurityBuffer(&ntlm_sec_buf));
    EXPECT_EQ(ntlm::kAuthenticateHeaderLenV2, lm_sec_buf.offset);
    EXPECT_EQ(ntlm::kResponseLenV1, lm_sec_buf.length);
    ntlm::NtlmBufferReader lm_reader;
    ASSERT_TRUE(reader.ReadPayloadAsBufferReader(lm_sec_buf, &lm_reader));
    EXPECT_TRUE(lm_reader.MatchZeros(ntlm::kResponseLenV1));
    EXPECT_GT(ntlm_sec_buf.length, ntlm::kResponseLenV1);
  }

  void ExpectNtlmV1OverrideNetLogCount(const RecordingNetLogObserver& observer,
                                       size_t expected_count) {
    EXPECT_EQ(
        expected_count,
        observer
            .GetEntriesWithType(NetLogEventType::AUTH_NTLM_V1_DISABLED_OVERRIDE)
            .size());
  }

  std::string CreateNtlmAuthHeader(base::span<const uint8_t> buffer) {
    std::string output = base::Base64Encode(std::string_view(
        reinterpret_cast<const char*>(buffer.data()), buffer.size()));

    return "NTLM " + output;
  }


  HttpAuth::AuthorizationResult HandleAnotherChallenge(
      const std::string& challenge) {
    HttpAuthChallengeTokenizer tokenizer(challenge);
    return GetAuthHandler()->HandleAnotherChallenge(&tokenizer);
  }

  bool DecodeChallenge(const std::string& challenge, std::string* decoded) {
    HttpAuthChallengeTokenizer tokenizer(challenge);
    return base::Base64Decode(tokenizer.base64_param(), decoded);
  }

  int GenerateAuthToken(std::string* token) {
    TestCompletionCallback callback;
    HttpRequestInfo request_info;
    return callback.GetResult(GetAuthHandler()->GenerateAuthToken(
        GetCreds(), &request_info, callback.callback(), token));
  }

  int GetGenerateAuthTokenResult() {
    std::string token;
    return GenerateAuthToken(&token);
  }

  AuthCredentials* GetCreds() { return &creds_; }

  HttpAuthHandlerNTLM* GetAuthHandler() {
    return static_cast<HttpAuthHandlerNTLM*>(auth_handler_.get());
  }

  static void MockRandom(base::span<uint8_t> output) {
    // This is set to 0xaa because the client challenge for testing in
    // [MS-NLMP] Section 4.2.1 is 8 bytes of 0xaa.
    std::ranges::fill(output, 0xaa);
  }

  static uint64_t MockGetMSTime() {
    // Tue, 23 May 2017 20:13:07 +0000
    return 131400439870000000;
  }

  static std::string MockGetHostName() { return ntlm::test::kHostnameAscii; }

 private:
  AuthCredentials creds_;
  std::unique_ptr<HttpAuthHandler> auth_handler_;
  std::unique_ptr<MockAllowHttpAuthPreferences> http_auth_preferences_;
  std::unique_ptr<HttpAuthHandlerNTLM::Factory> factory_;
};

TEST_F(HttpAuthHandlerNtlmPortableTest, SimpleConstruction) {
  ASSERT_EQ(OK, CreateHandler());
  ASSERT_TRUE(GetAuthHandler() != nullptr);
}

TEST_F(HttpAuthHandlerNtlmPortableTest, DoNotAllowDefaultCreds) {
  ASSERT_EQ(OK, CreateHandler());
  ASSERT_FALSE(GetAuthHandler()->AllowsDefaultCredentials());
}

TEST_F(HttpAuthHandlerNtlmPortableTest, AllowsExplicitCredentials) {
  ASSERT_EQ(OK, CreateHandler());
  ASSERT_TRUE(GetAuthHandler()->AllowsExplicitCredentials());
}

TEST_F(HttpAuthHandlerNtlmPortableTest, VerifyType1Message) {
  ASSERT_EQ(OK, CreateHandler());

  std::string token;
  ASSERT_EQ(OK, GenerateAuthToken(&token));
  // The type 1 message generated is always the same. The only variable
  // part of the message is the flags and this implementation always offers
  // the same set of flags.
  ASSERT_EQ("NTLM TlRMTVNTUAABAAAAB4IIAAAAAAAgAAAAAAAAACAAAAA=", token);
}

TEST_F(HttpAuthHandlerNtlmPortableTest, EmptyTokenFails) {
  ASSERT_EQ(OK, CreateHandler());
  ASSERT_EQ(OK, GetGenerateAuthTokenResult());

  // The encoded token for a type 2 message can't be empty.
  ASSERT_EQ(HttpAuth::AUTHORIZATION_RESULT_REJECT,
            HandleAnotherChallenge("NTLM"));
}

TEST_F(HttpAuthHandlerNtlmPortableTest, InvalidBase64Encoding) {
  ASSERT_EQ(OK, CreateHandler());
  ASSERT_EQ(OK, GetGenerateAuthTokenResult());

  // Token isn't valid base64.
  ASSERT_EQ(HttpAuth::AUTHORIZATION_RESULT_INVALID,
            HandleAnotherChallenge("NTLM !!!!!!!!!!!!!"));
}

TEST_F(HttpAuthHandlerNtlmPortableTest, CantChangeSchemeMidway) {
  ASSERT_EQ(OK, CreateHandler());
  ASSERT_EQ(OK, GetGenerateAuthTokenResult());

  // Can't switch to a different auth scheme in the middle of the process.
  ASSERT_EQ(HttpAuth::AUTHORIZATION_RESULT_INVALID,
            HandleAnotherChallenge("Negotiate SSdtIG5vdCBhIHJlYWwgdG9rZW4h"));
}

// Verifies that with kDisableNtlmV1 disabled and NtlmV2Enabled=false, a full
// NTLMv1 challenge produces the exact MS-NLMP spec NTLMv1 response without
// emitting an override NetLog event.
TEST_F(HttpAuthHandlerNtlmPortableTest, NtlmV1AuthenticationSuccess) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(features::kDisableNtlmV1);

  RecordingNetLogObserver net_log_observer;
  std::string decoded;
  ASSERT_EQ(OK, CompleteNtlmHandshake(ntlm::test::kChallengeMsgV1, &decoded));

  ASSERT_EQ(std::size(ntlm::test::kExpectedAuthenticateMsgSpecResponseV1),
            decoded.size());
  ASSERT_EQ(
      base::as_byte_span(decoded),
      base::as_byte_span(ntlm::test::kExpectedAuthenticateMsgSpecResponseV1));
  ExpectNtlmV1OverrideNetLogCount(net_log_observer, 0u);
}

// Verifies that with kDisableNtlmV1 disabled, a minimal 32-byte NTLMv1-only
// challenge still succeeds with an NTLMv1 Authenticate response.
TEST_F(HttpAuthHandlerNtlmPortableTest,
       NtlmV1MinimalChallengeSuccessWhenFlagDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(features::kDisableNtlmV1);

  RecordingNetLogObserver net_log_observer;
  std::string decoded;
  ASSERT_EQ(OK,
            CompleteNtlmHandshake(base::span(ntlm::test::kMinChallengeMessage)
                                      .first<ntlm::kMinChallengeHeaderLen>(),
                                  &decoded));

  ExpectNtlmV1AuthenticateMessage(base::as_byte_span(decoded));
  ExpectNtlmV1OverrideNetLogCount(net_log_observer, 0u);
}

// Verifies that enabling kDisableNtlmV1 rejects a minimal 32-byte NTLMv1
// challenge because forcing NTLMv2 requires the 8 reserved header bytes.
TEST_F(HttpAuthHandlerNtlmPortableTest,
       NtlmV1DisabledRejectsMinimalV1Challenge) {
  base::test::ScopedFeatureList scoped_feature_list(features::kDisableNtlmV1);

  RecordingNetLogObserver net_log_observer;
  EXPECT_EQ(ERR_UNEXPECTED,
            CompleteNtlmHandshake(base::span(ntlm::test::kMinChallengeMessage)
                                      .first<ntlm::kMinChallengeHeaderLen>(),
                                  /*decoded_authenticate_msg=*/nullptr));
  ExpectNtlmV1OverrideNetLogCount(net_log_observer, 1u);
}

// Verifies that enabling kDisableNtlmV1 forces an NTLMv2 response even when the
// preference sets NtlmV2Enabled=false and the server sends a V1-style
// challenge.
TEST_F(HttpAuthHandlerNtlmPortableTest,
       NtlmV1DisabledForcesNtlmV2ForV1Challenge) {
  base::test::ScopedFeatureList scoped_feature_list(features::kDisableNtlmV1);

  RecordingNetLogObserver net_log_observer;
  std::string decoded;
  ASSERT_EQ(OK, CompleteNtlmHandshake(ntlm::test::kChallengeMsgV1, &decoded));

  EXPECT_NE(
      base::as_byte_span(decoded),
      base::as_byte_span(ntlm::test::kExpectedAuthenticateMsgSpecResponseV1));
  ExpectNtlmV2AuthenticateMessage(base::as_byte_span(decoded));
  ExpectNtlmV1OverrideNetLogCount(net_log_observer, 1u);
}

// Verifies that enabling kDisableNtlmV1 overrides NtlmV2Enabled=false to
// produce the exact MS-NLMP spec NTLMv2 response and logs the override event.
TEST_F(HttpAuthHandlerNtlmPortableTest,
       NtlmV1DisabledForcesNtlmV2ForV2Challenge) {
  base::test::ScopedFeatureList scoped_feature_list(features::kDisableNtlmV1);

  RecordingNetLogObserver net_log_observer;
  std::string decoded;
  ASSERT_EQ(OK, CompleteNtlmHandshake(ntlm::test::kChallengeMsgFromSpecV2,
                                      &decoded, GURL("https://server")));

  ASSERT_EQ(
      std::size(ntlm::test::kExpectedAuthenticateMsgEmptyChannelBindingsV2),
      decoded.size());
  EXPECT_EQ(base::as_byte_span(decoded),
            base::as_byte_span(
                ntlm::test::kExpectedAuthenticateMsgEmptyChannelBindingsV2));
  ExpectNtlmV1OverrideNetLogCount(net_log_observer, 1u);
}

// Verifies that when NtlmV2Enabled is already true, enabling kDisableNtlmV1
// succeeds with NTLMv2 without emitting an override NetLog event.
TEST_F(HttpAuthHandlerNtlmPortableTest,
       NtlmV1DisabledDoesNotLogOverrideWhenNtlmV2Enabled) {
  base::test::ScopedFeatureList scoped_feature_list(features::kDisableNtlmV1);
  http_auth_preferences().set_ntlm_v2_enabled(true);

  RecordingNetLogObserver net_log_observer;
  std::string decoded;
  ASSERT_EQ(OK, CompleteNtlmHandshake(ntlm::test::kChallengeMsgFromSpecV2,
                                      &decoded, GURL("https://server")));

  EXPECT_EQ(base::as_byte_span(decoded),
            base::as_byte_span(
                ntlm::test::kExpectedAuthenticateMsgEmptyChannelBindingsV2));
  ExpectNtlmV1OverrideNetLogCount(net_log_observer, 0u);
}

}  // namespace net
