// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>

#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "ash/constants/ash_pref_names.h"
#include "ash/constants/ash_switches.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/language_tag.h"
#include "base/memory/scoped_refptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/ash/extensions/input_method_api.h"
#include "chrome/browser/ash/extensions/input_method_event_router.h"
#include "chrome/browser/ash/login/test/login_manager_mixin.h"
#include "chrome/browser/ash/profiles/profile_helper.h"
#include "chrome/browser/extensions/api/input_ime/input_ime_api.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/ash/login/user_adding_screen.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/chrome_test_path_utils.h"
#include "chrome/test/base/mixin_based_in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/prefs/pref_service.h"
#include "components/session_manager/core/session_manager.h"
#include "components/user_manager/user_manager.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/api/test/test_api.h"
#include "extensions/browser/api_test_utils.h"
#include "extensions/browser/background_script_executor.h"
#include "extensions/browser/extension_function.h"
#include "extensions/browser/extension_function_dispatcher.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/manifest_handlers/input_components_handler.h"
#include "extensions/common/mojom/extra_response_data.mojom.h"
#include "extensions/common/mojom/response_wrapper.mojom.h"
#include "extensions/common/switches.h"
#include "extensions/test/extension_background_page_waiter.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/test_extension_dir.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/base_window.h"
#include "ui/base/ime/ash/extension_ime_util.h"
#include "ui/base/ime/ash/ime_bridge.h"
#include "ui/base/ime/ash/input_method_descriptor.h"
#include "ui/base/ime/ash/input_method_manager.h"
#include "ui/base/ime/ash/input_method_util.h"
#include "ui/base/ime/ash/mock_ime_input_context_handler.h"
#include "ui/base/ime/ash/text_input_method.h"
#include "ui/base/ime/ash/text_input_target.h"
#include "ui/base/ime/text_input_type.h"
#include "ui/gfx/range/range.h"
#include "url/gurl.h"

namespace {

using ::ash::extension_ime_util::GetInputMethodIDByEngineID;
using ::ash::input_method::InputMethodDescriptor;
using ::ash::input_method::InputMethodManager;

constexpr base::i18n::LanguageTag kLoginScreenUILanguage =
    base::i18n::GetKnownLanguageTag("fr");
const char kInitialInputMethodOnLoginScreen[] = "xkb:us::eng";
const char kTestIMEID[] = "_ext_ime_ilanclmaeigfpnmdlgelmhkpkegdioiptest";
const char kTestIMEID2[] = "_ext_ime_ilanclmaeigfpnmdlgelmhkpkegdioiptest2";

const InputMethodDescriptor CreateInputMethodDescriptor(
    const std::string& engineId,
    const std::string& indicator,
    const std::string& layout,
    const std::vector<std::string>& language_codes) {
  return InputMethodDescriptor(GetInputMethodIDByEngineID(engineId), "",
                               indicator, {layout}, language_codes, true,
                               GURL(), GURL(),
                               /*handwriting_language=*/std::nullopt);
}

class ExtensionInputMethodApiTest : public extensions::ExtensionApiTest {
 public:
  ExtensionInputMethodApiTest() = default;

  ExtensionInputMethodApiTest(const ExtensionInputMethodApiTest&) = delete;
  ExtensionInputMethodApiTest& operator=(const ExtensionInputMethodApiTest&) =
      delete;

