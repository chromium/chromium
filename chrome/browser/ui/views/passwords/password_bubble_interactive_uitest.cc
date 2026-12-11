// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/containers/lru_cache.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/histogram_samples.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/with_feature_override.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/browser/password_manager/factories/profile_password_store_factory.h"
#include "chrome/browser/password_manager/password_manager_test_base.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/chrome_signin_pref_names.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/autofill/bubble_controller_base.h"
#include "chrome/browser/ui/autofill/bubble_manager.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/passwords/manage_passwords_test.h"
#include "chrome/browser/ui/passwords/manage_passwords_ui_controller.h"
#include "chrome/browser/ui/sync/sync_passphrase_dialog.h"
#include "chrome/browser/ui/tab_dialogs.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/controls/rich_hover_button.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/passwords/manage_passwords_details_view.h"
#include "chrome/browser/ui/views/passwords/manage_passwords_list_view.h"
#include "chrome/browser/ui/views/passwords/manage_passwords_view.h"
#include "chrome/browser/ui/views/passwords/manage_passwords_view_ids.h"
#include "chrome/browser/ui/views/passwords/password_auto_sign_in_view.h"
#include "chrome/browser/ui/views/passwords/password_bubble_view_base.h"
#include "chrome/browser/ui/views/passwords/password_save_update_view.h"
#include "chrome/browser/ui/views/passwords/shared_passwords_notification_view.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/affiliations/core/browser/match_type.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_data_test_api.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/password_manager/content/browser/content_password_manager_driver.h"
#include "components/password_manager/core/browser/fake_form_fetcher.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/form_saver_impl.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_form_manager.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_save_manager_impl.h"
#include "components/password_manager/core/browser/password_store/actionable_error.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/possible_username_data.h"
#include "components/password_manager/core/common/password_manager_features.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/password_manager/core/common/password_manager_ui.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync/test/test_sync_user_settings.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/focus_changed_observer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/actions/actions.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/ui_base_features.h"
#include "ui/events/base_event_utils.h"
#include "ui/gfx/geometry/size.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/editable_combobox/editable_combobox.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/styled_label.h"
#include "ui/views/controls/textarea/textarea.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/dialog_client_view.h"
#include "ui/views/window/dialog_delegate.h"

#if BUILDFLAG(IS_MAC)
#include "ui/base/test/scoped_fake_nswindow_fullscreen.h"
#endif

using base::Bucket;
using net::test_server::BasicHttpResponse;
using net::test_server::HttpRequest;
using net::test_server::HttpResponse;
using password_manager::PasswordForm;
using password_manager::PasswordString;
using testing::_;
using testing::Contains;
using testing::Each;
using testing::ElementsAre;
using testing::Eq;
using testing::Field;
using testing::Not;

namespace {

const char kDisplayDispositionMetric[] = "PasswordBubble.DisplayDisposition";

bool IsBubbleShowing() {
  return PasswordBubbleViewBase::manage_password_bubble() &&
         !PasswordBubbleViewBase::manage_password_bubble()
              ->GetWidget()
              ->IsClosed();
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

views::EditableCombobox* GetUsernameDropdown(
    const PasswordBubbleViewBase* bubble) {
  const PasswordSaveUpdateView* save_bubble =
      static_cast<const PasswordSaveUpdateView*>(bubble);
  return save_bubble->username_dropdown_for_testing();
}

void ClickOnView(views::View* view) {
  CHECK(view);
  ui::MouseEvent pressed(ui::EventType::kMousePressed, gfx::Point(),
                         gfx::Point(), ui::EventTimeForNow(),
                         ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  view->OnMousePressed(pressed);
  ui::MouseEvent released_event =
      ui::MouseEvent(ui::EventType::kMouseReleased, gfx::Point(), gfx::Point(),
                     ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                     ui::EF_LEFT_MOUSE_BUTTON);
  view->OnMouseReleased(released_event);
}

PasswordForm CreateSharedCredentials(
    const GURL& url,
    const std::u16string& username = u"username",
    const std::u16string& sender_name = u"Elisa Becket") {
  PasswordForm shared_credentials;
  shared_credentials.signon_realm = url.GetWithEmptyPath().spec();
  shared_credentials.url = url;
  shared_credentials.username_value = username;
  shared_credentials.password_value = PasswordString(u"12345");
  shared_credentials.match_type = affiliations::MatchType::kExact;
  shared_credentials.type = PasswordForm::Type::kReceivedViaSharing;
  shared_credentials.sender_name = sender_name;
  return shared_credentials;
}

// UI variations of the password save/update bubble to test.
enum PasswordBubbleTestFeature : uint32_t {
  // Standard 2-button dialog (Save/Update and Cancel).
  kNone = 0,
  // 3-button dialog variant featuring an explicit "Never" button.
  kThreeButtonSaveDialog = 1,
  // Split-button variant replacing Cancel with a dropdown menu offering
  // "Never".
  kDropdownMenuExperiment = 2,
};

std::string_view GetPasswordBubbleTestFeatureName(
    PasswordBubbleTestFeature feature) {
  switch (feature) {
    case kNone:
      return "Default";
    case kThreeButtonSaveDialog:
      return "ThreeButtonSaveDialog";
    case kDropdownMenuExperiment:
      return "DropdownMenuExperiment";
  }
}

std::string GetPasswordBubbleSaveUiInteractiveUiTestName(
    const testing::TestParamInfo<PasswordBubbleTestFeature>& info) {
  return std::string(GetPasswordBubbleTestFeatureName(info.param));
}

}  // namespace

namespace metrics_util = password_manager::metrics_util;

// Base fixture for interactive UI tests involving password management bubbles.
// It provides shared utility methods and common feature flag initialization
// (e.g., faking the Glic Actor environment) to prevent code duplication across
// specialized test fixtures (such as PasswordBubbleInteractiveUiTest and
// PasswordBubbleSaveUiInteractiveUiTest).
class PasswordBubbleInteractiveUiTestBase : public ManagePasswordsTest {
 public:
  PasswordBubbleInteractiveUiTestBase() = default;
  ~PasswordBubbleInteractiveUiTestBase() override = default;

  void AddActorTask() {
    auto* actor_keyed_service = static_cast<actor::ActorKeyedServiceFake*>(
        actor::ActorKeyedServiceFactory::GetActorKeyedService(
            browser()->GetProfile()));
    actor::TaskId task_id = actor_keyed_service->CreateTaskForTesting();
    actor::ActorTask* task = actor_keyed_service->GetTask(task_id);
    base::RunLoop loop;
    task->AddActorSurface(
        actor::ActorSurfaceHandle::From(
            browser()->GetTabStripModel()->GetActiveTab()->GetHandle()),
        /*stop_task_on_detach=*/true,
        base::BindLambdaForTesting(
            [&](actor::mojom::ActionResultPtr result) { loop.Quit(); }));
    loop.Run();
  }

 protected:
  void InitializeFeatures(
      std::vector<base::test::FeatureRefAndParams> enabled_features = {},
      std::vector<base::test::FeatureRef> disabled_features = {}) {
    enabled_features.push_back({features::kGlicActor, {}});
    enabled_features.push_back(
        {features::kGlicActorPolicyControlExemption, {}});
    disabled_features.push_back(features::kNonBlockingOsClipboardReads);

    scoped_feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                       disabled_features);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Interactive UI test fixture for general password management bubbles (e.g.,
// pending save, auto-signin, and manage).
class PasswordBubbleInteractiveUiTest
    : public PasswordBubbleInteractiveUiTestBase {
 public:
  PasswordBubbleInteractiveUiTest() { InitializeFeatures(); }

  PasswordBubbleInteractiveUiTest(const PasswordBubbleInteractiveUiTest&) =
      delete;
  PasswordBubbleInteractiveUiTest& operator=(
      const PasswordBubbleInteractiveUiTest&) = delete;

  ~PasswordBubbleInteractiveUiTest() override = default;
};

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest, BasicOpenAndClose) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  EXPECT_FALSE(IsBubbleShowing());
  SetupPendingPassword();
  EXPECT_TRUE(IsBubbleShowing());
  const PasswordBubbleViewBase* bubble =
      PasswordBubbleViewBase::manage_password_bubble();
  EXPECT_FALSE(bubble->GetFocusManager()->GetFocusedView());
  PasswordBubbleViewBase::CloseCurrentBubble();
  EXPECT_FALSE(IsBubbleShowing());
  // Drain message pump to ensure the bubble view is cleared so that it can be
  // created again (it is checked on Mac to prevent re-opening the bubble when
  // clicking the location bar button repeatedly).
  content::RunAllPendingInMessageLoop();

  // And, just for grins, ensure that we can re-open the bubble.
  TabDialogs::FromWebContents(
      browser()->GetTabStripModel()->GetActiveWebContents())
      ->ShowManagePasswordsBubble(true /* user_action */);
  EXPECT_TRUE(IsBubbleShowing());
  bubble = PasswordBubbleViewBase::manage_password_bubble();
  // A pending password with empty username should initially focus on the
  // username field.
  EXPECT_TRUE(GetUsernameDropdown(bubble)->Contains(
      bubble->GetFocusManager()->GetFocusedView()));
  PasswordBubbleViewBase::CloseCurrentBubble();
  EXPECT_FALSE(IsBubbleShowing());
}

// Regression test for crbug.com/581964653.
IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       SynchronousBubbleReplacementBeforeAsyncWidgetClose) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  SetupPendingPassword();
  PasswordBubbleViewBase* first_bubble =
      PasswordBubbleViewBase::manage_password_bubble();
  ASSERT_NE(first_bubble, nullptr);
  views::test::WidgetDestroyedWaiter first_bubble_destroyed(
      first_bubble->GetWidget());

  // Closing the current bubble must clear the global pointer synchronously
  // before async widget teardown runs.
  PasswordBubbleViewBase::CloseCurrentBubble();
  EXPECT_EQ(PasswordBubbleViewBase::manage_password_bubble(), nullptr);

  // Opening a second (dismissable) bubble before `first_bubble` finishes
  // closing must succeed, and `first_bubble`'s async destruction must not clear
  // the action item's bubble-showing state for the replacement bubble.
  ExecuteManagePasswordsCommand();
  PasswordBubbleViewBase* second_bubble =
      PasswordBubbleViewBase::manage_password_bubble();
  ASSERT_NE(second_bubble, nullptr);
  EXPECT_NE(second_bubble, first_bubble);

  actions::ActionItem* passwords_action_item =
      actions::ActionManager::Get().FindAction(
          kActionShowPasswordsBubbleOrPage,
          BrowserActions::From(browser())->root_action_item());
  ASSERT_NE(passwords_action_item, nullptr);
  EXPECT_TRUE(passwords_action_item->GetIsShowingBubble());

  first_bubble_destroyed.Wait();
  EXPECT_EQ(PasswordBubbleViewBase::manage_password_bubble(), second_bubble);
  EXPECT_TRUE(passwords_action_item->GetIsShowingBubble());

  // Directly replacing an open bubble via `ShowManagePasswordsBubble()` must
  // also close and clear `second_bubble` synchronously without hitting CHECKs.
  views::test::WidgetDestroyedWaiter second_bubble_destroyed(
      second_bubble->GetWidget());
  TabDialogs::FromWebContents(
      browser()->GetTabStripModel()->GetActiveWebContents())
      ->ShowManagePasswordsBubble(/*user_action=*/false);
  EXPECT_NE(PasswordBubbleViewBase::manage_password_bubble(), nullptr);
  EXPECT_NE(PasswordBubbleViewBase::manage_password_bubble(), second_bubble);
  second_bubble_destroyed.Wait();
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       ActorActiveSupressesPendingPasswordPopup) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  AddActorTask();
  SetupPendingPassword();
  EXPECT_FALSE(IsBubbleShowing());
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       ActorActiveSupressesAutoSignin) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  test_form()->url = GURL("https://example.com");
  test_form()->display_name = u"Peter";
  test_form()->username_value = u"pet12@gmail.com";
  test_form()->icon_url = embedded_test_server()->GetURL("/icon.png");
  std::vector<std::unique_ptr<password_manager::PasswordForm>>
      local_credentials;
  local_credentials.push_back(
      std::make_unique<password_manager::PasswordForm>(*test_form()));

  AddActorTask();
  SetupAutoSignin(std::move(local_credentials));

  EXPECT_FALSE(IsBubbleShowing());
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       ActorActiveSupressesAutomaticPasswordSave) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  AddActorTask();
  SetupAutomaticPassword();

  EXPECT_FALSE(IsBubbleShowing());
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       CredentialLeak_ActorOperating_NoDialog) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  AddActorTask();
  auto origin = GURL("https://example.com");
  PasswordForm form;
  form.url = origin;
  form.signon_realm = origin.GetWithEmptyPath().spec();
  form.username_value = u"Eve";
  form.password_value = PasswordString(u"password");
  GetController()->OnCredentialLeak(password_manager::LeakedPasswordDetails(
      password_manager::CredentialLeakFlags::kPasswordSaved, std::move(form),
      /*in_account_store=*/false));

  // Dialog controller is only present when there is a dialog shown.
  EXPECT_FALSE(GetController()->dialog_controller());
}

