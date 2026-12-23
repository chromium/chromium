// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/passwords/manage_passwords_ui_controller.h"

#include <vector>

#include "base/test/with_feature_override.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/passwords/manage_passwords_test.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/location_bar/icon_label_bubble_view.h"
#include "chrome/browser/ui/views/page_action/page_action_view_interface.h"
#include "chrome/browser/ui/views/page_action/test_support/page_action_test_accessor.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/affiliations/core/browser/match_type.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/common/password_manager_ui.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "ui/views/view.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include <memory>
#include <string>
#include <utility>

#include "base/auto_reset.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/test/bind.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/password_manager/password_manager_test_base.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/cross_device_signin_promo_manager.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/mock_signin_ui_delegate.h"
#include "chrome/browser/signin/signin_ui_util.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/autofill/bubble_controller_base.h"
#include "chrome/browser/ui/autofill/bubble_manager.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/browser/ui/views/passwords/password_bubble_view_base.h"
#include "components/password_manager/core/browser/password_form_manager.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "net/base/url_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/actions/actions.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#endif

class ManagePasswordsUIControllerBrowserTest : public ManagePasswordsTest {};

// Regression test for crbug.com/485738514.
// Verifies that a background tab correctly updates its own PageActionController
// and doesn't incorrectly target the active tab's interface.
IN_PROC_BROWSER_TEST_F(ManagePasswordsUIControllerBrowserTest,
                       MigratedPageActionUpdatesCorrectTab) {
  // 1. Setup Background Tab (Tab 0)
  content::WebContents* background_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ManagePasswordsUIController* background_controller =
      ManagePasswordsUIController::FromWebContents(background_contents);
  ASSERT_TRUE(background_controller);

  // 2. Setup Foreground Tab (Tab 1)
  ASSERT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));
  content::WebContents* foreground_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  EXPECT_NE(background_contents, foreground_contents);
  EXPECT_EQ(1, browser()->tab_strip_model()->active_index());

  // 3. Trigger Update on Background Controller
  std::vector<password_manager::PasswordForm> forms;
  forms.emplace_back();
  forms[0].url = GURL("http://example.com");
  forms[0].signon_realm = "http://example.com/";
  forms[0].username_value = u"user";
  forms[0].password_value = password_manager::PasswordString(u"pass");

  // Triggering OnPasswordAutofilled will call UpdateBubbleAndIconVisibility.
  // In the buggy version, this would use browser->GetActiveTabInterface()
  // and thus update the PageActionController of the foreground tab.
  background_controller->OnPasswordAutofilled(
      password_manager::FromPasswordForms(forms),
      url::Origin::Create(forms[0].url), {});

  // 4. Verify Foreground Tab Icon Visibility
  // The foreground tab's page action icon should NOT be visible.
  EXPECT_FALSE(page_actions::PageActionTestAccessor(
                   browser(), kActionShowPasswordsBubbleOrPage)
                   .GetVisible())
      << "Foreground PageActionView was incorrectly shown by background tab "
         "update.";
}

