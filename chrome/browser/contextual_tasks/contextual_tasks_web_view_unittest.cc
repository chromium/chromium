// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_web_view.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/uuid.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_cookie_synchronizer.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_permission_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_scrim_view.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_base.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_ui_service_delegate.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "chrome/browser/ui/views/infobars/infobar_container_view.h"
#include "chrome/browser/ui/views/side_panel/side_panel.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/contextual_tasks/public/contextual_task.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/mock_contextual_tasks_service.h"
#include "components/lens/lens_overlay_dismissal_source.h"
#include "components/permissions/test/permission_test_util.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/net_errors.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "third_party/blink/public/mojom/css/preferred_color_scheme.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "third_party/lens_server_proto/search_communication.pb.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/shell_dialogs/fake_select_file_dialog.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "ui/views/accessible_pane_view.h"
#include "ui/views/background.h"
#include "ui/views/controls/webview/web_contents_delegate_views.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/widget/widget.h"
#include "url/origin.h"

using testing::_;
using testing::NiceMock;
using testing::Return;
using testing::ReturnRef;

namespace contextual_tasks {
namespace {

class MockLensSearchController : public LensSearchController {
 public:
  explicit MockLensSearchController(tabs::TabInterface* tab)
      : LensSearchController(tab) {}
  ~MockLensSearchController() override = default;

  MOCK_METHOD(void,
              CloseLensAsync,
              (lens::LensOverlayDismissalSource dismissal_source),
              (override));
};

class FakeContextualTasksUiService : public ContextualTasksUiService {
 public:
  explicit FakeContextualTasksUiService(
      Profile* profile,
      ContextualTasksService* contextual_tasks_service = nullptr)
      : ContextualTasksUiService(
            profile,
            std::make_unique<NiceMock<MockContextualTasksUiServiceDelegate>>(),
            contextual_tasks_service,
            /*identity_manager=*/nullptr,
            /*aim_eligibility_service=*/nullptr,
            /*eligibility_manager=*/nullptr,
            /*cookie_synchronizer=*/nullptr) {}

  bool IsAiUrl(const GURL& url) override {
    return url.GetHost() == "ai.google.com" ||
           url.GetQuery().find("udm=50") != std::string::npos;
  }

  bool IsSearchResultsUrl(const GURL& url) override {
    return url.GetHost() == "www.google.com" && url.GetPath() == "/search";
  }
};

class ContextualTasksWebViewTest : public testing::Test {
 public:
  void SetUp() override {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{kContextualTasks,
                              kContextualTasksSidePanelRearchitecture},
        /*disabled_features=*/{});

    ASSERT_TRUE(profile_manager_.SetUp());
    TestingProfile::TestingFactories factories;
    factories.push_back(TestingProfile::TestingFactory{
        ChromeSigninClientFactory::GetInstance(),
        base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                            &test_url_loader_factory_)});
    profile_ = profile_manager_.CreateTestingProfile("testing_profile",
                                                     std::move(factories));
    browser_window_ = std::make_unique<NiceMock<MockBrowserWindowInterface>>();

    ON_CALL(*browser_window_, GetProfile()).WillByDefault(Return(profile_));
    ON_CALL(*browser_window_, GetFeatures())
        .WillByDefault(ReturnRef(browser_window_features_));
    ON_CALL(*browser_window_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(unowned_user_data_host_));
    browser_window_weak_factory_ =
        std::make_unique<base::WeakPtrFactory<BrowserWindowInterface>>(
            browser_window_.get());
    ON_CALL(*browser_window_, GetWeakPtr()).WillByDefault([this]() {
      return browser_window_weak_factory_->GetWeakPtr();
    });

    ContextualTasksUiServiceFactory::GetInstance()->SetTestingFactory(
        profile_, base::BindRepeating(
                      [](ContextualTasksService* tasks_service,
                         content::BrowserContext* context)
                          -> std::unique_ptr<KeyedService> {
                        return std::make_unique<FakeContextualTasksUiService>(
                            Profile::FromBrowserContext(context),
                            tasks_service);
                      },
                      &mock_contextual_tasks_service_));
  }

  void TearDown() override {
    web_view_.reset();
    browser_window_weak_factory_.reset();
    browser_window_.reset();
    profile_ = nullptr;
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  NiceMock<MockContextualTasksService> mock_contextual_tasks_service_;
  TestingProfileManager profile_manager_{TestingBrowserProcess::GetGlobal()};
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  base::test::ScopedFeatureList feature_list_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  raw_ptr<TestingProfile> profile_ = nullptr;
  BrowserWindowFeatures browser_window_features_;
  ui::UnownedUserDataHost unowned_user_data_host_;
  std::unique_ptr<NiceMock<MockBrowserWindowInterface>> browser_window_;
  std::unique_ptr<base::WeakPtrFactory<BrowserWindowInterface>>
      browser_window_weak_factory_;
  std::unique_ptr<ContextualTasksWebView> web_view_;
};

TEST_F(ContextualTasksWebViewTest, InitializationWithRearchitecture) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());

  EXPECT_NE(web_view_->toolbar_web_view(), nullptr);
  EXPECT_NE(web_view_->content_web_view(), nullptr);
  EXPECT_NE(web_view_->scrim_view(), nullptr);
  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());
}

TEST_F(ContextualTasksWebViewTest, SetGhostLoaderVisibleTogglesVisibility) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());

  web_view_->SetGhostLoaderVisible(true);
  EXPECT_TRUE(web_view_->IsGhostLoaderVisible());

  web_view_->SetGhostLoaderVisible(false);
  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());
}

TEST_F(ContextualTasksWebViewTest,
       NavigationLifecycleShowsAndHidesGhostLoader) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(web_contents.get());

  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());

  // Navigation to search results starts: ghost loader should show.
  auto sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.google.com/search?q=test"),
      web_contents->GetPrimaryMainFrame());
  sim->Start();

  EXPECT_TRUE(web_view_->IsGhostLoaderVisible());

  // First visually non-empty paint triggers: ghost loader should hide.
  web_view_->navigation_observer_for_testing().DidFirstVisuallyNonEmptyPaint();
  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());
}

TEST_F(ContextualTasksWebViewTest, NavigationToAiPageDoesNotShowGhostLoader) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(web_contents.get());

  // Navigation to an AI URL starts: ghost loader should NOT show.
  auto sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://ai.google.com/search?q=test"),
      web_contents->GetPrimaryMainFrame());
  sim->Start();

  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());
}

TEST_F(ContextualTasksWebViewTest, FailedNavigationHidesGhostLoader) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(web_contents.get());

  auto sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.google.com/search?q=test"),
      web_contents->GetPrimaryMainFrame());
  sim->Start();
  EXPECT_TRUE(web_view_->IsGhostLoaderVisible());

  // Navigation fails to commit.
  sim->Fail(net::ERR_ABORTED);
  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());
}

TEST_F(ContextualTasksWebViewTest, DidStopLoadingHidesGhostLoader) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(web_contents.get());

  web_view_->SetGhostLoaderVisible(true);
  EXPECT_TRUE(web_view_->IsGhostLoaderVisible());

  web_view_->navigation_observer_for_testing().DidStopLoading();
  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());
}

TEST_F(ContextualTasksWebViewTest,
       SetWebContentsWithAlreadyLoadingContentsShowsGhostLoader) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  auto sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.google.com/search?q=test"),
      web_contents->GetPrimaryMainFrame());
  sim->Start();

  EXPECT_TRUE(web_contents->IsLoading());

  // Attaching an already-loading WebContents should immediately show the ghost
  // loader.
  web_view_->SetWebContents(web_contents.get());
  EXPECT_TRUE(web_view_->IsGhostLoaderVisible());

  // First paint dismisses the ghost loader.
  web_view_->navigation_observer_for_testing().DidFirstVisuallyNonEmptyPaint();
  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());
}

TEST_F(ContextualTasksWebViewTest,
       SetWebContentsWithAlreadyLoadingAiUrlDoesNotShowGhostLoader) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  auto sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://ai.google.com/search?q=test"),
      web_contents->GetPrimaryMainFrame());
  sim->Start();

  EXPECT_TRUE(web_contents->IsLoading());

  web_view_->SetWebContents(web_contents.get());
  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());
}

TEST_F(ContextualTasksWebViewTest,
       SetWebContentsWaitingForUrlShowsGhostLoader) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualSearchWebContentsHelper::CreateForWebContents(web_contents.get());
  auto* helper =
      ContextualSearchWebContentsHelper::FromWebContents(web_contents.get());
  helper->SetTaskSession(task_id, nullptr, nullptr);

  auto* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(profile_);
  ui_service->AddPendingUrlCallback(task_id, base::NullCallback());

  web_view_->SetWebContents(web_contents.get());
  EXPECT_TRUE(web_view_->IsGhostLoaderVisible());

  // DidStopLoading and DidFirstVisuallyNonEmptyPaint while waiting for URL
  // do not prematurely dismiss loader.
  web_view_->navigation_observer_for_testing().DidStopLoading();
  EXPECT_TRUE(web_view_->IsGhostLoaderVisible());
  web_view_->navigation_observer_for_testing().DidFirstVisuallyNonEmptyPaint();
  EXPECT_TRUE(web_view_->IsGhostLoaderVisible());

  // When actual navigation starts and paints, ghost loader dismisses.
  auto sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.google.com/search?q=test"),
      web_contents->GetPrimaryMainFrame());
  sim->Start();
  EXPECT_TRUE(web_view_->IsGhostLoaderVisible());

  web_view_->navigation_observer_for_testing().DidFirstVisuallyNonEmptyPaint();
  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());
}

TEST_F(ContextualTasksWebViewTest,
       AboutBlankNavigationAndPaintDoNotHideGhostLoader) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(web_contents.get());
  web_view_->SetGhostLoaderVisible(true);
  EXPECT_TRUE(web_view_->IsGhostLoaderVisible());

  // An aborted about:blank navigation should not hide the ghost loader.
  auto aborted_blank_sim = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("about:blank"), web_contents.get());
  aborted_blank_sim->Start();
  aborted_blank_sim->AbortCommit();
  EXPECT_TRUE(web_view_->IsGhostLoaderVisible());

  // A committed about:blank navigation and its first paint / stop loading
  // should not hide the ghost loader while waiting for the real search page.
  auto committed_blank_sim =
      content::NavigationSimulator::CreateBrowserInitiated(GURL("about:blank"),
                                                           web_contents.get());
  committed_blank_sim->Commit();
  EXPECT_TRUE(web_view_->IsGhostLoaderVisible());

  web_view_->navigation_observer_for_testing().DidFirstVisuallyNonEmptyPaint();
  EXPECT_TRUE(web_view_->IsGhostLoaderVisible());

  web_view_->navigation_observer_for_testing().DidStopLoading();
  EXPECT_TRUE(web_view_->IsGhostLoaderVisible());

  // Once the real search navigation commits and paints, the ghost loader hides.
  auto search_sim = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://www.google.com/search?q=test"), web_contents.get());
  search_sim->SetKeepLoading(true);
  search_sim->Start();
  EXPECT_TRUE(web_view_->IsGhostLoaderVisible());

  // Late paint while about:blank is still the committed URL does not hide it.
  web_view_->navigation_observer_for_testing().DidFirstVisuallyNonEmptyPaint();
  EXPECT_TRUE(web_view_->IsGhostLoaderVisible());

  search_sim->Commit();
  EXPECT_TRUE(web_view_->IsGhostLoaderVisible());
  web_view_->navigation_observer_for_testing().DidFirstVisuallyNonEmptyPaint();
  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());
}

TEST_F(ContextualTasksWebViewTest, RedirectToAiUrlHidesGhostLoader) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(web_contents.get());

  auto sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.google.com/search?q=test"),
      web_contents->GetPrimaryMainFrame());
  sim->Start();
  EXPECT_TRUE(web_view_->IsGhostLoaderVisible());

  // Redirect to an AI URL: ghost loader should be hidden.
  sim->Redirect(GURL("https://ai.google.com/search?q=test"));
  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());
}

TEST_F(ContextualTasksWebViewTest, RedirectToSearchUrlShowsGhostLoader) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(web_contents.get());

  auto sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://ai.google.com/search?q=test"),
      web_contents->GetPrimaryMainFrame());
  sim->Start();
  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());

  // Redirect to a search URL: ghost loader should be shown.
  sim->Redirect(GURL("https://www.google.com/search?q=test"));
  EXPECT_TRUE(web_view_->IsGhostLoaderVisible());
}

TEST_F(ContextualTasksWebViewTest,
       DisallowedExternalNavigationsDoNotShowGhostLoaderOrResetAiPage) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  auto* toolbar_ui = ContextualTasksUIBase::FromWebContents(
      web_view_->toolbar_web_view()->GetWebContents());
  ASSERT_NE(toolbar_ui, nullptr);

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(web_contents.get());

  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://ai.google.com/search?q=test"),
      web_contents->GetPrimaryMainFrame());
  ASSERT_TRUE(toolbar_ui->IsAiPage());
  ASSERT_FALSE(web_view_->IsGhostLoaderVisible());

  const GURL kDisallowedUrls[] = {
      GURL("https://example.com/product"),
      GURL("https://www.google.com/aclk?sa=l&adurl=https://merchant.example/"),
      GURL("https://www.google.com/search?udm=28&q=shoes"),
  };
  for (const GURL& url : kDisallowedUrls) {
    auto sim = content::NavigationSimulator::CreateRendererInitiated(
        url, web_contents->GetPrimaryMainFrame());
    sim->Start();
    EXPECT_FALSE(web_view_->IsGhostLoaderVisible()) << url;
    EXPECT_TRUE(toolbar_ui->IsAiPage()) << url;
    sim->Fail(net::ERR_ABORTED);
    EXPECT_FALSE(web_view_->IsGhostLoaderVisible()) << url;
    EXPECT_TRUE(toolbar_ui->IsAiPage()) << url;
  }
}

TEST_F(ContextualTasksWebViewTest,
       SrpTextFragmentCitationDoesNotShowGhostLoader) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(web_contents.get());

  auto sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.google.com/search?q=test#:~:text=highlight"),
      web_contents->GetPrimaryMainFrame());
  sim->Start();
  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());
}

TEST_F(ContextualTasksWebViewTest,
       RedirectToDisallowedExternalUrlDoesNotShowGhostLoader) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  auto* toolbar_ui = ContextualTasksUIBase::FromWebContents(
      web_view_->toolbar_web_view()->GetWebContents());
  ASSERT_NE(toolbar_ui, nullptr);

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(web_contents.get());

  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://ai.google.com/search?q=test"),
      web_contents->GetPrimaryMainFrame());
  ASSERT_TRUE(toolbar_ui->IsAiPage());

  auto sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://ai.google.com/search?q=next"),
      web_contents->GetPrimaryMainFrame());
  sim->Start();
  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());

  sim->Redirect(GURL("https://example.com/external"));
  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());
  EXPECT_TRUE(toolbar_ui->IsAiPage());
}

TEST_F(ContextualTasksWebViewTest,
       SetWebContentsWithAlreadyLoadingExternalUrlDoesNotShowGhostLoader) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  auto sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://example.com/product"), web_contents->GetPrimaryMainFrame());
  sim->Start();
  ASSERT_TRUE(web_contents->IsLoading());

  web_view_->SetWebContents(web_contents.get());
  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());
}

class TestFileSelectListener : public content::FileSelectListener {
 public:
  explicit TestFileSelectListener(base::OnceClosure on_canceled)
      : on_canceled_(std::move(on_canceled)) {}

  // content::FileSelectListener:
  void FileSelected(std::vector<blink::mojom::FileChooserFileInfoPtr> files,
                    const base::FilePath& base_dir,
                    blink::mojom::FileChooserParams::Mode mode) override {}
  void FileSelectionCanceled() override {
    canceled_ = true;
    if (on_canceled_) {
      std::move(on_canceled_).Run();
    }
  }

  bool canceled() const { return canceled_; }

 private:
  ~TestFileSelectListener() override = default;

  base::OnceClosure on_canceled_;
  bool canceled_ = false;
};

// Web content in the side panel must be able to show the file picker, e.g. for
// the "Add images" and "Add files" actions of the AI Mode input plate.
TEST_F(ContextualTasksWebViewTest, RunFileChooserOpensFileDialog) {
  base::RunLoop run_loop;
  ui::FakeSelectFileDialog::ScopedFactory factory;
  factory.SetOpenCallback(run_loop.QuitClosure());

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_contents->GetPrimaryMainFrame()->GetView()->SetBounds(
      gfx::Rect(0, 0, 800, 600));
  web_view_->SetWebContents(web_contents.get());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents.get(), GURL("https://www.google.com/search?q=test"));

  auto listener =
      base::MakeRefCounted<TestFileSelectListener>(run_loop.QuitClosure());
  blink::mojom::FileChooserParams params;
  params.mode = blink::mojom::FileChooserParams::Mode::kOpen;
  web_contents->GetDelegate()->RunFileChooser(
      web_contents->GetPrimaryMainFrame(), listener, params);
  run_loop.Run();

  EXPECT_FALSE(listener->canceled());
  ui::FakeSelectFileDialog* dialog = factory.GetLastDialog();
  ASSERT_NE(dialog, nullptr);

  // Close the dialog so that  releases its self-reference.
  dialog->CallFileSelectionCanceled();
  EXPECT_TRUE(listener->canceled());
}

TEST_F(ContextualTasksWebViewTest, TransitionFromSrpToAiPageClosesLens) {
  tabs::MockTabInterface mock_tab;
  NiceMock<MockLensSearchController> mock_lens_controller(&mock_tab);
  ON_CALL(*browser_window_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(web_contents.get());

  // Navigating to SRP should not close Lens.
  EXPECT_CALL(mock_lens_controller, CloseLensAsync(_)).Times(0);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents.get(), GURL("https://www.google.com/search?q=test"));
  testing::Mock::VerifyAndClearExpectations(&mock_lens_controller);

  // Transitioning from SRP to AIM should close Lens.
  EXPECT_CALL(
      mock_lens_controller,
      CloseLensAsync(
          lens::LensOverlayDismissalSource::kContextualTasksSrpToAimTransition))
      .Times(1);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents.get(), GURL("https://ai.google.com/search?q=test"));
}

TEST_F(ContextualTasksWebViewTest,
       SameDocumentTransitionFromSrpToAiPageClosesLens) {
  tabs::MockTabInterface mock_tab;
  NiceMock<MockLensSearchController> mock_lens_controller(&mock_tab);
  ON_CALL(*browser_window_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(web_contents.get());

  EXPECT_CALL(mock_lens_controller, CloseLensAsync(_)).Times(0);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents.get(), GURL("https://www.google.com/search?q=test"));
  testing::Mock::VerifyAndClearExpectations(&mock_lens_controller);

  EXPECT_CALL(
      mock_lens_controller,
      CloseLensAsync(
          lens::LensOverlayDismissalSource::kContextualTasksSrpToAimTransition))
      .Times(1);
  auto sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.google.com/search?q=test&udm=50"),
      web_contents->GetPrimaryMainFrame());
  sim->CommitSameDocument();
}

TEST_F(ContextualTasksWebViewTest,
       TransitionFromSrpToNonSrpThenAiPageDoesNotCloseLens) {
  tabs::MockTabInterface mock_tab;
  NiceMock<MockLensSearchController> mock_lens_controller(&mock_tab);
  ON_CALL(*browser_window_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(web_contents.get());

  EXPECT_CALL(mock_lens_controller, CloseLensAsync(_)).Times(0);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents.get(), GURL("https://www.google.com/search?q=test"));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents.get(), GURL("https://example.com"));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents.get(), GURL("https://ai.google.com/search?q=test"));
}

class MockTabWebContentsDelegate : public content::WebContentsDelegate {
 public:
  MOCK_METHOD(content::WebContents*,
              OpenURLFromTab,
              (content::WebContents * source,
               const content::OpenURLParams& params,
               base::OnceCallback<void(content::NavigationHandle&)>
                   navigation_handle_callback),
              (override));
  MOCK_METHOD(content::WebContents*,
              AddNewContents,
              (content::WebContents * source,
               std::unique_ptr<content::WebContents> new_contents,
               const GURL& target_url,
               ui::mojom::WindowOpenDisposition disposition,
               const blink::mojom::WindowFeatures& window_features,
               bool user_gesture,
               bool* was_blocked),
              (override));
};

TEST_F(ContextualTasksWebViewTest, OpenURLFromTab_RejectsNonWebSchemes) {
  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> tab_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  NiceMock<MockTabWebContentsDelegate> tab_delegate;
  tab_contents->SetDelegate(&tab_delegate);
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(tab_contents.get()));
  ON_CALL(*browser_window_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(panel_contents.get());

  EXPECT_CALL(tab_delegate, OpenURLFromTab(_, _, _)).Times(0);
  EXPECT_CALL(*browser_window_, OpenURL(_, _)).Times(0);

  const GURL kNonWebUrls[] = {
      GURL("chrome://settings"), GURL("javascript:alert(1)"),
      GURL("data:text/html,hi"), GURL("file:///etc/passwd"),
      GURL("about:blank"),
  };
  for (const GURL& url : kNonWebUrls) {
    content::OpenURLParams params(
        url, content::Referrer(),
        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui::PAGE_TRANSITION_LINK,
        /*is_renderer_initiated=*/true);
    params.user_gesture = true;
    EXPECT_EQ(nullptr, web_view_->OpenURLFromTab(panel_contents.get(), params,
                                                 base::NullCallback()));
  }

  tab_contents->SetDelegate(nullptr);
}

TEST_F(
    ContextualTasksWebViewTest,
    OpenURLFromTab_SanitizesSpoofedGestureAndDispositionAndRoutesThroughActiveTab) {
  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> tab_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  NiceMock<MockTabWebContentsDelegate> tab_delegate;
  tab_contents->SetDelegate(&tab_delegate);
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(tab_contents.get()));
  ON_CALL(*browser_window_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(panel_contents.get());

  content::RenderFrameHost* panel_rfh = panel_contents->GetPrimaryMainFrame();
  ASSERT_FALSE(panel_rfh->HasTransientUserActivation());

  const GURL kTargetUrl("https://example.com/target");
  content::OpenURLParams params(kTargetUrl, content::Referrer(),
                                ui::mojom::WindowOpenDisposition::kCurrentTab,
                                ui::PAGE_TRANSITION_LINK,
                                /*is_renderer_initiated=*/true);
  params.user_gesture = true;
  params.source_render_process_id = panel_rfh->GetProcess()->GetDeprecatedID();
  params.source_render_frame_id = panel_rfh->GetRoutingID();
  params.frame_tree_node_id = panel_rfh->GetFrameTreeNodeId();

  EXPECT_CALL(*browser_window_, OpenURL(_, _)).Times(0);
  EXPECT_CALL(tab_delegate, OpenURLFromTab(tab_contents.get(), _, _))
      .WillOnce([&](content::WebContents* source,
                    const content::OpenURLParams& forwarded_params,
                    base::OnceCallback<void(content::NavigationHandle&)>) {
        EXPECT_EQ(kTargetUrl, forwarded_params.url);
        EXPECT_FALSE(forwarded_params.user_gesture);
        EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                  forwarded_params.disposition);
        EXPECT_TRUE(forwarded_params.frame_tree_node_id.is_null());
        return tab_contents.get();
      });

  EXPECT_EQ(tab_contents.get(),
            web_view_->OpenURLFromTab(panel_contents.get(), params,
                                      base::NullCallback()));

  tab_contents->SetDelegate(nullptr);
}

