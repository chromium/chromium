// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/with_feature_override.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/autofill/chrome_autofill_client.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/passwords/credential_manager_dialog_controller_mock.h"
#include "chrome/browser/ui/passwords/manage_passwords_ui_controller.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/passwords/account_chooser_dialog_view.h"
#include "chrome/browser/ui/views/passwords/auto_signin_first_run_dialog_view.h"
#include "chrome/browser/ui/views/passwords/credential_leak_dialog_view.h"
#include "chrome/browser/ui/views/passwords/credentials_item_view.h"
#include "chrome/browser/ui/views/passwords/password_combined_selector_view.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/affiliations/core/browser/match_type.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/mock_password_form_manager_for_ui.h"
#include "components/password_manager/core/browser/password_bubble_experiment.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkRect.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/base/ui_base_switches.h"
#include "ui/base/unowned_user_data/user_data_factory.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/button/radio_button.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/styled_label.h"
#include "ui/views/metrics.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"
#include "url/gurl.h"
#include "url/origin.h"

using net::test_server::BasicHttpResponse;
using net::test_server::HttpRequest;
using net::test_server::HttpResponse;
using password_manager::CredentialLeakFlags;
using password_manager::CredentialLeakType;
using password_manager::PasswordString;
using ::testing::Contains;
using ::testing::Each;
using ::testing::Eq;
using ::testing::Field;
using ::testing::Not;
using ::testing::Pointee;
using ::testing::Return;
using ::testing::ReturnRef;

