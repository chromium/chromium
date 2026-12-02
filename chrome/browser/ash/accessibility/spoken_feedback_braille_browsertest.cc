// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <utility>

#include "ash/constants/ash_paths.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/json/string_escape.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/task/single_thread_task_runner.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/browser/ash/accessibility/accessibility_manager.h"
#include "chrome/browser/ash/accessibility/chromevox_test_utils.h"
#include "chrome/browser/ash/accessibility/spoken_feedback_browsertest.h"
#include "chrome/browser/extensions/component_loader.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/constants.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/ime/ash/extension_ime_util.h"
#include "ui/base/ime/ash/input_method_manager.h"
#include "ui/events/keycodes/keyboard_codes_posix.h"

namespace ash {

namespace {

constexpr char kBrailleTestSupportPath[] =
    "chrome/browser/resources/chromeos/accessibility/chromevox/"
    "braille_test_support.js";

}  // namespace

using ::extensions::api::braille_display_private::KeyCommand;
using ::extensions::api::braille_display_private::KeyEvent;

// End-to-end SpokenFeedback tests exercising ChromeVox braille translation,
// back-translation, FormType emphasis, panning, table switching, and edge
// cases through the in-tree Clang-compiled Liblouis WebAssembly module.
class SpokenFeedbackBrailleTest : public LoggedInSpokenFeedbackTest {
 public:
  SpokenFeedbackBrailleTest() = default;
  SpokenFeedbackBrailleTest(const SpokenFeedbackBrailleTest&) = delete;
  SpokenFeedbackBrailleTest& operator=(const SpokenFeedbackBrailleTest&) =
      delete;
  ~SpokenFeedbackBrailleTest() override = default;

  void SetUpInProcessBrowserTestFixture() override {
    LoggedInSpokenFeedbackTest::SetUpInProcessBrowserTestFixture();
    // Let SpeechMonitor serve as the unified mock BrailleController for both
    // AccessibilityManager and BrailleDisplayPrivateAPI instead of
    // LoggedInSpokenFeedbackTest's StubBrailleController.
    AccessibilityManager::SetBrailleControllerForTest(nullptr);
  }

 protected:
  void EnableChromeVoxAndBraille() {
    chromevox_test_utils()->EnableChromeVox();

    // Queue setup on SpeechMonitor so ChromeVox finishes startup before the
    // JS test helper bundle loads and SpeechMonitor attaches a 40-cell mock
    // braille display via BrailleController.
    sm()->Call([this]() {
      InjectBrailleTestSupport();
      sm()->SetBrailleDisplayConnected(true, /*cols=*/40, /*rows=*/1);
      chromevox_test_utils()->RunJS(
          "globalThis.brailleTestSupport.waitForDisplayReady(40);");
      sm()->ClearBrailleWrites();
    });
  }

  void InjectBrailleTestSupport() {
    base::ScopedAllowBlockingForTesting allow_blocking;
    base::FilePath source_dir;
    CHECK(base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &source_dir));
    base::FilePath support_path =
        source_dir.AppendASCII(kBrailleTestSupportPath);
    std::string script;
    ASSERT_TRUE(base::ReadFileToString(support_path, &script)) << support_path;
    chromevox_test_utils()->RunJS(script);
  }

  void SetBrailleTable(const std::string& table_id) {
    chromevox_test_utils()->RunJS(
        base::StringPrintf("globalThis.brailleTestSupport.setBrailleTable(%s);",
                           base::GetQuotedJSONString(table_id).c_str()));
  }

  void VerifyEdgeCaseTranslators() {
    chromevox_test_utils()->RunJS(
        "globalThis.brailleTestSupport.verifyEdgeCaseTranslators();");
  }

  void LoadBrailleImeExtensionIfNeeded() {
    if (extensions::ExtensionRegistry::Get(GetProfile())
            ->enabled_extensions()
            .GetByID(extension_ime_util::kBrailleImeExtensionId)) {
      return;
    }
    base::FilePath resources_path;
    CHECK(base::PathService::Get(ash::DIR_RESOURCES, &resources_path));
    base::RunLoop load_loop(base::RunLoop::Type::kNestableTasksAllowed);
    extensions::ComponentLoader::Get(GetProfile())
        ->AddComponentFromDirWithManifestFilename(
            resources_path.Append(
                FILE_PATH_LITERAL("chromeos/accessibility/braille_ime")),
            extension_ime_util::kBrailleImeExtensionId,
            extensions::kManifestFilename, extensions::kManifestFilename,
            load_loop.QuitClosure(),
            base::BindOnce([]() { FAIL() << "Failed to load Braille IME"; }));
    load_loop.Run();
  }

