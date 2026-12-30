// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/default_browser/default_browser_features.h"

#include <string>
#include <utility>

#include "base/metrics/field_trial.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_WIN)
#include "base/test/scoped_os_info_override_win.h"
#endif

namespace default_browser {

TEST(DefaultBrowserFeaturesTest, IsDefaultBrowserPromptSurfacesEnabled) {
#if BUILDFLAG(IS_WIN)
  base::test::ScopedOSInfoOverride win11_os(
      base::test::ScopedOSInfoOverride::Type::kWin11Pro);
#endif
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(kDefaultBrowserPromptSurfaces);
#if BUILDFLAG(IS_WIN)
    EXPECT_TRUE(IsDefaultBrowserPromptSurfacesEnabled());
#else
    EXPECT_FALSE(IsDefaultBrowserPromptSurfacesEnabled());
#endif
  }
  {
    // The sticky modal experiment alone does not enable prompt surfaces.
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/{kDefaultBrowserStickyModal},
        /*disabled_features=*/{kDefaultBrowserPromptSurfaces});
    EXPECT_FALSE(IsDefaultBrowserPromptSurfacesEnabled());
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {}, {kDefaultBrowserPromptSurfaces, kDefaultBrowserStickyModal});
    EXPECT_FALSE(IsDefaultBrowserPromptSurfacesEnabled());
  }
#if BUILDFLAG(IS_WIN)
  {
    // On Windows 10, `kDefaultBrowserPromptSurfaces` alone does not enable
    // prompt surfaces; `kDefaultBrowserPromptSurfacesWin10` must be enabled.
    base::test::ScopedOSInfoOverride win10_os(
        base::test::ScopedOSInfoOverride::Type::kWin10Pro);
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/{kDefaultBrowserPromptSurfaces},
        /*disabled_features=*/{kDefaultBrowserPromptSurfacesWin10});
    EXPECT_FALSE(IsDefaultBrowserPromptSurfacesEnabled());
  }
  {
    base::test::ScopedOSInfoOverride win10_os(
        base::test::ScopedOSInfoOverride::Type::kWin10Pro);
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/{kDefaultBrowserPromptSurfacesWin10},
        /*disabled_features=*/{kDefaultBrowserPromptSurfaces});
    EXPECT_TRUE(IsDefaultBrowserPromptSurfacesEnabled());
  }
#endif
}

class DefaultBrowserGuidedSetterGatingTest
    : public testing::TestWithParam<
          std::pair<const char*, DefaultBrowserSetterType>> {};

// Both guided setters run only on Windows 11, and fall back to the shell
// integration setter elsewhere.
TEST_P(DefaultBrowserGuidedSetterGatingTest, IsWindows11Only) {
  const auto& [setter_option, setter_type] = GetParam();
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kDefaultBrowserSetterSelection, {{"setter_option", setter_option}});
#if BUILDFLAG(IS_WIN)
  {
    base::test::ScopedOSInfoOverride win11_os(
        base::test::ScopedOSInfoOverride::Type::kWin11Pro);
    EXPECT_EQ(GetDefaultBrowserSetterType(), setter_type);
  }
  {
    base::test::ScopedOSInfoOverride win10_os(
        base::test::ScopedOSInfoOverride::Type::kWin10Pro);
    EXPECT_EQ(GetDefaultBrowserSetterType(),
              DefaultBrowserSetterType::kShellIntegration);
  }
#else
  EXPECT_EQ(GetDefaultBrowserSetterType(),
            DefaultBrowserSetterType::kShellIntegration);
#endif
}

INSTANTIATE_TEST_SUITE_P(
    All,
    DefaultBrowserGuidedSetterGatingTest,
    testing::Values(
        std::make_pair("visual_guide", DefaultBrowserSetterType::kVisualGuide),
        std::make_pair("annotated_shell_integration",
                       DefaultBrowserSetterType::kAnnotatedShellIntegration)));

TEST(DefaultBrowserFeaturesTest, ShellIntegrationSetterIsSupportedEverywhere) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kDefaultBrowserSetterSelection, {{"setter_option", "shell_integration"}});
#if BUILDFLAG(IS_WIN)
  base::test::ScopedOSInfoOverride win10_os(
      base::test::ScopedOSInfoOverride::Type::kWin10Pro);
