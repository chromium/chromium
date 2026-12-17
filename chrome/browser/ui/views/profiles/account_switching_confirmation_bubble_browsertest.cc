// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/signin/account_switching_confirmation_bubble.h"

#include <string>

#include "base/functional/callback.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/signin/account_switching_metrics.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/signin_browser_test_base.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/profiles/profile_colors_util.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/profiles/avatar_toolbar_button.h"
#include "chrome/browser/ui/views/profiles/avatar_toolbar_button_state_manager.h"
#include "chrome/browser/ui/views/profiles/profile_menu_coordinator.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "content/public/test/browser_test.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/events/test/test_event.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_border.h"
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

namespace {

using ConfirmationEvent = signin::AccountSwitchingConfirmationBubbleEvent;

constexpr char kConfirmationBubbleWidgetName[] =
    "AccountSwitchingConfirmationBubbleViews";
constexpr char kConfirmationEventHistogram[] =
    "Signin.AccountSwitchingPromo.ConfirmationBubble.Event";
constexpr char kPrimaryEmail[] = "switched@gmail.com";
constexpr char16_t kPrimaryEmail16[] = u"switched@gmail.com";
constexpr char kSecondaryEmail[] = "other@gmail.com";

void ExpectShownAndOutcome(const base::HistogramTester& histogram_tester,
                           ConfirmationEvent outcome) {
  histogram_tester.ExpectBucketCount(kConfirmationEventHistogram,
                                     ConfirmationEvent::kShown, 1);
  histogram_tester.ExpectBucketCount(kConfirmationEventHistogram, outcome, 1);
  histogram_tester.ExpectTotalCount(kConfirmationEventHistogram, 2);
}

class AccountSwitchingConfirmationBubbleBrowserTest
    : public SigninBrowserTestBase {
 public:
  AccountSwitchingConfirmationBubbleBrowserTest() {
    feature_list_.InitWithFeatures(
        {switches::kEnableAccountPreviewData,
         switches::kEnableAccountPreviewSwitchingAccount},
        {});
  }

  ~AccountSwitchingConfirmationBubbleBrowserTest() override = default;

  void SetUpSignedInAccount() {
    primary_account_ = identity_test_env()->MakePrimaryAccountAvailable(
        kPrimaryEmail, signin::ConsentLevel::kSignin);
    secondary_account_ =
        identity_test_env()->MakeAccountAvailable(kSecondaryEmail);

    AvatarToolbarButtonTestAccessor avatar_accessor(browser());
    if (avatar_accessor.GetState() != AvatarToolbarButtonState::kNormal) {
      GetAvatarButton()->ClearActiveStateForTesting();
    }
    ASSERT_TRUE(
        avatar_accessor.WaitForState(AvatarToolbarButtonState::kNormal));
    ASSERT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  }

  AvatarToolbarButtonInterface* GetAvatarButton() {
    ToolbarButtonProvider* provider = ToolbarButtonProvider::From(browser());
    return provider ? provider->GetAvatarToolbarButtonInterface() : nullptr;
  }

  int GetExpectedPillMessageId() const {
    return switches::IsAccountPreviewSwitchingAccountNewProfileArm()
               ? IDS_AVATAR_BUTTON_PROFILE_CREATED
               : IDS_AVATAR_BUTTON_ACCOUNT_SWITCHED;
  }

  void ExpectAvatarPillExpanded(bool expanded,
                                bool expect_empty_when_collapsed = true) {
    AvatarToolbarButtonInterface* avatar_button = GetAvatarButton();
    ASSERT_TRUE(avatar_button);
    AvatarToolbarButtonTestAccessor avatar_accessor(browser());
    EXPECT_EQ(avatar_button->HasExplicitButtonState(), expanded);
    const std::u16string pill_text =
        l10n_util::GetStringUTF16(GetExpectedPillMessageId());
    if (expanded) {
      EXPECT_TRUE(avatar_accessor.WaitForText(pill_text));
    } else if (expect_empty_when_collapsed) {
      EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
    } else {
      EXPECT_TRUE(avatar_accessor.WaitForTextNotEqual(pill_text));
    }
  }

  views::Widget* ShowConfirmationBubbleAndWait(
      const AccountInfo& previous_account = AccountInfo()) {
    views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                         kConfirmationBubbleWidgetName);
    SigninViewController::From(browser())
        ->ShowAccountSwitchingConfirmationBubble(previous_account);
    return waiter.WaitIfNeededAndGet();
  }

