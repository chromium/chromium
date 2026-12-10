// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_fre_controller.h"

#include <memory>
#include <vector>

#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/search_engines/template_url_service_factory_test_util.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_prefs.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/test/base/testing_profile.h"
#include "components/prefs/testing_pref_service.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace omnibox_everywhere {
namespace {

class OmniboxEverywhereFreControllerTest : public testing::Test {
 protected:
  OmniboxEverywhereFreControllerTest() : template_url_service_util_(&profile_) {
    template_url_service_util_.VerifyLoad();
    SetDefaultSearchProvider(/*is_google=*/true);
    prefs::RegisterProfilePrefs(profile_prefs_.registry());
    prefs::RegisterLocalStatePrefs(local_state_.registry());
    fre_controller_ = std::make_unique<OmniboxEverywhereFreController>(
        &profile_prefs_, template_url_service(), &local_state_);
  }

  TemplateURLService* template_url_service() {
    return template_url_service_util_.model();
  }

  void SetDefaultSearchProvider(bool is_google) {
    TemplateURLData data;
    data.SetShortName(is_google ? u"Google" : u"Other");
    data.SetKeyword(is_google ? u"google.com" : u"other.com");
    data.SetURL(is_google ? "https://www.google.com/search?q={searchTerms}"
                          : "https://www.other.com/search?q={searchTerms}");
    template_url_service()->SetUserSelectedDefaultSearchProvider(
        template_url_service()->Add(std::make_unique<TemplateURL>(data)));
  }

  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  TemplateURLServiceFactoryTestUtil template_url_service_util_;
  sync_preferences::TestingPrefServiceSyncable profile_prefs_;
  TestingPrefServiceSimple local_state_;
  std::unique_ptr<OmniboxEverywhereFreController> fre_controller_;
};

TEST_F(OmniboxEverywhereFreControllerTest, FreStagesProgression_Impressions) {
  // Fresh profile starts at Stage 1 (IntroModal).
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kIntroModal);
  EXPECT_FALSE(fre_controller_->IsFreDismissed());

  // Increment impression 1
  fre_controller_->IncrementImpression(FreStage::kIntroModal);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kIntroModal);
  fre_controller_->EndSession();
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kIntroModal);

  // Increment impression 2 -> Stage 1 reaches max impressions (2).
  // Stage stays latched at kIntroModal until the session ends.
  fre_controller_->IncrementImpression(FreStage::kIntroModal);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kIntroModal);
  fre_controller_->EndSession();
  // Because no hotkey is configured by default, advances to Stage 2
  // (ShortcutSetupChin) for the next invocation.
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kShortcutSetupChin);

  // Start a session in Stage 2 and configure a hotkey during the open session.
  // Stage stays latched at kShortcutSetupChin until the session ends, then
  // advances to Stage 3 (ShortcutReminderChin).
  fre_controller_->IncrementImpression(FreStage::kShortcutSetupChin);
  prefs::SetOmniboxEverywhereHotkey(&local_state_, "Ctrl+Shift+Space");
  EXPECT_TRUE(prefs::HasOmniboxEverywhereHotkey(&local_state_));
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kShortcutSetupChin);
  fre_controller_->EndSession();
  EXPECT_EQ(fre_controller_->GetCurrentStage(),
            FreStage::kShortcutReminderChin);

  // Stage 3 impressions (max 3)
  fre_controller_->IncrementImpression(FreStage::kShortcutReminderChin);
  fre_controller_->EndSession();
  EXPECT_EQ(fre_controller_->GetCurrentStage(),
            FreStage::kShortcutReminderChin);
  fre_controller_->IncrementImpression(FreStage::kShortcutReminderChin);
  fre_controller_->EndSession();
  EXPECT_EQ(fre_controller_->GetCurrentStage(),
            FreStage::kShortcutReminderChin);
  fre_controller_->IncrementImpression(FreStage::kShortcutReminderChin);
  // Pref is marked dismissed immediately on the 3rd impression (safe if
  // force-closed), while the active session remains latched until EndSession().
  EXPECT_TRUE(profile_prefs_.GetBoolean(prefs::kFreDismissed));
  EXPECT_EQ(fre_controller_->GetCurrentStage(),
            FreStage::kShortcutReminderChin);
  EXPECT_FALSE(fre_controller_->IsFreDismissed());

  fre_controller_->EndSession();
  // Session ended -> FRE complete (kNone) and marked dismissed.
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kNone);
  EXPECT_TRUE(fre_controller_->IsFreDismissed());
}