  ~ExtensionInputMethodApiTest() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    extensions::ExtensionApiTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(
        extensions::switches::kAllowlistedExtensionID,
        "ilanclmaeigfpnmdlgelmhkpkegdioip");
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

}  // namespace

IN_PROC_BROWSER_TEST_F(ExtensionInputMethodApiTest, Basic) {
  const std::vector<InputMethodDescriptor> xkb_input_method_descriptors = {
      CreateInputMethodDescriptor("xkb:us::eng", "US", "us",
                                  {"en", "en-US", "en-AU", "en-NZ"}),
      CreateInputMethodDescriptor("xkb:fr::fra", "FR", "fr(oss)",
                                  {"fr", "fr-FR"}),
      CreateInputMethodDescriptor("xkb:fr:bepo:fra", "FR", "fr(bepo)",
                                  {"fr", "fr-FR"}),
      CreateInputMethodDescriptor("xkb:be::fra", "BE", "fr(be)", {"fr"}),
      CreateInputMethodDescriptor("xkb:ca::fra", "CA", "ca", {"fr", "fr-CA"}),
      CreateInputMethodDescriptor("xkb:ch:fr::fra", "CH", "ch(fr)",
                                  {"fr", "fr-CH"}),
      CreateInputMethodDescriptor("xkb:ca:multix:fra", "CA", "ca(multix)",
                                  {"fr", "fr-CA"}),
  };

  // Initializes IMF for testing.
  InputMethodManager* manager = InputMethodManager::Get();
  manager->GetInputMethodUtil()->InitXkbInputMethodsForTesting(
      xkb_input_method_descriptors);

  std::vector<std::string> keyboard_layouts;
  keyboard_layouts.push_back(
      GetInputMethodIDByEngineID(kInitialInputMethodOnLoginScreen));
  manager->GetActiveIMEState()->EnableLoginLayouts(kLoginScreenUILanguage,
                                                   keyboard_layouts);

  ASSERT_TRUE(RunExtensionTest("input_method/basic")) << message_;
}

// TODO(crbug.com/41478266): Flaky on multiple platforms.
IN_PROC_BROWSER_TEST_F(ExtensionInputMethodApiTest, DISABLED_Typing) {
  // Enable the test IME from the test extension.
  std::vector<std::string> extension_ime_ids = {
      "_ext_ime_ilanclmaeigfpnmdlgelmhkpkegdioiptest"};
  InputMethodManager::Get()->GetActiveIMEState()->SetEnabledExtensionImes(
      extension_ime_ids);

  GURL test_url = chrome_test_utils::GetTestUrl(
      base::FilePath("extensions/api_test/input_method/typing/"),
      base::FilePath("test_page.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), test_url));

  ASSERT_TRUE(RunExtensionTest("input_method/typing")) << message_;
}

IN_PROC_BROWSER_TEST_F(ExtensionInputMethodApiTest, ImeMenuActivation) {
  // Listener for IME menu initial state ready.
  ExtensionTestMessageListener config_listener("config_ready");
  // Listener for IME menu event ready.
  ExtensionTestMessageListener event_listener("event_ready");

  browser()->GetProfile()->GetPrefs()->SetBoolean(
      ash::prefs::kLanguageImeMenuActivated, true);

  // Test the initial state and add listener for IME menu activation change.
  ASSERT_TRUE(
      LoadExtension(test_data_dir_.AppendASCII("input_method/ime_menu")));
  ASSERT_TRUE(config_listener.WaitUntilSatisfied()) << message_;

  // Trigger chrome.inputMethodPrivate.onImeMenuActivationChanged() event.
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      ash::prefs::kLanguageImeMenuActivated, false);
  // Test that the extension gets the IME activation change event properly.
  ASSERT_TRUE(event_listener.WaitUntilSatisfied()) << message_;
}

IN_PROC_BROWSER_TEST_F(ExtensionInputMethodApiTest, ImeMenuAPITest) {
  ExtensionTestMessageListener activated_listener("activated");
  ExtensionTestMessageListener menu_listener("get_menu_update");
  ExtensionTestMessageListener list_listenter("list_change");
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      ash::prefs::kLanguageImeMenuActivated, true);
  ASSERT_TRUE(
      LoadExtension(test_data_dir_.AppendASCII("input_method/ime_menu2")));

  std::vector<std::string> extension_ime_ids;
  extension_ime_ids.push_back(kTestIMEID);
  extension_ime_ids.push_back(kTestIMEID2);
  InputMethodManager::Get()->GetActiveIMEState()->SetEnabledExtensionImes(
      extension_ime_ids);
  ash::input_method::InputMethodDescriptors extension_imes;
  InputMethodManager::Get()->GetActiveIMEState()->GetInputMethodExtensions(
      &extension_imes);
  InputMethodManager::Get()->GetActiveIMEState()->ChangeInputMethod(
      kTestIMEID, false /* show_message */);
  ash::TextInputMethod* engine_handler =
      ash::IMEBridge::Get()->GetCurrentEngineHandler();
  ASSERT_TRUE(engine_handler);

  ASSERT_TRUE(activated_listener.WaitUntilSatisfied()) << message_;
  ASSERT_TRUE(menu_listener.WaitUntilSatisfied()) << message_;

  InputMethodManager::Get()->GetActiveIMEState()->ChangeInputMethod(
      kTestIMEID2, false /* show_message */);
  ASSERT_TRUE(list_listenter.WaitUntilSatisfied()) << message_;
}

IN_PROC_BROWSER_TEST_F(ExtensionInputMethodApiTest, Settings) {
  ASSERT_TRUE(RunExtensionTest("input_method/settings")) << message_;
}

namespace {

scoped_refptr<extensions::InputMethodPrivateGetSurroundingTextFunction>
MakeGetSurroundingTextFunction(const extensions::Extension* extension) {
  auto function = base::MakeRefCounted<
      extensions::InputMethodPrivateGetSurroundingTextFunction>();
  function->SetName(extensions::InputMethodPrivateGetSurroundingTextFunction::
                        static_function_name());
  function->set_extension(extension);
  return function;
}

void ExpectSurroundingTextDict(const base::DictValue& info,
                               std::string_view expected_before,
                               std::string_view expected_selected,
                               std::string_view expected_after) {
  EXPECT_THAT(info.FindStr("before"), testing::Optional(expected_before));
  EXPECT_THAT(info.FindStr("selected"), testing::Optional(expected_selected));
  EXPECT_THAT(info.FindStr("after"), testing::Optional(expected_after));
}

void ExpectGetSurroundingText(Profile* profile,
                              const extensions::Extension* extension,
                              std::string_view expected_before,
                              std::string_view expected_selected,
                              std::string_view expected_after,
                              int before_length = 100,
                              int after_length = 100) {
  std::optional<base::Value> result =
      extensions::api_test_utils::RunFunctionAndReturnSingleResult(
          MakeGetSurroundingTextFunction(extension),
          base::StringPrintf("[%d, %d]", before_length, after_length), profile);
  ASSERT_TRUE(result && result->is_dict());
  ExpectSurroundingTextDict(result->GetDict(), expected_before,
                            expected_selected, expected_after);
}

void ExpectGetSurroundingTextError(Profile* profile,
                                   const extensions::Extension* extension,
                                   std::string_view expected_error_substring,
                                   int before_length = 100,
                                   int after_length = 100) {
  std::string error = extensions::api_test_utils::RunFunctionAndReturnError(
      MakeGetSurroundingTextFunction(extension),
      base::StringPrintf("[%d, %d]", before_length, after_length), profile);
  EXPECT_THAT(error, testing::HasSubstr(expected_error_substring))
      << "ext_id=" << extension->id();
}

void ActivateTestIme(const extensions::ExtensionId& extension_id) {
  const std::string ime_id =
      ash::extension_ime_util::GetInputMethodID(extension_id, "test_ime");
  scoped_refptr<InputMethodManager::State> active_state =
      InputMethodManager::Get()->GetActiveIMEState();
  active_state->SetEnabledExtensionImes({ime_id});
  active_state->ChangeInputMethod(ime_id, /*show_message=*/false);
}

void FocusTextFieldWithValue(
    BrowserWindowInterface* browser,
    std::string_view text_value,
    std::optional<size_t> selection_pos = std::nullopt) {
  const size_t caret = selection_pos.value_or(text_value.size());
  browser->GetWindow()->Show();
  browser->GetWindow()->Activate();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser, GURL("data:text/html,<input id='text' type='text'>")));
  ASSERT_TRUE(content::ExecJs(
      browser->GetTabStripModel()->GetActiveWebContents(),
      content::JsReplace("const el = document.getElementById('text');"
                         "el.value = $1; el.focus();"
                         "el.setSelectionRange($2, $2);",
                         text_value, base::checked_cast<int>(caret))));

