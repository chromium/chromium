// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/window_close/tab_close_policy.h"

#include <memory>
#include <string>
#include <utility>

#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/web_applications/policy/web_app_policy_constants.h"
#include "chrome/browser/web_applications/policy/web_app_policy_manager.h"
#include "chrome/browser/web_applications/test/fake_web_app_provider.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/test/web_app_test.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_tab_helper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_profile.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "components/webapps/browser/installable/installable_metrics.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/models/image_model.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/boca/on_task/on_task_locked_controller.h"
#include "chrome/browser/ui/chromeos/locked_state/locked_state_controller.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace {

constexpr char kTestAppUrl[] = "https://example.com/";

class ConfigurableTabStripModelDelegate : public TestTabStripModelDelegate {
 public:
  void set_is_for_web_app(bool is_for_web_app) {
    is_for_web_app_ = is_for_web_app;
  }

  // TestTabStripModelDelegate:
  bool IsForWebApp() override { return is_for_web_app_; }

 private:
  bool is_for_web_app_ = false;
};

class TestAppBrowserController : public web_app::AppBrowserController {
 public:
  TestAppBrowserController(BrowserWindowInterface* browser,
                           webapps::AppId app_id,
                           bool has_tab_strip)
      : web_app::AppBrowserController(browser,
                                      std::move(app_id),
                                      has_tab_strip),
        start_url_(kTestAppUrl) {}

  ~TestAppBrowserController() override = default;

  // web_app::AppBrowserController:
  bool HasMinimalUiButtons() const override { return false; }
  ui::ImageModel GetWindowAppIcon() const override { return ui::ImageModel(); }
  ui::ImageModel GetWindowIcon() const override { return ui::ImageModel(); }
  std::u16string GetAppShortName() const override { return u"Test App"; }
  std::u16string GetFormattedUrlOrigin() const override {
    return u"example.com";
  }
  const GURL& GetAppStartUrl() const override { return start_url_; }
  bool IsUrlInAppScope(const GURL& url) const override { return true; }

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override {}

 private:
  GURL start_url_;
};

class TabClosePolicyTest : public WebAppTest {
 public:
  TabClosePolicyTest() {
    scoped_feature_list_.InitAndEnableFeature(
        features::kDesktopPWAsPreventClose);
  }
  ~TabClosePolicyTest() override = default;

  void SetUp() override {
    WebAppTest::SetUp();
    web_app::test::AwaitStartWebAppProviderAndSubsystems(profile());

    ON_CALL(mock_browser_, GetProfile())
        .WillByDefault(testing::Return(profile()));
    ON_CALL(testing::Const(mock_browser_), GetProfile())
        .WillByDefault(testing::Return(profile()));
    ON_CALL(mock_browser_, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(unowned_user_data_host_));
    ON_CALL(testing::Const(mock_browser_), GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(unowned_user_data_host_));
    ON_CALL(mock_browser_, GetType())
        .WillByDefault(
            testing::Return(BrowserWindowInterface::Type::TYPE_NORMAL));

    tab_strip_model_delegate_.SetBrowserWindowInterface(&mock_browser_);
    tab_strip_model_ =
        std::make_unique<TabStripModel>(&tab_strip_model_delegate_, profile());
    ON_CALL(mock_browser_, GetTabStripModel())
        .WillByDefault(testing::Return(tab_strip_model_.get()));
    ON_CALL(testing::Const(mock_browser_), GetTabStripModel())
        .WillByDefault(testing::Return(tab_strip_model_.get()));
  }

  void TearDown() override {
    app_controller_.reset();
    tab_strip_model_->CloseAllTabs();
    tab_strip_model_.reset();
    tab_strip_model_delegate_.SetBrowserWindowInterface(nullptr);
    WebAppTest::TearDown();
  }

 protected:
  tabs::TabInterface* AddTab(bool pinned = false) {
    std::unique_ptr<content::WebContents> web_contents =
        content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
    tab_strip_model_->AppendWebContents(std::move(web_contents),
                                        /*foreground=*/true);
    int index = tab_strip_model_->count() - 1;
    if (pinned) {
      index = tab_strip_model_->SetTabPinned(index, true);
    }
    return tab_strip_model_->GetTabAtIndex(index);
  }

  webapps::AppId InstallPolicyAppWithPreventClose(bool prevent_close) {
    const GURL start_url(kTestAppUrl);
    auto info =
        web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(start_url);
    const webapps::AppId app_id = web_app::test::InstallWebApp(
        profile(), std::move(info),
        /*overwrite_existing_manifest_fields=*/false,
        webapps::WebappInstallSource::EXTERNAL_POLICY);

    profile()->GetPrefs()->SetList(
        prefs::kWebAppSettings,
        base::ListValue().Append(
            base::DictValue()
                .Set(web_app::kManifestId, start_url.spec())
                .Set(web_app::kRunOnOsLogin, web_app::kRunWindowed)
                .Set(web_app::kPreventClose, prevent_close)));
    fake_provider().policy_manager().RefreshPolicySettingsForTesting();
    return app_id;
  }

