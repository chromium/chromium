// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/history/history_ui.h"

#include <memory>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/signin/android/signin_bridge.h"
#include "chrome/browser/signin/android/signin_bridge_factory.h"
#include "components/signin/public/base/signin_metrics.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/android/window_android.h"
#endif  // BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/scoped_glic_provider_override.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/ui/webui/history/browsing_history_handler.h"
#include "chrome/browser/ui/webui/theme_source.h"
#include "chrome/common/url_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/user_education/webui/user_education.mojom.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_web_ui.h"
#include "content/public/test/test_web_ui_data_source.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/webui/resources/cr_components/history/foreign_sessions.mojom.h"
#include "ui/webui/resources/cr_components/history/history.mojom.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/test/glic_user_session_test_helper.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace {

class FakeHistoryPage : public history::mojom::Page {
 public:
  FakeHistoryPage() = default;
  ~FakeHistoryPage() override = default;

  mojo::PendingRemote<history::mojom::Page> BindAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  // history::mojom::Page:
  void OnHistoryDeleted() override {}
  void OnHasOtherFormsChanged(bool has_other_forms) override {}
  void SendAccountInfo(history::mojom::AccountInfoPtr account_info) override {}
  void OnIdentityStateChanged(
      history::mojom::HistoryIdentityStatePtr identity_state) override {}

 private:
  mojo::Receiver<history::mojom::Page> receiver_{this};
};

class HistoryUITest : public testing::Test {
 public:
  HistoryUITest() = default;
  ~HistoryUITest() override = default;

  content::TestWebUI* web_ui() { return &web_ui_; }
  Profile* profile() { return &profile_; }

 protected:
  void SetUp() override {
    web_contents_ = content::WebContents::Create(
        content::WebContents::CreateParams(&profile_));
    web_ui_.set_web_contents(web_contents_.get());
  }

  void TearDown() override {
#if BUILDFLAG(IS_ANDROID)
    base::android::device_info::reset_is_desktop_for_testing();
#endif  // BUILDFLAG(IS_ANDROID)
    web_ui_.set_web_contents(nullptr);
    web_contents_.reset();
  }

  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_enabler_;
  TestingProfile profile_;
  std::unique_ptr<content::WebContents> web_contents_;
  content::TestWebUI web_ui_;
};

TEST_F(HistoryUITest, InstantiationAndBindPageHandler) {
  auto history_ui = std::make_unique<HistoryUI>(web_ui());
  mojo::Remote<history::mojom::PageHandlerFactory> factory_remote;
  history_ui->BindInterface(factory_remote.BindNewPipeAndPassReceiver());

  FakeHistoryPage page;
  mojo::Remote<history::mojom::PageHandler> handler_remote;
  factory_remote->CreatePageHandler(
      page.BindAndPassRemote(), handler_remote.BindNewPipeAndPassReceiver());
  factory_remote.FlushForTesting();
  EXPECT_NE(history_ui->GetBrowsingHistoryHandlerForTesting(), nullptr);
}

TEST_F(HistoryUITest, ThemeSourceProperties) {
  ThemeSource theme_source(profile());
  EXPECT_EQ(theme_source.GetSource(), chrome::kChromeUIThemeHost);
}

#if BUILDFLAG(IS_ANDROID)
class MockSigninBridge : public SigninBridge {
 public:
  MOCK_METHOD(void,
              StartSigninAndHistorySyncFlow,
              (ui::WindowAndroid*, Profile*, signin_metrics::AccessPoint),
              (override));
};

class FakeForeignSessionPage : public history::mojom::ForeignSessionPage {
 public:
  FakeForeignSessionPage() = default;
  ~FakeForeignSessionPage() override = default;

  mojo::PendingRemote<history::mojom::ForeignSessionPage> BindAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void OnForeignSessionsChanged(
      std::vector<history::mojom::ForeignSessionPtr> sessions) override {}

 private:
  mojo::Receiver<history::mojom::ForeignSessionPage> receiver_{this};
};