  const std::u16string expected_text = base::UTF8ToUTF16(text_value);
  const gfx::Range expected_selection(caret, caret);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto* bridge = ash::IMEBridge::Get();
    ash::TextInputTarget* input_context = bridge->GetInputContextHandler();
    if (!input_context ||
        bridge->GetCurrentInputContext().type != ui::TEXT_INPUT_TYPE_TEXT) {
      return false;
    }
    const ash::SurroundingTextInfo info =
        input_context->GetSurroundingTextInfo();
    return info.surrounding_text == expected_text &&
           info.selection_range == expected_selection;
  }));
}

class FakeSurroundingTextInputContextHandler
    : public ash::MockIMEInputContextHandler {
 public:
  explicit FakeSurroundingTextInputContextHandler(ash::SurroundingTextInfo info)
      : info_(std::move(info)) {}
  ash::SurroundingTextInfo GetSurroundingTextInfo() override { return info_; }

 private:
  ash::SurroundingTextInfo info_;
};

// Manifest whose key maps to "ilanclmaeigfpnmdlgelmhkpkegdioip" (allowlisted by
// ExtensionInputMethodApiTest).
constexpr char kAllowlistedImeManifest[] =
    "{\"key\":\"MIGfMA0GCSqGSIb3DQEBAQUAA4GNADCBiQKBgQC9fDu8apG3Dz72XTT3Ym1SfG"
    "t06tdowTlYQ+3lGlCbVpfnMOmewgRgYxzUtUPso9aQERZcmI2+7UtbWjtk6/usl9Hr7a1JBQw"
    "faUoUygEe56ajUeZhe/ErkH5CXT84U0pokfPr5vMvc7RVPduU+UBiF0DnGb/hSpzz/1UhJ5H9"
    "AwIDAQAB\",\"name\":\"Test IME\",\"version\":\"1.0\","
    "\"manifest_version\":3,"
    "\"background\":{\"service_worker\":\"background.js\"},"
    "\"permissions\":[\"input\",\"inputMethodPrivate\"],"
    "\"input_components\":[{\"name\":\"Test IME\",\"id\":\"test_ime\","
    "\"language\":\"en\",\"layouts\":[\"us\"]}]}";

}  // namespace