TEST_F(ContextualTasksWebViewTest,
       OpenURLFromTab_PreservesVerifiedUserActivation) {
  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> tab_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  NiceMock<MockTabWebContentsDelegate> tab_delegate;
  tab_contents->SetDelegate(&tab_delegate);
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(tab_contents.get()));
  ON_CALL(*browser_window_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(panel_contents.get());

  content::RenderFrameHost* panel_rfh = panel_contents->GetPrimaryMainFrame();
  content::RenderFrameHostTester::For(panel_rfh)->SimulateUserActivation();
  ASSERT_TRUE(panel_rfh->HasTransientUserActivation());

  content::OpenURLParams params(
      GURL("https://example.com/target"), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true);
  params.user_gesture = true;
  params.source_render_process_id = panel_rfh->GetProcess()->GetDeprecatedID();
  params.source_render_frame_id = panel_rfh->GetRoutingID();

  EXPECT_CALL(tab_delegate, OpenURLFromTab(tab_contents.get(), _, _))
      .WillOnce([&](content::WebContents* source,
                    const content::OpenURLParams& forwarded_params,
                    base::OnceCallback<void(content::NavigationHandle&)>) {
        EXPECT_TRUE(forwarded_params.user_gesture);
        EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
                  forwarded_params.disposition);
        return tab_contents.get();
      });

  EXPECT_EQ(tab_contents.get(),
            web_view_->OpenURLFromTab(panel_contents.get(), params,
                                      base::NullCallback()));

  tab_contents->SetDelegate(nullptr);
}

TEST_F(
    ContextualTasksWebViewTest,
    OpenURLFromTab_PreservesGestureWhenBlinkConsumesTransientActivationFirst) {
  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> tab_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  NiceMock<MockTabWebContentsDelegate> tab_delegate;
  tab_contents->SetDelegate(&tab_delegate);
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(tab_contents.get()));
  ON_CALL(*browser_window_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(panel_contents.get());

  content::RenderFrameHost* panel_rfh = panel_contents->GetPrimaryMainFrame();
  content::WebContentsTester::For(panel_contents.get())
      ->TestDidReceiveMouseDownEvent();
  content::RenderFrameHostTester::For(panel_rfh)->SimulateUserActivation();
  // Simulate Blink's `FrameLoader::StartNavigation()` consuming transient user
  // activation on the frame before sending the `FrameHost::OpenURL` IPC for a
  // Cmd+Click / Ctrl+Click navigation.
  EXPECT_TRUE(panel_rfh->ConsumeTransientUserActivation());
  ASSERT_FALSE(panel_rfh->HasTransientUserActivation());

  content::OpenURLParams params(
      GURL("https://example.com/target"), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true);
  params.user_gesture = true;
  params.source_render_process_id = panel_rfh->GetProcess()->GetDeprecatedID();
  params.source_render_frame_id = panel_rfh->GetRoutingID();

  EXPECT_CALL(tab_delegate, OpenURLFromTab(tab_contents.get(), _, _))
      .WillOnce([&](content::WebContents* source,
                    const content::OpenURLParams& forwarded_params,
                    base::OnceCallback<void(content::NavigationHandle&)>) {
        EXPECT_TRUE(forwarded_params.user_gesture);
        EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
                  forwarded_params.disposition);
        return tab_contents.get();
      });

  EXPECT_EQ(tab_contents.get(),
            web_view_->OpenURLFromTab(panel_contents.get(), params,
                                      base::NullCallback()));

  // A subsequent `OpenURLFromTab()` without a new user interaction must have
  // its gesture stripped so a single click cannot be replayed.
  EXPECT_CALL(tab_delegate, OpenURLFromTab(tab_contents.get(), _, _))
      .WillOnce([&](content::WebContents* source,
                    const content::OpenURLParams& forwarded_params,
                    base::OnceCallback<void(content::NavigationHandle&)>) {
        EXPECT_FALSE(forwarded_params.user_gesture);
        return nullptr;
      });

  EXPECT_EQ(nullptr, web_view_->OpenURLFromTab(panel_contents.get(), params,
                                               base::NullCallback()));

  tab_contents->SetDelegate(nullptr);
}

TEST_F(ContextualTasksWebViewTest,
       OpenURLFromTab_RejectsCrossWebContentsInitiatorActivation) {
  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> tab_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  NiceMock<MockTabWebContentsDelegate> tab_delegate;
  tab_contents->SetDelegate(&tab_delegate);
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(tab_contents.get()));
  ON_CALL(*browser_window_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(panel_contents.get());

  // Activate `tab_contents` (outside the panel) and attempt to spoof its frame
  // ID as the source of a panel OpenURL request.
  content::RenderFrameHostTester::For(tab_contents->GetPrimaryMainFrame())
      ->SimulateUserActivation();
  ASSERT_TRUE(
      tab_contents->GetPrimaryMainFrame()->HasTransientUserActivation());

  content::OpenURLParams params(
      GURL("https://example.com/target"), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true);
  params.user_gesture = true;
  params.source_render_process_id =
      tab_contents->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID();
  params.source_render_frame_id =
      tab_contents->GetPrimaryMainFrame()->GetRoutingID();

  EXPECT_CALL(tab_delegate, OpenURLFromTab(tab_contents.get(), _, _))
      .WillOnce([&](content::WebContents* source,
                    const content::OpenURLParams& forwarded_params,
                    base::OnceCallback<void(content::NavigationHandle&)>) {
        EXPECT_FALSE(forwarded_params.user_gesture);
        return nullptr;
      });

  web_view_->OpenURLFromTab(panel_contents.get(), params, base::NullCallback());

  tab_contents->SetDelegate(nullptr);
}

TEST_F(ContextualTasksWebViewTest,
       OpenURLFromTab_ContextMenuPreservesDispositionAndGesture) {
  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> tab_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  NiceMock<MockTabWebContentsDelegate> tab_delegate;
  tab_contents->SetDelegate(&tab_delegate);
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(tab_contents.get()));
  ON_CALL(*browser_window_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(panel_contents.get());

  content::OpenURLParams params(
      GURL("https://example.com/incognito"), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kOffTheRecord, ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/false);
  params.user_gesture = true;
  params.started_from_context_menu = true;

  EXPECT_CALL(tab_delegate, OpenURLFromTab(tab_contents.get(), _, _))
      .WillOnce([&](content::WebContents* source,
                    const content::OpenURLParams& forwarded_params,
                    base::OnceCallback<void(content::NavigationHandle&)>) {
        EXPECT_TRUE(forwarded_params.user_gesture);
        EXPECT_EQ(ui::mojom::WindowOpenDisposition::kOffTheRecord,
                  forwarded_params.disposition);
        return tab_contents.get();
      });

  EXPECT_EQ(tab_contents.get(),
            web_view_->OpenURLFromTab(panel_contents.get(), params,
                                      base::NullCallback()));

  tab_contents->SetDelegate(nullptr);
}

TEST_F(ContextualTasksWebViewTest, OpenURLFromTab_RejectsHiddenSidePanel) {
  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> tab_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  NiceMock<MockTabWebContentsDelegate> tab_delegate;
  tab_contents->SetDelegate(&tab_delegate);
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(tab_contents.get()));
  ON_CALL(*browser_window_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(panel_contents.get());
  panel_contents->WasHidden();

  content::RenderFrameHost* main_rfh = panel_contents->GetPrimaryMainFrame();
  content::RenderFrameHostTester::For(main_rfh)->SimulateUserActivation();

  content::OpenURLParams renderer_params(
      GURL("https://example.com/hidden"), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK, /*is_renderer_initiated=*/true);
  renderer_params.user_gesture = true;
  renderer_params.initiator_frame_token = main_rfh->GetFrameToken();
  renderer_params.initiator_process_id =
      main_rfh->GetProcess()->GetDeprecatedID();

  EXPECT_CALL(tab_delegate, OpenURLFromTab(_, _, _)).Times(0);
  EXPECT_EQ(nullptr,
            web_view_->OpenURLFromTab(panel_contents.get(), renderer_params,
                                      base::NullCallback()));
  EXPECT_TRUE(main_rfh->HasTransientUserActivation());

  tab_contents->SetDelegate(nullptr);
}

TEST_F(ContextualTasksWebViewTest, PropagatesAiPageAndThreadTitleOnNavigation) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  auto* toolbar_ui = ContextualTasksUIBase::FromWebContents(
      web_view_->toolbar_web_view()->GetWebContents());
  ASSERT_NE(toolbar_ui, nullptr);
  EXPECT_FALSE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(web_contents.get());

  // Navigate to an AI URL with a query parameter.
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://ai.google.com/search?q=hello+world&mtid=1"),
      web_contents->GetPrimaryMainFrame());
  EXPECT_TRUE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "hello world");

  // Navigating to an AI URL without q clears the thread title so stale titles
  // from other threads do not persist.
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://ai.google.com/search?mtid=1&mstk=2"),
      web_contents->GetPrimaryMainFrame());
  EXPECT_TRUE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);

  // Starting a navigation to a non-AI URL immediately sets IsAiPage to false,
  // and committing it clears the thread title.
  auto srp_sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.google.com/search?q=srp+query"),
      web_contents->GetPrimaryMainFrame());
  srp_sim->Start();
  EXPECT_FALSE(toolbar_ui->IsAiPage());

  srp_sim->Commit();
  EXPECT_FALSE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);

  // Navigating to an AI zero-state URL sets IsAiPage to true and clears title.
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://ai.google.com/search"),
      web_contents->GetPrimaryMainFrame());
  EXPECT_TRUE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);
}

TEST_F(ContextualTasksWebViewTest,
       SameDocumentNavigationUpdatesAiPageAndThreadTitle) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  auto* toolbar_ui = ContextualTasksUIBase::FromWebContents(
      web_view_->toolbar_web_view()->GetWebContents());
  ASSERT_NE(toolbar_ui, nullptr);

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(web_contents.get());

  // Start at AI zero state.
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://ai.google.com/search"),
      web_contents->GetPrimaryMainFrame());
  EXPECT_TRUE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);

  // Same-document SPA navigation to an active AI thread with query.
  auto spa_sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://ai.google.com/search?q=spa+query&mtid=123"),
      web_contents->GetPrimaryMainFrame());
  spa_sim->CommitSameDocument();
  EXPECT_TRUE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "spa query");

  // Same-document SPA navigation back to AI zero state clears title.
  auto zero_state_sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://ai.google.com/search"),
      web_contents->GetPrimaryMainFrame());
  zero_state_sim->CommitSameDocument();
  EXPECT_TRUE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);
}