TEST_F(OmniboxEverywhereFreControllerTest,
       FreStagesProgression_ExplicitDismissal) {
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kIntroModal);

  // Dismiss Stage 1 explicitly (e.g. user clicked close 'X').
  // Because no hotkey is configured by default, advances to Stage 2
  // (ShortcutSetupChin).
  fre_controller_->OnStageDismissed(FreStage::kIntroModal);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kShortcutSetupChin);

  // Dismiss Stage 2 explicitly with no hotkey -> completes FRE.
  fre_controller_->OnStageDismissed(FreStage::kShortcutSetupChin);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kNone);
  EXPECT_TRUE(fre_controller_->IsFreDismissed());
  EXPECT_TRUE(profile_prefs_.GetBoolean(prefs::kFreDismissed));
}

TEST_F(OmniboxEverywhereFreControllerTest,
       FreStagesProgression_NoHotkeyShowsSetupChin) {
  // When hotkey is disabled, HasOmniboxEverywhereHotkey is false.
  local_state_.SetBoolean(prefs::kHotkeyEnabled, false);
  EXPECT_FALSE(prefs::HasOmniboxEverywhereHotkey(&local_state_));

  // Stage 1 (IntroModal) is shown first.
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kIntroModal);

  // Dismiss Stage 1 explicitly -> transitions to Stage 2 (ShortcutSetupChin).
  fre_controller_->OnStageDismissed(FreStage::kIntroModal);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kShortcutSetupChin);

  // Dismiss Stage 2 explicitly with no hotkey -> skips Stage 3 and completes
  // FRE.
  fre_controller_->OnStageDismissed(FreStage::kShortcutSetupChin);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kNone);
  EXPECT_TRUE(fre_controller_->IsFreDismissed());
  EXPECT_TRUE(profile_prefs_.GetBoolean(prefs::kFreDismissed));
}

TEST_F(OmniboxEverywhereFreControllerTest,
       FreStagesProgression_DismissSetupWithHotkeySkipsReminder) {
  EXPECT_FALSE(prefs::HasOmniboxEverywhereHotkey(&local_state_));

  // Dismiss Stage 1 to transition to Stage 2.
  fre_controller_->OnStageDismissed(FreStage::kIntroModal);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kShortcutSetupChin);

  // Start a session in Stage 2 and configure a hotkey.
  fre_controller_->IncrementImpression(FreStage::kShortcutSetupChin);
  prefs::SetOmniboxEverywhereHotkey(&local_state_, "Ctrl+Shift+Space");
  EXPECT_TRUE(prefs::HasOmniboxEverywhereHotkey(&local_state_));
  // Does not immediately switch to Stage 3 during the active session.
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kShortcutSetupChin);

  // When user dismisses Stage 2 after selecting a hotkey, Stage 3 is skipped
  // and FRE is marked dismissed.
  fre_controller_->OnStageDismissed(FreStage::kShortcutSetupChin);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kNone);
  EXPECT_TRUE(fre_controller_->IsFreDismissed());
  EXPECT_TRUE(profile_prefs_.GetBoolean(prefs::kFreDismissed));
  EXPECT_TRUE(profile_prefs_.GetBoolean(prefs::kFreShortcutReminderDismissed));
}

TEST_F(OmniboxEverywhereFreControllerTest, NullProfilePrefsSafety) {
  OmniboxEverywhereFreController null_controller(nullptr, nullptr,
                                                 &local_state_);
  EXPECT_EQ(null_controller.GetCurrentStage(), FreStage::kNone);
  EXPECT_FALSE(null_controller.IsDefaultSearchProviderGoogle());
  EXPECT_TRUE(null_controller.IsFreDismissed());
  EXPECT_NO_FATAL_FAILURE(
      null_controller.IncrementImpression(FreStage::kIntroModal));
  EXPECT_NO_FATAL_FAILURE(
      null_controller.OnStageDismissed(FreStage::kIntroModal));
  EXPECT_NO_FATAL_FAILURE(
      null_controller.MarkStageCompleted(FreStage::kShortcutSetupChin));
}