TEST_F(HistoryUITest, ForeignSessionHandlerLifecycleAndOperations) {
  auto history_ui = std::make_unique<HistoryUI>(web_ui());
  mojo::Remote<history::mojom::ForeignSessionPageHandlerFactory> factory_remote;
  history_ui->BindInterface(factory_remote.BindNewPipeAndPassReceiver());

  FakeForeignSessionPage page;
  mojo::Remote<history::mojom::ForeignSessionPageHandler> handler_remote;
  factory_remote->CreateForeignSessionPageHandler(
      page.BindAndPassRemote(), handler_remote.BindNewPipeAndPassReceiver());

  base::test::TestFuture<std::vector<history::mojom::ForeignSessionPtr>> future;
  handler_remote->GetForeignSessions(future.GetCallback());
  EXPECT_TRUE(future.Get().empty());

  handler_remote->OpenForeignSessionAllTabs("test_session");
  handler_remote->OpenForeignSessionTab("test_session", 1,
                                        ui::mojom::ClickModifiers::New());
  handler_remote->SetForeignSessionCollapsed("test_session", true);
  handler_remote->DeleteForeignSession("test_session");
  handler_remote.FlushForTesting();
  EXPECT_TRUE(handler_remote.is_connected());
}

TEST_F(HistoryUITest, AndroidUserEducationMixedTrustHandler) {
  auto history_ui = std::make_unique<HistoryUI>(web_ui());
  mojo::Remote<user_education::mojom::UserEducationMixedTrustHandlerFactory>
      factory_remote;
  history_ui->BindInterface(factory_remote.BindNewPipeAndPassReceiver());

  mojo::Remote<user_education::mojom::UserEducationMixedTrustHandler>
      handler_remote;
  factory_remote->CreateUserEducationMixedTrustHandler(
      handler_remote.BindNewPipeAndPassReceiver());

  base::test::TestFuture<bool> future;
  handler_remote->MaybeShowNewBadgeFor("feature_name", future.GetCallback());
  EXPECT_FALSE(future.Get());
}

TEST_F(HistoryUITest, OpenClearBrowsingDataWithNullNativeWindowDoesNotCrash) {
  auto history_ui = std::make_unique<HistoryUI>(web_ui());
  mojo::Remote<history::mojom::PageHandlerFactory> factory_remote;
  history_ui->BindInterface(factory_remote.BindNewPipeAndPassReceiver());

  FakeHistoryPage page;
  mojo::Remote<history::mojom::PageHandler> handler_remote;
  factory_remote->CreatePageHandler(
      page.BindAndPassRemote(), handler_remote.BindNewPipeAndPassReceiver());
  factory_remote.FlushForTesting();
  ASSERT_NE(history_ui->GetBrowsingHistoryHandlerForTesting(), nullptr);
  // WebContents created in test fixture has no NativeWindow attached;
  // verify OpenClearBrowsingDataDialog handles null window safely without
  // crashing.
  history_ui->GetBrowsingHistoryHandlerForTesting()
      ->OpenClearBrowsingDataDialog();
}

TEST_F(HistoryUITest,
       NavigateToPasswordManagerUrlWithNullNativeWindowDoesNotCrash) {
  auto history_ui = std::make_unique<HistoryUI>(web_ui());
  mojo::Remote<history::mojom::PageHandlerFactory> factory_remote;
  history_ui->BindInterface(factory_remote.BindNewPipeAndPassReceiver());

  FakeHistoryPage page;
  mojo::Remote<history::mojom::PageHandler> handler_remote;
  factory_remote->CreatePageHandler(
      page.BindAndPassRemote(), handler_remote.BindNewPipeAndPassReceiver());
  factory_remote.FlushForTesting();
  ASSERT_NE(history_ui->GetBrowsingHistoryHandlerForTesting(), nullptr);
  // WebContents created in test fixture has no NativeWindow attached;
  // verify NavigateToUrl for chrome://password-manager handles null window
  // safely without crashing.
  history_ui->GetBrowsingHistoryHandlerForTesting()->NavigateToUrl(
      GURL(chrome::kChromeUIPasswordManagerURL), /*open_in_new_tab=*/true,
      ui::mojom::ClickModifiers::New());
}

