// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/performance_section.h"

#include <memory>
#include <optional>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/performance_manager/test_support/test_user_performance_tuning_manager_environment.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "base/test/scoped_command_line.h"
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#include "chrome/browser/performance_manager/public/user_tuning/battery_saver_mode_manager.h"
#include "components/user_manager/user_manager.h"
#else
#include "base/power_monitor/battery_level_provider.h"
#include "base/test/power_monitor_test_utils.h"
#include "base/time/time.h"
#endif

namespace settings_search {

namespace {

using mojom::SettingId;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::UnorderedElementsAre;

class PerformanceSectionTest : public testing::Test {
 protected:
  void SetUp() override { SetUpPerformanceManagerEnvironment(); }

  void TearDown() override {
    section_.reset();
    TearDownPerformanceManagerEnvironment();
  }

  void SetUpPerformanceManagerEnvironment() {
    TearDownPerformanceManagerEnvironment();
    performance_manager_env_.emplace();
    performance_manager_env_->SetUp(
        TestingBrowserProcess::GetGlobal()->local_state());
  }

  void TearDownPerformanceManagerEnvironment() {
    if (performance_manager_env_) {
      performance_manager_env_->TearDown();
      performance_manager_env_.reset();
    }
  }

  void RegisterItems() {
    section_.reset();
    registry_.emplace();
    section_ = std::make_unique<PerformanceSection>(&*registry_, &profile_);
  }

  std::vector<SettingId> GetIds() const {
    std::vector<SettingId> ids;
    for (const raw_ptr<SettingsSearchItem>& item : registry_->GetItems()) {
      ids.push_back(item->id());
    }
    return ids;
  }

  const SettingsSearchItem& GetItem(SettingId id) const {
    for (const raw_ptr<SettingsSearchItem>& item : registry_->GetItems()) {
      if (item->id() == id) {
        return *item;
      }
    }
    NOTREACHED();
  }

  TestingProfile& profile() { return profile_; }

  performance_manager::user_tuning::TestUserPerformanceTuningManagerEnvironment&
  performance_manager_env() {
    return *performance_manager_env_;
  }

#if !BUILDFLAG(IS_CHROMEOS)
  void SetDeviceHasBattery(bool has_battery) {
    base::BatteryLevelProvider::BatteryState state{
        .battery_count = has_battery ? 1 : 0,
        .is_external_power_connected = !has_battery,
        .capture_time = base::TimeTicks::Now(),
    };
    if (has_battery) {
      state.current_capacity = 50;
      state.full_charged_capacity = 100;
      state.charge_unit =
          base::BatteryLevelProvider::BatteryLevelUnit::kRelative;
    }
    performance_manager_env().battery_level_provider()->SetBatteryState(state);
    performance_manager_env().sampling_source()->SimulateEvent();
  }
#endif

#if BUILDFLAG(IS_CHROMEOS)
  ash::FakeChromeUserManager* user_manager() {
    return static_cast<ash::FakeChromeUserManager*>(
        user_manager::UserManager::Get());
  }
#endif

 private:
  content::BrowserTaskEnvironment task_environment_;
  std::optional<performance_manager::user_tuning::
                    TestUserPerformanceTuningManagerEnvironment>
      performance_manager_env_;
  TestingProfile profile_;
  std::optional<SettingsSearchRegistry> registry_{std::in_place};
  std::unique_ptr<PerformanceSection> section_;
};

TEST_F(PerformanceSectionTest, RegistersPerformanceItems) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kTabHoverCardImages, blink::features::kCpuPerformance}, {});
  RegisterItems();

  EXPECT_THAT(
      GetIds(),
      UnorderedElementsAre(
          SettingId::kPerformance, SettingId::kPerformanceIssueAlerts,
          SettingId::kInactiveTabsAppearance, SettingId::kAlwaysKeepSitesActive,
          SettingId::kShowTabPreviewImages, SettingId::kShowTabMemoryUsage,
          SettingId::kMemorySaver, SettingId::kPreloadPages,
          SettingId::kOverrideCpuPerformanceTier));
  EXPECT_THAT(
      GetItem(SettingId::kShowTabPreviewImages).GetSynonyms(),
      ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_SHOW_TAB_PREVIEW_IMAGES)));
}

TEST_F(PerformanceSectionTest, ItemMetadata) {
  RegisterItems();

  const SettingsSearchItem& page = GetItem(SettingId::kPerformance);
  EXPECT_EQ("/performance", page.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_PERFORMANCE_PAGE_TITLE),
            page.GetTitle());
  EXPECT_THAT(page.breadcrumbs(), IsEmpty());
  EXPECT_THAT(page.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_PERFORMANCE)));

  const SettingsSearchItem& memory_saver = GetItem(SettingId::kMemorySaver);
  EXPECT_EQ("/performance", memory_saver.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_PERFORMANCE_MEMORY_SAVER_MODE_SETTING),
            memory_saver.GetTitle());
  EXPECT_THAT(memory_saver.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(
                  IDS_SETTINGS_PERFORMANCE_PAGE_TITLE)));
  EXPECT_THAT(memory_saver.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_MEMORY_SAVER)));

  EXPECT_THAT(
      GetItem(SettingId::kPerformanceIssueAlerts).GetSynonyms(),
      ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_PERFORMANCE_ISSUE_ALERTS)));
  EXPECT_THAT(
      GetItem(SettingId::kInactiveTabsAppearance).GetSynonyms(),
      ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_INACTIVE_TABS_APPEARANCE)));
  EXPECT_THAT(
      GetItem(SettingId::kShowTabMemoryUsage).GetSynonyms(),
      ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_SHOW_TAB_MEMORY_USAGE)));
  EXPECT_THAT(GetItem(SettingId::kPreloadPages).GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_PRELOAD_PAGES)));
  EXPECT_THAT(GetItem(SettingId::kAlwaysKeepSitesActive).GetSynonyms(),
              IsEmpty());
}