IN_PROC_BROWSER_TEST_F(ManagePasswordsUIControllerBrowserTest,
                       OnAutofillingSharedPasswordNotNotifiedYet) {
  // Simulate two candidates in the dropdown menu where one of them is shared.
  password_manager::PasswordForm non_shared_credentials;
  non_shared_credentials.url = GURL("http://example.com/login");
  non_shared_credentials.signon_realm = non_shared_credentials.url.spec();
  non_shared_credentials.username_value = u"username";
  non_shared_credentials.password_value =
      password_manager::PasswordString(u"12345");
  non_shared_credentials.match_type = affiliations::MatchType::kExact;

  password_manager::PasswordForm shared_credentials = non_shared_credentials;
  shared_credentials.type =
      password_manager::PasswordForm::Type::kReceivedViaSharing;
  non_shared_credentials.username_value = u"username2";
  shared_credentials.sharing_notification_displayed = false;

  std::vector<password_manager::PasswordForm> forms = {shared_credentials,
                                                       non_shared_credentials};
  EXPECT_FALSE(GetController()->IsShowingBubble());
  GetController()->OnPasswordAutofilled(
      password_manager::FromPasswordForms(forms),
      url::Origin::Create(forms.front().url), {});

  ASSERT_EQ(2u, GetController()->GetCurrentForms().size());
  EXPECT_EQ(GetController()->GetState(),
            password_manager::ui::NOTIFY_RECEIVED_SHARED_CREDENTIALS);
  EXPECT_TRUE(GetController()->IsShowingBubble());
  // All interactions with the bubble will close it and invoke OnBubbleHidden().
  GetController()->OnBubbleHidden();
  // The bubble should transition to the manage state upon any interaction.
  EXPECT_EQ(GetController()->GetState(), password_manager::ui::MANAGE_STATE);
  EXPECT_FALSE(GetController()->IsShowingBubble());
}

IN_PROC_BROWSER_TEST_F(ManagePasswordsUIControllerBrowserTest,
                       OnAutofillingSharedPasswordNotifiedAlready) {
  // Simulate two candidates in the dropdown menu where one of them is shared,
  // while the user has been notified about the shared password already.
  password_manager::PasswordForm non_shared_credentials;
  non_shared_credentials.url = GURL("http://example.com/login");
  non_shared_credentials.signon_realm = non_shared_credentials.url.spec();
  non_shared_credentials.username_value = u"username";
  non_shared_credentials.password_value =
      password_manager::PasswordString(u"12345");
  non_shared_credentials.match_type = affiliations::MatchType::kExact;

  password_manager::PasswordForm shared_credentials = non_shared_credentials;
  shared_credentials.type =
      password_manager::PasswordForm::Type::kReceivedViaSharing;
  non_shared_credentials.username_value = u"username2";
  shared_credentials.sharing_notification_displayed = true;

  std::vector<password_manager::PasswordForm> forms = {shared_credentials,
                                                       non_shared_credentials};
  GetController()->OnPasswordAutofilled(
      password_manager::FromPasswordForms(forms),
      url::Origin::Create(forms.front().url), {});

  ASSERT_EQ(2u, GetController()->GetCurrentForms().size());
  // Shared password notification was displayed already, so the state should be
  // MANAGE_STATE.
  EXPECT_EQ(GetController()->GetState(), password_manager::ui::MANAGE_STATE);
  EXPECT_FALSE(GetController()->IsAutomaticallyOpeningBubble());
  EXPECT_FALSE(GetController()->IsShowingBubble());
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)