TEST_F(HistoryUITest, TurnOnHistorySyncWithNullNativeWindowDoesNotCrash) {
  auto* mock_signin_bridge = static_cast<MockSigninBridge*>(
      SigninBridgeFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating([](content::BrowserContext*)
                                             -> std::unique_ptr<KeyedService> {
            return std::make_unique<testing::StrictMock<MockSigninBridge>>();
          })));
  ASSERT_NE(mock_signin_bridge, nullptr);

  auto history_ui = std::make_unique<HistoryUI>(web_ui());
  mojo::Remote<history::mojom::PageHandlerFactory> factory_remote;
  history_ui->BindInterface(factory_remote.BindNewPipeAndPassReceiver());

  FakeHistoryPage page;
  mojo::Remote<history::mojom::PageHandler> handler_remote;
  factory_remote->CreatePageHandler(
      page.BindAndPassRemote(), handler_remote.BindNewPipeAndPassReceiver());
  factory_remote.FlushForTesting();
  ASSERT_NE(history_ui->GetBrowsingHistoryHandlerForTesting(), nullptr);

  history_ui->GetBrowsingHistoryHandlerForTesting()->TurnOnHistorySync(
      history::mojom::AccessPoint::kRecentTabs);
  history_ui->GetBrowsingHistoryHandlerForTesting()->TurnOnHistorySync(
      history::mojom::AccessPoint::kHistoryPage);
}

TEST_F(HistoryUITest, TurnOnHistorySyncDelegatesToSigninBridge) {
  auto window = ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents_->GetNativeView());

  auto* mock_signin_bridge = static_cast<MockSigninBridge*>(
      SigninBridgeFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating([](content::BrowserContext*)
                                             -> std::unique_ptr<KeyedService> {
            return std::make_unique<testing::StrictMock<MockSigninBridge>>();
          })));
  ASSERT_NE(mock_signin_bridge, nullptr);

  auto history_ui = std::make_unique<HistoryUI>(web_ui());
  mojo::Remote<history::mojom::PageHandlerFactory> factory_remote;
  history_ui->BindInterface(factory_remote.BindNewPipeAndPassReceiver());

  FakeHistoryPage page;
  mojo::Remote<history::mojom::PageHandler> handler_remote;
  factory_remote->CreatePageHandler(
      page.BindAndPassRemote(), handler_remote.BindNewPipeAndPassReceiver());
  factory_remote.FlushForTesting();
  ASSERT_NE(history_ui->GetBrowsingHistoryHandlerForTesting(), nullptr);

  EXPECT_CALL(
      *mock_signin_bridge,
      StartSigninAndHistorySyncFlow(window->get(), profile(),
                                    signin_metrics::AccessPoint::kRecentTabs));
  history_ui->GetBrowsingHistoryHandlerForTesting()->TurnOnHistorySync(
      history::mojom::AccessPoint::kRecentTabs);

  EXPECT_CALL(
      *mock_signin_bridge,
      StartSigninAndHistorySyncFlow(window->get(), profile(),
                                    signin_metrics::AccessPoint::kHistoryPage));
  history_ui->GetBrowsingHistoryHandlerForTesting()->TurnOnHistorySync(
      history::mojom::AccessPoint::kHistoryPage);
}

TEST_F(HistoryUITest, WebUIConfigEnabledOnlyWhenFeatureEnabled) {
  HistoryUIConfig config;
  {
    base::android::device_info::set_is_desktop_for_testing(false);
    base::ScopedClosureRunner reset_desktop(base::BindOnce(
        &base::android::device_info::reset_is_desktop_for_testing));
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        chrome::android::kAndroidDesktopWebUiHistory);
    EXPECT_FALSE(config.IsWebUIEnabled(profile()));

    base::android::device_info::set_is_desktop_for_testing(true);
    EXPECT_TRUE(config.IsWebUIEnabled(profile()));
    EXPECT_FALSE(config.IsWebUIEnabled(
        profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true)));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        chrome::android::kAndroidDesktopWebUiHistory);
    base::android::device_info::set_is_desktop_for_testing(true);
    base::ScopedClosureRunner reset_desktop(base::BindOnce(
        &base::android::device_info::reset_is_desktop_for_testing));
    EXPECT_FALSE(config.IsWebUIEnabled(profile()));
  }
}
#else
TEST_F(HistoryUITest, WebUIConfigEnabledByDefaultOnDesktop) {
  HistoryUIConfig config;
  EXPECT_TRUE(config.IsWebUIEnabled(profile()));
}
#endif  // BUILDFLAG(IS_ANDROID)