TEST_F(OmniboxEverywhereFreControllerTest,
       MarkStageCompleted_SetupChinPreservesReminder) {
  // Dismiss Stage 1 to transition to Stage 2.
  fre_controller_->OnStageDismissed(FreStage::kIntroModal);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kShortcutSetupChin);

  // User sets hotkey (e.g. in Settings) and marks Stage 2 completed.
  prefs::SetOmniboxEverywhereHotkey(&local_state_, "Ctrl+Shift+Space");
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kShortcutSetupChin);
  fre_controller_->MarkStageCompleted(FreStage::kShortcutSetupChin);

  // Stage 3 (reminder chin) is shown, not skipped.
  EXPECT_EQ(fre_controller_->GetCurrentStage(),
            FreStage::kShortcutReminderChin);
  EXPECT_FALSE(fre_controller_->IsFreDismissed());
  EXPECT_FALSE(profile_prefs_.GetBoolean(prefs::kFreDismissed));
  EXPECT_FALSE(profile_prefs_.GetBoolean(prefs::kFreShortcutReminderDismissed));
}

TEST_F(OmniboxEverywhereFreControllerTest,
       FreStagesProgression_SetupHotkeyImpressionTransitionsToReminder) {
  // Start with hotkey disabled so that Stage 2 (ShortcutSetupChin) is reached.
  local_state_.SetBoolean(prefs::kHotkeyEnabled, false);
  EXPECT_FALSE(prefs::HasOmniboxEverywhereHotkey(&local_state_));

  // Dismiss Stage 1 to transition to Stage 2.
  fre_controller_->OnStageDismissed(FreStage::kIntroModal);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kShortcutSetupChin);

  // While no hotkey is selected, impressions are not capped.
  for (int i = 0; i < 5; ++i) {
    fre_controller_->IncrementImpression(FreStage::kShortcutSetupChin);
    EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kShortcutSetupChin);
    fre_controller_->EndSession();
  }
  EXPECT_EQ(profile_prefs_.GetInteger(prefs::kFreShortcutSetupImpressionCount),
            0);

  // Start a session in Stage 2 and select a hotkey during the open session.
  fre_controller_->IncrementImpression(FreStage::kShortcutSetupChin);
  prefs::SetOmniboxEverywhereHotkey(&local_state_, "Ctrl+Shift+Space");
  EXPECT_TRUE(prefs::HasOmniboxEverywhereHotkey(&local_state_));

  // Impression is recorded immediately when the hotkey is selected, while
  // the displayed stage stays latched at Stage 2 during the current open.
  EXPECT_EQ(profile_prefs_.GetInteger(prefs::kFreShortcutSetupImpressionCount),
            1);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kShortcutSetupChin);

  // Ending the session advances to Stage 3 on the next invocation.
  fre_controller_->EndSession();
  EXPECT_EQ(fre_controller_->GetCurrentStage(),
            FreStage::kShortcutReminderChin);
  EXPECT_FALSE(fre_controller_->IsFreDismissed());
}

TEST_F(OmniboxEverywhereFreControllerTest,
       FreStagesProgression_PresetHotkeySkipsSetupChin) {
  EXPECT_FALSE(prefs::HasOmniboxEverywhereHotkey(&local_state_));

  // Explicitly configure a hotkey in local state before completing FRE.
  prefs::SetOmniboxEverywhereHotkey(&local_state_, "Ctrl+Shift+Space");
  EXPECT_TRUE(prefs::HasOmniboxEverywhereHotkey(&local_state_));

  // Stage 1 (IntroModal) is still shown first.
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kIntroModal);

  // Dismiss Stage 1 explicitly -> skips Stage 2 and goes directly to Stage 3.
  fre_controller_->OnStageDismissed(FreStage::kIntroModal);
  EXPECT_EQ(fre_controller_->GetCurrentStage(),
            FreStage::kShortcutReminderChin);

  // Dismiss Stage 3 explicitly -> completes FRE.
  fre_controller_->OnStageDismissed(FreStage::kShortcutReminderChin);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kNone);
  EXPECT_TRUE(fre_controller_->IsFreDismissed());
}

