// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/contextual_tasks/public/features.h"

#include "base/containers/flat_map.h"
#include "base/functional/callback_helpers.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "components/contextual_tasks/public/host_override.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#endif

namespace contextual_tasks {

TEST(FeaturesTest, ForcedEmbeddedPageHost_NoOverride) {
  EXPECT_EQ(std::nullopt, GetForcedEmbeddedPageHost());
}

TEST(FeaturesTest, ForcedEmbeddedPageHost_OverrideToGoogleHost) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeatureWithParameters(
      kContextualTasks,
      {{"contextual-tasks-forced-embedded-page-host", "corp.google.com"}});

  EXPECT_EQ((HostOverride{"corp.google.com", std::nullopt}),
            GetForcedEmbeddedPageHost());
}

TEST(FeaturesTest, ForcedEmbeddedPageHost_OverrideToGoogleHostWithPort) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeatureWithParameters(
      kContextualTasks, {{"contextual-tasks-forced-embedded-page-host",
                          "localhost.corp.google.com:8888"}});

  EXPECT_EQ((HostOverride{"localhost.corp.google.com", 8888}),
            GetForcedEmbeddedPageHost());
}

TEST(FeaturesTest, ForcedEmbeddedPageHost_OverrideToGoogleHost_WithHttps) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeatureWithParameters(
      kContextualTasks, {{"contextual-tasks-forced-embedded-page-host",
                          "https://localhost.corp.google.com"}});

  EXPECT_EQ((HostOverride{"localhost.corp.google.com", std::nullopt}),
            GetForcedEmbeddedPageHost());
}

TEST(FeaturesTest,
     ForcedEmbeddedPageHost_OverrideToGoogleHost_WithHttpsAndPort) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeatureWithParameters(
      kContextualTasks, {{"contextual-tasks-forced-embedded-page-host",
                          "https://localhost.corp.google.com:8888"}});

  EXPECT_EQ((HostOverride{"localhost.corp.google.com", 8888}),
            GetForcedEmbeddedPageHost());
}

TEST(FeaturesTest, ForcedEmbeddedPageHost_OverrideToNonGoogleHost) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeatureWithParameters(
      kContextualTasks,
      {{"contextual-tasks-forced-embedded-page-host", "example.com"}});

  EXPECT_EQ(std::nullopt, GetForcedEmbeddedPageHost());
}

TEST(FeaturesTest, ForcedEmbeddedPageHost_OverrideToNonGoogleHostWithPort) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeatureWithParameters(
      kContextualTasks,
      {{"contextual-tasks-forced-embedded-page-host", "example.com:8888"}});

  EXPECT_EQ(std::nullopt, GetForcedEmbeddedPageHost());
}

TEST(FeaturesTest, ForcedEmbeddedPageHost_OverrideToNonGoogleHost_BadSuffix) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeatureWithParameters(
      kContextualTasks,
      {{"contextual-tasks-forced-embedded-page-host", "corpgoogle.com"}});

  EXPECT_EQ(std::nullopt, GetForcedEmbeddedPageHost());
}

TEST(FeaturesTest, ForcedEmbeddedPageHost_OverrideToNonGoogleHost_Subdomain) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeatureWithParameters(
      kContextualTasks, {{"contextual-tasks-forced-embedded-page-host",
                          "google.com.example.com"}});

  EXPECT_EQ(std::nullopt, GetForcedEmbeddedPageHost());
}

TEST(FeaturesTest, ForcedEmbeddedPageHost_SetOverrideRuntime) {
  SetForcedEmbeddedPageHostOverride(
      HostOverride{"localhost.corp.google.com", 9090});
  EXPECT_EQ((HostOverride{"localhost.corp.google.com", 9090}),
            GetForcedEmbeddedPageHost());

  SetForcedEmbeddedPageHostOverride(std::nullopt);
  EXPECT_EQ(std::nullopt, GetForcedEmbeddedPageHost());
}

TEST(FeaturesTest, ForcedEmbeddedPageParams_DefaultEmpty) {
  EXPECT_TRUE(GetForcedEmbeddedPageParams().empty());
}

TEST(FeaturesTest, ForcedEmbeddedPageParams_FromFeatureParam) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeatureWithParameters(
      kContextualTasks,
      {{"contextual-tasks-forced-embedded-page-params",
        "?=ignored&hl=en&deb=0&flag&empty_val=&hl=ja&note=a%27b+c"}});

  const base::flat_map<std::string, std::string> expected = {{"deb", "0"},
                                                             {"empty_val", ""},
                                                             {"flag", ""},
                                                             {"hl", "ja"},
                                                             {"note", "a'b c"}};
  EXPECT_EQ(expected, GetForcedEmbeddedPageParams());
}

TEST(FeaturesTest, ForcedEmbeddedPageParams_SetOverrideRuntime) {
  base::ScopedClosureRunner reset(
      base::BindOnce(&SetForcedEmbeddedPageParamsOverride, std::nullopt));

  base::flat_map<std::string, std::string> runtime_params = {
      {"", "ignored"}, {"deb", "0"}, {"empty_val", ""}, {"gl", "us"}};
  SetForcedEmbeddedPageParamsOverride(std::move(runtime_params));
  const base::flat_map<std::string, std::string> expected = {
      {"deb", "0"}, {"empty_val", ""}, {"gl", "us"}};
  EXPECT_EQ(expected, GetForcedEmbeddedPageParams());

  SetForcedEmbeddedPageParamsOverride(
      base::flat_map<std::string, std::string>{});
  EXPECT_TRUE(GetForcedEmbeddedPageParams().empty());
}

TEST(FeaturesTest, ForcedEmbeddedPageParams_RuntimeOverrideTakesPrecedence) {
  base::ScopedClosureRunner reset(
      base::BindOnce(&SetForcedEmbeddedPageParamsOverride, std::nullopt));
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeatureWithParameters(
      kContextualTasks,
      {{"contextual-tasks-forced-embedded-page-params", "hl=ja&cs=1"}});

  base::flat_map<std::string, std::string> override_params = {{"deb", "0"}};
  SetForcedEmbeddedPageParamsOverride(override_params);
  EXPECT_EQ(override_params, GetForcedEmbeddedPageParams());

  // An explicit empty map clears all forced params without falling back to the
  // feature param.
  SetForcedEmbeddedPageParamsOverride(
      base::flat_map<std::string, std::string>{});
  EXPECT_TRUE(GetForcedEmbeddedPageParams().empty());

  // Clearing the runtime override restores the feature param fallback.
  SetForcedEmbeddedPageParamsOverride(std::nullopt);
  const base::flat_map<std::string, std::string> expected_from_flag = {
      {"cs", "1"}, {"hl", "ja"}};
  EXPECT_EQ(expected_from_flag, GetForcedEmbeddedPageParams());
}

TEST(FeaturesTest, IsContextualTasksUnboundedMenuEnabled_DefaultDisabled) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{kContextualTasksUnboundedMenu,
                             kContextualTasksSidePanelRearchitecture});
  EXPECT_FALSE(IsContextualTasksUnboundedMenuEnabled());
}

TEST(FeaturesTest, IsContextualTasksUnboundedMenuEnabled_FlagEnabled) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeature(kContextualTasksUnboundedMenu);
  EXPECT_TRUE(IsContextualTasksUnboundedMenuEnabled());
}

TEST(FeaturesTest,
     IsContextualTasksUnboundedMenuEnabled_SidePanelRearchitectureEnabled) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeature(kContextualTasksSidePanelRearchitecture);
  EXPECT_TRUE(IsContextualTasksUnboundedMenuEnabled());
}

TEST(FeaturesTest, IsContextualTasksUIEnabled_SidePanelRearchitectureEnabled) {
#if BUILDFLAG(IS_ANDROID)
  // On Android, Contextual Tasks UI is only enabled on the desktop form factor.
  base::android::device_info::set_is_desktop_for_testing(true);
  base::ScopedClosureRunner reset_is_desktop(base::BindOnce(
      &base::android::device_info::reset_is_desktop_for_testing));
#endif
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitWithFeatures({kContextualTasksSidePanelRearchitecture},
                                   {kContextualTasks, kContextualTasksSidePanel,
                                    kContextualTasksRearchitecture});
  EXPECT_TRUE(IsContextualTasksUIEnabled());
}

TEST(FeaturesTest,
     IsContextualTasksEphemeralEntryPointEnabled_DefaultDisabled) {
  EXPECT_FALSE(IsContextualTasksEphemeralEntryPointEnabled());
}

TEST(FeaturesTest, IsContextualTasksEphemeralEntryPointEnabled_LegacyParam) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeatureWithParameters(
      kContextualTasksEphemeralBrandedEntryPoint,
      {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}});
  EXPECT_TRUE(IsContextualTasksEphemeralEntryPointEnabled());
}