namespace {

// A bubble without a view, to queue behind the password bubble.
class FakeBubbleController : public autofill::BubbleControllerBase {
 public:
  // autofill::BubbleControllerBase:
  void ShowBubble() override { is_showing_ = true; }
  void HideBubble(bool initiated_by_bubble_manager) override {
    is_showing_ = false;
  }
  void OnBubbleDiscarded() override {}
  autofill::BubbleType GetBubbleType() const override {
    return autofill::BubbleType::kSaveUpdateAddress;
  }
  bool IsShowingBubble() const override { return is_showing_; }
  bool IsMouseHovered() const override { return false; }
  bool CanBeReshown() const override { return true; }
  bool ShouldReshowOnTabVisible() const override { return true; }
  base::WeakPtr<autofill::BubbleControllerBase> GetBubbleControllerBaseWeakPtr()
      override {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  bool is_showing_ = false;
  base::WeakPtrFactory<FakeBubbleController> weak_ptr_factory_{this};
};

}  // namespace

class ManagePasswordsUIControllerCrossDeviceSigninPromoBrowserTest
    : public ManagePasswordsTest {
 public:
  explicit ManagePasswordsUIControllerCrossDeviceSigninPromoBrowserTest(
      bool enable_followup_feature = true)
      : delegate_auto_reset_(signin_ui_util::SetSigninUiDelegateForTesting(
            &mock_signin_ui_delegate_)) {
    std::vector<base::test::FeatureRef> enabled = {
        switches::kCrossDeviceSigninFromDesktop};
    std::vector<base::test::FeatureRef> disabled;
    if (enable_followup_feature) {
      enabled.push_back(switches::kCrossDeviceSigninFromDesktopFollowup);
    } else {
      disabled.push_back(switches::kCrossDeviceSigninFromDesktopFollowup);
    }
    feature_list_.InitWithFeatures(enabled, disabled);
  }

  void SetUpOnMainThread() override {
    ManagePasswordsTest::SetUpOnMainThread();
    signin::MakePrimaryAccountAvailable(
        IdentityManagerFactory::GetForProfile(browser()->GetProfile()),
        "user@gmail.com", signin::ConsentLevel::kSignin);
    syncer::SyncService* const sync_service =
        SyncServiceFactory::GetForProfile(browser()->GetProfile());
    ASSERT_TRUE(sync_service);
    sync_service->GetUserSettings()->SetSelectedType(
        syncer::UserSelectableType::kPasswords, true);
  }

  void SavePendingAccountPassword() {
    GetController()->OnPasswordSubmitted(CreateFormManager(
        /*profile_store=*/nullptr, GetAccountPasswordStore()));
    GetController()->SavePassword(test_form()->username_value,
                                  test_form()->password_value);
  }

  void SavePendingProfileOnlyPassword() {
    GetController()->OnPasswordSubmitted(CreateFormManager(
        /*profile_store=*/nullptr, /*account_store=*/nullptr));
    GetController()->SavePassword(test_form()->username_value,
                                  test_form()->password_value);
  }

 protected:
  testing::StrictMock<signin_ui_util::MockSigninUiDelegate>
      mock_signin_ui_delegate_;

 private:
  base::test::ScopedFeatureList feature_list_;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_auto_reset_;
};

IN_PROC_BROWSER_TEST_F(
    ManagePasswordsUIControllerCrossDeviceSigninPromoBrowserTest,
    QrBubbleShownAfterSavingPassword) {
  base::HistogramTester histogram_tester;

  GURL qr_code_url;
  base::OnceClosure close_callback;
  base::OnceClosure explicit_dismissal_callback;
  EXPECT_CALL(mock_signin_ui_delegate_,
              ShowCrossDeviceSigninQrBubble(
                  testing::NotNull(), testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kPasswordSave, testing::_))
      .WillOnce([&](BrowserWindowInterface*, GURL url,
                    base::OnceClosure on_closed,
                    CrossDeviceSigninPromoEntryPoint,
                    base::OnceClosure on_explicit_dismissal) {
        qr_code_url = std::move(url);
        close_callback = std::move(on_closed);
        explicit_dismissal_callback = std::move(on_explicit_dismissal);
      });

  SavePendingAccountPassword();
  GetController()->MaybeShowCrossDevicePasswordPromo();

  std::string ios_campaign;
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(qr_code_url, "ios-campaign", &ios_campaign));
  EXPECT_EQ("XDevicePasswordSave", ios_campaign);

  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.PasswordSave",
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.OpenedQrCodeBubble",
      CrossDeviceSigninPromoEntryPoint::kPasswordSave, 1);

  ASSERT_TRUE(explicit_dismissal_callback);
  std::move(explicit_dismissal_callback).Run();
  ASSERT_TRUE(close_callback);
  std::move(close_callback).Run();
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.DismissedAtShownCount.PasswordSave", 1, 1);
}

IN_PROC_BROWSER_TEST_F(
    ManagePasswordsUIControllerCrossDeviceSigninPromoBrowserTest,
    QrBubbleNotShownForProfileStoreOnlySave) {
  base::HistogramTester histogram_tester;

  SavePendingProfileOnlyPassword();
  GetController()->MaybeShowCrossDevicePasswordPromo();

  histogram_tester.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.PasswordSave", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.OpenedQrCodeBubble", 0);
}

