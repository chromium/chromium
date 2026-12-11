// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>

#include "base/test/scoped_feature_list.h"
#include "chrome/browser/signin/signin_browser_test_base.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/profiles/avatar_toolbar_button_state_manager.h"
#include "chrome/browser/ui/views/profiles/profile_menu_coordinator.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/test/widget_activation_waiter.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"

namespace {

constexpr char kConfirmationBubbleWidgetName[] =
    "AccountSwitchingConfirmationBubbleViews";
constexpr char kPrimaryEmail[] = "switched@gmail.com";

class AccountSwitchingConfirmationBubbleInteractiveUiTest
    : public SigninBrowserTestBase,
      public testing::WithParamInterface<
          switches::AccountPreviewSwitchingAccountDesktopArm> {
 public:
  AccountSwitchingConfirmationBubbleInteractiveUiTest() {
    const std::string arm_value =
        GetParam() ==
                switches::AccountPreviewSwitchingAccountDesktopArm::kNewProfile
            ? "new_profile"
            : "in_profile_switch";
    feature_list_.InitWithFeaturesAndParameters(
        {{switches::kEnableAccountPreviewData, {}},
         {switches::kEnableAccountPreviewSwitchingAccount,
          {{switches::kAccountPreviewSwitchingAccountDesktopArm.name,
            arm_value}}}},
        {});
  }

  ~AccountSwitchingConfirmationBubbleInteractiveUiTest() override = default;

  void SetUpOnMainThread() override {
    SigninBrowserTestBase::SetUpOnMainThread();
    ASSERT_TRUE(ui_test_utils::ShowAndFocusNativeWindow(
        browser()->GetWindow()->GetNativeWindow()));
    WaitForInitialWebUIToolbar(browser());
  }

  void SetUpSignedInAccount() {
    identity_test_env()->MakePrimaryAccountAvailable(
        kPrimaryEmail, signin::ConsentLevel::kSignin);
    AvatarToolbarButtonInterface* avatar_button = GetAvatarButton();
    ASSERT_TRUE(avatar_button);
    AvatarToolbarButtonTestAccessor avatar_accessor(browser());
    if (avatar_accessor.GetState() != AvatarToolbarButtonState::kNormal) {
      avatar_button->ClearActiveStateForTesting();
    }
    ASSERT_TRUE(
        avatar_accessor.WaitForState(AvatarToolbarButtonState::kNormal));
    ASSERT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  }

  AvatarToolbarButtonInterface* GetAvatarButton() {
    ToolbarButtonProvider* provider = ToolbarButtonProvider::From(browser());
    return provider ? provider->GetAvatarToolbarButtonInterface() : nullptr;
  }

  std::u16string GetExpectedPillText() const {
    return l10n_util::GetStringUTF16(
        GetParam() ==
                switches::AccountPreviewSwitchingAccountDesktopArm::kNewProfile
            ? IDS_AVATAR_BUTTON_PROFILE_CREATED
            : IDS_AVATAR_BUTTON_ACCOUNT_SWITCHED);
  }

  views::Widget* ShowConfirmationBubbleAndWaitForActive() {
    views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                         kConfirmationBubbleWidgetName);
    SigninViewController::From(browser())
        ->ShowAccountSwitchingConfirmationBubble(AccountInfo());
    views::Widget* bubble_widget = waiter.WaitIfNeededAndGet();
    EXPECT_TRUE(bubble_widget);
    if (bubble_widget && bubble_widget->CanActivate()) {
      views::test::WaitForWidgetActive(bubble_widget, /*active=*/true);
    }
    return bubble_widget;
  }

 private:
  gfx::ScopedAnimationDurationScaleMode zero_duration_mode_{
      gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION};
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(AccountSwitchingConfirmationBubbleInteractiveUiTest,
                       StaysOpenOnFocusLossAndDismissesOnPillClick) {
  SetUpSignedInAccount();

  views::Widget* bubble_widget = ShowConfirmationBubbleAndWaitForActive();
  ASSERT_TRUE(bubble_widget);

  AvatarToolbarButtonInterface* avatar_button = GetAvatarButton();
  ASSERT_TRUE(avatar_button);
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  EXPECT_TRUE(avatar_button->HasExplicitButtonState());
  EXPECT_TRUE(avatar_accessor.WaitForText(GetExpectedPillText()));

  // Activating the browser window moves focus away from the confirmation
  // bubble; the bubble and expanded pill must remain visible.
  views::Widget* browser_widget =
      BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
  ASSERT_TRUE(browser_widget);
  browser_widget->Activate();
  views::test::WaitForWidgetActive(browser_widget, /*active=*/true);
  views::test::WaitForWidgetActive(bubble_widget, /*active=*/false);

  EXPECT_FALSE(bubble_widget->IsClosed());
  EXPECT_TRUE(bubble_widget->IsVisible());
  EXPECT_TRUE(SigninViewController::From(browser())->ShowsOrHasPendingBubble());
  EXPECT_TRUE(avatar_button->HasExplicitButtonState());
  EXPECT_TRUE(avatar_accessor.WaitForText(GetExpectedPillText()));

  // Clicking the expanded avatar pill dismisses the confirmation bubble and
  // collapses the pill without opening the Profile Menu.
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  avatar_accessor.Click();
  destroyed_waiter.Wait();

  EXPECT_FALSE(avatar_button->HasExplicitButtonState());
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  EXPECT_FALSE(
      SigninViewController::From(browser())->ShowsOrHasPendingBubble());
  EXPECT_FALSE(ProfileMenuCoordinator::From(browser())->IsShowing());
}

IN_PROC_BROWSER_TEST_P(AccountSwitchingConfirmationBubbleInteractiveUiTest,
                       DismissesOnEscapeKeyPress) {
  SetUpSignedInAccount();

  views::Widget* bubble_widget = ShowConfirmationBubbleAndWaitForActive();
  ASSERT_TRUE(bubble_widget);

  AvatarToolbarButtonInterface* avatar_button = GetAvatarButton();
  ASSERT_TRUE(avatar_button);
  AvatarToolbarButtonTestAccessor avatar_accessor(browser());
  EXPECT_TRUE(avatar_button->HasExplicitButtonState());
  EXPECT_TRUE(avatar_accessor.WaitForText(GetExpectedPillText()));

  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  ASSERT_TRUE(ui_test_utils::SendKeyPressToWindowSync(
      bubble_widget->GetNativeWindow(), ui::VKEY_ESCAPE, /*control=*/false,
      /*shift=*/false, /*alt=*/false, /*command=*/false));
  destroyed_waiter.Wait();

  EXPECT_FALSE(avatar_button->HasExplicitButtonState());
  EXPECT_TRUE(avatar_accessor.WaitForText(std::u16string()));
  EXPECT_FALSE(
      SigninViewController::From(browser())->ShowsOrHasPendingBubble());
}

INSTANTIATE_TEST_SUITE_P(
    ,
    AccountSwitchingConfirmationBubbleInteractiveUiTest,
    testing::Values(
        switches::AccountPreviewSwitchingAccountDesktopArm::kInProfileSwitch,
        switches::AccountPreviewSwitchingAccountDesktopArm::kNewProfile),
    [](const testing::TestParamInfo<
        switches::AccountPreviewSwitchingAccountDesktopArm>& info) {
      return info.param == switches::AccountPreviewSwitchingAccountDesktopArm::
                               kNewProfile
                 ? "NewProfile"
                 : "InProfile";
    });

}  // namespace