#endif
  EXPECT_EQ(GetDefaultBrowserSetterType(),
            DefaultBrowserSetterType::kShellIntegration);
}

TEST(DefaultBrowserFeaturesTest, IsDefaultBrowserModalSticky) {
#if BUILDFLAG(IS_WIN)
  // The visual guide setter is only selected on Windows 11.
  base::test::ScopedOSInfoOverride win11_os(
      base::test::ScopedOSInfoOverride::Type::kWin11Pro);
#endif
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{kDefaultBrowserStickyModal, {{"IsSticky", "true"}}}}, {});
#if BUILDFLAG(IS_WIN)
    EXPECT_TRUE(IsDefaultBrowserModalSticky());
#else
    EXPECT_FALSE(IsDefaultBrowserModalSticky());
#endif
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{kDefaultBrowserStickyModal, {{"IsSticky", "true"}}},
         {kDefaultBrowserSetterSelection, {{"setter_option", "visual_guide"}}}},
        {});
    EXPECT_FALSE(IsDefaultBrowserModalSticky());
  }
  {
    // The annotated setter runs the shell integration flow unchanged, so the
    // modal stays sticky with it.
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{kDefaultBrowserStickyModal, {{"IsSticky", "true"}}},
         {kDefaultBrowserSetterSelection,
          {{"setter_option", "annotated_shell_integration"}}}},
        {});
#if BUILDFLAG(IS_WIN)
    EXPECT_EQ(GetDefaultBrowserSetterType(),
              DefaultBrowserSetterType::kAnnotatedShellIntegration);
    EXPECT_TRUE(IsDefaultBrowserModalSticky());
#else
    EXPECT_FALSE(IsDefaultBrowserModalSticky());
#endif
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{kDefaultBrowserStickyModal, {{"IsSticky", "false"}}}}, {});
    EXPECT_FALSE(IsDefaultBrowserModalSticky());
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(kDefaultBrowserStickyModal);
    EXPECT_FALSE(IsDefaultBrowserModalSticky());
  }
#if BUILDFLAG(IS_WIN)
  {
    base::test::ScopedOSInfoOverride win10_os(
        base::test::ScopedOSInfoOverride::Type::kWin10Pro);
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{kDefaultBrowserStickyModal, {{"IsSticky", "true"}}}}, {});
    EXPECT_FALSE(IsDefaultBrowserModalSticky());
  }
#endif
}

TEST(DefaultBrowserFeaturesTest, IsDefaultBrowserChangedOsNotificationEnabled) {
#if BUILDFLAG(IS_WIN)
  base::test::ScopedOSInfoOverride win11_os(
      base::test::ScopedOSInfoOverride::Type::kWin11Pro);
#endif
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(kDefaultBrowserChangedOsNotification);
#if BUILDFLAG(IS_WIN)
    EXPECT_TRUE(IsDefaultBrowserChangedOsNotificationEnabled());
#else
    EXPECT_FALSE(IsDefaultBrowserChangedOsNotificationEnabled());
#endif
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(kDefaultBrowserChangedOsNotification);
    EXPECT_FALSE(IsDefaultBrowserChangedOsNotificationEnabled());
  }
#if BUILDFLAG(IS_WIN)
  {
    base::test::ScopedOSInfoOverride win10_os(
        base::test::ScopedOSInfoOverride::Type::kWin10Pro);
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(kDefaultBrowserChangedOsNotification);
    EXPECT_FALSE(IsDefaultBrowserChangedOsNotificationEnabled());
  }
#endif
}

TEST(DefaultBrowserFeaturesTest,
     IsDefaultBrowserMonitorUrlAssociationsEnabled) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(kDefaultBrowserMonitorUrlAssociations);
    EXPECT_EQ(IsDefaultBrowserMonitorUrlAssociationsEnabled(),
              static_cast<bool>(BUILDFLAG(IS_WIN)));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(kDefaultBrowserMonitorUrlAssociations);
    EXPECT_FALSE(IsDefaultBrowserMonitorUrlAssociationsEnabled());
  }
}