 protected:
  AccountInfo primary_account_;
  AccountInfo secondary_account_;

 private:
  gfx::ScopedAnimationDurationScaleMode zero_duration_mode_{
      gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION};
  base::test::ScopedFeatureList feature_list_;
};

class AccountSwitchingConfirmationBubbleNewProfileArmBrowserTest
    : public AccountSwitchingConfirmationBubbleBrowserTest {
 public:
  AccountSwitchingConfirmationBubbleNewProfileArmBrowserTest() {
    arm_feature_list_.InitAndEnableFeatureWithParameters(
        switches::kEnableAccountPreviewSwitchingAccount,
        {{switches::kAccountPreviewSwitchingAccountDesktopArm.name,
          "new_profile"}});
  }

 private:
  base::test::ScopedFeatureList arm_feature_list_;
};

IN_PROC_BROWSER_TEST_F(AccountSwitchingConfirmationBubbleBrowserTest,
                       InProfileArmContentAndGotItButtonDismisses) {
  SetUpSignedInAccount();
  ExpectAvatarPillExpanded(false);

  base::HistogramTester histogram_tester;
  views::Widget* bubble_widget = ShowConfirmationBubbleAndWait();
  ASSERT_TRUE(bubble_widget);
  EXPECT_TRUE(bubble_widget->IsVisible());
  EXPECT_TRUE(SigninViewController::From(browser())->ShowsOrHasPendingBubble());
  ExpectAvatarPillExpanded(true);
  histogram_tester.ExpectUniqueSample(kConfirmationEventHistogram,
                                      ConfirmationEvent::kShown, 1);

  views::WidgetDelegate* widget_delegate = bubble_widget->widget_delegate();
  ASSERT_TRUE(widget_delegate);
  EXPECT_TRUE(widget_delegate->ShouldShowCloseButton());
  EXPECT_EQ(widget_delegate->GetWindowTitle(),
            l10n_util::GetStringFUTF16(
                IDS_ACCOUNT_SWITCHING_IN_PROFILE_CONFIRMATION_BUBBLE_TITLE,
                kPrimaryEmail16));

  views::BubbleDialogDelegate* bubble_delegate =
      widget_delegate->AsBubbleDialogDelegate();
  ASSERT_TRUE(bubble_delegate);
  EXPECT_FALSE(bubble_delegate->ShouldCloseOnDeactivate());
  EXPECT_EQ(bubble_delegate->arrow(), views::BubbleBorder::TOP_RIGHT);

  ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(bubble_widget);
  auto* primary_body = views::AsViewClass<views::Label>(
      views::ElementTrackerViews::GetInstance()->GetUniqueView(
          kAccountSwitchingConfirmationBubblePrimaryBodyElementId, context));
  ASSERT_TRUE(primary_body);
  EXPECT_EQ(primary_body->GetText(),
            l10n_util::GetStringUTF16(
                IDS_ACCOUNT_SWITCHING_IN_PROFILE_CONFIRMATION_BUBBLE_BODY));

  auto* secondary_body = views::AsViewClass<views::Label>(
      views::ElementTrackerViews::GetInstance()->GetUniqueView(
          kAccountSwitchingConfirmationBubbleSecondaryBodyElementId, context));
  ASSERT_TRUE(secondary_body);
  EXPECT_EQ(
      secondary_body->GetText(),
      l10n_util::GetStringUTF16(
          IDS_ACCOUNT_SWITCHING_IN_PROFILE_CONFIRMATION_BUBBLE_RELOAD_NOTICE));

  auto* action_button = views::AsViewClass<views::LabelButton>(
      views::ElementTrackerViews::GetInstance()->GetUniqueView(
          kAccountSwitchingConfirmationBubbleActionButtonElementId, context));
  ASSERT_TRUE(action_button);
  EXPECT_EQ(action_button->GetText(),
            l10n_util::GetStringUTF16(
                IDS_ACCOUNT_SWITCHING_CONFIRMATION_BUBBLE_GOT_IT_BUTTON));

  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  views::test::ButtonTestApi(action_button).NotifyClick(ui::test::TestEvent());
  destroyed_waiter.Wait();

  ExpectAvatarPillExpanded(false);
  EXPECT_FALSE(
      SigninViewController::From(browser())->ShowsOrHasPendingBubble());
  ExpectShownAndOutcome(histogram_tester, ConfirmationEvent::kAcknowledged);
}

IN_PROC_BROWSER_TEST_F(
    AccountSwitchingConfirmationBubbleNewProfileArmBrowserTest,
    NewProfileArmContentAndCloseButtonDismisses) {
  SetUpSignedInAccount();
  ExpectAvatarPillExpanded(false);

  base::HistogramTester histogram_tester;
  views::Widget* bubble_widget = ShowConfirmationBubbleAndWait();
  ASSERT_TRUE(bubble_widget);
  EXPECT_TRUE(bubble_widget->IsVisible());
  EXPECT_TRUE(SigninViewController::From(browser())->ShowsOrHasPendingBubble());
  ExpectAvatarPillExpanded(true);

  views::WidgetDelegate* widget_delegate = bubble_widget->widget_delegate();
  ASSERT_TRUE(widget_delegate);
  EXPECT_TRUE(widget_delegate->ShouldShowCloseButton());
  EXPECT_EQ(widget_delegate->GetWindowTitle(),
            l10n_util::GetStringUTF16(
                IDS_ACCOUNT_SWITCHING_NEW_PROFILE_CONFIRMATION_BUBBLE_TITLE));

  views::BubbleDialogDelegate* bubble_delegate =
      widget_delegate->AsBubbleDialogDelegate();
  ASSERT_TRUE(bubble_delegate);
  EXPECT_FALSE(bubble_delegate->ShouldCloseOnDeactivate());
  EXPECT_EQ(bubble_delegate->arrow(), views::BubbleBorder::TOP_RIGHT);

  ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(bubble_widget);
  auto* primary_body = views::AsViewClass<views::Label>(
      views::ElementTrackerViews::GetInstance()->GetUniqueView(
          kAccountSwitchingConfirmationBubblePrimaryBodyElementId, context));
  ASSERT_TRUE(primary_body);
  EXPECT_EQ(primary_body->GetText(),
            l10n_util::GetStringFUTF16(
                IDS_ACCOUNT_SWITCHING_NEW_PROFILE_CONFIRMATION_BUBBLE_BODY,
                kPrimaryEmail16));

  EXPECT_EQ(
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kAccountSwitchingConfirmationBubbleSecondaryBodyElementId, context),
      nullptr);

  auto* action_button = views::AsViewClass<views::LabelButton>(
      views::ElementTrackerViews::GetInstance()->GetUniqueView(
          kAccountSwitchingConfirmationBubbleActionButtonElementId, context));
  ASSERT_TRUE(action_button);
  EXPECT_EQ(action_button->GetText(),
            l10n_util::GetStringUTF16(
                IDS_ACCOUNT_SWITCHING_CONFIRMATION_BUBBLE_GOT_IT_BUTTON));

  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  views::test::ButtonTestApi(action_button).NotifyClick(ui::test::TestEvent());
  destroyed_waiter.Wait();

  ExpectAvatarPillExpanded(false);
  EXPECT_FALSE(
      SigninViewController::From(browser())->ShowsOrHasPendingBubble());
  ExpectShownAndOutcome(histogram_tester, ConfirmationEvent::kAcknowledged);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingConfirmationBubbleBrowserTest,
                       CloseButtonAndEscDismissBubbleAndCollapsePill) {
  SetUpSignedInAccount();

  const struct {
    views::Widget::ClosedReason close_reason;
    ConfirmationEvent expected_event;
  } kCases[] = {
      {views::Widget::ClosedReason::kCloseButtonClicked,
       ConfirmationEvent::kDismissedCloseButton},
      {views::Widget::ClosedReason::kEscKeyPressed,
       ConfirmationEvent::kDismissedEscapeKey},
  };
  for (const auto& test_case : kCases) {
    base::HistogramTester histogram_tester;
    views::Widget* bubble_widget = ShowConfirmationBubbleAndWait();
    ASSERT_TRUE(bubble_widget);
    ExpectAvatarPillExpanded(true);

    views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
    bubble_widget->CloseWithReason(test_case.close_reason);
    destroyed_waiter.Wait();

    ExpectAvatarPillExpanded(false);
    EXPECT_FALSE(
        SigninViewController::From(browser())->ShowsOrHasPendingBubble());
    ExpectShownAndOutcome(histogram_tester, test_case.expected_event);
  }
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingConfirmationBubbleBrowserTest,
                       AvatarPillAccessibilityAndClickDismissesBubble) {
  SetUpSignedInAccount();

  AvatarToolbarButtonInterface* avatar_button = GetAvatarButton();
  ASSERT_TRUE(avatar_button);
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());

  const std::u16string normal_accessibility_label =
      avatar_accessor.GetAccessibilityLabel();
  ASSERT_FALSE(normal_accessibility_label.empty());
  EXPECT_TRUE(
      avatar_accessor.WaitForAccessibilityDescription(std::u16string()));
  ExpectAvatarPillExpanded(false);

  // Verify `SetExplicitButtonState()` does not fire a delayed screen-reader
  // alert announcement, sets the accessible name to the pill text with the
  // normal tooltip as description, and dismisses the bubble without opening the
  // Profile Menu when clicked.
  base::MockCallback<base::OnceCallback<void(std::u16string)>>
      announce_callback;
  EXPECT_CALL(announce_callback, Run).Times(0);
  avatar_button->SetAnnounceCallbackForTesting(announce_callback.Get());

  {
    base::HistogramTester histogram_tester;
    views::Widget* bubble_widget = ShowConfirmationBubbleAndWait();
    ASSERT_TRUE(bubble_widget);
    ExpectAvatarPillExpanded(true);

    const std::u16string pill_text =
        l10n_util::GetStringUTF16(GetExpectedPillMessageId());
    EXPECT_TRUE(avatar_accessor.WaitForAccessibilityLabel(pill_text));
    EXPECT_TRUE(avatar_accessor.WaitForAccessibilityDescription(
        normal_accessibility_label));

    // Wait past `AvatarToolbarButtonInterface::kAccessibilityAnnouncementDelay`
    // (500ms) to verify no delayed alert announcement was posted.
    base::RunLoop announce_wait_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, announce_wait_loop.QuitClosure(), base::Milliseconds(550));
    announce_wait_loop.Run();
    testing::Mock::VerifyAndClearExpectations(&announce_callback);

    views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
    avatar_accessor.Click();
    // Widget is hidden synchronously before deferred deletion, so late Escape
    // presses before `DeleteSoon` runs are safe.
    EXPECT_FALSE(bubble_widget->IsVisible());
    EXPECT_FALSE(
        SigninViewController::From(browser())->ShowsOrHasPendingBubble());
    bubble_widget->CloseWithReason(views::Widget::ClosedReason::kEscKeyPressed);
    destroyed_waiter.Wait();

    ExpectAvatarPillExpanded(false);
    EXPECT_TRUE(
        avatar_accessor.WaitForAccessibilityLabel(normal_accessibility_label));
    EXPECT_TRUE(
        avatar_accessor.WaitForAccessibilityDescription(std::u16string()));
    EXPECT_FALSE(ProfileMenuCoordinator::From(browser())->IsShowing());
    ExpectShownAndOutcome(histogram_tester,
                          ConfirmationEvent::kDismissedAvatarPill);
  }

  // Pressing the expanded pill via accelerator also dismisses the bubble
  // without opening the Profile Menu.
  {
    views::Widget* bubble_widget = ShowConfirmationBubbleAndWait();
    ASSERT_TRUE(bubble_widget);
    ExpectAvatarPillExpanded(true);

    views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
    avatar_button->ButtonPressed(/*is_source_accelerator=*/true);
    destroyed_waiter.Wait();

    ExpectAvatarPillExpanded(false);
    EXPECT_FALSE(ProfileMenuCoordinator::From(browser())->IsShowing());
  }

  // Once the pill has collapsed, clicking the avatar button restores its
  // default action of opening the Profile Menu.
  avatar_accessor.Click();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return ProfileMenuCoordinator::From(browser())->IsShowing(); }));
}