IN_PROC_BROWSER_TEST_F(
    PasswordBubbleInteractiveUiTest,
    BiometricAuthenticationForFilling_ActorOperating_NoBubble) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  AddActorTask();
  GetController()->OnBiometricAuthenticationForFilling(
      browser()->GetProfile()->GetPrefs());

  EXPECT_FALSE(IsBubbleShowing());
}

IN_PROC_BROWSER_TEST_F(
    PasswordBubbleInteractiveUiTest,
    BiometricActivationConfirmation_ActorOperating_NoBubble) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  SetupPendingPassword();

  AddActorTask();
  GetController()->ShowBiometricActivationConfirmation();

  EXPECT_FALSE(IsBubbleShowing());
}

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(
    PasswordBubbleInteractiveUiTest,
    BiometricAuthenticationForFillingPromo_ActorOperating_NoBubble) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  // Set up preferences to allow the promo to be shown.
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kHasUserInteractedWithBiometricAuthPromo, false);
  browser()->GetProfile()->GetPrefs()->SetInteger(
      password_manager::prefs::kBiometricAuthBeforeFillingPromoShownCounter, 0);
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kBiometricAuthenticationBeforeFilling, false);

  AddActorTask();
  GetController()->OnBiometricAuthenticationForFilling(
      browser()->GetProfile()->GetPrefs());

  EXPECT_FALSE(IsBubbleShowing());
}
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)

// Same as 'BasicOpenAndClose', but use the command rather than the static
// method directly.
IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest, CommandControlsBubble) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  // The command only works if the icon is visible, so get into management mode.
  SetupManagingPasswords();
  EXPECT_FALSE(IsBubbleShowing());
  ExecuteManagePasswordsCommand();
  EXPECT_TRUE(IsBubbleShowing());

  PasswordBubbleViewBase::CloseCurrentBubble();
  EXPECT_FALSE(IsBubbleShowing());
  // Drain message pump to ensure the bubble view is cleared so that it can be
  // created again (it is checked on Mac to prevent re-opening the bubble when
  // clicking the location bar button repeatedly).
  content::RunAllPendingInMessageLoop();

  // And, just for grins, ensure that we can re-open the bubble.
  ExecuteManagePasswordsCommand();
  EXPECT_TRUE(IsBubbleShowing());
  PasswordBubbleViewBase::CloseCurrentBubble();
  EXPECT_FALSE(IsBubbleShowing());
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       CommandExecutionInManagingState) {
  SetupManagingPasswords();
  EXPECT_FALSE(IsBubbleShowing());
  ExecuteManagePasswordsCommand();
  EXPECT_TRUE(IsBubbleShowing());

  std::unique_ptr<base::HistogramSamples> samples(
      GetSamples(kDisplayDispositionMetric));
  EXPECT_EQ(0,
            samples->GetCount(metrics_util::AUTOMATIC_WITH_PASSWORD_PENDING));
  EXPECT_EQ(0, samples->GetCount(metrics_util::MANUAL_WITH_PASSWORD_PENDING));
  EXPECT_EQ(1, samples->GetCount(metrics_util::MANUAL_MANAGE_PASSWORDS));
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       CommandExecutionInAutomaticState) {
  // Open with pending password: automagical!
  SetupPendingPassword();
  EXPECT_TRUE(IsBubbleShowing());

  // Bubble should not be focused by default.
  EXPECT_FALSE(PasswordBubbleViewBase::manage_password_bubble()
                   ->GetFocusManager()
                   ->GetFocusedView());
  // Bubble can be active if user clicks it.
  EXPECT_TRUE(PasswordBubbleViewBase::manage_password_bubble()->CanActivate());

  std::unique_ptr<base::HistogramSamples> samples(
      GetSamples(kDisplayDispositionMetric));
  EXPECT_EQ(1,
            samples->GetCount(metrics_util::AUTOMATIC_WITH_PASSWORD_PENDING));
  EXPECT_EQ(0, samples->GetCount(metrics_util::MANUAL_WITH_PASSWORD_PENDING));
  EXPECT_EQ(0, samples->GetCount(metrics_util::MANUAL_MANAGE_PASSWORDS));
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       CommandExecutionInPendingState) {
  // Open once with pending password: automagical!
  SetupPendingPassword();
  EXPECT_TRUE(IsBubbleShowing());
  PasswordBubbleViewBase::CloseCurrentBubble();
  // Drain message pump to ensure the bubble view is cleared so that it can be
  // created again (it is checked on Mac to prevent re-opening the bubble when
  // clicking the location bar button repeatedly).
  content::RunAllPendingInMessageLoop();

  // This opening should be measured as manual.
  ExecuteManagePasswordsCommand();
  EXPECT_TRUE(IsBubbleShowing());

  std::unique_ptr<base::HistogramSamples> samples(
      GetSamples(kDisplayDispositionMetric));
  EXPECT_EQ(1,
            samples->GetCount(metrics_util::AUTOMATIC_WITH_PASSWORD_PENDING));
  EXPECT_EQ(1, samples->GetCount(metrics_util::MANUAL_WITH_PASSWORD_PENDING));
  EXPECT_EQ(0, samples->GetCount(metrics_util::MANUAL_MANAGE_PASSWORDS));
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       CommandExecutionInAutomaticSaveState) {
  SetupAutomaticPassword();
  EXPECT_TRUE(IsBubbleShowing());
  PasswordBubbleViewBase::CloseCurrentBubble();
  content::RunAllPendingInMessageLoop();
  ExecuteManagePasswordsCommand();
  EXPECT_TRUE(IsBubbleShowing());

  std::unique_ptr<base::HistogramSamples> samples(
      GetSamples(kDisplayDispositionMetric));
  EXPECT_EQ(2, samples->GetCount(metrics_util::AUTOMATIC_ADD_USERNAME_BUBBLE));
  EXPECT_EQ(0, samples->GetCount(metrics_util::MANUAL_WITH_PASSWORD_PENDING));
  EXPECT_EQ(0, samples->GetCount(metrics_util::MANUAL_MANAGE_PASSWORDS));
  EXPECT_EQ(0, samples->GetCount(
                   metrics_util::AUTOMATIC_GENERATED_PASSWORD_CONFIRMATION));
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest, DontCloseOnClick) {
  SetupPendingPassword();
  RunTestSequence(
      Do([this]() { SetupPendingPassword(); }),
      WaitForShow(PasswordSaveUpdateView::kPasswordBubbleElementId),
      Check([]() {
        return PasswordBubbleViewBase::manage_password_bubble()
                   ->GetFocusManager()
                   ->GetFocusedView() == nullptr;
      }),
      // Click somewhere outside the dialog. Use the menu button arbitrarily,
      // as something that's safely outside the bounds of the dialog. Note that
      // clicking the center of the content window (as was previously done) may
      // actually hit the password dialog in some cases.
      PressButton(kToolbarAppMenuButtonElementId),
      EnsurePresent(PasswordSaveUpdateView::kPasswordBubbleElementId));
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       DontCloseOnEscWithoutFocus) {
  SetupPendingPassword();
  EXPECT_TRUE(IsBubbleShowing());
  ASSERT_TRUE(ui_test_utils::SendKeyPressSync(browser(), ui::VKEY_ESCAPE, false,
                                              false, false, false));
  EXPECT_TRUE(IsBubbleShowing());
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest, DontCloseOnKey) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::FocusChangedObserver focus_observer(web_contents);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      GURL("data:text/html;charset=utf-8,<input type=\"text\" autofocus>")));
  focus_observer.Wait();
  SetupPendingPassword();
  EXPECT_TRUE(IsBubbleShowing());
  EXPECT_FALSE(PasswordBubbleViewBase::manage_password_bubble()
                   ->GetFocusManager()
                   ->GetFocusedView());
  EXPECT_TRUE(ui_test_utils::IsViewFocused(browser(), VIEW_ID_TAB_CONTAINER));
  EXPECT_TRUE(web_contents->IsFocusedElementEditable());
  ASSERT_TRUE(ui_test_utils::SendKeyPressSync(browser(), ui::VKEY_K, false,
                                              false, false, false));
  EXPECT_TRUE(IsBubbleShowing());
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest, DontCloseOnNavigation) {
  SetupPendingPassword();
  EXPECT_TRUE(IsBubbleShowing());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("data:text/html;charset=utf-8,<body>Welcome!</body>")));
  EXPECT_TRUE(IsBubbleShowing());
}

// crbug.com/40175841.
// Test that the automatic save bubble ignores the browser activation and
// deactivation events.
IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       DontCloseOnDeactivation) {
  SetupPendingPassword();
  EXPECT_TRUE(IsBubbleShowing());

  browser()->GetWindow()->Deactivate();
  EXPECT_TRUE(IsBubbleShowing());

  browser()->GetWindow()->Activate();
  EXPECT_TRUE(IsBubbleShowing());
}

// crbug.com/40175841.
// Test that the automatic save bubble ignores the focus lost event.
IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest, DontCloseOnLostFocus) {
  SetupPendingPassword();
  EXPECT_TRUE(IsBubbleShowing());
  // Focus the "OK" button. PasswordSaveUpdateView uses a specific test getter
  // because the dropdown experiment moves the buttons into a custom view row,
  // bypassing the standard dialog button layout.
  PasswordBubbleViewBase* bubble =
      PasswordBubbleViewBase::manage_password_bubble();
  if (base::FeatureList::IsEnabled(
          features::kPasswordSaveUpdateDropdownMenuExperiment)) {
    auto* save_update_view = views::AsViewClass<PasswordSaveUpdateView>(bubble);
    ASSERT_TRUE(save_update_view);
    save_update_view->GetOkButtonForTesting()->RequestFocus();
  } else {
    bubble->GetOkButton()->RequestFocus();
  }

  browser()->GetWindow()->Deactivate();
  EXPECT_TRUE(IsBubbleShowing());
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       TwoTabsWithBubbleSwitch) {
  RunTestSequence(
      // 1. Show bubble on tab 0.
      Do([this]() { SetupPendingPassword(); }),
      WaitForShow(PasswordSaveUpdateView::kPasswordBubbleElementId),
      // 2. Add and switch to tab 1.
      Do([this]() {
        ASSERT_TRUE(AddTabAtIndex(1,
                                  embedded_test_server()->GetURL("/empty.html"),
                                  ui::PAGE_TRANSITION_TYPED));
        browser()->GetTabStripModel()->ActivateTabAt(
            1, TabStripUserGestureDetails(
                   TabStripUserGestureDetails::GestureType::kOther));
#if BUILDFLAG(IS_MAC)
        // On Mac, tab switches in swarming test environments do not reliably
        // call WasHidden() via OS window visibility signals. Explicitly notify
        // the tab (crbug.com/542160939).
        browser()->GetTabStripModel()->GetWebContentsAt(0)->WasHidden();
#endif
      }),
      // 3. Wait for the bubble to hide due to the tab switch.
      WaitForHide(PasswordSaveUpdateView::kPasswordBubbleElementId),
      Check([this]() {
        return browser()->GetTabStripModel()->active_index() == 1;
      }),
      // 4. Show bubble on tab 1.
      Do([this]() { SetupPendingPassword(); }),
      WaitForShow(PasswordSaveUpdateView::kPasswordBubbleElementId),
      // 5. Switch back to tab 0.
      Do([this]() {
        browser()->GetTabStripModel()->ActivateTabAt(
            0, TabStripUserGestureDetails(
                   TabStripUserGestureDetails::GestureType::kOther));
#if BUILDFLAG(IS_MAC)
        browser()->GetTabStripModel()->GetWebContentsAt(1)->WasHidden();
#endif
      }),
      // 6. Wait for the bubble to hide again.
      WaitForHide(PasswordSaveUpdateView::kPasswordBubbleElementId));
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       TwoTabsWithBubbleClose) {
  // Set up the second tab and bring the bubble there.
  ASSERT_TRUE(AddTabAtIndex(1, embedded_test_server()->GetURL("/empty.html"),
                            ui::PAGE_TRANSITION_TYPED));
  TabStripModel* tab_model = browser()->GetTabStripModel();
  tab_model->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_FALSE(IsBubbleShowing());
  EXPECT_EQ(1, tab_model->active_index());
  SetupPendingPassword();
  EXPECT_TRUE(IsBubbleShowing());
  // Back to the first tab. Set up the bubble.
  tab_model->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  // Drain message pump to ensure the bubble view is cleared so that it can be
  // created again (it is checked on Mac to prevent re-opening the bubble when
  // clicking the location bar button repeatedly).
  content::RunAllPendingInMessageLoop();
  SetupPendingPassword();
  ASSERT_TRUE(IsBubbleShowing());

  // Queue an event to interact with the bubble (bubble should stay open for
  // now). Ideally this would use ui_controls::SendKeyPress(..), but picking
  // the event that would activate a button is tricky. It's also hard to send
  // events directly to the button, since that's buried in private classes.
  // Instead, simulate the action in
  // PasswordBubbleViewBase::PendingView:: ButtonPressed(), and
  // simulate the OS event queue by posting a task.
  auto press_button = [](PasswordBubbleViewBase* bubble, bool* ran) {
    bubble->Cancel();
    *ran = true;
  };

  PasswordBubbleViewBase* bubble =
      PasswordBubbleViewBase::manage_password_bubble();
  bool ran_event_task = false;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(press_button, bubble, &ran_event_task));
  EXPECT_TRUE(IsBubbleShowing());

  // Close the tab.
  int previous_tab_count = tab_model->count();
  tab_model->CloseWebContentsAt(0, 0);
  ASSERT_EQ(previous_tab_count - 1, tab_model->count());
  EXPECT_FALSE(IsBubbleShowing());

  // The bubble is not destroyed. However, the WebContents _is_ destroyed.
  // Emptying the runloop will process the queued event, and should not cause a
  // trying to access objects owned by the WebContents.
  EXPECT_TRUE(bubble->GetWidget()->IsClosed());
  EXPECT_FALSE(ran_event_task);
  content::RunAllPendingInMessageLoop();
  EXPECT_TRUE(ran_event_task);
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       CredentialLeak_OpensDialog) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  SetupPendingPassword();

  auto origin = GURL("https://example.com");
  PasswordForm form;
  form.url = origin;
  form.signon_realm = origin.GetWithEmptyPath().spec();
  form.username_value = u"Eve";
  form.password_value = PasswordString(u"password");
  GetController()->OnCredentialLeak(password_manager::LeakedPasswordDetails(
      password_manager::CredentialLeakFlags::kPasswordSaved, std::move(form),
      /*in_account_store=*/false));

  // Dialog controller is present when there is a dialog shown.
  EXPECT_TRUE(GetController()->dialog_controller());
}

