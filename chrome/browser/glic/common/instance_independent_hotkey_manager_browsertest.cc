// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/common/instance_independent_hotkey_manager.h"

#include <utility>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/scoped_glic_provider_override.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_switches.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/command.h"
#include "ui/events/keycodes/keyboard_codes.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/test/run_until.h"
#include "chrome/browser/background/glic/glic_background_mode_manager.h"
#include "chrome/browser/glic/glic_selection_observer.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "chrome/browser/glic/selection/selection_overlay_controller.h"
#include "chrome/browser/selection/page_selection.h"
#include "chrome/common/chrome_features.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test_utils.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/wm/window_pin_util.h"
#include "ui/aura/window.h"
#endif

namespace glic {

// TODO(crbug.com/537331304): Add test coverage for the Android bypass of the
// kGlicHotkeyGlobalScopeEnabled preference.

namespace {

class InstanceIndependentHotkeyManagerBrowserTest : public GlicBrowserTest {
 public:
  InstanceIndependentHotkeyManagerBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(features::kGlicHotkeyLocalScope);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    GlicBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kGlicDev);
  }

  void SetUpOnMainThread() override {
    GlicBrowserTest::SetUpOnMainThread();
    g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                                 true);
    g_browser_process->local_state()->SetBoolean(
        prefs::kGlicHotkeyGlobalScopeEnabled, false);
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

#if BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(InstanceIndependentHotkeyManagerBrowserTest,
                       CanHandleAcceleratorsReturnsFalseWhenLockedFullscreen) {
  auto* hotkey_manager = coordinator().GetHotkeyManagerForTesting();
  EXPECT_TRUE(hotkey_manager->CanHandleAccelerators());

  // Pin the browser window in trusted (locked) fullscreen mode.
  ash::PinWindow(GetBrowser()->GetWindow()->GetNativeWindow(),
                 /*trusted=*/true);
  EXPECT_FALSE(hotkey_manager->CanHandleAccelerators());

  // Unpin the window and verify accelerators can be handled again.
  ash::UnpinWindow(GetBrowser()->GetWindow()->GetNativeWindow());
  EXPECT_TRUE(hotkey_manager->CanHandleAccelerators());
}
#endif

IN_PROC_BROWSER_TEST_F(InstanceIndependentHotkeyManagerBrowserTest,
                       CanHandleAcceleratorsReturnsFalseWhenFreNotCompleted) {
  // Override the FRE status to not completed.
  GetProfile()->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre,
      std::to_underlying(prefs::FreStatus::kNotStarted));

  // Should return false because FRE is not completed.
  EXPECT_FALSE(
      coordinator().GetHotkeyManagerForTesting()->CanHandleAccelerators());
  EXPECT_TRUE(
      InstanceIndependentHotkeyManager::GetActiveToggleHotkey(GetProfile())
          .IsEmpty());
}