TEST_F(PerformanceSectionTest, HoverCardImagesFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kTabHoverCardImages);
  RegisterItems();

  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kShowTabPreviewImages)));
  EXPECT_THAT(GetIds(), Contains(SettingId::kShowTabMemoryUsage));
}

TEST_F(PerformanceSectionTest, CpuPerformanceFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(blink::features::kCpuPerformance);
  RegisterItems();

  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kOverrideCpuPerformanceTier)));
}

TEST_F(PerformanceSectionTest, GuestRegistersNothing) {
#if BUILDFLAG(IS_CHROMEOS)
  user_manager()->LoginUser(user_manager()->AddGuestUser()->GetAccountId());
#else
  profile().SetGuestSession(true);
#endif
  RegisterItems();

  EXPECT_THAT(GetIds(), IsEmpty());
}

#if BUILDFLAG(IS_CHROMEOS)
// When BatterySaverModeManager reports no battery on ChromeOS (e.g. a
// Chromebox), neither Energy Saver item is registered.
TEST_F(PerformanceSectionTest, EnergySaverHiddenWithoutBattery) {
  RegisterItems();
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kEnergySaver)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kOpenChromeOsEnergySaver)));
}

TEST_F(PerformanceSectionTest, EnergySaverManagedByOs) {
  base::test::ScopedFeatureList feature_list{ash::features::kBatterySaver};
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      performance_manager::user_tuning::BatterySaverModeManager::
          kForceDeviceHasBatterySwitch);
  SetUpPerformanceManagerEnvironment();

  RegisterItems();
  EXPECT_THAT(GetIds(), Contains(SettingId::kOpenChromeOsEnergySaver));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kEnergySaver)));

  const SettingsSearchItem& item = GetItem(SettingId::kOpenChromeOsEnergySaver);
  EXPECT_EQ("/performance", item.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_PERFORMANCE_BATTERY_SAVER_MODE_SETTING),
            item.GetTitle());
  EXPECT_THAT(item.breadcrumbs(), ElementsAre(l10n_util::GetStringUTF16(
                                      IDS_SETTINGS_PERFORMANCE_PAGE_TITLE)));
  EXPECT_THAT(item.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_ENERGY_SAVER)));
}

TEST_F(PerformanceSectionTest, EnergySaverNotManagedByOs) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(ash::features::kBatterySaver);
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      performance_manager::user_tuning::BatterySaverModeManager::
          kForceDeviceHasBatterySwitch);
  SetUpPerformanceManagerEnvironment();

  RegisterItems();
  EXPECT_THAT(GetIds(), Contains(SettingId::kEnergySaver));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kOpenChromeOsEnergySaver)));
}
#else
// Registers Energy Saver immediately when the device already has a battery on
// construction.
TEST_F(PerformanceSectionTest, EnergySaverRegisteredOnCreation) {
  SetDeviceHasBattery(true);
  RegisterItems();

  EXPECT_THAT(GetIds(), Contains(SettingId::kEnergySaver));
}

// Dynamically adds and removes Energy Saver as battery presence changes.
TEST_F(PerformanceSectionTest, EnergySaverFollowsDeviceBattery) {
  SetDeviceHasBattery(false);
  RegisterItems();
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kEnergySaver)));

  SetDeviceHasBattery(true);
  EXPECT_THAT(GetIds(), Contains(SettingId::kEnergySaver));

  const SettingsSearchItem& item = GetItem(SettingId::kEnergySaver);
  EXPECT_EQ("/performance", item.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_PERFORMANCE_BATTERY_SAVER_MODE_SETTING),
            item.GetTitle());
  EXPECT_THAT(item.breadcrumbs(), ElementsAre(l10n_util::GetStringUTF16(
                                      IDS_SETTINGS_PERFORMANCE_PAGE_TITLE)));
  EXPECT_THAT(item.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_ENERGY_SAVER)));

  SetDeviceHasBattery(false);
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kEnergySaver)));
}
#endif

// Tearing down BatterySaverModeManager while PerformanceSection is still alive
// resets its observation cleanly instead of dangling.
TEST_F(PerformanceSectionTest, BatterySaverModeManagerDestroyedBeforeSection) {
  RegisterItems();
  TearDownPerformanceManagerEnvironment();
}

}  // namespace

}  // namespace settings_search