TEST(FeaturesTest,
     IsContextualTasksEphemeralEntryPointEnabled_PinButtonRefactor) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitWithFeatures(
      {kContextualTasksPinningV2, kContextualTasksEphemeralPinButtonRefactor},
      {});
  EXPECT_TRUE(IsContextualTasksEphemeralEntryPointEnabled());
}

TEST(FeaturesTest,
     IsContextualTasksEphemeralEntryPointEnabled_RefactorRequiresPinningV2) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitWithFeatures({kContextualTasksEphemeralPinButtonRefactor},
                                   {kContextualTasksPinningV2});
  EXPECT_FALSE(IsContextualTasksEphemeralEntryPointEnabled());
}

TEST(FeaturesTest,
     IsEphemeralPinningVisibleWhenPermanentlyPinnedEnabled_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndDisableFeature(
      kEphemeralPinningVisibleWhenPermanentlyPinned);
  EXPECT_FALSE(IsEphemeralPinningVisibleWhenPermanentlyPinnedEnabled());
}

TEST(FeaturesTest,
     IsEphemeralPinningVisibleWhenPermanentlyPinnedEnabled_FeatureEnabled) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitWithFeatures(
      {kEphemeralPinningVisibleWhenPermanentlyPinned},
      {kContextualTasksEphemeralPinButtonRefactor});
  EXPECT_TRUE(IsEphemeralPinningVisibleWhenPermanentlyPinnedEnabled());
}

// The two-button mode is unsupported under the ephemeral pin button refactor.
TEST(FeaturesTest,
     IsEphemeralPinningVisibleWhenPermanentlyPinnedEnabled_PinButtonRefactor) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitWithFeatures(
      {kEphemeralPinningVisibleWhenPermanentlyPinned, kContextualTasksPinningV2,
       kContextualTasksEphemeralPinButtonRefactor},
      {});
  ASSERT_TRUE(IsContextualTasksEphemeralPinButtonRefactorEnabled());
  EXPECT_FALSE(IsEphemeralPinningVisibleWhenPermanentlyPinnedEnabled());
}

TEST(FeaturesTest, GetEphemeralButtonContextMenuOption_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndDisableFeature(
      kContextualTasksEphemeralButtonContextMenu);
  EXPECT_EQ(EphemeralButtonContextMenuOption::kHideSidePanel,
            GetEphemeralButtonContextMenuOption());
}

TEST(FeaturesTest, GetEphemeralButtonContextMenuOption_EnumOptions) {
  struct TestCase {
    const char* param_value;
    EphemeralButtonContextMenuOption expected_option;
  };
  constexpr TestCase kTestCases[] = {
      {"hide-side-panel", EphemeralButtonContextMenuOption::kHideSidePanel},
      {"close-side-panel", EphemeralButtonContextMenuOption::kCloseSidePanel},
      {"dismiss-active-search",
       EphemeralButtonContextMenuOption::kDismissActiveSearch},
      {"dismiss-active-search-in-tab",
       EphemeralButtonContextMenuOption::kDismissActiveSearchInTab},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.param_value);
    base::test::ScopedFeatureList scoped_features;
    scoped_features.InitAndEnableFeatureWithParameters(
        kContextualTasksEphemeralButtonContextMenu,
        {{"ContextualTasksEphemeralButtonContextMenuOption",
          test_case.param_value}});
    EXPECT_EQ(test_case.expected_option, GetEphemeralButtonContextMenuOption());
  }
}

TEST(FeaturesTest, GetEphemeralButtonContextMenuOption_LegacyBooleanFallback) {
  {
    base::test::ScopedFeatureList scoped_features;
    scoped_features.InitAndEnableFeatureWithParameters(
        kContextualTasksEphemeralButtonContextMenu,
        {{"ContextualTasksEphemeralButtonContextMenuCloseSidePanel", "true"}});
    EXPECT_EQ(EphemeralButtonContextMenuOption::kCloseSidePanel,
              GetEphemeralButtonContextMenuOption());
  }
  {
    base::test::ScopedFeatureList scoped_features;
    scoped_features.InitAndEnableFeatureWithParameters(
        kContextualTasksEphemeralButtonContextMenu,
        {{"ContextualTasksEphemeralButtonContextMenuCloseSidePanel", "false"}});
    EXPECT_EQ(EphemeralButtonContextMenuOption::kHideSidePanel,
              GetEphemeralButtonContextMenuOption());
  }
  {
    base::test::ScopedFeatureList scoped_features;
    scoped_features.InitAndEnableFeatureWithParameters(
        kContextualTasksEphemeralButtonContextMenu,
        {{"ContextualTasksEphemeralButtonContextMenuOption",
          "dismiss-active-search"},
         {"ContextualTasksEphemeralButtonContextMenuCloseSidePanel", "true"}});
    EXPECT_EQ(EphemeralButtonContextMenuOption::kDismissActiveSearch,
              GetEphemeralButtonContextMenuOption());
  }
}