  void SendBrailleDots(int dots) {
    KeyEvent key_event;
    key_event.command = KeyCommand::kDots;
    key_event.braille_dots = dots;
    sm()->SendBrailleKeyEvent(key_event);
  }

  void SendBrailleCommand(KeyCommand command) {
    KeyEvent key_event;
    key_event.command = command;
    sm()->SendBrailleKeyEvent(key_event);
  }

  void WaitForElementValue(const std::string& element_id,
                           const std::string& expected_value) {
    content::WebContents* web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    std::string script =
        base::StringPrintf("document.getElementById(%s).value",
                           base::GetQuotedJSONString(element_id).c_str());
    while (content::EvalJs(web_contents, script).ExtractString() !=
           expected_value) {
      base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE, run_loop.QuitClosure(), base::Milliseconds(50));
      run_loop.Run();
    }
  }
};

INSTANTIATE_TEST_SUITE_P(
    ManifestV2,
    SpokenFeedbackBrailleTest,
    ::testing::Values(SpokenFeedbackTestConfig(ManifestVersion::kTwo)));

INSTANTIATE_TEST_SUITE_P(
    ManifestV3,
    SpokenFeedbackBrailleTest,
    ::testing::Values(SpokenFeedbackTestConfig(ManifestVersion::kThree)));

IN_PROC_BROWSER_TEST_P(SpokenFeedbackBrailleTest, TranslateAndPanWebContent) {
  EnableChromeVoxAndBraille();

  sm()->Call([this]() {
    SetBrailleTable("en-ueb-g2");
    NavigateToUrl(GURL(R"(data:text/html;charset=utf-8,
        <button autofocus>knowledge</button>
        <p>for the people</p>
        <p>München</p>
        <p>alpha bravo charlie delta echo foxtrot golf hotel</p>)"));
  });
  sm()->ExpectSpeech("knowledge");
  sm()->ExpectSpeech("Button");
  sm()->WaitForBraille({{"knowledge", "05"}});

  sm()->Call([this]() { SendKeyPressWithSearch(ui::VKEY_RIGHT); });
  sm()->ExpectSpeech("for the people");
  sm()->WaitForBraille({
      {"for", "3f"},
      {" ", "00"},
      {"the", "2e"},
      {" ", "00"},
      {"people", "0f"},
  });

  sm()->Call([this]() {
    SetBrailleTable("de-g2");
    SendKeyPressWithSearch(ui::VKEY_RIGHT);
  });
  sm()->ExpectSpeech("München");
  sm()->WaitForBraille({
      {"M", "0d"},
      {"ü", "33"},
      {"n", "1d"},
      {"ch", "39"},
      {"en", "09"},
  });

  sm()->Call([this]() {
    SetBrailleTable("en-us-comp8");
    SendKeyPressWithSearch(ui::VKEY_RIGHT);
  });
  sm()->ExpectSpeech("alpha bravo charlie delta echo foxtrot golf hotel");
  sm()->WaitForBraille({{"alpha", "01070f1301"}});
  sm()->ExpectLastBrailleExcludes({{"hotel", "13151e1107"}});

  sm()->Call([this]() { SendBrailleCommand(KeyCommand::kPanRight); });
  sm()->WaitForBraille({{"hotel", "13151e1107"}});
  sm()->Replay();
}

// TODO(crbug.com/592519401): Re-enable on MSan once repeated Liblouis Wasm
// table compilations no longer time out under MSan.
#if defined(MEMORY_SANITIZER)
#define MAYBE_SwitchTablesAndHandleEdgeCases \
  DISABLED_SwitchTablesAndHandleEdgeCases
#else
#define MAYBE_SwitchTablesAndHandleEdgeCases SwitchTablesAndHandleEdgeCases
#endif
IN_PROC_BROWSER_TEST_P(SpokenFeedbackBrailleTest,
                       MAYBE_SwitchTablesAndHandleEdgeCases) {
  EnableChromeVoxAndBraille();

  sm()->Call([this]() {
    SetBrailleTable("en-ueb-g2");
    NavigateToUrl(GURL(R"(data:text/html;charset=utf-8,
        <button autofocus>knowledge</button>
        <p>hello</p>)"));
  });
  sm()->ExpectSpeech("knowledge");
  sm()->ExpectSpeech("Button");
  sm()->WaitForBraille({{"knowledge", "05"}});

  sm()->Call([this]() {
    // Repeatedly switch tables across multiple languages and dot grades to
    // verify O(1) heap coalescing and table compilation stability.
    for (const char* table : {"en-us-comp8", "en-ueb-g2", "en-us-g2", "de-g2",
                              "fr-bfu-g2", "es-g1", "en-nabcc", "en-ueb-g2"}) {
      SetBrailleTable(table);
    }
    SetBrailleTable("en-us-comp8");
    SendKeyPressWithSearch(ui::VKEY_RIGHT);
  });
  sm()->ExpectSpeech("hello");
  sm()->WaitForBraille({{"hello", "1311070715"}});
  sm()->Call([this]() { VerifyEdgeCaseTranslators(); });
  sm()->Replay();
}

// TODO(crbug.com/592519401): Re-enable on MSan once `waitForImeText()` no
// longer times out and throws on circular JSON under MSan.
#if defined(MEMORY_SANITIZER)
#define MAYBE_EditableTextAndBrailleInputBackTranslation \
  DISABLED_EditableTextAndBrailleInputBackTranslation
#else
#define MAYBE_EditableTextAndBrailleInputBackTranslation \
  EditableTextAndBrailleInputBackTranslation
#endif
IN_PROC_BROWSER_TEST_P(SpokenFeedbackBrailleTest,
                       MAYBE_EditableTextAndBrailleInputBackTranslation) {
  EnableChromeVoxAndBraille();

  sm()->Call([this]() {
    LoadBrailleImeExtensionIfNeeded();
    SetBrailleTable("en-ueb-g2");
    input_method::InputMethodManager::Get()
        ->GetActiveIMEState()
        ->ChangeInputMethod(extension_ime_util::kBrailleImeEngineId,
                            /*show_message=*/false);
    NavigateToUrl(GURL(R"(data:text/html;charset=utf-8,
        <input id="ed" type="text" autofocus aria-label="Editor">)"));
  });
  sm()->ExpectSpeech("Editor");
  sm()->ExpectSpeech("Edit text");
  sm()->Call([this]() {
    chromevox_test_utils()->RunJS(
        "globalThis.brailleTestSupport.waitForImeReady();");

    // Type 'k' (dots 1-3 = 0x05), wait for uncommitted UEB Grade 2
    // back-translation ("knowledge"), then send blank cell (0x00) to commit.
    SendBrailleDots(0x05);
    chromevox_test_utils()->RunJS(
        "globalThis.brailleTestSupport.waitForImeText('knowledge');");
    SendBrailleDots(0x00);

    WaitForElementValue("ed", "knowledge ");

    SendKeyPress(ui::VKEY_HOME);
  });
  // With the cursor at column 0 ('k' may have cursor dots 0xc0 OR-ed on),
  // verify uncontracted UEB expansion across the remaining letters.
  sm()->WaitForBraille({
      {"n", "1d"},
      {"o", "15"},
      {"w", "3a"},
      {"l", "07"},
      {"e", "11"},
      {"d", "19"},
      {"g", "1b"},
      {"e", "11"},
  });
  sm()->Replay();
}

IN_PROC_BROWSER_TEST_P(SpokenFeedbackBrailleTest,
                       Grade2AndComputerBrailleFormTypes) {
  EnableChromeVoxAndBraille();

  sm()->Call([this]() {
    SetBrailleTable("en-ueb-g2");
    NavigateToUrl(GURL(
        R"(data:text/html;charset=utf-8,<div role="textbox" contenteditable )"
        R"(tabindex="0" autofocus>plain <b>bold</b> <i>italic</i> )"
        R"(<u>under</u></div>)"));
  });
  sm()->ExpectSpeech("Text area");
  sm()->Call([this]() { SendKeyPress(ui::VKEY_RIGHT); });
  sm()->WaitForBraille({
      {"[bold]", "1802"},
      {"bold", "03150719"},
      {" ", "00"},
      {"[italic]", "2802"},
      {"italic", "0a1e01070a09"},
      {" ", "00"},
      {"[underline]", "3802"},
      {"under", "1025"},
  });

  sm()->Call([this]() { SetBrailleTable("en-us-comp8"); });
  sm()->WaitForBraille({
      {"bold", "03150719"},
      {" ", "00"},
      {"italic", "0a1e01070a09"},
      {" ", "00"},
      {"under", "251d191117"},
  });
  sm()->ExpectLastBrailleExcludes({
      {"[bold]", "1802"},
      {"[italic]", "2802"},
      {"[underline]", "3802"},
  });
  sm()->Replay();
}

}  // namespace ash