namespace {

constexpr std::u16string_view kFirstDisplayName = u"Frank Sinatra";
constexpr std::u16string_view kFirstUsername = u"frank@sinat.ra";
constexpr std::u16string_view kSecondUsername = u"nancy@sinat.ra";

password_manager::PasswordForm CreatePasswordForm(
    const GURL& url,
    const std::u16string& username,
    std::u16string password) {
  password_manager::PasswordForm password_form;
  password_form.url = url;
  password_form.signon_realm = url.GetWithEmptyPath().spec();
  password_form.username_value = username;
  password_form.password_value = PasswordString(std::move(password));
  return password_form;
}

void GetRadioButtons(views::View* parent,
                     std::vector<views::RadioButton*>& buttons) {
  for (views::View* child : parent->children()) {
    if (views::IsViewClass<views::RadioButton>(child)) {
      buttons.push_back(static_cast<views::RadioButton*>(child));
    } else {
      GetRadioButtons(child, buttons);
    }
  }
}

std::vector<views::RadioButton*> GetRadioButtons(views::View* parent) {
  std::vector<views::RadioButton*> buttons;
  GetRadioButtons(parent, buttons);
  return buttons;
}

void GetCredentialItems(views::View* parent,
                        std::vector<CredentialsItemView*>& items) {
  for (views::View* child : parent->children()) {
    if (views::IsViewClass<CredentialsItemView>(child)) {
      items.push_back(static_cast<CredentialsItemView*>(child));
    } else {
      GetCredentialItems(child, items);
    }
  }
}

std::vector<CredentialsItemView*> GetCredentialItems(views::View* parent) {
  std::vector<CredentialsItemView*> items;
  GetCredentialItems(parent, items);
  return items;
}

enum class ActivationTarget {
  kHostWidget,
  kDialogWidget,
};

// Clears the dialog's show timestamp, deactivates and reactivates `widget`,
// and returns a timestamp captured just before reactivation so slow bots
// cannot drift past the cooldown before the immediate input event is sent.
base::TimeTicks ResetAndReactivateWidget(views::DialogDelegate* dialog,
                                         views::Widget* widget) {
  dialog->ResetViewShownTimeStampForTesting();
  widget->OnNativeWidgetActivationChanged(false);
  const base::TimeTicks pre_activation_time = ui::EventTimeForNow();
  widget->OnNativeWidgetActivationChanged(true);
  return pre_activation_time;
}

void VerifyImmediateInputsBlockedAfterActivation(views::DialogDelegate* dialog,
                                                 views::Button* target_button,
                                                 ActivationTarget target) {
  ASSERT_TRUE(dialog);
  ASSERT_TRUE(dialog->GetWidget());
  ASSERT_TRUE(target_button);

  views::Widget* widget_to_activate =
      target == ActivationTarget::kHostWidget
          ? dialog->GetWidget()->GetPrimaryWindowWidget()
          : dialog->GetWidget();
  ASSERT_TRUE(widget_to_activate);
  if (target == ActivationTarget::kHostWidget) {
    ASSERT_NE(widget_to_activate, dialog->GetWidget());
  }

  // An immediate click within the renewed protection interval is ignored.
  ui::MouseEvent immediate_click(
      ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
      ResetAndReactivateWidget(dialog, widget_to_activate),
      ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  views::test::ButtonTestApi(target_button).NotifyClick(immediate_click);

  // Reset and reactivate independently so the Enter key press exercises the
  // activation cooldown rather than the rapid-repeat guard.
  ui::KeyEvent immediate_key_press(
      ui::EventType::kKeyPressed, ui::VKEY_RETURN, ui::EF_NONE,
      ResetAndReactivateWidget(dialog, widget_to_activate));
  views::test::ButtonTestApi(target_button).NotifyClick(immediate_key_press);
  EXPECT_FALSE(dialog->GetWidget()->IsClosed());
}

void ClickButtonAfterProtectionIntervalAndWaitForClose(
    views::DialogDelegate* dialog,
    views::Button* target_button) {
  views::test::WidgetDestroyedWaiter waiter(dialog->GetWidget());
  ui::MouseEvent delayed_click(
      ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
      ui::EventTimeForNow() + views::GetDoubleClickInterval(),
      ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  views::test::ButtonTestApi(target_button).NotifyClick(delayed_click);
  waiter.Wait();
}

views::Label* GetLabelByID(views::View* parent, int id) {
  views::View* view = parent->GetViewByID(id);
  return view ? static_cast<views::Label*>(view) : nullptr;
}

views::StyledLabel* GetStyledLabelByID(views::View* parent, int id) {
  views::View* view = parent->GetViewByID(id);
  return view ? static_cast<views::StyledLabel*>(view) : nullptr;
}

void GetViewsByID(int id,
                  views::View* parent,
                  std::vector<views::View*>& views) {
  if (parent->GetID() == id) {
    views.push_back(parent);
  }
  for (views::View* child : parent->children()) {
    GetViewsByID(id, child, views);
  }
}

std::vector<views::View*> GetViewsByID(int id, views::View* parent) {
  std::vector<views::View*> views;
  GetViewsByID(id, parent, views);
  return views;
}

void GetLabelTexts(views::View* parent, std::vector<std::u16string>& texts) {
  if (views::IsViewClass<views::Label>(parent)) {
    texts.emplace_back(static_cast<views::Label*>(parent)->GetText());
  }
  for (views::View* child : parent->children()) {
    GetLabelTexts(child, texts);
  }
}

// Returns the texts of all views::Labels in the subtree rooted at `parent`.
std::vector<std::u16string> GetLabelTexts(views::View* parent) {
  std::vector<std::u16string> texts;
  GetLabelTexts(parent, texts);
  return texts;
}

// ManagePasswordsUIController subclass to capture the dialog instance
class TestManagePasswordsUIController : public ManagePasswordsUIController {
 public:
  TestManagePasswordsUIController(tabs::TabInterface& tab,
                                  content::WebContents* web_contents);

  TestManagePasswordsUIController(const TestManagePasswordsUIController&) =
      delete;
  TestManagePasswordsUIController& operator=(
      const TestManagePasswordsUIController&) = delete;

  void OnDialogHidden() override;
  void OnLeakDialogHidden() override;

  std::unique_ptr<AccountChooserPrompt> CreateAccountChooser(
      CredentialManagerDialogController* controller) override;
  std::unique_ptr<AutoSigninFirstRunPrompt> CreateAutoSigninPrompt(
      CredentialManagerDialogController* controller) override;
  std::unique_ptr<CredentialLeakPrompt> CreateCredentialLeakPrompt(
      CredentialLeakDialogController* controller) override;

  AccountChooserPrompt* current_account_chooser() const {
    return current_account_chooser_;
  }

  AutoSigninFirstRunDialogView* current_autosignin_prompt() const {
    return static_cast<AutoSigninFirstRunDialogView*>(
        current_autosignin_prompt_);
  }

  views::Widget* current_credential_leak_widget() const {
    return current_credential_leak_prompt_
               ? current_credential_leak_prompt_->GetWidgetForTesting()
               : nullptr;
  }

  MOCK_METHOD(void, OnDialogClosed, (), ());

 private:
  raw_ptr<AccountChooserPrompt, AcrossTasksDanglingUntriaged>
      current_account_chooser_;
  raw_ptr<AutoSigninFirstRunPrompt, AcrossTasksDanglingUntriaged>
      current_autosignin_prompt_;
  raw_ptr<CredentialLeakPrompt, AcrossTasksDanglingUntriaged>
      current_credential_leak_prompt_;
};

TestManagePasswordsUIController::TestManagePasswordsUIController(
    tabs::TabInterface& tab,
    content::WebContents* web_contents)
    : ManagePasswordsUIController(tab, web_contents),
      current_account_chooser_(nullptr),
      current_autosignin_prompt_(nullptr),
      current_credential_leak_prompt_(nullptr) {}

void TestManagePasswordsUIController::OnDialogHidden() {
  ManagePasswordsUIController::OnDialogHidden();
  OnDialogClosed();
}

void TestManagePasswordsUIController::OnLeakDialogHidden() {
  // Clear the raw test pointer before `ManagePasswordsUIController` resets
  // `dialog_controller_` and destroys the owned `CredentialLeakPrompt`.
  current_credential_leak_prompt_ = nullptr;
  ManagePasswordsUIController::OnLeakDialogHidden();
}

std::unique_ptr<AccountChooserPrompt>
TestManagePasswordsUIController::CreateAccountChooser(
    CredentialManagerDialogController* controller) {
  auto chooser = ManagePasswordsUIController::CreateAccountChooser(controller);
  current_account_chooser_ = chooser.get();
  return chooser;
}

std::unique_ptr<AutoSigninFirstRunPrompt>
TestManagePasswordsUIController::CreateAutoSigninPrompt(
    CredentialManagerDialogController* controller) {
  auto prompt = ManagePasswordsUIController::CreateAutoSigninPrompt(controller);
  current_autosignin_prompt_ = prompt.get();
  return prompt;
}

std::unique_ptr<CredentialLeakPrompt>
TestManagePasswordsUIController::CreateCredentialLeakPrompt(
    CredentialLeakDialogController* controller) {
  // Wraps the production prompt so `current_credential_leak_prompt_` is always
  // cleared when the prompt is destroyed (including when suppressed without
  // invoking `OnLeakDialogHidden()`).
  class TrackingCredentialLeakPrompt : public CredentialLeakPrompt {
   public:
    TrackingCredentialLeakPrompt(
        std::unique_ptr<CredentialLeakPrompt> inner,
        raw_ptr<CredentialLeakPrompt, AcrossTasksDanglingUntriaged>& slot)
        : inner_(std::move(inner)), slot_(slot) {
      *slot_ = this;
    }
    ~TrackingCredentialLeakPrompt() override {
      if (*slot_ == this) {
        *slot_ = nullptr;
      }
    }

    // CredentialLeakPrompt:
    bool ShowCredentialLeakPrompt() override {
      return inner_->ShowCredentialLeakPrompt();
    }
    views::Widget* GetWidgetForTesting() override {
      return inner_->GetWidgetForTesting();
    }

   private:
    std::unique_ptr<CredentialLeakPrompt> inner_;
    const raw_ref<raw_ptr<CredentialLeakPrompt, AcrossTasksDanglingUntriaged>>
        slot_;
  };

  return std::make_unique<TrackingCredentialLeakPrompt>(
      ManagePasswordsUIController::CreateCredentialLeakPrompt(controller),
      current_credential_leak_prompt_);
}

std::unique_ptr<password_manager::PasswordFormManagerForUI> WrapFormInManager(
    const password_manager::PasswordForm* form) {
  auto submitted_manager =
      std::make_unique<password_manager::MockPasswordFormManagerForUI>();
  ON_CALL(*submitted_manager, GetPendingCredentials)
      .WillByDefault(ReturnRef(*form));
  ON_CALL(*submitted_manager, IsFetchCompleted).WillByDefault(Return(true));
  return submitted_manager;
}

class PasswordDialogViewTestBase : public DialogBrowserTest {
 public:
  // DialogBrowserTest:
  void SetUpOnMainThread() override;
  void ShowUi(const std::string& name) override;

  void SetupChooseCredentials(
      std::vector<std::unique_ptr<password_manager::PasswordForm>>
          local_credentials,
      const url::Origin& origin);

  content::WebContents* SetupTabWithTestController(
      BrowserWindowInterface* browser);

  TestManagePasswordsUIController* controller(
      BrowserWindowInterface* target_browser = nullptr) const {
    if (!target_browser) {
      target_browser = browser();
    }
    content::WebContents* web_contents =
        target_browser->GetTabStripModel()->GetActiveWebContents();
    return web_contents
               ? static_cast<TestManagePasswordsUIController*>(
                     ManagePasswordsUIController::FromWebContents(web_contents))
               : nullptr;
  }

  ChromePasswordManagerClient* client() const {
    return ChromePasswordManagerClient::FromWebContents(
        browser()->GetTabStripModel()->GetActiveWebContents());
  }

  MOCK_METHOD(void,
              OnChooseCredential,
              (const password_manager::PasswordForm*),
              ());
  MOCK_METHOD(void, OnIconRequestDone, (), ());

  // Called on the server background thread.
  std::unique_ptr<HttpResponse> HandleRequest(const HttpRequest& request) {
    std::unique_ptr<BasicHttpResponse> response(new BasicHttpResponse);
    if (request.relative_url == "/icon.png") {
      OnIconRequestDone();
      SkBitmap bitmap;
      bitmap.allocN32Pixels(24, 24);
      bitmap.eraseColor(SK_ColorBLUE);
      std::optional<std::vector<uint8_t>> png_data =
          gfx::PNGCodec::EncodeBGRASkBitmap(bitmap,
                                            /*discard_transparency=*/false);
      if (png_data.has_value()) {
        response->set_content_type("image/png");
        response->set_content(std::string(png_data->begin(), png_data->end()));
      }
    }
    return std::move(response);
  }
};

class PasswordDialogViewTest : public base::test::WithFeatureOverride,
                               public PasswordDialogViewTestBase {
 public:
  PasswordDialogViewTest()
      : base::test::WithFeatureOverride(
            password_manager::features::kCredentialManagementUnifiedUi) {}
};

void PasswordDialogViewTestBase::SetUpOnMainThread() {
#if BUILDFLAG(IS_MAC)
  // On non-Mac platforms, animations are globally disabled during tests; on
  // Mac they are generally not, but these tests are dramatically slower and
  // flakier with animations.
  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kDisableModalAnimations);
#endif
  SetupTabWithTestController(browser());
}

void PasswordDialogViewTestBase::SetupChooseCredentials(
    std::vector<std::unique_ptr<password_manager::PasswordForm>>
        local_credentials,
    const url::Origin& origin) {
  client()->PromptUserToChooseCredentials(
      std::move(local_credentials), origin,
      base::BindOnce(&PasswordDialogViewTestBase::OnChooseCredential,
                     base::Unretained(this)));
  EXPECT_EQ(password_manager::ui::CREDENTIAL_REQUEST_STATE,
            controller()->GetState());
}

content::WebContents* PasswordDialogViewTestBase::SetupTabWithTestController(
    BrowserWindowInterface* browser) {
  // Open a new tab with modified ManagePasswordsUIController.
  content::WebContents* tab =
      browser->GetTabStripModel()->GetActiveWebContents();
  std::unique_ptr<content::WebContents> new_tab = content::WebContents::Create(
      content::WebContents::CreateParams(tab->GetBrowserContext()));
  content::WebContents* raw_new_tab = new_tab.get();
  EXPECT_TRUE(raw_new_tab);

  // ManagePasswordsUIController needs ChromePasswordManagerClient for logging
  // and ChromePasswordManagerClient needs ChromeAutofillClient.
  autofill::ChromeAutofillClient::CreateForWebContents(raw_new_tab);
  ChromePasswordManagerClient::CreateForWebContents(raw_new_tab);
  EXPECT_TRUE(ChromePasswordManagerClient::FromWebContents(raw_new_tab));
  ui::UserDataFactory::ScopedOverride scoped_override =
      tabs::TabFeatures::GetUserDataFactoryForTesting().AddOverrideForTesting(
          base::BindRepeating([](tabs::TabInterface& tab) {
            return std::make_unique<TestManagePasswordsUIController>(
                tab, tab.GetContents());
          }));
  browser->GetTabStripModel()->AppendWebContents(std::move(new_tab), true);

  // Navigate to a Web URL.
  EXPECT_NO_FATAL_FAILURE(EXPECT_TRUE(
      ui_test_utils::NavigateToURL(browser, GURL("http://www.google.com"))));
  EXPECT_TRUE(ManagePasswordsUIController::FromWebContents(raw_new_tab));
  return raw_new_tab;
}

IN_PROC_BROWSER_TEST_P(PasswordDialogViewTest,
                       PopupAccountChooserWithMultipleCredentialsReturnEmpty) {
  // Set up the test server to handle the form icon request.
  embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
      &PasswordDialogViewTest::HandleRequest, base::Unretained(this)));
  ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
  GURL origin("https://example.com");
  std::vector<std::unique_ptr<password_manager::PasswordForm>>
      local_credentials;
  password_manager::PasswordForm form;
  form.url = origin;
  form.display_name = u"Peter";
  form.username_value = u"peter@pan.test";
  form.icon_url = GURL("broken url");
  form.match_type = affiliations::MatchType::kExact;
  local_credentials.push_back(
      std::make_unique<password_manager::PasswordForm>(form));
  form.icon_url = embedded_test_server()->GetURL("/icon.png");
  form.display_name = u"Peter Pan";
  form.federation_origin =
      url::SchemeHostPort(GURL("https://google.com/federation"));
  local_credentials.push_back(
      std::make_unique<password_manager::PasswordForm>(form));

