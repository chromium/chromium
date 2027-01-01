// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_transport_session_util.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/prefs/browser_prefs.h"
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
#include "components/sync_preferences/testing_pref_service_syncable.h"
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
      /*enabled_features=*/{features::kGlicWakeTransportSession,
                            browser_actuator::kBrowserActuator,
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

  EXPECT_TRUE(WakeTransportSessionForGlic(*profile, "session_abc_123"));
}

TEST_F(GlicTransportSessionUtilTest,
       WakeTransportSessionSkipsExperimentalTriggeringWhenProviderDisallows) {
  InitFeatures(
      /*enabled_features=*/
      {features::kGlicWakeTransportSession, browser_actuator::kBrowserActuator,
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

  EXPECT_TRUE(WakeTransportSessionForGlic(*profile, "session_provider_off"));
}

TEST_F(GlicTransportSessionUtilTest,
       WakeTransportSessionDispatchesExperimentalTriggeringWhenEnabled) {
  InitFeatures(
      /*enabled_features=*/
      {features::kGlicWakeTransportSession, browser_actuator::kBrowserActuator,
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

  EXPECT_TRUE(WakeTransportSessionForGlic(*profile, "session_trigger_456"));
}

TEST_F(GlicTransportSessionUtilTest,
       WakeTransportSessionIsIdempotentWhenSessionAlreadyActive) {
  InitFeatures(
      /*enabled_features=*/
      {features::kGlicWakeTransportSession, browser_actuator::kBrowserActuator,
       features::kGlicExperimentalTriggering,
       browser_actuator::kEnableBrowserActuatorForGlicExperimentalTriggering});

  std::unique_ptr<TestingProfile> profile = BuildSignedInProfile(nullptr);
  stream_transport::TransportService* transport_service =
      stream_transport::TransportServiceFactory::GetForProfile(profile.get());
  ASSERT_NE(transport_service, nullptr);

  EXPECT_TRUE(WakeTransportSessionForGlic(*profile, "already_active_session"));
  stream_transport::TransportSession* session =
      transport_service->GetSession("already_active_session");
  ASSERT_NE(session, nullptr);

  EXPECT_TRUE(WakeTransportSessionForGlic(*profile, "already_active_session"));
  EXPECT_EQ(transport_service->GetSession("already_active_session"), session);
}

TEST_F(GlicTransportSessionUtilTest,
       WakeTransportSessionForwardsOpaqueSessionId) {
  InitFeatures(
      /*enabled_features=*/{features::kGlicWakeTransportSession,
                            browser_actuator::kBrowserActuator},
      /*disabled_features=*/{
          browser_actuator::
              kEnableBrowserActuatorForGlicExperimentalTriggering});

  NiceMock<MockTransportService>* mock_service = nullptr;
  std::unique_ptr<TestingProfile> profile = BuildSignedInProfile(&mock_service);
  ASSERT_NE(mock_service, nullptr);

  MockTransportSession mock_session;
  EXPECT_CALL(*mock_service,
              WakeSession("opaque-session with spaces",
                          stream_transport::InitIngressSource::kGlic))
      .WillOnce(Return(&mock_session));
  EXPECT_TRUE(
      WakeTransportSessionForGlic(*profile, "opaque-session with spaces"));
}

TEST_F(GlicTransportSessionUtilTest,
       WakeTransportSessionReturnsExecutionFailedWhenWakeSessionReturnsNull) {
  InitFeatures(/*enabled_features=*/{features::kGlicWakeTransportSession,
                                     browser_actuator::kBrowserActuator});

  NiceMock<MockTransportService>* mock_service = nullptr;
  std::unique_ptr<TestingProfile> profile = BuildSignedInProfile(&mock_service);
  ASSERT_NE(mock_service, nullptr);

  EXPECT_CALL(
      *mock_service,
      WakeSession("session_err", stream_transport::InitIngressSource::kGlic))
      .WillOnce(Return(nullptr));
  EXPECT_FALSE(WakeTransportSessionForGlic(*profile, "session_err"));
}

TEST_F(GlicTransportSessionUtilTest,
       WakeTransportSessionRejectsSignedOutRegularProfile) {
  InitFeatures(/*enabled_features=*/{features::kGlicWakeTransportSession,
                                     browser_actuator::kBrowserActuator});

  NiceMock<MockTransportService>* mock_service = nullptr;
  std::unique_ptr<TestingProfile> profile = BuildRegularProfile(&mock_service);
  ASSERT_NE(mock_service, nullptr);

  EXPECT_CALL(*mock_service, WakeSession(_, _)).Times(0);

  EXPECT_FALSE(WakeTransportSessionForGlic(*profile, "session_signed_out"));
}

TEST_F(GlicTransportSessionUtilTest,
       WakeTransportSessionFailsWhenBrowserActuatorDisabled) {
  InitFeatures(/*enabled_features=*/{features::kGlicWakeTransportSession},
               /*disabled_features=*/{browser_actuator::kBrowserActuator});

  std::unique_ptr<TestingProfile> profile = BuildSignedInProfile(nullptr);
  EXPECT_FALSE(CanWakeTransportSessionForGlic(*profile));
  EXPECT_FALSE(WakeTransportSessionForGlic(*profile, "session_disabled"));
}

TEST_F(GlicTransportSessionUtilTest,
       WakeTransportSessionFailsWhenTransportServiceUnavailable) {
  InitFeatures(/*enabled_features=*/{features::kGlicWakeTransportSession,
                                     browser_actuator::kBrowserActuator});

  TestingProfile::Builder builder;
  builder.AddTestingFactory(
      stream_transport::TransportServiceFactory::GetInstance(),
      base::BindRepeating(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return nullptr;
          }));
  std::unique_ptr<TestingProfile> profile =
      IdentityTestEnvironmentProfileAdaptor::
          CreateProfileForIdentityTestEnvironment(builder);
  IdentityTestEnvironmentProfileAdaptor adaptor(profile.get());
  adaptor.identity_test_env()->MakePrimaryAccountAvailable(
      "user@example.com", signin::ConsentLevel::kSignin);

  ASSERT_TRUE(CanWakeTransportSessionForGlic(*profile));
  ASSERT_EQ(
      stream_transport::TransportServiceFactory::GetForProfile(profile.get()),
      nullptr);
  EXPECT_FALSE(WakeTransportSessionForGlic(*profile, "session_no_service"));
}

TEST_F(GlicTransportSessionUtilTest,
       WakeTransportSessionFailsWhenGlicWakeTransportSessionDisabled) {
  InitFeatures(/*enabled_features=*/{browser_actuator::kBrowserActuator},
               /*disabled_features=*/{features::kGlicWakeTransportSession});

  NiceMock<MockTransportService>* mock_service = nullptr;
  std::unique_ptr<TestingProfile> profile = BuildSignedInProfile(&mock_service);
  ASSERT_NE(mock_service, nullptr);
  EXPECT_FALSE(CanWakeTransportSessionForGlic(*profile));
  EXPECT_CALL(*mock_service, WakeSession(_, _)).Times(0);

  EXPECT_FALSE(WakeTransportSessionForGlic(*profile, "session_flag_disabled"));
}

TEST_F(GlicTransportSessionUtilTest,
       WakeTransportSessionFailsForOffTheRecordProfile) {
  InitFeatures(/*enabled_features=*/{features::kGlicWakeTransportSession,
                                     browser_actuator::kBrowserActuator});

  std::unique_ptr<TestingProfile> profile = BuildSignedInProfile(nullptr);
  Profile* otr_profile = profile->GetOffTheRecordProfile(
      Profile::OTRProfileID::PrimaryID(), /*create_if_needed=*/true);
  EXPECT_FALSE(
      WakeTransportSessionForGlic(*otr_profile, "session_otr_profile"));
}

TEST_F(GlicTransportSessionUtilTest, WakeTransportSessionRejectsGeicProfile) {
  InitFeatures(
      /*enabled_features=*/{features::kGlicWakeTransportSession,
                            browser_actuator::kBrowserActuator, features::kGeic,
                            features::kGeicActuation});

  auto pref_service =
      std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
  RegisterUserProfilePrefs(pref_service->registry());
  pref_service->SetManagedPref(
      prefs::kGlicGeminiEnterpriseUrl,
      base::Value("https://business.gemini.google/home/cid/abc123"));

  NiceMock<MockTransportService>* mock_service = nullptr;
  TestingProfile::Builder builder;
  builder.SetPrefService(std::move(pref_service));
  builder.AddTestingFactory(
      stream_transport::TransportServiceFactory::GetInstance(),
      base::BindRepeating(&BuildMockTransportService, &mock_service));
  std::unique_ptr<TestingProfile> profile =
      IdentityTestEnvironmentProfileAdaptor::
          CreateProfileForIdentityTestEnvironment(builder);
  IdentityTestEnvironmentProfileAdaptor adaptor(profile.get());
  adaptor.identity_test_env()->MakePrimaryAccountAvailable(
      "user@example.com", signin::ConsentLevel::kSignin);
  ASSERT_NE(mock_service, nullptr);
  ASSERT_EQ(GetGlicProviderSpec(profile.get()).GetSettingsSectionId(),
            kGeminiEnterpriseSettingsSectionId);

  EXPECT_FALSE(CanWakeTransportSessionForGlic(*profile));
  EXPECT_CALL(*mock_service, WakeSession(_, _)).Times(0);

  EXPECT_FALSE(WakeTransportSessionForGlic(*profile, "session_geic"));
}

}  // namespace
}  // namespace glic
