// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_provider_change_state.h"

#include <memory>
#include <string>
#include <utility>

#include "base/callback_list.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "chrome/browser/glic/gemini_enterprise/geic_pref_names.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_change.h"
#include "chrome/browser/glic/public/glic_provider_switch_notice.h"
#include "chrome/browser/glic/test_support/scoped_glic_provider_override.h"
#include "chrome/browser/prefs/browser_prefs.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/content/browser_context_keyed_service_factory.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace glic {
namespace {

constexpr char kGeicUrl[] =
    "https://business.gemini.google/side-panel?configId=a";
// `prefs::kGlicProviderSwitchNoticeKnownProviderKey` for Gemini.
constexpr char kGeminiKey[] = "";

class GlicProviderChangeStateTest : public testing::Test {
 protected:
  GlicProviderChangeStateTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kGeic, {{"geic-guest-url", kGeicUrl}}},
         {features::kGeicProviderSwitchNotice, {}},
         {features::kGeicProviderChangePrompt, {}}},
        {});
  }

  // Creates a profile that used `known_key`'s provider in a previous session,
  // and onboarded to both Gemini and Gemini Enterprise at `kGeicUrl`. It
  // latches to Gemini Enterprise at `kGeicUrl` unless a
  // `ScopedGlicProviderOverride` says otherwise.
  TestingProfile& StartUp(const std::string& known_key = kGeminiKey) {
    auto prefs =
        std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
    RegisterUserProfilePrefs(prefs->registry());
    prefs->SetString(prefs::kGlicProviderSwitchNoticeKnownProviderKey,
                     known_key);
    prefs->SetInteger(prefs::kGlicCompletedFre,
                      std::to_underlying(prefs::FreStatus::kCompleted));
    ScopedDictPrefUpdate(prefs.get(), geic::prefs::kGeicCompletedFre)
        ->Set(kGeicUrl,
              base::DictValue().Set(
                  "status",
                  std::to_underlying(geic::prefs::GeicFreStatus::kCompleted)));
    TestingProfile::Builder builder;
    // An onboarded profile is Glic-eligible, and would otherwise build
    // `GlicKeyedService`, which needs a `ProfileManager`.
    builder.AddTestingFactory(
        GlicKeyedServiceFactory::GetInstance(),
        BrowserContextKeyedServiceFactory::TestingFactory());
    builder.SetPrefService(std::move(prefs));
    profile_ = builder.Build();
    return *profile_;
  }

  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<TestingProfile> profile_;
};

TEST_F(GlicProviderChangeStateTest, NoticeWhenNoProviderChangeIsPending) {
  GlicProviderChangeState state(&StartUp());

  EXPECT_EQ(state.pending_provider_change(), GlicProviderChange::kNone);
  EXPECT_EQ(state.provider_switch_notice(), GlicProviderChange::kGeminiToGeic);
  EXPECT_TRUE(state.onboarded_to_latched_provider());
}

// The relaunch prompt takes priority over the notice.
TEST_F(GlicProviderChangeStateTest, PendingProviderChangeSuppressesNotice) {
  ScopedGlicProviderOverride gemini_latch(GlicProvider::kGemini);
  TestingProfile& profile = StartUp(/*known_key=*/kGeicUrl);
  ASSERT_EQ(GetProviderSwitchNotice(profile),
            GlicProviderChange::kGeicToGemini);

  GlicProviderChangeState state(&profile);

  EXPECT_EQ(state.pending_provider_change(), GlicProviderChange::kGeminiToGeic);
  EXPECT_EQ(state.provider_switch_notice(), GlicProviderChange::kNone);
}

// Acknowledging clears the notice without running the changed callbacks, since
// the caller already knows.
TEST_F(GlicProviderChangeStateTest, AcknowledgeClearsNotice) {
  GlicProviderChangeState state(&StartUp());
  ASSERT_EQ(state.provider_switch_notice(), GlicProviderChange::kGeminiToGeic);
  int changes = 0;
  base::CallbackListSubscription subscription =
      state.AddChangedCallback(base::BindLambdaForTesting([&] { ++changes; }));

  state.AcknowledgeProviderSwitchNotice();

  EXPECT_EQ(state.provider_switch_notice(), GlicProviderChange::kNone);
  EXPECT_EQ(changes, 0);
}

// Continuing from the notice in another instance clears it here too, and runs
// the changed callbacks.
TEST_F(GlicProviderChangeStateTest, AcknowledgeInOtherInstanceClearsNotice) {
  TestingProfile& profile = StartUp();
  GlicProviderChangeState state(&profile);
  GlicProviderChangeState other(&profile);
  ASSERT_EQ(state.provider_switch_notice(), GlicProviderChange::kGeminiToGeic);
  int changes = 0;
  base::CallbackListSubscription subscription =
      state.AddChangedCallback(base::BindLambdaForTesting([&] { ++changes; }));

  other.AcknowledgeProviderSwitchNotice();

  EXPECT_EQ(state.provider_switch_notice(), GlicProviderChange::kNone);
  EXPECT_EQ(changes, 1);
}

// A notice is never added to an existing instance.
TEST_F(GlicProviderChangeStateTest, NoNoticeAddedLater) {
  TestingProfile& profile = StartUp();
  GlicProviderChangeState first(&profile);
  first.AcknowledgeProviderSwitchNotice();
  GlicProviderChangeState state(&profile);
  ASSERT_EQ(state.provider_switch_notice(), GlicProviderChange::kNone);

  // Makes a notice due again.
  profile.GetPrefs()->SetString(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey, kGeminiKey);

  EXPECT_EQ(state.provider_switch_notice(), GlicProviderChange::kNone);
}

}  // namespace
}  // namespace glic
