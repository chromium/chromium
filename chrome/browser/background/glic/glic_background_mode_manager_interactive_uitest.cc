// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/background/glic/glic_background_mode_manager.h"

#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/glic/common/local_hotkey_manager.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/global_features.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/command.h"
#include "ui/base/accelerators/global_accelerator_listener/global_accelerator_listener.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"

namespace glic {

// Tests that register real OS-global hotkeys via
// `ui::GlobalAcceleratorListener` must run serially in `interactive_ui_tests`
// to avoid cross-process hotkey registration collisions on X11 and Windows.
class GlicBackgroundModeManagerUiTest : public GlicBrowserTest {
 public:
  void SetUpInProcessBrowserTestFixture() override {
    GlicBrowserTest::SetUpInProcessBrowserTestFixture();
    feature_list_.InitWithFeatures({features::kGlicCaptureRegion}, {});
  }

  void SetUpOnMainThread() override {
    GlicBrowserTest::SetUpOnMainThread();
    g_browser_process->local_state()->SetBoolean(
        prefs::kGlicHotkeyGlobalScopeEnabled, true);
  }

  void TearDownOnMainThread() override {
    // Disable glic so that the glic_background_mode_manager won't prevent the
    // browser process from closing which causes the test to hang.
    g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                                 false);
    g_browser_process->local_state()->SetBoolean(
        prefs::kGlicHotkeyGlobalScopeEnabled, false);
    GlicBrowserTest::TearDownOnMainThread();
  }

  bool IsHotkeySupported() {
    auto* const global_shortcut_listener =
        ui::GlobalAcceleratorListener::GetInstance();
    return global_shortcut_listener != nullptr &&
           !global_shortcut_listener->IsRegistrationHandledExternally();
  }

  void RegisterLauncherHotkey(ui::Accelerator updated_hotkey) {
    g_browser_process->local_state()->SetString(
        prefs::kGlicLauncherHotkey,
        ui::Command::AcceleratorToString(updated_hotkey));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicBackgroundModeManagerUiTest,
                       UpdateHotkeyWhileEnabled) {
  if (!IsHotkeySupported()) {
    GTEST_SKIP() << "Test does not apply to this platform.";
  }
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               true);
  GlicBackgroundModeManager* const manager =
      g_browser_process->GetFeatures()->glic_background_mode_manager();
  EXPECT_EQ(LocalHotkeyManager::GetDefaultAccelerator(
                LocalHotkeyManager::Command::kPanelToggle),
            manager->RegisteredHotkeyForTesting().at(static_cast<size_t>(
                GlicBackgroundModeManager::HotkeyIndex::kPanelKey)));

  ui::Accelerator updated_hotkey(ui::VKEY_A, ui::EF_CONTROL_DOWN);
  RegisterLauncherHotkey(updated_hotkey);
  EXPECT_EQ(updated_hotkey,
            manager->RegisteredHotkeyForTesting().at(static_cast<size_t>(
                GlicBackgroundModeManager::HotkeyIndex::kPanelKey)));
}

IN_PROC_BROWSER_TEST_F(GlicBackgroundModeManagerUiTest,
                       UpdateHotkeyWhileDisabled) {
  if (!IsHotkeySupported()) {
    GTEST_SKIP() << "Test does not apply to this platform.";
  }
  PrefService* const pref_service = g_browser_process->local_state();
  pref_service->SetBoolean(prefs::kGlicHotkeyGlobalScopeEnabled, false);
  ASSERT_FALSE(pref_service->GetBoolean(prefs::kGlicLauncherEnabled));
  GlicBackgroundModeManager* const manager =
      g_browser_process->GetFeatures()->glic_background_mode_manager();
  EXPECT_TRUE(manager->RegisteredHotkeyForTesting().empty());

  // If the hotkey pref were to somehow change even while glic was disabled,
  // the manager should not register the hotkey.
  ui::Accelerator updated_hotkey(ui::VKEY_A, ui::EF_CONTROL_DOWN);
  RegisterLauncherHotkey(updated_hotkey);
  EXPECT_TRUE(manager->RegisteredHotkeyForTesting().empty());

  // Re-enabling glic should register the updated hotkey pref.
  pref_service->SetBoolean(prefs::kGlicLauncherEnabled, true);
  pref_service->SetBoolean(prefs::kGlicHotkeyGlobalScopeEnabled, true);
  EXPECT_EQ(updated_hotkey,
            manager->RegisteredHotkeyForTesting().at(static_cast<size_t>(
                GlicBackgroundModeManager::HotkeyIndex::kPanelKey)));
}

