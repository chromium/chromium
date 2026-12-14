// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/auto_reset.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/signin/account_switching_manager.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/profiles/profiles_pixel_test_utils.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/fake_device_info_sync_service.h"
#include "components/sync_device_info/fake_device_info_tracker.h"
#include "components/sync_device_info/test_device_info_builder.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"

namespace {

struct SwitchBackConfirmationDialogPixelTestParam {
  PixelTestParam pixel_test_param;
  bool use_long_emails = false;
};

std::string ParamToTestSuffix(
    const testing::TestParamInfo<SwitchBackConfirmationDialogPixelTestParam>&
        info) {
  return info.param.pixel_test_param.test_suffix;
}

class AccountSwitchingSwitchBackConfirmationDialogUIPixelTest
    : public ProfilesPixelTestBaseT<DialogBrowserTest>,
      public testing::WithParamInterface<
          SwitchBackConfirmationDialogPixelTestParam> {
 public:
  AccountSwitchingSwitchBackConfirmationDialogUIPixelTest()
      : ProfilesPixelTestBaseT<DialogBrowserTest>(GetParam().pixel_test_param) {
    scoped_feature_list_.InitWithFeatures(
        {switches::kEnableAccountPreviewData,
         switches::kEnableAccountPreviewSwitchingAccount},
        {});
  }

  ~AccountSwitchingSwitchBackConfirmationDialogUIPixelTest() override = default;

  void OnWillCreateBrowserContextServices(
      content::BrowserContext* context) override {
    ProfilesPixelTestBaseT<
        DialogBrowserTest>::OnWillCreateBrowserContextServices(context);
    DeviceInfoSyncServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          auto service = std::make_unique<syncer::FakeDeviceInfoSyncService>();
          service->GetDeviceInfoTracker()->Add(
              syncer::TestDeviceInfoBuilder(
                  syncer::DeviceInfo::OsType::kAndroid)
                  .WithGuid("remote_guid")
                  .WithFormFactor(syncer::DeviceInfo::FormFactor::kPhone)
                  .WithLastUpdatedTimestamp(base::Time::Now())
                  .Build());
          return service;
        }));
    // SyncService override is required when overriding DeviceInfoSyncService.
    SyncServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          return std::make_unique<syncer::TestSyncService>();
        }));
  }

  void ShowUi(const std::string& name) override {
    views::Widget* browser_widget =
        BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
    if (!browser_widget->IsVisible()) {
      views::test::WidgetVisibleWaiter(browser_widget).Wait();
    }

    const std::string current_email =
        GetParam().use_long_emails
            ? "camille.c.walsh.very.long.current.email.address@gmail.com"
            : "camille.c.walsh2@gmail.com";
    const std::string target_email =
        GetParam().use_long_emails
            ? "camille.c.walsh.very.long.target.email.address@gmail.com"
            : "camille.c.walsh@gmail.com";

    identity_test_env()->MakePrimaryAccountAvailable(
        current_email, signin::ConsentLevel::kSignin);
    AccountInfo target_account =
        identity_test_env()->MakeAccountAvailable(target_email);

    static constexpr char kDialogWidgetName[] =
        "AccountSwitchingSwitchBackConfirmationDialogViews";
    views::NamedWidgetShownWaiter widget_waiter(
        views::test::AnyWidgetTestPasskey{}, kDialogWidgetName);
    SigninViewController::From(browser())
        ->ShowAccountSwitchingSwitchBackConfirmationDialog(
            target_account.GetCoreAccountInfo(), base::DoNothing());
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
};

IN_PROC_BROWSER_TEST_P(AccountSwitchingSwitchBackConfirmationDialogUIPixelTest,
                       InvokeUi_default) {
  ShowAndVerifyUi();
}

INSTANTIATE_TEST_SUITE_P(
    ,
    AccountSwitchingSwitchBackConfirmationDialogUIPixelTest,
    testing::ValuesIn(std::vector<SwitchBackConfirmationDialogPixelTestParam>{
        {.pixel_test_param = {.test_suffix = "Regular"}},
        {.pixel_test_param = {.test_suffix = "DarkTheme",
                              .use_dark_theme = true}},
        {.pixel_test_param = {.test_suffix = "Rtl",
                              .use_right_to_left_language = true}},
        {.pixel_test_param = {.test_suffix = "LongEmails"},
         .use_long_emails = true},
    }),
    &ParamToTestSuffix);

}  // namespace