IN_PROC_BROWSER_TEST_F(ExtensionInputMethodApiTest,
                       GetSurroundingTextAuthorization) {
  Profile* profile = browser()->GetProfile();
  ASSERT_NO_FATAL_FAILURE(
      FocusTextFieldWithValue(browser(), "hello world", /*selection_pos=*/5));

  // An extension that does not register an IME engine is rejected.
  scoped_refptr<const extensions::Extension> non_ime_ext =
      extensions::ExtensionBuilder("Non-IME").Build();
  ExpectGetSurroundingTextError(profile, non_ime_ext.get(),
                                "The engine is not available.");

  // Load an allowlisted IME extension; it is rejected while not active.
  extensions::TestExtensionDir ime_dir;
  ime_dir.WriteManifest(kAllowlistedImeManifest);
  ime_dir.WriteFile(FILE_PATH_LITERAL("background.js"), "");
  const extensions::Extension* ime_ext = LoadExtension(ime_dir.UnpackedPath());
  ASSERT_TRUE(ime_ext);
  ExpectGetSurroundingTextError(profile, ime_ext, "The engine is not active.");

  // Once active, verify end-to-end JS bindings + permission + IPC access.
  ActivateTestIme(ime_ext->id());
  extensions::ExtensionBackgroundPageWaiter(profile, *ime_ext)
      .WaitForBackgroundInitialized();
  base::Value js_result = extensions::BackgroundScriptExecutor::ExecuteScript(
      profile, ime_ext->id(),
      "chrome.inputMethodPrivate.getSurroundingText(100, 100, "
      "(info) => chrome.test.sendScriptResult(info));",
      extensions::BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  ASSERT_TRUE(js_result.is_dict());
  ExpectSurroundingTextDict(js_result.GetDict(), "hello", "", " world");

  // Negative lengths and malformed IPC args are rejected.
  ExpectGetSurroundingTextError(profile, ime_ext, "Invalid negative parameters",
                                /*before_length=*/-1, /*after_length=*/0);
  ExpectGetSurroundingTextError(profile, ime_ext, "Invalid negative parameters",
                                /*before_length=*/0, /*after_length=*/-1);
  {
    extensions::ExtensionFunctionDispatcher dispatcher(profile);
    auto fn = MakeGetSurroundingTextFunction(ime_ext);
    fn->SetArgs(base::ListValue());
    fn->SetDispatcher(dispatcher.AsWeakPtr());
    fn->set_has_callback(true);
    base::test::TestFuture<
        ExtensionFunction::ResponseType, extensions::mojom::ResponseWrapperPtr,
        const std::string&, extensions::mojom::ExtraResponseDataPtr>
        future;
    fn->set_response_callback(future.GetCallback());
    fn->RunWithValidation().Execute();
    EXPECT_EQ(ExtensionFunction::ResponseType::kBadMessage,
              std::get<0>(future.Take()));
  }

  // Even if the extension's engine still believes it is active, reject when it
  // does not match IMEBridge's current engine handler.
  {
    ash::IMEBridge* bridge = ash::IMEBridge::Get();
    ash::TextInputMethod* saved_engine = bridge->GetCurrentEngineHandler();
    ASSERT_TRUE(saved_engine);
    base::ScopedClosureRunner restore_engine(
        base::BindOnce(&ash::IMEBridge::SetCurrentEngineHandler,
                       base::Unretained(bridge), saved_engine));
    bridge->SetCurrentEngineHandler(nullptr);

    ExpectGetSurroundingTextError(
        profile, ime_ext, "The engine is not the current IME bridge handler.");
  }

  // Out-of-bounds selection_range returns undefined; large after_length clamps
  // without integer overflow.
  {
    ash::IMEBridge* bridge = ash::IMEBridge::Get();
    base::ScopedClosureRunner restore_context(base::BindOnce(
        &ash::IMEBridge::SetInputContextHandler, base::Unretained(bridge),
        bridge->GetInputContextHandler()));

    FakeSurroundingTextInputContextHandler oob_handler(
        {u"short", gfx::Range(0, 100)});
    bridge->SetInputContextHandler(&oob_handler);
    std::optional<base::Value> oob_result =
        extensions::api_test_utils::RunFunctionAndReturnSingleResult(
            MakeGetSurroundingTextFunction(ime_ext), "[10, 10]", profile);
    EXPECT_TRUE(oob_result && oob_result->is_none());

    FakeSurroundingTextInputContextHandler clamp_handler(
        {u"abcdef", gfx::Range(2, 4)});
    bridge->SetInputContextHandler(&clamp_handler);
    ExpectGetSurroundingText(profile, ime_ext, "b", "cd", "ef",
                             /*before_length=*/1,
                             /*after_length=*/std::numeric_limits<int>::max());
  }
}

class InputMethodPrivateMultiUserBrowserTest
    : public MixinBasedInProcessBrowserTest {
 public:
  InputMethodPrivateMultiUserBrowserTest() {
    set_exit_when_last_browser_closes(false);
    login_mixin_.AppendRegularUsers(2);
  }
  InputMethodPrivateMultiUserBrowserTest(
      const InputMethodPrivateMultiUserBrowserTest&) = delete;
  InputMethodPrivateMultiUserBrowserTest& operator=(
      const InputMethodPrivateMultiUserBrowserTest&) = delete;

 protected:
  ash::LoginManagerMixin login_mixin_{&mixin_host_};
};

IN_PROC_BROWSER_TEST_F(InputMethodPrivateMultiUserBrowserTest,
                       InactiveUserCannotReadActiveUserSurroundingText) {
  const auto& users = login_mixin_.users();
  auto* user_manager = user_manager::UserManager::Get();

  // Sign in User A and register/activate User A's IME engine.
  login_mixin_.LoginWithDefaultContext(users[0]);
  login_mixin_.WaitForActiveSession();
  Profile* profile_a = ash::ProfileHelper::Get()->GetProfileByUser(
      user_manager->FindUser(users[0].account_id));
  ASSERT_TRUE(profile_a);

  scoped_refptr<const extensions::Extension> ime_ext_a =
      extensions::ExtensionBuilder("User A IME").Build();
  extensions::InputComponentInfo component;
  component.name = "Test IME";
  component.id = "test_ime";
  component.languages.insert("en");
  component.layouts.insert("us");
  ASSERT_TRUE(
      extensions::GetInputImeEventRouter(profile_a)->RegisterImeExtension(
          ime_ext_a->id(), {component}));
  ActivateTestIme(ime_ext_a->id());

  BrowserWindowInterface* browser_a = CreateBrowser(profile_a);
  ASSERT_NO_FATAL_FAILURE(FocusTextFieldWithValue(browser_a, "user-a-text"));
  ExpectGetSurroundingText(profile_a, ime_ext_a.get(), "user-a-text", "", "");

  // Add and switch to User B, then wait for the adding overlay to finish and
  // the session to become active before focusing User B's text field.
  ash::UserAddingScreen::Get()->Start();
  login_mixin_.LoginWithDefaultContext(users[1]);
  ASSERT_TRUE(base::test::RunUntil([]() {
    return !ash::UserAddingScreen::Get()->IsRunning() &&
           session_manager::SessionManager::Get()->session_state() ==
               session_manager::SessionState::ACTIVE;
  }));
  ASSERT_EQ(user_manager->GetActiveUser()->GetAccountId(), users[1].account_id);

  Profile* profile_b = ash::ProfileHelper::Get()->GetProfileByUser(
      user_manager->FindUser(users[1].account_id));
  ASSERT_TRUE(profile_b);
  BrowserWindowInterface* browser_b = CreateBrowser(profile_b);
  ASSERT_NO_FATAL_FAILURE(FocusTextFieldWithValue(browser_b, "user-b-secret"));

  // User A's previously active IME extension may not read User B's text.
  ExpectGetSurroundingTextError(profile_a, ime_ext_a.get(),
                                "The engine is not active.");

  // Switching back to User A restores User A's active IME access.
  user_manager->SwitchActiveUser(users[0].account_id);
  ASSERT_EQ(user_manager->GetActiveUser()->GetAccountId(), users[0].account_id);
  ASSERT_NO_FATAL_FAILURE(FocusTextFieldWithValue(browser_a, "user-a-again"));
  ExpectGetSurroundingText(profile_a, ime_ext_a.get(), "user-a-again", "", "");

  // Directly switching from User A to User B (without UserAddingScreen) must
  // also disable User A's IME engine and block reading User B's text.
  user_manager->SwitchActiveUser(users[1].account_id);
  ASSERT_EQ(user_manager->GetActiveUser()->GetAccountId(), users[1].account_id);
  ASSERT_NO_FATAL_FAILURE(
      FocusTextFieldWithValue(browser_b, "user-b-direct-switch"));
  ExpectGetSurroundingTextError(profile_a, ime_ext_a.get(),
                                "The engine is not active.");
}