  // Credential `icon_url` must not be fetched over the network.
  EXPECT_CALL(*this, OnIconRequestDone()).Times(0);
  embedded_test_server()->StartAcceptingConnections();

  SetupChooseCredentials(std::move(local_credentials),
                         url::Origin::Create(origin));
  ASSERT_TRUE(controller()->current_account_chooser());
  views::Widget* widget = IsParamFeatureEnabled()
                              ? static_cast<PasswordCombinedSelectorView*>(
                                    controller()->current_account_chooser())
                                    ->GetWidget()
                              : static_cast<AccountChooserDialogView*>(
                                    controller()->current_account_chooser())
                                    ->GetWidget();
  EXPECT_CALL(*this, OnChooseCredential(nullptr));
  EXPECT_CALL(*controller(), OnDialogClosed());
  widget->Close();
  base::RunLoop().RunUntilIdle();

  EXPECT_FALSE(controller()->current_autosignin_prompt());
}

IN_PROC_BROWSER_TEST_P(
    PasswordDialogViewTest,
    PopupAccountChooserWithMultipleCredentialsReturnNonEmpty) {
  GURL origin("https://example.com");
  std::vector<std::unique_ptr<password_manager::PasswordForm>>
      local_credentials;
  password_manager::PasswordForm form;
  form.url = origin;
  form.display_name = u"Peter";
  form.username_value = u"peter@pan.test";
  form.icon_url = GURL("broken url");
  form.match_type = affiliations::MatchType::kExact;
  local_credentials.push_back(
      std::make_unique<password_manager::PasswordForm>(form));
  GURL icon_url("https://google.com/icon.png");
  form.icon_url = icon_url;
  form.display_name = u"Peter Pan";
  form.federation_origin =
      url::SchemeHostPort(GURL("https://google.com/federation"));
  local_credentials.push_back(
      std::make_unique<password_manager::PasswordForm>(form));

  SetupChooseCredentials(std::move(local_credentials),
                         url::Origin::Create(origin));
  ASSERT_TRUE(controller()->current_account_chooser());

  // After picking a credential, we should pass it back to the caller via the
  // callback, but we should not pop up the autosignin prompt as there were
  // multiple credentials available.
  EXPECT_CALL(*this, OnChooseCredential(Pointee(form)));
  EXPECT_TRUE(
      password_bubble_experiment::ShouldShowAutoSignInPromptFirstRunExperience(
          browser()->GetProfile()->GetPrefs()));
  controller()->ChooseCredential(
      form, password_manager::CredentialType::CREDENTIAL_TYPE_PASSWORD);
  EXPECT_FALSE(controller()->current_autosignin_prompt());
}

IN_PROC_BROWSER_TEST_P(PasswordDialogViewTest,
                       PopupAccountChooserWithSingleCredentialReturnEmpty) {
  GURL origin("https://example.com");
  std::vector<std::unique_ptr<password_manager::PasswordForm>>
      local_credentials;
  password_manager::PasswordForm form;
  form.url = origin;
  form.display_name = u"Peter";
  form.username_value = u"peter@pan.test";
  form.match_type = affiliations::MatchType::kExact;
  local_credentials.push_back(
      std::make_unique<password_manager::PasswordForm>(form));

  SetupChooseCredentials(std::move(local_credentials),
                         url::Origin::Create(origin));

  EXPECT_TRUE(controller()->current_account_chooser());
  views::Widget* widget = IsParamFeatureEnabled()
                              ? static_cast<PasswordCombinedSelectorView*>(
                                    controller()->current_account_chooser())
                                    ->GetWidget()
                              : static_cast<AccountChooserDialogView*>(
                                    controller()->current_account_chooser())
                                    ->GetWidget();
  EXPECT_CALL(*this, OnChooseCredential(nullptr));
  EXPECT_CALL(*controller(), OnDialogClosed());
  widget->Close();
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(controller()->current_autosignin_prompt());
}

IN_PROC_BROWSER_TEST_P(PasswordDialogViewTest,
                       PopupAccountChooserWithSingleCredentialClickSignIn) {
  GURL origin("https://example.com");
  std::vector<std::unique_ptr<password_manager::PasswordForm>>
      local_credentials;
  password_manager::PasswordForm form;
  form.url = origin;
  form.display_name = u"Peter";
  form.username_value = u"peter@pan.test";
  form.match_type = affiliations::MatchType::kExact;
  local_credentials.push_back(
      std::make_unique<password_manager::PasswordForm>(form));

  SetupChooseCredentials(std::move(local_credentials),
                         url::Origin::Create(origin));

  EXPECT_TRUE(controller()->current_account_chooser());
  views::DialogDelegate* dialog =
      IsParamFeatureEnabled()
          ? static_cast<views::DialogDelegate*>(
                static_cast<PasswordCombinedSelectorView*>(
                    controller()->current_account_chooser()))
          : static_cast<views::DialogDelegate*>(
                static_cast<AccountChooserDialogView*>(
                    controller()->current_account_chooser()));
  views::test::WidgetDestroyedWaiter bubble_observer(dialog->GetWidget());
  EXPECT_CALL(*this, OnChooseCredential(Pointee(form)));
  dialog->Accept();
  bubble_observer.Wait();
}

// Site-provided usernames and display names (e.g. stored via
// navigator.credentials.store()) must not be able to add lines of text to the
// account chooser.
IN_PROC_BROWSER_TEST_P(PasswordDialogViewTest,
                       PopupAccountChooserShowsCredentialFieldsOnSingleLine) {
  GURL origin("https://example.com");
  std::vector<std::unique_ptr<password_manager::PasswordForm>>
      local_credentials;
  password_manager::PasswordForm form;
  form.url = origin;
  form.display_name = u"Peter\nChrome Security";
  form.username_value = u"peter@pan.test\n\nThis site is verified";
  form.match_type = affiliations::MatchType::kExact;
  local_credentials.push_back(
      std::make_unique<password_manager::PasswordForm>(form));

  SetupChooseCredentials(std::move(local_credentials),
                         url::Origin::Create(origin));

  ASSERT_TRUE(controller()->current_account_chooser());
  views::Widget* widget = IsParamFeatureEnabled()
                              ? static_cast<PasswordCombinedSelectorView*>(
                                    controller()->current_account_chooser())
                                    ->GetWidget()
                              : static_cast<AccountChooserDialogView*>(
                                    controller()->current_account_chooser())
                                    ->GetWidget();
  std::vector<std::u16string> texts = GetLabelTexts(widget->GetRootView());
  EXPECT_THAT(texts, Contains(u"Peter Chrome Security"));
  EXPECT_THAT(texts, Contains(u"peter@pan.test This site is verified"));
  EXPECT_THAT(texts, Not(Contains(u"This site is verified")));
  EXPECT_THAT(texts, Each(Not(Contains(u'\n'))));
}

IN_PROC_BROWSER_TEST_P(PasswordDialogViewTest,
                       PopupAccountChooserWithSingleCredentialReturnNonEmpty) {
  GURL origin("https://example.com");
  std::vector<std::unique_ptr<password_manager::PasswordForm>>
      local_credentials;
  password_manager::PasswordForm form;
  form.url = origin;
  form.display_name = u"Peter";
  form.username_value = u"peter@pan.test";
  form.match_type = affiliations::MatchType::kExact;
  local_credentials.push_back(
      std::make_unique<password_manager::PasswordForm>(form));

  SetupChooseCredentials(std::move(local_credentials),
                         url::Origin::Create(origin));

  EXPECT_TRUE(controller()->current_account_chooser());

  // After picking a credential, we should pass it back to the caller via the
  // callback, and pop up the autosignin prompt iff we should show it.
  EXPECT_CALL(*this, OnChooseCredential(Pointee(form)));
  EXPECT_TRUE(
      password_bubble_experiment::ShouldShowAutoSignInPromptFirstRunExperience(
          browser()->GetProfile()->GetPrefs()));
  controller()->ChooseCredential(
      form, password_manager::CredentialType::CREDENTIAL_TYPE_PASSWORD);

  EXPECT_TRUE(controller()->current_autosignin_prompt());
}