TEST_F(ContextualTasksWebViewTest, SetWebContentsUpdatesAiPageAndThreadTitle) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  auto* toolbar_ui = ContextualTasksUIBase::FromWebContents(
      web_view_->toolbar_web_view()->GetWebContents());
  ASSERT_NE(toolbar_ui, nullptr);

  // WebContents 1: AI thread with query in the URL.
  std::unique_ptr<content::WebContents> wc1 =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://ai.google.com/search?q=first+thread&mtid=1"),
      wc1->GetPrimaryMainFrame());

  // WebContents 2: Non-AI search results page.
  std::unique_ptr<content::WebContents> wc2 =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://www.google.com/search?q=search+query"),
      wc2->GetPrimaryMainFrame());

  // WebContents 3: AI zero-state page.
  std::unique_ptr<content::WebContents> wc3 =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://ai.google.com/search"), wc3->GetPrimaryMainFrame());

  // WebContents 4: AI thread without a query parameter (e.g. visual search).
  std::unique_ptr<content::WebContents> wc4 =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://ai.google.com/search?mtid=2&mstk=1"),
      wc4->GetPrimaryMainFrame());

  web_view_->SetWebContents(wc1.get());
  EXPECT_TRUE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "first thread");

  web_view_->SetWebContents(wc2.get());
  EXPECT_FALSE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);

  web_view_->SetWebContents(wc1.get());
  EXPECT_TRUE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "first thread");

  web_view_->SetWebContents(wc4.get());
  EXPECT_TRUE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);

  web_view_->SetWebContents(wc1.get());
  EXPECT_TRUE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "first thread");

  web_view_->SetWebContents(wc3.get());
  EXPECT_TRUE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);

  web_view_->SetWebContents(nullptr);
  EXPECT_FALSE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);
}

TEST_F(ContextualTasksWebViewTest,
       FailedNavigationAndRedirectUpdateAiPageAndThreadTitle) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  auto* toolbar_ui = ContextualTasksUIBase::FromWebContents(
      web_view_->toolbar_web_view()->GetWebContents());
  ASSERT_NE(toolbar_ui, nullptr);

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(web_contents.get());

  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://ai.google.com/search?q=active+thread&mtid=1"),
      web_contents->GetPrimaryMainFrame());
  EXPECT_TRUE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "active thread");

  // Starting a non-AI navigation sets IsAiPage to false; aborting it restores
  // the committed AI page state.
  auto aborted_sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.google.com/search?q=aborted"),
      web_contents->GetPrimaryMainFrame());
  aborted_sim->Start();
  EXPECT_FALSE(toolbar_ui->IsAiPage());

  aborted_sim->Fail(net::ERR_ABORTED);
  EXPECT_TRUE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "active thread");

  // Redirecting from an AI URL to a non-AI URL sets IsAiPage to false, and
  // committing an error page clears both IsAiPage and ThreadTitle.
  auto redirect_sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://ai.google.com/search?q=redirect"),
      web_contents->GetPrimaryMainFrame());
  redirect_sim->Start();
  EXPECT_TRUE(toolbar_ui->IsAiPage());

  redirect_sim->Redirect(GURL("https://www.google.com/search?q=redirect"));
  EXPECT_FALSE(toolbar_ui->IsAiPage());

  redirect_sim->Fail(net::ERR_FAILED);
  redirect_sim->CommitErrorPage();
  EXPECT_FALSE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);
}

TEST_F(ContextualTasksWebViewTest,
       ConfiguresBackgroundColorAndColorSchemeForLightAndDarkMode) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> light_web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(light_web_contents.get());
  content::RenderFrameHostTester::For(light_web_contents->GetPrimaryMainFrame())
      ->InitializeRenderFrameIfNeeded();

  ASSERT_NE(web_view_->GetBackground(), nullptr);
  EXPECT_EQ(web_view_->GetBackground()->color(),
            ui::ColorVariant(SK_ColorWHITE));
  ASSERT_NE(light_web_contents->GetRenderWidgetHostView(), nullptr);
  EXPECT_EQ(light_web_contents->GetRenderWidgetHostView()->GetBackgroundColor(),
            SK_ColorTRANSPARENT);
  EXPECT_EQ(
      light_web_contents->GetOrCreateWebPreferences().preferred_color_scheme,
      blink::mojom::PreferredColorScheme::kLight);

  // Switch the browser window to an OTR (dark mode) profile and verify that
  // Stratus dark mode background color (rgb(34, 36, 43)), transparent
  // WebContents base background, and kDark color scheme are applied.
  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ON_CALL(*browser_window_, GetProfile()).WillByDefault(Return(otr_profile));

  auto dark_web_view =
      std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> dark_web_contents =
      content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
  dark_web_view->SetWebContents(dark_web_contents.get());
  content::RenderFrameHostTester::For(dark_web_contents->GetPrimaryMainFrame())
      ->InitializeRenderFrameIfNeeded();

  ASSERT_NE(dark_web_view->GetBackground(), nullptr);
  EXPECT_EQ(dark_web_view->GetBackground()->color(),
            ui::ColorVariant(SkColorSetRGB(34, 36, 43)));
  ASSERT_NE(dark_web_contents->GetRenderWidgetHostView(), nullptr);
  EXPECT_EQ(dark_web_contents->GetRenderWidgetHostView()->GetBackgroundColor(),
            SK_ColorTRANSPARENT);
  EXPECT_EQ(
      dark_web_contents->GetOrCreateWebPreferences().preferred_color_scheme,
      blink::mojom::PreferredColorScheme::kDark);
}

TEST_F(ContextualTasksWebViewTest,
       OnThemeChangedUpdatesBackgroundsAndWebContentsColorSchemes) {
  ThemeService* theme_service = ThemeServiceFactory::GetForProfile(profile_);
  ASSERT_NE(theme_service, nullptr);
  theme_service->SetBrowserColorScheme(
      ThemeService::BrowserColorScheme::kLight);

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> content_wc =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(content_wc.get());

  views::View* content_container = web_view_->content_web_view()->parent();
  ASSERT_NE(content_container, nullptr);
  EXPECT_EQ(web_view_->GetBackground()->color(),
            ui::ColorVariant(SK_ColorWHITE));
  EXPECT_EQ(content_container->GetBackground()->color(),
            ui::ColorVariant(SK_ColorWHITE));
  EXPECT_EQ(web_view_->toolbar_web_view()
                ->GetWebContents()
                ->GetOrCreateWebPreferences()
                .preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kLight);
  EXPECT_EQ(web_view_->scrim_view()
                ->GetWebContents()
                ->GetOrCreateWebPreferences()
                .preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kLight);
  EXPECT_EQ(content_wc->GetOrCreateWebPreferences().preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kLight);

  // Switch Chrome appearance to Dark while the side panel view is open.
  theme_service->SetBrowserColorScheme(ThemeService::BrowserColorScheme::kDark);
  web_view_->OnThemeChanged();

  EXPECT_EQ(web_view_->GetBackground()->color(),
            ui::ColorVariant(SkColorSetRGB(34, 36, 43)));
  EXPECT_EQ(content_container->GetBackground()->color(),
            ui::ColorVariant(SkColorSetRGB(34, 36, 43)));
  EXPECT_EQ(web_view_->toolbar_web_view()
                ->GetWebContents()
                ->GetOrCreateWebPreferences()
                .preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kDark);
  EXPECT_EQ(web_view_->scrim_view()
                ->GetWebContents()
                ->GetOrCreateWebPreferences()
                .preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kDark);
  EXPECT_EQ(content_wc->GetOrCreateWebPreferences().preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kDark);

  // Switch Chrome appearance back to Light while still open.
  theme_service->SetBrowserColorScheme(
      ThemeService::BrowserColorScheme::kLight);
  web_view_->OnThemeChanged();

  EXPECT_EQ(web_view_->GetBackground()->color(),
            ui::ColorVariant(SK_ColorWHITE));
  EXPECT_EQ(content_container->GetBackground()->color(),
            ui::ColorVariant(SK_ColorWHITE));
  EXPECT_EQ(web_view_->toolbar_web_view()
                ->GetWebContents()
                ->GetOrCreateWebPreferences()
                .preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kLight);
  EXPECT_EQ(web_view_->scrim_view()
                ->GetWebContents()
                ->GetOrCreateWebPreferences()
                .preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kLight);
  EXPECT_EQ(content_wc->GetOrCreateWebPreferences().preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kLight);
}

TEST_F(ContextualTasksWebViewTest,
       ErrorPageScrimTakesPrecedenceOverGhostLoaderAndPersistsAcrossLoads) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(web_contents.get());

  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());
  EXPECT_FALSE(web_view_->IsErrorPageVisible());

  // Showing the error page displays the scrim in error-page mode (`#error`).
  web_view_->SetErrorPageVisible(true);
  EXPECT_TRUE(web_view_->IsErrorPageVisible());
  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());
  EXPECT_TRUE(web_view_->scrim_view()->GetVisible());
  EXPECT_TRUE(web_view_->scrim_view()->is_showing_error_page());
  EXPECT_EQ(web_view_->scrim_view()->GetWebContents()->GetVisibleURL().ref(),
            "error");

  // Background content navigations and paint/load completion events must not
  // dismiss the error page scrim.
  auto sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.google.com/search?q=test"),
      web_contents->GetPrimaryMainFrame());
  sim->Start();
  EXPECT_TRUE(web_view_->IsErrorPageVisible());
  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());

  sim->Commit();
  web_view_->navigation_observer_for_testing().DidFirstVisuallyNonEmptyPaint();
  web_view_->navigation_observer_for_testing().DidStopLoading();
  EXPECT_TRUE(web_view_->IsErrorPageVisible());
  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());

  // Explicitly hiding the error page returns the scrim to hidden ghost-loader
  // mode.
  web_view_->SetErrorPageVisible(false);
  EXPECT_FALSE(web_view_->IsErrorPageVisible());
  EXPECT_FALSE(web_view_->IsGhostLoaderVisible());
  EXPECT_FALSE(web_view_->scrim_view()->GetVisible());
  EXPECT_FALSE(web_view_->scrim_view()->is_showing_error_page());
  EXPECT_EQ(web_view_->scrim_view()->GetWebContents()->GetVisibleURL().ref(),
            "ghost-loader");
}

TEST_F(ContextualTasksWebViewTest,
       SetWebContentsDefersWasShownUntilAddedToWidget) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);

  // Simulate a cached task WebContents that was previously hidden when the side
  // panel closed.
  web_contents->WasHidden();
  ASSERT_EQ(web_contents->GetVisibility(), content::Visibility::HIDDEN);

  // Attaching the WebContents while `web_view_` is not yet in a Widget must not
  // mark the WebContents visible before its native view is attached to a
  // Widget.
  ASSERT_EQ(web_view_->GetWidget(), nullptr);
  web_view_->SetWebContents(web_contents.get());
  EXPECT_EQ(web_contents->GetVisibility(), content::Visibility::HIDDEN);

  // Once `web_view_` is added to a Widget, `AddedToWidget()` marks the hosted
  // WebContents visible.
  web_view_->AddedToWidget();
  EXPECT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);

  // Removing `web_view_` from the Widget (e.g. when cached in `SidePanelEntry`
  // while another side panel entry is shown) hides the hosted `WebContents`.
  web_view_->RemovedFromWidget();
  EXPECT_EQ(web_contents->GetVisibility(), content::Visibility::HIDDEN);

  // Re-attaching the cached view restores visibility.
  web_view_->AddedToWidget();
  EXPECT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);
}