TEST(DefaultBrowserFeaturesTest,
     IsPerformDefaultBrowserCheckValidationsEnabled) {
#if BUILDFLAG(IS_WIN)
  base::test::ScopedOSInfoOverride win11_os(
      base::test::ScopedOSInfoOverride::Type::kWin11Pro);
#endif
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(kPerformDefaultBrowserCheckValidations);
#if BUILDFLAG(IS_WIN)
    EXPECT_TRUE(IsPerformDefaultBrowserCheckValidationsEnabled());
#else
    EXPECT_FALSE(IsPerformDefaultBrowserCheckValidationsEnabled());
#endif
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(kPerformDefaultBrowserCheckValidations);
    EXPECT_FALSE(IsPerformDefaultBrowserCheckValidationsEnabled());
  }
#if BUILDFLAG(IS_WIN)
  {
    base::test::ScopedOSInfoOverride win10_os(
        base::test::ScopedOSInfoOverride::Type::kWin10Pro);
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(kPerformDefaultBrowserCheckValidations);
    EXPECT_FALSE(IsPerformDefaultBrowserCheckValidationsEnabled());
  }
#endif
}

// Tests for GetDefaultBrowserPromptSurface behavior with prompt surfaces and
// setter selection.
TEST(DefaultBrowserFeaturesTest, GetDefaultBrowserPromptSurface) {
#if BUILDFLAG(IS_WIN)
  base::test::ScopedOSInfoOverride win11_os(
      base::test::ScopedOSInfoOverride::Type::kWin11Pro);
#endif
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{kDefaultBrowserPromptSurfaces,
          {{"prompt_surface", "modal_dialog_with_settings_illustration"}}},
         {kDefaultBrowserSetterSelection, {{"setter_option", "visual_guide"}}}},
        {});
#if BUILDFLAG(IS_WIN)
    EXPECT_EQ(
        GetDefaultBrowserPromptSurface(),
        DefaultBrowserPromptSurface::kModalDialogWithoutSettingsIllustration);
#else
    EXPECT_EQ(GetDefaultBrowserPromptSurface(),
              DefaultBrowserPromptSurface::kInfobar);
#endif
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{kDefaultBrowserPromptSurfaces,
          {{"prompt_surface", "modal_dialog_with_settings_illustration"}}},
         {kDefaultBrowserSetterSelection,
          {{"setter_option", "shell_integration"}}}},
        {});
#if BUILDFLAG(IS_WIN)
    DefaultBrowserPromptSurface surface = GetDefaultBrowserPromptSurface();
    EXPECT_TRUE(
        surface ==
            DefaultBrowserPromptSurface::kModalDialogWithSettingsIllustration ||
        surface == DefaultBrowserPromptSurface::
                       kModalDialogWithoutSettingsIllustration);
#else
    EXPECT_EQ(GetDefaultBrowserPromptSurface(),
              DefaultBrowserPromptSurface::kInfobar);
#endif
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{kDefaultBrowserPromptSurfaces,
          {{"prompt_surface", "modal_dialog_without_settings_illustration"}}}},
        {});
#if BUILDFLAG(IS_WIN)
    EXPECT_EQ(
        GetDefaultBrowserPromptSurface(),
        DefaultBrowserPromptSurface::kModalDialogWithoutSettingsIllustration);
#else
    EXPECT_EQ(GetDefaultBrowserPromptSurface(),
              DefaultBrowserPromptSurface::kInfobar);
#endif
  }

  {
    // The sticky modal experiment alone does not select a modal surface.
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{kDefaultBrowserStickyModal,
          {{"IsSticky", "true"}, {"WithSettingsIllustration", "false"}}}},
        {kDefaultBrowserPromptSurfaces});
    EXPECT_EQ(GetDefaultBrowserPromptSurface(),
              DefaultBrowserPromptSurface::kInfobar);
  }

  {
    // When a modal surface is selected, the sticky modal experiment determines
    // whether the settings illustration is used.
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{kDefaultBrowserPromptSurfaces,
          {{"prompt_surface", "modal_dialog_with_settings_illustration"}}},
         {kDefaultBrowserStickyModal,
          {{"IsSticky", "true"}, {"WithSettingsIllustration", "false"}}}},
        {});
#if BUILDFLAG(IS_WIN)
    EXPECT_EQ(
        GetDefaultBrowserPromptSurface(),
        DefaultBrowserPromptSurface::kModalDialogWithoutSettingsIllustration);
#else
    EXPECT_EQ(GetDefaultBrowserPromptSurface(),
              DefaultBrowserPromptSurface::kInfobar);