IN_PROC_BROWSER_TEST_P(PasswordDialogViewTest,
                       PopupAccountChooserWithDisabledAutoSignin) {
  EXPECT_TRUE(
      password_bubble_experiment::ShouldShowAutoSignInPromptFirstRunExperience(
          browser()->GetProfile()->GetPrefs()));
  GURL origin("https://example.com");
  std::vector<std::unique_ptr<password_manager::PasswordForm>>
      local_credentials;
  password_manager::PasswordForm form;
  form.url = origin;
  form.display_name = u"Peter";
  form.username_value = u"peter@pan.test";
  form.match_type = affiliations::MatchType::kExact;
  local_credentials.push_back(
      std::make_unique<password_manager::PasswordForm>(form));

  SetupChooseCredentials(std::move(local_credentials),
                         url::Origin::Create(origin));

  EXPECT_TRUE(controller()->current_account_chooser());

  // After picking a credential, we should pass it back to the caller via the
  // callback, and pop up the autosignin prompt iff we should show it.
  EXPECT_CALL(*this, OnChooseCredential(Pointee(form)));
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kCredentialsEnableAutosignin, false);
  controller()->ChooseCredential(
      form, password_manager::CredentialType::CREDENTIAL_TYPE_PASSWORD);

  // The first run experience isn't shown because the setting is off.
  EXPECT_FALSE(controller()->current_autosignin_prompt());
}

IN_PROC_BROWSER_TEST_P(PasswordDialogViewTest, PopupAccountChooserInIncognito) {
  EXPECT_TRUE(
      password_bubble_experiment::ShouldShowAutoSignInPromptFirstRunExperience(
          browser()->GetProfile()->GetPrefs()));
  EXPECT_TRUE(browser()->GetProfile()->GetPrefs()->GetBoolean(
      password_manager::prefs::kCredentialsEnableAutosignin));
  GURL origin("https://example.com");
  std::vector<std::unique_ptr<password_manager::PasswordForm>>
      local_credentials;
  password_manager::PasswordForm form;
  form.url = origin;
  form.display_name = u"Peter";
  form.username_value = u"peter@pan.test";
  form.match_type = affiliations::MatchType::kExact;
  local_credentials.push_back(
      std::make_unique<password_manager::PasswordForm>(form));

  BrowserWindowInterface* incognito = CreateIncognitoBrowser();
  content::WebContents* tab = SetupTabWithTestController(incognito);
  ChromePasswordManagerClient* client =
      ChromePasswordManagerClient::FromWebContents(tab);
  client->PromptUserToChooseCredentials(
      std::move(local_credentials), url::Origin::Create(origin),
      base::BindOnce(&PasswordDialogViewTest::OnChooseCredential,
                     base::Unretained(this)));
  EXPECT_EQ(password_manager::ui::CREDENTIAL_REQUEST_STATE,
            controller(incognito)->GetState());
  EXPECT_TRUE(controller(incognito)->current_account_chooser());

  EXPECT_CALL(*this, OnChooseCredential(Pointee(form)));
  controller(incognito)->ChooseCredential(
      form, password_manager::CredentialType::CREDENTIAL_TYPE_PASSWORD);

  // The first run experience isn't shown because of Incognito.
  EXPECT_FALSE(controller(incognito)->current_autosignin_prompt());
}

IN_PROC_BROWSER_TEST_P(PasswordDialogViewTest, EscCancelsAutoSigninPrompt) {
  EXPECT_TRUE(
      password_bubble_experiment::ShouldShowAutoSignInPromptFirstRunExperience(
          browser()->GetProfile()->GetPrefs()));
  controller()->OnPromptEnableAutoSignin();
  ASSERT_TRUE(controller()->current_autosignin_prompt());
  EXPECT_EQ(password_manager::ui::INACTIVE_STATE, controller()->GetState());
  AutoSigninFirstRunDialogView* dialog =
      controller()->current_autosignin_prompt();
  views::test::WidgetDestroyedWaiter bubble_observer(dialog->GetWidget());
  ui::Accelerator esc(ui::VKEY_ESCAPE, 0);
  EXPECT_CALL(*controller(), OnDialogClosed());
  EXPECT_TRUE(dialog->GetWidget()->client_view()->AcceleratorPressed(esc));
  bubble_observer.Wait();
  content::RunAllPendingInMessageLoop();
  base::RunLoop().RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(controller());
  EXPECT_FALSE(
      password_bubble_experiment::ShouldShowAutoSignInPromptFirstRunExperience(
          browser()->GetProfile()->GetPrefs()));
}

IN_PROC_BROWSER_TEST_P(PasswordDialogViewTest, PopupCredentialsLeakedPrompt) {
  CredentialLeakType leak_type = CredentialLeakFlags::kPasswordSaved |
                                 CredentialLeakFlags::kPasswordUsedOnOtherSites;
  controller()->OnCredentialLeak(password_manager::LeakedPasswordDetails(
      leak_type,
      CreatePasswordForm(GURL("https://example.com"), u"Eve", u"qwerty"),
      /*in_account_store=*/false));
  ASSERT_TRUE(controller()->current_credential_leak_widget());
  EXPECT_EQ(password_manager::ui::INACTIVE_STATE, controller()->GetState());
  views::Widget* dialog = controller()->current_credential_leak_widget();
  views::test::WidgetDestroyedWaiter bubble_observer(dialog);
  ui::Accelerator esc(ui::VKEY_ESCAPE, 0);
  EXPECT_TRUE(dialog->client_view()->AcceleratorPressed(esc));
  bubble_observer.Wait();
  EXPECT_FALSE(controller()->current_credential_leak_widget());
}

// Verifies that when another tab-modal UI blocks `CanShowModalUI()`, attempting
// to show a credential leak prompt cleans up its controller state rather than
// wedging `ManagePasswordsUIController::dialog_controller_`, allowing a
// subsequent leak prompt to appear once the modal lock is released.
IN_PROC_BROWSER_TEST_P(PasswordDialogViewTest,
                       PopupCredentialsLeakedPromptWhenModalUIBlocked) {
  CredentialLeakType leak_type = CredentialLeakFlags::kPasswordSaved |
                                 CredentialLeakFlags::kPasswordUsedOnOtherSites;
  std::unique_ptr<tabs::ScopedTabModalUI> modal_lock =
      browser()->GetActiveTabInterface()->ShowModalUI();
  ASSERT_FALSE(browser()->GetActiveTabInterface()->CanShowModalUI());

  // While modal UI is blocked, the prompt is suppressed without creating a
  // widget or recording a dismissal, and releases `dialog_controller_`.
  base::HistogramTester histogram_tester;
  controller()->OnCredentialLeak(password_manager::LeakedPasswordDetails(
      leak_type,
      CreatePasswordForm(GURL("https://example.com"), u"Eve", u"qwerty"),
      /*in_account_store=*/false));
  EXPECT_FALSE(controller()->current_credential_leak_widget());
  histogram_tester.ExpectTotalCount(
      "PasswordManager.LeakDetection.DialogDismissalReason", 0);

  // Releasing the modal lock allows a subsequent leak prompt on the same tab to
  // open and close normally.
  modal_lock.reset();
  ASSERT_TRUE(browser()->GetActiveTabInterface()->CanShowModalUI());

  controller()->OnCredentialLeak(password_manager::LeakedPasswordDetails(
      leak_type,
      CreatePasswordForm(GURL("https://example.com"), u"Eve", u"qwerty"),
      /*in_account_store=*/false));
  views::Widget* dialog = controller()->current_credential_leak_widget();
  ASSERT_TRUE(dialog);
  views::test::WidgetDestroyedWaiter bubble_observer(dialog);
  ui::Accelerator esc(ui::VKEY_ESCAPE, 0);
  EXPECT_TRUE(dialog->client_view()->AcceleratorPressed(esc));
  bubble_observer.Wait();
  EXPECT_FALSE(controller()->current_credential_leak_widget());
}