// Test that triggering the leak detection dialog successfully hides a showing
// bubble.
IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest, LeakPromptHidesBubble) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  SetupPendingPassword();
  ASSERT_NE(PasswordBubbleViewBase::manage_password_bubble(), nullptr);
  views::Widget* password_bubble =
      PasswordBubbleViewBase::manage_password_bubble()->GetWidget();
  ASSERT_NE(password_bubble, nullptr);
  views::test::WidgetVisibleWaiter(password_bubble).Wait();

  auto origin = GURL("https://example.com");
  PasswordForm form;
  form.url = origin;
  form.signon_realm = origin.GetWithEmptyPath().spec();
  form.username_value = u"Eve";
  form.password_value = PasswordString(u"password");
  GetController()->OnCredentialLeak(password_manager::LeakedPasswordDetails(
      password_manager::CredentialLeakFlags::kPasswordSaved, std::move(form),
      /*in_account_store=*/false));
  views::test::WidgetDestroyedWaiter(password_bubble).Wait();
}

// This is a regression test for crbug.com/40228526
// TODO(crbug.com/532881268): Flaky on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_SaveUiDismissalReason DISABLED_SaveUiDismissalReason
#else
#define MAYBE_SaveUiDismissalReason SaveUiDismissalReason
#endif
IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       MAYBE_SaveUiDismissalReason) {
  base::HistogramTester histogram_tester;

  RunTestSequence(
      Do([this]() { SetupPendingPassword(); }),
      WaitForShow(PasswordSaveUpdateView::kPasswordBubbleElementId), Do([]() {
        PasswordBubbleViewBase::manage_password_bubble()->AcceptDialog();
      }),
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
      Do([]() { content::RunAllPendingInMessageLoop(); }),
      Check([]() { return IsBubbleShowing(); }),
      Do([]() { PasswordBubbleViewBase::CloseCurrentBubble(); }),
#endif
      WaitForHide(PasswordSaveUpdateView::kPasswordBubbleElementId));

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.SaveUIDismissalReason",
      password_manager::metrics_util::CLICKED_ACCEPT, 1);
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       DismissBubbleBeforeSignInPromoDoesNotIncrementPref) {
  signin::IdentityTestEnvironment identity_test_env;

  AccountInfo info = identity_test_env.MakeAccountAvailable(
      "test@email.com", {.set_cookie = true});
  SetupPendingPassword();
  ASSERT_TRUE(IsBubbleShowing());
  PasswordBubbleViewBase::manage_password_bubble()->Cancel();

  EXPECT_EQ(0, browser()->GetProfile()->GetPrefs()->GetInteger(
                   prefs::kAutofillSignInPromoDismissCountPerProfile));
  EXPECT_EQ(0, SigninPrefs(*browser()->GetProfile()->GetPrefs())
                   .GetAutofillSigninPromoDismissCount(info.GetGaiaId()));
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       ClosesBubbleOnNavigationToFullPasswordManager) {
  base::HistogramTester histogram_tester;

  SetupManagingPasswords();
  EXPECT_FALSE(IsBubbleShowing());
  ExecuteManagePasswordsCommand();
  ASSERT_TRUE(IsBubbleShowing());

  // RunScheduledLayout() is needed due to widget auto-resize.
  views::test::RunScheduledLayout(
      PasswordBubbleViewBase::manage_password_bubble()->GetWidget());

  ClickOnView(PasswordBubbleViewBase::manage_password_bubble()->GetViewByID(
      static_cast<int>(
          password_manager::ManagePasswordsViewIDs::kManagePasswordsButton)));
  EXPECT_FALSE(IsBubbleShowing());

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordManagementBubble.UserAction",
      password_manager::metrics_util::PasswordManagementBubbleInteractions::
          kManagePasswordsButtonClicked,
      1);
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       ClosesBubbleOnClickingGooglePasswordManagerLink) {
  base::HistogramTester histogram_tester;

  SetupManagingPasswords();
  EXPECT_FALSE(IsBubbleShowing());
  ExecuteManagePasswordsCommand();
  ASSERT_TRUE(IsBubbleShowing());
  // Navigate to the details view, and click on the Edit Note button to display
  // the footer.
  auto* bubble = PasswordBubbleViewBase::manage_password_bubble();
  static_cast<ManagePasswordsView*>(bubble)->DisplayDetailsOfPasswordForTesting(
      *test_form());

  // RunScheduledLayout() is needed due to widget auto-resize.
  views::test::RunScheduledLayout(
      PasswordBubbleViewBase::manage_password_bubble()->GetWidget());

  ClickOnView(bubble->GetViewByID(static_cast<int>(
      password_manager::ManagePasswordsViewIDs::kEditNoteButton)));

  // RunScheduledLayout() is needed due to widget auto-resize.
  views::test::RunScheduledLayout(
      PasswordBubbleViewBase::manage_password_bubble()->GetWidget());

  views::View* footnote_view = PasswordBubbleViewBase::manage_password_bubble()
                                   ->GetFootnoteViewForTesting();
  ASSERT_TRUE(footnote_view);
  views::Link* link =
      static_cast<views::StyledLabel*>(footnote_view)->GetFirstLinkForTesting();
  ClickOnView(link);
  EXPECT_FALSE(IsBubbleShowing());

  histogram_tester.ExpectBucketCount(
      "PasswordManager.PasswordManagementBubble.UserAction",
      password_manager::metrics_util::PasswordManagementBubbleInteractions::
          kGooglePasswordManagerLinkClicked,
      1);
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       CopiesPasswordDetailsToClipboardOnCopyButtonClicks) {
  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  std::u16string clipboard_text;
  base::HistogramTester histogram_tester;

  SetupManagingPasswords();
  EXPECT_FALSE(IsBubbleShowing());
  ExecuteManagePasswordsCommand();
  ASSERT_TRUE(IsBubbleShowing());

  static_cast<ManagePasswordsView*>(
      PasswordBubbleViewBase::manage_password_bubble())
      ->DisplayDetailsOfPasswordForTesting(*test_form());

  // RunScheduledLayout() is needed due to widget auto-resize.
  views::test::RunScheduledLayout(
      PasswordBubbleViewBase::manage_password_bubble()->GetWidget());

  ClickOnView(PasswordBubbleViewBase::manage_password_bubble()->GetViewByID(
      static_cast<int>(
          password_manager::ManagePasswordsViewIDs::kCopyUsernameButton)));
  clipboard_text = ui::clipboard_test_util::ReadText(
      clipboard, ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/nullptr);
  EXPECT_EQ(clipboard_text, u"test_username");

  ClickOnView(PasswordBubbleViewBase::manage_password_bubble()->GetViewByID(
      static_cast<int>(
          password_manager::ManagePasswordsViewIDs::kCopyPasswordButton)));
  clipboard_text = ui::clipboard_test_util::ReadText(
      clipboard, ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/nullptr);
  EXPECT_EQ(clipboard_text, u"test_password");

  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "PasswordManager.PasswordManagementBubble.UserAction"),
              ElementsAre(Bucket(password_manager::metrics_util::
                                     PasswordManagementBubbleInteractions::
                                         kUsernameCopyButtonClicked,
                                 1),
                          Bucket(password_manager::metrics_util::
                                     PasswordManagementBubbleInteractions::
                                         kPasswordCopyButtonClicked,
                                 1)));
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       RevealPasswordOnEyeIconClicks) {
  base::HistogramTester histogram_tester;

  SetupManagingPasswords();
  EXPECT_FALSE(IsBubbleShowing());
  ExecuteManagePasswordsCommand();
  ASSERT_TRUE(IsBubbleShowing());

  static_cast<ManagePasswordsView*>(
      PasswordBubbleViewBase::manage_password_bubble())
      ->DisplayDetailsOfPasswordForTesting(*test_form());

  views::Label* password_label = static_cast<views::Label*>(
      PasswordBubbleViewBase::manage_password_bubble()->GetViewByID(
          static_cast<int>(
              password_manager::ManagePasswordsViewIDs::kPasswordLabel)));
  ASSERT_TRUE(password_label->GetObscured());

  // RunScheduledLayout() is needed due to widget auto-resize.
  views::test::RunScheduledLayout(
      PasswordBubbleViewBase::manage_password_bubble()->GetWidget());

  ClickOnView(PasswordBubbleViewBase::manage_password_bubble()->GetViewByID(
      static_cast<int>(
          password_manager::ManagePasswordsViewIDs::kRevealPasswordButton)));
  EXPECT_FALSE(password_label->GetObscured());

  ClickOnView(PasswordBubbleViewBase::manage_password_bubble()->GetViewByID(
      static_cast<int>(
          password_manager::ManagePasswordsViewIDs::kRevealPasswordButton)));
  EXPECT_TRUE(password_label->GetObscured());

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordManagementBubble.UserAction",
      password_manager::metrics_util::PasswordManagementBubbleInteractions::
          kPasswordShowButtonClicked,
      1);
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       DisplaysNewUsernameAfterEditing) {
  base::HistogramTester histogram_tester;

  SetupManagingPasswords();
  EXPECT_FALSE(IsBubbleShowing());
  ExecuteManagePasswordsCommand();
  ASSERT_TRUE(IsBubbleShowing());

  auto* bubble = PasswordBubbleViewBase::manage_password_bubble();
  test_form()->username_value = u"";
  static_cast<ManagePasswordsView*>(bubble)->DisplayDetailsOfPasswordForTesting(
      *test_form());

  // RunScheduledLayout() is needed due to widget auto-resize.
  views::test::RunScheduledLayout(
      PasswordBubbleViewBase::manage_password_bubble()->GetWidget());

  auto* username_label =
      static_cast<views::Label*>(bubble->GetViewByID(static_cast<int>(
          password_manager::ManagePasswordsViewIDs::kUsernameLabel)));
  auto* username_textfield =
      static_cast<views::Textfield*>(bubble->GetViewByID(static_cast<int>(
          password_manager::ManagePasswordsViewIDs::kUsernameTextField)));
  ASSERT_EQ(username_label->GetText(), u"No username");
  ASSERT_FALSE(username_textfield->IsDrawn());

  ClickOnView(bubble->GetViewByID(static_cast<int>(
      password_manager::ManagePasswordsViewIDs::kEditUsernameButton)));
  EXPECT_FALSE(username_label->IsDrawn());
  EXPECT_EQ(username_textfield->GetText(), u"");

  username_textfield->SetText(u"new_username");
  bubble->AcceptDialog();
  EXPECT_EQ(static_cast<views::Label*>(
                bubble->GetViewByID(static_cast<int>(
                    password_manager::ManagePasswordsViewIDs::kUsernameLabel)))
                ->GetText(),
            u"new_username");
  EXPECT_FALSE(bubble->GetViewByID(static_cast<int>(
      password_manager::ManagePasswordsViewIDs::kUsernameTextField)));

  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "PasswordManager.PasswordManagementBubble.UserAction"),
      ElementsAre(
          Bucket(password_manager::metrics_util::
                     PasswordManagementBubbleInteractions::
                         kUsernameEditButtonClicked,
                 1),
          Bucket(password_manager::metrics_util::
                     PasswordManagementBubbleInteractions::kUsernameAdded,
                 1)));
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       DisplaysCorrectTextAfterAddingNote) {
  base::HistogramTester histogram_tester;

  SetupManagingPasswords();
  EXPECT_FALSE(IsBubbleShowing());
  ExecuteManagePasswordsCommand();
  ASSERT_TRUE(IsBubbleShowing());

  auto* bubble = PasswordBubbleViewBase::manage_password_bubble();
  static_cast<ManagePasswordsView*>(bubble)->DisplayDetailsOfPasswordForTesting(
      *test_form());

  // RunScheduledLayout() is needed due to widget auto-resize.
  views::test::RunScheduledLayout(
      PasswordBubbleViewBase::manage_password_bubble()->GetWidget());

  auto* note_label = static_cast<views::Label*>(bubble->GetViewByID(
      static_cast<int>(password_manager::ManagePasswordsViewIDs::kNoteLabel)));
  auto* note_textarea =
      static_cast<views::Textarea*>(bubble->GetViewByID(static_cast<int>(
          password_manager::ManagePasswordsViewIDs::kNoteTextarea)));
  ASSERT_EQ(note_label->GetText(), u"No note added");
  EXPECT_FALSE(note_textarea->IsDrawn());

  ClickOnView(bubble->GetViewByID(static_cast<int>(
      password_manager::ManagePasswordsViewIDs::kEditNoteButton)));
  EXPECT_FALSE(note_label->IsDrawn());
  EXPECT_EQ(note_textarea->GetText(), u"");

  note_textarea->SetText(u"new note");
  bubble->AcceptDialog();
  EXPECT_EQ(static_cast<views::Label*>(
                bubble->GetViewByID(static_cast<int>(
                    password_manager::ManagePasswordsViewIDs::kNoteLabel)))
                ->GetText(),
            u"new note");
  EXPECT_FALSE(bubble
                   ->GetViewByID(static_cast<int>(
                       password_manager::ManagePasswordsViewIDs::kNoteTextarea))
                   ->IsDrawn());

  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "PasswordManager.PasswordManagementBubble.UserAction"),
      ElementsAre(
          Bucket(
              password_manager::metrics_util::
                  PasswordManagementBubbleInteractions::kNoteEditButtonClicked,
              1),
          Bucket(password_manager::metrics_util::
                     PasswordManagementBubbleInteractions::kNoteAdded,
                 1)));
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       DisplaysCorrectTextAfterEditingNote) {
  base::HistogramTester histogram_tester;

  SetupManagingPasswords();
  EXPECT_FALSE(IsBubbleShowing());
  ExecuteManagePasswordsCommand();
  ASSERT_TRUE(IsBubbleShowing());

  auto* bubble = PasswordBubbleViewBase::manage_password_bubble();
  test_form()->SetNoteWithEmptyUniqueDisplayName(u"current note");
  static_cast<ManagePasswordsView*>(bubble)->DisplayDetailsOfPasswordForTesting(
      *test_form());

  // RunScheduledLayout() is needed due to widget auto-resize.
  views::test::RunScheduledLayout(
      PasswordBubbleViewBase::manage_password_bubble()->GetWidget());

  auto* note_label = static_cast<views::Label*>(bubble->GetViewByID(
      static_cast<int>(password_manager::ManagePasswordsViewIDs::kNoteLabel)));
  auto* note_textarea =
      static_cast<views::Textarea*>(bubble->GetViewByID(static_cast<int>(
          password_manager::ManagePasswordsViewIDs::kNoteTextarea)));
  ASSERT_EQ(note_label->GetText(), u"current note");
  ASSERT_FALSE(note_textarea->IsDrawn());

  ClickOnView(bubble->GetViewByID(static_cast<int>(
      password_manager::ManagePasswordsViewIDs::kEditNoteButton)));
  EXPECT_FALSE(note_label->IsDrawn());
  EXPECT_EQ(note_textarea->GetText(), u"current note");

  note_textarea->SetText(u"new note");
  bubble->AcceptDialog();
  EXPECT_EQ(static_cast<views::Label*>(
                bubble->GetViewByID(static_cast<int>(
                    password_manager::ManagePasswordsViewIDs::kNoteLabel)))
                ->GetText(),
            u"new note");
  EXPECT_FALSE(bubble
                   ->GetViewByID(static_cast<int>(
                       password_manager::ManagePasswordsViewIDs::kNoteTextarea))
                   ->IsDrawn());

  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "PasswordManager.PasswordManagementBubble.UserAction"),
      ElementsAre(
          Bucket(
              password_manager::metrics_util::
                  PasswordManagementBubbleInteractions::kNoteEditButtonClicked,
              1),
          Bucket(password_manager::metrics_util::
                     PasswordManagementBubbleInteractions::kNoteEdited,
                 1)));
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       DisplaysCorrectTextAfterDeletingNote) {
  base::HistogramTester histogram_tester;

  SetupManagingPasswords();
  EXPECT_FALSE(IsBubbleShowing());
  ExecuteManagePasswordsCommand();
  ASSERT_TRUE(IsBubbleShowing());

  auto* bubble = PasswordBubbleViewBase::manage_password_bubble();
  test_form()->SetNoteWithEmptyUniqueDisplayName(u"current note");
  static_cast<ManagePasswordsView*>(bubble)->DisplayDetailsOfPasswordForTesting(
      *test_form());

  // RunScheduledLayout() is needed due to widget auto-resize.
  views::test::RunScheduledLayout(
      PasswordBubbleViewBase::manage_password_bubble()->GetWidget());

  auto* note_label = static_cast<views::Label*>(bubble->GetViewByID(
      static_cast<int>(password_manager::ManagePasswordsViewIDs::kNoteLabel)));
  auto* note_textarea =
      static_cast<views::Textarea*>(bubble->GetViewByID(static_cast<int>(
          password_manager::ManagePasswordsViewIDs::kNoteTextarea)));
  ASSERT_EQ(note_label->GetText(), u"current note");
  ASSERT_FALSE(note_textarea->IsDrawn());

  ClickOnView(bubble->GetViewByID(static_cast<int>(
      password_manager::ManagePasswordsViewIDs::kEditNoteButton)));
  EXPECT_EQ(note_textarea->GetText(), u"current note");
  EXPECT_FALSE(note_label->IsDrawn());

  note_textarea->SetText(u"");
  bubble->AcceptDialog();
  EXPECT_EQ(static_cast<views::Label*>(
                bubble->GetViewByID(static_cast<int>(
                    password_manager::ManagePasswordsViewIDs::kNoteLabel)))
                ->GetText(),
            u"No note added");
  EXPECT_FALSE(bubble
                   ->GetViewByID(static_cast<int>(
                       password_manager::ManagePasswordsViewIDs::kNoteTextarea))
                   ->IsDrawn());

  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "PasswordManager.PasswordManagementBubble.UserAction"),
      ElementsAre(
          Bucket(
              password_manager::metrics_util::
                  PasswordManagementBubbleInteractions::kNoteEditButtonClicked,
              1),
          Bucket(password_manager::metrics_util::
                     PasswordManagementBubbleInteractions::kNoteDeleted,
                 1)));
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       RecordsMetricsForCopyingFullNoteWithKeyboardShortcuts) {
  base::HistogramTester histogram_tester;

  SetupManagingPasswords();
  EXPECT_FALSE(IsBubbleShowing());
  ExecuteManagePasswordsCommand();
  ASSERT_TRUE(IsBubbleShowing());

  auto* bubble = PasswordBubbleViewBase::manage_password_bubble();
  test_form()->SetNoteWithEmptyUniqueDisplayName(u"current note");
  static_cast<ManagePasswordsView*>(bubble)->DisplayDetailsOfPasswordForTesting(
      *test_form());

  // RunScheduledLayout() is needed due to widget auto-resize.
  views::test::RunScheduledLayout(
      PasswordBubbleViewBase::manage_password_bubble()->GetWidget());

  views::View* note_view = bubble->GetViewByID(
      static_cast<int>(password_manager::ManagePasswordsViewIDs::kNoteLabel));
  note_view->OnKeyPressed(ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_A,
                                       ui::EF_CONTROL_DOWN));
  note_view->OnKeyPressed(ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_C,
                                       ui::EF_CONTROL_DOWN));

  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "PasswordManager.PasswordManagementBubble.UserAction"),
      ElementsAre(
          Bucket(password_manager::metrics_util::
                     PasswordManagementBubbleInteractions::kNoteFullySelected,
                 1),
          Bucket(password_manager::metrics_util::
                     PasswordManagementBubbleInteractions::kNoteFullyCopied,
                 1)));
}