IN_PROC_BROWSER_TEST_F(InstanceIndependentHotkeyManagerBrowserTest,
                       AcceleratorPressedLaunchesGlicInLocalScope) {
  base::HistogramTester histogram_tester;
  EXPECT_TRUE(
      coordinator().GetHotkeyManagerForTesting()->CanHandleAccelerators());

  // Simulate the accelerator being pressed in default local scope
  // (launcher=true, global=false).
  TriggerHotkey(LocalHotkeyManager::Command::kPanelToggle);

  // Verify that the panel actually opens and records default hotkey usage.
  ASSERT_OK(WaitForGlicOpen());
  histogram_tester.ExpectUniqueSample("Glic.Usage.Hotkey",
                                      HotkeyUsage::kDefault, 1);
  histogram_tester.ExpectUniqueSample("Glic.Consumer.Usage.Hotkey",
                                      HotkeyUsage::kDefault, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.Usage.Hotkey", 0);
}

IN_PROC_BROWSER_TEST_F(
    InstanceIndependentHotkeyManagerBrowserTest,
    PanelToggleHotkeyRecordsUsageMetricForDefaultAndCustomHotkey) {
  base::HistogramTester histogram_tester;

  // Press the default hotkey to open and then close Glic.
  TriggerHotkey(LocalHotkeyManager::Command::kPanelToggle);
  ASSERT_OK(WaitForGlicOpen());
  histogram_tester.ExpectBucketCount("Glic.Usage.Hotkey", HotkeyUsage::kDefault,
                                     1);
  histogram_tester.ExpectBucketCount("Glic.Usage.Hotkey", HotkeyUsage::kCustom,
                                     0);

  TriggerHotkey(LocalHotkeyManager::Command::kPanelToggle);
  ASSERT_OK(WaitForGlicClose());
  histogram_tester.ExpectBucketCount("Glic.Usage.Hotkey", HotkeyUsage::kDefault,
                                     2);
  histogram_tester.ExpectBucketCount("Glic.Usage.Hotkey", HotkeyUsage::kCustom,
                                     0);

  // Configure a custom panel toggle hotkey and verify kCustom is recorded.
  const ui::Accelerator default_hotkey =
      LocalHotkeyManager::GetDefaultAccelerator(
          LocalHotkeyManager::Command::kPanelToggle);
  const ui::Accelerator custom_hotkey(ui::VKEY_Y, default_hotkey.modifiers());
  g_browser_process->local_state()->SetString(
      prefs::kGlicLauncherHotkey,
      ui::Command::AcceleratorToString(custom_hotkey));

  TriggerHotkey(custom_hotkey);
  ASSERT_OK(WaitForGlicOpen());
  histogram_tester.ExpectBucketCount("Glic.Usage.Hotkey", HotkeyUsage::kDefault,
                                     2);
  histogram_tester.ExpectBucketCount("Glic.Usage.Hotkey", HotkeyUsage::kCustom,
                                     1);
  histogram_tester.ExpectBucketCount("Glic.Consumer.Usage.Hotkey",
                                     HotkeyUsage::kDefault, 2);
  histogram_tester.ExpectBucketCount("Glic.Consumer.Usage.Hotkey",
                                     HotkeyUsage::kCustom, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.Usage.Hotkey", 0);
}

IN_PROC_BROWSER_TEST_F(
    InstanceIndependentHotkeyManagerBrowserTest,
    AcceleratorPressedLaunchesGlicWhenLauncherDisabledAndLocalScopeEnabled) {
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               false);

  EXPECT_TRUE(
      coordinator().GetHotkeyManagerForTesting()->CanHandleAccelerators());

  // Even if the launcher is disabled, local scoped hotkeys should still launch
  // Glic.
  TriggerHotkey(LocalHotkeyManager::Command::kPanelToggle);

  // Verify that the panel actually opens.
  ASSERT_OK(WaitForGlicOpen());
}

IN_PROC_BROWSER_TEST_F(
    InstanceIndependentHotkeyManagerBrowserTest,
    AcceleratorPressedDoesNotLaunchGlicWhenLauncherHotkeyCleared) {
  g_browser_process->local_state()->SetString(prefs::kGlicLauncherHotkey, "");

  TriggerHotkey(LocalHotkeyManager::Command::kPanelToggle);

  WaitForDuration(base::Milliseconds(300));
  EXPECT_FALSE(coordinator().IsAnyPanelShowing());

  // Clearing the pref restores the default shortcut.
  g_browser_process->local_state()->ClearPref(prefs::kGlicLauncherHotkey);
  TriggerHotkey(LocalHotkeyManager::Command::kPanelToggle);
  ASSERT_OK(WaitForGlicOpen());
}

#if BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(InstanceIndependentHotkeyManagerBrowserTest,
                       MigratesLegacyDisabledLauncherPrefToEmptyHotkey) {
  PrefService* local_state = g_browser_process->local_state();
  local_state->SetBoolean(prefs::kGlicLauncherEnabled, false);

  InstanceIndependentHotkeyManager migrated_manager(
      &coordinator(), GetProfile(), /*enabling=*/nullptr);

  EXPECT_FALSE(local_state->HasPrefPath(prefs::kGlicLauncherEnabled));
  EXPECT_EQ(local_state->GetString(prefs::kGlicLauncherHotkey), "");

  TriggerHotkey(LocalHotkeyManager::Command::kPanelToggle);
  WaitForDuration(base::Milliseconds(300));
  EXPECT_FALSE(coordinator().IsAnyPanelShowing());
}
#endif