class FakePermissionController : public ContextualTasksPermissionController {
 public:
  FakePermissionController() : ContextualTasksPermissionController(nullptr) {}
  void SetVisible(bool request, bool indicator) {
    request_visible_ = request;
    indicator_visible_ = indicator;
  }
  toolbar_ui_api::mojom::PermissionDashboardStatePtr GetState() const override {
    toolbar_ui_api::mojom::PermissionDashboardStatePtr state =
        ContextualTasksPermissionController::GetState();
    state->request_chip->is_visible = request_visible_;
    state->indicator_chip->is_visible = indicator_visible_;
    return state;
  }

 private:
  bool request_visible_ = false;
  bool indicator_visible_ = false;
};

TEST_F(ContextualTasksWebViewTest,
       ToolbarWebViewDelegatesAcceleratorsAndClearsOnDestruction) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  content::WebContents* owned_toolbar_wc =
      web_view_->toolbar_web_view()->GetWebContents();
  ASSERT_NE(owned_toolbar_wc, nullptr);
  EXPECT_EQ(owned_toolbar_wc->GetDelegate(), web_view_->toolbar_web_view());
  EXPECT_EQ(views::WebView::GetAcceleratorHandlingFor(*owned_toolbar_wc),
            views::WebContentsAcceleratorHandling::kEnabled);

  std::unique_ptr<content::WebContents> injected_toolbar_wc =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_ = std::make_unique<ContextualTasksWebView>(
      browser_window_.get(), injected_toolbar_wc.get());

  EXPECT_EQ(injected_toolbar_wc->GetDelegate(), web_view_->toolbar_web_view());
  EXPECT_EQ(views::WebView::GetAcceleratorHandlingFor(*injected_toolbar_wc),
            views::WebContentsAcceleratorHandling::kEnabled);

  web_view_.reset();
  EXPECT_EQ(injected_toolbar_wc->GetDelegate(), nullptr);

  // Detaching `injected_toolbar_wc` early (e.g. via
  // `~ContextualTasksPanelHostDesktop()`) must clear the delegate immediately
  // rather than leaving a dangling pointer after `~ContextualTasksWebView()`.
  web_view_ = std::make_unique<ContextualTasksWebView>(
      browser_window_.get(), injected_toolbar_wc.get());
  ASSERT_EQ(injected_toolbar_wc->GetDelegate(), web_view_->toolbar_web_view());
  web_view_->toolbar_web_view()->SetWebContents(nullptr);
  EXPECT_EQ(injected_toolbar_wc->GetDelegate(), nullptr);
  web_view_.reset();
  EXPECT_EQ(injected_toolbar_wc->GetDelegate(), nullptr);

  // Reassigning `injected_toolbar_wc` to a newer view/delegate before
  // destroying `web_view_` must not overwrite the newer delegate with
  // `nullptr`.
  web_view_ = std::make_unique<ContextualTasksWebView>(
      browser_window_.get(), injected_toolbar_wc.get());
  auto newer_web_view = std::make_unique<ContextualTasksWebView>(
      browser_window_.get(), injected_toolbar_wc.get());
  ASSERT_EQ(injected_toolbar_wc->GetDelegate(),
            newer_web_view->toolbar_web_view());
  web_view_.reset();
  EXPECT_EQ(injected_toolbar_wc->GetDelegate(),
            newer_web_view->toolbar_web_view());
  newer_web_view.reset();
  EXPECT_EQ(injected_toolbar_wc->GetDelegate(), nullptr);
}

TEST_F(ContextualTasksWebViewTest,
       AccessiblePanesPrioritizeToolbarWhenPermissionChipVisible) {
  NiceMock<MockContextualTasksPanelController> panel_controller(
      browser_window_.get());
  FakePermissionController permission_controller;
  ON_CALL(panel_controller, permission_controller())
      .WillByDefault(Return(&permission_controller));

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());

  EXPECT_THAT(
      SidePanel::GetAccessiblePanesForContentViewForTesting(web_view_.get()),
      testing::ElementsAre(web_view_->toolbar_pane(),
                           web_view_->content_web_view()));

  permission_controller.SetVisible(/*request=*/true, /*indicator=*/false);
  EXPECT_THAT(
      SidePanel::GetAccessiblePanesForContentViewForTesting(web_view_.get()),
      testing::ElementsAre(web_view_->content_web_view(),
                           web_view_->toolbar_pane()));

  permission_controller.SetVisible(/*request=*/false, /*indicator=*/true);
  EXPECT_THAT(
      SidePanel::GetAccessiblePanesForContentViewForTesting(web_view_.get()),
      testing::ElementsAre(web_view_->content_web_view(),
                           web_view_->toolbar_pane()));

  // Visible `infobar_container_` should appear between toolbar and content by
  // default, and ahead of content when the toolbar is ordered after content.
  web_view_->infobar_container()->SetVisible(true);
  EXPECT_THAT(
      SidePanel::GetAccessiblePanesForContentViewForTesting(web_view_.get()),
      testing::ElementsAre(web_view_->infobar_container(),
                           web_view_->content_web_view(),
                           web_view_->toolbar_pane()));

  permission_controller.SetVisible(/*request=*/false, /*indicator=*/false);
  EXPECT_THAT(
      SidePanel::GetAccessiblePanesForContentViewForTesting(web_view_.get()),
      testing::ElementsAre(web_view_->toolbar_pane(),
                           web_view_->infobar_container(),
                           web_view_->content_web_view()));

  // When the scrim overlay covers `content_web_view_`, omit `content_web_view_`
  // so `F6` does not move focus into the obscured view behind the scrim.
  web_view_->SetGhostLoaderVisible(true);
  EXPECT_THAT(
      SidePanel::GetAccessiblePanesForContentViewForTesting(web_view_.get()),
      testing::ElementsAre(web_view_->toolbar_pane(),
                           web_view_->infobar_container()));
  web_view_->SetGhostLoaderVisible(false);
}

TEST_F(ContextualTasksWebViewTest,
       AccessiblePanesEmptyWhenSidePanelRearchitectureDisabled) {
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitAndDisableFeature(
      kContextualTasksSidePanelRearchitecture);

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  EXPECT_THAT(web_view_->GetAccessiblePanes(), testing::IsEmpty());
  EXPECT_THAT(
      SidePanel::GetAccessiblePanesForContentViewForTesting(web_view_.get()),
      testing::IsEmpty());
}

TEST_F(ContextualTasksWebViewTest, TakeFocusReturnsFalseWithoutWidget) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  content::WebContents* toolbar_wc =
      web_view_->toolbar_web_view()->GetWebContents();
  ASSERT_NE(toolbar_wc, nullptr);
  ASSERT_NE(toolbar_wc->GetDelegate(), nullptr);
  EXPECT_FALSE(
      toolbar_wc->GetDelegate()->TakeFocus(toolbar_wc, /*reverse=*/false));

  std::unique_ptr<content::WebContents> content_wc =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  web_view_->SetWebContents(content_wc.get());
  EXPECT_FALSE(web_view_->TakeFocus(content_wc.get(), /*reverse=*/false));
  web_view_->SetWebContents(nullptr);
}

class ContextualTasksWebViewFocusTest : public ChromeViewsTestBase {
 public:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{kContextualTasks,
                              kContextualTasksSidePanelRearchitecture},
        /*disabled_features=*/{});

    TestingProfile::Builder builder;
    builder.AddTestingFactory(
        ChromeSigninClientFactory::GetInstance(),
        base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                            &test_url_loader_factory_));
    profile_ = builder.Build();

    browser_window_ = std::make_unique<NiceMock<MockBrowserWindowInterface>>();
    ON_CALL(*browser_window_, GetProfile())
        .WillByDefault(Return(profile_.get()));
    ON_CALL(*browser_window_, GetFeatures())
        .WillByDefault(ReturnRef(browser_window_features_));
    ON_CALL(*browser_window_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(unowned_user_data_host_));

    ContextualTasksUiServiceFactory::GetInstance()->SetTestingFactory(
        profile_.get(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<FakeContextualTasksUiService>(
              Profile::FromBrowserContext(context));
        }));
  }

  void TearDown() override {
    permission_controller_.reset();
    panel_controller_.reset();
    browser_window_.reset();
    profile_.reset();
    ChromeViewsTestBase::TearDown();
  }

 protected:
  std::unique_ptr<content::WebContents> CreateSearchWebContents() {
    std::unique_ptr<content::WebContents> web_contents =
        content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                          nullptr);
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents.get(), GURL("https://www.google.com/search?q=test"));
    return web_contents;
  }

  static blink::mojom::MediaStreamRequestResult SendMediaAccessRequest(
      content::WebContents* web_contents,
      blink::mojom::MediaStreamType audio_type) {
    blink::mojom::MediaStreamRequestResult out_result =
        blink::mojom::MediaStreamRequestResult::OK;
    bool callback_called = false;
    content::MediaStreamRequest request(
        web_contents->GetPrimaryMainFrame()
            ->GetProcess()
            ->GetID()
            .GetUnsafeValue(),
        web_contents->GetPrimaryMainFrame()->GetRoutingID(),
        /*page_request_id=*/0,
        url::Origin::Create(GURL("https://www.google.com")),
        /*user_gesture=*/true, blink::MEDIA_GENERATE_STREAM,
        /*requested_audio_device_ids=*/{}, /*requested_video_device_ids=*/{},
        audio_type, blink::mojom::MediaStreamType::NO_SERVICE,
        /*disable_local_echo=*/false,
        /*request_pan_tilt_zoom_permission=*/false,
        /*captured_surface_control_active=*/false);
    web_contents->GetDelegate()->RequestMediaAccessPermission(
        web_contents, request,
        base::BindOnce(
            [](bool* called, blink::mojom::MediaStreamRequestResult* result_out,
               const blink::mojom::StreamDevicesSet& devices,
               blink::mojom::MediaStreamRequestResult result,
               std::unique_ptr<content::MediaStreamUI> ui) {
              *called = true;
              *result_out = result;
              EXPECT_TRUE(devices.stream_devices.empty());
              EXPECT_EQ(ui, nullptr);
            },
            &callback_called, &out_result));
    EXPECT_TRUE(callback_called);
    return out_result;
  }

  static bool CheckMicPermission(content::WebContents* web_contents) {
    content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
    return web_contents->GetDelegate()->CheckMediaAccessPermission(
        rfh, rfh->GetLastCommittedOrigin(),
        blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE);
  }

  void SetUpPermissionController(content::WebContents* web_contents,
                                 bool start_inactive = false) {
    panel_controller_.emplace(browser_window_.get());
    permission_controller_.emplace(nullptr);
    ON_CALL(*panel_controller_, permission_controller())
        .WillByDefault(Return(&*permission_controller_));
    permission_controller_->RegisterWebContents(web_contents, start_inactive);
    if (!start_inactive) {
      permission_controller_->SetActiveWebContents(web_contents);
    }
  }

  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  base::test::ScopedFeatureList feature_list_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<TestingProfile> profile_;
  BrowserWindowFeatures browser_window_features_;
  ui::UnownedUserDataHost unowned_user_data_host_;
  std::unique_ptr<NiceMock<MockBrowserWindowInterface>> browser_window_;
  std::optional<NiceMock<MockContextualTasksPanelController>> panel_controller_;
  std::optional<ContextualTasksPermissionController> permission_controller_;
};

