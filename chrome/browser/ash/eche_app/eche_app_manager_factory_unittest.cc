// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/eche_app/eche_app_manager_factory.h"

#include <map>
#include <memory>
#include <optional>
#include <string>

#include "ash/constants/ash_features.h"
#include "ash/public/cpp/ash_web_view.h"
#include "ash/system/eche/eche_tray.h"
#include "ash/system/phonehub/phone_hub_tray.h"
#include "ash/system/status_area_widget_test_helper.h"
#include "ash/system/tray/tray_bubble_wrapper.h"
#include "ash/test/test_ash_web_view_factory.h"
#include "ash/webui/eche_app_ui/apps_launch_info_provider.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_split.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/test/base/chrome_ash_test_base.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "url/gurl.h"

namespace ash {
namespace eche_app {

class EcheAppManagerFactoryTest : public ChromeAshTestBase {
 protected:
  EcheAppManagerFactoryTest() {
    profile_manager_ = std::make_unique<TestingProfileManager>(
        TestingBrowserProcess::GetGlobal());
    if (profile_manager_->SetUp()) {
      profile_ = profile_manager_->CreateTestingProfile("testing_profile");
    }
  }
  ~EcheAppManagerFactoryTest() override = default;
  EcheAppManagerFactoryTest(const EcheAppManagerFactoryTest&) = delete;
  EcheAppManagerFactoryTest& operator=(const EcheAppManagerFactoryTest&) =
      delete;

  // ChromeAshTestBase::
  void SetUpInitParams(AshTestHelper::InitParams& init_params) override {
    ChromeAshTestBase::SetUpInitParams(init_params);
    // TODO(crbug.com/473653626): Migrate to AshTestHelper::LogIn().
    // UserManager is initialized before AshTestHelper::SetUp(), so
    // UserSessionTestEnvironment is not available.
    init_params.use_legacy_login = true;
  }

  void SetUp() override {
    DCHECK(profile_);
    DCHECK(test_web_view_factory_.get());
    ChromeAshTestBase::SetUp();
    connection_handler_ = std::make_unique<EcheConnectionStatusHandler>();
    apps_launch_info_provider_ =
        std::make_unique<AppsLaunchInfoProvider>(connection_handler_.get());
    apps_launch_info_provider_->SetAppLaunchInfo(
        mojom::AppStreamLaunchEntryPoint::APPS_LIST);
    eche_tray_ = StatusAreaWidgetTestHelper::GetStatusAreaWidget()->eche_tray();
    phone_hub_tray_ =
        StatusAreaWidgetTestHelper::GetStatusAreaWidget()->phone_hub_tray();
  }

  void TearDown() override {
    phone_hub_tray_ = nullptr;
    eche_tray_ = nullptr;
    ChromeAshTestBase::TearDown();
  }

  TestingProfile* GetProfile() { return profile_; }
  AppsLaunchInfoProvider* GetAppsLaunchInfoProvider() {
    return apps_launch_info_provider_.get();
  }
  EcheTray* eche_tray() { return eche_tray_; }
  PhoneHubTray* phone_hub_tray() { return phone_hub_tray_; }

 private:
  std::unique_ptr<TestingProfileManager> profile_manager_;
  raw_ptr<TestingProfile> profile_;
  std::unique_ptr<EcheConnectionStatusHandler> connection_handler_;
  std::unique_ptr<AppsLaunchInfoProvider> apps_launch_info_provider_;
  raw_ptr<EcheTray> eche_tray_ = nullptr;
  raw_ptr<PhoneHubTray> phone_hub_tray_ = nullptr;
  // Calling the factory constructor is enough to set it up.
  std::unique_ptr<TestAshWebViewFactory> test_web_view_factory_ =
      std::make_unique<TestAshWebViewFactory>();
};

class EcheAppManagerFactoryWithBackgroundTest : public ChromeAshTestBase {
 protected:
  EcheAppManagerFactoryWithBackgroundTest() {
    profile_manager_ = std::make_unique<TestingProfileManager>(
        TestingBrowserProcess::GetGlobal());
    if (profile_manager_->SetUp()) {
      profile_ = profile_manager_->CreateTestingProfile("testing_profile");
    }
  }
  ~EcheAppManagerFactoryWithBackgroundTest() override = default;
  EcheAppManagerFactoryWithBackgroundTest(
      const EcheAppManagerFactoryWithBackgroundTest&) = delete;
  EcheAppManagerFactoryWithBackgroundTest& operator=(
      const EcheAppManagerFactoryWithBackgroundTest&) = delete;

  // ChromeAshTestBase:
  void SetUpInitParams(AshTestHelper::InitParams& init_params) override {
    ChromeAshTestBase::SetUpInitParams(init_params);
    // TODO(crbug.com/473653626): Migrate to AshTestHelper::LogIn().
    // UserManager is initialized before AshTestHelper::SetUp(), so
    // UserSessionTestEnvironment is not available.
    init_params.use_legacy_login = true;
  }

  void SetUp() override {
    DCHECK(profile_);
    DCHECK(test_web_view_factory_.get());
    ChromeAshTestBase::SetUp();
    connection_handler_ = std::make_unique<EcheConnectionStatusHandler>();
    apps_launch_info_provider_ =
        std::make_unique<AppsLaunchInfoProvider>(connection_handler_.get());
    apps_launch_info_provider_->SetAppLaunchInfo(
        mojom::AppStreamLaunchEntryPoint::APPS_LIST);
    eche_tray_ = StatusAreaWidgetTestHelper::GetStatusAreaWidget()->eche_tray();
  }

  void TearDown() override {
    eche_tray_ = nullptr;
    ChromeAshTestBase::TearDown();
  }

