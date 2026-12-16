// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "ash/accessibility/accessibility_controller.h"
#include "ash/accessibility/ui/accessibility_confirmation_dialog.h"
#include "ash/accessibility/ui/accessibility_focus_ring_controller_impl.h"
#include "ash/accessibility/ui/accessibility_focus_ring_group.h"
#include "ash/constants/ash_extension_constants.h"
#include "ash/constants/ash_features.h"
#include "ash/constants/ash_pref_names.h"
#include "ash/display/screen_orientation_controller_test_api.h"
#include "ash/public/cpp/accessibility_controller_enums.h"
#include "ash/public/cpp/accessibility_focus_ring_info.h"
#include "ash/shell.h"
#include "ash/system/accessibility/facegaze_bubble_controller.h"
#include "ash/system/accessibility/facegaze_bubble_view.h"
#include "ash/system/accessibility/hover_text_bubble_controller.h"
#include "ash/system/accessibility/hover_text_bubble_view.h"
#include "ash/webui/settings/public/constants/routes_util.h"
#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "chrome/browser/ash/accessibility/accessibility_manager.h"
#include "chrome/browser/ash/accessibility/accessibility_test_utils.h"
#include "chrome/browser/ash/accessibility/dictation_bubble_test_helper.h"
#include "chrome/browser/ash/system_web_apps/system_web_app_manager.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/settings_window_manager_chromeos.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chromeos/ash/experiences/extensions/common/api/accessibility_private.h"
#include "components/account_id/account_id.h"
#include "components/prefs/pref_service.h"
#include "components/session_manager/core/session_manager.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/extension_event_histogram_value.h"
#include "extensions/browser/extension_registry_test_helper.h"
#include "extensions/browser/test_event_router_observer.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/result_catcher.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/base/ui_base_features.h"
#include "ui/display/screen.h"
#include "ui/display/test/display_manager_test_api.h"
#include "ui/events/base_event_utils.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"

namespace ash {
namespace {
// Written to match function in components/live_caption/caption_util.h
bool IsLiveCaptionFeatureSupported() {
  return base::FeatureList::IsEnabled(
      ash::features::kOnDeviceSpeechRecognition);
}
}  // namespace

using ContextType = extensions::browser_test_util::ContextType;

class AccessibilityPrivateApiTest
    : public extensions::ExtensionApiTest,
      public testing::WithParamInterface<ContextType> {
 public:
  AccessibilityPrivateApiTest() : ExtensionApiTest(GetParam()) {}
  ~AccessibilityPrivateApiTest() override = default;
  AccessibilityPrivateApiTest& operator=(const AccessibilityPrivateApiTest&) =
      delete;
  AccessibilityPrivateApiTest(const AccessibilityPrivateApiTest&) = delete;

 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    ExtensionApiTest::SetUpCommandLine(command_line);
    scoped_feature_list_.InitWithFeatures(
        {// Live Caption only works if on-device speech recognition is
         // available.
         ash::features::kOnDeviceSpeechRecognition,
         ::features::kAccessibilityChromeVoxJapaneseBraille},
        /*disabled_features=*/{});
  }

  void SetUpOnMainThread() override {
    ExtensionApiTest::SetUpOnMainThread();
    dictation_bubble_test_helper_ =
        std::make_unique<DictationBubbleTestHelper>();
  }

  [[nodiscard]] bool RunSubtest(const char* subtest) {
    std::string path = "accessibility_private";
    return RunExtensionTest(path.c_str(), {.custom_arg = subtest});
  }

  DictationBubbleTestHelper* dictation_bubble_test_helper() {
    return dictation_bubble_test_helper_.get();
  }

  std::u16string_view GetFaceGazeBubbleText() {
    FaceGazeBubbleController* controller =
        Shell::Get()
            ->accessibility_controller()
            ->GetFaceGazeBubbleControllerForTest();
    return controller->facegaze_bubble_view_->GetTextForTesting();
  }

  void EnsureAccessibilityCommonLoaded(Profile* profile) {
    extensions::ExtensionRegistryTestHelper registry_helper(
        extension_misc::kAccessibilityCommonExtensionId, profile);
    // AccessibilityCommon loads when autoclick is enabled, or dictation, face
    // control, or hover text (when the feature flag is on). Autoclick does not
    // have any network downloads and is not behind a flag, making it reliable
    // for ensuring AccessibilityCommon is loaded in browser tests.
    profile->GetPrefs()->SetBoolean(prefs::kAccessibilityAutoclickEnabled,
                                    true);
    ASSERT_TRUE(registry_helper.WaitForManifestVersion().has_value());
  }

  void TriggerPostUnloadAccessibilityCommonForTest() {
    AccessibilityManager::Get()->PostUnloadAccessibilityCommon();
  }

  AccountId GetAccountIdForTest() const {
    return AccessibilityManager::Get()->account_id_;
  }

  bool GetLastHoverTextBubblePropsVisibleForTest() const {
    return AccessibilityManager::Get()->last_hover_text_bubble_props_.visible;
  }

 private:
  std::unique_ptr<DictationBubbleTestHelper> dictation_bubble_test_helper_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest, SendSyntheticKeyEvent) {
  ASSERT_TRUE(RunSubtest("testSendSyntheticKeyEvent")) << message_;
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest,
                       GetDisplayNameForLocaleTest) {
  ASSERT_TRUE(RunSubtest("testGetDisplayNameForLocale")) << message_;
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest, EnableLiveCaption) {
  ASSERT_TRUE(IsLiveCaptionFeatureSupported());

  PrefService* prefs = AccessibilityManager::Get()->profile()->GetPrefs();

  ASSERT_FALSE(
      prefs->GetBoolean("accessibility.captions.live_caption_enabled"));
  ASSERT_TRUE(RunSubtest("testEnableLiveCaption")) << message_;
  ASSERT_TRUE(prefs->GetBoolean("accessibility.captions.live_caption_enabled"));
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest, OpenSettingsSubpage) {
  Profile* profile = AccessibilityManager::Get()->profile();

  // Install the Settings App.
  SystemWebAppManager::GetForTest(profile)->InstallSystemAppsForTesting();

  ASSERT_TRUE(RunSubtest("testOpenSettingsSubpage")) << message_;

  chrome::SettingsWindowManager* settings_manager =
      chrome::SettingsWindowManager::GetInstance();

  BrowserWindowInterface* settings_browser =
      settings_manager->FindBrowserForProfile(profile);
  EXPECT_NE(nullptr, settings_browser);

  content::WebContents* web_contents =
      settings_browser->GetTabStripModel()->GetWebContentsAt(0);

  EXPECT_TRUE(WaitForLoadStop(web_contents));

  EXPECT_EQ(
      GURL(chromeos::settings::GetOSSettingsUrl("manageAccessibility/tts")),
      web_contents->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest,
                       OpenSettingsSubpage_InvalidSubpage) {
  Profile* profile = AccessibilityManager::Get()->profile();

  // Install the Settings App.
  SystemWebAppManager::GetForTest(profile)->InstallSystemAppsForTesting();

  ASSERT_TRUE(RunSubtest("testOpenSettingsSubpageInvalidSubpage")) << message_;

  chrome::SettingsWindowManager* settings_manager =
      chrome::SettingsWindowManager::GetInstance();

  // Invalid subpage should not open settings window.
  BrowserWindowInterface* settings_browser =
      settings_manager->FindBrowserForProfile(profile);
  EXPECT_EQ(nullptr, settings_browser);
}

template <bool enabled>
class AccessibilityPrivateApiFeatureTest : public AccessibilityPrivateApiTest {
 public:
  AccessibilityPrivateApiFeatureTest() = default;
  ~AccessibilityPrivateApiFeatureTest() override = default;
  AccessibilityPrivateApiFeatureTest& operator=(
      const AccessibilityPrivateApiFeatureTest&) = delete;
  AccessibilityPrivateApiFeatureTest(
      const AccessibilityPrivateApiFeatureTest&) = delete;

  // AccessibilityPrivateApiTest:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    AccessibilityPrivateApiTest::SetUpCommandLine(command_line);
    if (enabled) {
      scoped_feature_list_.InitAndEnableFeature(
          ::features::kExperimentalAccessibilityDictationContextChecking);
    } else {
      scoped_feature_list_.InitAndDisableFeature(
          ::features::kExperimentalAccessibilityDictationContextChecking);
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

using AccessibilityPrivateApiFeatureDisabledTest =
    AccessibilityPrivateApiFeatureTest<false>;
using AccessibilityPrivateApiFeatureEnabledTest =
    AccessibilityPrivateApiFeatureTest<true>;

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiFeatureDisabledTest,
                       IsFeatureEnabled_FeatureDisabled) {
  ASSERT_TRUE(RunSubtest("testFeatureDisabled")) << message_;
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiFeatureEnabledTest,
                       IsFeatureEnabled_FeatureEnabled) {
  ASSERT_TRUE(RunSubtest("testFeatureEnabled")) << message_;
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest, IsFeatureUnknown) {
  ASSERT_TRUE(RunSubtest("testFeatureUnknown")) << message_;
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest, AcceptConfirmationDialog) {
  ASSERT_TRUE(RunSubtest("testAcceptConfirmationDialog")) << message_;

  // The test has requested to open the confirmation dialog. Check that
  // it was created, then confirm it.
  AccessibilityConfirmationDialog* dialog_ =
      Shell::Get()->accessibility_controller()->GetConfirmationDialogForTest();
  ASSERT_NE(dialog_, nullptr);

  EXPECT_EQ(dialog_->GetWindowTitle(), u"Confirm me! 🐶");

  // Accept the dialog and wait for the JS test to get the confirmation.
  extensions::ResultCatcher catcher;
  dialog_->Accept();
  EXPECT_TRUE(catcher.GetNextResult()) << catcher.message();
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest, CancelConfirmationDialog) {
  ASSERT_TRUE(RunSubtest("testCancelConfirmationDialog")) << message_;

  // The test has requested to open the confirmation dialog. Check that
  // it was created, then cancel it.
  AccessibilityConfirmationDialog* dialog_ =
      Shell::Get()->accessibility_controller()->GetConfirmationDialogForTest();
  ASSERT_NE(dialog_, nullptr);

  EXPECT_EQ(dialog_->GetWindowTitle(), u"Cancel me!");

  // Cancel the dialog and wait for the JS test to get the callback.
  extensions::ResultCatcher catcher;
  dialog_->Cancel();
  EXPECT_TRUE(catcher.GetNextResult()) << catcher.message();
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest, CloseConfirmationDialog) {
  ASSERT_TRUE(RunSubtest("testCancelConfirmationDialog")) << message_;

  // The test has requested to open the confirmation dialog. Check that
  // it was created, then close it.
  AccessibilityConfirmationDialog* dialog_ =
      Shell::Get()->accessibility_controller()->GetConfirmationDialogForTest();
  ASSERT_TRUE(dialog_ != nullptr);

  EXPECT_EQ(dialog_->GetWindowTitle(), u"Cancel me!");

  // Close the dialog and wait for the JS test to get the callback.
  extensions::ResultCatcher catcher;
  dialog_->Close();
  EXPECT_TRUE(catcher.GetNextResult()) << catcher.message();
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest, UpdateDictationBubble) {
  // Enable Dictation to allow the API to work.
  Shell::Get()->accessibility_controller()->dictation().SetEnabled(true);

  // This test requires some back and forth communication between C++ and JS.
  // Use message listeners to force the synchronicity of this test.
  ExtensionTestMessageListener standby_listener("Standby",
                                                ReplyBehavior::kWillReply);
  ExtensionTestMessageListener show_text_listener("Show text",
                                                  ReplyBehavior::kWillReply);
  ExtensionTestMessageListener macro_success_listener(
      "Show macro success", ReplyBehavior::kWillReply);
  ExtensionTestMessageListener reset_listener("Reset",
                                              ReplyBehavior::kWillReply);
  ExtensionTestMessageListener hide_listener("Hide");

  extensions::ResultCatcher result_catcher;
  ASSERT_TRUE(RunSubtest("testUpdateDictationBubble")) << message_;

  ASSERT_TRUE(standby_listener.WaitUntilSatisfied());
  EXPECT_TRUE(dictation_bubble_test_helper()->IsVisible());
  EXPECT_EQ(std::u16string(), dictation_bubble_test_helper()->GetText());
  EXPECT_EQ(DictationBubbleIconType::kStandby,
            dictation_bubble_test_helper()->GetVisibleIcon());
  standby_listener.Reply("Continue");

  ASSERT_TRUE(show_text_listener.WaitUntilSatisfied());
  EXPECT_TRUE(dictation_bubble_test_helper()->IsVisible());
  EXPECT_EQ(u"Hello", dictation_bubble_test_helper()->GetText());
  EXPECT_EQ(DictationBubbleIconType::kHidden,
            dictation_bubble_test_helper()->GetVisibleIcon());
  show_text_listener.Reply("Continue");

  ASSERT_TRUE(macro_success_listener.WaitUntilSatisfied());
  EXPECT_TRUE(dictation_bubble_test_helper()->IsVisible());
  EXPECT_EQ(u"Hello", dictation_bubble_test_helper()->GetText());
  EXPECT_EQ(DictationBubbleIconType::kMacroSuccess,
            dictation_bubble_test_helper()->GetVisibleIcon());
  macro_success_listener.Reply("Continue");

  ASSERT_TRUE(reset_listener.WaitUntilSatisfied());
  EXPECT_TRUE(dictation_bubble_test_helper()->IsVisible());
  EXPECT_EQ(std::u16string(), dictation_bubble_test_helper()->GetText());
  EXPECT_EQ(DictationBubbleIconType::kStandby,
            dictation_bubble_test_helper()->GetVisibleIcon());
  reset_listener.Reply("Continue");

  ASSERT_TRUE(hide_listener.WaitUntilSatisfied());
  EXPECT_FALSE(dictation_bubble_test_helper()->IsVisible());
  EXPECT_EQ(std::u16string(), dictation_bubble_test_helper()->GetText());
  EXPECT_EQ(DictationBubbleIconType::kHidden,
            dictation_bubble_test_helper()->GetVisibleIcon());

  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest,
                       UpdateDictationBubbleWithHints) {
  Shell::Get()->accessibility_controller()->dictation().SetEnabled(true);
  ExtensionTestMessageListener show_listener("Some hints",
                                             ReplyBehavior::kWillReply);
  ExtensionTestMessageListener no_hints_listener("No hints");
  extensions::ResultCatcher result_catcher;
  ASSERT_TRUE(RunSubtest("testUpdateDictationBubbleWithHints")) << message_;

  ASSERT_TRUE(show_listener.WaitUntilSatisfied());
  EXPECT_TRUE(dictation_bubble_test_helper()->IsVisible());
  EXPECT_TRUE(dictation_bubble_test_helper()->HasVisibleHints(
      std::vector<std::u16string>{u"Try saying:", u"\"Type [word / phrase]\"",
                                  u"\"Help\""}));
  show_listener.Reply("Continue");

  ASSERT_TRUE(no_hints_listener.WaitUntilSatisfied());
  EXPECT_TRUE(dictation_bubble_test_helper()->IsVisible());
  EXPECT_TRUE(dictation_bubble_test_helper()->HasVisibleHints(
      std::vector<std::u16string>()));

  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest,
                       InstallPumpkinForDictationFail) {
  // Enable Dictation to allow the API to work.
  Shell::Get()->accessibility_controller()->dictation().SetEnabled(true);
  ASSERT_TRUE(RunSubtest("testInstallPumpkinForDictationFail")) << message_;
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest,
                       InstallPumpkinForDictationSuccess) {
  // Enable Dictation to allow the API to work.
  Shell::Get()->accessibility_controller()->dictation().SetEnabled(true);

  // Initialize Pumpkin DLC directory.
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir pumpkin_root_dir;
  ASSERT_TRUE(pumpkin_root_dir.CreateUniqueTempDir());
  // Create subdirectories for each locale supported by Pumpkin.
  std::vector<std::string> locales{"en_us", "fr_fr", "it_it", "de_de", "es_es"};
  std::vector<base::ScopedTempDir> sub_dirs(locales.size());
  for (size_t i = 0; i < locales.size(); ++i) {
    ASSERT_TRUE(sub_dirs[i].Set(pumpkin_root_dir.GetPath().Append(locales[i])));
  }

  // Create fake DLC files.
  AccessibilityManager::Get()->SetDlcPathForTest(pumpkin_root_dir.GetPath());
  ASSERT_TRUE(base::WriteFile(
      pumpkin_root_dir.GetPath().Append("js_pumpkin_tagger_bin.js"),
      "Fake js pumpkin tagger"));
  ASSERT_TRUE(
      base::WriteFile(pumpkin_root_dir.GetPath().Append("tagger_wasm_main.js"),
                      "Fake tagger wasm js"));
  ASSERT_TRUE(base::WriteFile(
      pumpkin_root_dir.GetPath().Append("tagger_wasm_main.wasm"),
      "Fake tagger wasm wasm"));
  for (size_t j = 0; j < locales.size(); ++j) {
    std::string locale = locales[j];
    ASSERT_TRUE(
        base::WriteFile(sub_dirs[j].GetPath().Append("action_config.binarypb"),
                        "Fake " + locale + " action config"));
    ASSERT_TRUE(
        base::WriteFile(sub_dirs[j].GetPath().Append("pumpkin_config.binarypb"),
                        "Fake " + locale + " pumpkin config"));
  }

  ASSERT_TRUE(RunSubtest("testInstallPumpkinForDictationSuccess")) << message_;
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest,
                       GetDlcContentsDlcNotOnDevice) {
  ASSERT_TRUE(RunSubtest("testGetDlcContentsDlcNotOnDevice")) << message_;
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest, GetDlcContentsSuccess) {
  // Create a fake DLC file. We need to put this in a ScopedTempDir because this
  // test doesn't have write access to the actual DLC directory
  // (/run/imageloader/).
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir dlc_dir;
  ASSERT_TRUE(dlc_dir.CreateUniqueTempDir());
  AccessibilityManager::Get()->SetDlcPathForTest(dlc_dir.GetPath());
  std::string content = "Fake DLC file content";
  ASSERT_TRUE(
      base::WriteFile(dlc_dir.GetPath().Append("voice.zvoice"), content));

  ASSERT_TRUE(RunSubtest("testGetDlcContentsSuccess")) << message_;
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest,
                       GetTtsDlcContentsDlcNotOnDevice) {
  ASSERT_TRUE(RunSubtest("testGetTtsDlcContentsDlcNotOnDevice")) << message_;
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest, GetTtsDlcContentsSuccess) {
  // Create a fake DLC file. We need to put this in a ScopedTempDir because this
  // test doesn't have write access to the actual DLC directory
  // (/run/imageloader/).
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir dlc_dir;
  ASSERT_TRUE(dlc_dir.CreateUniqueTempDir());
  AccessibilityManager::Get()->SetDlcPathForTest(dlc_dir.GetPath());
  std::string content = "Fake DLC file content";
  ASSERT_TRUE(
      base::WriteFile(dlc_dir.GetPath().Append("voice.zvoice"), content));

  ASSERT_TRUE(RunSubtest("testGetTtsDlcContentsSuccess")) << message_;
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest,
                       GetVariantTtsDlcContentsDlcNotOnDevice) {
  ASSERT_TRUE(RunSubtest("testGetVariantTtsDlcContentsDlcNotOnDevice"))
      << message_;
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest,
                       GetVariantTtsDlcContentsSuccess) {
  // Create a fake DLC file. We need to put this in a ScopedTempDir because this
  // test doesn't have write access to the actual DLC directory
  // (/run/imageloader/).
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir dlc_dir;
  ASSERT_TRUE(dlc_dir.CreateUniqueTempDir());
  AccessibilityManager::Get()->SetDlcPathForTest(dlc_dir.GetPath());
  std::string content = "Fake DLC file content";
  ASSERT_TRUE(base::WriteFile(dlc_dir.GetPath().Append("voice-standard.zvoice"),
                              content));

  ASSERT_TRUE(RunSubtest("testGetVariantTtsDlcContentsSuccess")) << message_;
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest, SetCursorPosition) {
  const std::string kTestCases[] = {"800x600", "1000x800*2.0",
                                    "801+0-400x300,1+0-400x300"};
  for (const auto& test : kTestCases) {
    display::test::DisplayManagerTestApi(Shell::Get()->display_manager())
        .UpdateDisplay(test);
    ScreenOrientationControllerTestApi(
        Shell::Get()->screen_orientation_controller())
        .UpdateNaturalOrientation();
    // The setCursorPosition method takes density-independent pixels.
    ASSERT_TRUE(RunSubtest("testSetCursorPosition")) << message_;
    // The screen point is in density-independent pixels, so it should always be
    // the same as what the JS has set, (450, 350), assuming all the
    // multiple-display and DPI math was correct.
    const gfx::Point point = display::Screen::Get()->GetCursorScreenPoint();
    EXPECT_EQ(point, gfx::Point(450, 350));
  }
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest, GetDisplayBoundsSimple) {
  display::test::DisplayManagerTestApi(Shell::Get()->display_manager())
      .UpdateDisplay("800x600");
  ScreenOrientationControllerTestApi(
      Shell::Get()->screen_orientation_controller())
      .UpdateNaturalOrientation();
  ASSERT_TRUE(RunSubtest("testGetDisplayBoundsSimple")) << message_;
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest, GetDisplayBoundsHighDPI) {
  display::test::DisplayManagerTestApi(Shell::Get()->display_manager())
      .UpdateDisplay("1000x800*2.0");
  ScreenOrientationControllerTestApi(
      Shell::Get()->screen_orientation_controller())
      .UpdateNaturalOrientation();
  ASSERT_TRUE(RunSubtest("testGetDisplayBoundsHighDPI")) << message_;
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest,
                       GetDisplayBoundsMultipleDisplays) {
  display::test::DisplayManagerTestApi(Shell::Get()->display_manager())
      .UpdateDisplay("801+0-400x300,1+0-800x600*2.0");
  ScreenOrientationControllerTestApi(
      Shell::Get()->screen_orientation_controller())
      .UpdateNaturalOrientation();
  ASSERT_TRUE(RunSubtest("testGetDisplayBoundsMultipleDisplays")) << message_;
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest, InstallFaceGazeAssetsFail) {
  Shell::Get()->accessibility_controller()->face_gaze().SetEnabled(true);
  ASSERT_TRUE(RunSubtest("testInstallFaceGazeAssetsFail")) << message_;
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest,
                       InstallFaceGazeAssetsSuccess) {
  Shell::Get()->accessibility_controller()->face_gaze().SetEnabled(true);

  // Initialize DLC directory.
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir face_gaze_assets_root_dir;
  ASSERT_TRUE(face_gaze_assets_root_dir.CreateUniqueTempDir());

  // Create fake DLC files.
  AccessibilityManager::Get()->SetDlcPathForTest(
      face_gaze_assets_root_dir.GetPath());
  ASSERT_TRUE(base::WriteFile(
      face_gaze_assets_root_dir.GetPath().Append("face_landmarker.task"),
      "Fake facelandmarker model"));
  ASSERT_TRUE(base::WriteFile(
      face_gaze_assets_root_dir.GetPath().Append("vision_wasm_internal.wasm"),
      "Fake mediapipe web assembly"));

  ASSERT_TRUE(RunSubtest("testInstallFaceGazeAssetsSuccess")) << message_;
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest, UpdateFaceGazeBubble) {
  // Enable FaceGaze to allow the API to work.
  Shell::Get()->accessibility_controller()->face_gaze().SetEnabled(true);

  // This test requires some back and forth communication between C++ and JS.
  // Use message listeners to force the synchronicity of this test.
  ExtensionTestMessageListener hello_world_listener("Confirm hello world",
                                                    ReplyBehavior::kWillReply);
  ExtensionTestMessageListener empty_text_listener("Confirm empty text",
                                                   ReplyBehavior::kWillReply);

  extensions::ResultCatcher result_catcher;
  ASSERT_TRUE(RunSubtest("testUpdateFaceGazeBubble")) << message_;

  ASSERT_TRUE(hello_world_listener.WaitUntilSatisfied());
  EXPECT_EQ(GetFaceGazeBubbleText(), u"Hello world");
  hello_world_listener.Reply("Continue");

  ASSERT_TRUE(empty_text_listener.WaitUntilSatisfied());
  EXPECT_EQ(GetFaceGazeBubbleText(), u"");
  empty_text_listener.Reply("Continue");

  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest, InstallTenjiFail) {
  ASSERT_TRUE(RunSubtest("testInstallTenjiFail")) << message_;
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateApiTest, InstallTenjiSuccess) {
  // Initialize DLC directory.
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir tenji_root_dir;
  ASSERT_TRUE(tenji_root_dir.CreateUniqueTempDir());

  // Create fake DLC files.
  AccessibilityManager::Get()->SetDlcPathForTest(tenji_root_dir.GetPath());
  ASSERT_TRUE(base::WriteFile(
      tenji_root_dir.GetPath().Append("tenji_wasm_wrapper.wasm"),
      "Fake tenji wasm"));
  ASSERT_TRUE(
      base::WriteFile(tenji_root_dir.GetPath().Append("tenji_wasm_wrapper.js"),
                      "Fake tenji wrapper js"));

  ASSERT_TRUE(RunSubtest("testInstallTenjiSuccess")) << message_;
}

INSTANTIATE_TEST_SUITE_P(ServiceWorker,
                         AccessibilityPrivateApiTest,
                         ::testing::Values(ContextType::kServiceWorker));

INSTANTIATE_TEST_SUITE_P(ServiceWorker,
                         AccessibilityPrivateApiFeatureDisabledTest,
                         ::testing::Values(ContextType::kServiceWorker));

INSTANTIATE_TEST_SUITE_P(ServiceWorker,
                         AccessibilityPrivateApiFeatureEnabledTest,
                         ::testing::Values(ContextType::kServiceWorker));

template <bool enabled>
class AccessibilityPrivateHoverTextFeatureTest
    : public AccessibilityPrivateApiTest {
 public:
  AccessibilityPrivateHoverTextFeatureTest() = default;
  ~AccessibilityPrivateHoverTextFeatureTest() override = default;
  AccessibilityPrivateHoverTextFeatureTest& operator=(
      const AccessibilityPrivateHoverTextFeatureTest&) = delete;
  AccessibilityPrivateHoverTextFeatureTest(
      const AccessibilityPrivateHoverTextFeatureTest&) = delete;

  // AccessibilityPrivateApiTest:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    AccessibilityPrivateApiTest::SetUpCommandLine(command_line);
    if (enabled) {
      scoped_feature_list_.InitAndEnableFeature(
          ::features::kAccessibilityHoverText);
    } else {
      scoped_feature_list_.InitAndDisableFeature(
          ::features::kAccessibilityHoverText);
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

using AccessibilityPrivateHoverTextDisabledTest =
    AccessibilityPrivateHoverTextFeatureTest<false>;
using AccessibilityPrivateHoverTextEnabledTest =
    AccessibilityPrivateHoverTextFeatureTest<true>;

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateHoverTextDisabledTest,
                       HoverTextApisNoOpWhenFeatureDisabled) {
  AccessibilityManager* manager = AccessibilityManager::Get();
  manager->profile()->GetPrefs()->SetBoolean(
      prefs::kAccessibilityHoverTextEnabled, true);

  EnsureAccessibilityCommonLoaded(manager->profile());
  extensions::TestEventRouterObserver event_observer(
      extensions::EventRouter::Get(manager->profile()));

  manager->UpdateHoverTextBubble(u"Direct call", gfx::Rect(10, 20, 100, 30),
                                 /*visible=*/true);
  manager->OnHoverTextPointUpdated(gfx::Point(10, 20),
                                   HoverTextPointerType::kMouse);
  manager->OnHoverTextKeyEvent(/*is_active=*/true, /*stop_speech=*/false);

  EXPECT_EQ(nullptr, Shell::Get()
                         ->accessibility_controller()
                         ->GetHoverTextBubbleControllerForTest());
  EXPECT_FALSE(GetLastHoverTextBubblePropsVisibleForTest());
  const std::string focus_ring_id = manager->GetFocusRingId(
      ax::mojom::AssistiveTechnologyType::kHoverText, "");
  EXPECT_EQ(nullptr, Shell::Get()
                         ->accessibility_focus_ring_controller()
                         ->GetFocusRingGroupForTesting(focus_ring_id));
  EXPECT_FALSE(event_observer.events().contains(
      extensions::api::accessibility_private::OnHoverTextPointUpdated::
          kEventName));
  EXPECT_FALSE(event_observer.events().contains(
      extensions::api::accessibility_private::OnHoverTextKeyEvent::kEventName));
}

IN_PROC_BROWSER_TEST_P(AccessibilityPrivateHoverTextEnabledTest,
                       UpdateHoverTextBubbleAndStylePrefsAndResetState) {
  AccessibilityController* controller =
      Shell::Get()->accessibility_controller();
  controller->hover_text().SetEnabled(true);
  HoverTextBubbleController* bubble_controller =
      controller->GetHoverTextBubbleControllerForTest();
  ASSERT_NE(nullptr, bubble_controller);

  AccessibilityManager* manager = AccessibilityManager::Get();
  PrefService* prefs = manager->profile()->GetPrefs();
  AccessibilityFocusRingControllerImpl* focus_ring_controller =
      Shell::Get()->accessibility_focus_ring_controller();
  const std::string focus_ring_id = manager->GetFocusRingId(
      ax::mojom::AssistiveTechnologyType::kHoverText, "");

  ExtensionTestMessageListener shown_listener("Shown",
                                              ReplyBehavior::kWillReply);
  ExtensionTestMessageListener empty_text_listener("Empty text",
                                                   ReplyBehavior::kWillReply);
  ExtensionTestMessageListener shown_again_listener("Shown again",
                                                    ReplyBehavior::kWillReply);
  ExtensionTestMessageListener hidden_listener("Hidden",
                                               ReplyBehavior::kWillReply);
  extensions::ResultCatcher result_catcher;
  ASSERT_TRUE(RunSubtest("testUpdateHoverTextBubble")) << message_;

  ASSERT_TRUE(shown_listener.WaitUntilSatisfied());
  EXPECT_TRUE(bubble_controller->IsBubbleVisibleForTesting());
  EXPECT_EQ(u"Hello Hover Text", bubble_controller->GetBubbleTextForTesting());
  HoverTextBubbleView* bubble_view =
      bubble_controller->bubble_view_for_testing();
  ASSERT_NE(nullptr, bubble_view);
  EXPECT_EQ(32, bubble_view->GetFontSizePixelsForTesting());
  const std::string sans_family = bubble_view->GetFontFamilyForTesting();
  EXPECT_TRUE(sans_family == "Roboto" || sans_family == "DejaVu Sans" ||
              sans_family == "sans-serif");
  const AccessibilityFocusRingGroup* focus_ring_group =
      focus_ring_controller->GetFocusRingGroupForTesting(focus_ring_id);
  ASSERT_NE(nullptr, focus_ring_group);
  EXPECT_EQ(1u, focus_ring_group->focus_layers_for_testing().size());

  // Changing font scale and font style preferences while visible updates the
  // bubble immediately via `OnHoverTextStylePrefChanged()`.
  prefs->SetDouble(prefs::kAccessibilityHoverTextFontScale, 3.0);
  EXPECT_TRUE(bubble_controller->IsBubbleVisibleForTesting());
  EXPECT_EQ(48, bubble_view->GetFontSizePixelsForTesting());
  EXPECT_EQ(sans_family, bubble_view->GetFontFamilyForTesting());

  prefs->SetInteger(prefs::kAccessibilityHoverTextFontStyle,
                    static_cast<int>(HoverTextFontStyle::kSerif));
  const std::string serif_family = bubble_view->GetFontFamilyForTesting();
  EXPECT_TRUE(serif_family == "Noto Serif" || serif_family == "DejaVu Serif" ||
              serif_family == "serif");
  EXPECT_NE(sans_family, serif_family);

  prefs->SetInteger(prefs::kAccessibilityHoverTextFontStyle,
                    static_cast<int>(HoverTextFontStyle::kMonospace));
  const std::string mono_family = bubble_view->GetFontFamilyForTesting();
  EXPECT_TRUE(mono_family == "Roboto Mono" ||
              mono_family == "DejaVu Sans Mono" || mono_family == "monospace");
  EXPECT_NE(sans_family, mono_family);
  EXPECT_NE(serif_family, mono_family);

  prefs->SetInteger(prefs::kAccessibilityHoverTextFontStyle,
                    static_cast<int>(HoverTextFontStyle::kSystemSans));
  EXPECT_EQ(sans_family, bubble_view->GetFontFamilyForTesting());
  shown_listener.Reply("Continue");

  // Calling `updateHoverTextBubble` with empty text and `visible: true`
  // normalizes `ash_props.visible` to `false` so subsequent style pref changes
  // do not re-show the bubble.
  ASSERT_TRUE(empty_text_listener.WaitUntilSatisfied());
  EXPECT_FALSE(bubble_controller->IsBubbleVisibleForTesting());
  EXPECT_FALSE(GetLastHoverTextBubblePropsVisibleForTest());
  prefs->SetDouble(prefs::kAccessibilityHoverTextFontScale, 2.0);
  EXPECT_FALSE(bubble_controller->IsBubbleVisibleForTesting());
  empty_text_listener.Reply("Continue");

  ASSERT_TRUE(shown_again_listener.WaitUntilSatisfied());
  EXPECT_TRUE(bubble_controller->IsBubbleVisibleForTesting());
  EXPECT_EQ(u"Shown again", bubble_controller->GetBubbleTextForTesting());
  shown_again_listener.Reply("Continue");

  ASSERT_TRUE(hidden_listener.WaitUntilSatisfied());
  EXPECT_FALSE(bubble_controller->IsBubbleVisibleForTesting());
  hidden_listener.Reply("Continue");

  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();

  // Verify `OnHoverTextPointUpdated()` and `OnHoverTextKeyEvent()` dispatch
  // through `AccessibilityController` -> `AccessibilityControllerClient` ->
  // `AccessibilityManager` to
  // `extension_misc::kAccessibilityCommonExtensionId`.
  EnsureAccessibilityCommonLoaded(manager->profile());
  extensions::TestEventRouterObserver event_observer(
      extensions::EventRouter::Get(manager->profile()));
  constexpr const char* kPointEventName = extensions::api::
      accessibility_private::OnHoverTextPointUpdated::kEventName;
  constexpr const char* kKeyEventName =
      extensions::api::accessibility_private::OnHoverTextKeyEvent::kEventName;

  controller->OnHoverTextPointUpdated(gfx::Point(15, 25),
                                      HoverTextPointerType::kMouse);
  ASSERT_TRUE(event_observer.events().contains(kPointEventName));
  {
    const extensions::Event* event =
        event_observer.events().at(kPointEventName).get();
    EXPECT_EQ(
        extensions::events::ACCESSIBILITY_PRIVATE_ON_HOVER_TEXT_POINT_UPDATED,
        event->histogram_value);
    ASSERT_EQ(2u, event->args().size());
    EXPECT_EQ(15, event->args()[0].GetDict().FindInt("x"));
    EXPECT_EQ(25, event->args()[0].GetDict().FindInt("y"));
    EXPECT_EQ("mouse", event->args()[1].GetString());
  }

  event_observer.ClearEvents();
  controller->OnHoverTextPointUpdated(gfx::Point(35, 45),
                                      HoverTextPointerType::kTouchPress);
  ASSERT_TRUE(event_observer.events().contains(kPointEventName));
  {
    const extensions::Event* event =
        event_observer.events().at(kPointEventName).get();
    ASSERT_EQ(2u, event->args().size());
    EXPECT_EQ(35, event->args()[0].GetDict().FindInt("x"));
    EXPECT_EQ(45, event->args()[0].GetDict().FindInt("y"));
    EXPECT_EQ("touchPress", event->args()[1].GetString());
  }

  event_observer.ClearEvents();
  controller->OnHoverTextPointUpdated(gfx::Point(55, 65),
                                      HoverTextPointerType::kTouchRelease);
  ASSERT_TRUE(event_observer.events().contains(kPointEventName));
  {
    const extensions::Event* event =
        event_observer.events().at(kPointEventName).get();
    ASSERT_EQ(2u, event->args().size());
    EXPECT_EQ(55, event->args()[0].GetDict().FindInt("x"));
    EXPECT_EQ(65, event->args()[0].GetDict().FindInt("y"));
    EXPECT_EQ("touchRelease", event->args()[1].GetString());
  }

  event_observer.ClearEvents();
  controller->OnHoverTextKeyEvent(/*is_active=*/true, /*stop_speech=*/false);
  ASSERT_TRUE(event_observer.events().contains(kKeyEventName));
  {
    const extensions::Event* event =
        event_observer.events().at(kKeyEventName).get();
    EXPECT_EQ(extensions::events::ACCESSIBILITY_PRIVATE_ON_HOVER_TEXT_KEY_EVENT,
              event->histogram_value);
    ASSERT_EQ(1u, event->args().size());
    EXPECT_EQ(true, event->args()[0].GetDict().FindBool("isActive"));
    EXPECT_EQ(false, event->args()[0].GetDict().FindBool("stopSpeech"));
  }

  event_observer.ClearEvents();
  controller->OnHoverTextKeyEvent(/*is_active=*/false, /*stop_speech=*/true);
  ASSERT_TRUE(event_observer.events().contains(kKeyEventName));
  {
    const extensions::Event* event =
        event_observer.events().at(kKeyEventName).get();
    ASSERT_EQ(1u, event->args().size());
    EXPECT_EQ(false, event->args()[0].GetDict().FindBool("isActive"));
    EXPECT_EQ(true, event->args()[0].GetDict().FindBool("stopSpeech"));
  }

  auto show_bubble_and_focus_ring = [&]() {
    bubble_controller = controller->GetHoverTextBubbleControllerForTest();
    ASSERT_NE(nullptr, bubble_controller);
    manager->UpdateHoverTextBubble(u"Active bubble",
                                   gfx::Rect(100, 120, 160, 40),
                                   /*visible=*/true);
    const std::string ring_id = manager->GetFocusRingId(
        ax::mojom::AssistiveTechnologyType::kHoverText, "");
    auto focus_ring = std::make_unique<AccessibilityFocusRingInfo>();
    focus_ring->behavior = FocusRingBehavior::PERSIST;
    focus_ring->type = FocusRingType::SOLID;
    focus_ring->rects_in_screen.emplace_back(100, 120, 160, 40);
    manager->SetFocusRing(ring_id, std::move(focus_ring));
    EXPECT_TRUE(bubble_controller->IsBubbleVisibleForTesting());
    ASSERT_NE(nullptr,
              focus_ring_controller->GetFocusRingGroupForTesting(ring_id));
    EXPECT_EQ(1u, focus_ring_controller->GetFocusRingGroupForTesting(ring_id)
                      ->focus_layers_for_testing()
                      .size());
  };

  // 1. Disabling `kAccessibilityHoverTextEnabled` resets the Hover Text
  // bubble, cached props, and focus ring via `OnHoverTextEnabledChanged()`,
  // and `UpdateHoverTextBubble()` is a no-op while the pref is disabled.
  ASSERT_NO_FATAL_FAILURE(show_bubble_and_focus_ring());
  prefs->SetBoolean(prefs::kAccessibilityHoverTextEnabled, false);
  EXPECT_EQ(nullptr, controller->GetHoverTextBubbleControllerForTest());
  EXPECT_FALSE(GetLastHoverTextBubblePropsVisibleForTest());
  EXPECT_TRUE(focus_ring_controller->GetFocusRingGroupForTesting(focus_ring_id)
                  ->focus_layers_for_testing()
                  .empty());
  manager->UpdateHoverTextBubble(u"Disabled pref bubble",
                                 gfx::Rect(10, 20, 100, 30),
                                 /*visible=*/true);
  EXPECT_FALSE(GetLastHoverTextBubblePropsVisibleForTest());
  controller->hover_text().SetEnabled(true);
  bubble_controller = controller->GetHoverTextBubbleControllerForTest();
  ASSERT_NE(nullptr, bubble_controller);
  prefs->SetDouble(prefs::kAccessibilityHoverTextFontScale, 2.5);
  EXPECT_FALSE(bubble_controller->IsBubbleVisibleForTesting());

  // 2. `PostUnloadAccessibilityCommon()` resets the Hover Text bubble, cached
  // props, and focus ring.
  ASSERT_NO_FATAL_FAILURE(show_bubble_and_focus_ring());
  TriggerPostUnloadAccessibilityCommonForTest();
  EXPECT_FALSE(bubble_controller->IsBubbleVisibleForTesting());
  EXPECT_TRUE(focus_ring_controller->GetFocusRingGroupForTesting(focus_ring_id)
                  ->focus_layers_for_testing()
                  .empty());
  prefs->SetDouble(prefs::kAccessibilityHoverTextFontScale, 1.5);
  EXPECT_FALSE(bubble_controller->IsBubbleVisibleForTesting());
  prefs->SetBoolean(prefs::kAccessibilityAutoclickEnabled, false);

  // 3. Switching/resetting the profile via `SetProfile()` resets the Hover Text
  // bubble, cached props, and focus ring, and Hover Text methods safely no-op
  // when `profile_` is null.
  Profile* original_profile = manager->profile();
  const AccountId original_account_id = GetAccountIdForTest();
  ASSERT_NO_FATAL_FAILURE(show_bubble_and_focus_ring());
  manager->SetProfileForTest(nullptr, EmptyAccountId());
  EXPECT_FALSE(bubble_controller->IsBubbleVisibleForTesting());
  EXPECT_FALSE(GetLastHoverTextBubblePropsVisibleForTest());
  EXPECT_TRUE(focus_ring_controller->GetFocusRingGroupForTesting(focus_ring_id)
                  ->focus_layers_for_testing()
                  .empty());
  event_observer.ClearEvents();
  manager->UpdateHoverTextBubble(u"Null profile bubble",
                                 gfx::Rect(10, 20, 100, 30),
                                 /*visible=*/true);
  EXPECT_FALSE(bubble_controller->IsBubbleVisibleForTesting());
  EXPECT_FALSE(GetLastHoverTextBubblePropsVisibleForTest());
  controller->OnHoverTextPointUpdated(gfx::Point(1, 2),
                                      HoverTextPointerType::kMouse);
  controller->OnHoverTextKeyEvent(/*is_active=*/true, /*stop_speech=*/false);
  EXPECT_TRUE(event_observer.events().empty());
  manager->SetProfileForTest(original_profile, original_account_id);
  prefs->SetDouble(prefs::kAccessibilityHoverTextFontScale, 2.0);
  EXPECT_FALSE(bubble_controller->IsBubbleVisibleForTesting());

  // 4. Transitioning session state to `LOCKED` resets the Hover Text bubble,
  // cached props, and focus ring, and interrupts active Hover Text TTS
  // speech via `onHoverTextKeyEvent` when the feature is enabled.
  EnsureAccessibilityCommonLoaded(manager->profile());
  ASSERT_NO_FATAL_FAILURE(show_bubble_and_focus_ring());
  event_observer.ClearEvents();
  session_manager::SessionManager::Get()->SetSessionState(
      session_manager::SessionState::LOCKED);
  EXPECT_FALSE(bubble_controller->IsBubbleVisibleForTesting());
  EXPECT_FALSE(GetLastHoverTextBubblePropsVisibleForTest());
  EXPECT_TRUE(focus_ring_controller->GetFocusRingGroupForTesting(focus_ring_id)
                  ->focus_layers_for_testing()
                  .empty());
  ASSERT_TRUE(event_observer.events().contains(kKeyEventName));
  {
    const extensions::Event* event =
        event_observer.events().at(kKeyEventName).get();
    ASSERT_EQ(1u, event->args().size());
    EXPECT_EQ(false, event->args()[0].GetDict().FindBool("isActive"));
    EXPECT_EQ(true, event->args()[0].GetDict().FindBool("stopSpeech"));
  }
  session_manager::SessionManager::Get()->SetSessionState(
      session_manager::SessionState::ACTIVE);
  prefs->SetDouble(prefs::kAccessibilityHoverTextFontScale, 3.0);
  EXPECT_FALSE(bubble_controller->IsBubbleVisibleForTesting());

  // When Hover Text is disabled, locking the screen does not dispatch
  // `onHoverTextKeyEvent`.
  prefs->SetBoolean(prefs::kAccessibilityHoverTextEnabled, false);
  event_observer.ClearEvents();
  session_manager::SessionManager::Get()->SetSessionState(
      session_manager::SessionState::LOCKED);
  EXPECT_FALSE(event_observer.events().contains(kKeyEventName));
  session_manager::SessionManager::Get()->SetSessionState(
      session_manager::SessionState::ACTIVE);
  prefs->SetBoolean(prefs::kAccessibilityAutoclickEnabled, false);
}

INSTANTIATE_TEST_SUITE_P(ServiceWorker,
                         AccessibilityPrivateHoverTextDisabledTest,
                         ::testing::Values(ContextType::kServiceWorker));

INSTANTIATE_TEST_SUITE_P(ServiceWorker,
                         AccessibilityPrivateHoverTextEnabledTest,
                         ::testing::Values(ContextType::kServiceWorker));

}  // namespace ash