IN_PROC_BROWSER_TEST_F(
    AccountSwitchingConfirmationBubbleNewProfileArmBrowserTest,
    AvatarPillClickDismissesBubbleInNewProfileArm) {
  SetUpSignedInAccount();

  views::Widget* bubble_widget = ShowConfirmationBubbleAndWait();
  ASSERT_TRUE(bubble_widget);
  ExpectAvatarPillExpanded(true);

  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  avatar_accessor.Click();
  destroyed_waiter.Wait();

  ExpectAvatarPillExpanded(false);
  EXPECT_FALSE(ProfileMenuCoordinator::From(browser())->IsShowing());
  EXPECT_FALSE(
      SigninViewController::From(browser())->ShowsOrHasPendingBubble());
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingConfirmationBubbleBrowserTest,
                       ClosesOnAccountInvalidationAndIgnoresUnrelatedChanges) {
  SetUpSignedInAccount();

  auto show_and_verify_closes = [&](auto trigger) {
    base::HistogramTester histogram_tester;
    views::Widget* bubble_widget = ShowConfirmationBubbleAndWait();
    ASSERT_TRUE(bubble_widget);
    ExpectAvatarPillExpanded(true);

    views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
    trigger();
    destroyed_waiter.Wait();
    ExpectAvatarPillExpanded(false, /*expect_empty_when_collapsed=*/false);
    EXPECT_FALSE(
        SigninViewController::From(browser())->ShowsOrHasPendingBubble());
    ExpectShownAndOutcome(histogram_tester,
                          ConfirmationEvent::kClosedAccountInvalidated);
  };

  // Removing an unrelated secondary account and transient errors on the primary
  // account must not close the confirmation bubble.
  {
    views::Widget* bubble_widget = ShowConfirmationBubbleAndWait();
    ASSERT_TRUE(bubble_widget);

    identity_test_env()->RemoveRefreshTokenForAccount(
        secondary_account_.GetAccountId());
    EXPECT_TRUE(bubble_widget->IsVisible());

    identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
        primary_account_.GetAccountId(),
        GoogleServiceAuthError::FromServiceUnavailable("transient"));
    EXPECT_TRUE(bubble_widget->IsVisible());
    ExpectAvatarPillExpanded(true);

    views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
    SigninViewController::From(browser())->CloseBubbleSignin();
    destroyed_waiter.Wait();
    ExpectAvatarPillExpanded(false);
  }
  secondary_account_ =
      identity_test_env()->MakeAccountAvailable(kSecondaryEmail);
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      primary_account_.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());

  // Persistent auth error on the primary account closes the bubble.
  show_and_verify_closes([&]() {
    identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
        primary_account_.GetAccountId(),
        GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
            GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));
  });
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      primary_account_.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());

  // Switching primary account to another account closes the bubble.
  show_and_verify_closes([&]() {
    auto* mutator = identity_manager()->GetPrimaryAccountMutator();
    ASSERT_TRUE(mutator);
    ASSERT_TRUE(mutator->RemovePrimaryAccountButKeepTokens(
        signin_metrics::ProfileSignout::kSignoutForAccountSwitching));
    ASSERT_EQ(
        mutator->SetPrimaryAccount(
            secondary_account_.GetAccountId(), signin::ConsentLevel::kSignin,
            signin_metrics::AccessPoint::kProfileMenuSwitchAccount),
        signin::PrimaryAccountMutator::PrimaryAccountError::kNoError);
  });

  // Clearing the primary account closes the bubble.
  show_and_verify_closes([&]() { identity_test_env()->ClearPrimaryAccount(); });

  // Removing the primary account's refresh token closes the bubble.
  primary_account_ = identity_test_env()->MakePrimaryAccountAvailable(
      kPrimaryEmail, signin::ConsentLevel::kSignin);
  show_and_verify_closes([&]() {
    identity_test_env()->RemoveRefreshTokenForAccount(
        primary_account_.GetAccountId());
  });
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingConfirmationBubbleBrowserTest,
                       NoOpWhenSignedOutOrPersistentAuthError) {
  views::AnyWidgetObserver widget_observer(views::test::AnyWidgetTestPasskey{});
  bool bubble_shown = false;
  widget_observer.set_shown_callback(
      base::BindLambdaForTesting([&](views::Widget* widget) {
        if (widget->GetName() == kConfirmationBubbleWidgetName) {
          bubble_shown = true;
        }
      }));

  // Signed out.
  base::HistogramTester histogram_tester;
  SigninViewController::From(browser())->ShowAccountSwitchingConfirmationBubble(
      AccountInfo());
  EXPECT_FALSE(
      SigninViewController::From(browser())->ShowsOrHasPendingBubble());
  EXPECT_FALSE(bubble_shown);
  histogram_tester.ExpectUniqueSample(kConfirmationEventHistogram,
                                      ConfirmationEvent::kNotDisplayed, 1);

  // Persistent auth error on primary account.
  SetUpSignedInAccount();
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      primary_account_.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));
  SigninViewController::From(browser())->ShowAccountSwitchingConfirmationBubble(
      AccountInfo());
  EXPECT_FALSE(
      SigninViewController::From(browser())->ShowsOrHasPendingBubble());
  EXPECT_FALSE(bubble_shown);
  histogram_tester.ExpectUniqueSample(kConfirmationEventHistogram,
                                      ConfirmationEvent::kNotDisplayed, 2);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingConfirmationBubbleBrowserTest,
                       CloseNowAndBrowserCloseCleanUpState) {
  SetUpSignedInAccount();

  // `Widget::CloseNow()` destroys the delegate before invoking
  // `override_close_` and must still notify `SigninViewController` to clear
  // `bubble_widget_`.
  {
    base::HistogramTester histogram_tester;
    views::Widget* bubble_widget = ShowConfirmationBubbleAndWait();
    ASSERT_TRUE(bubble_widget);
    ExpectAvatarPillExpanded(true);
    EXPECT_TRUE(
        SigninViewController::From(browser())->ShowsOrHasPendingBubble());

    bubble_widget->CloseNow();
    EXPECT_FALSE(
        SigninViewController::From(browser())->ShowsOrHasPendingBubble());
    ExpectAvatarPillExpanded(false);
    ExpectShownAndOutcome(histogram_tester, ConfirmationEvent::kIgnored);
  }

  // Closing the browser window while the confirmation bubble is open tears down
  // cleanly.
  base::HistogramTester histogram_tester;
  views::Widget* bubble_widget = ShowConfirmationBubbleAndWait();
  ASSERT_TRUE(bubble_widget);
  ExpectAvatarPillExpanded(true);

  BrowserWindowInterface* other_browser = CreateBrowser(GetProfile());
  ASSERT_TRUE(other_browser);
  CloseBrowserSynchronously(browser());
  ExpectShownAndOutcome(histogram_tester, ConfirmationEvent::kIgnored);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingConfirmationBubbleBrowserTest,
                       AccountSwitchingSigninDoesNotShowMakingChromeYours) {
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  ASSERT_TRUE(avatar_accessor.WaitForState(AvatarToolbarButtonState::kNormal));
  ASSERT_TRUE(avatar_accessor.WaitForText(std::u16string()));

  // Signing in via `AccessPoint::kAccountSwitchingPromo` must not show the
  // generic "Making Chrome yours" pill before the confirmation bubble appears.
  AccountInfo account =
      identity_test_env()->MakeAccountAvailable(kPrimaryEmail);
  auto* mutator = identity_manager()->GetPrimaryAccountMutator();
  ASSERT_TRUE(mutator);
  ASSERT_EQ(mutator->SetPrimaryAccount(
                account.GetAccountId(), signin::ConsentLevel::kSignin,
                signin_metrics::AccessPoint::kAccountSwitchingPromo),
            signin::PrimaryAccountMutator::PrimaryAccountError::kNoError);
  EXPECT_EQ(avatar_accessor.GetState(), AvatarToolbarButtonState::kNormal);
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));

  // Showing and dismissing the confirmation bubble aligns the pill to the
  // confirmation dialog and collapses back to normal.
  {
    views::Widget* bubble_widget = ShowConfirmationBubbleAndWait();
    ASSERT_TRUE(bubble_widget);
    ExpectAvatarPillExpanded(true);

    views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
    SigninViewController::From(browser())->CloseBubbleSignin();
    destroyed_waiter.Wait();
    ExpectAvatarPillExpanded(false);
    EXPECT_EQ(avatar_accessor.GetState(), AvatarToolbarButtonState::kNormal);
  }

  // Signing in via `AccessPoint::kAccountSwitchingPromo` before a new profile's
  // browser window opens must not show "Making Chrome yours" or the greeting
  // pill when the window opens.
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  ASSERT_TRUE(profile_manager);
  Profile& new_profile = profiles::testing::CreateProfileSync(
      profile_manager, profile_manager->GenerateNextProfileDirectoryPath());
  signin::IdentityManager* new_identity_manager =
      IdentityManagerFactory::GetForProfile(&new_profile);
  ASSERT_TRUE(new_identity_manager);
  AccountInfo new_account =
      signin::MakeAccountAvailable(new_identity_manager, kSecondaryEmail);
  ASSERT_EQ(new_identity_manager->GetPrimaryAccountMutator()->SetPrimaryAccount(
                new_account.GetAccountId(), signin::ConsentLevel::kSignin,
                signin_metrics::AccessPoint::kAccountSwitchingPromo),
            signin::PrimaryAccountMutator::PrimaryAccountError::kNoError);

  BrowserWindowInterface* new_browser = CreateBrowser(&new_profile);
  ASSERT_TRUE(new_browser);
  {
    AvatarToolbarButtonTestAccessor new_avatar_accessor(new_browser);
    EXPECT_EQ(new_avatar_accessor.GetState(),
              AvatarToolbarButtonState::kNormal);
    EXPECT_TRUE(new_avatar_accessor.WaitForText(std::u16string()));
  }
  CloseBrowserSynchronously(new_browser);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingConfirmationBubbleBrowserTest,
                       NoOpWhenAvatarButtonOrToolbarIsHidden) {
  SetUpSignedInAccount();

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view);
  ToolbarView* toolbar = browser_view->toolbar();
  ASSERT_TRUE(toolbar);
  AvatarToolbarButton* avatar_view = toolbar->avatar_toolbar_button();
  if (!avatar_view) {
    GTEST_SKIP() << "Views AvatarToolbarButton is not active.";
  }

  views::AnyWidgetObserver widget_observer(views::test::AnyWidgetTestPasskey{});
  bool bubble_shown = false;
  widget_observer.set_shown_callback(
      base::BindLambdaForTesting([&](views::Widget* widget) {
        if (widget->GetName() == kConfirmationBubbleWidgetName) {
          bubble_shown = true;
        }
      }));

  // Hidden avatar button: `RunWhenVisible()` falls back to the parent container
  // view, so no confirmation bubble or pill should be shown.
  base::HistogramTester histogram_tester;
  avatar_view->SetVisible(false);
  SigninViewController::From(browser())->ShowAccountSwitchingConfirmationBubble(
      AccountInfo());
  EXPECT_FALSE(
      SigninViewController::From(browser())->ShowsOrHasPendingBubble());
  EXPECT_FALSE(bubble_shown);
  EXPECT_FALSE(GetAvatarButton()->HasExplicitButtonState());
  histogram_tester.ExpectUniqueSample(kConfirmationEventHistogram,
                                      ConfirmationEvent::kNotDisplayed, 1);
  avatar_view->SetVisible(true);

  // Visible avatar button inside a hidden toolbar (`!IsDrawn()`): no
  // confirmation bubble or pill should be shown.
  toolbar->SetVisible(false);
  ASSERT_TRUE(avatar_view->GetVisible());
  ASSERT_FALSE(avatar_view->IsDrawn());
  SigninViewController::From(browser())->ShowAccountSwitchingConfirmationBubble(
      AccountInfo());
  EXPECT_FALSE(
      SigninViewController::From(browser())->ShowsOrHasPendingBubble());
  EXPECT_FALSE(bubble_shown);
  EXPECT_FALSE(GetAvatarButton()->HasExplicitButtonState());
  histogram_tester.ExpectUniqueSample(kConfirmationEventHistogram,
                                      ConfirmationEvent::kNotDisplayed, 2);
  toolbar->SetVisible(true);
}