  TestingProfile* GetProfile() { return profile_; }
  AppsLaunchInfoProvider* GetAppsLaunchInfoProvider() {
    return apps_launch_info_provider_.get();
  }

  EcheTray* eche_tray() { return eche_tray_; }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<TestingProfileManager> profile_manager_;
  raw_ptr<TestingProfile> profile_;
  std::unique_ptr<EcheConnectionStatusHandler> connection_handler_;
  std::unique_ptr<AppsLaunchInfoProvider> apps_launch_info_provider_;
  raw_ptr<EcheTray> eche_tray_ = nullptr;
  // Calling the factory constructor is enough to set it up.
  std::unique_ptr<TestAshWebViewFactory> test_web_view_factory_ =
      std::make_unique<TestAshWebViewFactory>();
};

TEST_F(EcheAppManagerFactoryTest, LaunchEcheApp) {
  const int64_t user_id = 1;
  const char16_t visible_name_1[] = u"Fake App 1";
  const char package_name_1[] = "com.fakeapp1";
  const char16_t phone_name[] = u"your phone";

  EcheAppManagerFactory::LaunchEcheApp(
      GetProfile(), /*notification_id=*/std::nullopt, package_name_1,
      visible_name_1, user_id, gfx::Image(), phone_name,
      GetAppsLaunchInfoProvider());
  // Wait for Eche Tray to load Eche Web to complete
  base::RunLoop().RunUntilIdle();
  // Eche icon should be visible after launch.
  EXPECT_TRUE(phone_hub_tray()->eche_icon_view()->GetVisible());

  // Launch different application should not recreate widget
  views::Widget* widget = eche_tray()->GetBubbleWidget();
  const char16_t visible_name_2[] = u"Fake App 2";
  const char package_name_2[] = "com.fakeapp2";
  EcheAppManagerFactory::LaunchEcheApp(
      GetProfile(), /*notification_id=*/std::nullopt, package_name_2,
      visible_name_2, user_id, gfx::Image(), phone_name,
      GetAppsLaunchInfoProvider());
  // Wait for Eche Tray to load Eche Web to complete
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(widget, eche_tray()->GetBubbleWidget());
}

TEST_F(EcheAppManagerFactoryTest, LaunchedAppInfo) {
  const int64_t user_id = 1;
  const std::u16string visible_name = u"Fake App";
  const std::string package_name = "com.fakeapp";
  const gfx::Image icon = gfx::test::CreateImage(100, 100);
  const std::u16string phone_name = u"your phone";

  EcheAppManagerFactory::LaunchEcheApp(
      GetProfile(), /*notification_id=*/std::nullopt, package_name,
      visible_name, user_id, icon, phone_name, GetAppsLaunchInfoProvider());

  std::unique_ptr<LaunchedAppInfo> launched_app_info =
      EcheAppManagerFactory::GetInstance()->GetLastLaunchedAppInfo();

  EXPECT_EQ(launched_app_info->user_id, user_id);
  EXPECT_EQ(launched_app_info->visible_name, visible_name);
  EXPECT_EQ(launched_app_info->package_name, package_name);
  EXPECT_EQ(launched_app_info->icon, icon);
}

TEST_F(EcheAppManagerFactoryTest, LaunchEcheAppEscapesUrlParams) {
  const int64_t notification_id = 42;
  const int64_t user_id = 1;
  const std::string package_name = "com.fake+app#1&extra=value:8000";
  const std::u16string visible_name = u"AT&T + C++ 100% #1&user_id=99";
  const std::u16string phone_name = u"your phone";

  EcheAppManagerFactory::LaunchEcheApp(
      GetProfile(), notification_id, package_name, visible_name, user_id,
      gfx::Image(), phone_name, GetAppsLaunchInfoProvider());
  base::RunLoop().RunUntilIdle();

  ASSERT_TRUE(eche_tray()->get_web_view_for_test());
  const GURL url = eche_tray()->get_web_view_for_test()->GetVisibleURL();
  EXPECT_EQ(url.GetWithEmptyPath(), GURL("chrome://eche-app/"));

  base::StringPairs pairs;
  ASSERT_TRUE(base::SplitStringIntoKeyValuePairs(url.ref(), '=', '&', &pairs));
  std::map<std::string, std::string> params(pairs.begin(), pairs.end());

  EXPECT_EQ(params.size(), 5u);
  EXPECT_EQ(params["package_name"],
            "com.fake%2Bapp%231%26extra%3Dvalue%3A8000");
  EXPECT_EQ(params["visible_app_name"],
            "AT%26T%20%2B%20C%2B%2B%20100%25%20%231%26user_id%3D99");
  EXPECT_EQ(params["notification_id"], "42");
  EXPECT_EQ(params["user_id"], "1");
  EXPECT_TRUE(params.contains("timestamp"));
  EXPECT_FALSE(params.contains("extra"));
}

TEST_F(EcheAppManagerFactoryWithBackgroundTest, LaunchEcheApp) {
  const int64_t user_id = 1;
  const char16_t visible_name[] = u"Fake App";
  const char package_name[] = "com.fakeapp";
  const char16_t phone_name[] = u"your phone";

  EcheAppManagerFactory::LaunchEcheApp(
      GetProfile(), /*notification_id=*/std::nullopt, package_name,
      visible_name, user_id, gfx::Image(), phone_name,
      GetAppsLaunchInfoProvider());
  // Wait for Eche Tray to load Eche Web to complete
  base::RunLoop().RunUntilIdle();
  // Eche tray should be visible when streaming is active, not ative when
  // launch.
  EXPECT_FALSE(eche_tray()->is_active());
}

}  // namespace eche_app
}  // namespace ash