#if BUILDFLAG(IS_ANDROID)
TEST(FeaturesTest, IsContextualTasksUIEnabled_DesktopAndroid) {
  base::android::device_info::set_is_desktop_for_testing(true);
  base::ScopedClosureRunner reset_is_desktop(base::BindOnce(
      &base::android::device_info::reset_is_desktop_for_testing));
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitWithFeatures(
      {kContextualTasksSidePanel},
      {kContextualTasks, kContextualTasksRearchitecture,
       kContextualTasksSidePanelRearchitecture});

  EXPECT_TRUE(IsContextualTasksFormFactorSupported());
  EXPECT_TRUE(IsContextualTasksUIEnabled());
}

TEST(FeaturesTest, IsContextualTasksUIEnabled_NotDesktopAndroid) {
  base::android::device_info::set_is_desktop_for_testing(false);
  base::ScopedClosureRunner reset_is_desktop(base::BindOnce(
      &base::android::device_info::reset_is_desktop_for_testing));
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitWithFeatures(
      {kContextualTasksSidePanel, kContextualTasks,
       kContextualTasksRearchitecture, kContextualTasksSidePanelRearchitecture},
      {});

  // Phones and tablets are not supported, even with every flag enabled.
  EXPECT_FALSE(IsContextualTasksFormFactorSupported());
  EXPECT_FALSE(IsContextualTasksUIEnabled());
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST(FeaturesTest, ContextualTasksEntryPoints_DefaultsAndParams) {
  EXPECT_FALSE(base::FeatureList::IsEnabled(kContextualTasksEntryPoints));
  EXPECT_FALSE(IsContextualTasksEntryPointsEnabled());

  {
    base::test::ScopedFeatureList scoped_features;
    scoped_features.InitAndEnableFeature(kContextualTasksEntryPoints);
    EXPECT_TRUE(base::FeatureList::IsEnabled(kContextualTasksEntryPoints));
    EXPECT_TRUE(kContextualTasksEntryPointsPageContextMenu.Get());
    EXPECT_TRUE(kContextualTasksEntryPointsAppMenu.Get());
    EXPECT_TRUE(kContextualTasksEntryPointsImageContextMenu.Get());
    EXPECT_TRUE(kContextualTasksEntryPointsToolbarButton.Get());
    EXPECT_TRUE(kContextualTasksEntryPointsOmnibox.Get());
    EXPECT_TRUE(kContextualTasksEntryPointsOmniboxContextualSuggestions.Get());
  }

  {
    base::test::ScopedFeatureList scoped_features;
    scoped_features.InitAndEnableFeatureWithParameters(
        kContextualTasksEntryPoints,
        {{"page_context_menu", "false"},
         {"app_menu", "true"},
         {"image_context_menu", "false"},
         {"toolbar_button", "true"},
         {"omnibox", "false"},
         {"omnibox_contextual_suggestions", "false"}});
    EXPECT_FALSE(kContextualTasksEntryPointsPageContextMenu.Get());
    EXPECT_TRUE(kContextualTasksEntryPointsAppMenu.Get());
    EXPECT_FALSE(kContextualTasksEntryPointsImageContextMenu.Get());
    EXPECT_TRUE(kContextualTasksEntryPointsToolbarButton.Get());
    EXPECT_FALSE(kContextualTasksEntryPointsOmnibox.Get());
    EXPECT_FALSE(kContextualTasksEntryPointsOmniboxContextualSuggestions.Get());
  }
}

TEST(FeaturesTest, IsContextualTasksDogfoodFeedbackEnabled_DefaultDisabled) {
  EXPECT_FALSE(IsContextualTasksDogfoodFeedbackEnabled());
}

TEST(FeaturesTest,
     IsContextualTasksDogfoodFeedbackEnabled_FeatureEnabledWithoutParam) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeature(kContextualTasks);
  EXPECT_FALSE(IsContextualTasksDogfoodFeedbackEnabled());
}

TEST(FeaturesTest, IsContextualTasksDogfoodFeedbackEnabled_ParamEnabled) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeatureWithParameters(
      kContextualTasks, {{"ContextualTasks_DogfoodFeedback", "true"}});
  EXPECT_TRUE(IsContextualTasksDogfoodFeedbackEnabled());
}

}  // namespace contextual_tasks