  void AttachAppBrowserController(const webapps::AppId& app_id,
                                  bool has_tab_strip = false) {
    ON_CALL(mock_browser_, GetType())
        .WillByDefault(testing::Return(BrowserWindowInterface::Type::TYPE_APP));
    tab_strip_model_delegate_.set_is_for_web_app(true);
    app_controller_ = std::make_unique<TestAppBrowserController>(
        &mock_browser_, app_id, has_tab_strip);
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  const tabs::TabModel::PreventFeatureInitializationForTesting
      prevent_tab_features_;
  ui::UnownedUserDataHost unowned_user_data_host_;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_;
  ConfigurableTabStripModelDelegate tab_strip_model_delegate_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
  std::unique_ptr<TestAppBrowserController> app_controller_;
};

TEST_F(TabClosePolicyTest, NullBrowserIsSafe) {
  EXPECT_FALSE(TabClosePolicy::IsPreventCloseEnabledForTab(nullptr, nullptr));
  EXPECT_FALSE(TabClosePolicy::IsPreventCloseEnabledForWindow(nullptr));
  EXPECT_FALSE(TabClosePolicy::IsBlockedByChromeOSLock(nullptr));
  EXPECT_FALSE(TabClosePolicy::IsBlockedByTabDrag(nullptr));
  EXPECT_TRUE(TabClosePolicy::CanCloseTab(nullptr, nullptr));
  EXPECT_TRUE(TabClosePolicy::CanCloseTabIndividually(nullptr, nullptr));
  EXPECT_EQ(BrowserWindowInterface::ClosingStatus::kPermitted,
            TabClosePolicy::CanCloseWindow(nullptr));
}

TEST_F(TabClosePolicyTest, NormalBrowserPinnedTabIsIndividuallyClosable) {
  tabs::TabInterface* pinned_tab = AddTab(/*pinned=*/true);
  tabs::TabInterface* regular_tab = AddTab(/*pinned=*/false);
  ASSERT_EQ(2, tab_strip_model_->count());

  EXPECT_TRUE(
      TabClosePolicy::CanCloseTabIndividually(&mock_browser_, pinned_tab));
  EXPECT_TRUE(
      TabClosePolicy::CanCloseTabIndividually(&mock_browser_, regular_tab));
  EXPECT_TRUE(TabClosePolicy::CanCloseTab(&mock_browser_, pinned_tab));
  EXPECT_TRUE(TabClosePolicy::CanCloseTab(&mock_browser_, regular_tab));
}

TEST_F(TabClosePolicyTest, WebAppSinglePinnedHomeTabIsIndividuallyClosable) {
  tab_strip_model_delegate_.set_is_for_web_app(true);
  tabs::TabInterface* home_tab = AddTab(/*pinned=*/true);
  ASSERT_EQ(1, tab_strip_model_->count());

  // The sole remaining tab in a tabbed web app may be closed individually
  // because doing so closes the window.
  EXPECT_TRUE(
      TabClosePolicy::CanCloseTabIndividually(&mock_browser_, home_tab));
  EXPECT_TRUE(TabClosePolicy::CanCloseTab(&mock_browser_, home_tab));
}

TEST_F(TabClosePolicyTest,
       WebAppPinnedHomeTabBlockedIndividuallyWhenMultipleTabsOpen) {
  tab_strip_model_delegate_.set_is_for_web_app(true);
  tabs::TabInterface* home_tab = AddTab(/*pinned=*/true);
  tabs::TabInterface* other_tab = AddTab(/*pinned=*/false);
  ASSERT_EQ(2, tab_strip_model_->count());

  // Closing the pinned home tab individually is blocked while other tabs exist.
  EXPECT_FALSE(
      TabClosePolicy::CanCloseTabIndividually(&mock_browser_, home_tab));
  EXPECT_TRUE(
      TabClosePolicy::CanCloseTabIndividually(&mock_browser_, other_tab));
  EXPECT_TRUE(TabClosePolicy::CanCloseTabIndividually(&mock_browser_, nullptr));

  // TabStripModel-level closability (used by CloseAllTabs()) must still allow
  // closing the pinned home tab so whole-window close succeeds.
  EXPECT_TRUE(TabClosePolicy::CanCloseTab(&mock_browser_, home_tab));
  EXPECT_TRUE(TabClosePolicy::CanCloseTab(&mock_browser_, other_tab));
}

TEST_F(TabClosePolicyTest, WebAppUnpinnedFirstTabIsIndividuallyClosable) {
  tab_strip_model_delegate_.set_is_for_web_app(true);
  tabs::TabInterface* first_tab = AddTab(/*pinned=*/false);
  tabs::TabInterface* second_tab = AddTab(/*pinned=*/false);
  ASSERT_EQ(2, tab_strip_model_->count());

  EXPECT_TRUE(
      TabClosePolicy::CanCloseTabIndividually(&mock_browser_, first_tab));
  EXPECT_TRUE(
      TabClosePolicy::CanCloseTabIndividually(&mock_browser_, second_tab));
}

TEST_F(TabClosePolicyTest, TabDragBlocksWindowCloseEvenWithBypassPolicy) {
  EXPECT_FALSE(TabClosePolicy::IsBlockedByTabDrag(&mock_browser_));
  EXPECT_EQ(BrowserWindowInterface::ClosingStatus::kPermitted,
            TabClosePolicy::CanCloseWindowForTesting(
                &mock_browser_, /*bypass_policy=*/false,
                /*is_tab_strip_closeable=*/true));
  EXPECT_EQ(BrowserWindowInterface::ClosingStatus::kPermitted,
            TabClosePolicy::CanCloseWindowForTesting(
                &mock_browser_, /*bypass_policy=*/true,
                /*is_tab_strip_closeable=*/true));

  EXPECT_EQ(BrowserWindowInterface::ClosingStatus::kDeniedByUser,
            TabClosePolicy::CanCloseWindowForTesting(
                &mock_browser_, /*bypass_policy=*/false,
                /*is_tab_strip_closeable=*/false));
  EXPECT_EQ(BrowserWindowInterface::ClosingStatus::kDeniedByUser,
            TabClosePolicy::CanCloseWindowForTesting(
                &mock_browser_, /*bypass_policy=*/true,
                /*is_tab_strip_closeable=*/false));
}

TEST_F(TabClosePolicyTest, PreventCloseNotEnabledForNormalBrowser) {
  const webapps::AppId app_id =
      InstallPolicyAppWithPreventClose(/*prevent_close=*/true);
  tabs::TabInterface* tab = AddTab();
  web_app::WebAppTabHelper::Create(tab, tab->GetContents());
  web_app::WebAppTabHelper::FromWebContents(tab->GetContents())
      ->SetAppId(app_id);

  EXPECT_FALSE(
      TabClosePolicy::IsPreventCloseEnabledForTab(&mock_browser_, tab));
  EXPECT_FALSE(TabClosePolicy::IsPreventCloseEnabledForWindow(&mock_browser_));
  EXPECT_TRUE(TabClosePolicy::CanCloseTab(&mock_browser_, tab));
  EXPECT_EQ(BrowserWindowInterface::ClosingStatus::kPermitted,
            TabClosePolicy::CanCloseWindow(&mock_browser_));
}

TEST_F(TabClosePolicyTest, PreventCloseWebAppEmptyTabStripAllowsWindowClose) {
  const webapps::AppId app_id =
      InstallPolicyAppWithPreventClose(/*prevent_close=*/true);
  AttachAppBrowserController(app_id);
  ASSERT_TRUE(tab_strip_model_->empty());

  EXPECT_FALSE(TabClosePolicy::IsPreventCloseEnabledForWindow(&mock_browser_));
  EXPECT_EQ(BrowserWindowInterface::ClosingStatus::kPermitted,
            TabClosePolicy::CanCloseWindow(&mock_browser_));
}

TEST_F(TabClosePolicyTest, PreventCloseWebAppBlocksTabAndWindowUnlessBypassed) {
  static constexpr bool kShouldPreventClose = BUILDFLAG(IS_CHROMEOS);

  const webapps::AppId app_id =
      InstallPolicyAppWithPreventClose(/*prevent_close=*/true);
  AttachAppBrowserController(app_id);

  tabs::TabInterface* app_tab = AddTab();
  web_app::WebAppTabHelper::Create(app_tab, app_tab->GetContents());
  web_app::WebAppTabHelper::FromWebContents(app_tab->GetContents())
      ->SetAppId(app_id);

  EXPECT_EQ(kShouldPreventClose, TabClosePolicy::IsPreventCloseEnabledForTab(
                                     &mock_browser_, app_tab));
  EXPECT_EQ(kShouldPreventClose,
            TabClosePolicy::IsPreventCloseEnabledForWindow(&mock_browser_));
  EXPECT_EQ(!kShouldPreventClose,
            TabClosePolicy::CanCloseTab(&mock_browser_, app_tab,
                                        /*bypass_policy=*/false));
  EXPECT_TRUE(TabClosePolicy::CanCloseTab(&mock_browser_, app_tab,
                                          /*bypass_policy=*/true));
  EXPECT_TRUE(TabClosePolicy::CanCloseTab(&mock_browser_, nullptr,
                                          /*bypass_policy=*/false));

  EXPECT_EQ(
      kShouldPreventClose
          ? BrowserWindowInterface::ClosingStatus::kDeniedByPolicy
          : BrowserWindowInterface::ClosingStatus::kPermitted,
      TabClosePolicy::CanCloseWindow(&mock_browser_, /*bypass_policy=*/false));
  EXPECT_EQ(
      BrowserWindowInterface::ClosingStatus::kPermitted,
      TabClosePolicy::CanCloseWindow(&mock_browser_, /*bypass_policy=*/true));

  // A tab without a WebAppTabHelper app ID is not blocked by tab-level
  // PreventClose.
  tabs::TabInterface* untagged_tab = AddTab();
  EXPECT_FALSE(TabClosePolicy::IsPreventCloseEnabledForTab(&mock_browser_,
                                                           untagged_tab));
  EXPECT_TRUE(TabClosePolicy::CanCloseTab(&mock_browser_, untagged_tab,
                                          /*bypass_policy=*/false));

  // Tab drag takes precedence over PreventClose and cannot be bypassed.
  EXPECT_EQ(BrowserWindowInterface::ClosingStatus::kDeniedByUser,
            TabClosePolicy::CanCloseWindowForTesting(
                &mock_browser_, /*bypass_policy=*/false,
                /*is_tab_strip_closeable=*/false));
  EXPECT_EQ(BrowserWindowInterface::ClosingStatus::kDeniedByUser,
            TabClosePolicy::CanCloseWindowForTesting(
                &mock_browser_, /*bypass_policy=*/true,
                /*is_tab_strip_closeable=*/false));
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(TabClosePolicyTest, ChromeOSLegacyOnTaskLockBlocksIndividualTabClose) {
  base::test::ScopedFeatureList disable_unified;
  disable_unified.InitAndDisableFeature(
      features::kUseUnifiedLockedStateController);

  tabs::TabInterface* tab = AddTab();

  // Null-safe when OnTaskLockedController is not attached.
  EXPECT_FALSE(TabClosePolicy::IsBlockedByChromeOSLock(&mock_browser_));
  EXPECT_TRUE(TabClosePolicy::CanCloseTabIndividually(&mock_browser_, tab));

  ash::boca::OnTaskLockedController on_task_controller(&mock_browser_);
  EXPECT_FALSE(TabClosePolicy::IsBlockedByChromeOSLock(&mock_browser_));
  EXPECT_TRUE(TabClosePolicy::CanCloseTabIndividually(&mock_browser_, tab));

  on_task_controller.set_locked_for_on_task(true);
  EXPECT_TRUE(TabClosePolicy::IsBlockedByChromeOSLock(&mock_browser_));
  EXPECT_FALSE(TabClosePolicy::CanCloseTabIndividually(&mock_browser_, tab));
  EXPECT_FALSE(
      TabClosePolicy::CanCloseTabIndividually(&mock_browser_, nullptr));
  // TabStripModel-level CanCloseTab() is not blocked by ChromeOS lock so
  // programmatic CloseAllTabs() still works.
  EXPECT_TRUE(TabClosePolicy::CanCloseTab(&mock_browser_, tab));
}

TEST_F(TabClosePolicyTest, ChromeOSUnifiedLockedStateControllerNullSafe) {
  base::test::ScopedFeatureList enable_unified;
  enable_unified.InitAndEnableFeature(
      features::kUseUnifiedLockedStateController);

  tabs::TabInterface* tab = AddTab();

  // Null-safe when LockedStateController is not attached.
  EXPECT_FALSE(TabClosePolicy::IsBlockedByChromeOSLock(&mock_browser_));
  EXPECT_TRUE(TabClosePolicy::CanCloseTabIndividually(&mock_browser_, tab));

  chromeos::LockedStateController locked_state_controller(&mock_browser_);
  EXPECT_FALSE(TabClosePolicy::IsBlockedByChromeOSLock(&mock_browser_));
  EXPECT_TRUE(TabClosePolicy::CanCloseTabIndividually(&mock_browser_, tab));
}
#else
TEST_F(TabClosePolicyTest, NonChromeOSNeverBlockedByChromeOSLock) {
  EXPECT_FALSE(TabClosePolicy::IsBlockedByChromeOSLock(&mock_browser_));
}
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace
