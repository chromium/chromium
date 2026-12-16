// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/signin/account_switching_switch_back_confirmation_dialog.h"

#include <memory>
#include <string>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/signin/account_switching_manager.h"
#include "chrome/browser/signin/account_switching_metrics.h"
#include "chrome/browser/signin/signin_browser_test_base.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/fake_device_info_sync_service.h"
#include "components/sync_device_info/fake_device_info_tracker.h"
#include "components/sync_device_info/test_device_info_builder.h"
#include "content/public/test/browser_test.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/test/test_event.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/client_view.h"

namespace {

using DialogEvent = signin::AccountSwitchingSwitchBackConfirmationDialogEvent;

constexpr char kDialogEventHistogram[] =
    "Signin.AccountSwitching.SwitchBack.ConfirmationDialog.Event";
constexpr char kCurrentPrimaryEmail[] = "camille.c.walsh2@gmail.com";
constexpr char16_t kCurrentPrimaryEmail16[] = u"camille.c.walsh2@gmail.com";
constexpr char kTargetEmail[] = "camille.c.walsh@gmail.com";
constexpr char16_t kTargetEmail16[] = u"camille.c.walsh@gmail.com";

void ExpectShownAndOutcome(const base::HistogramTester& histogram_tester,
                           DialogEvent outcome) {
  histogram_tester.ExpectBucketCount(kDialogEventHistogram, DialogEvent::kShown,
                                     1);
  histogram_tester.ExpectBucketCount(kDialogEventHistogram, outcome, 1);
  histogram_tester.ExpectTotalCount(kDialogEventHistogram, 2);
}

class AccountSwitchingSwitchBackConfirmationDialogBrowserTest
    : public SigninBrowserTestBase {
 public:
  AccountSwitchingSwitchBackConfirmationDialogBrowserTest() {
    feature_list_.InitWithFeatures(
        {switches::kEnableAccountPreviewData,
         switches::kEnableAccountPreviewSwitchingAccount},
        {});
  }

  ~AccountSwitchingSwitchBackConfirmationDialogBrowserTest() override = default;

  void OnWillCreateBrowserContextServices(
      content::BrowserContext* context) override {
    SigninBrowserTestBase::OnWillCreateBrowserContextServices(context);
    DeviceInfoSyncServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          return std::make_unique<syncer::FakeDeviceInfoSyncService>();
        }));
    // SyncService override is required when overriding DeviceInfoSyncService.
    SyncServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          return std::make_unique<syncer::TestSyncService>();
        }));
  }

  syncer::FakeDeviceInfoTracker* device_info_tracker() {
    return static_cast<syncer::FakeDeviceInfoSyncService*>(
               DeviceInfoSyncServiceFactory::GetForProfile(GetProfile()))
        ->GetDeviceInfoTracker();
  }

  std::u16string ShowDialogAndGetPrimaryBodyText() {
    views::Widget* dialog_widget = ShowDialogAndWait();
    CHECK(dialog_widget);
    ui::ElementContext context =
        views::ElementTrackerViews::GetContextForWidget(dialog_widget);
    auto* primary_body = views::AsViewClass<views::Label>(
        views::ElementTrackerViews::GetInstance()->GetUniqueView(
            kAccountSwitchingSwitchBackConfirmationDialogPrimaryBodyElementId,
            context));
    CHECK(primary_body);
    std::u16string text(primary_body->GetText());
    views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);
    SigninViewController::From(browser())->CloseModalSignin();
    destroyed_waiter.Wait();
    return text;
  }

  void SetUpAccounts() {
    current_primary_account_ = identity_test_env()->MakePrimaryAccountAvailable(
        kCurrentPrimaryEmail, signin::ConsentLevel::kSignin);
    target_account_ = identity_test_env()->MakeAccountAvailable(kTargetEmail);
  }

  views::Widget* ShowDialogAndWait(
      base::OnceClosure on_confirm = base::DoNothing()) {
    static constexpr char kDialogWidgetName[] =
        "AccountSwitchingSwitchBackConfirmationDialogViews";
    views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                         kDialogWidgetName);
    SigninViewController::From(browser())
        ->ShowAccountSwitchingSwitchBackConfirmationDialog(
            target_account_.GetCoreAccountInfo(), std::move(on_confirm));
    return waiter.WaitIfNeededAndGet();
  }

 protected:
  AccountInfo current_primary_account_;
  AccountInfo target_account_;

 private:
  base::AutoReset<std::optional<base::TimeDelta>> startup_delay_override_{
      signin::AccountSwitchingManager::SetStartupEvaluationDelayForTesting(
          base::Days(1))};
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(AccountSwitchingSwitchBackConfirmationDialogBrowserTest,
                       ShowsContentAsBrowserModalAndConfirmRunsCallback) {
  SetUpAccounts();
  base::HistogramTester histogram_tester;
  base::MockOnceClosure on_confirm;
  EXPECT_CALL(on_confirm, Run()).Times(1);

  views::Widget* dialog_widget = ShowDialogAndWait(on_confirm.Get());
  ASSERT_TRUE(dialog_widget);
  EXPECT_TRUE(dialog_widget->IsVisible());
  EXPECT_TRUE(SigninViewController::From(browser())->ShowsModalDialog());
  histogram_tester.ExpectUniqueSample(kDialogEventHistogram,
                                      DialogEvent::kShown, 1);

  views::WidgetDelegate* widget_delegate = dialog_widget->widget_delegate();
  ASSERT_TRUE(widget_delegate);
  EXPECT_EQ(widget_delegate->GetModalType(), ui::mojom::ModalType::kWindow);
  EXPECT_FALSE(widget_delegate->ShouldShowCloseButton());
  EXPECT_EQ(widget_delegate->GetWindowTitle(),
            l10n_util::GetStringFUTF16(
                IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_TITLE,
                kTargetEmail16));
  auto* bubble_delegate = widget_delegate->AsBubbleDialogDelegate();
  ASSERT_TRUE(bubble_delegate);
  ASSERT_TRUE(bubble_delegate->GetBubbleFrameView());
  auto* title_label = views::AsViewClass<views::Label>(
      bubble_delegate->GetBubbleFrameView()->title());
  ASSERT_TRUE(title_label);
  EXPECT_TRUE(title_label->GetAllowCharacterBreak());

  ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(dialog_widget);
  auto* primary_body = views::AsViewClass<views::Label>(
      views::ElementTrackerViews::GetInstance()->GetUniqueView(
          kAccountSwitchingSwitchBackConfirmationDialogPrimaryBodyElementId,
          context));
  ASSERT_TRUE(primary_body);
  EXPECT_TRUE(primary_body->GetAllowCharacterBreak());
  EXPECT_EQ(
      primary_body->GetText(),
      l10n_util::GetStringFUTF16(
          IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_BODY_OTHER_DEVICES,
          kCurrentPrimaryEmail16));

  auto* secondary_body = views::AsViewClass<views::Label>(
      views::ElementTrackerViews::GetInstance()->GetUniqueView(
          kAccountSwitchingSwitchBackConfirmationDialogSecondaryBodyElementId,
          context));
  ASSERT_TRUE(secondary_body);
  EXPECT_EQ(
      secondary_body->GetText(),
      l10n_util::GetStringUTF16(
          IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_SECONDARY_BODY));

  auto* cancel_button = views::AsViewClass<views::LabelButton>(
      views::ElementTrackerViews::GetInstance()->GetUniqueView(
          kAccountSwitchingSwitchBackConfirmationDialogCancelButtonElementId,
          context));
  ASSERT_TRUE(cancel_button);
  EXPECT_EQ(cancel_button->GetText(), l10n_util::GetStringUTF16(IDS_CANCEL));

  auto* confirm_button = views::AsViewClass<views::LabelButton>(
      views::ElementTrackerViews::GetInstance()->GetUniqueView(
          kAccountSwitchingSwitchBackConfirmationDialogConfirmButtonElementId,
          context));
  ASSERT_TRUE(confirm_button);
  EXPECT_EQ(
      confirm_button->GetText(),
      l10n_util::GetStringUTF16(
          IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_CONFIRM_BUTTON));

  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);
  views::test::ButtonTestApi(confirm_button).NotifyClick(ui::test::TestEvent());
  destroyed_waiter.Wait();

  EXPECT_FALSE(SigninViewController::From(browser())->ShowsModalDialog());
  ExpectShownAndOutcome(histogram_tester, DialogEvent::kConfirmed);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingSwitchBackConfirmationDialogBrowserTest,
                       CancelButtonClosesWithoutConfirming) {
  SetUpAccounts();
  base::HistogramTester histogram_tester;
  base::MockOnceClosure on_confirm;
  EXPECT_CALL(on_confirm, Run()).Times(0);

  views::Widget* dialog_widget = ShowDialogAndWait(on_confirm.Get());
  ASSERT_TRUE(dialog_widget);

  ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(dialog_widget);
  auto* cancel_button = views::AsViewClass<views::LabelButton>(
      views::ElementTrackerViews::GetInstance()->GetUniqueView(
          kAccountSwitchingSwitchBackConfirmationDialogCancelButtonElementId,
          context));
  ASSERT_TRUE(cancel_button);

  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);
  views::test::ButtonTestApi(cancel_button).NotifyClick(ui::test::TestEvent());
  destroyed_waiter.Wait();

  EXPECT_FALSE(SigninViewController::From(browser())->ShowsModalDialog());
  ExpectShownAndOutcome(histogram_tester, DialogEvent::kCancelled);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingSwitchBackConfirmationDialogBrowserTest,
                       EscapeKeyClosesWithoutConfirming) {
  SetUpAccounts();
  base::HistogramTester histogram_tester;
  base::MockOnceClosure on_confirm;
  EXPECT_CALL(on_confirm, Run()).Times(0);

  views::Widget* dialog_widget = ShowDialogAndWait(on_confirm.Get());
  ASSERT_TRUE(dialog_widget);
  ASSERT_TRUE(dialog_widget->client_view());

  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);
  // Dispatch Escape directly to the client view rather than through
  // `FocusManager::ProcessAccelerator()`, since `View::CanHandleAccelerators()`
  // requires an active top-level widget on Desktop Aura, which is not
  // guaranteed in parallel browser_tests.
  EXPECT_TRUE(dialog_widget->client_view()->AcceleratorPressed(
      ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE)));
  destroyed_waiter.Wait();

  EXPECT_FALSE(SigninViewController::From(browser())->ShowsModalDialog());
  ExpectShownAndOutcome(histogram_tester, DialogEvent::kDismissedEscapeKey);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingSwitchBackConfirmationDialogBrowserTest,
                       CloseModalSigninClosesSynchronouslyWithoutConfirming) {
  SetUpAccounts();
  base::HistogramTester histogram_tester;
  base::MockOnceClosure on_confirm;
  EXPECT_CALL(on_confirm, Run()).Times(0);

  views::Widget* dialog_widget = ShowDialogAndWait(on_confirm.Get());
  ASSERT_TRUE(dialog_widget);

  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);
  SigninViewController::From(browser())->CloseModalSignin();
  EXPECT_FALSE(SigninViewController::From(browser())->ShowsModalDialog());
  destroyed_waiter.Wait();
  ExpectShownAndOutcome(histogram_tester, DialogEvent::kIgnored);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingSwitchBackConfirmationDialogBrowserTest,
                       AutoClosesOnPrimaryAccountSignOut) {
  SetUpAccounts();
  base::HistogramTester histogram_tester;
  base::MockOnceClosure on_confirm;
  EXPECT_CALL(on_confirm, Run()).Times(0);

  views::Widget* dialog_widget = ShowDialogAndWait(on_confirm.Get());
  ASSERT_TRUE(dialog_widget);

  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);
  identity_test_env()->ClearPrimaryAccount();
  EXPECT_FALSE(SigninViewController::From(browser())->ShowsModalDialog());
  destroyed_waiter.Wait();
  ExpectShownAndOutcome(histogram_tester,
                        DialogEvent::kClosedAccountInvalidated);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingSwitchBackConfirmationDialogBrowserTest,
                       AutoClosesOnPrimaryAccountPersistentAuthError) {
  SetUpAccounts();
  base::HistogramTester histogram_tester;
  base::MockOnceClosure on_confirm;
  EXPECT_CALL(on_confirm, Run()).Times(0);

  views::Widget* dialog_widget = ShowDialogAndWait(on_confirm.Get());
  ASSERT_TRUE(dialog_widget);

  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      current_primary_account_.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  EXPECT_FALSE(SigninViewController::From(browser())->ShowsModalDialog());
  destroyed_waiter.Wait();
  ExpectShownAndOutcome(histogram_tester,
                        DialogEvent::kClosedAccountInvalidated);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingSwitchBackConfirmationDialogBrowserTest,
                       AutoClosesOnTargetAccountRemoved) {
  SetUpAccounts();
  base::HistogramTester histogram_tester;
  base::MockOnceClosure on_confirm;
  EXPECT_CALL(on_confirm, Run()).Times(0);

  views::Widget* dialog_widget = ShowDialogAndWait(on_confirm.Get());
  ASSERT_TRUE(dialog_widget);

  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);
  identity_test_env()->RemoveRefreshTokenForAccount(
      target_account_.GetAccountId());
  EXPECT_FALSE(SigninViewController::From(browser())->ShowsModalDialog());
  destroyed_waiter.Wait();
  ExpectShownAndOutcome(histogram_tester,
                        DialogEvent::kClosedAccountInvalidated);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingSwitchBackConfirmationDialogBrowserTest,
                       AutoClosesOnTargetAccountPersistentAuthError) {
  SetUpAccounts();
  base::HistogramTester histogram_tester;
  base::MockOnceClosure on_confirm;
  EXPECT_CALL(on_confirm, Run()).Times(0);

  views::Widget* dialog_widget = ShowDialogAndWait(on_confirm.Get());
  ASSERT_TRUE(dialog_widget);

  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      target_account_.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  EXPECT_FALSE(SigninViewController::From(browser())->ShowsModalDialog());
  destroyed_waiter.Wait();
  ExpectShownAndOutcome(histogram_tester,
                        DialogEvent::kClosedAccountInvalidated);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingSwitchBackConfirmationDialogBrowserTest,
                       ReplacesExistingModalDialog) {
  SetUpAccounts();
  base::HistogramTester histogram_tester;
  base::MockOnceClosure first_confirm;
  base::MockOnceClosure second_confirm;
  EXPECT_CALL(first_confirm, Run()).Times(0);
  EXPECT_CALL(second_confirm, Run()).Times(1);

  views::Widget* first_widget = ShowDialogAndWait(first_confirm.Get());
  ASSERT_TRUE(first_widget);
  views::test::WidgetDestroyedWaiter first_destroyed(first_widget);

  views::Widget* second_widget = ShowDialogAndWait(second_confirm.Get());
  ASSERT_TRUE(second_widget);
  EXPECT_NE(first_widget, second_widget);
  first_destroyed.Wait();
  EXPECT_TRUE(SigninViewController::From(browser())->ShowsModalDialog());

  ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(second_widget);
  auto* confirm_button = views::AsViewClass<views::LabelButton>(
      views::ElementTrackerViews::GetInstance()->GetUniqueView(
          kAccountSwitchingSwitchBackConfirmationDialogConfirmButtonElementId,
          context));
  ASSERT_TRUE(confirm_button);

  views::test::WidgetDestroyedWaiter second_destroyed(second_widget);
  views::test::ButtonTestApi(confirm_button).NotifyClick(ui::test::TestEvent());
  second_destroyed.Wait();
  EXPECT_FALSE(SigninViewController::From(browser())->ShowsModalDialog());
  histogram_tester.ExpectBucketCount(kDialogEventHistogram, DialogEvent::kShown,
                                     2);
  histogram_tester.ExpectBucketCount(kDialogEventHistogram,
                                     DialogEvent::kIgnored, 1);
  histogram_tester.ExpectBucketCount(kDialogEventHistogram,
                                     DialogEvent::kConfirmed, 1);
  histogram_tester.ExpectTotalCount(kDialogEventHistogram, 4);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingSwitchBackConfirmationDialogBrowserTest,
                       DoesNotShowWhenAccountsAreInvalid) {
  base::HistogramTester histogram_tester;
  SigninViewController* controller = SigninViewController::From(browser());
  ASSERT_TRUE(controller);

  // Signed out: does not show.
  AccountInfo secondary =
      identity_test_env()->MakeAccountAvailable(kTargetEmail);
  controller->ShowAccountSwitchingSwitchBackConfirmationDialog(
      secondary.GetCoreAccountInfo(), base::DoNothing());
  EXPECT_FALSE(controller->ShowsModalDialog());

  // Target equals primary: does not show.
  AccountInfo primary = identity_test_env()->MakePrimaryAccountAvailable(
      kCurrentPrimaryEmail, signin::ConsentLevel::kSignin);
  controller->ShowAccountSwitchingSwitchBackConfirmationDialog(
      primary.GetCoreAccountInfo(), base::DoNothing());
  EXPECT_FALSE(controller->ShowsModalDialog());

  // Target has persistent auth error: does not show.
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      secondary.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  controller->ShowAccountSwitchingSwitchBackConfirmationDialog(
      secondary.GetCoreAccountInfo(), base::DoNothing());
  EXPECT_FALSE(controller->ShowsModalDialog());
  histogram_tester.ExpectUniqueSample(kDialogEventHistogram,
                                      DialogEvent::kNotDisplayed, 3);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingSwitchBackConfirmationDialogBrowserTest,
                       SelectsBodyForMostRecentRemoteChromeDevice) {
  SetUpAccounts();
  const base::Time now = base::Time::Now();

  // Phone is the only remote Chrome device.
  device_info_tracker()->Add(
      syncer::TestDeviceInfoBuilder(syncer::DeviceInfo::OsType::kAndroid)
          .WithGuid("phone_guid")
          .WithFormFactor(syncer::DeviceInfo::FormFactor::kPhone)
          .WithLastUpdatedTimestamp(now - base::Days(3))
          .Build());
  EXPECT_EQ(
      ShowDialogAndGetPrimaryBodyText(),
      l10n_util::GetStringFUTF16(
          IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_BODY_PHONE,
          kCurrentPrimaryEmail16));

  // A more recently updated tablet takes precedence over the phone.
  device_info_tracker()->Add(
      syncer::TestDeviceInfoBuilder(syncer::DeviceInfo::OsType::kIOS)
          .WithGuid("tablet_guid")
          .WithFormFactor(syncer::DeviceInfo::FormFactor::kTablet)
          .WithLastUpdatedTimestamp(now - base::Days(2))
          .Build());
  EXPECT_EQ(
      ShowDialogAndGetPrimaryBodyText(),
      l10n_util::GetStringFUTF16(
          IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_BODY_TABLET,
          kCurrentPrimaryEmail16));

  // A more recently updated desktop takes precedence over both, and an older
  // phone added afterward does not replace it.
  device_info_tracker()->Add(
      syncer::TestDeviceInfoBuilder(syncer::DeviceInfo::OsType::kMac)
          .WithGuid("desktop_guid")
          .WithFormFactor(syncer::DeviceInfo::FormFactor::kDesktop)
          .WithLastUpdatedTimestamp(now - base::Days(1))
          .Build());
  device_info_tracker()->Add(
      syncer::TestDeviceInfoBuilder(syncer::DeviceInfo::OsType::kAndroid)
          .WithGuid("older_phone_guid")
          .WithFormFactor(syncer::DeviceInfo::FormFactor::kPhone)
          .WithLastUpdatedTimestamp(now - base::Days(5))
          .Build());
  EXPECT_EQ(
      ShowDialogAndGetPrimaryBodyText(),
      l10n_util::GetStringFUTF16(
          IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_BODY_COMPUTER,
          kCurrentPrimaryEmail16));
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingSwitchBackConfirmationDialogBrowserTest,
                       IgnoresLocalAndNonChromeDevicesWhenSelectingBody) {
  SetUpAccounts();
  const base::Time now = base::Time::Now();

  // Local Chrome device.
  device_info_tracker()->Add(
      syncer::TestDeviceInfoBuilder(syncer::DeviceInfo::OsType::kLinux)
          .WithGuid("local_guid")
          .WithFormFactor(syncer::DeviceInfo::FormFactor::kDesktop)
          .WithLastUpdatedTimestamp(now)
          .Build());
  device_info_tracker()->SetLocalCacheGuid("local_guid");

  // Non-Chrome syncing client (empty Chrome version, e.g. OS-level sign-in).
  device_info_tracker()->Add(
      syncer::TestDeviceInfoBuilder(syncer::DeviceInfo::OsType::kAndroid)
          .WithGuid("non_chrome_guid")
          .WithChromeVersion("")
          .WithFormFactor(syncer::DeviceInfo::FormFactor::kPhone)
          .WithLastUpdatedTimestamp(now)
          .Build());

  // iGSA client (excluded from GetAllChromeDeviceInfo()).
  device_info_tracker()->Add(
      syncer::TestDeviceInfoBuilder(syncer::DeviceInfo::OsType::kIOS)
          .WithGuid("igsa_guid")
          .WithSyncUserAgent(
              "iGSA IOS-PHONE 158.0.8127.86 (0000000000000000-stable)")
          .WithFormFactor(syncer::DeviceInfo::FormFactor::kPhone)
          .WithLastUpdatedTimestamp(now)
          .Build());

  EXPECT_EQ(
      ShowDialogAndGetPrimaryBodyText(),
      l10n_util::GetStringFUTF16(
          IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_BODY_OTHER_DEVICES,
          kCurrentPrimaryEmail16));

  // An older remote Chrome device is selected over the newer ignored entries.
  device_info_tracker()->Add(
      syncer::TestDeviceInfoBuilder(syncer::DeviceInfo::OsType::kAndroid)
          .WithGuid("remote_tablet_guid")
          .WithFormFactor(syncer::DeviceInfo::FormFactor::kTablet)
          .WithLastUpdatedTimestamp(now - base::Days(4))
          .Build());
  EXPECT_EQ(
      ShowDialogAndGetPrimaryBodyText(),
      l10n_util::GetStringFUTF16(
          IDS_ACCOUNT_SWITCHING_SWITCH_BACK_CONFIRMATION_DIALOG_BODY_TABLET,
          kCurrentPrimaryEmail16));
}

}  // namespace