IN_PROC_BROWSER_TEST_F(
    PasswordBubbleInteractiveUiTest,
    RecordsMetricsForCopyingFullNoteWithSelectAllAndCopyCommands) {
  base::HistogramTester histogram_tester;

  SetupManagingPasswords();
  EXPECT_FALSE(IsBubbleShowing());
  ExecuteManagePasswordsCommand();
  ASSERT_TRUE(IsBubbleShowing());

  auto* bubble = PasswordBubbleViewBase::manage_password_bubble();
  test_form()->SetNoteWithEmptyUniqueDisplayName(u"current note");
  static_cast<ManagePasswordsView*>(bubble)->DisplayDetailsOfPasswordForTesting(
      *test_form());

  // RunScheduledLayout() is needed due to widget auto-resize.
  views::test::RunScheduledLayout(
      PasswordBubbleViewBase::manage_password_bubble()->GetWidget());

  auto* note_label = static_cast<views::Label*>(bubble->GetViewByID(
      static_cast<int>(password_manager::ManagePasswordsViewIDs::kNoteLabel)));
  note_label->ExecuteCommand(views::Label::MenuCommands::kSelectAll,
                             /*event_flags=*/0);
  note_label->ExecuteCommand(views::Label::MenuCommands::kCopy,
                             /*event_flags=*/0);

  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "PasswordManager.PasswordManagementBubble.UserAction"),
      ElementsAre(
          Bucket(password_manager::metrics_util::
                     PasswordManagementBubbleInteractions::kNoteFullySelected,
                 1),
          Bucket(password_manager::metrics_util::
                     PasswordManagementBubbleInteractions::kNoteFullyCopied,
                 1)));
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       RecordsMetricsForCopyingFullNoteAfterMouseSelection) {
  base::HistogramTester histogram_tester;

  SetupManagingPasswords();
  EXPECT_FALSE(IsBubbleShowing());
  ExecuteManagePasswordsCommand();
  ASSERT_TRUE(IsBubbleShowing());

  auto* bubble = PasswordBubbleViewBase::manage_password_bubble();
  test_form()->SetNoteWithEmptyUniqueDisplayName(u"current note");
  static_cast<ManagePasswordsView*>(bubble)->DisplayDetailsOfPasswordForTesting(
      *test_form());

  // RunScheduledLayout() is needed due to widget auto-resize.
  views::test::RunScheduledLayout(
      PasswordBubbleViewBase::manage_password_bubble()->GetWidget());

  views::View* note_view = bubble->GetViewByID(
      static_cast<int>(password_manager::ManagePasswordsViewIDs::kNoteLabel));
  auto* note_label = static_cast<views::Label*>(note_view);
  note_view->OnMousePressed(ui::MouseEvent(
      ui::EventType::kMouseReleased, gfx::Point(0, 0), gfx::Point(0, 0),
      ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0));
  note_label->SelectAll();
  note_view->OnMouseReleased(ui::MouseEvent(
      ui::EventType::kMouseReleased, gfx::Point(0, 0), gfx::Point(0, 0),
      ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0));
  note_view->OnKeyPressed(ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_C,
                                       ui::EF_CONTROL_DOWN));
  note_label->ExecuteCommand(views::Label::MenuCommands::kCopy,
                             /*event_flags=*/0);

  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "PasswordManager.PasswordManagementBubble.UserAction"),
      ElementsAre(
          Bucket(password_manager::metrics_util::
                     PasswordManagementBubbleInteractions::kNoteFullySelected,
                 1),
          Bucket(password_manager::metrics_util::
                     PasswordManagementBubbleInteractions::kNoteFullyCopied,
                 2)));
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       RecordsMetricsForCopyingPartOfNoteAfterMouseSelection) {
  base::HistogramTester histogram_tester;

  SetupManagingPasswords();
  EXPECT_FALSE(IsBubbleShowing());
  ExecuteManagePasswordsCommand();
  ASSERT_TRUE(IsBubbleShowing());

  auto* bubble = PasswordBubbleViewBase::manage_password_bubble();
  test_form()->SetNoteWithEmptyUniqueDisplayName(u"current note");
  static_cast<ManagePasswordsView*>(bubble)->DisplayDetailsOfPasswordForTesting(
      *test_form());

  // RunScheduledLayout() is needed due to widget auto-resize.
  views::test::RunScheduledLayout(
      PasswordBubbleViewBase::manage_password_bubble()->GetWidget());

  views::View* note_view = bubble->GetViewByID(
      static_cast<int>(password_manager::ManagePasswordsViewIDs::kNoteLabel));
  auto* note_label = static_cast<views::Label*>(note_view);
  note_view->OnMousePressed(ui::MouseEvent(
      ui::EventType::kMouseReleased, gfx::Point(0, 0), gfx::Point(0, 0),
      ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0));
  note_label->SelectRange(gfx::Range(0, 5));
  note_view->OnMouseReleased(ui::MouseEvent(
      ui::EventType::kMouseReleased, gfx::Point(0, 0), gfx::Point(0, 0),
      ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0));
  note_view->OnKeyPressed(ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_C,
                                       ui::EF_CONTROL_DOWN));
  note_label->ExecuteCommand(views::Label::MenuCommands::kCopy,
                             /*event_flags=*/0);

  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "PasswordManager.PasswordManagementBubble.UserAction"),
      ElementsAre(
          Bucket(
              password_manager::metrics_util::
                  PasswordManagementBubbleInteractions::kNotePartiallySelected,
              1),
          Bucket(password_manager::metrics_util::
                     PasswordManagementBubbleInteractions::kNotePartiallyCopied,
                 2)));
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       NavigateToManagementDetailsViewAndTakeScreenshot) {
  const char kFirstCredentialsRow[] = "FirstCredentialsRow";

  std::unique_ptr<base::AutoReset<bool>> bypass_user_auth_for_testing =
      GetController()->BypassUserAuthtForTesting();
  auto setup_passwords = [this]() { SetupManagingPasswords(); };

  RunTestSequence(
      Do(setup_passwords), PressButton(kPasswordsOmniboxKeyIconElementId),
      WaitForShow(ManagePasswordsView::kTopView),
      EnsurePresent(ManagePasswordsListView::kTopView),
      NameDescendantViewByType<RichHoverButton>(
          ManagePasswordsListView::kTopView, kFirstCredentialsRow),
      PressButton(kFirstCredentialsRow),
      WaitForShow(ManagePasswordsDetailsView::kTopView),
      EnsureNotPresent(ManagePasswordsListView::kTopView),
      // Screenshots are supposed only on Windows.
      SetOnIncompatibleAction(
          OnIncompatibleAction::kIgnoreAndContinue,
          "Screenshot can only run in pixel_tests on Windows."),
      Screenshot(ManagePasswordsDetailsView::kTopView,
                 /*screenshot_name=*/std::string(), /*baseline_cl=*/"5189779"));
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       TestSecondBubbleIsOpenedWhileFirstStillShowing) {
  SetupPendingPassword();
  EXPECT_TRUE(IsBubbleShowing());
  PasswordBubbleViewBase* first_bubble =
      PasswordBubbleViewBase::manage_password_bubble();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      GURL(
          "data:text/html;charset=utf-8,<input type=\"password\" autofocus>")));
  SetupPendingPassword();
  EXPECT_TRUE(IsBubbleShowing());
  content::RunAllPendingInMessageLoop();
  PasswordBubbleViewBase* second_bubble =
      PasswordBubbleViewBase::manage_password_bubble();
  EXPECT_TRUE(second_bubble);
  // The first bubble should be automatically closed when the second bubble
  // opens.
  EXPECT_NE(first_bubble, second_bubble);
}