IN_PROC_BROWSER_TEST_F(AccountSwitchingConfirmationBubbleBrowserTest,
                       InProfileArmHasNoIllustrationAndStyledTitle) {
  SetUpSignedInAccount();

  views::Widget* bubble_widget = ShowConfirmationBubbleAndWait();
  ASSERT_TRUE(bubble_widget);

  views::BubbleDialogDelegate* bubble_delegate =
      bubble_widget->widget_delegate()->AsBubbleDialogDelegate();
  ASSERT_TRUE(bubble_delegate);
  views::BubbleFrameView* frame_view = bubble_delegate->GetBubbleFrameView();
  ASSERT_TRUE(frame_view);
  auto* title_label = views::AsViewClass<views::Label>(frame_view->title());
  ASSERT_TRUE(title_label);
  EXPECT_TRUE(title_label->GetAllowCharacterBreak());

  ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(bubble_widget);
  EXPECT_EQ(
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kAccountSwitchingConfirmationBubbleIllustrationElementId, context),
      nullptr);
}

IN_PROC_BROWSER_TEST_F(
    AccountSwitchingConfirmationBubbleNewProfileArmBrowserTest,
    NewProfileArmShowsIllustrationWithPreviousAccountAndColors) {
  SetUpSignedInAccount();

  if (ProfileAttributesEntry* entry =
          g_browser_process->profile_manager()
              ->GetProfileAttributesStorage()
              .GetProfileAttributesWithPath(GetProfile()->GetPath())) {
    entry->SetProfileThemeColors(ProfileThemeColors{
        .profile_highlight_color = SkColorSetRGB(0xD2, 0xE3, 0xFC),
        .default_avatar_fill_color = SkColorSetRGB(0xD2, 0xE3, 0xFC),
        .default_avatar_stroke_color = SK_ColorWHITE,
    });
  }

  const AccountInfo previous_account =
      AccountInfo::Builder(GaiaId("previous_gaia_id"), "previous@gmail.com")
          .SetAvatarImage(gfx::test::CreateImage(64, 64))
          .Build();

  views::Widget* bubble_widget =
      ShowConfirmationBubbleAndWait(previous_account);
  ASSERT_TRUE(bubble_widget);

  ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(bubble_widget);
  views::View* illustration =
      views::ElementTrackerViews::GetInstance()->GetUniqueView(
          kAccountSwitchingConfirmationBubbleIllustrationElementId, context);
  ASSERT_TRUE(illustration);
  EXPECT_TRUE(illustration->GetVisible());
  EXPECT_EQ(illustration->GetPreferredSize().height(), 108);
  EXPECT_FALSE(illustration->bounds().IsEmpty());
  EXPECT_TRUE(illustration->GetViewAccessibility().GetIsIgnored());

  // Simulate async account avatar arrival while the bubble is open.
  signin::SimulateAccountImageFetch(
      identity_manager(), primary_account_.GetAccountId(),
      "https://example.com/avatar.png", gfx::test::CreateImage(64, 64));
  EXPECT_TRUE(bubble_widget->IsVisible());
}

}  // namespace