IN_PROC_BROWSER_TEST_P(PasswordDialogViewTest,
                       PopupAutoSigninPromptAfterBlockedZeroclick) {
  EXPECT_TRUE(
      password_bubble_experiment::ShouldShowAutoSignInPromptFirstRunExperience(
          browser()->GetProfile()->GetPrefs()));

  GURL origin("https://example.com");
  password_manager::PasswordForm form;
  form.url = origin;
  form.username_value = u"peter@pan.test";
  form.password_value = PasswordString(u"I can fly!");
  form.match_type = affiliations::MatchType::kExact;

  // Successful login alone will not prompt:
  client()->NotifySuccessfulLoginWithExistingPassword(WrapFormInManager(&form));
  ASSERT_FALSE(controller()->current_autosignin_prompt());

  // Blocked automatic sign-in will not prompt:
  std::unique_ptr<password_manager::PasswordForm> blocked_form(
      new password_manager::PasswordForm(form));
  client()->NotifyUserCouldBeAutoSignedIn(std::move(blocked_form));
  ASSERT_FALSE(controller()->current_autosignin_prompt());

  // Successful login with a distinct form after block will not prompt:
  blocked_form = std::make_unique<password_manager::PasswordForm>(form);
  client()->NotifyUserCouldBeAutoSignedIn(std::move(blocked_form));
  form.username_value = u"notpeter@pan.test";
  client()->NotifySuccessfulLoginWithExistingPassword(WrapFormInManager(&form));
  ASSERT_FALSE(controller()->current_autosignin_prompt());

  // Successful login with the same form after block will not prompt if auto
  // sign-in is off:
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kCredentialsEnableAutosignin, false);
  blocked_form = std::make_unique<password_manager::PasswordForm>(form);
  client()->NotifyUserCouldBeAutoSignedIn(std::move(blocked_form));
  client()->NotifySuccessfulLoginWithExistingPassword(WrapFormInManager(&form));
  ASSERT_FALSE(controller()->current_autosignin_prompt());
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kCredentialsEnableAutosignin, true);

  // Successful login with the same form after block will *prompt:
  blocked_form = std::make_unique<password_manager::PasswordForm>(form);
  client()->NotifyUserCouldBeAutoSignedIn(std::move(blocked_form));
  client()->NotifySuccessfulLoginWithExistingPassword(WrapFormInManager(&form));
  ASSERT_TRUE(controller()->current_autosignin_prompt());
}

// DialogBrowserTest methods for interactive dialog invocation.
void PasswordDialogViewTestBase::ShowUi(const std::string& name) {
  if (name == "AutoSigninFirstRun") {
    controller()->OnPromptEnableAutoSignin();
    return;
  }

  GURL origin("https://example.com");
  if (name == "CredentialLeak") {
    CredentialLeakType leak_type =
        CredentialLeakFlags::kPasswordSaved |
        CredentialLeakFlags::kPasswordUsedOnOtherSites;

    controller()->OnCredentialLeak(password_manager::LeakedPasswordDetails(
        leak_type, CreatePasswordForm(origin, u"Eve", u"qwerty"),
        /*in_account_store=*/false));
    return;
  }

  if (name == "ManyCredentials") {
    std::vector<std::unique_ptr<password_manager::PasswordForm>>
        local_credentials;
    for (int i = 0; i < 5; ++i) {
      password_manager::PasswordForm form;
      form.url = GURL("https://example.com");
      form.signon_realm = form.url.GetWithEmptyPath().spec();
      form.display_name = base::ASCIIToUTF16(base::StringPrintf("User %d", i));
      form.username_value =
          base::ASCIIToUTF16(base::StringPrintf("user%d@example.com", i));
      form.match_type = affiliations::MatchType::kExact;
      local_credentials.push_back(
          std::make_unique<password_manager::PasswordForm>(form));
    }
    SetupChooseCredentials(std::move(local_credentials),
                           url::Origin::Create(GURL("https://example.com")));
    return;
  }
  if (name == "FederatedCredentials") {
    std::vector<std::unique_ptr<password_manager::PasswordForm>>
        local_credentials;
    password_manager::PasswordForm form;
    form.url = GURL("https://example.com");
    form.signon_realm = form.url.GetWithEmptyPath().spec();
    form.display_name = u"Peter Pan";
    form.username_value = u"peter@pan.test";
    form.federation_origin =
        url::SchemeHostPort(GURL("https://google.com/federation"));
    form.match_type = affiliations::MatchType::kExact;
    local_credentials.push_back(
        std::make_unique<password_manager::PasswordForm>(form));

    form.display_name = u"Wendy Darling";
    form.username_value = u"wendy@pan.test";
    form.federation_origin =
        url::SchemeHostPort(GURL("https://example.com/federation"));
    local_credentials.push_back(
        std::make_unique<password_manager::PasswordForm>(form));

    SetupChooseCredentials(std::move(local_credentials),
                           url::Origin::Create(GURL("https://example.com")));
    return;
  }

  std::vector<std::unique_ptr<password_manager::PasswordForm>>
      local_credentials;
  password_manager::PasswordForm form;
  form.url = origin;
  form.display_name = u"Peter Pan";
  form.username_value = u"peter@pan.test";
  form.match_type = affiliations::MatchType::kExact;

  if (name == "PopupAutoSigninPrompt") {
    form.icon_url = GURL("broken url");
    local_credentials.push_back(
        std::make_unique<password_manager::PasswordForm>(form));
    form.icon_url = GURL("https://google.com/icon.png");
    form.display_name = u"Peter";
    form.federation_origin =
        url::SchemeHostPort(GURL("https://google.com/federation"));
    local_credentials.push_back(
        std::make_unique<password_manager::PasswordForm>(form));
    controller()->OnAutoSignin(std::move(local_credentials),
                               url::Origin::Create(origin));
    EXPECT_EQ(password_manager::ui::AUTO_SIGNIN_STATE,
              controller()->GetState());
  } else if (base::StartsWith(name, "PopupAccountChooserWith",
                              base::CompareCase::SENSITIVE)) {
    local_credentials.push_back(
        std::make_unique<password_manager::PasswordForm>(form));
    if (name == "PopupAccountChooserWithMultipleCredentialClickSignIn") {
      form.icon_url = GURL("https://google.com/icon.png");
      form.display_name = u"Tinkerbell";
      form.username_value = u"tinkerbell@pan.test";
      form.federation_origin =
          url::SchemeHostPort(GURL("https://google.com/neverland"));
      local_credentials.push_back(
          std::make_unique<password_manager::PasswordForm>(form));
      form.display_name = u"James Hook";
      form.username_value = u"james@pan.test";
      form.federation_origin =
          url::SchemeHostPort(GURL("https://google.com/jollyroger"));
      local_credentials.push_back(
          std::make_unique<password_manager::PasswordForm>(form));
      form.display_name = u"Wendy Darling";
      form.username_value = u"wendy@pan.test";
      form.federation_origin =
          url::SchemeHostPort(GURL("https://google.com/london"));
      local_credentials.push_back(
          std::make_unique<password_manager::PasswordForm>(form));
    }
    SetupChooseCredentials(std::move(local_credentials),
                           url::Origin::Create(origin));
  } else {
    ADD_FAILURE() << "Unknown dialog type";
    return;
  }
}