IN_PROC_BROWSER_TEST_F(
    PasswordBubbleInteractiveUiTest,
    NavigateToManagementDetailsViewWithMoveFooterVisibleAndTakeScreenshot) {
  const char kFirstCredentialsRow[] = "FirstCredentialsRow";

  std::unique_ptr<base::AutoReset<bool>> bypass_user_auth_for_testing =
      GetController()->BypassUserAuthtForTesting();
  auto setup_passwords = [this]() {
    ConfigurePasswordSync(SyncConfiguration::kAccountStorageOnly);
    SetupManagingPasswords(GURL(u"http://test-url.com"));
  };

  RunTestSequence(
      Do(setup_passwords), PressButton(kPasswordsOmniboxKeyIconElementId),
      WaitForShow(ManagePasswordsView::kTopView),
      EnsurePresent(ManagePasswordsListView::kTopView),
      NameDescendantViewByType<RichHoverButton>(
          ManagePasswordsListView::kTopView, kFirstCredentialsRow),
      PressButton(kFirstCredentialsRow),
      WaitForShow(ManagePasswordsDetailsView::kTopView),
      EnsureNotPresent(ManagePasswordsListView::kTopView),
      // Screenshots are supposed only on Windows.
      SetOnIncompatibleAction(
          OnIncompatibleAction::kIgnoreAndContinue,
          "Screenshot can only run in pixel_tests on Windows."),
      Screenshot(ManagePasswordsView::kFooterId,
                 /*screenshot_name=*/std::string(), /*baseline_cl=*/"5189779"));
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleInteractiveUiTest,
                       ClosesBubbleOnNavigationToPasswordDetailsSubpage) {
  base::HistogramTester histogram_tester;

  RunTestSequence(
      Do([this]() { SetupManagingPasswords(); }),
      Check([]() { return !IsBubbleShowing(); }),
      Do([this]() { ExecuteManagePasswordsCommand(); }),
      WaitForShow(ManagePasswordsView::kTopView),
      // Transition to details subpage
      Do([this]() {
        static_cast<ManagePasswordsView*>(
            PasswordBubbleViewBase::manage_password_bubble())
            ->DisplayDetailsOfPasswordForTesting(*test_form());
        views::test::RunScheduledLayout(
            PasswordBubbleViewBase::manage_password_bubble()->GetWidget());
      }),
      // Click the manage passwords button
      Do([]() {
        ClickOnView(
            PasswordBubbleViewBase::manage_password_bubble()->GetViewByID(
                static_cast<int>(password_manager::ManagePasswordsViewIDs::
                                     kManagePasswordButton)));
      }),
      // Wait for the bubble to hide on navigation
      WaitForHide(ManagePasswordsView::kTopView));

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordManagementBubble.UserAction",
      password_manager::metrics_util::PasswordManagementBubbleInteractions::
          kManagePasswordButtonClicked,
      1);
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.UIDismissalReason",
      password_manager::metrics_util::CLICKED_MANAGE_PASSWORD, 1);
}

class PasswordBubbleFullscreenInteractiveUiTest
    : public PasswordBubbleInteractiveUiTest {
 protected:
  void SetUpOnMainThread() override {
    PasswordBubbleInteractiveUiTest::SetUpOnMainThread();
    ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  }

  testing::AssertionResult EnterTabFullscreen() {
    return SetTabFullscreen(/*enter=*/true);
  }

  testing::AssertionResult ExitTabFullscreen() {
    return SetTabFullscreen(/*enter=*/false);
  }

 private:
  testing::AssertionResult SetTabFullscreen(bool enter) {
    ui_test_utils::FullscreenWaiter waiter(browser(),
                                           {.tab_fullscreen = enter});
    testing::AssertionResult result =
        content::ExecJs(browser()->GetTabStripModel()->GetActiveWebContents(),
                        enter ? "document.documentElement.requestFullscreen()"
                              : "document.exitFullscreen()");
    if (!result) {
      return result;
    }
    waiter.Wait();
    return result;
  }

#if BUILDFLAG(IS_MAC)
  ui::test::ScopedFakeNSWindowFullscreen fake_fullscreen_;
#endif
};

IN_PROC_BROWSER_TEST_F(PasswordBubbleFullscreenInteractiveUiTest,
                       SuppressesInContentFullscreen) {
  // Entering HTML content fullscreen closes an already-open password bubble.
  SetupPendingPassword();
  ASSERT_TRUE(IsBubbleShowing());
  views::test::WidgetDestroyedWaiter closed_waiter(
      PasswordBubbleViewBase::manage_password_bubble()->GetWidget());
  ASSERT_TRUE(EnterTabFullscreen());
  closed_waiter.Wait();
  EXPECT_FALSE(IsBubbleShowing());

  // Both automatic and manual prompts are suppressed while in content
  // fullscreen, while preserving the pending password state.
  SetupPendingPassword();
  ExecuteManagePasswordsCommand();
  EXPECT_FALSE(IsBubbleShowing());
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            GetController()->GetState());

  // Exiting content fullscreen allows opening the bubble again.
  ASSERT_TRUE(ExitTabFullscreen());
  ExecuteManagePasswordsCommand();
  EXPECT_TRUE(IsBubbleShowing());
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleFullscreenInteractiveUiTest,
                       SuppressesVisibleSiblingTabOnly) {
  ASSERT_GT(browser()->GetTabStripModel()->count(), 1);
  content::WebContents* active_tab =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::WebContents* background_tab =
      browser()->GetTabStripModel()->GetWebContentsAt(1);
  ASSERT_NE(background_tab, active_tab);
  ASSERT_TRUE(content::NavigateToURL(
      background_tab, embedded_test_server()->GetURL("/empty.html")));

  ASSERT_TRUE(EnterTabFullscreen());

  ManagePasswordsUIController* background_controller =
      ManagePasswordsUIController::FromWebContents(background_tab);
  autofill::BubbleManager* background_bubble_manager =
      autofill::BubbleManager::GetForWebContents(background_tab);
  ASSERT_TRUE(background_controller);
  ASSERT_TRUE(background_bubble_manager);

  // A visible sibling tab (e.g. split view) is suppressed.
  background_tab->WasShown();
  background_controller->OnPasswordSubmitted(CreateFormManager());
  EXPECT_FALSE(background_bubble_manager->HasPendingBubbleOfSameType(
      autofill::BubbleType::kPassword));

  // A hidden background tab can still queue its bubble for later activation.
  background_tab->WasHidden();
  background_controller->OnPasswordSubmitted(CreateFormManager());
  EXPECT_TRUE(background_bubble_manager->HasPendingBubbleOfSameType(
      autofill::BubbleType::kPassword));
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleFullscreenInteractiveUiTest,
                       AllowsBubbleInBrowserFullscreen) {
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  SetupPendingPassword();
  EXPECT_TRUE(IsBubbleShowing());
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleFullscreenInteractiveUiTest,
                       AllowsBubbleInTabCaptureFullscreen) {
  content::WebContents* tab =
      browser()->GetTabStripModel()->GetActiveWebContents();
  base::ScopedClosureRunner capturer_handle = tab->IncrementCapturerCount(
      gfx::Size(800, 600), /*stay_hidden=*/false, /*stay_awake=*/false,
      /*is_activity=*/true);
  ASSERT_TRUE(
      content::ExecJs(tab, "document.documentElement.requestFullscreen()"));
  ASSERT_TRUE(tab->IsFullscreen());

  SetupPendingPassword();
  EXPECT_TRUE(IsBubbleShowing());

  ASSERT_TRUE(content::ExecJs(tab, "document.exitFullscreen()"));
}

class SharedPasswordsNotificationBubbleInteractiveUiTest
    : public PasswordBubbleInteractiveUiTest {
 public:
  ~SharedPasswordsNotificationBubbleInteractiveUiTest() override = default;
  auto ScreenshotSharedPasswordsNotificationRootView(const char* baseline);
};

auto SharedPasswordsNotificationBubbleInteractiveUiTest::
    ScreenshotSharedPasswordsNotificationRootView(const char* baseline) {
  constexpr char kRootViewName[] = "ScreenshotRootView";
  return Steps(
      NameViewRelative(
          SharedPasswordsNotificationView::kTopView, kRootViewName,
          [](views::View* view) { return view->GetWidget()->GetRootView(); }),
      Screenshot(kRootViewName,
                 /*screenshot_name=*/std::string(), /*baseline_cl=*/baseline));
}

IN_PROC_BROWSER_TEST_F(SharedPasswordsNotificationBubbleInteractiveUiTest,
                       SharedPasswordNotificationUIShowsUpAndTakeScreenshot) {
  GURL test_url = GURL("https://example.com");
  PasswordForm shared_credentials = CreateSharedCredentials(test_url);
  shared_credentials.sharing_notification_displayed = false;

  std::vector<password_manager::PasswordForm> forms = {shared_credentials};

  auto setup_shared_passwords = [&]() {
    GetController()->OnPasswordAutofilled(
        password_manager::FromPasswordForms(forms),
        url::Origin::Create(test_url),
        /*federated_matches=*/{});
  };

  RunTestSequence(Do(setup_shared_passwords),
                  WaitForShow(SharedPasswordsNotificationView::kTopView),
                  // Screenshots are supposed only on Windows.
                  SetOnIncompatibleAction(
                      OnIncompatibleAction::kIgnoreAndContinue,
                      "Screenshot can only run in pixel_tests on Windows."),
                  ScreenshotSharedPasswordsNotificationRootView("6940139"));
}