TEST_F(ContextualTasksWebViewFocusTest,
       TakeFocusExitsToolbarPaneAndAdvancesForwardAndBackward) {
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  views::View* root = widget->SetContentsView(std::make_unique<views::View>());
  root->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical));

  views::View* leading_view =
      root->AddChildView(std::make_unique<views::View>());
  leading_view->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);

  ContextualTasksWebView* web_view = root->AddChildView(
      std::make_unique<ContextualTasksWebView>(browser_window_.get()));
  std::unique_ptr<content::WebContents> content_wc =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  web_view->SetWebContents(content_wc.get());

  views::View* trailing_view =
      root->AddChildView(std::make_unique<views::View>());
  trailing_view->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);

  widget->Show();
  views::FocusManager* focus_manager = widget->GetFocusManager();
  content::WebContents* toolbar_wc =
      web_view->toolbar_web_view()->GetWebContents();
  ASSERT_NE(toolbar_wc, nullptr);
  ASSERT_NE(toolbar_wc->GetDelegate(), nullptr);

  // Enter `toolbar_pane()` via pane focus (as `F6` does) and verify forward
  // `TakeFocus()` exits pane focus instead of wrapping inside `toolbar_pane()`.
  web_view->toolbar_pane()->RequestFocus();
  EXPECT_TRUE(web_view->toolbar_pane()->pane_has_focus());
  EXPECT_EQ(focus_manager->GetFocusedView(), web_view->toolbar_web_view());

  EXPECT_TRUE(
      toolbar_wc->GetDelegate()->TakeFocus(toolbar_wc, /*reverse=*/false));
  EXPECT_FALSE(web_view->toolbar_pane()->pane_has_focus());
  EXPECT_EQ(focus_manager->GetFocusedView(), web_view->content_web_view());

  // Forward `TakeFocus()` from `content_web_view()` advances to
  // `trailing_view`.
  EXPECT_TRUE(content_wc->GetDelegate()->TakeFocus(content_wc.get(),
                                                   /*reverse=*/false));
  EXPECT_EQ(focus_manager->GetFocusedView(), trailing_view);

  // Reverse `TakeFocus()` from `content_web_view()` advances back to
  // `toolbar_web_view()`.
  web_view->RequestContentViewFocus();
  EXPECT_EQ(focus_manager->GetFocusedView(), web_view->content_web_view());
  EXPECT_TRUE(content_wc->GetDelegate()->TakeFocus(content_wc.get(),
                                                   /*reverse=*/true));
  EXPECT_EQ(focus_manager->GetFocusedView(), web_view->toolbar_web_view());

  // Re-enter `toolbar_pane()` via pane focus and verify reverse `TakeFocus()`
  // exits backward to `leading_view`.
  web_view->toolbar_pane()->RequestFocus();
  EXPECT_TRUE(web_view->toolbar_pane()->pane_has_focus());
  EXPECT_TRUE(
      toolbar_wc->GetDelegate()->TakeFocus(toolbar_wc, /*reverse=*/true));
  EXPECT_FALSE(web_view->toolbar_pane()->pane_has_focus());
  EXPECT_EQ(focus_manager->GetFocusedView(), leading_view);

  web_view->SetWebContents(nullptr);
  widget.reset();
}

TEST_F(ContextualTasksWebViewFocusTest,
       ToolbarPaneEscapeRestoresFocusAndIgnoresNavigationKeys) {
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  ContextualTasksWebView* web_view = widget->SetContentsView(
      std::make_unique<ContextualTasksWebView>(browser_window_.get()));
  std::unique_ptr<content::WebContents> content_wc =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  web_view->SetWebContents(content_wc.get());
  widget->Show();

  views::FocusManager* focus_manager = widget->GetFocusManager();
  web_view->RequestContentViewFocus();
  ASSERT_EQ(focus_manager->GetFocusedView(), web_view->content_web_view());

  views::AccessiblePaneView* toolbar_pane = web_view->toolbar_pane();
  toolbar_pane->RequestFocus();
  EXPECT_TRUE(toolbar_pane->pane_has_focus());
  EXPECT_EQ(focus_manager->GetFocusedView(), web_view->toolbar_web_view());

  // Non-Escape navigation keys must not be consumed by `ToolbarPaneView`.
  EXPECT_FALSE(toolbar_pane->AcceleratorPressed(toolbar_pane->left_key()));
  EXPECT_FALSE(toolbar_pane->AcceleratorPressed(toolbar_pane->right_key()));
  EXPECT_FALSE(toolbar_pane->AcceleratorPressed(toolbar_pane->home_key()));
  EXPECT_FALSE(toolbar_pane->AcceleratorPressed(toolbar_pane->end_key()));
  EXPECT_TRUE(toolbar_pane->pane_has_focus());
  EXPECT_EQ(focus_manager->GetFocusedView(), web_view->toolbar_web_view());

  // Escape exits pane focus and restores focus to `content_web_view()`.
  EXPECT_TRUE(toolbar_pane->AcceleratorPressed(toolbar_pane->escape_key()));
  EXPECT_FALSE(toolbar_pane->pane_has_focus());
  EXPECT_EQ(focus_manager->GetFocusedView(), web_view->content_web_view());

  web_view->SetWebContents(nullptr);
  widget.reset();
}

void SendUpdateThreadTitle(
    content::WebContents* wc,
    const std::string& title,
    std::optional<std::string> thread_id = std::nullopt) {
  lens::SearchToClientMessage message;
  auto* update = message.mutable_update_thread_title();
  update->set_title(title);
  if (thread_id.has_value()) {
    update->set_thread_id(*thread_id);
  }
  std::vector<uint8_t> bytes(message.ByteSizeLong());
  message.SerializeToArray(bytes.data(), bytes.size());
  ASSERT_TRUE(ContextualTasksWebContentsUserData::GetOrCreateForWebContents(wc)
                  ->OnSearchMessageReceived(bytes));
}

void SendPageChanged(content::WebContents* wc, bool is_zero_state) {
  lens::SearchToClientMessage message;
  message.mutable_on_page_changed()->set_is_zero_state(is_zero_state);
  std::vector<uint8_t> bytes(message.ByteSizeLong());
  message.SerializeToArray(bytes.data(), bytes.size());
  ASSERT_TRUE(ContextualTasksWebContentsUserData::GetOrCreateForWebContents(wc)
                  ->OnSearchMessageReceived(bytes));
}

TEST_F(
    ContextualTasksWebViewTest,
    UpdateThreadTitle_DisplaysSyncedTitleAndSurvivesSameDocumentNavigations) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  auto* toolbar_ui = ContextualTasksUIBase::FromWebContents(
      web_view_->toolbar_web_view()->GetWebContents());
  ASSERT_NE(toolbar_ui, nullptr);

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  web_view_->SetWebContents(web_contents.get());

  // Visual/Lens SRP2AIM starts with empty `q` and follow-up text in `mq`.
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://ai.google.com/search?q=&mq=what+shoe+is+this&vsrid=abc"),
      web_contents->GetPrimaryMainFrame());
  EXPECT_TRUE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);

  // Search Web pushes the untagged query fallback, then strips `mq` from URL.
  SendUpdateThreadTitle(web_contents.get(), "what shoe is this");
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "what shoe is this");
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://ai.google.com/search?q=&vsrid=abc"),
      web_contents->GetPrimaryMainFrame())
      ->CommitSameDocument();
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "what shoe is this");

  // First turn assigns `mtid` and `mstk` via same-document navigation: untagged
  // title survives until the generated title arrives.
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://ai.google.com/search?q=&vsrid=abc&mtid=t1&mstk=m1"),
      web_contents->GetPrimaryMainFrame())
      ->CommitSameDocument();
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "what shoe is this");

  // Generated title for matching `mtid` updates the toolbar immediately.
  SendUpdateThreadTitle(web_contents.get(), "Red Running Shoes", "t1");
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "Red Running Shoes");

  // Follow-up same-document `mstk` update and `atvm=1` drawer toggle preserve
  // the synced title even when `q` is empty.
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://ai.google.com/search?q=&vsrid=abc&mtid=t1&mstk=m2&atvm=1"),
      web_contents->GetPrimaryMainFrame())
      ->CommitSameDocument();
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "Red Running Shoes");

  // Background thread rename in the history drawer does not overwrite the
  // active toolbar title.
  SendUpdateThreadTitle(web_contents.get(), "Other Thread", "t2");
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "Red Running Shoes");

  // Renaming the active thread updates the toolbar title.
  SendUpdateThreadTitle(web_contents.get(), "My Sneakers", "t1");
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "My Sneakers");

  // Navigating to zero state via `OnPageChanged(true)` clears the title cleanly
  // even before the URL drops thread params.
  SendPageChanged(web_contents.get(), /*is_zero_state=*/true);
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);

  // Committing the zero-state URL keeps the title cleared, and a background
  // rename in zero state does not populate the toolbar.
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://ai.google.com/search"), web_contents->GetPrimaryMainFrame())
      ->CommitSameDocument();
  SendUpdateThreadTitle(web_contents.get(), "Background In Zero State", "t3");
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);
}

TEST_F(ContextualTasksWebViewTest,
       UpdateThreadTitle_PreMtidArrivalAndThreadSwitchAndTabSwitches) {
  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  auto* toolbar_ui = ContextualTasksUIBase::FromWebContents(
      web_view_->toolbar_web_view()->GetWebContents());
  ASSERT_NE(toolbar_ui, nullptr);

  std::unique_ptr<content::WebContents> wc1 =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  std::unique_ptr<content::WebContents> wc2 =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);

  web_view_->SetWebContents(wc1.get());
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://ai.google.com/search?vsrid=img1"),
      wc1->GetPrimaryMainFrame());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);

  // `UpdateThreadTitle` with `mtid=t1` arrives before `history.replaceState`
  // adds `mtid=t1` to the URL: the toolbar updates immediately and retains the
  // title once `mtid=t1` commits.
  SendUpdateThreadTitle(wc1.get(), "Visual Thread Title", "t1");
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "Visual Thread Title");
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://ai.google.com/search?vsrid=img1&mtid=t1&mstk=m1"),
      wc1->GetPrimaryMainFrame())
      ->CommitSameDocument();
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "Visual Thread Title");

  // Switching to `wc2` shows `wc2`'s title; background title updates on `wc1`
  // do not overwrite `wc2`'s toolbar, and are reflected upon switching back.
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://ai.google.com/search?q=second+tab&mtid=t2"),
      wc2->GetPrimaryMainFrame());
  web_view_->SetWebContents(wc2.get());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "second tab");

  SendUpdateThreadTitle(wc1.get(), "Renamed While Backgrounded", "t1");
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "second tab");

  web_view_->SetWebContents(wc1.get());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "Renamed While Backgrounded");

  // Restoring another thread via `pushState` + `OnPageChanged(false)` clears
  // the previous thread's synced title and falls back to URL `q` for older
  // Search Web pages (ignoring whitespace-only `q=%20`).
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://ai.google.com/search?q=%20&mtid=t3&mstk=m3"),
      wc1->GetPrimaryMainFrame())
      ->CommitSameDocument();
  SendPageChanged(wc1.get(), /*is_zero_state=*/false);
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);

  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://ai.google.com/search?q=legacy+restored&mtid=t4&mstk=m4"),
      wc1->GetPrimaryMainFrame())
      ->CommitSameDocument();
  SendPageChanged(wc1.get(), /*is_zero_state=*/false);
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "legacy restored");

  // Non-AI navigations and error pages clear the toolbar title.
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://www.google.com/search?q=srp"), wc1->GetPrimaryMainFrame());
  EXPECT_FALSE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);

  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://ai.google.com/search?q=before+error&mtid=t5"),
      wc1->GetPrimaryMainFrame());
  SendUpdateThreadTitle(wc1.get(), "Before Error", "t5");
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "Before Error");

  auto error_sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://ai.google.com/search?q=failed&mtid=t5"),
      wc1->GetPrimaryMainFrame());
  error_sim->Fail(net::ERR_FAILED);
  error_sim->CommitErrorPage();
  EXPECT_FALSE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);

  // Switching away and back to an AI error document keeps toolbar state
  // cleared.
  web_view_->SetWebContents(wc2.get());
  EXPECT_TRUE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "second tab");
  web_view_->SetWebContents(wc1.get());
  EXPECT_FALSE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);

  // An aborted navigation while on an AI error document also keeps toolbar
  // state cleared.
  auto aborted_sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://ai.google.com/search?q=aborted&mtid=t5"),
      wc1->GetPrimaryMainFrame());
  aborted_sim->Start();
  aborted_sim->AbortCommit();
  EXPECT_FALSE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);
}

