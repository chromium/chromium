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
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#include "components/user_manager/user_manager.h"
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

#if BUILDFLAG(IS_CHROMEOS)
  ash::FakeChromeUserManager* user_manager() {
    return static_cast<ash::FakeChromeUserManager*>(
        user_manager::UserManager::Get());
  }
#endif

 private:
  content::BrowserTaskEnvironment task_environment_;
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

  EXPECT_THAT(GetItem(SettingId::kPerformanceIssueAlerts).GetSynonyms(),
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

}  // namespace

}  // namespace settings_search
