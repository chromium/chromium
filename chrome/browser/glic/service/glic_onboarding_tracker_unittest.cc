// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/glic_onboarding_tracker.h"

#include <cstddef>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/time/time.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_pref_names_internal.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/service/glic_onboarding_status.h"
#include "chrome/browser/glic/service/metrics/metrics_types.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/prefs/pref_service.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/test/browser_task_environment.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace glic {

class GlicOnboardingTrackerTest : public testing::Test {
 public:
  void SetUp() override {
    ASSERT_TRUE(testing_profile_manager_.SetUp());
    profile_ = testing_profile_manager_.CreateTestingProfile("profile");
    enabling_ = GlicEnabling::CreateForTesting(profile_, nullptr);
  }

  void TearDown() override {
    enabling_.reset();
    profile_ = nullptr;
  }

 protected:
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingProfileManager testing_profile_manager_{
      TestingBrowserProcess::GetGlobal()};
  raw_ptr<TestingProfile> profile_;
  std::unique_ptr<GlicEnabling> enabling_;
};

TEST_F(GlicOnboardingTrackerTest, GlicOnboardingStatusGetters) {
  GlicOnboardingStatus status(profile_->GetPrefs());
  EXPECT_EQ(status.GetStatus(), OnboardingStatus::kNoInteraction);
  EXPECT_FALSE(status.IsInvoked());
  EXPECT_FALSE(status.IsOptedIn());
  EXPECT_FALSE(status.HasPrompt());

  status.SetStatus(OnboardingStatus::kNotOptedInButInvoked);
  EXPECT_TRUE(status.IsInvoked());
  EXPECT_FALSE(status.IsOptedIn());
  EXPECT_FALSE(status.HasPrompt());

  status.SetStatus(OnboardingStatus::kOptedInAndInvoked);
  EXPECT_TRUE(status.IsInvoked());
  EXPECT_TRUE(status.IsOptedIn());
  EXPECT_FALSE(status.HasPrompt());

  status.SetStatus(OnboardingStatus::kPromptAndOptIn);
  EXPECT_TRUE(status.IsInvoked());
  EXPECT_TRUE(status.IsOptedIn());
  EXPECT_TRUE(status.HasPrompt());
}

TEST_F(GlicOnboardingTrackerTest, InitialState_NoInteraction) {
  GlicOnboardingTracker tracker(profile_, enabling_.get());
  EXPECT_EQ(tracker.GetStatus(), OnboardingStatus::kNoInteraction);
}

TEST_F(GlicOnboardingTrackerTest, InitialState_MigrationIncomplete) {
  profile_->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre,
      static_cast<int>(prefs::FreStatus::kIncomplete));
  GlicOnboardingTracker tracker(profile_, enabling_.get());
  EXPECT_EQ(tracker.GetStatus(), OnboardingStatus::kNotOptedInButInvoked);
}

