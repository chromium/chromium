// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/utils/gemini_prefs.h"

#import <memory>
#import <string>

#import "base/test/scoped_feature_list.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/pref_registry/pref_registry_syncable.h"
#import "components/prefs/pref_service.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

class GeminiPrefsTest : public PlatformTest {
 protected:
  GeminiPrefsTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
};

TEST_F(GeminiPrefsTest, GetConversationId) {
  ASSERT_FALSE(gemini::GetConversationId(profile_->GetPrefs()).has_value());
  std::string server_id = "test_server_id";
  gemini::CreateOrUpdateConversationIdPrefs(
      server_id, "https://www.chromium.org", profile_->GetPrefs());
  ASSERT_TRUE(gemini::GetConversationId(profile_->GetPrefs()).has_value());
  ASSERT_EQ(server_id, gemini::GetConversationId(profile_->GetPrefs()).value());
}

TEST_F(GeminiPrefsTest, GetConversationId_Expired) {
  std::string server_id = "test_server_id";
  gemini::CreateOrUpdateConversationIdPrefs(
      server_id, "https://www.chromium.org", profile_->GetPrefs());
  ASSERT_TRUE(gemini::GetConversationId(profile_->GetPrefs()).has_value());

  // Fast forward time to expire the session.
  task_environment_.FastForwardBy(GetGeminiSessionValidityDuration() +
                                  base::Seconds(1));

  ASSERT_FALSE(gemini::GetConversationId(profile_->GetPrefs()).has_value());
}

TEST_F(GeminiPrefsTest, GetConversationId_Expired_CustomDuration) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kGeminiConfigParams, {{kGeminiSessionValidityDuration, "5"}});

  std::string server_id = "test_server_id";
  gemini::CreateOrUpdateConversationIdPrefs(
      server_id, "https://www.chromium.org", profile_->GetPrefs());
  ASSERT_TRUE(gemini::GetConversationId(profile_->GetPrefs()).has_value());
  ASSERT_EQ(GetGeminiSessionValidityDuration(), base::Minutes(5));

  // Fast forward by 4 minutes -> should still be valid.
  task_environment_.FastForwardBy(base::Minutes(4));
  ASSERT_TRUE(gemini::GetConversationId(profile_->GetPrefs()).has_value());

  // Fast forward by another 1 minute + 1 second -> should expire.
  task_environment_.FastForwardBy(base::Minutes(1) + base::Seconds(1));
  ASSERT_FALSE(gemini::GetConversationId(profile_->GetPrefs()).has_value());
}

// Tests that the Gemini session prefs are registered with `CLEAR_ON_SIGNOUT`.
TEST_F(GeminiPrefsTest, SessionPrefsRegisteredWithClearOnSignout) {
  PrefService* prefs = profile_->GetPrefs();
  gemini::CreateOrUpdateConversationIdPrefs("test_server_id",
                                            "https://www.chromium.org", prefs);
  ASSERT_TRUE(prefs->HasPrefPath(prefs::kGeminiConversationId));
  ASSERT_TRUE(prefs->HasPrefPath(prefs::kLastGeminiInteractionURL));
  ASSERT_TRUE(prefs->HasPrefPath(prefs::kLastGeminiInteractionTimestamp));

  prefs->ClearPrefsWithRegistrationFlag(
      user_prefs::PrefRegistrySyncable::CLEAR_ON_SIGNOUT);

  EXPECT_FALSE(prefs->HasPrefPath(prefs::kGeminiConversationId));
  EXPECT_FALSE(prefs->HasPrefPath(prefs::kLastGeminiInteractionURL));
  EXPECT_FALSE(prefs->HasPrefPath(prefs::kLastGeminiInteractionTimestamp));
}

// Tests that granting Live consent sets the Live consent pref.
TEST_F(GeminiPrefsTest, UpdateUserConsentToLivePrefs_ConsentGiven) {
  PrefService* prefs = profile_->GetPrefs();
  EXPECT_FALSE(gemini::DidUserConsentToGeminiLive(prefs));
  EXPECT_TRUE(prefs->GetBoolean(prefs::kIOSGeminiLiveMicrophoneSetting));

  gemini::UpdateUserConsentToLivePrefs(/*consent=*/true, prefs);

  EXPECT_TRUE(gemini::DidUserConsentToGeminiLive(prefs));
  EXPECT_TRUE(prefs->GetBoolean(prefs::kIOSGeminiLiveMicrophoneSetting));
}

// Tests that refusing Live consent updates the Live consent pref while keeping
// the default microphone setting.
TEST_F(GeminiPrefsTest, UpdateUserConsentToLivePrefs_ConsentRefused) {
  PrefService* prefs = profile_->GetPrefs();
  EXPECT_FALSE(gemini::DidUserConsentToGeminiLive(prefs));
  EXPECT_TRUE(prefs->GetBoolean(prefs::kIOSGeminiLiveMicrophoneSetting));

  gemini::UpdateUserConsentToLivePrefs(/*consent=*/false, prefs);

  EXPECT_FALSE(gemini::DidUserConsentToGeminiLive(prefs));
  EXPECT_TRUE(prefs->GetBoolean(prefs::kIOSGeminiLiveMicrophoneSetting));
}

