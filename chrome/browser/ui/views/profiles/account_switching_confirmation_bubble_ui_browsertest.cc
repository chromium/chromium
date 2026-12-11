// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <vector>

#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/signin/account_switching_confirmation_bubble.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/profiles/avatar_toolbar_button_state_manager.h"
#include "chrome/browser/ui/views/profiles/profiles_pixel_test_utils.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/grit/generated_resources.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "content/public/test/browser_test.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"

namespace {

constexpr char kConfirmationBubbleWidgetName[] =
    "AccountSwitchingConfirmationBubbleViews";

struct ConfirmationBubblePixelTestParam {
  PixelTestParam pixel_test_param;
  bool use_new_profile_arm = false;
};

std::string ParamToTestSuffix(
    const testing::TestParamInfo<ConfirmationBubblePixelTestParam>& info) {
  return info.param.pixel_test_param.test_suffix;
}

}  // namespace

class AccountSwitchingConfirmationBubbleUIPixelTest
    : public ProfilesPixelTestBaseT<DialogBrowserTest>,
      public testing::WithParamInterface<ConfirmationBubblePixelTestParam> {
 public:
  AccountSwitchingConfirmationBubbleUIPixelTest()
      : ProfilesPixelTestBaseT<DialogBrowserTest>(GetParam().pixel_test_param) {
    const std::string arm_value =
        GetParam().use_new_profile_arm ? "new_profile" : "in_profile_switch";
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{switches::kEnableAccountPreviewData, {}},
         {switches::kEnableAccountPreviewSwitchingAccount,
          {{switches::kAccountPreviewSwitchingAccountDesktopArm.name,
            arm_value}}}},
        {});
  }

  ~AccountSwitchingConfirmationBubbleUIPixelTest() override = default;

  void ShowUi(const std::string& name) override {
    views::Widget* browser_widget =
        BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
    if (!browser_widget->IsVisible()) {
      views::test::WidgetVisibleWaiter(browser_widget).Wait();
    }

    SignInWithAccount();

    AvatarToolbarButtonInterface* avatar_button =
        ToolbarButtonProvider::From(browser())
            ->GetAvatarToolbarButtonInterface();
    ASSERT_TRUE(avatar_button);
    AvatarToolbarButtonTestAccessor avatar_accessor(browser());
    if (avatar_accessor.GetState() != AvatarToolbarButtonState::kNormal) {
      avatar_button->ClearActiveStateForTesting();
    }
    ASSERT_TRUE(
        avatar_accessor.WaitForState(AvatarToolbarButtonState::kNormal));

    AccountInfo previous_account;
    if (GetParam().use_new_profile_arm) {
      previous_account =
          AccountInfo::Builder(GaiaId("previous_gaia_id"), "previous@gmail.com")
              .SetAvatarImage(
                  gfx::test::CreateImage(64, SkColorSetRGB(0x1A, 0x73, 0xE8)))
              .Build();
    }

    views::NamedWidgetShownWaiter widget_waiter(
        views::test::AnyWidgetTestPasskey{}, kConfirmationBubbleWidgetName);
    SigninViewController::From(browser())
        ->ShowAccountSwitchingConfirmationBubble(previous_account);
    views::Widget* widget = widget_waiter.WaitIfNeededAndGet();
    ASSERT_TRUE(widget);

    const int expected_pill_id = GetParam().use_new_profile_arm
                                     ? IDS_AVATAR_BUTTON_PROFILE_CREATED
                                     : IDS_AVATAR_BUTTON_ACCOUNT_SWITCHED;
    EXPECT_TRUE(avatar_button->HasExplicitButtonState());
    EXPECT_TRUE(avatar_accessor.WaitForText(
        l10n_util::GetStringUTF16(expected_pill_id)));
  }

 private:
  gfx::ScopedAnimationDurationScaleMode zero_duration_mode_{
      gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION};
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(AccountSwitchingConfirmationBubbleUIPixelTest,
                       InvokeUi_default) {
  ShowAndVerifyUi();
}

INSTANTIATE_TEST_SUITE_P(
    ,
    AccountSwitchingConfirmationBubbleUIPixelTest,
    testing::ValuesIn(std::vector<ConfirmationBubblePixelTestParam>{
        {.pixel_test_param = {.test_suffix = "InProfileRegular"},
         .use_new_profile_arm = false},
        {.pixel_test_param = {.test_suffix = "InProfileDarkTheme",
                              .use_dark_theme = true},
         .use_new_profile_arm = false},
        {.pixel_test_param = {.test_suffix = "InProfileRtl",
                              .use_right_to_left_language = true},
         .use_new_profile_arm = false},
        {.pixel_test_param = {.test_suffix = "NewProfileRegular"},
         .use_new_profile_arm = true},
        {.pixel_test_param = {.test_suffix = "NewProfileDarkTheme",
                              .use_dark_theme = true},
         .use_new_profile_arm = true},
        {.pixel_test_param = {.test_suffix = "NewProfileRtl",
                              .use_right_to_left_language = true},
         .use_new_profile_arm = true},
    }),
    &ParamToTestSuffix);