TEST_F(GlicOnboardingTrackerTest, StateTransitions_StandardFlow) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  GlicOnboardingTracker tracker(profile_, enabling_.get());

  tracker.OnInvoke(mojom::InvocationSource::kTopChromeButton,
                   ukm::kInvalidSourceId);
  EXPECT_EQ(tracker.GetStatus(), OnboardingStatus::kNotOptedInButInvoked);
  EXPECT_FALSE(
      profile_->GetPrefs()->GetTime(prefs::kGlicLastInvokedTime).is_null());
  histogram_tester.ExpectUniqueSample("Glic.Onboarding.Invoked.Status",
                                      OnboardingStatus::kNoInteraction, 1);
  histogram_tester.ExpectUniqueSample("Glic.Consumer.Onboarding.Invoked.Status",
                                      OnboardingStatus::kNoInteraction, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.Onboarding.Invoked.Status",
                                    0);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Onboarding.Completed"), 0);

  profile_->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));
  EXPECT_EQ(tracker.GetStatus(), OnboardingStatus::kOptedInAndInvoked);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Onboarding.Completed"), 0);

  tracker.OnPrompt(ukm::kInvalidSourceId);
  EXPECT_EQ(tracker.GetStatus(), OnboardingStatus::kPromptAndOptIn);
  EXPECT_FALSE(
      profile_->GetPrefs()->GetTime(prefs::kGlicLastPromptTime).is_null());
  histogram_tester.ExpectUniqueSample("Glic.Onboarding.PromptSubmitted.Status",
                                      OnboardingStatus::kOptedInAndInvoked, 1);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Onboarding.Completed"), 1);

  // Subsequent invocations and prompts after full onboarding continue to record
  // status histograms, but do not record user actions again.
  tracker.OnInvoke(mojom::InvocationSource::kTopChromeButton,
                   ukm::kInvalidSourceId);
  histogram_tester.ExpectBucketCount("Glic.Onboarding.Invoked.Status",
                                     OnboardingStatus::kPromptAndOptIn, 1);

  tracker.OnPrompt(ukm::kInvalidSourceId);
  histogram_tester.ExpectBucketCount("Glic.Onboarding.PromptSubmitted.Status",
                                     OnboardingStatus::kPromptAndOptIn, 1);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Onboarding.Completed"), 1);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Onboarding.Invoked"), 0);
  EXPECT_EQ(
      user_action_tester.GetActionCount("Glic.Onboarding.PromptSubmitted"), 0);
}

TEST_F(GlicOnboardingTrackerTest, StateTransitions_OptInFirst) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  GlicOnboardingTracker tracker(profile_, enabling_.get());

  profile_->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));
  EXPECT_EQ(tracker.GetStatus(), OnboardingStatus::kOptedInButNotInvoked);

  tracker.OnInvoke(mojom::InvocationSource::kTopChromeButton,
                   ukm::kInvalidSourceId);
  EXPECT_EQ(tracker.GetStatus(), OnboardingStatus::kOptedInAndInvoked);
  histogram_tester.ExpectUniqueSample("Glic.Onboarding.Invoked.Status",
                                      OnboardingStatus::kOptedInButNotInvoked,
                                      1);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Onboarding.Completed"), 0);

  tracker.OnPrompt(ukm::kInvalidSourceId);
  EXPECT_EQ(tracker.GetStatus(), OnboardingStatus::kPromptAndOptIn);
  histogram_tester.ExpectUniqueSample("Glic.Onboarding.PromptSubmitted.Status",
                                      OnboardingStatus::kOptedInAndInvoked, 1);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Onboarding.Completed"), 1);

  // Subsequent invocations and prompts after full onboarding continue to record
  // status histograms, but do not record user actions again.
  tracker.OnInvoke(mojom::InvocationSource::kTopChromeButton,
                   ukm::kInvalidSourceId);
  histogram_tester.ExpectBucketCount("Glic.Onboarding.Invoked.Status",
                                     OnboardingStatus::kPromptAndOptIn, 1);

  tracker.OnPrompt(ukm::kInvalidSourceId);
  histogram_tester.ExpectBucketCount("Glic.Onboarding.PromptSubmitted.Status",
                                     OnboardingStatus::kPromptAndOptIn, 1);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Onboarding.Completed"), 1);
}

TEST_F(GlicOnboardingTrackerTest, StateTransitions_UnconsentedPrompt) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  GlicOnboardingTracker tracker(profile_, enabling_.get());

  tracker.OnInvoke(mojom::InvocationSource::kTopChromeButton,
                   ukm::kInvalidSourceId);
  EXPECT_EQ(tracker.GetStatus(), OnboardingStatus::kNotOptedInButInvoked);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Onboarding.Completed"), 0);

  tracker.OnPrompt(ukm::kInvalidSourceId);
  EXPECT_EQ(tracker.GetStatus(), OnboardingStatus::kPromptWithNoOptIn);
  histogram_tester.ExpectBucketCount("Glic.Onboarding.PromptSubmitted.Status",
                                     OnboardingStatus::kNotOptedInButInvoked,
                                     1);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Onboarding.Completed"), 0);

  // Repeated prompt while unconsented records histogram sample.
  tracker.OnPrompt(ukm::kInvalidSourceId);
  EXPECT_EQ(tracker.GetStatus(), OnboardingStatus::kPromptWithNoOptIn);
  histogram_tester.ExpectBucketCount("Glic.Onboarding.PromptSubmitted.Status",
                                     OnboardingStatus::kPromptWithNoOptIn, 1);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Onboarding.Completed"), 0);

  // Accepting FRE transitions from kPromptWithNoOptIn to kPromptAndOptIn,
  // recording Glic.Onboarding.Completed.
  profile_->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));
  EXPECT_EQ(tracker.GetStatus(), OnboardingStatus::kPromptAndOptIn);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Onboarding.Completed"), 1);

  // Subsequent prompts while fully onboarded continue recording status
  // histogram, but do not record Glic.Onboarding.Completed again.
  tracker.OnPrompt(ukm::kInvalidSourceId);
  histogram_tester.ExpectBucketCount("Glic.Onboarding.PromptSubmitted.Status",
                                     OnboardingStatus::kPromptAndOptIn, 1);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Onboarding.Completed"), 1);

  tracker.OnPrompt(ukm::kInvalidSourceId);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Onboarding.Completed"), 1);
}

TEST_F(GlicOnboardingTrackerTest,
       AlreadyFullyOnboarded_DoesNotRecordUserActions) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  profile_->GetPrefs()->SetInteger(
      prefs::kGlicOnboardingStatus,
      static_cast<int>(OnboardingStatus::kPromptAndOptIn));
  GlicOnboardingTracker tracker(profile_, enabling_.get());
  EXPECT_EQ(tracker.GetStatus(), OnboardingStatus::kPromptAndOptIn);

  tracker.OnInvoke(mojom::InvocationSource::kTopChromeButton,
                   ukm::kInvalidSourceId);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Onboarding.Completed"), 0);
  histogram_tester.ExpectUniqueSample("Glic.Onboarding.Invoked.Status",
                                      OnboardingStatus::kPromptAndOptIn, 1);
  histogram_tester.ExpectUniqueSample("Glic.Consumer.Onboarding.Invoked.Status",
                                      OnboardingStatus::kPromptAndOptIn, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.Onboarding.Invoked.Status",
                                    0);
  EXPECT_FALSE(
      profile_->GetPrefs()->GetTime(prefs::kGlicLastInvokedTime).is_null());

  tracker.OnPrompt(ukm::kInvalidSourceId);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Onboarding.Completed"), 0);
  histogram_tester.ExpectUniqueSample("Glic.Onboarding.PromptSubmitted.Status",
                                      OnboardingStatus::kPromptAndOptIn, 1);
  EXPECT_FALSE(
      profile_->GetPrefs()->GetTime(prefs::kGlicLastPromptTime).is_null());
}

TEST_F(GlicOnboardingTrackerTest, Ukm_StandardOnboardingFunnel) {
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  GlicOnboardingTracker tracker(profile_, enabling_.get());
  const ukm::SourceId kSourceId1 =
      ukm::ConvertToSourceId(1234, ukm::SourceIdType::NAVIGATION_ID);
  const ukm::SourceId kSourceId2 =
      ukm::ConvertToSourceId(5678, ukm::SourceIdType::NAVIGATION_ID);

  // Initial invocation by unconsented user.
  tracker.OnInvoke(mojom::InvocationSource::kTopChromeButton, kSourceId1);
  {
    auto entries = ukm_recorder.GetEntriesByName(
        ukm::builders::Glic_Onboarding::kEntryName);
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0]->source_id, kSourceId1);
    ukm_recorder.ExpectEntryMetric(
        entries[0], ukm::builders::Glic_Onboarding::kFunnelStepName,
        static_cast<int64_t>(OnboardingFunnelStep::kNewUserOpen));
    ukm_recorder.ExpectEntryMetric(
        entries[0], ukm::builders::Glic_Onboarding::kInvocationSourceName,
        static_cast<int64_t>(mojom::InvocationSource::kTopChromeButton));
  }

  // FRE Opt-in Dialog is rendered to the user.
  tracker.OnFreOptInShown(kSourceId1);
  {
    auto entries = ukm_recorder.GetEntriesByName(
        ukm::builders::Glic_Onboarding::kEntryName);
    ASSERT_EQ(entries.size(), 2u);
    EXPECT_EQ(entries[1]->source_id, kSourceId1);
    ukm_recorder.ExpectEntryMetric(
        entries[1], ukm::builders::Glic_Onboarding::kFunnelStepName,
        static_cast<int64_t>(OnboardingFunnelStep::kFreOptInShown));
    ukm_recorder.ExpectEntryMetric(
        entries[1], ukm::builders::Glic_Onboarding::kInvocationSourceName,
        static_cast<int64_t>(mojom::InvocationSource::kTopChromeButton));
  }

  // User accepts FRE consent.
  profile_->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));
  {
    auto entries = ukm_recorder.GetEntriesByName(
        ukm::builders::Glic_Onboarding::kEntryName);
    ASSERT_EQ(entries.size(), 3u);
    EXPECT_EQ(entries[2]->source_id, kSourceId1);
    ukm_recorder.ExpectEntryMetric(
        entries[2], ukm::builders::Glic_Onboarding::kFunnelStepName,
        static_cast<int64_t>(OnboardingFunnelStep::kFreOptInAccepted));
    ukm_recorder.ExpectEntryMetric(
        entries[2], ukm::builders::Glic_Onboarding::kInvocationSourceName,
        static_cast<int64_t>(mojom::InvocationSource::kTopChromeButton));
  }

  // User submits prompt on a different tab.
  tracker.OnPrompt(kSourceId2);
  {
    auto entries = ukm_recorder.GetEntriesByName(
        ukm::builders::Glic_Onboarding::kEntryName);
    ASSERT_EQ(entries.size(), 4u);
    EXPECT_EQ(entries[3]->source_id, kSourceId2);
    ukm_recorder.ExpectEntryMetric(
        entries[3], ukm::builders::Glic_Onboarding::kFunnelStepName,
        static_cast<int64_t>(OnboardingFunnelStep::kFirstPromptSubmitted));
    ukm_recorder.ExpectEntryMetric(
        entries[3], ukm::builders::Glic_Onboarding::kInvocationSourceName,
        static_cast<int64_t>(mojom::InvocationSource::kTopChromeButton));
  }

  // Subsequent prompt submissions do NOT emit additional FirstPromptSubmitted
  // UKMs.
  tracker.OnPrompt(kSourceId2);
  {
    auto entries = ukm_recorder.GetEntriesByName(
        ukm::builders::Glic_Onboarding::kEntryName);
    EXPECT_EQ(entries.size(), 4u);
  }
}