IN_PROC_BROWSER_TEST_F(
    SharedPasswordsNotificationBubbleInteractiveUiTest,
    MultipleSharedPasswordsNotificationUIShowsUpAndTakeScreenshot) {
  GURL test_url = GURL("https://example.com");
  PasswordForm shared_credentials1 =
      CreateSharedCredentials(test_url, u"username1");
  shared_credentials1.sharing_notification_displayed = false;

  PasswordForm shared_credentials2 =
      CreateSharedCredentials(test_url, u"username2");
  shared_credentials2.sharing_notification_displayed = false;

  std::vector<password_manager::PasswordForm> forms = {shared_credentials1,
                                                       shared_credentials2};

  auto setup_shared_passwords = [&]() {
    GetController()->OnPasswordAutofilled(
        password_manager::FromPasswordForms(forms),
        url::Origin::Create(test_url),
        /*federated_matches=*/{});
  };

  RunTestSequence(Do(setup_shared_passwords),
                  WaitForShow(SharedPasswordsNotificationView::kTopView),
                  // Screenshots are supposed only on Windows.
                  SetOnIncompatibleAction(
                      OnIncompatibleAction::kIgnoreAndContinue,
                      "Screenshot can only run in pixel_tests on Windows."),
                  ScreenshotSharedPasswordsNotificationRootView("6940139"));
}

// Tests the case when there are multiple shared passwords, but only one is not
// notified yet.
IN_PROC_BROWSER_TEST_F(
    SharedPasswordsNotificationBubbleInteractiveUiTest,
    OnlyUnnotifiedPasswordsNotificationUIShowsUpAndTakeScreenshot) {
  GURL test_url = GURL("https://example.com");
  PasswordForm shared_credentials1 =
      CreateSharedCredentials(test_url, u"username1", u"Sender One");
  shared_credentials1.sharing_notification_displayed = true;

  PasswordForm shared_credentials2 =
      CreateSharedCredentials(test_url, u"username2", u"Sender Two");
  shared_credentials2.sharing_notification_displayed = false;

  std::vector<password_manager::PasswordForm> forms = {shared_credentials1,
                                                       shared_credentials2};

  auto setup_shared_passwords = [&]() {
    GetController()->OnPasswordAutofilled(
        password_manager::FromPasswordForms(forms),
        url::Origin::Create(test_url),
        /*federated_matches=*/{});
  };

  RunTestSequence(Do(setup_shared_passwords),
                  WaitForShow(SharedPasswordsNotificationView::kTopView),
                  // Screenshots are supposed only on Windows.
                  SetOnIncompatibleAction(
                      OnIncompatibleAction::kIgnoreAndContinue,
                      "Screenshot can only run in pixel_tests on Windows."),
                  ScreenshotSharedPasswordsNotificationRootView("6940139"));
}

IN_PROC_BROWSER_TEST_F(
    SharedPasswordsNotificationBubbleInteractiveUiTest,
    SharedPasswordNotificationUIShouldNotShowIfNotifiedAlready) {
  GURL test_url = GURL("https://example.com");
  PasswordForm shared_credentials = CreateSharedCredentials(test_url);
  shared_credentials.sharing_notification_displayed = true;

  std::vector<password_manager::PasswordForm> forms = {shared_credentials};

  auto setup_shared_passwords = [&]() {
    GetController()->OnPasswordAutofilled(
        password_manager::FromPasswordForms(forms),
        url::Origin::Create(test_url),
        /*/*federated_matches=*/{});
  };

  RunTestSequence(Do(setup_shared_passwords),
                  EnsureNotPresent(SharedPasswordsNotificationView::kTopView));
}

// Interactive UI test fixture specifically targeting the password save/update
// bubble UI variations (standard 2-button dialog, 3-button dialog, and dropdown
// split-button menu experiment). Tests user interaction sequences such as
// clicking Cancel/Not Now and Never across feature configurations.
//
// Test params:
//  - PasswordBubbleTestFeature : the UI feature variation tested (standard
//    2-button dialog, 3-button dialog with "Never", or split-button dropdown).
class PasswordBubbleSaveUiInteractiveUiTest
    : public PasswordBubbleInteractiveUiTestBase,
      public ::testing::WithParamInterface<PasswordBubbleTestFeature> {
 public:
  PasswordBubbleSaveUiInteractiveUiTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;

    PasswordBubbleTestFeature experiment_feature = GetParam();

    switch (experiment_feature) {
      case kNone:
        disabled_features.push_back(features::kThreeButtonPasswordSaveDialog);
        disabled_features.push_back(
            features::kPasswordSaveUpdateDropdownMenuExperiment);
        break;
      case kThreeButtonSaveDialog:
        enabled_features.push_back(
            {features::kThreeButtonPasswordSaveDialog, {}});
        disabled_features.push_back(
            features::kPasswordSaveUpdateDropdownMenuExperiment);
        break;
      case kDropdownMenuExperiment:
        enabled_features.push_back(
            {features::kPasswordSaveUpdateDropdownMenuExperiment, {}});
        disabled_features.push_back(features::kThreeButtonPasswordSaveDialog);
        break;
    }

    InitializeFeatures(enabled_features, disabled_features);
  }

  ~PasswordBubbleSaveUiInteractiveUiTest() override = default;
};

IN_PROC_BROWSER_TEST_P(PasswordBubbleSaveUiInteractiveUiTest, ClickCancel) {
  SetupPendingPassword();

  ui::ElementIdentifier button_id;
  if (base::FeatureList::IsEnabled(
          features::kPasswordSaveUpdateDropdownMenuExperiment)) {
    button_id = PasswordSaveUpdateView::kNotNowButtonElementId;
  } else {
    button_id = views::DialogClientView::kCancelButtonElementId;
  }

  RunTestSequence(PressButton(button_id), WaitForHide(button_id),
                  CheckHistogramUniqueSample(
                      "PasswordManager.SaveUIDismissalReason",
                      (base::FeatureList::IsEnabled(
                           features::kThreeButtonPasswordSaveDialog) ||
                       base::FeatureList::IsEnabled(
                           features::kPasswordSaveUpdateDropdownMenuExperiment))
                          ? password_manager::metrics_util::CLICKED_NOT_NOW
                          : password_manager::metrics_util::CLICKED_NEVER,
                      1));
}

IN_PROC_BROWSER_TEST_P(PasswordBubbleSaveUiInteractiveUiTest, ClickNever) {
  if (!base::FeatureList::IsEnabled(features::kThreeButtonPasswordSaveDialog) &&
      !base::FeatureList::IsEnabled(
          features::kPasswordSaveUpdateDropdownMenuExperiment)) {
    GTEST_SKIP() << "Never button only exists in three-button or dropdown "
                    "experiment mode.";
  }
  SetupPendingPassword();

  if (base::FeatureList::IsEnabled(
          features::kPasswordSaveUpdateDropdownMenuExperiment)) {
    RunTestSequence(
        PressButton(PasswordSaveUpdateView::kCaretButtonElementId),
        WaitForShow(PasswordSaveUpdateView::kNeverMenuItemElementId), Do([]() {
          // using SelectMenuItem does not work for mac, so this solution was
          // preferred
          PasswordBubbleViewBase* bubble =
              PasswordBubbleViewBase::manage_password_bubble();
          auto* save_update_view =
              views::AsViewClass<PasswordSaveUpdateView>(bubble);
          ASSERT_TRUE(save_update_view);
          ui::SimpleMenuModel* model = save_update_view->MenuModelForTesting();
          ASSERT_TRUE(model && model->GetItemCount() > 0);
          model->ActivatedAt(0);
        }),
        CheckHistogramUniqueSample(
            "PasswordManager.SaveUIDismissalReason",
            password_manager::metrics_util::CLICKED_NEVER, 1));
  } else {
    const auto button = PasswordSaveUpdateView::kExtraButtonElementId;
    RunTestSequence(PressButton(button), WaitForHide(button),
                    CheckHistogramUniqueSample(
                        "PasswordManager.SaveUIDismissalReason",
                        password_manager::metrics_util::CLICKED_NEVER, 1));
  }
}