#endif
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{kDefaultBrowserPromptSurfaces,
          {{"prompt_surface", "modal_dialog_without_settings_illustration"}}},
         {kDefaultBrowserStickyModal,
          {{"IsSticky", "true"}, {"WithSettingsIllustration", "true"}}},
         {kDefaultBrowserSetterSelection, {{"setter_option", "visual_guide"}}}},
        {});
#if BUILDFLAG(IS_WIN)
    EXPECT_EQ(
        GetDefaultBrowserPromptSurface(),
        DefaultBrowserPromptSurface::kModalDialogWithoutSettingsIllustration);
#else
    EXPECT_EQ(GetDefaultBrowserPromptSurface(),
              DefaultBrowserPromptSurface::kInfobar);
#endif
  }
#if BUILDFLAG(IS_WIN)
  {
    base::test::ScopedOSInfoOverride win10_os(
        base::test::ScopedOSInfoOverride::Type::kWin10Pro);
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(kDefaultBrowserPromptSurfacesWin10);
    DefaultBrowserPromptSurface surface = GetDefaultBrowserPromptSurface();
    EXPECT_TRUE(
        surface ==
            DefaultBrowserPromptSurface::kModalDialogWithSettingsIllustration ||
        surface == DefaultBrowserPromptSurface::
                       kModalDialogWithoutSettingsIllustration);
  }
  {
    base::test::ScopedOSInfoOverride win10_os(
        base::test::ScopedOSInfoOverride::Type::kWin10Pro);
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{kDefaultBrowserPromptSurfacesWin10, {}},
         {kDefaultBrowserPromptSurfaces, {{"prompt_surface", "bubble_dialog"}}},
         {kDefaultBrowserSetterSelection, {{"setter_option", "visual_guide"}}}},
        {});
    DefaultBrowserPromptSurface surface = GetDefaultBrowserPromptSurface();
    EXPECT_TRUE(
        surface ==
            DefaultBrowserPromptSurface::kModalDialogWithSettingsIllustration ||
        surface == DefaultBrowserPromptSurface::
                       kModalDialogWithoutSettingsIllustration);
    EXPECT_FALSE(base::FieldTrialList::IsTrialActive(
        std::string("scoped_feature_list_trial_for_") +
        kDefaultBrowserPromptSurfaces.name));
    EXPECT_FALSE(base::FieldTrialList::IsTrialActive(
        std::string("scoped_feature_list_trial_for_") +
        kDefaultBrowserSetterSelection.name));
  }
  {
    base::test::ScopedOSInfoOverride win10_os(
        base::test::ScopedOSInfoOverride::Type::kWin10Pro);
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/{kDefaultBrowserPromptSurfaces},
        /*disabled_features=*/{kDefaultBrowserPromptSurfacesWin10});
    EXPECT_EQ(GetDefaultBrowserPromptSurface(),
              DefaultBrowserPromptSurface::kInfobar);
  }
#endif
}

// Tests that the sticky modal experiment is only activated once a modal dialog
// prompt surface has been selected.
TEST(DefaultBrowserFeaturesTest,
     GetDefaultBrowserPromptSurfaceActivatesStickyModalOnlyForModal) {
#if BUILDFLAG(IS_WIN)
  base::test::ScopedOSInfoOverride win11_os(
      base::test::ScopedOSInfoOverride::Type::kWin11Pro);
#endif
  const std::string sticky_trial_name =
      std::string("scoped_feature_list_trial_for_") +
      kDefaultBrowserStickyModal.name;
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{kDefaultBrowserPromptSurfaces, {{"prompt_surface", "bubble_dialog"}}},
         {kDefaultBrowserStickyModal, {{"IsSticky", "true"}}}},
        {});
    GetDefaultBrowserPromptSurface();
    EXPECT_FALSE(base::FieldTrialList::IsTrialActive(sticky_trial_name));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{kDefaultBrowserPromptSurfaces,
          {{"prompt_surface", "modal_dialog_without_settings_illustration"}}},
         {kDefaultBrowserStickyModal, {{"IsSticky", "true"}}}},
        {});
    GetDefaultBrowserPromptSurface();
#if BUILDFLAG(IS_WIN)
    EXPECT_TRUE(base::FieldTrialList::IsTrialActive(sticky_trial_name));
#else
    EXPECT_FALSE(base::FieldTrialList::IsTrialActive(sticky_trial_name));
#endif
  }
#if BUILDFLAG(IS_WIN)
  {
    base::test::ScopedOSInfoOverride win10_os(
        base::test::ScopedOSInfoOverride::Type::kWin10Pro);
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{kDefaultBrowserPromptSurfacesWin10, {}},
         {kDefaultBrowserStickyModal, {{"IsSticky", "true"}}}},
        {});
    GetDefaultBrowserPromptSurface();
    EXPECT_FALSE(base::FieldTrialList::IsTrialActive(sticky_trial_name));
  }
#endif
}

TEST(DefaultBrowserFeaturesTest, IsDefaultBrowserModalPromptSurfaceEnabled) {
#if BUILDFLAG(IS_WIN)
  const std::string prompt_surfaces_trial_name =
      std::string("scoped_feature_list_trial_for_") +
      kDefaultBrowserPromptSurfaces.name;
  const std::string sticky_trial_name =
      std::string("scoped_feature_list_trial_for_") +
      kDefaultBrowserStickyModal.name;
  {
    base::test::ScopedOSInfoOverride win11_os(
        base::test::ScopedOSInfoOverride::Type::kWin11Pro);
    {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitWithFeaturesAndParameters(
          {{kDefaultBrowserPromptSurfaces,
            {{"prompt_surface", "modal_dialog_with_settings_illustration"}}},
           {kDefaultBrowserStickyModal, {{"IsSticky", "true"}}}},
          {});
      EXPECT_TRUE(IsDefaultBrowserModalPromptSurfaceEnabled());
      EXPECT_FALSE(base::FieldTrialList::IsTrialActive(sticky_trial_name));
    }
    {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitWithFeaturesAndParameters(
          {{kDefaultBrowserPromptSurfaces,
            {{"prompt_surface", "bubble_dialog"}}}},
          {});
      EXPECT_FALSE(IsDefaultBrowserModalPromptSurfaceEnabled());
    }
    {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndDisableFeature(kDefaultBrowserPromptSurfaces);
      EXPECT_FALSE(IsDefaultBrowserModalPromptSurfaceEnabled());
    }
  }
  {
    base::test::ScopedOSInfoOverride win10_os(
        base::test::ScopedOSInfoOverride::Type::kWin10Pro);
    {
      // Win10 enabled with Win11 feature set to bubble_dialog still enables
      // the modal surface without activating Win11 or sticky trials.
      base::test::ScopedFeatureList feature_list;
      feature_list.InitWithFeaturesAndParameters(
          {{kDefaultBrowserPromptSurfacesWin10, {}},
           {kDefaultBrowserPromptSurfaces,
            {{"prompt_surface", "bubble_dialog"}}},
           {kDefaultBrowserStickyModal, {{"IsSticky", "true"}}}},
          {});
      EXPECT_TRUE(IsDefaultBrowserModalPromptSurfaceEnabled());
      EXPECT_FALSE(
          base::FieldTrialList::IsTrialActive(prompt_surfaces_trial_name));
      EXPECT_FALSE(base::FieldTrialList::IsTrialActive(sticky_trial_name));
    }
    {
      // Win10 enabled with Win11 feature disabled still enables the modal.
      base::test::ScopedFeatureList feature_list;
      feature_list.InitWithFeatures(
          /*enabled_features=*/{kDefaultBrowserPromptSurfacesWin10},
          /*disabled_features=*/{kDefaultBrowserPromptSurfaces});
      EXPECT_TRUE(IsDefaultBrowserModalPromptSurfaceEnabled());
    }
    {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitWithFeaturesAndParameters(
          {{kDefaultBrowserPromptSurfaces,
            {{"prompt_surface", "modal_dialog_with_settings_illustration"}}}},
          {kDefaultBrowserPromptSurfacesWin10});
      EXPECT_FALSE(IsDefaultBrowserModalPromptSurfaceEnabled());
      EXPECT_FALSE(
          base::FieldTrialList::IsTrialActive(prompt_surfaces_trial_name));
    }
  }
#else
  EXPECT_FALSE(IsDefaultBrowserModalPromptSurfaceEnabled());
#endif
}

}  // namespace default_browser