TEST_F(ContextualTasksWebViewFocusTest,
       BlocksMediaAccessWhenUnattachedToWidget) {
  std::unique_ptr<content::WebContents> web_contents =
      CreateSearchWebContents();
  auto unattached_view =
      std::make_unique<ContextualTasksWebView>(browser_window_.get());
  unattached_view->SetWebContents(web_contents.get());
  ASSERT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);

  EXPECT_EQ(SendMediaAccessRequest(
                web_contents.get(),
                blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE),
            blink::mojom::MediaStreamRequestResult::INVALID_STATE);

  // Even when marked active in the permission controller, an unattached view
  // cannot request media capture.
  SetUpPermissionController(web_contents.get());
  ASSERT_TRUE(permission_controller_->IsActiveWebContents(web_contents.get()));
  EXPECT_EQ(SendMediaAccessRequest(
                web_contents.get(),
                blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE),
            blink::mojom::MediaStreamRequestResult::INVALID_STATE);

  permission_controller_->UnregisterWebContents(web_contents.get());
  unattached_view->SetWebContents(nullptr);
}

TEST_F(ContextualTasksWebViewFocusTest,
       BlocksMediaAccessWhenDetachedFromWidgetAndRestoresOnAttach) {
  std::unique_ptr<content::WebContents> web_contents =
      CreateSearchWebContents();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  ContextualTasksWebView* web_view = widget->SetContentsView(
      std::make_unique<ContextualTasksWebView>(browser_window_.get()));
  web_view->SetWebContents(web_contents.get());
  widget->Show();
  ASSERT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);

  // Without a panel permission controller, media access fails closed.
  EXPECT_EQ(SendMediaAccessRequest(
                web_contents.get(),
                blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE),
            blink::mojom::MediaStreamRequestResult::INVALID_STATE);

  SetUpPermissionController(web_contents.get());

  // Detaching the view from its widget hides `web_contents` and blocks media.
  web_view->RemovedFromWidget();
  EXPECT_EQ(web_contents->GetVisibility(), content::Visibility::HIDDEN);
  EXPECT_EQ(SendMediaAccessRequest(
                web_contents.get(),
                blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE),
            blink::mojom::MediaStreamRequestResult::INVALID_STATE);

  // Re-attaching with an active `WebContents` lets requests reach
  // `MediaCaptureDevicesDispatcher` (`NO_SERVICE` yields `NOT_SUPPORTED`).
  web_view->AddedToWidget();
  EXPECT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);
  EXPECT_EQ(SendMediaAccessRequest(web_contents.get(),
                                   blink::mojom::MediaStreamType::NO_SERVICE),
            blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED);

  permission_controller_->UnregisterWebContents(web_contents.get());
  web_view->SetWebContents(nullptr);
  widget.reset();
}

TEST_F(ContextualTasksWebViewFocusTest,
       GatesMediaAccessOnPermissionControllerActiveState) {
  std::unique_ptr<content::WebContents> web_contents =
      CreateSearchWebContents();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  ContextualTasksWebView* web_view = widget->SetContentsView(
      std::make_unique<ContextualTasksWebView>(browser_window_.get()));
  web_view->SetWebContents(web_contents.get());
  widget->Show();
  ASSERT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);

  SetUpPermissionController(web_contents.get(), /*start_inactive=*/true);
  EXPECT_FALSE(permission_controller_->IsActiveWebContents(web_contents.get()));
  EXPECT_EQ(SendMediaAccessRequest(
                web_contents.get(),
                blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE),
            blink::mojom::MediaStreamRequestResult::INVALID_STATE);

  permission_controller_->SetActiveWebContents(web_contents.get());
  EXPECT_TRUE(permission_controller_->IsActiveWebContents(web_contents.get()));
  EXPECT_EQ(SendMediaAccessRequest(web_contents.get(),
                                   blink::mojom::MediaStreamType::NO_SERVICE),
            blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED);

  permission_controller_->SetActiveWebContents(nullptr);
  EXPECT_FALSE(permission_controller_->IsActiveWebContents(web_contents.get()));
  EXPECT_EQ(SendMediaAccessRequest(
                web_contents.get(),
                blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE),
            blink::mojom::MediaStreamRequestResult::INVALID_STATE);

  permission_controller_->UnregisterWebContents(web_contents.get());
  web_view->SetWebContents(nullptr);
  widget.reset();
}

TEST_F(ContextualTasksWebViewFocusTest,
       CheckMediaAccessPermissionGatesOnPanelStateAndGrant) {
  profile_->SetPermissionControllerDelegate(
      permissions::GetPermissionControllerDelegate(profile_.get()));
  std::unique_ptr<content::WebContents> web_contents =
      CreateSearchWebContents();
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  ContextualTasksWebView* web_view = widget->SetContentsView(
      std::make_unique<ContextualTasksWebView>(browser_window_.get()));
  web_view->SetWebContents(web_contents.get());
  widget->Show();
  ASSERT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);

  SetUpPermissionController(web_contents.get());

  // Without a microphone grant, CheckMediaAccessPermission returns false.
  EXPECT_FALSE(CheckMicPermission(web_contents.get()));

  // Grant microphone permission for the origin.
  const GURL origin_url =
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin().GetURL();
  HostContentSettingsMapFactory::GetForProfile(profile_.get())
      ->SetContentSettingDefaultScope(origin_url, origin_url,
                                      ContentSettingsType::MEDIASTREAM_MIC,
                                      CONTENT_SETTING_ALLOW);

  // With panel attached, visible, active, and permission granted, returns true.
  EXPECT_TRUE(CheckMicPermission(web_contents.get()));

  // An inactive panel `WebContents` fails closed even when permission is
  // granted.
  permission_controller_->SetActiveWebContents(nullptr);
  EXPECT_FALSE(CheckMicPermission(web_contents.get()));
  permission_controller_->SetActiveWebContents(web_contents.get());
  EXPECT_TRUE(CheckMicPermission(web_contents.get()));

  // Hiding `web_contents` fails closed even when permission is granted.
  web_view->RemovedFromWidget();
  ASSERT_EQ(web_contents->GetVisibility(), content::Visibility::HIDDEN);
  EXPECT_FALSE(CheckMicPermission(web_contents.get()));
  web_view->AddedToWidget();
  ASSERT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);
  EXPECT_TRUE(CheckMicPermission(web_contents.get()));

  // Moving `web_contents` to a view with no widget fails closed even when it
  // is visible, active, and permission is granted.
  web_view->SetWebContents(nullptr);
  auto unattached_view =
      std::make_unique<ContextualTasksWebView>(browser_window_.get());
  unattached_view->SetWebContents(web_contents.get());
  web_contents->WasShown();
  ASSERT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);
  ASSERT_TRUE(permission_controller_->IsActiveWebContents(web_contents.get()));
  EXPECT_FALSE(CheckMicPermission(web_contents.get()));

  permission_controller_->UnregisterWebContents(web_contents.get());
  unattached_view->SetWebContents(nullptr);
  widget.reset();
}

TEST_F(ContextualTasksWebViewTest,
       AddNewContents_ForwardsTabAndAssociatesTask) {
  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> tab_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  NiceMock<MockTabWebContentsDelegate> tab_delegate;
  tab_contents->SetDelegate(&tab_delegate);
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(tab_contents.get()));
  ON_CALL(*browser_window_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  NiceMock<MockContextualTasksPanelController> panel_controller(
      browser_window_.get());
  const base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ON_CALL(panel_controller, GetCurrentTask())
      .WillByDefault(Return(ContextualTask(task_id)));

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  panel_contents->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  web_view_->SetWebContents(panel_contents.get());

  std::unique_ptr<content::WebContents> new_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  content::WebContents* raw_new_contents = new_contents.get();
  const GURL target_url("https://example.com/");

  EXPECT_CALL(mock_contextual_tasks_service_, AssociateTabWithTask(task_id, _))
      .Times(1);
  EXPECT_CALL(
      tab_delegate,
      AddNewContents(tab_contents.get(), _, target_url,
                     ui::mojom::WindowOpenDisposition::kNewForegroundTab, _,
                     true, _))
      .WillOnce(Return(raw_new_contents));

  bool was_blocked = false;
  EXPECT_EQ(
      raw_new_contents,
      web_view_->AddNewContents(
          panel_contents.get(), std::move(new_contents), target_url,
          ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          blink::mojom::WindowFeatures(), /*user_gesture=*/true, &was_blocked));
  EXPECT_FALSE(was_blocked);

  tab_contents->SetDelegate(nullptr);
}

TEST_F(ContextualTasksWebViewTest,
       AddNewContents_ForwardsPopupWithoutTaskAssociation) {
  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> tab_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  NiceMock<MockTabWebContentsDelegate> tab_delegate;
  tab_contents->SetDelegate(&tab_delegate);
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(tab_contents.get()));
  ON_CALL(*browser_window_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  NiceMock<MockContextualTasksPanelController> panel_controller(
      browser_window_.get());
  ON_CALL(panel_controller, GetCurrentTask())
      .WillByDefault(Return(ContextualTask(base::Uuid::GenerateRandomV4())));

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  panel_contents->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  web_view_->SetWebContents(panel_contents.get());

  std::unique_ptr<content::WebContents> new_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  content::WebContents* raw_new_contents = new_contents.get();
  const GURL target_url("https://example.com/");

  EXPECT_CALL(mock_contextual_tasks_service_, AssociateTabWithTask(_, _))
      .Times(0);
  EXPECT_CALL(
      tab_delegate,
      AddNewContents(tab_contents.get(), _, target_url,
                     ui::mojom::WindowOpenDisposition::kNewPopup, _, true, _))
      .WillOnce(Return(raw_new_contents));

  bool was_blocked = false;
  EXPECT_EQ(
      raw_new_contents,
      web_view_->AddNewContents(
          panel_contents.get(), std::move(new_contents), target_url,
          ui::mojom::WindowOpenDisposition::kNewPopup,
          blink::mojom::WindowFeatures(), /*user_gesture=*/true, &was_blocked));
  EXPECT_FALSE(was_blocked);

  tab_contents->SetDelegate(nullptr);
}

