// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_transport_session_util.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/types/expected.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/stream_transport/transport_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/browser_actuator/public/features.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/transport_service.h"
#include "components/stream_transport/public/transport_session.h"
#include "components/stream_transport/test_support/mock_transport_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace glic {
namespace {

using ::stream_transport::MockTransportService;
using ::testing::_;
using ::testing::Eq;
using ::testing::NiceMock;
using ::testing::Return;

class MockTransportSession : public stream_transport::TransportSession {
 public:
  MockTransportSession() = default;
  ~MockTransportSession() override = default;

  MOCK_METHOD(std::string_view, GetSessionId, (), (const, override));
  MOCK_METHOD(
      (base::expected<void, stream_transport::SendUpstreamMessageError>),
      SendUpstreamMessage,
      (stream_transport::PayloadType payload_type,
       const google::protobuf::MessageLite& message),
      (override));
  MOCK_METHOD(void,
              OnWakeMessage,
              (stream_transport::PayloadType payload_type,
               std::string_view serialized_payload),
              (override));
  MOCK_METHOD(void, Close, (), (override));
};

std::unique_ptr<KeyedService> BuildMockTransportService(
    NiceMock<MockTransportService>** out_service,
    content::BrowserContext* context) {
  auto service = std::make_unique<NiceMock<MockTransportService>>();
  *out_service = service.get();
  return service;
}

std::unique_ptr<TestingProfile> BuildRegularProfile(
    NiceMock<MockTransportService>** out_service) {
  TestingProfile::Builder builder;
  if (out_service) {
    builder.AddTestingFactory(
        stream_transport::TransportServiceFactory::GetInstance(),
        base::BindRepeating(&BuildMockTransportService, out_service));
  }
  std::unique_ptr<TestingProfile> profile =
      IdentityTestEnvironmentProfileAdaptor::
          CreateProfileForIdentityTestEnvironment(builder);
  if (out_service) {
    // TransportServiceFactory is lazily created; instantiate the mock
    // explicitly rather than relying on unrelated profile-init callers.
    stream_transport::TransportServiceFactory::GetForProfile(profile.get());
  }
  return profile;
}

std::unique_ptr<TestingProfile> BuildSignedInProfile(
    NiceMock<MockTransportService>** out_service) {
  std::unique_ptr<TestingProfile> profile = BuildRegularProfile(out_service);
  IdentityTestEnvironmentProfileAdaptor adaptor(profile.get());
  adaptor.identity_test_env()->MakePrimaryAccountAvailable(
      "user@example.com", signin::ConsentLevel::kSignin);
  return profile;
}

class GlicTransportSessionUtilTest : public testing::Test {
 protected:
  void InitFeatures(
      const std::vector<base::test::FeatureRef>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features = {}) {
    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);
    task_environment_.emplace();
  }

 private:
  // Declare `scoped_feature_list_` before `task_environment_` so feature list
  // initialization and teardown strictly bracket ThreadPool lifetime.
  base::test::ScopedFeatureList scoped_feature_list_;
  std::optional<content::BrowserTaskEnvironment> task_environment_;
};

TEST_F(GlicTransportSessionUtilTest,
       WakeTransportSessionWakesNewSessionWithoutExperimentalTriggering) {
  InitFeatures(
      /*enabled_features=*/{browser_actuator::kBrowserActuator,
                            features::kGlicExperimentalTriggering},
      /*disabled_features=*/{
          browser_actuator::
              kEnableBrowserActuatorForGlicExperimentalTriggering});

  NiceMock<MockTransportService>* mock_service = nullptr;
  std::unique_ptr<TestingProfile> profile = BuildSignedInProfile(&mock_service);
  ASSERT_NE(mock_service, nullptr);

  MockTransportSession mock_session;
  EXPECT_CALL(*mock_service,
              WakeSession("session_abc_123",
                          stream_transport::InitIngressSource::kGlic))
      .WillOnce(Return(&mock_session));
  EXPECT_CALL(mock_session, OnWakeMessage(_, _)).Times(0);

  base::expected<void, WakeTransportSessionErrorReason> result =
      WakeTransportSessionForGlic(profile.get(), "session_abc_123");
  EXPECT_TRUE(result.has_value());
}

