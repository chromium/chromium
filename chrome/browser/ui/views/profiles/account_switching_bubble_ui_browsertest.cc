// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/auto_reset.h"
#include "base/functional/callback_helpers.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/signin/account_switching_manager.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/signin/account_switching_bubble.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/profiles/avatar_toolbar_button_state_manager.h"
#include "chrome/browser/ui/views/profiles/profiles_pixel_test_utils.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync/protocol/sync_enums.pb.h"
#include "content/public/test/browser_test.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"

namespace {

constexpr char kBubbleWidgetName[] = "AccountSwitchingBubbleViews";

struct AccountSwitchingBubblePixelTestParam {
  PixelTestParam pixel_test_param;
  bool use_new_profile_arm = false;
  bool long_email_and_missing_name = false;
};

std::string ParamToTestSuffix(
    const testing::TestParamInfo<AccountSwitchingBubblePixelTestParam>& info) {
  return info.param.pixel_test_param.test_suffix;
}

class AccountSwitchingBubbleUIPixelTest
    : public ProfilesPixelTestBaseT<DialogBrowserTest>,
      public testing::WithParamInterface<AccountSwitchingBubblePixelTestParam> {
 public:
  AccountSwitchingBubbleUIPixelTest()
      : ProfilesPixelTestBaseT<DialogBrowserTest>(GetParam().pixel_test_param) {
    base::FieldTrialParams switching_params;
    if (GetParam().use_new_profile_arm) {
      switching_params[switches::kAccountPreviewSwitchingAccountDesktopArm
                           .name] = "new_profile";
    }
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{switches::kEnableAccountPreviewData, {}},
         {switches::kEnableAccountPreviewSwitchingAccount, switching_params}},
        {});
  }

  ~AccountSwitchingBubbleUIPixelTest() override = default;

  void TearDownOnMainThread() override {
    close_handle_.RunAndReset();
    ProfilesPixelTestBaseT<DialogBrowserTest>::TearDownOnMainThread();
  }

  void ShowUi(const std::string& name) override {
    views::Widget* browser_widget =
        BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
    if (!browser_widget->IsVisible()) {
      views::test::WidgetVisibleWaiter(browser_widget).Wait();
    }

    AccountInfo primary_account =
        identity_test_env()->MakePrimaryAccountAvailable(
            "camille.c.walsh@gmail.com", signin::ConsentLevel::kSignin);
    AccountInfo target_account = identity_test_env()->MakeAccountAvailable(
        GetParam().long_email_and_missing_name
            ? "camille.c.walsh.very.long.email.address@gmail.com"
            : "camille.c.walsh2@gmail.com");

    if (!GetParam().long_email_and_missing_name) {
      primary_account =
          AccountInfo::Builder(primary_account)
              .SetFullName("Camille Walsh")
              .SetGivenName("Camille")
              .SetAvatarImage(gfx::test::CreateImage(64, 64, SK_ColorCYAN))
              .Build();
    }
    target_account =
        AccountInfo::Builder(target_account)
            .SetFullName("Camille Walsh")
            .SetGivenName("Camille")
            .SetAvatarImage(gfx::test::CreateImage(64, 64, SK_ColorMAGENTA))
            .Build();
    identity_test_env()->UpdateAccountInfoForAccount(primary_account);
    identity_test_env()->UpdateAccountInfoForAccount(target_account);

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

    AccountSwitchingBubbleData bubble_data;
    bubble_data.primary.account_info = primary_account;
    bubble_data.target.account_info = target_account;
    if (GetParam().long_email_and_missing_name) {
      bubble_data.primary.passwords_count = 0;
      bubble_data.primary.bookmarks_count = 0;
      bubble_data.primary.autofill_count = 0;
      bubble_data.target.passwords_count = 1234;
      bubble_data.target.bookmarks_count = 56;
      bubble_data.target.autofill_count = 0;
      bubble_data.target_preference.gaia_id = target_account.GetGaiaId();
      bubble_data.target_preference.other_device_info.form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_TABLET;
    } else {
      bubble_data.primary.passwords_count = 1;
      bubble_data.primary.bookmarks_count = 5;
      bubble_data.primary.autofill_count = 2;
      bubble_data.target.passwords_count = 36;
      bubble_data.target.bookmarks_count = 124;
      bubble_data.target.autofill_count = 15;
      bubble_data.target_preference.gaia_id = target_account.GetGaiaId();
      bubble_data.target_preference.other_device_info.form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE;
    }

    views::NamedWidgetShownWaiter widget_waiter(
        views::test::AnyWidgetTestPasskey{}, kBubbleWidgetName);
    close_handle_ =
        SigninViewController::From(browser())->ShowAccountSwitchingBubble(
            bubble_data, base::DoNothing());
    views::Widget* widget = widget_waiter.WaitIfNeededAndGet();
    ASSERT_TRUE(widget);
  }

 private:
  gfx::ScopedAnimationDurationScaleMode zero_duration_mode_{
      gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION};
  base::AutoReset<std::optional<base::TimeDelta>> startup_delay_override_{
      signin::AccountSwitchingManager::SetStartupEvaluationDelayForTesting(
          base::Days(1))};
  base::test::ScopedFeatureList scoped_feature_list_;
  base::ScopedClosureRunner close_handle_;
};

IN_PROC_BROWSER_TEST_P(AccountSwitchingBubbleUIPixelTest, InvokeUi_default) {
  ShowAndVerifyUi();
}

INSTANTIATE_TEST_SUITE_P(
    ,
    AccountSwitchingBubbleUIPixelTest,
    testing::ValuesIn(std::vector<AccountSwitchingBubblePixelTestParam>{
        {.pixel_test_param = {.test_suffix = "Regular"}},
        {.pixel_test_param = {.test_suffix = "DarkTheme",
                              .use_dark_theme = true}},
        {.pixel_test_param = {.test_suffix = "Rtl",
                              .use_right_to_left_language = true}},
        {.pixel_test_param = {.test_suffix = "NewProfileArm"},
         .use_new_profile_arm = true},
        {.pixel_test_param = {.test_suffix = "LongEmailAndMissingName"},
         .long_email_and_missing_name = true},
    }),
    &ParamToTestSuffix);

}  // namespace