TEST_F(GlicOnboardingTrackerTest, Ukm_MultipleUnconsentedEventsRecorded) {
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  GlicOnboardingTracker tracker(profile_, enabling_.get());
  const ukm::SourceId kSourceId =
      ukm::ConvertToSourceId(1234, ukm::SourceIdType::NAVIGATION_ID);

  // Invoke before consent records kNewUserOpen.
  tracker.OnInvoke(mojom::InvocationSource::kTopChromeButton, kSourceId);
  // Repeated invoke before consent records kNewUserOpen again.
  tracker.OnInvoke(mojom::InvocationSource::kTopChromeButton, kSourceId);

  // FRE shown records kFreOptInShown.
  tracker.OnFreOptInShown(kSourceId);
  // Repeated FRE shown records another kFreOptInShown event.
  tracker.OnFreOptInShown(kSourceId);

  auto entries =
      ukm_recorder.GetEntriesByName(ukm::builders::Glic_Onboarding::kEntryName);
  ASSERT_EQ(entries.size(), 4u);
  ukm_recorder.ExpectEntryMetric(
      entries[0], ukm::builders::Glic_Onboarding::kFunnelStepName,
      static_cast<int64_t>(OnboardingFunnelStep::kNewUserOpen));
  ukm_recorder.ExpectEntryMetric(
      entries[1], ukm::builders::Glic_Onboarding::kFunnelStepName,
      static_cast<int64_t>(OnboardingFunnelStep::kNewUserOpen));
  ukm_recorder.ExpectEntryMetric(
      entries[2], ukm::builders::Glic_Onboarding::kFunnelStepName,
      static_cast<int64_t>(OnboardingFunnelStep::kFreOptInShown));
  ukm_recorder.ExpectEntryMetric(
      entries[3], ukm::builders::Glic_Onboarding::kFunnelStepName,
      static_cast<int64_t>(OnboardingFunnelStep::kFreOptInShown));
}

TEST_F(GlicOnboardingTrackerTest, Ukm_UnconsentedPromptFlow) {
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  GlicOnboardingTracker tracker(profile_, enabling_.get());
  const ukm::SourceId kSourceId =
      ukm::ConvertToSourceId(1234, ukm::SourceIdType::NAVIGATION_ID);

  tracker.OnInvoke(mojom::InvocationSource::kTopChromeButton, kSourceId);
  tracker.OnPrompt(kSourceId);
  profile_->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));

  auto entries =
      ukm_recorder.GetEntriesByName(ukm::builders::Glic_Onboarding::kEntryName);
  ASSERT_EQ(entries.size(), 3u);
  ukm_recorder.ExpectEntryMetric(
      entries[0], ukm::builders::Glic_Onboarding::kFunnelStepName,
      static_cast<int64_t>(OnboardingFunnelStep::kNewUserOpen));
  ukm_recorder.ExpectEntryMetric(
      entries[1], ukm::builders::Glic_Onboarding::kFunnelStepName,
      static_cast<int64_t>(OnboardingFunnelStep::kFirstPromptSubmitted));
  ukm_recorder.ExpectEntryMetric(
      entries[2], ukm::builders::Glic_Onboarding::kFunnelStepName,
      static_cast<int64_t>(OnboardingFunnelStep::kFreOptInAccepted));
}

TEST_F(GlicOnboardingTrackerTest, Ukm_MultipleUnconsentedPromptsRecorded) {
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  GlicOnboardingTracker tracker(profile_, enabling_.get());
  const ukm::SourceId kSourceId =
      ukm::ConvertToSourceId(1234, ukm::SourceIdType::NAVIGATION_ID);

  // Invoke sets invocation source for the session.
  tracker.OnInvoke(mojom::InvocationSource::kTopChromeButton, kSourceId);

  // Unconsented prompt submissions: all are recorded.
  tracker.OnPrompt(kSourceId);
  tracker.OnPrompt(kSourceId);

  {
    auto entries = ukm_recorder.GetEntriesByName(
        ukm::builders::Glic_Onboarding::kEntryName);
    ASSERT_EQ(entries.size(), 3u);
    ukm_recorder.ExpectEntryMetric(
        entries[0], ukm::builders::Glic_Onboarding::kFunnelStepName,
        static_cast<int64_t>(OnboardingFunnelStep::kNewUserOpen));
    ukm_recorder.ExpectEntryMetric(
        entries[1], ukm::builders::Glic_Onboarding::kFunnelStepName,
        static_cast<int64_t>(OnboardingFunnelStep::kFirstPromptSubmitted));
    ukm_recorder.ExpectEntryMetric(
        entries[2], ukm::builders::Glic_Onboarding::kFunnelStepName,
        static_cast<int64_t>(OnboardingFunnelStep::kFirstPromptSubmitted));
  }

  // Grant consent.
  profile_->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));

  // Subsequent consented prompt submissions: should not record since user is
  // consented and HasPrompt is true.
  tracker.OnPrompt(kSourceId);
  {
    auto entries = ukm_recorder.GetEntriesByName(
        ukm::builders::Glic_Onboarding::kEntryName);
    ASSERT_EQ(entries.size(), 4u);
  }
}