IN_PROC_BROWSER_TEST_F(GlicBackgroundModeManagerUiTest,
                       RegisterInvalidAccelerator) {
  if (!IsHotkeySupported()) {
    GTEST_SKIP() << "Test does not apply to this platform.";
  }
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               true);
  GlicBackgroundModeManager* const manager =
      g_browser_process->GetFeatures()->glic_background_mode_manager();

  // Registering an invalid hotkey should fail.
  ui::Accelerator updated_hotkey(ui::VKEY_A, ui::EF_NONE);
  RegisterLauncherHotkey(updated_hotkey);
  EXPECT_TRUE(manager->RegisteredHotkeyForTesting().empty());
}

IN_PROC_BROWSER_TEST_F(GlicBackgroundModeManagerUiTest,
                       SuspendShortcutAndRegisterAccelerator) {
  if (!IsHotkeySupported()) {
    GTEST_SKIP() << "Test does not apply to this platform.";
  }
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               true);
  GlicBackgroundModeManager* const manager =
      g_browser_process->GetFeatures()->glic_background_mode_manager();

  auto* const global_accelerator_listener =
      ui::GlobalAcceleratorListener::GetInstance();
  global_accelerator_listener->SetShortcutHandlingSuspended(true);
  ui::Accelerator updated_hotkey(ui::VKEY_A,
                                 ui::EF_CONTROL_DOWN | ui::EF_SHIFT_DOWN);
  RegisterLauncherHotkey(updated_hotkey);

  EXPECT_EQ(updated_hotkey,
            manager->RegisteredHotkeyForTesting().at(static_cast<size_t>(
                GlicBackgroundModeManager::HotkeyIndex::kPanelKey)));
  EXPECT_TRUE(global_accelerator_listener->IsShortcutHandlingSuspended());
}

// Test that hotkey is logged when pressed.
IN_PROC_BROWSER_TEST_F(GlicBackgroundModeManagerUiTest, HotkeyPressed) {
  if (!IsHotkeySupported()) {
    GTEST_SKIP() << "Test does not apply to this platform.";
  }
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               true);
  base::HistogramTester histogram_tester;
  GlicBackgroundModeManager* const manager =
      g_browser_process->GetFeatures()->glic_background_mode_manager();

  ui::Accelerator default_hotkey = LocalHotkeyManager::GetDefaultAccelerator(
      LocalHotkeyManager::Command::kPanelToggle);
  EXPECT_EQ(default_hotkey,
            manager->RegisteredHotkeyForTesting().at(static_cast<size_t>(
                GlicBackgroundModeManager::HotkeyIndex::kPanelKey)));
  manager->HandleHotkey(default_hotkey);
  histogram_tester.ExpectBucketCount("Glic.Usage.Hotkey", HotkeyUsage::kDefault,
                                     1);
  histogram_tester.ExpectBucketCount("Glic.Usage.Hotkey", HotkeyUsage::kCustom,
                                     0);
  histogram_tester.ExpectBucketCount("Glic.Consumer.Usage.Hotkey",
                                     HotkeyUsage::kDefault, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.Usage.Hotkey", 0);

  ui::Accelerator custom_hotkey(ui::VKEY_A, ui::EF_CONTROL_DOWN);
  RegisterLauncherHotkey(custom_hotkey);
  EXPECT_EQ(custom_hotkey,
            manager->RegisteredHotkeyForTesting().at(static_cast<size_t>(
                GlicBackgroundModeManager::HotkeyIndex::kPanelKey)));
  manager->HandleHotkey(custom_hotkey);
  histogram_tester.ExpectBucketCount("Glic.Usage.Hotkey", HotkeyUsage::kDefault,
                                     1);
  histogram_tester.ExpectBucketCount("Glic.Usage.Hotkey", HotkeyUsage::kCustom,
                                     1);
  histogram_tester.ExpectBucketCount("Glic.Consumer.Usage.Hotkey",
                                     HotkeyUsage::kCustom, 1);
  histogram_tester.ExpectTotalCount("Glic.Enterprise.Usage.Hotkey", 0);
}

}  // namespace glic