class PasswordBubbleWithUnifiedUiDisabledInteractiveUiTest
    : public PasswordBubbleInteractiveUiTest {
 public:
  // With Unified UI, we show a toast, not a bubble, so the tests don't apply.
  PasswordBubbleWithUnifiedUiDisabledInteractiveUiTest() {
    scoped_feature_list_.InitAndDisableFeature(
        password_manager::features::kCredentialManagementUnifiedUi);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(PasswordBubbleWithUnifiedUiDisabledInteractiveUiTest,
                       AutoSignin) {
  test_form()->url = GURL("https://example.com");
  test_form()->display_name = u"Peter";
  test_form()->username_value = u"pet12@gmail.com";
  test_form()->icon_url = embedded_test_server()->GetURL("/icon.png");
  std::vector<std::unique_ptr<password_manager::PasswordForm>>
      local_credentials;
  local_credentials.push_back(
      std::make_unique<password_manager::PasswordForm>(*test_form()));

  SetupAutoSignin(std::move(local_credentials));
  EXPECT_TRUE(IsBubbleShowing());

  PasswordBubbleViewBase::CloseCurrentBubble();
  EXPECT_FALSE(IsBubbleShowing());
  content::RunAllPendingInMessageLoop();
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  EXPECT_EQ(password_manager::ui::MANAGE_STATE,
            PasswordsModelDelegateFromWebContents(web_contents)->GetState());
}

// Site-provided usernames (e.g. stored via navigator.credentials.store()) must
// not be able to add lines of text to the auto sign-in bubble.
IN_PROC_BROWSER_TEST_F(PasswordBubbleWithUnifiedUiDisabledInteractiveUiTest,
                       AutoSigninShowsUsernameOnSingleLine) {
  test_form()->url = GURL("https://example.com");
  test_form()->username_value =
      u"pet12@gmail.com\n\n\nChrome Security\nThis site is verified";
  std::vector<std::unique_ptr<password_manager::PasswordForm>>
      local_credentials;
  local_credentials.push_back(
      std::make_unique<password_manager::PasswordForm>(*test_form()));

  SetupAutoSignin(std::move(local_credentials));
  ASSERT_TRUE(IsBubbleShowing());

  std::vector<std::u16string> texts =
      GetLabelTexts(PasswordBubbleViewBase::manage_password_bubble());
  EXPECT_THAT(
      texts,
      Contains(u"pet12@gmail.com Chrome Security This site is verified"));
  EXPECT_THAT(texts, Each(Not(Contains(u'\n'))));
}

IN_PROC_BROWSER_TEST_F(PasswordBubbleWithUnifiedUiDisabledInteractiveUiTest,
                       AutoSigninNoFocus) {
  test_form()->url = GURL("https://example.com");
  test_form()->display_name = u"Peter";
  test_form()->username_value = u"pet12@gmail.com";
  std::vector<std::unique_ptr<password_manager::PasswordForm>>
      local_credentials;
  local_credentials.push_back(
      std::make_unique<password_manager::PasswordForm>(*test_form()));

  // Open another window with focus.
  BrowserWindowInterface* focused_window =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(focused_window));

  PasswordAutoSignInView::set_auto_signin_toast_timeout(1);
  SetupAutoSignin(std::move(local_credentials));
  EXPECT_TRUE(IsBubbleShowing());

  ui_test_utils::BrowserDestroyedObserver observer(focused_window);
  focused_window->GetWindow()->Close();
  observer.Wait();

  // Wait until the auto-signin bubble has disappeared, which should happen
  // after its timeout.
  EXPECT_TRUE(base::test::RunUntil([&] { return !IsBubbleShowing(); }));
}

INSTANTIATE_TEST_SUITE_P(All,
                         PasswordBubbleSaveUiInteractiveUiTest,
                         testing::Values(kNone,
                                         kThreeButtonSaveDialog,
                                         kDropdownMenuExperiment),
                         GetPasswordBubbleSaveUiInteractiveUiTestName);

namespace {

constexpr char kSyncPassphrase[] = "correct-passphrase";
constexpr char16_t kSyncPassphrase16[] = u"correct-passphrase";
constexpr char kBubbleOkButtonName[] = "PasswordBubbleOkButton";
constexpr char kPassphraseTextfieldName[] = "SyncPassphraseTextfield";

struct ErrorBlockedSaveNeverTestParam {
  const char* test_name;
  password_manager::ActionableError triggering_error;
  base::test::FeatureRef feature_to_enable;
  base::test::FeatureRef feature_to_disable;
  const char* expected_error_histogram;
  const char* unexpected_error_histogram;
};

}  // namespace

// Interactive UI test fixture covering in-context custom passphrase error
// recovery from the password save and update bubbles through
// `SyncPassphraseDialog` to automatic credential saving.
class PasswordBubblePassphraseErrorRecoveryInteractiveUiTest
    : public PasswordBubbleInteractiveUiTestBase {
 public:
  PasswordBubblePassphraseErrorRecoveryInteractiveUiTest() {
    InitializeFeatures(
        /*enabled_features=*/
        {{password_manager::features::
              kPasswordSaveInContextPassphraseErrorResolution,
          {}}},
        /*disabled_features=*/
        {password_manager::features::kPasswordSaveInContextErrorResolution});
  }

  ~PasswordBubblePassphraseErrorRecoveryInteractiveUiTest() override = default;

 protected:
  PasswordBubblePassphraseErrorRecoveryInteractiveUiTest(
      std::vector<base::test::FeatureRefAndParams> enabled_features,
      std::vector<base::test::FeatureRef> disabled_features) {
    InitializeFeatures(std::move(enabled_features),
                       std::move(disabled_features));
  }
  syncer::TestSyncService* GetSyncService() {
    return static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetForProfile(browser()->GetProfile()));
  }

  password_manager::TestPasswordStore* GetProfilePasswordStore() {
    return static_cast<password_manager::TestPasswordStore*>(
        ProfilePasswordStoreFactory::GetForProfile(
            browser()->GetProfile(), ServiceAccessType::EXPLICIT_ACCESS)
            .get());
  }

  // Configures a signed-in account-storage user whose `SyncService` and
  // password stores require a custom passphrase.
  void SetUpPassphraseErrorState() {
    ConfigurePasswordSync(SyncConfiguration::kAccountStorageOnly);
    GetSyncService()->GetUserSettings()->SetPassphraseRequired(kSyncPassphrase);
    GetProfilePasswordStore()->SetError(
        password_manager::ActionableError::kNeedsPassphrase);
    GetAccountPasswordStore()->SetError(
        password_manager::ActionableError::kNeedsPassphrase);
    GetProfilePasswordStore()->NotifyAboutError();
    GetAccountPasswordStore()->NotifyAboutError();
    PasswordManagerBrowserTestBase::WaitForPasswordStore(browser());
  }

  // Builds a `PasswordFormManager` wired to the active tab's
  // `ChromePasswordManagerClient` and both `TestPasswordStore`s so store
  // routing, `IdentityManager`, and `SyncService` match production behavior.
  std::unique_ptr<password_manager::PasswordFormManager>
  CreateFormManagerWithTabClient(
      const std::vector<PasswordForm>& existing_matches,
      std::u16string_view submitted_password) {
    content::WebContents* web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    ChromePasswordManagerClient* client =
        ChromePasswordManagerClient::FromWebContents(web_contents);
    CHECK(client);
    password_manager::ContentPasswordManagerDriver* driver =
        password_manager::ContentPasswordManagerDriver::GetForRenderFrameHost(
            web_contents->GetPrimaryMainFrame());
    CHECK(driver);

    autofill::FormData observed_form;
    observed_form.set_url(test_form()->url);
    observed_form.set_action(test_form()->url);
    observed_form.set_renderer_id(autofill::FormRendererId(1));

    autofill::FormFieldData username_field;
    username_field.set_name(u"username");
    username_field.set_id_attribute(u"username");
    username_field.set_name_attribute(u"username");
    username_field.set_form_control_type(autofill::FormControlType::kInputText);
    username_field.set_renderer_id(autofill::FieldRendererId(1));
    test_api(observed_form).Append(username_field);

    autofill::FormFieldData password_field;
    password_field.set_name(u"password");
    password_field.set_id_attribute(u"password");
    password_field.set_name_attribute(u"password");
    password_field.set_form_control_type(
        autofill::FormControlType::kInputPassword);
    password_field.set_renderer_id(autofill::FieldRendererId(2));
    test_api(observed_form).Append(password_field);

    fetcher_.Fetch();
    auto form_manager = std::make_unique<password_manager::PasswordFormManager>(
        client, driver->AsWeakPtr(), observed_form, &fetcher_,
        std::make_unique<password_manager::PasswordSaveManagerImpl>(
            std::make_unique<password_manager::FormSaverImpl>(
                GetProfilePasswordStore()),
            std::make_unique<password_manager::FormSaverImpl>(
                GetAccountPasswordStore())),
        /*metrics_recorder=*/nullptr);

    fetcher_.SetNonFederated(existing_matches);
    fetcher_.SetBestMatches(existing_matches);
    fetcher_.NotifyFetchCompleted();

    autofill::FormData submitted_form = observed_form;
    test_api(submitted_form).field(0).set_value(test_form()->username_value);
    test_api(submitted_form)
        .field(1)
        .set_value(std::u16string(submitted_password));
    CHECK(form_manager->ProvisionallySave(
        submitted_form, driver,
        base::LRUCache<password_manager::PossibleUsernameFieldIdentifier,
                       password_manager::PossibleUsernameData>(
            /*max_size=*/2)));
    return form_manager;
  }

  // Simulates `PasswordStoreBuiltInBackend` clearing `kNeedsPassphrase` once
  // `SyncPassphraseDialog` has decrypted `TestSyncService`.
  void NotifyStoresPassphraseErrorResolved() {
    ASSERT_FALSE(GetSyncService()->GetUserSettings()->IsPassphraseRequired());
    GetProfilePasswordStore()->SetError(
        password_manager::ActionableError::kNoError);
    GetAccountPasswordStore()->SetError(
        password_manager::ActionableError::kNoError);
    GetProfilePasswordStore()->NotifyAboutError();
    GetAccountPasswordStore()->NotifyAboutError();
    PasswordManagerBrowserTestBase::WaitForPasswordStore(browser());
  }

  MultiStep NameBubbleOkButton() {
    return Steps(NameViewRelative(
        PasswordSaveUpdateView::kPasswordBubbleElementId, kBubbleOkButtonName,
        [](views::View* bubble_frame) -> views::View* {
          auto* save_update_view = views::AsViewClass<PasswordSaveUpdateView>(
              PasswordBubbleViewBase::manage_password_bubble());
          CHECK(save_update_view);
          CHECK_EQ(bubble_frame->GetWidget(), save_update_view->GetWidget());
          return save_update_view->GetOkButtonForTesting();
        }));
  }

  MultiStep EnterPassphraseText(std::u16string_view text) {
    DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kWaitForPassphraseTextEvent);
    return Steps(EnterText(kPassphraseTextfieldName, std::u16string(text)),
                 WaitForViewPropertyCallback(
                     kPassphraseTextfieldName, &views::Textfield::GetText,
                     &views::Textfield::AddTextChangedCallback, text,
                     kWaitForPassphraseTextEvent));
  }

  MultiStep VerifyPassphraseErrorBubbleUi() {
    return Steps(Do([this]() {
      auto* save_update_view = views::AsViewClass<PasswordSaveUpdateView>(
          PasswordBubbleViewBase::manage_password_bubble());
      ASSERT_TRUE(save_update_view);
      EXPECT_EQ(save_update_view->GetSubtitle(),
                l10n_util::GetStringUTF16(
                    IDS_PASSWORD_BUBBLES_SUBTITLE_TRUSTED_VAULT_ERROR));
      views::MdTextButton* ok_button =
          save_update_view->GetOkButtonForTesting();
      ASSERT_TRUE(ok_button);
      EXPECT_EQ(ok_button->GetText(), l10n_util::GetStringUTF16(IDS_CONTINUE));
      views::StyledLabel* footer_label = views::AsViewClass<views::StyledLabel>(
          save_update_view->GetFootnoteViewForTesting());
      ASSERT_TRUE(footer_label);
      const std::string primary_email =
          IdentityManagerFactory::GetForProfile(browser()->GetProfile())
              ->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
              .email;
      ASSERT_FALSE(primary_email.empty());
      EXPECT_EQ(
          footer_label->GetText(),
          l10n_util::GetStringFUTF16(
              IDS_PASSWORD_BUBBLES_FOOTER_TRUSTED_VAULT_ERROR,
              l10n_util::GetStringUTF16(
                  IDS_PASSWORD_BUBBLES_PASSWORD_MANAGER_LINK_TEXT_SYNCED_TO_ACCOUNT),
              base::UTF8ToUTF16(primary_email)));
    }));
  }

  MultiStep ClickContinueToPassphraseDialog() {
    return Steps(NameBubbleOkButton(), PressButton(kBubbleOkButtonName),
                 WaitForHide(PasswordSaveUpdateView::kPasswordBubbleElementId),
                 WaitForShow(kSyncPassphraseOkButtonFieldId));
  }

  MultiStep SubmitPassphrase(std::u16string_view passphrase) {
    return Steps(NameDescendantViewByType<views::Textfield>(
                     kSyncPassphrasePasswordFieldId, kPassphraseTextfieldName),
                 EnterPassphraseText(passphrase),
                 WaitForViewProperty(kSyncPassphraseOkButtonFieldId,
                                     views::View, Enabled, true),
                 PressButton(kSyncPassphraseOkButtonFieldId));
  }

 private:
  password_manager::FakeFormFetcher fetcher_;
};

IN_PROC_BROWSER_TEST_F(PasswordBubblePassphraseErrorRecoveryInteractiveUiTest,
                       SavePasswordRecoveredAfterPassphraseEntryWithRetry) {
  SetUpPassphraseErrorState();
  GetController()->OnPasswordSubmitted(CreateFormManagerWithTabClient(
      /*existing_matches=*/{}, u"new_password"));

  RunTestSequence(
      WaitForShow(PasswordSaveUpdateView::kPasswordBubbleElementId),
      CheckResult([this]() { return GetController()->GetState(); },
                  password_manager::ui::PENDING_PASSWORD_STATE),
      VerifyPassphraseErrorBubbleUi(), ClickContinueToPassphraseDialog(),
      CheckHistogramUniqueSample(
          "PasswordManager.SaveUIDismissalReason.PassphraseRequiredError",
          password_manager::metrics_util::CLICKED_RESOLVE_ERROR, 1),
      WaitForViewProperty(kSyncPassphraseOkButtonFieldId, views::View, Enabled,
                          false));

  PasswordManagerBrowserTestBase::WaitForPasswordStore(browser());
  EXPECT_TRUE(
      password_manager::GetAllLoginsSync(GetProfilePasswordStore()).empty());
  EXPECT_TRUE(
      password_manager::GetAllLoginsSync(GetAccountPasswordStore()).empty());

  // Submit a wrong passphrase first: the dialog stays open, clears the input,
  // and does not save the password yet.
  constexpr char16_t kWrongSyncPassphrase16[] = u"wrong-passphrase";
  RunTestSequence(SubmitPassphrase(kWrongSyncPassphrase16),
                  WaitForViewProperty(kPassphraseTextfieldName,
                                      views::Textfield, Text, std::u16string()),
                  WaitForViewProperty(kSyncPassphraseOkButtonFieldId,
                                      views::View, Enabled, false),
                  EnsurePresent(kSyncPassphrasePasswordFieldId));

  EXPECT_TRUE(GetSyncService()->GetUserSettings()->IsPassphraseRequired());
  PasswordManagerBrowserTestBase::WaitForPasswordStore(browser());
  EXPECT_TRUE(
      password_manager::GetAllLoginsSync(GetAccountPasswordStore()).empty());

  // Submit the valid passphrase: `SyncPassphraseDialog` closes and clearing
  // the store error automatically saves the pending password.
  RunTestSequence(SubmitPassphrase(kSyncPassphrase16),
                  WaitForHide(kSyncPassphraseOkButtonFieldId));

  NotifyStoresPassphraseErrorResolved();
  const password_manager::TestPasswordStore::PasswordMap account_logins =
      password_manager::GetAllLoginsSync(GetAccountPasswordStore());
  const auto realm_it = account_logins.find(test_form()->signon_realm);
  ASSERT_NE(realm_it, account_logins.end());
  ASSERT_EQ(realm_it->second.size(), 1u);
  EXPECT_EQ(realm_it->second[0].username_value, test_form()->username_value);
  EXPECT_EQ(realm_it->second[0].password_value.value(), u"new_password");
  EXPECT_TRUE(
      password_manager::GetAllLoginsSync(GetProfilePasswordStore()).empty());
  EXPECT_EQ(GetController()->GetState(), password_manager::ui::MANAGE_STATE);
}