TEST_F(OmniboxEverywhereFreControllerTest,
       FreStagesProgression_PresetHotkeyImpressionCap) {
  prefs::SetOmniboxEverywhereHotkey(&local_state_, "Ctrl+Shift+Space");

  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kIntroModal);

  // Exhaust Stage 1 impressions (max 2) across two sessions.
  fre_controller_->IncrementImpression(FreStage::kIntroModal);
  fre_controller_->EndSession();
  fre_controller_->IncrementImpression(FreStage::kIntroModal);
  fre_controller_->EndSession();

  // Transitions directly to Stage 3 (ShortcutReminderChin), skipping Stage 2.
  EXPECT_EQ(fre_controller_->GetCurrentStage(),
            FreStage::kShortcutReminderChin);
}

TEST_F(OmniboxEverywhereFreControllerTest,
       FreStagesProgression_CustomFinchImpressionCaps) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kOmniboxEverywhereFre,
      {{omnibox::kOmniboxEverywhereFreMaxIntroImpressionsParam.name, "1"},
       {omnibox::kOmniboxEverywhereFreMaxShortcutSetupImpressionsParam.name,
        "2"},
       {omnibox::kOmniboxEverywhereFreMaxShortcutReminderImpressionsParam.name,
        "1"}});

  // Stage 1: Custom cap of 1 impression.
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kIntroModal);
  fre_controller_->IncrementImpression(FreStage::kIntroModal);
  fre_controller_->EndSession();
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kShortcutSetupChin);

  // Stage 2: Custom cap of 2 impressions after hotkey is set.
  fre_controller_->IncrementImpression(FreStage::kShortcutSetupChin);
  prefs::SetOmniboxEverywhereHotkey(&local_state_, "Ctrl+Shift+Space");
  fre_controller_->EndSession();
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kShortcutSetupChin);
  fre_controller_->IncrementImpression(FreStage::kShortcutSetupChin);
  fre_controller_->EndSession();
  EXPECT_EQ(fre_controller_->GetCurrentStage(),
            FreStage::kShortcutReminderChin);

  // Stage 3: Custom cap of 1 impression.
  fre_controller_->IncrementImpression(FreStage::kShortcutReminderChin);
  fre_controller_->EndSession();
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kNone);
  EXPECT_TRUE(fre_controller_->IsFreDismissed());
  EXPECT_TRUE(profile_prefs_.GetBoolean(prefs::kFreDismissed));
}

TEST_F(OmniboxEverywhereFreControllerTest,
       SessionLatchingPreventsMidDisplayTransitionAndDuplicateImpressions) {
  int notification_count = 0;
  base::CallbackListSubscription subscription =
      fre_controller_->RegisterStateChangedCallback(
          base::BindLambdaForTesting([&]() { ++notification_count; }));

  // Session 1: Calling IncrementImpression() multiple times in the same session
  // only increments the pref once.
  fre_controller_->IncrementImpression(FreStage::kIntroModal);
  fre_controller_->IncrementImpression(FreStage::kIntroModal);
  fre_controller_->IncrementImpression(FreStage::kIntroModal);
  EXPECT_EQ(profile_prefs_.GetInteger(prefs::kFreIntroImpressionCount), 1);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kIntroModal);
  EXPECT_EQ(notification_count, 0);

  fre_controller_->EndSession();
  EXPECT_EQ(notification_count, 1);

  // Session 2: Reaching the impression cap (2) persists immediately to
  // PrefService, but GetCurrentStage() stays latched at kIntroModal until
  // EndSession() is called.
  fre_controller_->IncrementImpression(FreStage::kIntroModal);
  EXPECT_EQ(profile_prefs_.GetInteger(prefs::kFreIntroImpressionCount), 2);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kIntroModal);
  EXPECT_EQ(notification_count, 1);

  fre_controller_->EndSession();
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kShortcutSetupChin);
  EXPECT_EQ(notification_count, 2);
}

TEST_F(OmniboxEverywhereFreControllerTest,
       ExplicitDismissalAndStageCompletionUnlatchActiveSessionImmediately) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kOmniboxEverywhereFre,
      {{omnibox::kOmniboxEverywhereFreMaxShortcutSetupImpressionsParam.name,
        "2"}});

  int notification_count = 0;
  base::CallbackListSubscription subscription =
      fre_controller_->RegisterStateChangedCallback(
          base::BindLambdaForTesting([&]() { ++notification_count; }));

  // Latch Stage 1 via IncrementImpression().
  fre_controller_->IncrementImpression(FreStage::kIntroModal);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kIntroModal);
  EXPECT_EQ(notification_count, 0);

  // Explicitly dismissing Stage 1 mid-session unlatches immediately, fires
  // StateChangedCallback, and advances to Stage 2 without waiting for
  // EndSession().
  fre_controller_->OnStageDismissed(FreStage::kIntroModal);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kShortcutSetupChin);
  EXPECT_GT(notification_count, 0);

  // Start a Stage 2 session and configure a hotkey (impression 1 of 2).
  fre_controller_->IncrementImpression(FreStage::kShortcutSetupChin);
  prefs::SetOmniboxEverywhereHotkey(&local_state_, "Ctrl+Shift+Space");
  EXPECT_EQ(profile_prefs_.GetInteger(prefs::kFreShortcutSetupImpressionCount),
            1);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kShortcutSetupChin);

  // Completing Stage 2 (e.g. via Settings) unlatches immediately, fires
  // StateChangedCallback, and advances to Stage 3.
  const int notifications_before_completion = notification_count;
  fre_controller_->MarkStageCompleted(FreStage::kShortcutSetupChin);
  EXPECT_EQ(fre_controller_->GetCurrentStage(),
            FreStage::kShortcutReminderChin);
  EXPECT_GT(notification_count, notifications_before_completion);
}

TEST_F(OmniboxEverywhereFreControllerTest, FeatureFlagDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(omnibox::kOmniboxEverywhereFre);

  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kNone);
  EXPECT_TRUE(fre_controller_->IsFreDismissed());

  fre_controller_->IncrementImpression(FreStage::kIntroModal);
  EXPECT_EQ(profile_prefs_.GetInteger(prefs::kFreIntroImpressionCount), 0);

  fre_controller_->OnStageDismissed(FreStage::kIntroModal);
  EXPECT_FALSE(profile_prefs_.GetBoolean(prefs::kFreIntroDismissed));

  fre_controller_->MarkStageCompleted(FreStage::kShortcutSetupChin);
  EXPECT_FALSE(profile_prefs_.GetBoolean(prefs::kFreShortcutSetupDismissed));
}

TEST_F(OmniboxEverywhereFreControllerTest,
       StateChangedCallbackFiresOnProfileAndLocalStatePrefChanges) {
  int notification_count = 0;
  base::CallbackListSubscription subscription =
      fre_controller_->RegisterStateChangedCallback(
          base::BindLambdaForTesting([&]() { ++notification_count; }));

  // Profile pref changes notify observers.
  profile_prefs_.SetInteger(prefs::kFreIntroImpressionCount, 1);
  EXPECT_EQ(notification_count, 1);

  profile_prefs_.SetBoolean(prefs::kFreIntroDismissed, true);
  EXPECT_EQ(notification_count, 2);

  // Local state hotkey pref changes notify observers.
  local_state_.SetString(prefs::kOmniboxEverywhereHotkey, "Alt+Space");
  EXPECT_EQ(notification_count, 3);

  local_state_.SetBoolean(prefs::kHotkeyEnabled, false);
  EXPECT_EQ(notification_count, 4);

  // Resetting subscription stops notifications.
  subscription = {};
  profile_prefs_.SetBoolean(prefs::kFreDismissed, true);
  EXPECT_EQ(notification_count, 4);
}

TEST_F(OmniboxEverywhereFreControllerTest,
       MarkStageCompleted_IntroAndReminderAndNoneStages) {
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kIntroModal);

  // Completing Stage 1 advances to Stage 2 when no hotkey is configured.
  fre_controller_->MarkStageCompleted(FreStage::kIntroModal);
  EXPECT_TRUE(profile_prefs_.GetBoolean(prefs::kFreIntroDismissed));
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kShortcutSetupChin);

  // Configure a hotkey and complete Stage 2 -> advances to Stage 3.
  prefs::SetOmniboxEverywhereHotkey(&local_state_, "Ctrl+Shift+Space");
  fre_controller_->MarkStageCompleted(FreStage::kShortcutSetupChin);
  EXPECT_EQ(fre_controller_->GetCurrentStage(),
            FreStage::kShortcutReminderChin);

  // Completing kNone is a no-op.
  fre_controller_->MarkStageCompleted(FreStage::kNone);
  EXPECT_EQ(fre_controller_->GetCurrentStage(),
            FreStage::kShortcutReminderChin);
  EXPECT_FALSE(fre_controller_->IsFreDismissed());

  // Completing Stage 3 marks both reminder and overall FRE as dismissed.
  fre_controller_->MarkStageCompleted(FreStage::kShortcutReminderChin);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kNone);
  EXPECT_TRUE(fre_controller_->IsFreDismissed());
  EXPECT_TRUE(profile_prefs_.GetBoolean(prefs::kFreShortcutReminderDismissed));
  EXPECT_TRUE(profile_prefs_.GetBoolean(prefs::kFreDismissed));
}

TEST_F(OmniboxEverywhereFreControllerTest, OnStageDismissed_NoneStage) {
  EXPECT_FALSE(fre_controller_->IsFreDismissed());
  fre_controller_->OnStageDismissed(FreStage::kNone);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kNone);
  EXPECT_TRUE(fre_controller_->IsFreDismissed());
  EXPECT_TRUE(profile_prefs_.GetBoolean(prefs::kFreDismissed));
}

TEST_F(OmniboxEverywhereFreControllerTest,
       DisablingHotkeyDuringReminderStageUpdatesCurrentStage) {
  prefs::SetOmniboxEverywhereHotkey(&local_state_, "Ctrl+Shift+Space");
  fre_controller_->OnStageDismissed(FreStage::kIntroModal);
  // Stage 2 was skipped because a hotkey was preset; starts at Stage 3.
  EXPECT_EQ(fre_controller_->GetCurrentStage(),
            FreStage::kShortcutReminderChin);

  // Disabling the hotkey while in Stage 3 (when Stage 2 was already dismissed)
  // causes Stage 3 to become inactive (kNone) until re-enabled.
  local_state_.SetBoolean(prefs::kHotkeyEnabled, false);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kNone);

  // Re-enabling the hotkey restores Stage 3 since reminder impressions remain.
  local_state_.SetBoolean(prefs::kHotkeyEnabled, true);
  EXPECT_EQ(fre_controller_->GetCurrentStage(),
            FreStage::kShortcutReminderChin);

  // Latch Stage 3 via IncrementImpression(), then disable the hotkey
  // mid-session. Stage 3 unlatches immediately to kNone rather than staying
  // latched with empty hotkey tokens; re-enabling and calling
  // IncrementImpression() in the same session re-latches without
  // double-counting the impression.
  fre_controller_->IncrementImpression(FreStage::kShortcutReminderChin);
  EXPECT_EQ(
      profile_prefs_.GetInteger(prefs::kFreShortcutReminderImpressionCount), 1);
  local_state_.SetBoolean(prefs::kHotkeyEnabled, false);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kNone);
  local_state_.SetBoolean(prefs::kHotkeyEnabled, true);
  fre_controller_->IncrementImpression(FreStage::kShortcutReminderChin);
  EXPECT_EQ(
      profile_prefs_.GetInteger(prefs::kFreShortcutReminderImpressionCount), 1);
  EXPECT_EQ(fre_controller_->GetCurrentStage(),
            FreStage::kShortcutReminderChin);
}

TEST_F(OmniboxEverywhereFreControllerTest,
       MultiPrefTransitionsNeverEmitTransientStage) {
  prefs::SetOmniboxEverywhereHotkey(&local_state_, "Ctrl+Shift+Space");

  std::vector<FreStage> observed_stages;
  base::CallbackListSubscription subscription =
      fre_controller_->RegisterStateChangedCallback(
          base::BindLambdaForTesting([&]() {
            observed_stages.push_back(fre_controller_->GetCurrentStage());
          }));

  // 1. Dismissing Stage 1 with a preset hotkey skips Stage 2 and must never
  // transiently report FreStage::kShortcutSetupChin.
  fre_controller_->OnStageDismissed(FreStage::kIntroModal);
  for (FreStage stage : observed_stages) {
    EXPECT_NE(stage, FreStage::kShortcutSetupChin);
  }
  EXPECT_EQ(fre_controller_->GetCurrentStage(),
            FreStage::kShortcutReminderChin);

  // 2. Reset Stage 2 to active with a hotkey set, then dismiss Stage 2. It
  // skips Stage 3 and must never transiently report
  // FreStage::kShortcutReminderChin.
  profile_prefs_.SetBoolean(prefs::kFreShortcutSetupDismissed, false);
  observed_stages.clear();
  fre_controller_->OnStageDismissed(FreStage::kShortcutSetupChin);
  for (FreStage stage : observed_stages) {
    EXPECT_NE(stage, FreStage::kShortcutReminderChin);
  }
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kNone);
}

TEST_F(OmniboxEverywhereFreControllerTest,
       IncrementImpressionIgnoresMismatchedStage) {
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kIntroModal);

  // Stale or non-matching stages are ignored without latching or counting.
  fre_controller_->IncrementImpression(FreStage::kShortcutSetupChin);
  fre_controller_->IncrementImpression(FreStage::kShortcutReminderChin);
  fre_controller_->IncrementImpression(FreStage::kNone);
  EXPECT_EQ(profile_prefs_.GetInteger(prefs::kFreIntroImpressionCount), 0);
  EXPECT_EQ(profile_prefs_.GetInteger(prefs::kFreShortcutSetupImpressionCount),
            0);
  EXPECT_EQ(
      profile_prefs_.GetInteger(prefs::kFreShortcutReminderImpressionCount), 0);

  // Recording the matching active stage succeeds.
  fre_controller_->IncrementImpression(FreStage::kIntroModal);
  EXPECT_EQ(profile_prefs_.GetInteger(prefs::kFreIntroImpressionCount), 1);
}

TEST_F(OmniboxEverywhereFreControllerTest,
       MultipleHotkeyChangesInSingleOpenSetupSessionRecordOnce) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kOmniboxEverywhereFre,
      {{omnibox::kOmniboxEverywhereFreMaxShortcutSetupImpressionsParam.name,
        "2"}});

  fre_controller_->OnStageDismissed(FreStage::kIntroModal);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kShortcutSetupChin);

  // Open a Stage 2 session and change the hotkey multiple times within the same
  // session; only 1 impression is recorded.
  fre_controller_->IncrementImpression(FreStage::kShortcutSetupChin);
  prefs::SetOmniboxEverywhereHotkey(&local_state_, "Ctrl+Shift+Space");
  prefs::SetOmniboxEverywhereHotkey(&local_state_, "Alt+Space");
  EXPECT_EQ(profile_prefs_.GetInteger(prefs::kFreShortcutSetupImpressionCount),
            1);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kShortcutSetupChin);

  fre_controller_->EndSession();
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kShortcutSetupChin);
}