TEST_F(ContextualTasksWebViewTest,
       AddNewContents_RejectsHiddenPiPAndDisallowedScheme) {
  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> tab_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  NiceMock<MockTabWebContentsDelegate> tab_delegate;
  tab_contents->SetDelegate(&tab_delegate);
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(tab_contents.get()));
  ON_CALL(*browser_window_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  panel_contents->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  web_view_->SetWebContents(panel_contents.get());

  EXPECT_CALL(tab_delegate, AddNewContents(_, _, _, _, _, _, _)).Times(0);

  // Disallowed scheme.
  {
    bool was_blocked = false;
    EXPECT_EQ(nullptr, web_view_->AddNewContents(
                           panel_contents.get(),
                           content::WebContentsTester::CreateTestWebContents(
                               profile_, nullptr),
                           GURL("javascript:alert(1)"),
                           ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                           blink::mojom::WindowFeatures(),
                           /*user_gesture=*/true, &was_blocked));
    EXPECT_TRUE(was_blocked);
  }

  // Picture-in-Picture disposition.
  {
    bool was_blocked = false;
    EXPECT_EQ(nullptr,
              web_view_->AddNewContents(
                  panel_contents.get(),
                  content::WebContentsTester::CreateTestWebContents(profile_,
                                                                    nullptr),
                  GURL("https://example.com/"),
                  ui::mojom::WindowOpenDisposition::kNewPictureInPicture,
                  blink::mojom::WindowFeatures(), /*user_gesture=*/true,
                  &was_blocked));
    EXPECT_TRUE(was_blocked);
  }

  // Hidden source WebContents.
  panel_contents->UpdateWebContentsVisibility(content::Visibility::HIDDEN);
  {
    bool was_blocked = false;
    EXPECT_EQ(nullptr, web_view_->AddNewContents(
                           panel_contents.get(),
                           content::WebContentsTester::CreateTestWebContents(
                               profile_, nullptr),
                           GURL("https://example.com/"),
                           ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                           blink::mojom::WindowFeatures(),
                           /*user_gesture=*/true, &was_blocked));
    EXPECT_TRUE(was_blocked);
  }

  tab_contents->SetDelegate(nullptr);
}

TEST_F(ContextualTasksWebViewTest,
       AddNewContents_RecordsLinkClickedMetricsAndNotifiesController) {
  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> tab_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  NiceMock<MockTabWebContentsDelegate> tab_delegate;
  tab_contents->SetDelegate(&tab_delegate);
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(tab_contents.get()));
  ON_CALL(*browser_window_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  NiceMock<MockContextualTasksPanelController> panel_controller(
      browser_window_.get());
  ON_CALL(panel_controller, GetCurrentTask())
      .WillByDefault(Return(ContextualTask(base::Uuid::GenerateRandomV4())));

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  panel_contents->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  web_view_->SetWebContents(panel_contents.get());

  std::unique_ptr<content::WebContents> new_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  content::WebContents* raw_new_contents = new_contents.get();
  const GURL target_url("https://example.com/");

  EXPECT_CALL(panel_controller, OnLinkClicked()).Times(1);
  EXPECT_CALL(
      tab_delegate,
      AddNewContents(tab_contents.get(), _, target_url,
                     ui::mojom::WindowOpenDisposition::kNewForegroundTab, _,
                     true, _))
      .WillOnce(Return(raw_new_contents));

  base::HistogramTester histogram_tester;
  bool was_blocked = false;
  EXPECT_EQ(
      raw_new_contents,
      web_view_->AddNewContents(
          panel_contents.get(), std::move(new_contents), target_url,
          ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          blink::mojom::WindowFeatures(), /*user_gesture=*/true, &was_blocked));
  EXPECT_FALSE(was_blocked);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel", true, 1);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel.OpenDisposition",
      ContextualTasksLinkOpenDisposition::kNewForegroundTab, 1);

  tab_contents->SetDelegate(nullptr);
}

TEST_F(ContextualTasksWebViewTest,
       AddNewContents_DisassociatesTaskWhenBlockedOrDropped) {
  NiceMock<MockContextualTasksService>* mock_tasks_service = nullptr;
  ContextualTasksServiceFactory::GetInstance()->SetTestingFactory(
      profile_,
      base::BindRepeating(
          [](NiceMock<MockContextualTasksService>** out_service,
             content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            auto service =
                std::make_unique<NiceMock<MockContextualTasksService>>();
            *out_service = service.get();
            return service;
          },
          &mock_tasks_service));
  ContextualTasksUiServiceFactory::GetInstance()->SetTestingFactory(
      profile_, base::BindRepeating([](content::BrowserContext* context)
                                        -> std::unique_ptr<KeyedService> {
        Profile* p = Profile::FromBrowserContext(context);
        return std::make_unique<FakeContextualTasksUiService>(
            p, ContextualTasksServiceFactory::GetForProfile(p));
      }));
  ASSERT_TRUE(ContextualTasksServiceFactory::GetForProfile(profile_));
  ASSERT_NE(mock_tasks_service, nullptr);

  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> tab_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  NiceMock<MockTabWebContentsDelegate> tab_delegate;
  tab_contents->SetDelegate(&tab_delegate);
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(tab_contents.get()));
  ON_CALL(*browser_window_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  NiceMock<MockContextualTasksPanelController> panel_controller(
      browser_window_.get());
  const base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ON_CALL(panel_controller, GetCurrentTask())
      .WillByDefault(Return(ContextualTask(task_id)));

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  panel_contents->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  web_view_->SetWebContents(panel_contents.get());

  SessionID associated_id = SessionID::InvalidValue();
  EXPECT_CALL(*mock_tasks_service, AssociateTabWithTask(task_id, _))
      .WillOnce([&](const base::Uuid&, SessionID id) {
        ASSERT_TRUE(id.is_valid());
        associated_id = id;
      });
  EXPECT_CALL(*mock_tasks_service, DisassociateTabFromTask(task_id, _))
      .WillOnce([&](const base::Uuid&, SessionID id) {
        EXPECT_EQ(id, associated_id);
      });
  EXPECT_CALL(panel_controller, OnLinkClicked()).Times(0);
  EXPECT_CALL(tab_delegate, AddNewContents(_, _, _, _, _, _, _))
      .WillOnce([](content::WebContents*, std::unique_ptr<content::WebContents>,
                   const GURL&, ui::mojom::WindowOpenDisposition,
                   const blink::mojom::WindowFeatures&, bool, bool* blocked) {
        if (blocked) {
          *blocked = true;
        }
        return nullptr;
      });

  base::HistogramTester histogram_tester;
  bool was_blocked = false;
  EXPECT_EQ(
      nullptr,
      web_view_->AddNewContents(
          panel_contents.get(),
          content::WebContentsTester::CreateTestWebContents(profile_, nullptr),
          GURL("https://example.com/"),
          ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          blink::mojom::WindowFeatures(), /*user_gesture=*/true, &was_blocked));
  EXPECT_TRUE(was_blocked);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel", 0);

  tab_contents->SetDelegate(nullptr);
}

TEST_F(ContextualTasksWebViewTest,
       AddNewContents_LeavesCallerWasBlockedUnchangedWhenAccepted) {
  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> tab_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  NiceMock<MockTabWebContentsDelegate> tab_delegate;
  tab_contents->SetDelegate(&tab_delegate);
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(tab_contents.get()));
  ON_CALL(*browser_window_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  NiceMock<MockContextualTasksPanelController> panel_controller(
      browser_window_.get());
  ON_CALL(panel_controller, GetCurrentTask())
      .WillByDefault(Return(ContextualTask(base::Uuid::GenerateRandomV4())));

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  panel_contents->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  web_view_->SetWebContents(panel_contents.get());

  std::unique_ptr<content::WebContents> new_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  content::WebContents* raw_new_contents = new_contents.get();
  const GURL target_url("https://example.com/");

  EXPECT_CALL(panel_controller, OnLinkClicked()).Times(1);
  EXPECT_CALL(tab_delegate, AddNewContents(_, _, _, _, _, _, _))
      .WillOnce(Return(raw_new_contents));

  base::HistogramTester histogram_tester;
  // `was_blocked` is write-on-block-only; pre-setting it to true must neither
  // treat an accepted window as blocked nor clear the caller's value.
  bool was_blocked = true;
  EXPECT_EQ(
      raw_new_contents,
      web_view_->AddNewContents(
          panel_contents.get(), std::move(new_contents), target_url,
          ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          blink::mojom::WindowFeatures(), /*user_gesture=*/true, &was_blocked));
  EXPECT_TRUE(was_blocked);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel", true, 1);

  tab_contents->SetDelegate(nullptr);
}

TEST_F(ContextualTasksWebViewTest,
       AddNewContents_DetectsBlockedDelegateWhenWasBlockedIsNull) {
  NiceMock<MockContextualTasksService>* mock_tasks_service = nullptr;
  ContextualTasksServiceFactory::GetInstance()->SetTestingFactory(
      profile_,
      base::BindRepeating(
          [](NiceMock<MockContextualTasksService>** out_service,
             content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            auto service =
                std::make_unique<NiceMock<MockContextualTasksService>>();
            *out_service = service.get();
            return service;
          },
          &mock_tasks_service));
  ContextualTasksUiServiceFactory::GetInstance()->SetTestingFactory(
      profile_, base::BindRepeating([](content::BrowserContext* context)
                                        -> std::unique_ptr<KeyedService> {
        Profile* p = Profile::FromBrowserContext(context);
        return std::make_unique<FakeContextualTasksUiService>(
            p, ContextualTasksServiceFactory::GetForProfile(p));
      }));
  ASSERT_TRUE(ContextualTasksServiceFactory::GetForProfile(profile_));
  ASSERT_NE(mock_tasks_service, nullptr);

  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> tab_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  NiceMock<MockTabWebContentsDelegate> tab_delegate;
  tab_contents->SetDelegate(&tab_delegate);
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(tab_contents.get()));
  ON_CALL(*browser_window_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  NiceMock<MockContextualTasksPanelController> panel_controller(
      browser_window_.get());
  const base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ON_CALL(panel_controller, GetCurrentTask())
      .WillByDefault(Return(ContextualTask(task_id)));

  web_view_ = std::make_unique<ContextualTasksWebView>(browser_window_.get());
  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  panel_contents->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  web_view_->SetWebContents(panel_contents.get());

  std::unique_ptr<content::WebContents> new_contents =
      content::WebContentsTester::CreateTestWebContents(profile_, nullptr);
  content::WebContents* raw_new_contents = new_contents.get();
  std::unique_ptr<content::WebContents> retained_contents;

  SessionID associated_id = SessionID::InvalidValue();
  EXPECT_CALL(*mock_tasks_service, AssociateTabWithTask(task_id, _))
      .WillOnce([&](const base::Uuid&, SessionID id) {
        ASSERT_TRUE(id.is_valid());
        associated_id = id;
      });
  EXPECT_CALL(*mock_tasks_service, DisassociateTabFromTask(task_id, _))
      .WillOnce([&](const base::Uuid&, SessionID id) {
        EXPECT_EQ(id, associated_id);
      });
  EXPECT_CALL(panel_controller, OnLinkClicked()).Times(0);
  EXPECT_CALL(tab_delegate, AddNewContents(_, _, _, _, _, _, _))
      .WillOnce([&](content::WebContents*,
                    std::unique_ptr<content::WebContents> created, const GURL&,
                    ui::mojom::WindowOpenDisposition,
                    const blink::mojom::WindowFeatures&, bool, bool* blocked) {
        EXPECT_NE(blocked, nullptr);
        if (blocked) {
          *blocked = true;
        }
        retained_contents = std::move(created);
        return retained_contents.get();
      });

  base::HistogramTester histogram_tester;
  EXPECT_EQ(raw_new_contents,
            web_view_->AddNewContents(
                panel_contents.get(), std::move(new_contents),
                GURL("https://example.com/"),
                ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                blink::mojom::WindowFeatures(), /*user_gesture=*/true,
                /*was_blocked=*/nullptr));
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel", 0);

  tab_contents->SetDelegate(nullptr);
}

}  // namespace
}  // namespace contextual_tasks