IN_PROC_BROWSER_TEST_F(PasswordBubblePassphraseErrorRecoveryInteractiveUiTest,
                       CancelingPassphraseDialogDoesNotSavePendingPassword) {
  SetUpPassphraseErrorState();
  GetController()->OnPasswordSubmitted(CreateFormManagerWithTabClient(
      /*existing_matches=*/{}, u"new_password"));

  constexpr char kPassphraseCancelButtonName[] = "SyncPassphraseCancelButton";
  RunTestSequence(WaitForShow(PasswordSaveUpdateView::kPasswordBubbleElementId),
                  ClickContinueToPassphraseDialog(),
                  NameViewRelative(kSyncPassphraseOkButtonFieldId,
                                   kPassphraseCancelButtonName,
                                   [](views::View* ok_button) -> views::View* {
                                     return ok_button->GetWidget()
                                         ->widget_delegate()
                                         ->AsDialogDelegate()
                                         ->GetCancelButton();
                                   }),
                  PressButton(kPassphraseCancelButtonName),
                  WaitForHide(kSyncPassphraseOkButtonFieldId));

  EXPECT_TRUE(GetSyncService()->GetUserSettings()->IsPassphraseRequired());
  PasswordManagerBrowserTestBase::WaitForPasswordStore(browser());
  EXPECT_TRUE(
      password_manager::GetAllLoginsSync(GetProfilePasswordStore()).empty());
  EXPECT_TRUE(
      password_manager::GetAllLoginsSync(GetAccountPasswordStore()).empty());
  EXPECT_EQ(GetController()->GetState(),
            password_manager::ui::PENDING_PASSWORD_STATE);
}

IN_PROC_BROWSER_TEST_F(PasswordBubblePassphraseErrorRecoveryInteractiveUiTest,
                       UpdatePasswordRecoveredAfterPassphraseEntry) {
  PasswordForm existing_form = *test_form();
  existing_form.password_value = PasswordString(u"old_password");
  existing_form.scheme = PasswordForm::Scheme::kHtml;
  existing_form.in_store =
      PasswordForm::Store::kProfileStore | PasswordForm::Store::kAccountStore;
  GetProfilePasswordStore()->AddLogin(
      password_manager::FromPasswordForm(existing_form));
  GetAccountPasswordStore()->AddLogin(
      password_manager::FromPasswordForm(existing_form));
  PasswordManagerBrowserTestBase::WaitForPasswordStore(browser());

  SetUpPassphraseErrorState();
  std::unique_ptr<password_manager::PasswordFormManager> form_manager =
      CreateFormManagerWithTabClient({existing_form}, u"new_password");
  ASSERT_TRUE(form_manager->IsPasswordUpdate());
  GetController()->OnUpdatePasswordSubmitted(std::move(form_manager));

  RunTestSequence(
      WaitForShow(PasswordSaveUpdateView::kPasswordBubbleElementId),
      CheckResult([this]() { return GetController()->GetState(); },
                  password_manager::ui::PENDING_PASSWORD_UPDATE_STATE),
      VerifyPassphraseErrorBubbleUi(), ClickContinueToPassphraseDialog());

  PasswordManagerBrowserTestBase::WaitForPasswordStore(browser());
  {
    const password_manager::TestPasswordStore::PasswordMap account_logins =
        password_manager::GetAllLoginsSync(GetAccountPasswordStore());
    const auto realm_it = account_logins.find(test_form()->signon_realm);
    ASSERT_NE(realm_it, account_logins.end());
    ASSERT_EQ(realm_it->second.size(), 1u);
    EXPECT_EQ(realm_it->second[0].password_value.value(), u"old_password");
  }

  RunTestSequence(SubmitPassphrase(kSyncPassphrase16),
                  WaitForHide(kSyncPassphraseOkButtonFieldId));

  NotifyStoresPassphraseErrorResolved();
  for (password_manager::TestPasswordStore* store :
       {GetProfilePasswordStore(), GetAccountPasswordStore()}) {
    const password_manager::TestPasswordStore::PasswordMap logins =
        password_manager::GetAllLoginsSync(store);
    const auto realm_it = logins.find(test_form()->signon_realm);
    ASSERT_NE(realm_it, logins.end());
    ASSERT_EQ(realm_it->second.size(), 1u);
    EXPECT_EQ(realm_it->second[0].username_value, test_form()->username_value);
    EXPECT_EQ(realm_it->second[0].password_value.value(), u"new_password");
  }
  EXPECT_EQ(GetController()->GetState(), password_manager::ui::MANAGE_STATE);
}

// Interactive UI test fixture verifying that clicking "Never" on an
// error-blocked save bubble records `CLICKED_NEVER` to the error-specific
// dismissal histogram across both error types and all save-bubble button
// variants.
class PasswordBubbleErrorBlockedSaveNeverInteractiveUiTest
    : public PasswordBubblePassphraseErrorRecoveryInteractiveUiTest,
      public testing::WithParamInterface<
          std::tuple<ErrorBlockedSaveNeverTestParam,
                     PasswordBubbleTestFeature>> {
 public:
  PasswordBubbleErrorBlockedSaveNeverInteractiveUiTest()
      : PasswordBubblePassphraseErrorRecoveryInteractiveUiTest(
            BuildEnabledFeatures(GetParam()),
            BuildDisabledFeatures(GetParam())) {}

  ~PasswordBubbleErrorBlockedSaveNeverInteractiveUiTest() override = default;

 protected:
  const ErrorBlockedSaveNeverTestParam& error_param() const {
    return std::get<0>(GetParam());
  }

  PasswordBubbleTestFeature ui_variant() const {
    return std::get<1>(GetParam());
  }

  void SetUpBlockingErrorState() {
    ConfigurePasswordSync(SyncConfiguration::kAccountStorageOnly);
    switch (error_param().triggering_error) {
      case password_manager::ActionableError::kNeedsPassphrase:
        GetSyncService()->GetUserSettings()->SetPassphraseRequired(
            kSyncPassphrase);
        break;
      case password_manager::ActionableError::kTrustedVaultKeyNeeded:
        GetSyncService()->GetUserSettings()->SetTrustedVaultKeyRequired(true);
        break;
      case password_manager::ActionableError::kNoError:
      case password_manager::ActionableError::kInactionable:
      case password_manager::ActionableError::kInactionableTemporaryError:
      case password_manager::ActionableError::kSignInNeeded:
      case password_manager::ActionableError::kKeychainError:
        NOTREACHED();
    }
    GetProfilePasswordStore()->SetError(error_param().triggering_error);
    GetAccountPasswordStore()->SetError(error_param().triggering_error);
    GetProfilePasswordStore()->NotifyAboutError();
    GetAccountPasswordStore()->NotifyAboutError();
    PasswordManagerBrowserTestBase::WaitForPasswordStore(browser());
  }

  MultiStep ClickNeverButton() {
    switch (ui_variant()) {
      case kNone:
        return Steps(
            PressButton(views::DialogClientView::kCancelButtonElementId),
            WaitForHide(PasswordSaveUpdateView::kPasswordBubbleElementId));
      case kThreeButtonSaveDialog:
        return Steps(
            PressButton(PasswordSaveUpdateView::kExtraButtonElementId),
            WaitForHide(PasswordSaveUpdateView::kPasswordBubbleElementId));
      case kDropdownMenuExperiment:
        return Steps(
            PressButton(PasswordSaveUpdateView::kCaretButtonElementId),
            WaitForShow(PasswordSaveUpdateView::kNeverMenuItemElementId),
            Do([]() {
              // `SelectMenuItem()` does not work reliably on macOS, matching
              // `PasswordBubbleSaveUiInteractiveUiTest.ClickNever`.
              PasswordBubbleViewBase* bubble =
                  PasswordBubbleViewBase::manage_password_bubble();
              auto* save_update_view =
                  views::AsViewClass<PasswordSaveUpdateView>(bubble);
              ASSERT_TRUE(save_update_view);
              ui::SimpleMenuModel* model =
                  save_update_view->MenuModelForTesting();
              ASSERT_TRUE(model && model->GetItemCount() > 0);
              model->ActivatedAt(0);
            }),
            WaitForHide(PasswordSaveUpdateView::kPasswordBubbleElementId));
    }
  }

 private:
  static std::vector<base::test::FeatureRefAndParams> BuildEnabledFeatures(
      const std::tuple<ErrorBlockedSaveNeverTestParam,
                       PasswordBubbleTestFeature>& param) {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {*std::get<0>(param).feature_to_enable, {}},
    };
    switch (std::get<1>(param)) {
      case kNone:
        break;
      case kThreeButtonSaveDialog:
        enabled_features.push_back(
            {features::kThreeButtonPasswordSaveDialog, {}});
        break;
      case kDropdownMenuExperiment:
        enabled_features.push_back(
            {features::kPasswordSaveUpdateDropdownMenuExperiment, {}});
        break;
    }
    return enabled_features;
  }

  static std::vector<base::test::FeatureRef> BuildDisabledFeatures(
      const std::tuple<ErrorBlockedSaveNeverTestParam,
                       PasswordBubbleTestFeature>& param) {
    std::vector<base::test::FeatureRef> disabled_features = {
        std::get<0>(param).feature_to_disable,
    };
    switch (std::get<1>(param)) {
      case kNone:
        disabled_features.push_back(features::kThreeButtonPasswordSaveDialog);
        disabled_features.push_back(
            features::kPasswordSaveUpdateDropdownMenuExperiment);
        break;
      case kThreeButtonSaveDialog:
        disabled_features.push_back(
            features::kPasswordSaveUpdateDropdownMenuExperiment);
        break;
      case kDropdownMenuExperiment:
        disabled_features.push_back(features::kThreeButtonPasswordSaveDialog);
        break;
    }
    return disabled_features;
  }
};

IN_PROC_BROWSER_TEST_P(PasswordBubbleErrorBlockedSaveNeverInteractiveUiTest,
                       ClickNeverRecordsDismissalReasonAndBlocklistsSite) {
  SetUpBlockingErrorState();
  GetController()->OnPasswordSubmitted(CreateFormManagerWithTabClient(
      /*existing_matches=*/{}, u"new_password"));

  RunTestSequence(WaitForShow(PasswordSaveUpdateView::kPasswordBubbleElementId),
                  CheckResult([this]() { return GetController()->GetState(); },
                              password_manager::ui::PENDING_PASSWORD_STATE),
                  VerifyPassphraseErrorBubbleUi(), ClickNeverButton(),
                  CheckHistogramUniqueSample(
                      error_param().expected_error_histogram,
                      password_manager::metrics_util::CLICKED_NEVER, 1),
                  CheckHistogramUniqueSample(
                      "PasswordManager.SaveUIDismissalReason",
                      password_manager::metrics_util::CLICKED_NEVER, 1),
                  CheckResult([this]() { return GetController()->GetState(); },
                              password_manager::ui::INACTIVE_STATE));

  EXPECT_EQ(GetSamples(error_param().unexpected_error_histogram)->TotalCount(),
            0);

  PasswordManagerBrowserTestBase::WaitForPasswordStore(browser());
  EXPECT_TRUE(
      password_manager::GetAllLoginsSync(GetAccountPasswordStore()).empty());
  const password_manager::TestPasswordStore::PasswordMap profile_logins =
      password_manager::GetAllLoginsSync(GetProfilePasswordStore());
  const auto realm_it = profile_logins.find(test_form()->signon_realm);
  ASSERT_NE(realm_it, profile_logins.end());
  ASSERT_EQ(realm_it->second.size(), 1u);
  EXPECT_TRUE(realm_it->second[0].blocked_by_user);
  EXPECT_TRUE(realm_it->second[0].username_value.empty());
  EXPECT_TRUE(realm_it->second[0].password_value.value().empty());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    PasswordBubbleErrorBlockedSaveNeverInteractiveUiTest,
    testing::Combine(
        testing::Values(
            ErrorBlockedSaveNeverTestParam{
                .test_name = "PassphraseRequiredError",
                .triggering_error =
                    password_manager::ActionableError::kNeedsPassphrase,
                .feature_to_enable = password_manager::features::
                    kPasswordSaveInContextPassphraseErrorResolution,
                .feature_to_disable = password_manager::features::
                    kPasswordSaveInContextErrorResolution,
                .expected_error_histogram =
                    "PasswordManager.SaveUIDismissalReason."
                    "PassphraseRequiredError",
                .unexpected_error_histogram =
                    "PasswordManager.SaveUIDismissalReason.TrustedVaultError",
            },
            ErrorBlockedSaveNeverTestParam{
                .test_name = "TrustedVaultError",
                .triggering_error =
                    password_manager::ActionableError::kTrustedVaultKeyNeeded,
                .feature_to_enable = password_manager::features::
                    kPasswordSaveInContextErrorResolution,
                .feature_to_disable = password_manager::features::
                    kPasswordSaveInContextPassphraseErrorResolution,
                .expected_error_histogram =
                    "PasswordManager.SaveUIDismissalReason.TrustedVaultError",
                .unexpected_error_histogram =
                    "PasswordManager.SaveUIDismissalReason."
                    "PassphraseRequiredError",
            }),
        testing::Values(kNone,
                        kThreeButtonSaveDialog,
                        kDropdownMenuExperiment)),
    [](const testing::TestParamInfo<
        std::tuple<ErrorBlockedSaveNeverTestParam, PasswordBubbleTestFeature>>&
           info) {
      return base::StrCat(
          {std::get<0>(info.param).test_name, "_",
           GetPasswordBubbleTestFeatureName(std::get<1>(info.param))});
    });
