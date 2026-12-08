// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_handler.h"

#include <optional>
#include <tuple>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/contextual_search/tab_contextualization_controller.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "chrome/browser/ui/webui/new_tab_page/new_tab_page_ui.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_web_contents_helper.h"
#include "chrome/browser/ui/webui/searchbox/searchbox_test_utils.h"
#include "chrome/browser/ui/webui/searchbox/webui_omnibox_handler.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/search_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_search/pref_names.h"
#include "components/contextual_tasks/public/features.h"
#include "components/omnibox/browser/aim_eligibility_service_features.h"
#include "components/omnibox/browser/searchbox.mojom.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/common/result_codes.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_observer_test_utils.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/display/display_switches.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/webui/resources/cr_components/composebox/composebox.mojom.h"
#include "url/gurl.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/ui/signin/promos/bubble_signin_promo_signin_button_view.h"
#include "chrome/browser/ui/views/search_ai_mode/signin_promo_view.h"
#include "chrome/common/url_constants.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/events/event.h"
#include "ui/events/types/event_type.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/view_utils.h"
#endif

class TestSearchboxHandler : public ContextualSearchboxHandler {
 public:
  TestSearchboxHandler(
      mojo::PendingReceiver<searchbox::mojom::PageHandler> pending_page_handler,
      mojo::PendingRemote<searchbox::mojom::Page> pending_page,
      Profile* profile,
      content::WebContents* web_contents,
      GetSessionHandleCallback get_session_callback)
      : ContextualSearchboxHandler(std::move(pending_page_handler),
                                   std::move(pending_page),
                                   profile,
                                   web_contents,
                                   std::make_unique<TestOmniboxClient>(),
                                   std::move(get_session_callback)) {}

  ~TestSearchboxHandler() override = default;

  void OnThumbnailRemoved() override {}

  void set_tab_sharing_eligible(std::optional<bool> eligible) {
    tab_sharing_eligible_ = eligible;
  }

  bool IsContextualSearchTabSharingEligible() const override {
    if (tab_sharing_eligible_.has_value()) {
      return *tab_sharing_eligible_;
    }
    return ContextualSearchboxHandler::IsContextualSearchTabSharingEligible();
  }

 private:
  std::optional<bool> tab_sharing_eligible_;
};

class ContextualSearchboxHandlerBrowserTest : public InProcessBrowserTest {
 public:
  ContextualSearchboxHandlerBrowserTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{contextual_tasks::kContextualTasksContext,
          {{"ContextualTasksContextSmartTabSharing", "true"}}},
         {contextual_tasks::kContextualTasksForceEntryPointEligibility, {}}},
        {});
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  testing::NiceMock<MockSearchboxPage> page_;
  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      session_handle_;
  std::unique_ptr<TestSearchboxHandler> handler_;

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();

    auto* service =
        ContextualSearchServiceFactory::GetForProfile(browser()->GetProfile());
    session_handle_ = service->CreateSession(
        ntp_composebox::CreateQueryControllerConfigParams(),
        contextual_search::ContextualSearchSource::kUnknown,
        /*invocation_source=*/std::nullopt);
    // Check the search content sharing settings to notify the session handle
    // that the client is properly checking the pref value.
    session_handle_->CheckSearchContentSharingSettings(
        browser()->GetProfile()->GetPrefs());

    handler_ = std::make_unique<TestSearchboxHandler>(
        mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
        page_.BindAndGetRemote(), browser()->GetProfile(),
        /*web_contents=*/browser()->GetTabStripModel()->GetActiveWebContents(),
        base::BindLambdaForTesting([&]() { return session_handle_.get(); }));
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    InProcessBrowserTest::SetUpCommandLine(command_line);
    command_line->RemoveSwitch(switches::kForceDeviceScaleFactor);
    command_line->AppendSwitchASCII(switches::kForceDeviceScaleFactor, "1");
  }

  void TearDownOnMainThread() override { handler_.reset(); }

  // Creates a popup WebContents with OmniboxPopupWebContentsHelper attached,
  // simulating the AIM / Full WebUI Omnibox popup.
  std::unique_ptr<content::WebContents> CreateAimPopupWebContents() {
    std::unique_ptr<content::WebContents> popup_web_contents =
        content::WebContents::Create(
            content::WebContents::CreateParams(browser()->GetProfile()));
    webui::SetBrowserWindowInterface(popup_web_contents.get(), browser());
    OmniboxPopupWebContentsHelper::CreateForWebContents(
        popup_web_contents.get());
    OmniboxController* omnibox_controller =
        BrowserWindow::FromBrowser(browser())
            ->GetLocationBar()
            ->GetOmniboxController();
    OmniboxPopupWebContentsHelper::FromWebContents(popup_web_contents.get())
        ->set_omnibox_controller(omnibox_controller);
    omnibox_controller->popup_state_manager()->SetPopupState(
        OmniboxPopupState::kAim);
    return popup_web_contents;
  }
};

IN_PROC_BROWSER_TEST_F(ContextualSearchboxHandlerBrowserTest,
                       CreateTabPreviewEncodingOptions_NotScaled) {
  // When no device scale factor is applied, physical pixels should translate to
  // CSS pixels at a 1:1 ratio.
  int expected_width = 125 * 1;
  int expected_height = 200 * 1;

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  auto options = handler_->CreateTabPreviewEncodingOptions(web_contents);

  ASSERT_TRUE(options.has_value());
  EXPECT_EQ(options->max_width, expected_width);
  EXPECT_EQ(options->max_height, expected_height);
}

class ContextualSearchboxHandlerBrowserTestDSF2
    : public ContextualSearchboxHandlerBrowserTest {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    ContextualSearchboxHandlerBrowserTest::SetUpCommandLine(command_line);
    command_line->RemoveSwitch(switches::kForceDeviceScaleFactor);
    command_line->AppendSwitchASCII(switches::kForceDeviceScaleFactor, "2");
  }
};

IN_PROC_BROWSER_TEST_F(ContextualSearchboxHandlerBrowserTestDSF2,
                       CreateTabPreviewEncodingOptions_Scaled) {
  // 60 physical pixels translates to 30 CSS pixels when the device scale factor
  // = 2 (2 physical pixels : 1 CSS pixel);
  int expected_width = 125 * 2;
  int expected_height = 200 * 2;

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  auto options = handler_->CreateTabPreviewEncodingOptions(web_contents);

  ASSERT_TRUE(options.has_value());
  EXPECT_EQ(options->max_width, expected_width);
  EXPECT_EQ(options->max_height, expected_height);
}

IN_PROC_BROWSER_TEST_F(ContextualSearchboxHandlerBrowserTest,
                       ResetInputStateModel) {
  // Access private member via friend class.
  ContextualSearchboxHandler* base_handler = handler_.get();
  ASSERT_TRUE(base_handler->input_state_model_);

  handler_->ResetInputStateModel();

  EXPECT_FALSE(base_handler->input_state_model_);
}

IN_PROC_BROWSER_TEST_F(ContextualSearchboxHandlerBrowserTest,
                       WaitForTabFaviconLoad_Async) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/favicon/page_with_favicon.html");

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url, ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_NO_WAIT);

  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  int32_t tab_id = tab->GetHandle().raw_value();

  base::test::TestFuture<const std::optional<GURL>&> future;
  handler_->WaitForTabFaviconLoad(tab_id, future.GetCallback());
  std::optional<GURL> data_url = future.Get();
  ASSERT_TRUE(data_url.has_value());
  EXPECT_TRUE(data_url->spec().starts_with("data:image/png;base64,"));
}

IN_PROC_BROWSER_TEST_F(ContextualSearchboxHandlerBrowserTest,
                       WaitForTabFaviconLoad_Cached) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/favicon/page_with_favicon.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  int32_t tab_id = tab->GetHandle().raw_value();

  // Ensure the favicon is fully processed and valid in the browser.
  {
    base::test::TestFuture<const std::optional<GURL>&> future;
    handler_->WaitForTabFaviconLoad(tab_id, future.GetCallback());
    ASSERT_TRUE(future.Get().has_value());
  }

  // The cached favicon data URL should be returned immediately at 2x (32x32)
  // resolution for crisp rendering on HiDPI displays.
  {
    base::test::TestFuture<const std::optional<GURL>&> future;
    handler_->WaitForTabFaviconLoad(tab_id, future.GetCallback());
    std::optional<GURL> data_url = future.Get();
    ASSERT_TRUE(data_url.has_value());
    constexpr std::string_view kPrefix = "data:image/png;base64,";
    ASSERT_TRUE(data_url->spec().starts_with(kPrefix));
    std::optional<std::vector<uint8_t>> png_bytes = base::Base64Decode(
        std::string_view(data_url->spec()).substr(kPrefix.size()));
    ASSERT_TRUE(png_bytes.has_value());
    SkBitmap bitmap = gfx::PNGCodec::Decode(*png_bytes);
    EXPECT_EQ(bitmap.width(), 32);
    EXPECT_EQ(bitmap.height(), 32);
  }
}

IN_PROC_BROWSER_TEST_F(ContextualSearchboxHandlerBrowserTest,
                       WaitForTabFaviconLoad_WebContentsDestroyed) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL("/empty.html");

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  int32_t tab_id = tab->GetHandle().raw_value();

  base::test::TestFuture<const std::optional<GURL>&> future;
  handler_->WaitForTabFaviconLoad(tab_id, future.GetCallback());

  // Destroy the WebContents by closing the tab.
  browser()->GetTabStripModel()->CloseSelectedTabs();

  std::optional<GURL> data_url = future.Get();
  EXPECT_FALSE(data_url.has_value());
}

IN_PROC_BROWSER_TEST_F(ContextualSearchboxHandlerBrowserTest,
                       GetTabPreview_RejectsTabFromDifferentProfile) {
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  tabs::TabInterface* incognito_tab =
      incognito_browser->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(incognito_tab);
  ASSERT_NE(incognito_tab->GetProfile(), browser()->GetProfile());

  base::test::TestFuture<const std::optional<std::string>&> future;
  handler_->GetTabPreview(incognito_tab->GetHandle().raw_value(),
                          future.GetCallback());
  EXPECT_FALSE(future.Get().has_value());
}

IN_PROC_BROWSER_TEST_F(ContextualSearchboxHandlerBrowserTest,
                       AddTabContext_RejectsTabFromDifferentProfile) {
  // A tab from the handler's own profile is accepted.
  tabs::TabInterface* regular_tab =
      browser()->GetTabStripModel()->GetActiveTab();
  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      regular_future;
  handler_->AddTabContext(regular_tab->GetHandle().raw_value(),
                          /*delay_upload=*/false,
                          searchbox::mojom::TabAttachmentSource::kOther,
                          regular_future.GetCallback());
  ASSERT_TRUE(regular_future.Get().has_value());

  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  tabs::TabInterface* incognito_tab =
      incognito_browser->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(incognito_tab);
  ASSERT_NE(incognito_tab->GetProfile(), browser()->GetProfile());

  const std::vector<base::UnguessableToken> tokens_before =
      handler_->GetUploadedContextTokens();
  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  handler_->AddTabContext(incognito_tab->GetHandle().raw_value(),
                          /*delay_upload=*/false,
                          searchbox::mojom::TabAttachmentSource::kOther,
                          future.GetCallback());

  base::expected<base::UnguessableToken,
                 contextual_search::ContextUploadErrorType>
      result = future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(),
            contextual_search::ContextUploadErrorType::kBrowserProcessingError);
  // The rejected tab's context token is cleaned up.
  EXPECT_EQ(handler_->GetUploadedContextTokens(), tokens_before);
}

IN_PROC_BROWSER_TEST_F(ContextualSearchboxHandlerBrowserTest,
                       WaitForTabFaviconLoad_RejectsTabFromDifferentProfile) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url =
      embedded_test_server()->GetURL("/favicon/page_with_favicon.html");

  // A tab from the handler's own profile returns its favicon.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  tabs::TabInterface* regular_tab =
      browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(regular_tab);
  base::test::TestFuture<const std::optional<GURL>&> regular_future;
  handler_->WaitForTabFaviconLoad(regular_tab->GetHandle().raw_value(),
                                  regular_future.GetCallback());
  ASSERT_TRUE(regular_future.Get().has_value());

  // The same page in an Incognito tab is rejected.
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(incognito_browser, url));
  tabs::TabInterface* incognito_tab =
      incognito_browser->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(incognito_tab);
  ASSERT_NE(incognito_tab->GetProfile(), browser()->GetProfile());

  base::test::TestFuture<const std::optional<GURL>&> future;
  handler_->WaitForTabFaviconLoad(incognito_tab->GetHandle().raw_value(),
                                  future.GetCallback());
  ASSERT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Get().has_value());
}

IN_PROC_BROWSER_TEST_F(
    ContextualSearchboxHandlerBrowserTest,
    WaitForTabFaviconLoad_DropsFaviconWhenEligibilityRevokedWhileWaiting) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL initial_url = embedded_test_server()->GetURL("/empty.html");
  const GURL favicon_url =
      embedded_test_server()->GetURL("/favicon/page_with_favicon.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), initial_url));

  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);
  const int32_t tab_id = tab->GetHandle().raw_value();

  base::test::TestFuture<const std::optional<GURL>&> revoked_future;
  handler_->WaitForTabFaviconLoad(tab_id, revoked_future.GetCallback());
  ASSERT_FALSE(revoked_future.IsReady());

  // Revoking eligibility before the favicon finishes loading must drop the
  // resolved data URL rather than delivering it asynchronously.
  handler_->set_tab_sharing_eligible(false);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), favicon_url));
  EXPECT_FALSE(revoked_future.Get().has_value());

  // Re-enabling eligibility returns the loaded favicon data URL on the same
  // tab, proving `/favicon/page_with_favicon.html` actually supplied a favicon.
  handler_->set_tab_sharing_eligible(true);
  base::test::TestFuture<const std::optional<GURL>&> allowed_future;
  handler_->WaitForTabFaviconLoad(tab_id, allowed_future.GetCallback());
  std::optional<GURL> data_url = allowed_future.Get();
  ASSERT_TRUE(data_url.has_value());
  EXPECT_TRUE(data_url->spec().starts_with("data:image/png;base64,"));
}

IN_PROC_BROWSER_TEST_F(ContextualSearchboxHandlerBrowserTest,
                       SmartTabSharingActive) {
  base::test::TestFuture<bool> get_future;
  handler_->GetSmartTabSharingActive(get_future.GetCallback());
  EXPECT_FALSE(get_future.Get());

  handler_->SetSmartTabSharingActive(true);

  base::test::TestFuture<bool> get_future2;
  handler_->GetSmartTabSharingActive(get_future2.GetCallback());
  EXPECT_TRUE(get_future2.Get());
}

// The NTP's searchbox handlers outlive the NTP's renderer, and still handle
// the messages it sent before it crashed. If one of those opens a URL in the
// tab, the crashed frame is replaced as soon as the navigation starts, which
// destroys the NTP WebUI and the handlers with it. These tests check that the
// handlers have returned by then; otherwise they would run on in freed memory.
class NtpSearchboxRendererCrashBrowserTest : public InProcessBrowserTest {
 protected:
  NtpSearchboxRendererCrashBrowserTest() {
    // Allow NewTabPageUI to bind composebox::mojom::PageHandlerFactory without
    // a server AIM eligibility response (for builds where
    // fieldtrial_testing_config.json is not applied).
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{omnibox::kAimEnabled},
        /*disabled_features=*/{omnibox::kAimServerEligibilityEnabled});
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    search_test_utils::WaitForTemplateURLServiceToLoad(
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile()));
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), GURL(chrome::kChromeUINewTabPageURL)));
  }

  content::WebContents* web_contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  NewTabPageUI* ntp_ui() {
    return web_contents()->GetWebUI()->GetController()->GetAs<NewTabPageUI>();
  }

  // Kills the NTP's renderer and returns the ID of the frame it leaves behind.
  // The NTP WebUI stays with that frame until the tab navigates.
  content::GlobalRenderFrameHostId KillRenderer() {
    content::ScopedAllowRendererCrashes allow_renderer_crashes;
    content::RenderFrameHost* frame = web_contents()->GetPrimaryMainFrame();
    content::RenderProcessHostWatcher exit_watcher(
        frame->GetProcess(),
        content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
    EXPECT_TRUE(frame->GetProcess()->Shutdown(content::RESULT_CODE_KILLED));
    exit_watcher.Wait();
    EXPECT_FALSE(frame->IsRenderFrameLive());
    EXPECT_TRUE(ntp_ui());
    return frame->GetGlobalId();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(NtpSearchboxRendererCrashBrowserTest, SubmitQuery) {
  mojo::Remote<composebox::mojom::PageHandlerFactory> factory;
  ntp_ui()->BindInterface(factory.BindNewPipeAndPassReceiver());
  testing::NiceMock<MockSearchboxPage> page;
  mojo::Remote<composebox::mojom::PageHandler> composebox_handler;
  mojo::Remote<searchbox::mojom::PageHandler> searchbox_handler;
  factory->CreatePageHandler(composebox_handler.BindNewPipeAndPassReceiver(),
                             page.BindAndGetRemote(),
                             searchbox_handler.BindNewPipeAndPassReceiver());

  const content::GlobalRenderFrameHostId crashed_frame_id = KillRenderer();

  content::DidStartNavigationObserver navigation_observer(web_contents());
  searchbox_handler->SubmitQuery("query", /*mouse_button=*/0, /*alt_key=*/false,
                                 /*ctrl_key=*/false, /*meta_key=*/false,
                                 /*shift_key=*/false,
                                 /*is_voice_search=*/false);
  navigation_observer.Wait();

  EXPECT_NE(web_contents()->GetPrimaryMainFrame()->GetGlobalId(),
            crashed_frame_id);
}

IN_PROC_BROWSER_TEST_F(NtpSearchboxRendererCrashBrowserTest,
                       OpenAutocompleteMatch) {
  mojo::Remote<searchbox::mojom::PageHandlerFactory> factory;
  ntp_ui()->BindInterface(factory.BindNewPipeAndPassReceiver());
  testing::NiceMock<MockSearchboxPage> page;
  base::test::TestFuture<searchbox::mojom::AutocompleteResultPtr> result_future;
  ON_CALL(page, AutocompleteResultChanged)
      .WillByDefault([&](searchbox::mojom::AutocompleteResultPtr result) {
        if (!result->matches.empty() && !result_future.IsReady()) {
          result_future.SetValue(std::move(result));
        }
      });
  mojo::Remote<searchbox::mojom::PageHandler> searchbox_handler;
  factory->CreatePageHandler(page.BindAndGetRemote(),
                             searchbox_handler.BindNewPipeAndPassReceiver());
  searchbox_handler->QueryAutocomplete(
      0, /*tab_id=*/std::nullopt, u"query",
      /*prevent_inline_autocomplete=*/false, 0,
      omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT,
      /*is_on_focus=*/false, /*keyword=*/"",
      searchbox::mojom::InputMethod::kKeyboard);
  searchbox::mojom::AutocompleteResultPtr result = result_future.Take();

  const content::GlobalRenderFrameHostId crashed_frame_id = KillRenderer();

  content::DidStartNavigationObserver navigation_observer(web_contents());
  searchbox_handler->OpenAutocompleteMatch(
      result->sequence_id, /*line=*/0, result->matches[0]->destination_url,
      /*are_matches_showing=*/true, /*mouse_button=*/0,
      searchbox::mojom::ActionModifiers::New(), /*via_keyboard=*/false);
  navigation_observer.Wait();

  EXPECT_NE(web_contents()->GetPrimaryMainFrame()->GetGlobalId(),
            crashed_frame_id);
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
class ContextualSearchboxHandlerDriveSigninPromoBrowserTest
    : public ContextualSearchboxHandlerBrowserTest {
 public:
  ContextualSearchboxHandlerDriveSigninPromoBrowserTest() {
    scoped_feature_list_.Reset();
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{contextual_tasks::kContextualTasksContext,
          {{"ContextualTasksContextSmartTabSharing", "true"}}},
         {contextual_tasks::kContextualTasksForceEntryPointEligibility, {}},
         {omnibox::kComposeboxDriveContextMenuOption, {}},
         {omnibox::kComposeboxDriveContextMenuOptionSigninPromo, {}},
         {switches::kEnableSearchAIModeSigninPromo, {}}},
        {});
  }

  void SetUpInProcessBrowserTestFixture() override {
    ContextualSearchboxHandlerBrowserTest::SetUpInProcessBrowserTestFixture();
    url_loader_factory_helper_.SetUp();
  }

 protected:
  void TriggerDriveSigninPromoAndClickSignInButton() {
    ui::ElementContext context =
        BrowserView::GetBrowserViewForBrowser(browser())->GetElementContext();
    base::RunLoop button_ready_loop;
    auto subscription =
        ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
            kBubbleSignInPromoSignInButtonHasCallback, context,
            base::BindLambdaForTesting(
                [&](ui::TrackedElement*) { button_ready_loop.Quit(); }));

    base::test::TestFuture<searchbox::mojom::DriveUploadResponsePtr> future;
    handler_->OnDriveUploadClicked(future.GetCallback());
    EXPECT_TRUE(future.Wait());

    auto* promo_view = views::AsViewClass<ComposeboxDriveSignInPromoView>(
        views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
            kComposeboxDriveSignInPromoViewId, context));
    ASSERT_NE(promo_view, nullptr);
    promo_view->set_close_on_deactivate(false);
    button_ready_loop.Run();

    auto* sign_in_button = views::AsViewClass<views::Button>(
        promo_view->GetInitiallyFocusedView());
    ASSERT_NE(sign_in_button, nullptr);

    ui::MouseEvent press_event(
        ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
        base::TimeTicks(), ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
    views::test::ButtonTestApi(sign_in_button).NotifyClick(press_event);
  }

  ChromeSigninClientWithURLLoaderHelper url_loader_factory_helper_;
};

IN_PROC_BROWSER_TEST_F(
    ContextualSearchboxHandlerDriveSigninPromoBrowserTest,
    OnDriveUploadClicked_SignedOut_ShowsComposeboxDriveSigninPromo) {
  // Enable context sharing in prefs.
  browser()->GetProfile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  base::test::TestFuture<searchbox::mojom::DriveUploadResponsePtr> future;
  handler_->OnDriveUploadClicked(future.GetCallback());
  EXPECT_TRUE(future.Wait());

  views::View* promo_view =
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kComposeboxDriveSignInPromoViewId,
          BrowserView::GetBrowserViewForBrowser(browser())
              ->GetElementContext());
  EXPECT_NE(promo_view, nullptr);
}

IN_PROC_BROWSER_TEST_F(
    ContextualSearchboxHandlerDriveSigninPromoBrowserTest,
    OnDriveUploadClicked_SigninPending_ShowsComposeboxDriveSigninPromo) {
  // Enable context sharing in prefs.
  browser()->GetProfile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  // Set up primary account in persistent error state (Signin Pending).
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  AccountInfo account_info = signin::MakePrimaryAccountAvailable(
      identity_manager, "test@gmail.com", signin::ConsentLevel::kSignin);
  signin::UpdatePersistentErrorOfRefreshTokenForAccount(
      identity_manager, account_info.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));

  base::test::TestFuture<searchbox::mojom::DriveUploadResponsePtr> future;
  handler_->OnDriveUploadClicked(future.GetCallback());
  EXPECT_TRUE(future.Wait());

  views::View* promo_view =
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kComposeboxDriveSignInPromoViewId,
          BrowserView::GetBrowserViewForBrowser(browser())
              ->GetElementContext());
  EXPECT_NE(promo_view, nullptr);
}

IN_PROC_BROWSER_TEST_F(
    ContextualSearchboxHandlerDriveSigninPromoBrowserTest,
    OnDriveUploadClicked_FromOmniboxPopup_ClosesPopupAndShowsPromo) {
  // Enable context sharing in prefs.
  browser()->GetProfile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  std::unique_ptr<content::WebContents> popup_web_contents =
      CreateAimPopupWebContents();
  OmniboxController* omnibox_controller = BrowserWindow::FromBrowser(browser())
                                              ->GetLocationBar()
                                              ->GetOmniboxController();
  ASSERT_EQ(omnibox_controller->popup_state_manager()->popup_state(),
            OmniboxPopupState::kAim);

  testing::NiceMock<MockSearchboxPage> popup_page;
  auto popup_handler = std::make_unique<TestSearchboxHandler>(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      popup_page.BindAndGetRemote(), browser()->GetProfile(),
      popup_web_contents.get(),
      base::BindLambdaForTesting([&]() { return session_handle_.get(); }));

  base::test::TestFuture<searchbox::mojom::DriveUploadResponsePtr> future;
  popup_handler->OnDriveUploadClicked(future.GetCallback());
  EXPECT_TRUE(future.Wait());

  // The omnibox popup should be closed so it doesn't cover or steal activation
  // from the Drive sign-in promo bubble.
  EXPECT_EQ(omnibox_controller->popup_state_manager()->popup_state(),
            OmniboxPopupState::kNone);

  views::View* promo_view =
      views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
          kComposeboxDriveSignInPromoViewId,
          BrowserView::GetBrowserViewForBrowser(browser())
              ->GetElementContext());
  EXPECT_NE(promo_view, nullptr);
}

IN_PROC_BROWSER_TEST_F(
    ContextualSearchboxHandlerDriveSigninPromoBrowserTest,
    OnDriveUploadClicked_OnNtp_ReusesSingleTabAndRedirectsToNtp) {
  browser()->GetProfile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           chrome::ChromeUINewTabURLAsGURL()));
  ASSERT_EQ(1, browser()->GetTabStripModel()->count());

  TriggerDriveSigninPromoAndClickSignInButton();

  // Clicking "Sign in to Chrome" on an NTP overwrites the existing NTP tab
  // in-place (ShowTabOverwritingNTP) rather than opening a 2nd tab.
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());

  // Simulate completing sign-in from the promo access point. The single tab
  // redirects back to chrome://newtab/.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  signin::MakeAccountAvailable(
      identity_manager,
      signin::AccountAvailabilityOptionsBuilder()
          .AsPrimary(signin::ConsentLevel::kSignin)
          .WithAccessPoint(signin_metrics::AccessPoint::
                               kComposeboxDriveContextMenuOptionBubble)
          .Build("user@gmail.com"));

  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_TRUE(content::WaitForLoadStop(
      browser()->GetTabStripModel()->GetActiveWebContents()));
  EXPECT_EQ(
      chrome::ChromeUINewTabURLAsGURL(),
      browser()->GetTabStripModel()->GetActiveWebContents()->GetVisibleURL());
}

IN_PROC_BROWSER_TEST_F(
    ContextualSearchboxHandlerDriveSigninPromoBrowserTest,
    OnDriveUploadClicked_OnWebpage_OpensNewTabWithNtpRedirect) {
  ASSERT_TRUE(embedded_test_server()->Start());
  browser()->GetProfile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  // Open a foreground webpage tab so the active tab WebContents differs from
  // `handler_`'s initial WebContents (which is now hidden, similar to the
  // Omnibox popup WebContents when triggered from a webpage).
  const GURL webpage_url = embedded_test_server()->GetURL("/empty.html");
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), webpage_url,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());

  TriggerDriveSigninPromoAndClickSignInButton();

  // Clicking the promo button from a non-NTP webpage opens a dedicated sign-in
  // tab, which ComposeboxDriveSignInPromoDelegate redirects to chrome://newtab/
  // once Gaia sign-in completes (even after navigating past the initial
  // signin_url, which sets DiceTabHelper::IsChromeSigninPage() to false).
  EXPECT_EQ(3, browser()->GetTabStripModel()->count());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  signin::MakeAccountAvailable(
      identity_manager,
      signin::AccountAvailabilityOptionsBuilder()
          .AsPrimary(signin::ConsentLevel::kSignin)
          .WithAccessPoint(signin_metrics::AccessPoint::
                               kComposeboxDriveContextMenuOptionBubble)
          .Build("user@gmail.com"));

  EXPECT_EQ(
      chrome::ChromeUINewTabURLAsGURL(),
      browser()->GetTabStripModel()->GetActiveWebContents()->GetVisibleURL());
}

IN_PROC_BROWSER_TEST_F(
    ContextualSearchboxHandlerDriveSigninPromoBrowserTest,
    OnDriveUploadClicked_WebOnlySignedInOnWebpage_StaysOnWebpage) {
  ASSERT_TRUE(embedded_test_server()->Start());
  browser()->GetProfile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  // Set up an account signed into the web only (no Chrome primary account).
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  AccountInfo account_info = signin::MakeAccountAvailable(
      identity_manager,
      signin::AccountAvailabilityOptionsBuilder(
          url_loader_factory_helper_.test_url_loader_factory())
          .WithCookie()
          .Build("webonly@gmail.com"));
  signin::SimulateSuccessfulFetchOfAccountInfo(
      identity_manager, account_info.GetAccountId(),
      std::string(account_info.GetEmail()), account_info.GetGaiaId(),
      /*hosted_domain=*/"", "Full Name", "Given", "en-US",
      /*picture_url=*/"");
  ASSERT_FALSE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  const GURL webpage_url = embedded_test_server()->GetURL("/empty.html");
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), webpage_url,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());

  TriggerDriveSigninPromoAndClickSignInButton();

  // Clicking "Continue as <Name>" signs the user into Chrome without opening a
  // new tab and stays on the current webpage.
  EXPECT_TRUE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(
      webpage_url,
      browser()->GetTabStripModel()->GetActiveWebContents()->GetVisibleURL());
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

class WebuiOmniboxHandlerBrowserTest
    : public ContextualSearchboxHandlerBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    ContextualSearchboxHandlerBrowserTest::SetUpOnMainThread();

    omnibox_controller_ = std::make_unique<OmniboxController>(
        std::make_unique<TestOmniboxClient>());
    omnibox_controller_->SetEditModelForTesting(
        std::make_unique<testing::NiceMock<MockOmniboxEditModel>>(
            omnibox_controller_.get()));

    omnibox_handler_ = std::make_unique<WebuiOmniboxHandler>(
        mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
        omnibox_page_.BindAndGetRemote(),
        /*metrics_reporter=*/nullptr, omnibox_controller_.get(),
        browser()->GetProfile(),
        browser()->GetTabStripModel()->GetActiveWebContents(),
        base::BindLambdaForTesting([&]() { return session_handle_.get(); }));
  }

  void TearDownOnMainThread() override {
    omnibox_handler_.reset();
    omnibox_controller_.reset();
    ContextualSearchboxHandlerBrowserTest::TearDownOnMainThread();
  }

  testing::NiceMock<MockSearchboxPage> omnibox_page_;
  std::unique_ptr<OmniboxController> omnibox_controller_;
  std::unique_ptr<WebuiOmniboxHandler> omnibox_handler_;
};

IN_PROC_BROWSER_TEST_F(WebuiOmniboxHandlerBrowserTest,
                       AddTabContextRejectsTabFromDifferentProfile) {
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  tabs::TabInterface* incognito_tab =
      incognito_browser->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(incognito_tab);
  ASSERT_NE(incognito_tab->GetProfile(), browser()->GetProfile());

  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  omnibox_handler_->AddTabContext(incognito_tab->GetHandle().raw_value(),
                                  /*delay_upload=*/false,
                                  searchbox::mojom::TabAttachmentSource::kOther,
                                  future.GetCallback());

  auto result = future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(),
            contextual_search::ContextUploadErrorType::kBrowserProcessingError);
}

IN_PROC_BROWSER_TEST_F(WebuiOmniboxHandlerBrowserTest,
                       AddTabContextRejectsWhenContentSharingDisabled) {
  browser()->GetProfile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));

  tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(tab);

  base::test::TestFuture<base::expected<
      base::UnguessableToken, contextual_search::ContextUploadErrorType>>
      future;
  omnibox_handler_->AddTabContext(tab->GetHandle().raw_value(),
                                  /*delay_upload=*/false,
                                  searchbox::mojom::TabAttachmentSource::kOther,
                                  future.GetCallback());

  auto result = future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(),
            contextual_search::ContextUploadErrorType::kBrowserProcessingError);
}

// Submits a query from a simulated omnibox AI Mode popup. Parameters: voice
// input, ContextualTasks enabled.
class ContextualSearchboxHandlerOmniboxPopupSubmitTest
    : public ContextualSearchboxHandlerBrowserTest,
      public testing::WithParamInterface<std::tuple<bool, bool>> {
 public:
  ContextualSearchboxHandlerOmniboxPopupSubmitTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {contextual_tasks::kContextualTasksContext,
         {{"ContextualTasksContextSmartTabSharing", "true"}}},
        {contextual_tasks::kContextualTasksForceEntryPointEligibility, {}}};
    std::vector<base::test::FeatureRef> disabled_features;
    if (contextual_tasks_enabled()) {
      enabled_features.push_back({contextual_tasks::kContextualTasks, {}});
    } else {
      disabled_features = {contextual_tasks::kContextualTasks,
                           contextual_tasks::kContextualTasksSidePanel};
    }
    scoped_feature_list_.Reset();
    scoped_feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                       disabled_features);
  }

 protected:
  bool is_voice_search() const { return std::get<0>(GetParam()); }
  bool contextual_tasks_enabled() const { return std::get<1>(GetParam()); }
};

IN_PROC_BROWSER_TEST_P(ContextualSearchboxHandlerOmniboxPopupSubmitTest,
                       NavigatesActiveTabWithGeneratedTransition) {
  search_test_utils::WaitForTemplateURLServiceToLoad(
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile()));

  std::unique_ptr<content::WebContents> popup_web_contents =
      CreateAimPopupWebContents();

  testing::NiceMock<MockSearchboxPage> popup_page;
  auto popup_handler = std::make_unique<TestSearchboxHandler>(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
      popup_page.BindAndGetRemote(), browser()->GetProfile(),
      popup_web_contents.get(),
      base::BindLambdaForTesting([&]() { return session_handle_.get(); }));

  // Read the transition at start, before throttles can cancel or reissue the
  // navigation.
  base::test::TestFuture<ui::PageTransition> transition_future;
  content::NavigationStartObserver observer(
      browser()->GetTabStripModel()->GetActiveWebContents(),
      base::BindLambdaForTesting([&](content::NavigationHandle* handle) {
        if (handle->IsInPrimaryMainFrame() && !transition_future.IsReady()) {
          transition_future.SetValue(handle->GetPageTransition());
        }
      }));
  popup_handler->SubmitQuery("test query", /*mouse_button=*/0,
                             /*alt_key=*/false, /*ctrl_key=*/false,
                             /*meta_key=*/false, /*shift_key=*/false,
                             is_voice_search());

  // Omnibox searches use GENERATED. The actor leave confirmation does not
  // cover LINK navigations.
  const ui::PageTransition transition = transition_future.Get();
  EXPECT_TRUE(
      ui::PageTransitionCoreTypeIs(transition, ui::PAGE_TRANSITION_GENERATED))
      << ui::PageTransitionGetCoreTransitionString(transition);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ContextualSearchboxHandlerOmniboxPopupSubmitTest,
    testing::Combine(testing::Bool(), testing::Bool()),
    [](const testing::TestParamInfo<std::tuple<bool, bool>>& info) {
      return base::StrCat({std::get<0>(info.param) ? "Voice" : "Typed",
                           std::get<1>(info.param) ? "_ContextualTasksOn"
                                                   : "_ContextualTasksOff"});
    });