TEST_F(GlicOnboardingTrackerTest, Ukm_InvalidSourceIdFallsBackToNoURLSourceId) {
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  GlicOnboardingTracker tracker(profile_, enabling_.get());

  tracker.OnInvoke(mojom::InvocationSource::kOsHotkey, ukm::kInvalidSourceId);

  auto entries =
      ukm_recorder.GetEntriesByName(ukm::builders::Glic_Onboarding::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0]->source_id, ukm::NoURLSourceId());
}

TEST_F(GlicOnboardingTrackerTest, PostFre_FirstQueryAndFirstResponseFlow) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  GlicOnboardingTracker tracker(profile_, enabling_.get());

  tracker.OnInvoke(mojom::InvocationSource::kOsButton, ukm::kInvalidSourceId);
  tracker.OnFreAccepted();
  task_environment_.FastForwardBy(base::Milliseconds(100));
  tracker.OnPrompt(ukm::kInvalidSourceId);
  task_environment_.FastForwardBy(base::Milliseconds(250));
  tracker.OnResponseStopped(mojom::ResponseStopCause::kUser);

  // Subsequent prompts and responses must not re-record post-FRE metrics.
  tracker.OnPrompt(ukm::kInvalidSourceId);
  tracker.OnResponseStopped(mojom::ResponseStopCause::kOther);

  histogram_tester.ExpectUniqueSample("Glic.FreToFirstQueryTime", 100, 1);
  histogram_tester.ExpectUniqueSample("Glic.FreToFirstQueryTimeMax24H", 100, 1);
  histogram_tester.ExpectUniqueSample("Glic.Fre.UserInput.InvocationSource",
                                      mojom::InvocationSource::kOsButton, 1);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Fre.InputSubmitted"), 1);

  histogram_tester.ExpectUniqueSample("Glic.Fre.FirstResponse.StopCause",
                                      mojom::ResponseStopCause::kUser, 1);
  histogram_tester.ExpectUniqueTimeSample("Glic.Fre.FirstResponseTime",
                                          base::Milliseconds(250), 1);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Fre.FirstResponse"), 1);
}

TEST_F(GlicOnboardingTrackerTest,
       PostFre_SnapshotPreservedAcrossSubsequentInvoke) {
  base::HistogramTester histogram_tester;
  GlicOnboardingTracker tracker(profile_, enabling_.get());

  tracker.OnInvoke(mojom::InvocationSource::kOsButton, ukm::kInvalidSourceId);
  tracker.OnFreAccepted();
  tracker.OnInvoke(mojom::InvocationSource::kTopChromeButton,
                   ukm::kInvalidSourceId);
  tracker.OnPrompt(ukm::kInvalidSourceId);

  histogram_tester.ExpectUniqueSample("Glic.Fre.UserInput.InvocationSource",
                                      mojom::InvocationSource::kOsButton, 1);
}

TEST_F(GlicOnboardingTrackerTest,
       PostFre_ImplicitInvocationSourcesIgnoredBeforeAccept) {
  base::HistogramTester histogram_tester;
  GlicOnboardingTracker tracker(profile_, enabling_.get());

  tracker.OnInvoke(mojom::InvocationSource::kTopChromeButton,
                   ukm::kInvalidSourceId);
  tracker.OnInvoke(mojom::InvocationSource::kTabRestore, ukm::kInvalidSourceId);
  tracker.OnInvoke(mojom::InvocationSource::kReshowInactive,
                   ukm::kInvalidSourceId);
  tracker.OnInvoke(mojom::InvocationSource::kDetachAttachButton,
                   ukm::kInvalidSourceId);
  tracker.OnFreAccepted();
  tracker.OnPrompt(ukm::kInvalidSourceId);

  histogram_tester.ExpectUniqueSample("Glic.Fre.UserInput.InvocationSource",
                                      mojom::InvocationSource::kTopChromeButton,
                                      1);
}

TEST_F(GlicOnboardingTrackerTest,
       PostFre_FirstResponseNotReportedWithoutFreAcceptance) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  GlicOnboardingTracker tracker(profile_, enabling_.get());

  tracker.OnPrompt(ukm::kInvalidSourceId);
  tracker.OnResponseStopped(mojom::ResponseStopCause::kUnknown);

  histogram_tester.ExpectTotalCount("Glic.FreToFirstQueryTime", 0);
  histogram_tester.ExpectTotalCount("Glic.Fre.FirstResponse.StopCause", 0);
  histogram_tester.ExpectTotalCount("Glic.Fre.FirstResponseTime", 0);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Fre.FirstResponse"), 0);
}

TEST_F(GlicOnboardingTrackerTest,
       PostFre_FirstResponseNotReportedWhenFirstQuerySuperseded) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  GlicOnboardingTracker tracker(profile_, enabling_.get());

  tracker.OnFreAccepted();
  tracker.OnPrompt(ukm::kInvalidSourceId);
  tracker.OnPrompt(ukm::kInvalidSourceId);
  tracker.OnResponseStopped(mojom::ResponseStopCause::kUnknown);

  histogram_tester.ExpectTotalCount("Glic.FreToFirstQueryTime", 1);
  histogram_tester.ExpectTotalCount("Glic.Fre.FirstResponse.StopCause", 0);
  histogram_tester.ExpectTotalCount("Glic.Fre.FirstResponseTime", 0);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Fre.FirstResponse"), 0);
}

TEST_F(GlicOnboardingTrackerTest,
       PostFre_ResponseStoppedBeforeFirstQueryKeepsAcceptedState) {
  base::HistogramTester histogram_tester;
  GlicOnboardingTracker tracker(profile_, enabling_.get());

  tracker.OnFreAccepted();
  tracker.OnResponseStopped(mojom::ResponseStopCause::kUnknown);
  task_environment_.FastForwardBy(base::Milliseconds(50));
  tracker.OnPrompt(ukm::kInvalidSourceId);
  task_environment_.FastForwardBy(base::Milliseconds(75));
  tracker.OnResponseStopped(mojom::ResponseStopCause::kUnknown);

  histogram_tester.ExpectUniqueSample("Glic.FreToFirstQueryTime", 50, 1);
  histogram_tester.ExpectUniqueTimeSample("Glic.Fre.FirstResponseTime",
                                          base::Milliseconds(75), 1);
}

TEST_F(GlicOnboardingTrackerTest,
       PostFre_ReAcceptingWhileAwaitingFirstResponseResetsState) {
  base::HistogramTester histogram_tester;
  GlicOnboardingTracker tracker(profile_, enabling_.get());

  tracker.OnFreAccepted();
  tracker.OnPrompt(ukm::kInvalidSourceId);
  // Re-accepting supersedes AwaitingFirstResponse with AwaitingFirstQuery.
  tracker.OnFreAccepted();
  tracker.OnResponseStopped(mojom::ResponseStopCause::kUnknown);

  histogram_tester.ExpectTotalCount("Glic.Fre.FirstResponse.StopCause", 0);
  histogram_tester.ExpectTotalCount("Glic.Fre.FirstResponseTime", 0);

  // A subsequent prompt + response records from the re-armed state.
  task_environment_.FastForwardBy(base::Milliseconds(40));
  tracker.OnPrompt(ukm::kInvalidSourceId);
  task_environment_.FastForwardBy(base::Milliseconds(60));
  tracker.OnResponseStopped(mojom::ResponseStopCause::kUser);

  histogram_tester.ExpectTotalCount("Glic.FreToFirstQueryTime", 2);
  histogram_tester.ExpectUniqueSample("Glic.Fre.FirstResponse.StopCause",
                                      mojom::ResponseStopCause::kUser, 1);
  histogram_tester.ExpectUniqueTimeSample("Glic.Fre.FirstResponseTime",
                                          base::Milliseconds(60), 1);
}

TEST_F(GlicOnboardingTrackerTest,
       PostFre_ConsentPrefChangeAloneDoesNotArmMetrics) {
  base::HistogramTester histogram_tester;
  GlicOnboardingTracker tracker(profile_, enabling_.get());

  profile_->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));
  tracker.OnPrompt(ukm::kInvalidSourceId);
  tracker.OnResponseStopped(mojom::ResponseStopCause::kUnknown);

  histogram_tester.ExpectTotalCount("Glic.FreToFirstQueryTime", 0);
  histogram_tester.ExpectTotalCount("Glic.FreToFirstQueryTimeMax24H", 0);
  histogram_tester.ExpectTotalCount("Glic.Fre.UserInput.InvocationSource", 0);
  histogram_tester.ExpectTotalCount("Glic.Fre.FirstResponse.StopCause", 0);
  histogram_tester.ExpectTotalCount("Glic.Fre.FirstResponseTime", 0);
}

TEST_F(GlicOnboardingTrackerTest, ShutdownStopsConsentSubscription) {
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  base::UserActionTester user_action_tester;
  GlicOnboardingTracker tracker(profile_, enabling_.get());

  // Drive into kPromptWithNoOptIn so consent would otherwise emit UKM, mutate
  // the persisted status pref, and record Glic.Onboarding.Completed.
  tracker.OnInvoke(mojom::InvocationSource::kTopChromeButton,
                   ukm::kInvalidSourceId);
  tracker.OnPrompt(ukm::kInvalidSourceId);
  ASSERT_EQ(tracker.GetStatus(), OnboardingStatus::kPromptWithNoOptIn);
  const size_t ukm_count_before_shutdown =
      ukm_recorder.GetEntriesByName(ukm::builders::Glic_Onboarding::kEntryName)
          .size();

  tracker.Shutdown();

  profile_->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));

  EXPECT_EQ(tracker.GetStatus(), OnboardingStatus::kPromptWithNoOptIn);
  EXPECT_EQ(
      ukm_recorder.GetEntriesByName(ukm::builders::Glic_Onboarding::kEntryName)
          .size(),
      ukm_count_before_shutdown);
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Onboarding.Completed"), 0);
}

TEST_F(GlicOnboardingTrackerTest, PostFre_ShutdownClearsPendingState) {
  base::HistogramTester histogram_tester;
  GlicOnboardingTracker tracker(profile_, enabling_.get());

  tracker.OnFreAccepted();
  tracker.Shutdown();
  tracker.OnPrompt(ukm::kInvalidSourceId);

  histogram_tester.ExpectTotalCount("Glic.FreToFirstQueryTime", 0);
}

TEST_F(GlicOnboardingTrackerTest, PostFre_ShutdownClearsAwaitingFirstResponse) {
  base::HistogramTester histogram_tester;
  GlicOnboardingTracker tracker(profile_, enabling_.get());

  tracker.OnFreAccepted();
  tracker.OnPrompt(ukm::kInvalidSourceId);
  tracker.Shutdown();
  tracker.OnResponseStopped(mojom::ResponseStopCause::kUnknown);

  histogram_tester.ExpectTotalCount("Glic.Fre.FirstResponse.StopCause", 0);
  histogram_tester.ExpectTotalCount("Glic.Fre.FirstResponseTime", 0);
}

}  // namespace glic
