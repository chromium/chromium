// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/settings_sections.h"

#include <memory>
#include <vector>

#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/performance_manager/test_support/test_user_performance_tuning_manager_environment.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/net/stub_resolver_config_reader.h"
#include "chrome/browser/net/system_network_context_manager.h"
#endif

namespace settings_search {

namespace {

using ::testing::Contains;
using ::testing::Pointee;
using ::testing::Property;

TEST(SettingsSectionsTest, CreateSettingsSectionsRegistersSections) {
  base::test::ScopedFeatureList feature_list(
      optimization_guide::features::kAiSettingsPageForceAvailable);
  content::BrowserTaskEnvironment task_environment;
  performance_manager::user_tuning::TestUserPerformanceTuningManagerEnvironment
      performance_manager_env;
  performance_manager_env.SetUp(
      TestingBrowserProcess::GetGlobal()->local_state());
#if !BUILDFLAG(IS_CHROMEOS)
  StubResolverConfigReader stub_resolver_config_reader(
      TestingBrowserProcess::GetGlobal()->local_state());
  SystemNetworkContextManager::set_stub_resolver_config_reader_for_testing(
      &stub_resolver_config_reader);
#endif
  TestingProfile profile;
  SettingsSearchRegistry registry;
  std::vector<std::unique_ptr<SettingsSection>> sections =
      CreateSettingsSections(&registry, &profile);
#if !BUILDFLAG(IS_CHROMEOS)
  SystemNetworkContextManager::set_stub_resolver_config_reader_for_testing(
      nullptr);
#endif

  EXPECT_THAT(registry.GetItems(),
              Contains(Pointee(
                  Property(&SettingsSearchItem::id, mojom::SettingId::kAi))));
  EXPECT_THAT(registry.GetItems(),
              Contains(Pointee(Property(&SettingsSearchItem::id,
                                        mojom::SettingId::kAppearance))));
  EXPECT_THAT(registry.GetItems(),
              Contains(Pointee(Property(&SettingsSearchItem::id,
                                        mojom::SettingId::kAutofill))));
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_THAT(registry.GetItems(),
              Contains(Pointee(Property(&SettingsSearchItem::id,
                                        mojom::SettingId::kDefaultBrowser))));
#endif
  EXPECT_THAT(registry.GetItems(),
              Contains(Pointee(Property(&SettingsSearchItem::id,
                                        mojom::SettingId::kGeneral))));
  EXPECT_THAT(registry.GetItems(),
              Contains(Pointee(Property(&SettingsSearchItem::id,
                                        mojom::SettingId::kLanguages))));
  EXPECT_THAT(registry.GetItems(),
              Contains(Pointee(Property(&SettingsSearchItem::id,
                                        mojom::SettingId::kOnStartup))));
  EXPECT_THAT(registry.GetItems(),
              Contains(Pointee(
                  Property(&SettingsSearchItem::id, mojom::SettingId::kHome))));
  EXPECT_THAT(registry.GetItems(),
              Contains(Pointee(Property(&SettingsSearchItem::id,
                                        mojom::SettingId::kPerformance))));
  EXPECT_THAT(registry.GetItems(),
              Contains(Pointee(Property(&SettingsSearchItem::id,
                                        mojom::SettingId::kPrivacy))));
  EXPECT_THAT(registry.GetItems(),
              Contains(Pointee(Property(&SettingsSearchItem::id,
                                        mojom::SettingId::kResetSettings))));
  EXPECT_THAT(registry.GetItems(),
              Contains(Pointee(Property(&SettingsSearchItem::id,
                                        mojom::SettingId::kSearchEngine))));
  EXPECT_THAT(registry.GetItems(),
              Contains(Pointee(Property(&SettingsSearchItem::id,
                                        mojom::SettingId::kSecurity))));
  EXPECT_THAT(registry.GetItems(),
              Contains(Pointee(Property(&SettingsSearchItem::id,
                                        mojom::SettingId::kSiteSettings))));
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_THAT(
      registry.GetItems(),
      Contains(Pointee(Property(&SettingsSearchItem::id,
                                mojom::SettingId::kHardwareAcceleration))));
#endif

  sections.clear();
  performance_manager_env.TearDown();
}

}  // namespace

}  // namespace settings_search