#if !BUILDFLAG(IS_ANDROID)
// With global scope, the active toggle hotkey is what the OS actually
// registered: the configured hotkey, or an empty one if registration failed.
IN_PROC_BROWSER_TEST_F(InstanceIndependentHotkeyManagerBrowserTest,
                       ActiveToggleHotkeyIsRegisteredGlobalHotkey) {
  if (!InstanceIndependentHotkeyManager::IsGlobalHotkeySupported()) {
    GTEST_SKIP() << "OS-global hotkeys aren't supported";
  }
  g_browser_process->local_state()->SetBoolean(
      prefs::kGlicHotkeyGlobalScopeEnabled, true);
  GlicBackgroundModeManager* manager = GlicBackgroundModeManager::GetInstance();
  ASSERT_TRUE(manager);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !manager->RegisteredHotkeyForTesting().empty(); }));

  EXPECT_EQ(
      InstanceIndependentHotkeyManager::GetActiveToggleHotkey(GetProfile()),
      manager->RegisteredHotkeyForTesting().at(static_cast<size_t>(
          GlicBackgroundModeManager::HotkeyIndex::kPanelKey)));
}

IN_PROC_BROWSER_TEST_F(InstanceIndependentHotkeyManagerBrowserTest,
                       AcceleratorPressedReturnsFalseWhenGlobalScopeEnabled) {
  if (!InstanceIndependentHotkeyManager::IsGlobalHotkeySupported()) {
    GTEST_SKIP() << "OS-global hotkeys aren't supported";
  }
  base::HistogramTester histogram_tester;
  g_browser_process->local_state()->SetBoolean(
      prefs::kGlicHotkeyGlobalScopeEnabled, true);

  // Since global scope is enabled, the local manager should return false
  // (pass-through) without emitting Glic.Usage.Hotkey.
  EXPECT_FALSE(coordinator().GetHotkeyManagerForTesting()->AcceleratorPressed(
      LocalHotkeyManager::Command::kPanelToggle));
  EXPECT_FALSE(coordinator().GetHotkeyManagerForTesting()->AcceleratorPressed(
      LocalHotkeyManager::Command::kPanelToggle,
      LocalHotkeyManager::GetDefaultAccelerator(
          LocalHotkeyManager::Command::kPanelToggle)));

  // Verify that the panel is not showing and no hotkey usage was recorded.
  EXPECT_FALSE(coordinator().IsAnyPanelShowing());
  histogram_tester.ExpectTotalCount("Glic.Usage.Hotkey", 0);
}

