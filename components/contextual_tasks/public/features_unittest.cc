// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/contextual_tasks/public/features.h"

#include "base/containers/flat_map.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "components/contextual_tasks/public/host_override.h"
#include "components/google/core/common/search_host_override.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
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

// Checks that the AI page URL follows the Google search host override while
// preserving its scheme, path, and query, and leaving custom non-default URLs
// and explicit forced hosts untouched.
TEST(FeaturesTest, AiPageUrl_GoogleSearchHostOverride) {
  const GURL default_url(GetContextualTasksAiPageUrl());
  EXPECT_EQ("www.google.com", default_url.host());

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      google_util::kGoogleSearchHostOverride,
      {{google_util::kGoogleSearchHostOverrideHostname.name,
        "alt.google.com"}});
  const GURL overridden_url(GetContextualTasksAiPageUrl());
  EXPECT_EQ("alt.google.com", overridden_url.host());
  EXPECT_EQ(default_url.scheme(), overridden_url.scheme());
  EXPECT_EQ(default_url.path(), overridden_url.path());
  EXPECT_EQ(default_url.query(), overridden_url.query());

  {
    base::ScopedClosureRunner reset_forced_host(
        base::BindOnce(&SetForcedEmbeddedPageHostOverride, std::nullopt));
    SetForcedEmbeddedPageHostOverride(
        HostOverride{"www.google.com", std::nullopt});
    EXPECT_EQ(default_url, GURL(GetContextualTasksAiPageUrl()));
  }

  {
    base::test::ScopedFeatureList custom_url_features;
    custom_url_features.InitAndEnableFeatureWithParameters(
        kContextualTasks, {{"contextual-tasks-ai-page-url",
                            "https://staging.google.com/search?udm=50"}});
    EXPECT_EQ("https://staging.google.com/search?udm=50",
              GetContextualTasksAiPageUrl());
  }
}

TEST(FeaturesTest, ForcedEmbeddedPageParams_DefaultEmpty) {
  EXPECT_TRUE(GetForcedEmbeddedPageParams().empty());
}

TEST(FeaturesTest, ForcedEmbeddedPageParams_FromFeatureParam) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeatureWithParameters(
      kContextualTasks,
      {{"contextual-tasks-forced-embedded-page-params",
        "?=ignored&a%27b=bad&hl=en&deb=0&flag&empty_val=&hl=ja&note=a%27b+c"}});

  const base::flat_map<std::string, std::string> expected = {{"deb", "0"},
                                                             {"empty_val", ""},
                                                             {"flag", ""},
                                                             {"hl", "ja"},
                                                             {"note", "a'b c"}};
  EXPECT_EQ(expected, GetForcedEmbeddedPageParams());
}

TEST(FeaturesTest, IsValidForcedEmbeddedPageParam) {
  EXPECT_TRUE(IsValidForcedEmbeddedPageParam("deb", "0"));
  EXPECT_TRUE(IsValidForcedEmbeddedPageParam("flag", ""));
  EXPECT_TRUE(IsValidForcedEmbeddedPageParam("my param", "a'b c"));
  EXPECT_TRUE(IsValidForcedEmbeddedPageParam("k", "\xC2\xA0"));

  EXPECT_FALSE(IsValidForcedEmbeddedPageParam("", "val"));
  EXPECT_FALSE(IsValidForcedEmbeddedPageParam("a'b", "1"));
  EXPECT_FALSE(IsValidForcedEmbeddedPageParam("k\t", "1"));
  EXPECT_FALSE(IsValidForcedEmbeddedPageParam("k", "v\n"));
  EXPECT_FALSE(IsValidForcedEmbeddedPageParam("k", std::string("\x00", 1)));
  EXPECT_FALSE(IsValidForcedEmbeddedPageParam("k", "\x7F"));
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

TEST(FeaturesTest, IsContextualTasksEphemeralEntryPointEnabled_Default) {
  // The ephemeral entry point is launched on desktop only.
  EXPECT_EQ(!BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS),
            IsContextualTasksEphemeralEntryPointEnabled());
}

TEST(FeaturesTest, IsContextualTasksEphemeralEntryPointEnabled_LegacyParam) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeatureWithParameters(
      kContextualTasksEphemeralBrandedEntryPoint,
      {{"ContextualTasksEntryPoint", "toolbar-ephemeral-branded"}});
  EXPECT_TRUE(IsContextualTasksEphemeralEntryPointEnabled());
}

TEST(FeaturesTest, IsContextualTasksEphemeralEntryPointEnabled_Killswitch) {
  // Disabling the feature must turn the legacy entry point off even though the
  // param's default selects the branded toolbar button on desktop. The pin
  // button refactor is a separate entry point with its own feature, so it is
  // disabled here too.
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitWithFeatures(
      {}, {kContextualTasksEphemeralBrandedEntryPoint,
           kContextualTasksEphemeralPinButtonRefactor});
  EXPECT_FALSE(IsContextualTasksEphemeralBrandedEntryPointEnabled());
  EXPECT_FALSE(IsContextualTasksEphemeralEntryPointEnabled());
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
  // Turn the legacy entry point off so that only the refactor path is under
  // test.
  scoped_features.InitWithFeatures(
      {kContextualTasksEphemeralPinButtonRefactor},
      {kContextualTasksPinningV2, kContextualTasksEphemeralBrandedEntryPoint});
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
  // The legacy boolean is only consulted when the enum option is
  // "hide-side-panel", which is no longer the default on desktop, so set it
  // explicitly.
  {
    base::test::ScopedFeatureList scoped_features;
    scoped_features.InitAndEnableFeatureWithParameters(
        kContextualTasksEphemeralButtonContextMenu,
        {{"ContextualTasksEphemeralButtonContextMenuOption", "hide-side-panel"},
         {"ContextualTasksEphemeralButtonContextMenuCloseSidePanel", "true"}});
    EXPECT_EQ(EphemeralButtonContextMenuOption::kCloseSidePanel,
              GetEphemeralButtonContextMenuOption());
  }
  {
    base::test::ScopedFeatureList scoped_features;
    scoped_features.InitAndEnableFeatureWithParameters(
        kContextualTasksEphemeralButtonContextMenu,
        {{"ContextualTasksEphemeralButtonContextMenuOption", "hide-side-panel"},
         {"ContextualTasksEphemeralButtonContextMenuCloseSidePanel", "false"}});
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

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
TEST(FeaturesTest, IsContextualTasksUIEnabled_AlwaysTrueOnDesktop) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{kContextualTasksSidePanel, kContextualTasks,
                             kContextualTasksRearchitecture,
                             kContextualTasksSidePanelRearchitecture});
  EXPECT_TRUE(IsContextualTasksUIEnabled());
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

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