TEST_F(OmniboxEverywhereFreControllerTest,
       NonGoogleDseSwitchToGoogleResetsIntroAndPreservesHotkey) {
  SetDefaultSearchProvider(/*is_google=*/false);
  EXPECT_FALSE(fre_controller_->IsDefaultSearchProviderGoogle());

  // Complete Stage 1 and bind a hotkey on a non-Google DSE, then exhaust Stage
  // 3 so the overall FRE is dismissed.
  fre_controller_->IncrementImpression(FreStage::kIntroModal);
  prefs::SetOmniboxEverywhereHotkey(&local_state_, "Ctrl+Shift+Space");
  fre_controller_->OnStageDismissed(FreStage::kIntroModal);
  EXPECT_TRUE(profile_prefs_.GetBoolean(prefs::kFreSeenWithNonGoogleDse));
  EXPECT_EQ(fre_controller_->GetCurrentStage(),
            FreStage::kShortcutReminderChin);
  fre_controller_->OnStageDismissed(FreStage::kShortcutReminderChin);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kNone);
  EXPECT_TRUE(fre_controller_->IsFreDismissed());

  // Switching to Google DSE re-shows regular Stage 1 without emitting transient
  // stages, and preserves hotkey/Stage 2 dismissal.
  std::vector<FreStage> observed_stages;
  base::CallbackListSubscription subscription =
      fre_controller_->RegisterStateChangedCallback(
          base::BindLambdaForTesting([&]() {
            observed_stages.push_back(fre_controller_->GetCurrentStage());
          }));

  SetDefaultSearchProvider(/*is_google=*/true);
  EXPECT_TRUE(fre_controller_->IsDefaultSearchProviderGoogle());
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kIntroModal);
  EXPECT_FALSE(fre_controller_->IsFreDismissed());
  EXPECT_FALSE(profile_prefs_.GetBoolean(prefs::kFreSeenWithNonGoogleDse));
  ASSERT_EQ(observed_stages.size(), 1u);
  EXPECT_EQ(observed_stages[0], FreStage::kIntroModal);

  // Dismissing regular Stage 1 does not re-show Stage 2 or Stage 3 because the
  // hotkey was already configured and Stage 3 was already dismissed.
  fre_controller_->OnStageDismissed(FreStage::kIntroModal);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kNone);
  EXPECT_TRUE(fre_controller_->IsFreDismissed());

  // Switching back to a non-Google DSE after seeing Google Stage 1 does not
  // re-show FRE.
  SetDefaultSearchProvider(/*is_google=*/false);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kNone);
}

TEST_F(OmniboxEverywhereFreControllerTest,
       BindingHotkeyDuringFinalIntroImpressionSkipsShortcutSetup) {
  SetDefaultSearchProvider(/*is_google=*/false);

  // Impression 1 without a hotkey.
  fre_controller_->IncrementImpression(FreStage::kIntroModal);
  fre_controller_->EndSession();
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kIntroModal);

  // Impression 2 reaches max intro impressions without a hotkey yet, then the
  // user binds a hotkey directly inside Stage 1 during that session.
  fre_controller_->IncrementImpression(FreStage::kIntroModal);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kIntroModal);
  prefs::SetOmniboxEverywhereHotkey(&local_state_, "Ctrl+Shift+Space");
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kIntroModal);

  // Ending the session skips Stage 2 and moves directly to Stage 3.
  fre_controller_->EndSession();
  EXPECT_EQ(fre_controller_->GetCurrentStage(),
            FreStage::kShortcutReminderChin);
}

TEST_F(OmniboxEverywhereFreControllerTest,
       DseChangeMidIntroSessionNotifiesAndResetsOnSwitchToGoogle) {
  SetDefaultSearchProvider(/*is_google=*/false);
  fre_controller_->IncrementImpression(FreStage::kIntroModal);
  EXPECT_EQ(profile_prefs_.GetInteger(prefs::kFreIntroImpressionCount), 1);

  int notifications = 0;
  base::CallbackListSubscription subscription =
      fre_controller_->RegisterStateChangedCallback(
          base::BindLambdaForTesting([&]() { ++notifications; }));

  // Switching to Google mid-session resets the intro impression count so the
  // user gets the full regular Stage 1 experience.
  SetDefaultSearchProvider(/*is_google=*/true);
  EXPECT_EQ(notifications, 1);
  EXPECT_EQ(fre_controller_->GetCurrentStage(), FreStage::kIntroModal);
  EXPECT_EQ(profile_prefs_.GetInteger(prefs::kFreIntroImpressionCount), 0);

  // Switching back to non-Google mid-session notifies so WebUI can swap UI.
  SetDefaultSearchProvider(/*is_google=*/false);
  EXPECT_EQ(notifications, 2);
}

TEST_F(OmniboxEverywhereFreControllerTest, UnregisteredProfilePrefsSafety) {
  TestingPrefServiceSimple unregistered_profile_prefs;
  OmniboxEverywhereFreController controller(
      &unregistered_profile_prefs, template_url_service(), &local_state_);
  SetDefaultSearchProvider(/*is_google=*/false);
  SetDefaultSearchProvider(/*is_google=*/true);
  EXPECT_TRUE(controller.IsDefaultSearchProviderGoogle());
}

}  // namespace
}  // namespace omnibox_everywhere