// Tests that `UpdateUserConsentToActorPrefs` updates `kIOSGeminiActorConsent`
// and `DidUserConsentToGeminiActor` reflects it.
TEST_F(GeminiPrefsTest, DidUserConsentToGeminiActor) {
  PrefService* prefs = profile_->GetPrefs();
  EXPECT_FALSE(gemini::DidUserConsentToGeminiActor(prefs));

  gemini::UpdateUserConsentToActorPrefs(/*consent=*/true, prefs);
  EXPECT_TRUE(gemini::DidUserConsentToGeminiActor(prefs));

  gemini::UpdateUserConsentToActorPrefs(/*consent=*/false, prefs);
  EXPECT_FALSE(gemini::DidUserConsentToGeminiActor(prefs));
}

// Tests that `CurrentFirstRunState` returns `kPending` when consent has not
// been given.
TEST_F(GeminiPrefsTest, CurrentFirstRunState_Pending) {
  PrefService* prefs = profile_->GetPrefs();
  EXPECT_EQ(gemini::CurrentFirstRunState(prefs),
            gemini::FirstRunState::kPending);
}

// Tests that `CurrentFirstRunState` returns `kCompleted` when consent has been
// given.
TEST_F(GeminiPrefsTest, CurrentFirstRunState_Completed) {
  PrefService* prefs = profile_->GetPrefs();
  gemini::UpdateUserConsentPrefs(/*consent=*/true, prefs);
  EXPECT_EQ(gemini::CurrentFirstRunState(prefs),
            gemini::FirstRunState::kCompleted);
}

// Tests that `GeminiAllowedByPolicy` checks `kGeminiEnabledByPolicy` and
// ignores `kGenAiEnabledByPolicy`.
TEST_F(GeminiPrefsTest, GeminiAllowedByPolicy) {
  PrefService* prefs = profile_->GetPrefs();
  EXPECT_TRUE(gemini::GeminiAllowedByPolicy(prefs));

  prefs->SetInteger(prefs::kGeminiEnabledByPolicy,
                    static_cast<int>(gemini::SettingsPolicy::kNotAllowed));
  EXPECT_FALSE(gemini::GeminiAllowedByPolicy(prefs));

  prefs->SetInteger(prefs::kGeminiEnabledByPolicy,
                    static_cast<int>(gemini::SettingsPolicy::kAllowed));
  prefs->SetInteger(
      prefs::kGenAiEnabledByPolicy,
      static_cast<int>(gemini::GenAiDefaultSettingsPolicy::kNotAllowed));
  EXPECT_TRUE(gemini::GeminiAllowedByPolicy(prefs));
}

// Tests that `GeminiModelQualityLoggingAllowedByPolicy` allows logging for
// unmanaged users only while `GenAiDefaultSettings` allows improving models
// and Gemini is allowed.
TEST_F(GeminiPrefsTest, GeminiModelQualityLoggingAllowedByPolicy_Unmanaged) {
  PrefService* prefs = profile_->GetPrefs();
  EXPECT_TRUE(gemini::GeminiModelQualityLoggingAllowedByPolicy(
      prefs, /*is_enterprise_managed=*/false));

  prefs->SetInteger(prefs::kGeminiEnabledByPolicy,
                    static_cast<int>(gemini::SettingsPolicy::kNotAllowed));
  EXPECT_FALSE(gemini::GeminiModelQualityLoggingAllowedByPolicy(
      prefs, /*is_enterprise_managed=*/false));

  prefs->SetInteger(prefs::kGeminiEnabledByPolicy,
                    static_cast<int>(gemini::SettingsPolicy::kAllowed));
  prefs->SetInteger(
      prefs::kGenAiEnabledByPolicy,
      static_cast<int>(
          gemini::GenAiDefaultSettingsPolicy::kAllowedWithoutImprovingModels));
  EXPECT_FALSE(gemini::GeminiModelQualityLoggingAllowedByPolicy(
      prefs, /*is_enterprise_managed=*/false));
}

// Tests that `GeminiModelQualityLoggingAllowedByPolicy` requires an explicitly
// managed `GenAiDefaultSettings` value and Gemini to be allowed for
// enterprise-managed users.
TEST_F(GeminiPrefsTest, GeminiModelQualityLoggingAllowedByPolicy_Managed) {
  PrefService* prefs = profile_->GetPrefs();
  EXPECT_FALSE(gemini::GeminiModelQualityLoggingAllowedByPolicy(
      prefs, /*is_enterprise_managed=*/true));

  profile_->GetTestingPrefService()->SetManagedPref(
      prefs::kGenAiEnabledByPolicy,
      base::Value(static_cast<int>(
          gemini::GenAiDefaultSettingsPolicy::kAllowedImprovingModels)));
  EXPECT_TRUE(gemini::GeminiModelQualityLoggingAllowedByPolicy(
      prefs, /*is_enterprise_managed=*/true));

  profile_->GetTestingPrefService()->SetManagedPref(
      prefs::kGeminiEnabledByPolicy,
      base::Value(static_cast<int>(gemini::SettingsPolicy::kNotAllowed)));
  EXPECT_FALSE(gemini::GeminiModelQualityLoggingAllowedByPolicy(
      prefs, /*is_enterprise_managed=*/true));
}