// A QR bubble opened from an unrelated entry point must not block the post-save
// compromised-password bubbles.
IN_PROC_BROWSER_TEST_F(
    ManagePasswordsUIControllerCrossDeviceSigninPromoBrowserTest,
    PostSaveCompromisedBubbleShownWhileUnrelatedQrBubbleIsOpen) {
  base::OnceClosure close_callback;
  EXPECT_CALL(mock_signin_ui_delegate_,
              ShowCrossDeviceSigninQrBubble(
                  testing::NotNull(), testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kProfileMenu, testing::_))
      .WillOnce(MoveArg<2>(&close_callback));
  OpenSigninToPhoneQrCodeBubble(browser(),
                                CrossDeviceSigninPromoEntryPoint::kProfileMenu,
                                base::DoNothing());
  ASSERT_TRUE(IsCrossDeviceSigninPromoBubbleOpen(browser()->GetProfile()));

  SetupSafeState();

  ASSERT_TRUE(close_callback);
  std::move(close_callback).Run();
}

// While this tab's post-save QR bubble is open, the post-save compromised
// bubble is suppressed.
IN_PROC_BROWSER_TEST_F(
    ManagePasswordsUIControllerCrossDeviceSigninPromoBrowserTest,
    PostSaveCompromisedBubbleSuppressedWhileThisTabsQrBubbleIsOpen) {
  browser()->GetProfile()->GetPrefs()->SetDouble(
      password_manager::prefs::kLastTimePasswordCheckCompleted,
      (base::Time::Now() - base::Minutes(1)).InSecondsFSinceUnixEpoch());
  GetAccountPasswordStore()->AddLogin(
      password_manager::FromPasswordForm(*test_form()));

  base::OnceClosure close_callback;
  EXPECT_CALL(mock_signin_ui_delegate_,
              ShowCrossDeviceSigninQrBubble(
                  testing::NotNull(), testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kPasswordSave, testing::_))
      .WillOnce(MoveArg<2>(&close_callback));

  SavePendingAccountPassword();
  GetController()->MaybeShowCrossDevicePasswordPromo();
  ASSERT_TRUE(close_callback);
  GetController()->OnBubbleHidden();
  PasswordManagerBrowserTestBase::WaitForPasswordStore(browser());

  EXPECT_EQ(GetController()->GetState(), password_manager::ui::MANAGE_STATE);

  std::move(close_callback).Run();
}

// Saving a password in a background tab does not show the omnibox-anchored QR
// promo or record eligibility.
IN_PROC_BROWSER_TEST_F(
    ManagePasswordsUIControllerCrossDeviceSigninPromoBrowserTest,
    BackgroundTabSaveDoesNotShowQrBubble) {
  base::HistogramTester histogram_tester;
  ManagePasswordsUIController* background_controller = GetController();
  ASSERT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));
  ASSERT_EQ(1, browser()->tab_strip_model()->active_index());

  background_controller->OnPasswordSubmitted(
      CreateFormManager(/*profile_store=*/nullptr, GetAccountPasswordStore()));
  background_controller->SavePassword(test_form()->username_value,
                                      test_form()->password_value);
  background_controller->MaybeShowCrossDevicePasswordPromo();

  histogram_tester.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.PasswordSave", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.OpenedQrCodeBubble", 0);
}

// A bubble queued in the `BubbleManager` while the save bubble is shown is not
// shown on top of the QR bubble that replaces the save bubble, but once the QR
// bubble closes.
IN_PROC_BROWSER_TEST_F(
    ManagePasswordsUIControllerCrossDeviceSigninPromoBrowserTest,
    QueuedBubbleShownAfterQrBubbleCloses) {
  base::OnceClosure close_callback;
  EXPECT_CALL(mock_signin_ui_delegate_,
              ShowCrossDeviceSigninQrBubble(
                  testing::NotNull(), testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kPasswordSave, testing::_))
      .WillOnce(MoveArg<2>(&close_callback));

  GetController()->OnPasswordSubmitted(
      CreateFormManager(/*profile_store=*/nullptr, GetAccountPasswordStore()));
  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return GetController()->IsShowingBubble(); }));

  autofill::BubbleManager* const bubble_manager =
      autofill::BubbleManager::GetForWebContents(
          browser()->tab_strip_model()->GetActiveWebContents());
  ASSERT_TRUE(bubble_manager);
  FakeBubbleController queued_controller;
  bubble_manager->RequestShowController(queued_controller,
                                        /*force_show=*/false);
  ASSERT_FALSE(queued_controller.IsShowingBubble());

  GetController()->SavePassword(test_form()->username_value,
                                test_form()->password_value);
  GetController()->MaybeShowCrossDevicePasswordPromo();
  ASSERT_TRUE(close_callback);
  GetController()->HideBubble(/*initiated_by_bubble_manager=*/false);
  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return !GetController()->IsShowingBubble(); }));
  EXPECT_FALSE(queued_controller.IsShowingBubble());

  std::move(close_callback).Run();
  EXPECT_TRUE(queued_controller.IsShowingBubble());
}

// The QR bubble closing is handled even if another password bubble popped up
// while it was open, which detaches the controller from its previous bubbles.
IN_PROC_BROWSER_TEST_F(
    ManagePasswordsUIControllerCrossDeviceSigninPromoBrowserTest,
    QrBubbleCloseHandledAfterAnotherPasswordBubblePopsUp) {
  base::OnceClosure close_callback;
  EXPECT_CALL(mock_signin_ui_delegate_,
              ShowCrossDeviceSigninQrBubble(
                  testing::NotNull(), testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kPasswordSave, testing::_))
      .WillOnce(MoveArg<2>(&close_callback));
  SavePendingAccountPassword();
  GetController()->MaybeShowCrossDevicePasswordPromo();
  ASSERT_TRUE(close_callback);

  // A pending password bubble pops up while the QR bubble is open.
  SetupPendingPassword();
  ASSERT_EQ(GetController()->GetState(),
            password_manager::ui::PENDING_PASSWORD_STATE);

  std::move(close_callback).Run();

  // The post-save compromised-password bubbles are no longer suppressed.
  SetupSafeState();
}

class ManagePasswordsUIControllerCrossDeviceSigninPromoDisabledBrowserTest
    : public ManagePasswordsUIControllerCrossDeviceSigninPromoBrowserTest {
 public:
  ManagePasswordsUIControllerCrossDeviceSigninPromoDisabledBrowserTest()
      : ManagePasswordsUIControllerCrossDeviceSigninPromoBrowserTest(
            /*enable_followup_feature=*/false) {}
};

IN_PROC_BROWSER_TEST_F(
    ManagePasswordsUIControllerCrossDeviceSigninPromoDisabledBrowserTest,
    ControlArmLogsEligibilityWithoutShowingQrBubble) {
  base::HistogramTester histogram_tester;

  SavePendingAccountPassword();
  GetController()->MaybeShowCrossDevicePasswordPromo();

  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.PasswordSave",
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.OpenedQrCodeBubble", 0);
}

// End-to-end Views tests using the real `PasswordSaveUpdateView`,
// `PasswordBubbleViewBase`, and `CrossDeviceSigninQrBubbleViews` (no mock
// `SigninUiDelegate`).
class ManagePasswordsUIControllerCrossDeviceSigninPromoViewsBrowserTest
    : public ManagePasswordsTest {
 public:
  ManagePasswordsUIControllerCrossDeviceSigninPromoViewsBrowserTest() {
    feature_list_.InitWithFeatures(
        {switches::kCrossDeviceSigninFromDesktop,
         switches::kCrossDeviceSigninFromDesktopFollowup},
        /*disabled_features=*/{});
  }

  void SetUpOnMainThread() override {
    ManagePasswordsTest::SetUpOnMainThread();
    signin::MakePrimaryAccountAvailable(
        IdentityManagerFactory::GetForProfile(browser()->GetProfile()),
        "user@gmail.com", signin::ConsentLevel::kSignin);
    syncer::SyncService* const sync_service =
        SyncServiceFactory::GetForProfile(browser()->GetProfile());
    ASSERT_TRUE(sync_service);
    sync_service->GetUserSettings()->SetSelectedType(
        syncer::UserSelectableType::kPasswords, true);
  }

  actions::ActionItem* GetPasswordsActionItem() {
    return actions::ActionManager::Get().FindAction(
        kActionShowPasswordsBubbleOrPage,
        BrowserActions::From(browser())->root_action_item());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Accepting `PasswordSaveUpdateView` (whether opened automatically or via user
// gesture) hands `kActionShowPasswordsBubbleOrPage` off to the real QR bubble
// cleanly so the QR bubble shows and keeps `GetIsShowingBubble() == true` after
// async `PasswordSaveUpdateView` destruction finishes.
IN_PROC_BROWSER_TEST_F(
    ManagePasswordsUIControllerCrossDeviceSigninPromoViewsBrowserTest,
    RealViewsSaveHandoffKeepsActionItemShowingBubble) {
  static constexpr char kQrWidgetName[] = "CrossDeviceSigninQrBubbleViews";
  actions::ActionItem* const passwords_action_item = GetPasswordsActionItem();
  ASSERT_TRUE(passwords_action_item);

  for (PasswordBubbleViewBase::DisplayReason reason :
       {PasswordBubbleViewBase::AUTOMATIC,
        PasswordBubbleViewBase::USER_GESTURE}) {
    content::WebContents* const web_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    GetController()->OnPasswordSubmitted(CreateFormManager(
        /*profile_store=*/nullptr, GetAccountPasswordStore()));
    ASSERT_TRUE(base::test::RunUntil(
        []() { return PasswordBubbleViewBase::manage_password_bubble(); }));

    if (reason == PasswordBubbleViewBase::USER_GESTURE) {
      views::test::WidgetDestroyedWaiter close_auto_waiter(
          PasswordBubbleViewBase::manage_password_bubble()->GetWidget());
      PasswordBubbleViewBase::CloseCurrentBubble();
      close_auto_waiter.Wait();

      PasswordBubbleViewBase::ShowBubble(web_contents,
                                         PasswordBubbleViewBase::USER_GESTURE);
      ASSERT_TRUE(PasswordBubbleViewBase::manage_password_bubble());
      EXPECT_TRUE(passwords_action_item->GetIsShowingBubble());
    }

    PasswordBubbleViewBase* const save_bubble =
        PasswordBubbleViewBase::manage_password_bubble();
    ASSERT_TRUE(save_bubble);
    views::test::WidgetDestroyedWaiter save_destroyed_waiter(
        save_bubble->GetWidget());

    std::unique_ptr<views::BubbleDialogDelegate::CloseOnDeactivatePin> qr_pin;
    views::AnyWidgetObserver qr_init_observer(
        views::test::AnyWidgetTestPasskey{});
    qr_init_observer.set_initialized_callback(
        base::BindLambdaForTesting([&](views::Widget* widget) {
          if (widget->GetName() == kQrWidgetName) {
            qr_pin = widget->widget_delegate()
                         ->AsBubbleDialogDelegate()
                         ->PreventCloseOnDeactivate();
          }
        }));
    views::NamedWidgetShownWaiter qr_shown_waiter(
        views::test::AnyWidgetTestPasskey{}, kQrWidgetName);

    save_bubble->AcceptDialog();
    save_destroyed_waiter.Wait();
    views::Widget* const qr_widget = qr_shown_waiter.WaitIfNeededAndGet();
    ASSERT_TRUE(qr_widget);
    EXPECT_EQ(PasswordBubbleViewBase::manage_password_bubble(), nullptr);
    EXPECT_TRUE(qr_widget->IsVisible());
    EXPECT_TRUE(passwords_action_item->GetIsShowingBubble());

    views::test::WidgetDestroyedWaiter qr_destroyed_waiter(qr_widget);
    SigninViewController::From(browser())->CloseBubbleSignin();
    qr_destroyed_waiter.Wait();
    EXPECT_FALSE(passwords_action_item->GetIsShowingBubble());
  }
}

// Reopening a user-gesture password bubble while the real post-save QR bubble
// is loading, visible, or pending `DeleteSoon()` after `kLostFocus` closes the
// QR bubble without clobbering `kActionShowPasswordsBubbleOrPage`.
IN_PROC_BROWSER_TEST_F(
    ManagePasswordsUIControllerCrossDeviceSigninPromoViewsBrowserTest,
    ReopeningPasswordBubbleWhileRealQrBubbleIsLoadingVisibleOrPostLostFocus) {
  static constexpr char kQrWidgetName[] = "CrossDeviceSigninQrBubbleViews";
  actions::ActionItem* const passwords_action_item = GetPasswordsActionItem();
  ASSERT_TRUE(passwords_action_item);

  auto trigger_real_qr_bubble = [&]() {
    GetController()->OnPasswordSubmitted(CreateFormManager(
        /*profile_store=*/nullptr, GetAccountPasswordStore()));
    ASSERT_TRUE(base::test::RunUntil(
        []() { return PasswordBubbleViewBase::manage_password_bubble(); }));
    views::test::WidgetDestroyedWaiter save_destroyed_waiter(
        PasswordBubbleViewBase::manage_password_bubble()->GetWidget());
    PasswordBubbleViewBase::manage_password_bubble()->AcceptDialog();
    save_destroyed_waiter.Wait();
  };

  // 1. While the QR bubble is still loading (not yet visible).
  {
    views::Widget* qr_widget = nullptr;
    bool qr_shown = false;
    views::AnyWidgetObserver observer(views::test::AnyWidgetTestPasskey{});
    observer.set_initialized_callback(
        base::BindLambdaForTesting([&](views::Widget* widget) {
          if (widget->GetName() == kQrWidgetName) {
            qr_widget = widget;
          }
        }));
    observer.set_shown_callback(
        base::BindLambdaForTesting([&](views::Widget* widget) {
          if (widget->GetName() == kQrWidgetName) {
            qr_shown = true;
          }
        }));

    GetController()->OnPasswordSubmitted(CreateFormManager(
        /*profile_store=*/nullptr, GetAccountPasswordStore()));
    ASSERT_TRUE(base::test::RunUntil(
        []() { return PasswordBubbleViewBase::manage_password_bubble(); }));
    views::test::WidgetDestroyedWaiter save_destroyed_waiter(
        PasswordBubbleViewBase::manage_password_bubble()->GetWidget());
    PasswordBubbleViewBase::manage_password_bubble()->AcceptDialog();
    ASSERT_TRUE(qr_widget);
    EXPECT_FALSE(qr_widget->IsVisible());

    views::test::WidgetDestroyedWaiter qr_destroyed_waiter(qr_widget);
    chrome::ManagePasswordsForPage(browser());
    save_destroyed_waiter.Wait();
    qr_destroyed_waiter.Wait();
    EXPECT_FALSE(qr_shown);
    ASSERT_TRUE(PasswordBubbleViewBase::manage_password_bubble());
    EXPECT_TRUE(passwords_action_item->GetIsShowingBubble());

    views::test::WidgetDestroyedWaiter pwd_destroyed_waiter(
        PasswordBubbleViewBase::manage_password_bubble()->GetWidget());
    PasswordBubbleViewBase::CloseCurrentBubble();
    pwd_destroyed_waiter.Wait();
    EXPECT_FALSE(passwords_action_item->GetIsShowingBubble());
  }

  // 2. While the QR bubble is visible.
  {
    std::unique_ptr<views::BubbleDialogDelegate::CloseOnDeactivatePin> qr_pin;
    views::AnyWidgetObserver init_observer(views::test::AnyWidgetTestPasskey{});
    init_observer.set_initialized_callback(
        base::BindLambdaForTesting([&](views::Widget* widget) {
          if (widget->GetName() == kQrWidgetName) {
            qr_pin = widget->widget_delegate()
                         ->AsBubbleDialogDelegate()
                         ->PreventCloseOnDeactivate();
          }
        }));
    views::NamedWidgetShownWaiter qr_shown_waiter(
        views::test::AnyWidgetTestPasskey{}, kQrWidgetName);

    trigger_real_qr_bubble();
    views::Widget* const qr_widget = qr_shown_waiter.WaitIfNeededAndGet();
    ASSERT_TRUE(qr_widget);
    ASSERT_TRUE(passwords_action_item->GetIsShowingBubble());

    views::test::WidgetDestroyedWaiter qr_destroyed_waiter(qr_widget);
    chrome::ManagePasswordsForPage(browser());
    qr_destroyed_waiter.Wait();
    ASSERT_TRUE(PasswordBubbleViewBase::manage_password_bubble());
    EXPECT_TRUE(passwords_action_item->GetIsShowingBubble());

    views::test::WidgetDestroyedWaiter pwd_destroyed_waiter(
        PasswordBubbleViewBase::manage_password_bubble()->GetWidget());
    PasswordBubbleViewBase::CloseCurrentBubble();
    pwd_destroyed_waiter.Wait();
    EXPECT_FALSE(passwords_action_item->GetIsShowingBubble());
  }

  // 3. After `kLostFocus` on the QR bubble, before `DeleteSoon()` runs.
  {
    std::unique_ptr<views::BubbleDialogDelegate::CloseOnDeactivatePin> qr_pin;
    views::AnyWidgetObserver init_observer(views::test::AnyWidgetTestPasskey{});
    init_observer.set_initialized_callback(
        base::BindLambdaForTesting([&](views::Widget* widget) {
          if (widget->GetName() == kQrWidgetName) {
            qr_pin = widget->widget_delegate()
                         ->AsBubbleDialogDelegate()
                         ->PreventCloseOnDeactivate();
          }
        }));
    views::NamedWidgetShownWaiter qr_shown_waiter(
        views::test::AnyWidgetTestPasskey{}, kQrWidgetName);

    trigger_real_qr_bubble();
    views::Widget* const qr_widget = qr_shown_waiter.WaitIfNeededAndGet();
    ASSERT_TRUE(qr_widget);
    ASSERT_TRUE(passwords_action_item->GetIsShowingBubble());

    views::test::WidgetDestroyedWaiter qr_destroyed_waiter(qr_widget);
    qr_widget->CloseWithReason(views::Widget::ClosedReason::kLostFocus);
    // Open password bubble before `DeleteSoon()` destroys `qr_widget`.
    chrome::ManagePasswordsForPage(browser());
    qr_destroyed_waiter.Wait();
    ASSERT_TRUE(PasswordBubbleViewBase::manage_password_bubble());
    EXPECT_TRUE(passwords_action_item->GetIsShowingBubble());

    views::test::WidgetDestroyedWaiter pwd_destroyed_waiter(
        PasswordBubbleViewBase::manage_password_bubble()->GetWidget());
    PasswordBubbleViewBase::CloseCurrentBubble();
    pwd_destroyed_waiter.Wait();
    EXPECT_FALSE(passwords_action_item->GetIsShowingBubble());
  }
}

#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