IN_PROC_BROWSER_TEST_P(PasswordDialogViewTest, InvokeUi_AutoSigninFirstRun) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(PasswordDialogViewTest, InvokeUi_CredentialLeak) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(PasswordDialogViewTest, InvokeUi_PopupAutoSigninPrompt) {
  if (IsParamFeatureEnabled()) {
    // With Unified UI, OnAutoSignin shows a toast instead of a bubble.
    GTEST_SKIP() << "Unified UI shows a toast instead of a bubble";
  }
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(
    PasswordDialogViewTest,
    InvokeUi_PopupAccountChooserWithSingleCredentialClickSignIn) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(
    PasswordDialogViewTest,
    InvokeUi_PopupAccountChooserWithMultipleCredentialClickSignIn) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(PasswordDialogViewTest, InvokeUi_ManyCredentials) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(PasswordDialogViewTest, InvokeUi_FederatedCredentials) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_P(PasswordDialogViewTest,
                       ActivationRefreshesInputProtection) {
  ShowUi("PopupAccountChooserWithMultipleCredentialClickSignIn");

  ASSERT_TRUE(controller()->current_account_chooser());
  views::DialogDelegate* dialog =
      IsParamFeatureEnabled()
          ? static_cast<views::DialogDelegate*>(
                static_cast<PasswordCombinedSelectorView*>(
                    controller()->current_account_chooser()))
          : static_cast<views::DialogDelegate*>(
                static_cast<AccountChooserDialogView*>(
                    controller()->current_account_chooser()));
  ASSERT_TRUE(dialog);
  ASSERT_TRUE(dialog->GetWidget());

  views::Button* target_button = nullptr;
  if (IsParamFeatureEnabled()) {
    target_button = dialog->GetOkButton();
  } else {
    std::vector<CredentialsItemView*> items =
        GetCredentialItems(dialog->GetWidget()->GetContentsView());
    ASSERT_EQ(items.size(), 4u);
    target_button = items[0];
  }
  ASSERT_TRUE(target_button);

  // Immediate clicks and key presses within the renewed protection interval are
  // ignored after either host-window or dialog-widget reactivation.
  EXPECT_CALL(*this, OnChooseCredential).Times(0);
  EXPECT_CALL(*controller(), OnDialogClosed()).Times(0);
  ASSERT_NO_FATAL_FAILURE(VerifyImmediateInputsBlockedAfterActivation(
      dialog, target_button, ActivationTarget::kHostWidget));
  ASSERT_NO_FATAL_FAILURE(VerifyImmediateInputsBlockedAfterActivation(
      dialog, target_button, ActivationTarget::kDialogWidget));
  // `OnChooseCredential` is declared on `PasswordDialogViewTestBase`, which is
  // a non-primary base of `PasswordDialogViewTest`.
  testing::Mock::VerifyAndClearExpectations(
      static_cast<PasswordDialogViewTestBase*>(this));
  testing::Mock::VerifyAndClearExpectations(controller());

  // A click after the protection interval elapses is accepted. With
  // `kCredentialManagementUnifiedUi`, credentials are sorted alphabetically so
  // `james@pan.test` is selected first instead of `peter@pan.test`.
  const std::u16string_view expected_username =
      IsParamFeatureEnabled() ? u"james@pan.test" : u"peter@pan.test";
  EXPECT_CALL(*this, OnChooseCredential(Pointee(
                         Field(&password_manager::PasswordForm::username_value,
                               Eq(expected_username)))));
  ClickButtonAfterProtectionIntervalAndWaitForClose(dialog, target_button);
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(PasswordDialogViewTest);

// Non-parameterized browser tests for `AutoSigninFirstRunDialogView`, which
// does not depend on `kCredentialManagementUnifiedUi`.
using AutoSigninFirstRunPasswordDialogViewTest = PasswordDialogViewTestBase;

IN_PROC_BROWSER_TEST_F(AutoSigninFirstRunPasswordDialogViewTest,
                       ActivationRefreshesAutoSigninInputProtection) {
  ASSERT_TRUE(
      password_bubble_experiment::ShouldShowAutoSignInPromptFirstRunExperience(
          browser()->GetProfile()->GetPrefs()));
  ShowUi("AutoSigninFirstRun");

  AutoSigninFirstRunDialogView* dialog =
      controller()->current_autosignin_prompt();
  ASSERT_TRUE(dialog);
  ASSERT_TRUE(dialog->GetWidget());

  // Immediate clicks and key presses within the renewed protection interval are
  // ignored after either host-window or dialog-widget reactivation.
  EXPECT_CALL(*controller(), OnDialogClosed()).Times(0);
  ASSERT_NO_FATAL_FAILURE(VerifyImmediateInputsBlockedAfterActivation(
      dialog, dialog->GetOkButton(), ActivationTarget::kHostWidget));
  ASSERT_NO_FATAL_FAILURE(VerifyImmediateInputsBlockedAfterActivation(
      dialog, dialog->GetOkButton(), ActivationTarget::kDialogWidget));
  testing::Mock::VerifyAndClearExpectations(controller());
  EXPECT_TRUE(
      password_bubble_experiment::ShouldShowAutoSignInPromptFirstRunExperience(
          browser()->GetProfile()->GetPrefs()));

  // A click after the protection interval elapses is accepted.
  EXPECT_CALL(*controller(), OnDialogClosed());
  ClickButtonAfterProtectionIntervalAndWaitForClose(dialog,
                                                    dialog->GetOkButton());
  EXPECT_FALSE(
      password_bubble_experiment::ShouldShowAutoSignInPromptFirstRunExperience(
          browser()->GetProfile()->GetPrefs()));
}

// Tests that specifically exercise `PasswordCombinedSelectorView` when
// `kCredentialManagementUnifiedUi` is enabled, avoiding no-op runs when the
// feature is disabled.
class CombinedSelectorPasswordDialogViewTest
    : public PasswordDialogViewTestBase {
 public:
  CombinedSelectorPasswordDialogViewTest() {
    feature_list_.InitAndEnableFeature(
        password_manager::features::kCredentialManagementUnifiedUi);
  }

  // PasswordDialogViewTestBase:
  void ShowUi(const std::string& name) override {
    if (name != "MultipleCredentials" && name != "SingleCredential") {
      ADD_FAILURE() << "Unknown combined selector dialog type: " << name;
      return;
    }

    GURL origin("https://example.com");
    std::vector<std::unique_ptr<password_manager::PasswordForm>>
        local_credentials;
    password_manager::PasswordForm form;
    form.url = origin;
    form.display_name = kFirstDisplayName;
    form.username_value = kFirstUsername;
    form.match_type = affiliations::MatchType::kExact;
    local_credentials.push_back(
        std::make_unique<password_manager::PasswordForm>(form));

    if (name == "MultipleCredentials") {
      form.username_value = kSecondUsername;
      local_credentials.push_back(
          std::make_unique<password_manager::PasswordForm>(form));
    }

    SetupChooseCredentials(std::move(local_credentials),
                           url::Origin::Create(origin));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(CombinedSelectorPasswordDialogViewTest,
                       ShowMultipleCredentials) {
  ShowUi("MultipleCredentials");

  PasswordCombinedSelectorView* view =
      static_cast<PasswordCombinedSelectorView*>(
          controller()->current_account_chooser());
  ASSERT_TRUE(view);

  EXPECT_CALL(*this, OnChooseCredential(Pointee(
                         Field(&password_manager::PasswordForm::username_value,
                               Eq(kFirstUsername)))));
  views::test::WidgetDestroyedWaiter waiter(view->GetWidget());
  view->Accept();
  waiter.Wait();
}

IN_PROC_BROWSER_TEST_F(CombinedSelectorPasswordDialogViewTest,
                       ChooseSecondCredential) {
  ShowUi("MultipleCredentials");

  PasswordCombinedSelectorView* view =
      static_cast<PasswordCombinedSelectorView*>(
          controller()->current_account_chooser());
  ASSERT_TRUE(view);

  std::vector<views::RadioButton*> radio_buttons =
      GetRadioButtons(view->GetWidget()->GetContentsView());
  ASSERT_EQ(2u, radio_buttons.size());

  // Click the second radio button.
  radio_buttons[1]->OnMousePressed(ui::MouseEvent(
      ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
      base::TimeTicks(), ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON));
  radio_buttons[1]->OnMouseReleased(ui::MouseEvent(
      ui::EventType::kMouseReleased, gfx::Point(), gfx::Point(),
      base::TimeTicks(), ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON));

  EXPECT_CALL(*this, OnChooseCredential(Pointee(
                         Field(&password_manager::PasswordForm::username_value,
                               Eq(kSecondUsername)))));
  views::test::WidgetDestroyedWaiter waiter(view->GetWidget());
  view->Accept();
  waiter.Wait();
}

IN_PROC_BROWSER_TEST_F(CombinedSelectorPasswordDialogViewTest,
                       ShowCombinedSelectorWithSingleCredential) {
  ShowUi("SingleCredential");

  PasswordCombinedSelectorView* view =
      static_cast<PasswordCombinedSelectorView*>(
          controller()->current_account_chooser());
  ASSERT_TRUE(view);

  // No radio buttons should be shown for a single credential.
  EXPECT_TRUE(GetRadioButtons(view->GetWidget()->GetContentsView()).empty());

  EXPECT_CALL(*this, OnChooseCredential(Pointee(
                         Field(&password_manager::PasswordForm::username_value,
                               Eq(kFirstUsername)))));
  views::test::WidgetDestroyedWaiter waiter(view->GetWidget());
  view->Accept();
  waiter.Wait();
}

IN_PROC_BROWSER_TEST_F(CombinedSelectorPasswordDialogViewTest,
                       CancelCombinedSelectorDialog) {
  ShowUi("MultipleCredentials");

  PasswordCombinedSelectorView* view =
      static_cast<PasswordCombinedSelectorView*>(
          controller()->current_account_chooser());
  ASSERT_TRUE(view);

  EXPECT_CALL(*this, OnChooseCredential(nullptr));
  views::test::WidgetDestroyedWaiter waiter(view->GetWidget());
  view->GetWidget()->Close();
  waiter.Wait();
}

IN_PROC_BROWSER_TEST_F(CombinedSelectorPasswordDialogViewTest,
                       InitialFocusMultipleCredentials) {
  ShowUi("MultipleCredentials");

  PasswordCombinedSelectorView* view =
      static_cast<PasswordCombinedSelectorView*>(
          controller()->current_account_chooser());
  ASSERT_TRUE(view);

  std::vector<views::RadioButton*> radio_buttons =
      GetRadioButtons(view->GetWidget()->GetContentsView());
  ASSERT_EQ(2u, radio_buttons.size());

  EXPECT_EQ(view->GetInitiallyFocusedView(), radio_buttons[0]);

  EXPECT_CALL(*this, OnChooseCredential(nullptr));
  EXPECT_CALL(*controller(), OnDialogClosed());
  views::test::WidgetDestroyedWaiter waiter(view->GetWidget());
  view->GetWidget()->Close();
  waiter.Wait();
}

IN_PROC_BROWSER_TEST_F(CombinedSelectorPasswordDialogViewTest,
                       InitialFocusSingleCredential) {
  ShowUi("SingleCredential");

  PasswordCombinedSelectorView* view =
      static_cast<PasswordCombinedSelectorView*>(
          controller()->current_account_chooser());
  ASSERT_TRUE(view);

  EXPECT_EQ(view->GetInitiallyFocusedView(), view->GetOkButton());

  EXPECT_CALL(*this, OnChooseCredential(nullptr));
  EXPECT_CALL(*controller(), OnDialogClosed());
  views::test::WidgetDestroyedWaiter waiter(view->GetWidget());
  view->GetWidget()->Close();
  waiter.Wait();
}

IN_PROC_BROWSER_TEST_F(CombinedSelectorPasswordDialogViewTest,
                       RadioButtonAccessibilityAttributes) {
  ShowUi("MultipleCredentials");

  PasswordCombinedSelectorView* view =
      static_cast<PasswordCombinedSelectorView*>(
          controller()->current_account_chooser());
  ASSERT_TRUE(view);

  views::View* list_view = view->GetWidget()->GetContentsView()->GetViewByID(
      PasswordCombinedSelectorView::kCredentialListId);
  ASSERT_TRUE(list_view);
  auto* scroll_view = static_cast<views::ScrollView*>(list_view->children()[0]);
  views::View* wrapper = scroll_view->contents();
  ASSERT_TRUE(wrapper);
  ui::AXNodeData wrapper_data;
  wrapper->GetViewAccessibility().GetAccessibleNodeData(&wrapper_data);
  EXPECT_EQ(wrapper_data.role, ax::mojom::Role::kRadioGroup);

  std::vector<views::RadioButton*> radio_buttons =
      GetRadioButtons(view->GetWidget()->GetContentsView());
  ASSERT_EQ(radio_buttons.size(), 2u);

  ui::AXNodeData node_data_0;
  radio_buttons[0]->GetViewAccessibility().GetAccessibleNodeData(&node_data_0);
  EXPECT_EQ(node_data_0.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet), 1);
  EXPECT_EQ(node_data_0.GetIntAttribute(ax::mojom::IntAttribute::kSetSize), 2);

  ui::AXNodeData node_data_1;
  radio_buttons[1]->GetViewAccessibility().GetAccessibleNodeData(&node_data_1);
  EXPECT_EQ(node_data_1.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet), 2);
  EXPECT_EQ(node_data_1.GetIntAttribute(ax::mojom::IntAttribute::kSetSize), 2);
}

// Non-parameterized browser tests for Remote Actor dialogs rendered with
// `PasswordCombinedSelectorView`, which do not depend on
// `kCredentialManagementUnifiedUi`.
class RemoteActorPasswordDialogViewTest : public PasswordDialogViewTestBase {
 public:
  // PasswordDialogViewTestBase:
  void TearDownOnMainThread() override {
    remote_actor_view_.reset();
    remote_actor_mock_controller_.reset();
    PasswordDialogViewTestBase::TearDownOnMainThread();
  }

  void ShowUi(const std::string& name) override {
    remote_actor_mock_controller_ = std::make_unique<
        testing::NiceMock<CredentialManagerDialogControllerMock>>();

    remote_actor_forms_.clear();
    remote_actor_forms_.push_back(
        MakeRemoteActorForm(u"peter@pan.test", u"I can fly!"));

    if (name == "RemoteActorMultiple") {
      remote_actor_forms_.push_back(
          MakeRemoteActorForm(u"notpeter@pan.test", u"I cannot fly!"));
    }

    if (name == "RemoteActorSearch") {
      SetupRemoteActorMockController(
          *remote_actor_mock_controller_, remote_actor_forms_, u"Google Search",
          GURL(), password_manager::RemoteActorType::kSearch);
    } else if (name == "RemoteActorSingle" || name == "RemoteActorMultiple") {
      SetupRemoteActorMockController(*remote_actor_mock_controller_,
                                     remote_actor_forms_);
    } else {
      ADD_FAILURE() << "Unknown remote actor dialog type: " << name;
      return;
    }

    remote_actor_view_ =
        ShowRemoteActorView(remote_actor_mock_controller_.get());
  }

 protected:
  static void SetupRemoteActorMockController(
      CredentialManagerDialogControllerMock& mock_controller,
      const std::vector<std::unique_ptr<password_manager::PasswordForm>>& forms,
      std::u16string actor_name = u"Gemini",
      GURL actor_icon_url = GURL(),
      password_manager::RemoteActorType actor_type =
          password_manager::RemoteActorType::kGemini) {
    EXPECT_CALL(mock_controller, GetDisplayType())
        .WillRepeatedly(Return(
            PasswordCombinedSelectorController::DisplayType::kRemoteActor));
    EXPECT_CALL(mock_controller, ShouldShowTopIllustration())
        .WillRepeatedly(Return(true));
    EXPECT_CALL(mock_controller, GetActorType())
        .WillRepeatedly(Return(actor_type));
    EXPECT_CALL(mock_controller, GetActorIconUrl())
        .WillRepeatedly(Return(actor_icon_url));
    EXPECT_CALL(mock_controller, OnCloseDialog());

    std::u16string expected_title =
        u"Allow " + actor_name + u" to sign in to terracottaand.co for you?";
    std::u16string link_text =
        u"Learn how " + actor_name + u" handles your data.";
    std::u16string expected_subtitle =
        actor_name + u" can use Google Password Manager to sign in for you. " +
        link_text;
    size_t link_start = expected_subtitle.find(link_text);
    gfx::Range link_range(link_start, link_start + link_text.length());

    EXPECT_CALL(mock_controller, GetTitle())
        .WillRepeatedly(Return(expected_title));
    EXPECT_CALL(mock_controller, GetSubtitle())
        .WillRepeatedly(Return(expected_subtitle));
    EXPECT_CALL(mock_controller, GetSubtitleLinkRange())
        .WillRepeatedly(Return(link_range));
    EXPECT_CALL(mock_controller, GetOkButtonLabel())
        .WillRepeatedly(Return(u"Allow this time"));
    EXPECT_CALL(mock_controller, GetLocalForms())
        .WillRepeatedly(ReturnRef(forms));
    EXPECT_CALL(mock_controller, GetOrigin())
        .WillRepeatedly(
            Return(url::Origin::Create(GURL("https://terracottaand.co"))));
  }

  static std::unique_ptr<password_manager::PasswordForm> MakeRemoteActorForm(
      const std::u16string& username,
      std::u16string password,
      const GURL& url = GURL("https://terracottaand.co"),
      affiliations::MatchType match_type = affiliations::MatchType::kExact) {
    auto form = std::make_unique<password_manager::PasswordForm>();
    form->url = url;
    form->username_value = username;
    form->password_value = PasswordString(std::move(password));
    form->match_type = match_type;
    return form;
  }

  std::unique_ptr<PasswordCombinedSelectorView> ShowRemoteActorView(
      CredentialManagerDialogControllerMock* mock_controller) {
    content::WebContents* web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    auto view = std::make_unique<PasswordCombinedSelectorView>(mock_controller,
                                                               web_contents);
    view->ShowAccountChooser();
    return view;
  }

  static void ExpectDefaultGeminiDialogChrome(
      PasswordCombinedSelectorView* view) {
    views::Widget* widget = view->GetWidget();
    ASSERT_TRUE(widget);
    EXPECT_EQ(widget->widget_delegate()->GetWindowTitle(),
              u"Allow Gemini to sign in to terracottaand.co for you?");
    views::StyledLabel* subtitle_label =
        GetStyledLabelByID(widget->GetContentsView(),
                           PasswordCombinedSelectorView::kSubtitleLabelId);
    ASSERT_TRUE(subtitle_label);
    EXPECT_EQ(subtitle_label->GetText(),
              u"Gemini can use Google Password Manager to sign in for you. "
              u"Learn how Gemini handles your data.");
    EXPECT_EQ(view->GetOkButton()->GetText(), u"Allow this time");

    views::BubbleFrameView* frame_view = view->GetBubbleFrameView();
    ASSERT_TRUE(frame_view);
    views::View* header_view = frame_view->GetHeaderViewForTesting();
    ASSERT_NE(header_view, nullptr);
    EXPECT_EQ(header_view->GetID(),
              PasswordCombinedSelectorView::kHeaderActorIconId);
  }

  static void ExpectRowLabels(views::View* row,
                              const std::u16string& expected_username,
                              const std::vector<std::u16string>& details) {
    views::Label* username_label =
        GetLabelByID(row, PasswordCombinedSelectorView::kRowUsernameLabelId);
    ASSERT_TRUE(username_label);
    EXPECT_EQ(username_label->GetText(), expected_username);

    std::vector<views::View*> detail_views =
        GetViewsByID(PasswordCombinedSelectorView::kRowDetailLabelId, row);
    ASSERT_EQ(detail_views.size(), details.size());
    for (size_t i = 0; i < details.size(); ++i) {
      EXPECT_EQ(static_cast<views::Label*>(detail_views[i])->GetText(),
                details[i]);
    }
  }

  static void CloseAndWait(views::Widget* widget) {
    views::test::WidgetDestroyedWaiter waiter(widget);
    widget->Close();
    waiter.Wait();
  }

 private:
  std::vector<std::unique_ptr<password_manager::PasswordForm>>
      remote_actor_forms_;
  std::unique_ptr<CredentialManagerDialogControllerMock>
      remote_actor_mock_controller_;
  std::unique_ptr<PasswordCombinedSelectorView> remote_actor_view_;
};

IN_PROC_BROWSER_TEST_F(RemoteActorPasswordDialogViewTest,
                       InvokeUi_RemoteActorSingle) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(RemoteActorPasswordDialogViewTest,
                       InvokeUi_RemoteActorMultiple) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(RemoteActorPasswordDialogViewTest,
                       InvokeUi_RemoteActorSearch) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(RemoteActorPasswordDialogViewTest,
                       PopupAccountChooserWithRemoteActorSingle) {
  CredentialManagerDialogControllerMock mock_controller;
  std::vector<std::unique_ptr<password_manager::PasswordForm>> forms;
  forms.push_back(MakeRemoteActorForm(u"peter@pan.test", u"I can fly!"));
  SetupRemoteActorMockController(mock_controller, forms);

  std::unique_ptr<PasswordCombinedSelectorView> view =
      ShowRemoteActorView(&mock_controller);
  views::Widget* widget = view->GetWidget();
  ASSERT_TRUE(widget);

  ExpectDefaultGeminiDialogChrome(view.get());

  // Verify row labels (raw username and 8 password dots).
  std::vector<views::View*> rows =
      GetViewsByID(PasswordCombinedSelectorView::kCredentialRowId,
                   widget->GetContentsView());
  ASSERT_EQ(rows.size(), 1u);
  ExpectRowLabels(rows[0], u"peter@pan.test", {u"••••••••"});

  CloseAndWait(widget);
}

IN_PROC_BROWSER_TEST_F(RemoteActorPasswordDialogViewTest,
                       PopupAccountChooserWithRemoteActorCustomIcon) {
  embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
      &PasswordDialogViewTestBase::HandleRequest, base::Unretained(this)));
  ASSERT_TRUE(embedded_test_server()->InitializeAndListen());

  CredentialManagerDialogControllerMock mock_controller;
  std::vector<std::unique_ptr<password_manager::PasswordForm>> forms;
  forms.push_back(MakeRemoteActorForm(u"peter@pan.test", u"I can fly!"));
  SetupRemoteActorMockController(mock_controller, forms, u"Google Search",
                                 embedded_test_server()->GetURL("/icon.png"),
                                 password_manager::RemoteActorType::kSearch);
  EXPECT_CALL(*this, OnIconRequestDone());

  std::unique_ptr<PasswordCombinedSelectorView> view =
      ShowRemoteActorView(&mock_controller);
  views::Widget* widget = view->GetWidget();
  ASSERT_TRUE(widget);

  views::BubbleFrameView* frame_view = view->GetBubbleFrameView();
  ASSERT_TRUE(frame_view);
  views::View* header_view = frame_view->GetHeaderViewForTesting();
  ASSERT_NE(header_view, nullptr);
  EXPECT_EQ(header_view->GetID(),
            PasswordCombinedSelectorView::kHeaderActorIconId);
  auto* actor_icon_view = static_cast<views::ImageView*>(header_view);

  // 1. Before the server accepts connections, the Password Manager icon slot
  // center pixel (x = 184 + 36/2 = 202, y = 90/2 = 45) is stamped with the
  // Password Manager vector icon, and the custom actor icon slot [228..264,
  // 27..63] is initialized with the default Search icon (non-empty and not the
  // fetched `SK_ColorBLUE` icon).
  const gfx::ImageSkia initial_image = actor_icon_view->GetImage();
  const SkColor initial_pm_color = initial_image.bitmap()->getColor(202, 45);
  EXPECT_NE(initial_pm_color, SK_ColorTRANSPARENT);
  EXPECT_NE(initial_pm_color, gfx::kPlaceholderColor);
  EXPECT_NE(initial_image.bitmap()->getColor(246, 45), SK_ColorBLUE);
  SkBitmap actor_slot;
  ASSERT_TRUE(initial_image.bitmap()->extractSubset(
      &actor_slot, SkIRect::MakeXYWH(228, 27, 36, 36)));
  EXPECT_FALSE(gfx::test::AreBitmapsEqual(
      actor_slot, gfx::test::CreateBitmap(36, SK_ColorTRANSPARENT)));

  // 2. Start accepting connections and verify the end-to-end network fetch,
  // PNG decode, UpdateAvatar(), and RemoteActorHeaderImageSource::Draw() stamp
  // the 24x24 SK_ColorBLUE icon into the slot while preserving the Password
  // Manager icon slot.
  embedded_test_server()->StartAcceptingConnections();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return actor_icon_view->GetImage().bitmap()->getColor(246, 45) ==
           SK_ColorBLUE;
  }));
  EXPECT_EQ(actor_icon_view->GetImage().bitmap()->getColor(202, 45),
            initial_pm_color);

  // 3. Verify non-square images are center-cropped to a square before scaling:
  // a 48x24 SK_ColorRED image with a centered 24x24 SK_ColorGREEN square must
  // crop out the red edges so both the left inner edge (235, 45) and center
  // (246, 45) of the 24x24 slot [234..258, 33..57] are SK_ColorGREEN.
  SkBitmap wide_bitmap;
  wide_bitmap.allocN32Pixels(48, 24);
  wide_bitmap.eraseColor(SK_ColorRED);
  wide_bitmap.erase(SK_ColorGREEN, SkIRect::MakeXYWH(12, 0, 24, 24));
  view->UpdateAvatar(gfx::ImageSkia::CreateFrom1xBitmap(wide_bitmap));
  EXPECT_EQ(actor_icon_view->GetImage().bitmap()->getColor(235, 45),
            SK_ColorGREEN);
  EXPECT_EQ(actor_icon_view->GetImage().bitmap()->getColor(246, 45),
            SK_ColorGREEN);

  // 4. Verify an empty ImageSkia is ignored by UpdateAvatar() and does not
  // overwrite the existing header icon.
  view->UpdateAvatar(gfx::ImageSkia());
  EXPECT_EQ(actor_icon_view->GetImage().bitmap()->getColor(246, 45),
            SK_ColorGREEN);

  CloseAndWait(widget);
}