TEST_F(GlicTransportSessionUtilTest,
       WakeTransportSessionSkipsExperimentalTriggeringWhenProviderDisallows) {
  InitFeatures(
      /*enabled_features=*/
      {browser_actuator::kBrowserActuator,
       browser_actuator::kEnableBrowserActuatorForGlicExperimentalTriggering},
      /*disabled_features=*/{features::kGlicExperimentalTriggering});

  NiceMock<MockTransportService>* mock_service = nullptr;
  std::unique_ptr<TestingProfile> profile = BuildSignedInProfile(&mock_service);
  ASSERT_NE(mock_service, nullptr);

  MockTransportSession mock_session;
  EXPECT_CALL(*mock_service,
              WakeSession("session_provider_off",
                          stream_transport::InitIngressSource::kGlic))
      .WillOnce(Return(&mock_session));
  EXPECT_CALL(mock_session, OnWakeMessage(_, _)).Times(0);

  base::expected<void, WakeTransportSessionErrorReason> result =
      WakeTransportSessionForGlic(profile.get(), "session_provider_off");
  EXPECT_TRUE(result.has_value());
}

TEST_F(GlicTransportSessionUtilTest,
       WakeTransportSessionDispatchesExperimentalTriggeringWhenEnabled) {
  InitFeatures(
      /*enabled_features=*/
      {browser_actuator::kBrowserActuator,
       features::kGlicExperimentalTriggering,
       browser_actuator::kEnableBrowserActuatorForGlicExperimentalTriggering});

  NiceMock<MockTransportService>* mock_service = nullptr;
  std::unique_ptr<TestingProfile> profile = BuildSignedInProfile(&mock_service);
  ASSERT_NE(mock_service, nullptr);

  MockTransportSession mock_session;
  EXPECT_CALL(*mock_service,
              WakeSession("session_trigger_456",
                          stream_transport::InitIngressSource::kGlic))
      .WillOnce(Return(&mock_session));
  EXPECT_CALL(
      mock_session,
      OnWakeMessage(stream_transport::PayloadType::kExperimentalTriggering,
                    Eq("")))
      .Times(1);

  base::expected<void, WakeTransportSessionErrorReason> result =
      WakeTransportSessionForGlic(profile.get(), "session_trigger_456");
  EXPECT_TRUE(result.has_value());
}

TEST_F(GlicTransportSessionUtilTest,
       WakeTransportSessionIsIdempotentWhenSessionAlreadyActive) {
  InitFeatures(
      /*enabled_features=*/
      {browser_actuator::kBrowserActuator,
       features::kGlicExperimentalTriggering,
       browser_actuator::kEnableBrowserActuatorForGlicExperimentalTriggering});

  std::unique_ptr<TestingProfile> profile = BuildSignedInProfile(nullptr);
  stream_transport::TransportService* transport_service =
      stream_transport::TransportServiceFactory::GetForProfile(profile.get());
  ASSERT_NE(transport_service, nullptr);

  base::expected<void, WakeTransportSessionErrorReason> first =
      WakeTransportSessionForGlic(profile.get(), "already_active_session");
  EXPECT_TRUE(first.has_value());
  stream_transport::TransportSession* session =
      transport_service->GetSession("already_active_session");
  ASSERT_NE(session, nullptr);

  base::expected<void, WakeTransportSessionErrorReason> second =
      WakeTransportSessionForGlic(profile.get(), "already_active_session");
  EXPECT_TRUE(second.has_value());
  EXPECT_EQ(transport_service->GetSession("already_active_session"), session);
}

TEST_F(GlicTransportSessionUtilTest, WakeTransportSessionValidatesSessionId) {
  InitFeatures(
      /*enabled_features=*/{browser_actuator::kBrowserActuator},
      /*disabled_features=*/{
          browser_actuator::
              kEnableBrowserActuatorForGlicExperimentalTriggering});

  NiceMock<MockTransportService>* mock_service = nullptr;
  std::unique_ptr<TestingProfile> profile = BuildSignedInProfile(&mock_service);
  ASSERT_NE(mock_service, nullptr);

  const std::string max_session_id(stream_transport::kMaxSessionIdLength, 'a');
  MockTransportSession mock_session;
  EXPECT_CALL(
      *mock_service,
      WakeSession(max_session_id, stream_transport::InitIngressSource::kGlic))
      .WillOnce(Return(&mock_session));
  base::expected<void, WakeTransportSessionErrorReason> ok_result =
      WakeTransportSessionForGlic(profile.get(), max_session_id);
  EXPECT_TRUE(ok_result.has_value());

  const std::string too_long_id(stream_transport::kMaxSessionIdLength + 1, 'a');
  EXPECT_CALL(*mock_service, WakeSession(_, _)).Times(0);
  for (std::string_view bad_id :
       {std::string_view(""), std::string_view(too_long_id),
        std::string_view("has space"), std::string_view("has\ttab"),
        std::string_view("has\nnewline"),
        std::string_view("has\x7f"
                         "del"),
        std::string_view("has\x80utf8")}) {
    SCOPED_TRACE(bad_id);
    base::expected<void, WakeTransportSessionErrorReason> result =
        WakeTransportSessionForGlic(profile.get(), bad_id);
    EXPECT_EQ(result, base::unexpected(
                          WakeTransportSessionErrorReason::kInvalidArguments));
  }
}

TEST_F(GlicTransportSessionUtilTest,
       WakeTransportSessionReturnsExecutionFailedWhenWakeSessionReturnsNull) {
  InitFeatures(/*enabled_features=*/{browser_actuator::kBrowserActuator});

  NiceMock<MockTransportService>* mock_service = nullptr;
  std::unique_ptr<TestingProfile> profile = BuildSignedInProfile(&mock_service);
  ASSERT_NE(mock_service, nullptr);

  EXPECT_CALL(
      *mock_service,
      WakeSession("session_err", stream_transport::InitIngressSource::kGlic))
      .WillOnce(Return(nullptr));
  base::expected<void, WakeTransportSessionErrorReason> res =
      WakeTransportSessionForGlic(profile.get(), "session_err");
  EXPECT_EQ(
      res, base::unexpected(WakeTransportSessionErrorReason::kExecutionFailed));
}

TEST_F(GlicTransportSessionUtilTest,
       WakeTransportSessionRejectsSignedOutRegularProfile) {
  InitFeatures(/*enabled_features=*/{browser_actuator::kBrowserActuator});

  NiceMock<MockTransportService>* mock_service = nullptr;
  std::unique_ptr<TestingProfile> profile = BuildRegularProfile(&mock_service);
  ASSERT_NE(mock_service, nullptr);

  EXPECT_CALL(*mock_service, WakeSession(_, _)).Times(0);

  base::expected<void, WakeTransportSessionErrorReason> result =
      WakeTransportSessionForGlic(profile.get(), "session_signed_out");
  EXPECT_EQ(result, base::unexpected(
                        WakeTransportSessionErrorReason::kExecutionFailed));
}

TEST_F(GlicTransportSessionUtilTest,
       WakeTransportSessionFailsWhenTransportServiceUnavailable) {
  InitFeatures(/*enabled_features=*/{},
               /*disabled_features=*/{browser_actuator::kBrowserActuator});

  std::unique_ptr<TestingProfile> profile = BuildSignedInProfile(nullptr);
  base::expected<void, WakeTransportSessionErrorReason> result =
      WakeTransportSessionForGlic(profile.get(), "session_disabled");
  EXPECT_EQ(result, base::unexpected(
                        WakeTransportSessionErrorReason::kExecutionFailed));

  // Session ID validation runs before looking up `TransportService`, so
  // invalid arguments still report `kInvalidArguments` when the service is
  // unavailable.
  EXPECT_EQ(
      WakeTransportSessionForGlic(profile.get(), ""),
      base::unexpected(WakeTransportSessionErrorReason::kInvalidArguments));
}

TEST_F(GlicTransportSessionUtilTest,
       WakeTransportSessionFailsForNullAndOffTheRecordProfiles) {
  InitFeatures(/*enabled_features=*/{browser_actuator::kBrowserActuator});

  base::expected<void, WakeTransportSessionErrorReason> null_result =
      WakeTransportSessionForGlic(nullptr, "session_null_profile");
  EXPECT_EQ(
      null_result,
      base::unexpected(WakeTransportSessionErrorReason::kExecutionFailed));

  std::unique_ptr<TestingProfile> profile = BuildSignedInProfile(nullptr);
  Profile* otr_profile = profile->GetOffTheRecordProfile(
      Profile::OTRProfileID::PrimaryID(), /*create_if_needed=*/true);
  base::expected<void, WakeTransportSessionErrorReason> otr_result =
      WakeTransportSessionForGlic(otr_profile, "session_otr_profile");
  EXPECT_EQ(otr_result, base::unexpected(
                            WakeTransportSessionErrorReason::kExecutionFailed));
}

}  // namespace
}  // namespace glic