class HistoryUIGlicTest : public testing::Test {
 protected:
  explicit HistoryUIGlicTest(
      const std::vector<base::test::FeatureRef>& disabled_features = {})
      : scoped_feature_list_(/*enabled_features=*/{}, disabled_features) {}

  void SetUp() override {
    TestingProfileManager* testing_profile_manager =
        TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
            /*profile_manager=*/true);
#if BUILDFLAG(IS_CHROMEOS)
    glic_user_session_test_helper_.PreProfileSetUp(
        testing_profile_manager->profile_manager());
#endif  // BUILDFLAG(IS_CHROMEOS)
    profile_ = testing_profile_manager->CreateTestingProfile(
        TestingProfile::kDefaultProfileUserName,
        IdentityTestEnvironmentProfileAdaptor::
            GetIdentityTestEnvironmentFactories());
    glic_test_environment_.SetupProfile(profile_);
  }

  void TearDown() override {
    profile_ = nullptr;
    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
#if BUILDFLAG(IS_CHROMEOS)
    glic_user_session_test_helper_.PostProfileTearDown();
#endif  // BUILDFLAG(IS_CHROMEOS)
  }

  Profile* profile() { return profile_; }

  // Must be declared before `task_environment_` so feature lists are
  // initialized before ThreadPool threads start and destroyed after they stop.
  glic::GlicUnitTestEnvironment glic_test_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  content::BrowserTaskEnvironment task_environment_;
#if BUILDFLAG(IS_CHROMEOS)
  // Glic can run only in a user session, so ChromeOS requires setting up the
  // user session manually.
  ash::GlicUserSessionTestHelper glic_user_session_test_helper_;
#endif  // BUILDFLAG(IS_CHROMEOS)
  raw_ptr<TestingProfile> profile_ = nullptr;
};

TEST_F(HistoryUIGlicTest, ConsumerProviderPopulatesGlicAndActuationFlags) {
  auto* glic_service = glic::GlicKeyedService::Get(profile());
  ASSERT_NE(glic_service, nullptr);
  glic_service->enabling().SetUserEnabledActuationOnWeb(true);

  auto source =
      content::TestWebUIDataSource::Create(chrome::kChromeUIHistoryHost);
  history::PopulateGlicDataSource(source->GetWebUIDataSource(), profile());

  EXPECT_EQ(source->GetLocalizedStrings().FindBool(history::kIsGlicEnabledKey),
            true);
  EXPECT_EQ(source->GetLocalizedStrings().FindBool(
                history::kIsGlicWebActuationAvailableKey),
            true);
}

class HistoryUIGlicGeminiEnterpriseTest : public HistoryUIGlicTest {
 public:
  HistoryUIGlicGeminiEnterpriseTest()
      : HistoryUIGlicTest({features::kGeicActuation}) {}

 private:
  glic::ScopedGlicProviderOverride provider_override_{
      glic::GlicProvider::kGeminiEnterprise};
};

TEST_F(HistoryUIGlicGeminiEnterpriseTest,
       GeminiEnterpriseProviderHidesGeminiAppsActivityAndActuation) {
  ASSERT_TRUE(glic::GlicEnabling::ShouldShowSettingsPage(profile()));
  ASSERT_TRUE(glic::GlicEnabling::IsEnabledAndConsentForProfile(profile()));
  auto* glic_service = glic::GlicKeyedService::Get(profile());
  ASSERT_NE(glic_service, nullptr);
  glic_service->enabling().SetUserEnabledActuationOnWeb(true);

  auto source =
      content::TestWebUIDataSource::Create(chrome::kChromeUIHistoryHost);
  history::PopulateGlicDataSource(source->GetWebUIDataSource(), profile());

  EXPECT_EQ(source->GetLocalizedStrings().FindBool(history::kIsGlicEnabledKey),
            false);
  EXPECT_EQ(source->GetLocalizedStrings().FindBool(
                history::kIsGlicWebActuationAvailableKey),
            false);
}

}  // namespace