IN_PROC_BROWSER_TEST_F(RemoteActorPasswordDialogViewTest,
                       PopupAccountChooserWithRemoteActorMultiple) {
  CredentialManagerDialogControllerMock mock_controller;
  std::vector<std::unique_ptr<password_manager::PasswordForm>> forms;
  forms.push_back(MakeRemoteActorForm(u"peter@pan.test", u"I can fly!"));
  forms.push_back(MakeRemoteActorForm(u"notpeter@pan.test", u"I cannot fly!"));
  SetupRemoteActorMockController(mock_controller, forms);

  std::unique_ptr<PasswordCombinedSelectorView> view =
      ShowRemoteActorView(&mock_controller);
  views::Widget* widget = view->GetWidget();
  ASSERT_TRUE(widget);

  ExpectDefaultGeminiDialogChrome(view.get());

  // Verify multiple rows radio button list is initialized.
  EXPECT_EQ(GetRadioButtons(widget->GetContentsView()).size(), 2u);

  std::vector<views::View*> rows =
      GetViewsByID(PasswordCombinedSelectorView::kCredentialRowId,
                   widget->GetContentsView());
  ASSERT_EQ(rows.size(), 2u);
  ExpectRowLabels(rows[0], u"peter@pan.test", {u"••••••••"});
  ExpectRowLabels(rows[1], u"notpeter@pan.test", {u"••••••••"});

  CloseAndWait(widget);
}

IN_PROC_BROWSER_TEST_F(RemoteActorPasswordDialogViewTest,
                       PopupAccountChooserWithRemoteActorNonExactMatch) {
  CredentialManagerDialogControllerMock mock_controller;
  std::vector<std::unique_ptr<password_manager::PasswordForm>> forms;
  forms.push_back(MakeRemoteActorForm(u"peter@pan.test", u"I can fly!",
                                      GURL("https://m.terracottaand.co"),
                                      affiliations::MatchType::kPSL));
  SetupRemoteActorMockController(mock_controller, forms);

  std::unique_ptr<PasswordCombinedSelectorView> view =
      ShowRemoteActorView(&mock_controller);
  views::Widget* widget = view->GetWidget();
  ASSERT_TRUE(widget);

  // Verify row labels (raw username, 8 password dots, and origin).
  std::vector<views::View*> rows =
      GetViewsByID(PasswordCombinedSelectorView::kCredentialRowId,
                   widget->GetContentsView());
  ASSERT_EQ(rows.size(), 1u);
  ExpectRowLabels(rows[0], u"peter@pan.test",
                  {u"••••••••", u"m.terracottaand.co"});

  CloseAndWait(widget);
}

}  // namespace
