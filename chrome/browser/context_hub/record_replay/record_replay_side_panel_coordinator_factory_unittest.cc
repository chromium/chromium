// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_hub/record_replay/record_replay_side_panel_coordinator_factory.h"

#include <memory>

#include "base/test/scoped_feature_list.h"
#include "chrome/browser/context_hub/record_replay/record_replay_side_panel_coordinator.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom-features.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace context_hub {
namespace {

TEST(RecordReplaySidePanelCoordinatorFactoryTest, ReturnsNullForNullProfile) {
  base::test::ScopedFeatureList feature_list(
      browser::context_hub::mojom::kRecordReplay);
  content::BrowserTaskEnvironment task_environment;

  EXPECT_EQ(
      RecordReplaySidePanelCoordinatorFactory::GetForProfileIfExists(nullptr),
      nullptr);
  EXPECT_EQ(RecordReplaySidePanelCoordinatorFactory::GetForProfile(nullptr),
            nullptr);
}

TEST(RecordReplaySidePanelCoordinatorFactoryTest,
     CreatesCoordinatorEagerlyWithFlagEnabled) {
  base::test::ScopedFeatureList feature_list(
      browser::context_hub::mojom::kRecordReplay);
  content::BrowserTaskEnvironment task_environment;

  TestingProfile profile;
  // `ServiceIsCreatedWithBrowserContext()` creates the coordinator eagerly when
  // `kRecordReplay` is enabled so it observes `SkillRecordingService` before
  // any caller invokes `GetForProfile()`.
  RecordReplaySidePanelCoordinator* coordinator =
      RecordReplaySidePanelCoordinatorFactory::GetForProfileIfExists(&profile);
  ASSERT_NE(coordinator, nullptr);
  EXPECT_EQ(RecordReplaySidePanelCoordinatorFactory::GetForProfile(&profile),
            coordinator);
}

TEST(RecordReplaySidePanelCoordinatorFactoryTest,
     ReturnsNullWhenRecordReplayFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      browser::context_hub::mojom::kRecordReplay);
  content::BrowserTaskEnvironment task_environment;

  TestingProfile profile;
  EXPECT_EQ(
      RecordReplaySidePanelCoordinatorFactory::GetForProfileIfExists(&profile),
      nullptr);
  EXPECT_EQ(RecordReplaySidePanelCoordinatorFactory::GetForProfile(&profile),
            nullptr);
}

TEST(RecordReplaySidePanelCoordinatorFactoryTest,
     ReturnsNullForOffTheRecordProfile) {
  base::test::ScopedFeatureList feature_list(
      browser::context_hub::mojom::kRecordReplay);
  content::BrowserTaskEnvironment task_environment;

  TestingProfile profile;
  Profile* otr_profile =
      profile.GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_EQ(RecordReplaySidePanelCoordinatorFactory::GetForProfileIfExists(
                otr_profile),
            nullptr);
  EXPECT_EQ(RecordReplaySidePanelCoordinatorFactory::GetForProfile(otr_profile),
            nullptr);
}

TEST(RecordReplaySidePanelCoordinatorFactoryTest, ReturnsNullForGuestProfile) {
  base::test::ScopedFeatureList feature_list(
      browser::context_hub::mojom::kRecordReplay);
  content::BrowserTaskEnvironment task_environment;

  TestingProfile::Builder guest_builder;
  guest_builder.SetGuestSession();
  std::unique_ptr<TestingProfile> guest_profile = guest_builder.Build();

  EXPECT_EQ(RecordReplaySidePanelCoordinatorFactory::GetForProfileIfExists(
                guest_profile.get()),
            nullptr);
  EXPECT_EQ(RecordReplaySidePanelCoordinatorFactory::GetForProfile(
                guest_profile.get()),
            nullptr);

  Profile* guest_otr_profile =
      guest_profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_EQ(RecordReplaySidePanelCoordinatorFactory::GetForProfileIfExists(
                guest_otr_profile),
            nullptr);
  EXPECT_EQ(
      RecordReplaySidePanelCoordinatorFactory::GetForProfile(guest_otr_profile),
      nullptr);
}

}  // namespace
}  // namespace context_hub