#if !BUILDFLAG(IS_CHROMEOS)
// When OS-global hotkeys aren't supported (e.g. on Wayland), the hotkey is
// handled locally even in Global scope.
IN_PROC_BROWSER_TEST_F(
    InstanceIndependentHotkeyManagerBrowserTest,
    AcceleratorPressedLaunchesGlicInGlobalScopeWithoutGlobalHotkeys) {
  if (InstanceIndependentHotkeyManager::IsGlobalHotkeySupported()) {
    GTEST_SKIP() << "OS-global hotkeys are supported";
  }
  base::HistogramTester histogram_tester;
  g_browser_process->local_state()->SetBoolean(
      prefs::kGlicHotkeyGlobalScopeEnabled, true);

  TriggerHotkey(LocalHotkeyManager::Command::kPanelToggle);

  ASSERT_OK(WaitForGlicOpen());
  histogram_tester.ExpectUniqueSample("Glic.Usage.Hotkey",
                                      HotkeyUsage::kDefault, 1);
  histogram_tester.ExpectUniqueSample("Glic.Consumer.Usage.Hotkey",
                                      HotkeyUsage::kDefault, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.Usage.Hotkey", 0);
}
#endif

IN_PROC_BROWSER_TEST_F(InstanceIndependentHotkeyManagerBrowserTest,
                       CaptureRegionHotkeyOpensGlicWhenPromptBoxDisabled) {
  CreateAndActivateTab(GetSimpleTestUrl());
  EXPECT_FALSE(coordinator().IsAnyPanelShowing());

  TriggerHotkey(LocalHotkeyManager::Command::kCaptureRegion);

  ASSERT_OK(WaitForGlicOpen());
}

class InstanceIndependentHotkeyManagerPromptBoxBrowserTest
    : public InstanceIndependentHotkeyManagerBrowserTest {
 public:
  InstanceIndependentHotkeyManagerPromptBoxBrowserTest() {
    prompt_box_feature_list_.InitWithFeatures(
        {::features::kGlicCaptureRegion,
         features::kGlicSelectionOverlayPromptBox},
        {});
  }

  void SetUpOnMainThread() override {
    GlicBrowserTest::SetUpOnMainThread();
    g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                                 false);
    g_browser_process->local_state()->SetBoolean(
        prefs::kGlicHotkeyGlobalScopeEnabled, false);
  }

 private:
  base::test::ScopedFeatureList prompt_box_feature_list_;
};

IN_PROC_BROWSER_TEST_F(InstanceIndependentHotkeyManagerPromptBoxBrowserTest,
                       CaptureRegionHotkeyOpensOverlayWithoutPanelWhenClosed) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);
  EXPECT_FALSE(GlicSidePanelCoordinator::IsShowing(tab));
  EXPECT_FALSE(coordinator().IsAnyPanelShowing());

  base::HistogramTester histogram_tester;
  TriggerHotkey(LocalHotkeyManager::Command::kCaptureRegion);

  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));
  EXPECT_EQ(controller->GetSelectedRegionCount(), 0u);
  EXPECT_FALSE(GlicSidePanelCoordinator::IsShowing(tab));
  EXPECT_FALSE(coordinator().IsAnyPanelShowing());
  histogram_tester.ExpectBucketCount(
      "Glic.Invoke.InvocationSource",
      mojom::InvocationSource::kCaptureRegionHotkey, 0);

  controller->Close();
}

IN_PROC_BROWSER_TEST_F(
    InstanceIndependentHotkeyManagerPromptBoxBrowserTest,
    CaptureRegionHotkeyPreselectsTextSelectionWhenPanelClosed) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  auto* selection_observer = GlicSelectionObserver::From(tab);
  ASSERT_TRUE(selection_observer);

  web_contents->SelectAll();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return selection_observer->GetCurrentSelectionBounds().has_value();
  }));
  EXPECT_FALSE(GlicSidePanelCoordinator::IsShowing(tab));

  base::HistogramTester histogram_tester;
  TriggerHotkey(LocalHotkeyManager::Command::kCaptureRegion);

  ASSERT_OK(RunUntilEqual(
      [&]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));
  EXPECT_EQ(controller->GetSelectedRegionCount(), 1u);
  EXPECT_FALSE(GlicSidePanelCoordinator::IsShowing(tab));
  EXPECT_FALSE(coordinator().IsAnyPanelShowing());
  histogram_tester.ExpectBucketCount(
      "Glic.Invoke.InvocationSource",
      mojom::InvocationSource::kCaptureRegionHotkey, 0);

  controller->Close();
}

IN_PROC_BROWSER_TEST_F(InstanceIndependentHotkeyManagerPromptBoxBrowserTest,
                       CaptureRegionHotkeyPreselectsLongTextSelection) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  content::WebContents* web_contents = tab->GetContents();
  auto* controller =
      SelectionOverlayController::FromTabWebContents(web_contents);
  ASSERT_TRUE(controller);
  auto* selection_observer = GlicSelectionObserver::From(tab);
  ASSERT_TRUE(selection_observer);

  web_contents->Focus();
  ASSERT_TRUE(content::ExecJs(
      web_contents,
      R"js(document.body.innerHTML = '<p>' + 'a'.repeat(1200) + '</p>';)js"));
  web_contents->SelectAll();
  ASSERT_TRUE(base::test::RunUntil([selection_observer]() {
    return selection_observer->GetCurrentSelectionBounds().has_value();
  }));
  EXPECT_FALSE(selection_observer->IsSelectionEligibleForDisplay());
  ASSERT_TRUE(::selection::PageSelection::From(tab));
  EXPECT_TRUE(::selection::PageSelection::From(tab)->GetText().empty());

  TriggerHotkey(LocalHotkeyManager::Command::kCaptureRegion);
  ASSERT_OK(RunUntilEqual(
      [controller]() { return controller->state(); },
      SelectionOverlayController::State::kOverlay,
      "Timeout waiting for SelectionOverlayController state to be kOverlay"));
  EXPECT_EQ(controller->GetSelectedRegionCount(), 1u);
  EXPECT_EQ(::selection::PageSelection::From(tab)->GetText(),
            selection_observer->GetSelectedText());
  EXPECT_FALSE(selection_observer->IsSelectionEligibleForDisplay());

  controller->Close();
  EXPECT_TRUE(::selection::PageSelection::From(tab)->GetText().empty());
}

IN_PROC_BROWSER_TEST_F(InstanceIndependentHotkeyManagerPromptBoxBrowserTest,
                       CaptureRegionHotkeyInvokesGlicWhenPanelOpen) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_TRUE(OpenGlicForActiveTab().has_value());
  ASSERT_TRUE(GlicSidePanelCoordinator::IsShowing(tab));

  base::HistogramTester histogram_tester;
  TriggerHotkey(LocalHotkeyManager::Command::kCaptureRegion);

  histogram_tester.ExpectUniqueSample(
      "Glic.Invoke.InvocationSource",
      mojom::InvocationSource::kCaptureRegionHotkey, 1);
  EXPECT_TRUE(GlicSidePanelCoordinator::IsShowing(tab));
}
#endif

class InstanceIndependentHotkeyManagerFeatureDisabledBrowserTest
    : public GlicBrowserTest {
 public:
  InstanceIndependentHotkeyManagerFeatureDisabledBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(features::kGlicHotkeyLocalScope);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    GlicBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kGlicDev);
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// On ChromeOS, the global hotkey is registered with ash's accelerator
// controller, which FocusManager::ProcessAccelerator() falls through to, so
// triggering the hotkey from the browser opens the panel via the global path.
#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(
    InstanceIndependentHotkeyManagerFeatureDisabledBrowserTest,
    AcceleratorPressedDoesNotLaunchGlicWhenLauncherEnabled) {
  if (!InstanceIndependentHotkeyManager::IsGlobalHotkeySupported()) {
    GTEST_SKIP() << "OS-global hotkeys aren't supported";
  }
  base::HistogramTester histogram_tester;
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               true);

  // If the feature is disabled, the local manager should return false (pass
  // through to the global manager) even if the launcher is enabled.
  EXPECT_FALSE(coordinator().GetHotkeyManagerForTesting()->AcceleratorPressed(
      LocalHotkeyManager::Command::kPanelToggle));

  // Hotkey is global and should not be handled locally.
  TriggerHotkey(LocalHotkeyManager::Command::kPanelToggle);

  // Verify that the panel is not showing and no local usage metric was emitted.
  WaitForDuration(base::Milliseconds(300));
  EXPECT_FALSE(coordinator().IsAnyPanelShowing());
  histogram_tester.ExpectTotalCount("Glic.Usage.Hotkey", 0);
}
#endif

#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)
// When OS-global hotkeys aren't supported (e.g. on Wayland), the hotkey is
// handled locally instead.
IN_PROC_BROWSER_TEST_F(
    InstanceIndependentHotkeyManagerFeatureDisabledBrowserTest,
    AcceleratorPressedLaunchesGlicWithoutGlobalHotkeys) {
  if (InstanceIndependentHotkeyManager::IsGlobalHotkeySupported()) {
    GTEST_SKIP() << "OS-global hotkeys are supported";
  }
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               true);

  EXPECT_TRUE(
      coordinator().GetHotkeyManagerForTesting()->CanHandleAccelerators());
  TriggerHotkey(LocalHotkeyManager::Command::kPanelToggle);

  ASSERT_OK(WaitForGlicOpen());
}
#endif

IN_PROC_BROWSER_TEST_F(
    InstanceIndependentHotkeyManagerFeatureDisabledBrowserTest,
    AcceleratorPressedDoesNotLaunchGlicWhenLauncherDisabled) {
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               false);

  // When launcher is disabled and feature is disabled, hotkeys are disabled.
  EXPECT_FALSE(
      coordinator().GetHotkeyManagerForTesting()->CanHandleAccelerators());

  TriggerHotkey(LocalHotkeyManager::Command::kPanelToggle);

  // Verify that the panel is not showing.
  WaitForDuration(base::Milliseconds(300));
  EXPECT_FALSE(coordinator().IsAnyPanelShowing());
}

// Gemini Enterprise doesn't support the OS-global hotkey, so the hotkey is
// always handled locally, even when the local scope feature is disabled.
class InstanceIndependentHotkeyManagerGeminiEnterpriseBrowserTest
    : public InstanceIndependentHotkeyManagerFeatureDisabledBrowserTest {
 private:
  ScopedGlicProviderOverride provider_override_{
      GlicProvider::kGeminiEnterprise};
};

IN_PROC_BROWSER_TEST_F(
    InstanceIndependentHotkeyManagerGeminiEnterpriseBrowserTest,
    AcceleratorPressedLaunchesGlicWhenLauncherDisabled) {
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               false);

  EXPECT_TRUE(
      coordinator().GetHotkeyManagerForTesting()->CanHandleAccelerators());

  TriggerHotkey(LocalHotkeyManager::Command::kPanelToggle);

  ASSERT_OK(WaitForGlicOpen());
}

IN_PROC_BROWSER_TEST_F(
    InstanceIndependentHotkeyManagerGeminiEnterpriseBrowserTest,
    AcceleratorPressedLaunchesGlicWhenGlobalScopeEnabled) {
  base::HistogramTester histogram_tester;
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               true);
#if !BUILDFLAG(IS_ANDROID)
  g_browser_process->local_state()->SetBoolean(
      prefs::kGlicHotkeyGlobalScopeEnabled, true);
#endif

  EXPECT_TRUE(
      coordinator().GetHotkeyManagerForTesting()->CanHandleAccelerators());

  TriggerHotkey(LocalHotkeyManager::Command::kPanelToggle);

  ASSERT_OK(WaitForGlicOpen());
  histogram_tester.ExpectUniqueSample("Glic.Usage.Hotkey",
                                      HotkeyUsage::kDefault, 1);
  histogram_tester.ExpectUniqueSample("Glic.Enterprise.Usage.Hotkey",
                                      HotkeyUsage::kDefault, 1);
  histogram_tester.ExpectTotalCount("Glic.Consumer.Usage.Hotkey", 0);
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(
    InstanceIndependentHotkeyManagerGeminiEnterpriseBrowserTest,
    CaptureRegionHotkeyNotRegistered) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  auto* controller =
      SelectionOverlayController::FromTabWebContents(tab->GetContents());
  ASSERT_TRUE(controller);

  EXPECT_FALSE(coordinator().GetHotkeyManagerForTesting()->AcceleratorPressed(
      LocalHotkeyManager::Command::kCaptureRegion));

  TriggerHotkey(LocalHotkeyManager::Command::kCaptureRegion);

  EXPECT_NE(controller->state(), SelectionOverlayController::State::kOverlay);
  EXPECT_FALSE(coordinator().IsAnyPanelShowing());
}
#endif

}  // namespace
}  // namespace glic
