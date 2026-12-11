// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/escape.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_timeouts.h"
#include "base/values.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/guest_view/browser/guest_view_base.h"
#include "components/guest_view/browser/guest_view_manager.h"
#include "components/guest_view/browser/guest_view_manager_delegate.h"
#include "components/guest_view/browser/test_guest_view_manager.h"
#include "components/javascript_dialogs/app_modal_dialog_controller.h"
#include "components/javascript_dialogs/app_modal_dialog_view.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/hit_test_region_observer.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/update_user_activation_state_interceptor.h"
#include "extensions/browser/api/extensions_api_client.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/guest_view/extensions_guest_view_manager_delegate.h"
#include "extensions/browser/guest_view/mime_handler_view/mime_handler_stream_manager.h"
#include "extensions/browser/guest_view/mime_handler_view/mime_handler_view_attach_helper.h"
#include "extensions/browser/guest_view/mime_handler_view/mime_handler_view_constants.h"
#include "extensions/browser/guest_view/mime_handler_view/mime_handler_view_guest.h"
#include "extensions/browser/guest_view/mime_handler_view/test_mime_handler_view_guest.h"
#include "extensions/browser/process_manager.h"
#include "extensions/common/constants.h"
#include "extensions/common/mojom/guest_view.mojom.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/result_catcher.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "net/base/url_util.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_response_headers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "printing/buildflags/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "ui/base/page_transition_types.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/view.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(ENABLE_PRINT_PREVIEW)
#include "chrome/browser/printing/test_print_preview_observer.h"
#include "chrome/browser/ui/webui/print_preview/print_preview_ui.h"
#endif

using extensions::ExtensionsAPIClient;
using extensions::MimeHandlerViewGuest;
using extensions::TestMimeHandlerViewGuest;
using guest_view::GuestViewManager;
using guest_view::TestGuestViewManager;
using guest_view::TestGuestViewManagerFactory;

namespace {
// The value of the data is "content to read\n".
const char kDataUrlCsv[] = "data:text/csv;base64,Y29udGVudCB0byByZWFkCg==";

// Dynamically serves the HTML pages used by `SetUpLazyContextSourceDocument()`.
// Static test HTML files cannot be used because `b.com` has JavaScript blocked
// (and its `a.com` subframe must commit without initializing a V8 context), so
// neither page can use script to build URLs with the `EmbeddedTestServer`'s
// runtime-assigned port (such as the cross-origin `<iframe src>` from `b.com`
// to `a.com`).
std::unique_ptr<net::test_server::HttpResponse> HandleLazyContextTestRequest(
    const net::test_server::HttpRequest& request) {
  const GURL url = request.GetURL();
  if (url.path() == "/frame_page.html") {
    std::string src;
    net::GetValueForKeyInQuery(url, "src", &src);
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_content_type("text/html");
    response->set_content(base::StringPrintf(
        "<!doctype html><iframe "
        "style='position:fixed;inset:0;width:100%%;height:100%%;border:0' "
        "src='%s'></iframe>",
        src.c_str()));
    return response;
  }
  if (url.path() == "/target_link.html") {
    std::string href;
    std::string target;
    net::GetValueForKeyInQuery(url, "href", &href);
    net::GetValueForKeyInQuery(url, "target", &target);
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_content_type("text/html");
    response->set_content(base::StringPrintf(
        "<!doctype html><style>a{position:fixed;inset:0;display:block}</style>"
        "<a href='%s' target='%s'>link</a>",
        href.c_str(), target.c_str()));
    return response;
  }
  return nullptr;
}
}  // namespace

class ChromeMimeHandlerViewTest : public extensions::ExtensionApiTest,
                                  public testing::WithParamInterface<bool> {
 public:
  static std::string DescribeParams(
      const testing::TestParamInfo<ParamType>& info) {
    return info.param ? "MPArch" : "InnerWebContents";
  }

  ChromeMimeHandlerViewTest() {
    scoped_feature_list_.InitWithFeatureState(features::kGuestViewMPArch,
                                              GetParam());
  }

  ~ChromeMimeHandlerViewTest() override = default;

  void SetUpOnMainThread() override {
    extensions::ExtensionApiTest::SetUpOnMainThread();

    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&HandleLazyContextTestRequest));
    embedded_test_server()->ServeFilesFromDirectory(
        test_data_dir_.AppendASCII("mime_handler_view"));
    embedded_test_server()->RegisterRequestMonitor(base::BindRepeating(
        &ChromeMimeHandlerViewTest::MonitorRequest, base::Unretained(this)));
    ASSERT_TRUE(StartEmbeddedTestServer());
  }

  void PostRunTestOnMainThread() override {
    // With RenderDocument, navigations involve a RFH swap. These newly created
    // RFHs don't have their unload hang monitors disabled, which can result in
    // the test hanging on cleanup. Wait for any navigations to finish (to
    // guarantee we are past the RFH swap point), and disable the unload hang
    // monitors for any potential new RFHs.
    for (int i = 0; i < browser()->tab_strip_model()->count(); i++) {
      EXPECT_TRUE(content::WaitForLoadStop(
          browser()->tab_strip_model()->GetWebContentsAt(i)));
      content::PrepContentsForBeforeUnloadTest(
          browser()->tab_strip_model()->GetWebContentsAt(i));
    }
    extensions::ExtensionApiTest::PostRunTestOnMainThread();
  }

 protected:
  TestGuestViewManager* GetGuestViewManager() {
    return factory_.GetOrCreateTestGuestViewManager(
        browser()->GetProfile(),
        ExtensionsAPIClient::Get()->CreateGuestViewManagerDelegate());
  }

  const extensions::Extension* LoadTestExtension() {
    const extensions::Extension* extension =
        LoadExtension(test_data_dir_.AppendASCII("mime_handler_view"));
    EXPECT_TRUE(extension);
    EXPECT_EQ(extension_misc::kMimeHandlerPrivateTestExtensionId,
              extension->id());
    return extension;
  }

  void RunTestWithUrl(const GURL& url) {
    // Use the testing subclass of MimeHandlerViewGuest.
    TestMimeHandlerViewGuest::RegisterTestGuestViewType(GetGuestViewManager());

    const extensions::Extension* extension = LoadTestExtension();
    ASSERT_TRUE(extension);

    extensions::ResultCatcher catcher;

    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

    if (!catcher.GetNextResult())
      FAIL() << catcher.message();

    ASSERT_TRUE(GetGuestViewManager()->WaitForSingleGuestViewCreated());
    ASSERT_TRUE(GetEmbedderWebContents());
  }

  void RunTest(const std::string& path) {
    RunTestWithUrl(embedded_test_server()->GetURL("/" + path));
  }

  content::WebContents* GetEmbedderWebContents() {
    return browser()->tab_strip_model()->GetWebContentsAt(0);
  }

  // Navigates tab 0 to `a.com` (with scripts enabled) and opens a helper tab on
  // `b.com` (with scripts blocked by content settings) containing a same-origin
  // `a.com` subframe whose main-world V8 context is not yet initialized.
  // Exposes that subframe's Document on tab 0 as `window.lazyContextDoc` via
  // `NavigateEvent.sourceElement` without initializing the subframe's V8
  // context.
  void SetUpLazyContextSourceDocument() {
    const GURL main_url =
        embedded_test_server()->GetURL("a.com", "/title1.html");
    const GURL link_url = embedded_test_server()->GetURL(
        "a.com", "/target_link.html?href=" +
                     base::EscapeQueryParamValue(main_url.spec() + "#ready",
                                                 /*use_plus=*/true) +
                     "&target=main_tab");
    const GURL blocked_parent_url = embedded_test_server()->GetURL(
        "b.com", "/frame_page.html?src=" +
                     base::EscapeQueryParamValue(link_url.spec(),
                                                 /*use_plus=*/true));

    HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
        ->SetContentSettingDefaultScope(blocked_parent_url, GURL(),
                                        ContentSettingsType::JAVASCRIPT,
                                        CONTENT_SETTING_BLOCK);

    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_url));
    content::WebContents* main_contents = GetEmbedderWebContents();

    content::TestNavigationObserver popup_observer(nullptr);
    popup_observer.StartWatchingNewWebContents();
    ASSERT_TRUE(content::ExecJs(main_contents, content::JsReplace(
                                                   R"(
              window.name = 'main_tab';
              window.lazyContextDocPromise = new Promise(resolve => {
                navigation.addEventListener('navigate', e => {
                  resolve(e.sourceElement.ownerDocument);
                }, {once: true});
              });
              window.helperWin = window.open($1, 'helper_tab');
            )",
                                                   blocked_parent_url)));
    popup_observer.Wait();

    ASSERT_EQ(2, browser()->tab_strip_model()->count());
    content::WebContents* helper_contents =
        browser()->tab_strip_model()->GetWebContentsAt(1);
    ASSERT_TRUE(content::WaitForLoadStop(helper_contents));
    content::RenderFrameHost* child_rfh =
        content::ChildFrameAt(helper_contents->GetPrimaryMainFrame(), 0);
    ASSERT_TRUE(child_rfh);

    content::WaitForHitTestData(child_rfh);
    content::SimulateMouseClickAt(
        helper_contents, 0, blink::WebMouseEvent::Button::kLeft,
        child_rfh->GetView()->TransformPointToRootCoordSpace(
            gfx::Point(10, 10)));

    ASSERT_EQ(true, content::EvalJs(main_contents,
                                    "(async () => {"
                                    "  window.lazyContextDoc = "
                                    "      await window.lazyContextDocPromise;"
                                    "  return !!window.lazyContextDoc;"
                                    "})()"));

    // Re-allow JavaScript for `b.com` now that `child_rfh` has already
    // committed without initializing its main-world V8 context. Because
    // JavaScript was blocked at commit time, Blink skipped
    // `DidClearWindowObject()`, so `DomAutomationController` did not force V8
    // context creation. Re-allowing JavaScript here allows the non-PDF test
    // `MimeHandlerView` plugin (`text/csv`) via
    // `PluginUtils::GetPluginContentSetting()` without retroactively creating
    // `child_rfh`'s V8 context.
    HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
        ->SetContentSettingDefaultScope(blocked_parent_url, GURL(),
                                        ContentSettingsType::JAVASCRIPT,
                                        CONTENT_SETTING_ALLOW);
  }

  int basic_count() const { return basic_count_; }

 private:
  void MonitorRequest(const net::test_server::HttpRequest& request) {
    if (request.relative_url == "/testBasic.csv")
      basic_count_++;
  }

  TestGuestViewManagerFactory factory_;
  int basic_count_ = 0;
  base::test::ScopedFeatureList scoped_feature_list_;

  ChromeMimeHandlerViewTest(const ChromeMimeHandlerViewTest&) = delete;
  ChromeMimeHandlerViewTest& operator=(const ChromeMimeHandlerViewTest&) =
      delete;
};

INSTANTIATE_TEST_SUITE_P(/* no prefix */,
                         ChromeMimeHandlerViewTest,
                         testing::Bool(),
                         ChromeMimeHandlerViewTest::DescribeParams);

namespace {

class UserActivationUpdateWaiter {
 public:
  explicit UserActivationUpdateWaiter(content::RenderFrameHost* rfh)
      : user_activation_interceptor_(rfh) {}
  ~UserActivationUpdateWaiter() = default;

  void Wait() {
    if (user_activation_interceptor_.update_user_activation_state())
      return;
    base::RunLoop run_loop;
    user_activation_interceptor_.set_quit_handler(run_loop.QuitClosure());
    run_loop.Run();
  }

 private:
  content::UpdateUserActivationStateInterceptor user_activation_interceptor_;
};

// A DevToolsAgentHostClient implementation doing nothing.
class StubDevToolsAgentHostClient : public content::DevToolsAgentHostClient {
 public:
  StubDevToolsAgentHostClient() = default;
  ~StubDevToolsAgentHostClient() override = default;
  void AgentHostClosed(content::DevToolsAgentHost* agent_host) override {}
  void DispatchProtocolMessage(content::DevToolsAgentHost* agent_host,
                               base::span<const uint8_t> message) override {}
};

}  // namespace

IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, Embedded) {
  RunTest("test_embedded.html");
  // Sanity check. Navigate the page and verify the guest goes away.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
  auto* gv_manager = GetGuestViewManager();
  gv_manager->WaitForAllGuestsDeleted();
  EXPECT_EQ(1U, gv_manager->num_guests_created());
}

// This test start with an <object> that has a content frame. Then the content
// frame (plugin frame) is navigated to a cross-origin target page. After the
// navigation is completed, the <object> is set to render MimeHandlerView by
// setting its |data| and |type| attributes accordingly.
IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest,
                       EmbedWithInitialCrossOriginFrame) {
  const std::string kTestName = "test_cross_origin_frame";
  std::string cross_origin_url =
      embedded_test_server()->GetURL("b.com", "/test_page.html").spec();
  auto test_url = embedded_test_server()->GetURL(
      "a.com",
      base::StringPrintf("/test_object_with_frame.html?test_data=%s,%s,%s",
                         kTestName.c_str(), cross_origin_url.c_str(),
                         "testEmbedded.csv"));
  RunTestWithUrl(test_url);
}

// This test verifies that navigations on the plugin frame before setting it to
// load MimeHandlerView do not race with the creation of the guest. The test
// loads a page with an <object> which is first navigated to some cross-origin
// domain and then immediately after load, the page triggers a navigation of its
// own to another cross-origin domain. Meanwhile the embedder sets the <object>
// to load a MimeHandlerView. The test passes if MHV loads. This is to catch the
// potential race between the cross-origin renderer initiated navigation and
// the navigation to "about:blank" started from the browser.
//
// Disabled on all platforms due to flakiness: https://crbug.com/40751404.
IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest,
                       DISABLED_NavigationRaceFromEmbedder) {
  const std::string kTestName = "test_navigation_race_embedder";
  auto cross_origin_url =
      embedded_test_server()->GetURL("b.com", "/test_page.html").spec();
  auto test_url = embedded_test_server()->GetURL(
      "a.com",
      base::StringPrintf("/test_object_with_frame.html?test_data=%s,%s,%s",
                         kTestName.c_str(), cross_origin_url.c_str(),
                         "testEmbedded.csv"));
  RunTestWithUrl(test_url);
}

// TODO(ekaramad): Without proper handling of navigation to 'about:blank', this
// test would be flaky. Use TestNavigationManager class and possibly break the
// test into more sub-tests for various scenarios (https://crbug.com/40490789).
// This test verifies that (almost) concurrent navigations in a cross-process
// frame inside an <embed> which is transitioning to a MimeHandlerView will
// not block creation of MimeHandlerView. The test will load some cross-origin
// content in <object> which right after loading will navigate it self to some
// other cross-origin content. On the embedder side, when the first page loads,
// the <object> loads some text/csv content to create a MimeHandlerViewGuest.
// The test passes if MHV loads.
// TODO(crbug.com/40751404): Disabled due to flakes.
IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest,
                       DISABLED_NavigationRaceFromCrossProcessRenderer) {
  const std::string kTestName = "test_navigation_race_cross_origin";
  auto cross_origin_url =
      embedded_test_server()->GetURL("b.com", "/test_page.html").spec();
  auto other_cross_origin_url =
      embedded_test_server()->GetURL("c.com", "/test_page.html").spec();
  auto test_url = embedded_test_server()->GetURL(
      "a.com",
      base::StringPrintf("/test_object_with_frame.html?test_data=%s,%s,%s,%s",
                         kTestName.c_str(), cross_origin_url.c_str(),
                         other_cross_origin_url.c_str(), "testEmbedded.csv"));
  RunTestWithUrl(test_url);
}

// This test verifies that removing embedder RenderFrame will not crash the
// renderer (for context see https://crbug.com/40613417).
IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, EmbedderFrameRemovedNoCrash) {
  RunTest("test_iframe_basic.html");
  auto* guest_view = GetGuestViewManager()->WaitForSingleGuestViewCreated();
  ASSERT_TRUE(guest_view);
  int32_t element_instance_id = guest_view->element_instance_id();
  auto* embedder_web_contents = GetEmbedderWebContents();
  auto* child_frame =
      content::ChildFrameAt(embedder_web_contents->GetPrimaryMainFrame(), 0);
  content::RenderFrameDeletedObserver render_frame_observer(child_frame);
  ASSERT_TRUE(
      content::ExecJs(embedder_web_contents,
                      "document.querySelector('iframe').outerHTML = ''"));
  render_frame_observer.WaitUntilDeleted();
  // Send the IPC. During destruction MHVFC would cause a UaF since it was not
  // removed from the global map.
  mojo::AssociatedRemote<extensions::mojom::MimeHandlerViewContainerManager>
      container_manager;
  embedder_web_contents->GetPrimaryMainFrame()
      ->GetRemoteAssociatedInterfaces()
      ->GetInterface(&container_manager);
  container_manager->DestroyFrameContainer(element_instance_id);
  // Running the following JS code fails if the renderer has crashed.
  ASSERT_TRUE(content::ExecJs(embedder_web_contents, "window.name = 'foo'"));
}

// TODO(ekaramad): Somehow canceling a first dialog in a setup similar to the
// test below pops up another dialog. This is likely due to the navigation to
// about:blank from both the browser side and the embedder side in the method
// HTMLPlugInElement::RequestObjectInternal. Find out the issue and add another
// test here where the dialog is dismissed and the guest not created.
// (https://crbug.com/40490789).
// This test verifies that transitioning a plugin element from text/html to
// application/pdf respects 'beforeunload'. The test specifically checks that
// 'beforeunload' dialog is shown to the user and if the user decides to
// proceed with the transition, MimeHandlerViewGuest is created.
IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest,
                       EmbedWithInitialFrameAcceptBeforeUnloadDialog) {
  // Use the testing subclass of MimeHandlerViewGuest.
  TestMimeHandlerViewGuest::RegisterTestGuestViewType(GetGuestViewManager());
  const extensions::Extension* extension = LoadTestExtension();
  ASSERT_TRUE(extension);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_test_server()->GetURL("a.com", "/test_object_with_frame.html")));
  auto* main_frame =
      browser()->tab_strip_model()->GetWebContentsAt(0)->GetPrimaryMainFrame();
  auto url_with_beforeunload =
      embedded_test_server()->GetURL("b.com", "/test_page.html?beforeunload");
  ASSERT_EQ(true, content::EvalJs(main_frame,
                                  base::StringPrintf(
                                      "object.data = '%s';"
                                      "new Promise(resolve => {"
                                      "  object.onload = () => resolve(true);"
                                      "});",
                                      url_with_beforeunload.spec().c_str())));
  // Give user gesture to the frame, set the <object> to text/csv resource and
  // handle the "beforeunload" dialog.
  content::PrepContentsForBeforeUnloadTest(
      browser()->tab_strip_model()->GetWebContentsAt(0));
  ASSERT_TRUE(content::ExecJs(main_frame,
                              "object.data = './testEmbedded.csv';"
                              "object.type = 'text/csv';"));
  javascript_dialogs::AppModalDialogController* alert =
      ui_test_utils::WaitForAppModalDialog();
  ASSERT_TRUE(alert->is_before_unload_dialog());
  alert->view()->AcceptAppModalDialog();

  EXPECT_TRUE(GetGuestViewManager()->WaitForSingleGuestViewCreated());
}

IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, PostMessage) {
  RunTest("test_postmessage.html");
}

IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, Basic) {
  RunTest("testBasic.csv");
  // Verify that for a navigation to a MimeHandlerView MIME type, exactly one
  // stream is intercepted. This means we do not create a PluginDocument. If a
  // PluginDocument was created here, the |view_id| associated with the
  // stream intercepted from navigation response would be lost (
  // PluginDocument does not talk to a MimeHandlerViewFrameContainer). Then,
  // the newly added <embed> by the PluginDocument would send its own request
  // leading to a total of 2 intercepted streams. The first one (from
  // navigation) would never be released.
  EXPECT_EQ(0U, extensions::MimeHandlerStreamManager::Get(
                    GetEmbedderWebContents()->GetBrowserContext())
                    ->streams_.size());
}

IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, Iframe) {
  RunTest("test_iframe.html");
}

IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, NonAsciiHeaders) {
  RunTest("testNonAsciiHeaders.csv");
}

IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, DataUrl) {
  RunTestWithUrl(GURL(kDataUrlCsv));
}

IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, EmbeddedDataUrlObject) {
  RunTest("test_embedded_data_url_object.html");
}

IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, EmbeddedDataUrlEmbed) {
  RunTest("test_embedded_data_url_embed.html");
}

IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, EmbeddedDataUrlLong) {
  RunTest("test_embedded_data_url_long.html");
}

// Regression test for crbug.com/41239959.
IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, SingleRequest) {
  GURL url(embedded_test_server()->GetURL("/testBasic.csv"));
  RunTest("testBasic.csv");
  EXPECT_EQ(1, basic_count());
}

// Test that a mime handler view can keep a background page alive.
IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, BackgroundPage) {
  extensions::ProcessManager::SetEventPageIdleTimeForTesting(1);
  extensions::ProcessManager::SetEventPageSuspendingTimeForTesting(1);
  RunTest("testBackgroundPage.csv");
}

IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, TargetBlankAnchor) {
  // TODO(crbug.com/40202416): Implement new window creation under MPArch.
  if (base::FeatureList::IsEnabled(features::kGuestViewMPArch)) {
    GTEST_SKIP() << "MPArch implementation skipped. https://crbug.com/40202416";
  }

  RunTest("testTargetBlankAnchor.csv");
  ASSERT_EQ(2, browser()->tab_strip_model()->count());
  EXPECT_TRUE(content::WaitForLoadStop(
      browser()->tab_strip_model()->GetWebContentsAt(1)));
  EXPECT_EQ(
      GURL(url::kAboutBlankURL),
      browser()->tab_strip_model()->GetWebContentsAt(1)->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, BeforeUnload_NoDialog) {
  ASSERT_NO_FATAL_FAILURE(RunTest("testBeforeUnloadNoDialog.csv"));
  auto* web_contents = GetEmbedderWebContents();
  content::PrepContentsForBeforeUnloadTest(web_contents);

  // Wait for a round trip to the outer renderer to ensure any beforeunload
  // toggle IPC has had time to reach the browser.
  ASSERT_TRUE(content::ExecJs(web_contents->GetPrimaryMainFrame(), ""));

  // Try to navigate away from the page. If the beforeunload listener is
  // triggered and a dialog is shown, this navigation will never complete,
  // causing the test to timeout and fail.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
}

IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, BeforeUnload_ShowDialog) {
  ASSERT_NO_FATAL_FAILURE(RunTest("testBeforeUnloadShowDialog.csv"));
  auto* web_contents = GetEmbedderWebContents();
  content::PrepContentsForBeforeUnloadTest(web_contents);

  // Wait for a round trip to the outer renderer to ensure the beforeunload
  // toggle IPC has had time to reach the browser.
  ASSERT_TRUE(content::ExecJs(web_contents->GetPrimaryMainFrame(), ""));

  web_contents->GetController().LoadURL(GURL(url::kAboutBlankURL), {},
                                        ui::PAGE_TRANSITION_TYPED, "");

  javascript_dialogs::AppModalDialogController* before_unload_dialog =
      ui_test_utils::WaitForAppModalDialog();
  EXPECT_TRUE(before_unload_dialog->is_before_unload_dialog());
  EXPECT_FALSE(before_unload_dialog->is_reload());
  before_unload_dialog->OnAccept(std::u16string(), false);
}

IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest,
                       BeforeUnloadEnabled_WithoutUserActivation) {
  ASSERT_NO_FATAL_FAILURE(RunTest("testBeforeUnloadWithUserActivation.csv"));
  auto* web_contents = GetEmbedderWebContents();
  // Prepare frames but don't trigger user activation.
  content::PrepContentsForBeforeUnloadTest(web_contents, false);

  // Even though this test's JS setup enables BeforeUnload dialogs, the dialog
  // is still suppressed here because of lack of user activation.  As a result,
  // the following navigation away from the page works fine.  If a beforeunload
  // dialog were shown, this navigation would fail, causing the test to timeout.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
}

IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest,
                       BeforeUnloadEnabled_WithUserActivation) {
  ASSERT_NO_FATAL_FAILURE(RunTest("testBeforeUnloadWithUserActivation.csv"));
  auto* web_contents = GetEmbedderWebContents();
  // Prepare frames but don't trigger user activation across all frames.
  content::PrepContentsForBeforeUnloadTest(web_contents, false);

  // Make sure we have a guestviewmanager.
  auto* guest_view = GetGuestViewManager()->WaitForSingleGuestViewCreated();
  ASSERT_TRUE(guest_view);

  UserActivationUpdateWaiter activation_waiter(guest_view->GetGuestMainFrame());

  // Activate |guest_view| through a click, then wait until the activation IPC
  // reaches the browser process.
  content::WaitForHitTestData(guest_view->GetGuestMainFrame());
  SimulateMouseClickAt(web_contents, 0, blink::WebMouseEvent::Button::kLeft,
                       guest_view->GetGuestMainFrame()
                           ->GetView()
                           ->TransformPointToRootCoordSpace(gfx::Point(5, 5)));
  activation_waiter.Wait();

  // Wait for a round trip to the outer renderer to ensure any beforeunload
  // toggle IPC has had time to reach the browser.
  ASSERT_TRUE(content::ExecJs(web_contents->GetPrimaryMainFrame(), ""));

  // Try to navigate away, this should invoke a beforeunload dialog.
  web_contents->GetController().LoadURL(GURL(url::kAboutBlankURL), {},
                                        ui::PAGE_TRANSITION_TYPED, "");

  javascript_dialogs::AppModalDialogController* before_unload_dialog =
      ui_test_utils::WaitForAppModalDialog();
  EXPECT_TRUE(before_unload_dialog->is_before_unload_dialog());
  EXPECT_FALSE(before_unload_dialog->is_reload());
  before_unload_dialog->OnAccept(std::u16string(), false);
}

IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest,
                       ActivatePostMessageSupportOnce) {
  RunTest("test_embedded.html");
  // Attach a second <embed>.
  ASSERT_TRUE(content::ExecJs(GetEmbedderWebContents(),
                              "const e = document.createElement('embed');"
                              "e.src = './testEmbedded.csv'; e.type='text/csv';"
                              "document.body.appendChild(e);"));

  EXPECT_TRUE(GetGuestViewManager()->WaitUntilAttachedAndLoaded(
      GetGuestViewManager()->WaitForNextGuestViewCreated()));

  // After load, an IPC has been sent to the renderer to update routing IDs for
  // the guest frame and the content frame (and activate the
  // PostMessageSupport). Run some JS to Ensure no DCHECKs have fired in the
  // embedder process.
  ASSERT_TRUE(content::ExecJs(GetEmbedderWebContents(), "foo = 0;"));
}

// This is a minimized repro for a clusterfuzz crasher and is not really related
// to MimeHandlerView. The test verifies that when
// HTMLPlugInElement::PluginWrapper is called for a plugin with no node document
// frame, the renderer does not crash (see https://966371).
IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest,
                       AdoptNodeInOnLoadDoesNotCrash) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_test_server()->GetURL("/adopt_node_in_onload_no_crash.html")));
  // Run some JavaScript in embedder and make sure it is not crashed.
  ASSERT_TRUE(content::ExecJs(GetEmbedderWebContents(), "true"));
}

// Verifies that sandboxed frames do not create GuestViews (plugins are
// blocked in sandboxed frames).
IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, DoNotLoadInSandboxedFrame) {
  // Use the testing subclass of MimeHandlerViewGuest.
  TestMimeHandlerViewGuest::RegisterTestGuestViewType(GetGuestViewManager());

  const extensions::Extension* extension = LoadTestExtension();
  ASSERT_TRUE(extension);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/test_sandboxed_frame.html")));

  auto* guest_view_manager = GetGuestViewManager();
  // The page contains three <iframes> where two are sandboxed. The expectation
  // is that the sandboxed frames do not end up creating a MimeHandlerView.
  // Therefore, it suffices to wait for one GuestView to be created, then remove
  // the non-sandboxed frame, and ensue there are no GuestViews left.
  if (guest_view_manager->num_guests_created() == 0)
    ASSERT_TRUE(GetGuestViewManager()->WaitForNextGuestViewCreated());
  ASSERT_EQ(1U, guest_view_manager->num_guests_created());

  // Remove the non-sandboxed frame.
  content::RenderFrameHost* main_rfh =
      GetEmbedderWebContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(content::ExecJs(main_rfh, "remove_frame('notsandboxed');"));
  // The page is expected to embed only '1' GuestView. If there is GuestViews
  // embedded inside other frames we should be timing out here.
  guest_view_manager->WaitForAllGuestsDeleted();

  // Since 'sandbox1' has no fallback content, we would render an error page in
  // the iframe. Note that we can't access the contentDocument because error
  // pages have opaque origins (so it's using a different origin than the main
  // frame).
  EXPECT_EQ(false, content::EvalJs(main_rfh, "!!(sandbox1.contentDocument)"));
  // The error page will not be blank.
  EXPECT_EQ(true,
            content::EvalJs(ChildFrameAt(main_rfh, 0),
                            "!!(document.body && document.body.firstChild)"));

  // The document inside 'sandbox2' contains an <object> with fallback content.
  // The expectation is that the <object> fails to load the MimeHandlerView and
  // should show the fallback content instead.
  EXPECT_EQ(true, content::EvalJs(main_rfh, "!!(sandbox2.contentDocument)"));
  EXPECT_EQ(
      "Fallback",
      content::EvalJs(
          main_rfh,
          "sandbox2.contentDocument.getElementById('fallback').innerText"));
}

// Tests that a MimeHandlerViewGuest auto-rejects pointer lock requests.
IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, RejectPointLock) {
  TestMimeHandlerViewGuest::RegisterTestGuestViewType(GetGuestViewManager());

  auto* extension = LoadTestExtension();
  ASSERT_TRUE(extension);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/test_embedded.html")));

  auto* guest_view = GetGuestViewManager()->WaitForSingleGuestViewCreated();
  ASSERT_TRUE(guest_view);
  TestMimeHandlerViewGuest::WaitForGuestLoadStartThenStop(guest_view);

  auto* guest_rfh = guest_view->GetGuestMainFrame();
  EXPECT_EQ(false, content::EvalJs(guest_rfh, R"code(
    var promise = new Promise((resolve, reject) => {
      document.addEventListener('pointerlockchange', () => resolve(true));
      document.addEventListener('pointerlockerror', () => resolve(false));
    });
    document.body.requestPointerLock();
    (async ()=> { return await promise; })();
  )code",
                                   content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                                   1 /* world_id */));
}

IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest,
                       GuestDevToolsReloadsEmbedder) {
  GURL data_url(kDataUrlCsv);
  RunTestWithUrl(data_url);
  auto* embedder_web_contents =
      browser()->tab_strip_model()->GetWebContentsAt(0);
  auto* guest_view = GetGuestViewManager()->WaitForSingleGuestViewCreated();
  EXPECT_NE(embedder_web_contents->GetPrimaryMainFrame(),
            guest_view->GetGuestMainFrame());
  TestMimeHandlerViewGuest::WaitForGuestLoadStartThenStop(guest_view);

  // Load DevTools.
  scoped_refptr<content::DevToolsAgentHost> devtools_agent_host =
      content::DevToolsAgentHost::GetOrCreateFor(guest_view->web_contents());
  StubDevToolsAgentHostClient devtools_agent_host_client;
  devtools_agent_host->AttachClient(&devtools_agent_host_client);

  // Reload via guest's DevTools, embedder should reload.
  content::TestNavigationObserver reload_observer(embedder_web_contents);
  constexpr char kMsg[] = R"({"id":1,"method":"Page.reload"})";
  devtools_agent_host->DispatchProtocolMessage(
      &devtools_agent_host_client, base::byte_span_from_cstring(kMsg));
  reload_observer.Wait();
  devtools_agent_host->DetachClient(&devtools_agent_host_client);
}

// This test verifies that a display:none frame loading a MimeHandlerView type
// will end up creating a MimeHandlerview. NOTE: this is an exception to support
// printing in Google docs (see https://crbug.com/41467620).
IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest,
                       MimeHandlerViewInDisplayNoneFrameForGoogleApps) {
  GURL data_url(
      base::StringPrintf("data:text/html, <iframe src='%s' "
                         "style='display:none'></iframe>,foo2",
                         kDataUrlCsv));
  RunTestWithUrl(data_url);
}

#if BUILDFLAG(ENABLE_PRINT_PREVIEW)
IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, EmbeddedThenPrint) {
  printing::TestPrintPreviewObserver print_observer(/*wait_for_loaded=*/false);
  RunTestWithUrl(embedded_test_server()->GetURL("/test_embedded.html"));
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
  auto* gv_manager = GetGuestViewManager();
  gv_manager->WaitForAllGuestsDeleted();
  EXPECT_EQ(1U, gv_manager->num_guests_created());

  // Verify that print dialog comes up.
  auto* web_contents = browser()->tab_strip_model()->GetActiveWebContents();
  auto* main_frame = web_contents->GetPrimaryMainFrame();
  // Use setTimeout() to prevent ExecJs() from blocking on the print
  // dialog.
  ASSERT_TRUE(content::ExecJs(main_frame,
                              "setTimeout(function() { window.print(); }, 0)"));
  print_observer.WaitUntilPreviewIsReady();
}
#endif

IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, FrameIterationBeforeAttach) {
  TestGuestViewManager* manager = GetGuestViewManager();
  TestMimeHandlerViewGuest::RegisterTestGuestViewType(manager);
  ASSERT_TRUE(LoadTestExtension());
  const GURL initial_url(embedded_test_server()->GetURL("/title1.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), initial_url));

  // Navigate to a page with a MimeHandlerView inside an iframe and pause
  // between the creation of the MimeHandlerView and when it is attached to the
  // placeholder frame inside the iframe.
  base::RunLoop pre_attach_run_loop;
  base::OnceClosure resume_attach;
  auto* web_contents = browser()->tab_strip_model()->GetActiveWebContents();
  auto* mime_handler_view_helper = extensions::MimeHandlerViewAttachHelper::Get(
      web_contents->GetPrimaryMainFrame()->GetProcess()->GetID());
  mime_handler_view_helper->set_resume_attach_callback_for_testing(
      base::BindLambdaForTesting([&](base::OnceClosure resume_closure) {
        resume_attach = std::move(resume_closure);
        pre_attach_run_loop.Quit();
      }));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/test_iframe.html")));
  pre_attach_run_loop.Run();

  auto* guest = manager->GetLastGuestViewCreated();
  auto* guest_main_frame = guest->GetGuestMainFrame();
  content::RenderFrameHost* expected_outermost_rfh =
      web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* expected_embedder_rfh =
      content::ChildFrameAt(expected_outermost_rfh, 0);

  // Ensure that iterating through ancestors is correct even when pending
  // attachment.
  EXPECT_EQ(nullptr, guest_main_frame->GetParent());
  EXPECT_EQ(guest_main_frame, guest_main_frame->GetMainFrame());
  EXPECT_EQ(nullptr, guest_main_frame->GetParentOrOuterDocument());
  EXPECT_EQ(guest_main_frame, guest_main_frame->GetOutermostMainFrame());
  // In particular, MimeHandlerView should still be considered to have an
  // embedder in this state.
  EXPECT_EQ(expected_embedder_rfh,
            guest_main_frame->GetParentOrOuterDocumentOrEmbedder());
  EXPECT_EQ(expected_outermost_rfh,
            guest_main_frame->GetOutermostMainFrameOrEmbedder());

  // Complete attachment and ensure the results afterwords are consistent with
  // the above.
  std::move(resume_attach).Run();
  manager->WaitUntilAttached(guest);

  EXPECT_EQ(nullptr, guest_main_frame->GetParent());
  EXPECT_EQ(guest_main_frame, guest_main_frame->GetMainFrame());
  EXPECT_EQ(nullptr, guest_main_frame->GetParentOrOuterDocument());
  EXPECT_EQ(guest_main_frame, guest_main_frame->GetOutermostMainFrame());
  EXPECT_EQ(expected_embedder_rfh,
            guest_main_frame->GetParentOrOuterDocumentOrEmbedder());
  EXPECT_EQ(expected_outermost_rfh,
            guest_main_frame->GetOutermostMainFrameOrEmbedder());
}

// Regression test for crbug.com/506375731.
// PostMessageSupport::SetActive() would flush pending messages by iterating
// over a member vector. Malicious JavaScript execution during this flush could
// synchronously detach the frame and delete the PostMessageSupport instance,
// leading to a Use-After-Free during iteration.
IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, SetActiveUAF) {
  TestGuestViewManager* manager = GetGuestViewManager();
  TestMimeHandlerViewGuest::RegisterTestGuestViewType(manager);
  ASSERT_TRUE(LoadTestExtension());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));

  auto* web_contents = GetEmbedderWebContents();

  // 1. Create a "keeper" embed to keep MimeHandlerViewContainerManager alive.
  // 2. Create a "victim" embed.
  // 3. Queue messages with a malicious getter that detaches the victim.
  // 4. When SetActive() flushes the queue, the first message detaches the
  //    frame, which synchronously deletes the PostMessageSupport instance.
  //    Subsequent messages would then access freed memory without the fix.
  // We keep 'e' in window.e to avoid immediate destruction and potential
  // DCHECKs in ~HTMLPlugInElement during the test, focusing on the UAF in
  // PostMessageSupport.
  const char kReproScript[] = R"(
    (async () => {
      const keeper = document.createElement('embed');
      keeper.type = 'text/csv';
      keeper.src = 'testEmbedded.csv';
      document.body.appendChild(keeper);

      const e = document.createElement('embed');
      window.e = e;
      e.type = 'text/csv';
      e.src = 'testEmbedded.csv';
      document.body.appendChild(e);

      while (typeof e.postMessage !== 'function') {
        await new Promise(r => requestAnimationFrame(r));
      }

      e.postMessage({
        get a() {
          window.e.remove();
          return 1;
        }
      });
      e.postMessage(1);
      e.postMessage(2);
      e.postMessage(3);
    })();
  )";

  ASSERT_TRUE(content::ExecJs(web_contents, kReproScript));

  // We expect at least the keeper guest view to be created and loaded.
  guest_view::GuestViewBase* keeper_guest = manager->WaitForNextGuestViewCreated();
  ASSERT_TRUE(keeper_guest);
  ASSERT_TRUE(manager->WaitUntilAttachedAndLoaded(keeper_guest));

  // The victim guest's creation and SetActive() call happen asynchronously.
  // If the fix for crbug.com/506375731 is missing, the renderer will crash
  // with a Use-After-Free during the message flush. If fixed, it returns
  // safely.
  ASSERT_TRUE(content::ExecJs(web_contents, "true"));
}

IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest, PostMessageGetterOverwrite) {
  TestGuestViewManager* manager = GetGuestViewManager();
  TestMimeHandlerViewGuest::RegisterTestGuestViewType(manager);
  ASSERT_TRUE(LoadTestExtension());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));

  auto* web_contents = GetEmbedderWebContents();

  const char kSetupScript[] = R"(
    (() => {
      const iframe = document.createElement('iframe');
      iframe.src = 'testEmbedded.csv';
      document.body.appendChild(iframe);
    })();
  )";

  ASSERT_TRUE(content::ExecJs(web_contents, kSetupScript));

  guest_view::GuestViewBase* guest = manager->WaitForNextGuestViewCreated();
  ASSERT_TRUE(guest);
  ASSERT_TRUE(manager->WaitUntilAttachedAndLoaded(guest));

  // This replaces the internal embed element with our own frame of the same
  // name. The new frame has a custom getter for the postMessage property, which
  // destroys the parent iframe when accessed. Then we trigger a postMessage.
  // The implementation should be robust to this manipulation.
  // See https://crbug.com/516910450
  const char kReproScript[] = R"(
    (async () => {
      const iframe = document.querySelector('iframe');
      while (typeof iframe.contentDocument.querySelector('embed')?.postMessage
                 !== 'function') {
        await new Promise(r => setTimeout(r));
      }
      let innerEmbed = iframe.contentDocument.querySelector('embed');
      let internalid = innerEmbed.getAttribute('internalid');
      let savedPostMessage = innerEmbed.postMessage;

      innerEmbed.remove();
      let evilFrame = iframe.contentDocument.createElement('iframe');
      evilFrame.name = internalid;
      iframe.contentDocument.body.appendChild(evilFrame);

      Object.defineProperty(evilFrame.contentWindow, 'postMessage', {
        configurable: true,
        get() {
          iframe.remove();
          return function() {};
        }
      });

      savedPostMessage({});
    })();
  )";

  ASSERT_TRUE(content::ExecJs(web_contents, kReproScript));
}

namespace {

// Creates an empty `<iframe>` (`nav_target_frame`) on `main_rfh`, appends an
// `<embed>` for `csv_url` to capture `window.savedPostMessage` (optionally
// queueing a message before removing the element), and reparents that `<embed>`
// into `main_rfh` as an HTML frame hosting `location.href` with a child
// `<iframe>` recording any received messages into `window.receivedOrigins`.
bool SetUpReparentedEmbed(content::RenderFrameHost* main_rfh,
                          const GURL& csv_url,
                          bool queue_message_before_reparent) {
  const std::string script = content::JsReplace(
      R"(
        (async () => {
          const frame = document.createElement('iframe');
          frame.name = 'nav_target_frame';
          document.body.appendChild(frame);

          const firstEmbed = frame.contentDocument.createElement('embed');
          firstEmbed.type = 'text/csv';
          firstEmbed.src = $1;
          frame.contentDocument.body.appendChild(firstEmbed);
          while (typeof firstEmbed.postMessage !== 'function') {
            await new Promise(r => requestAnimationFrame(r));
          }
          window.savedPostMessage = firstEmbed.postMessage;
          if ($2) {
            window.savedPostMessage('queued_before_reparent');
          }

          firstEmbed.remove();
          firstEmbed.type = 'text/html';
          firstEmbed.src = location.href;
          const holderLoaded = new Promise(resolve => {
            firstEmbed.onload = resolve;
          });
          document.body.appendChild(firstEmbed);
          await holderLoaded;

          const innerFrame = window[1].document.createElement('iframe');
          window[1].document.body.appendChild(innerFrame);
          window.holderInnerWindow = innerFrame.contentWindow;
          window.receivedOrigins = [];
          window.holderInnerWindow.addEventListener('message', event => {
            if (event.data !== 'flush_sentinel') {
              window.receivedOrigins.push(event.origin);
            }
          });
          window.invokeAndFlushSavedPostMessage = async () => {
            window.savedPostMessage(() => {});
            window.savedPostMessage('sample_data');
            await new Promise(resolve => {
              window.holderInnerWindow.addEventListener(
                  'message', function onFlush(event) {
                    if (event.data === 'flush_sentinel') {
                      window.holderInnerWindow.removeEventListener(
                          'message', onFlush);
                      resolve();
                    }
                  });
              window.holderInnerWindow.postMessage('flush_sentinel', '*');
            });
            return window.receivedOrigins;
          };
          return true;
        })();
      )",
      csv_url, queue_message_before_reparent);
  return content::EvalJs(main_rfh, script) == true;
}

}  // namespace

// Regression test for crbug.com/589215599: verifies that a retained
// `embed.postMessage` function from an initial empty document cannot be invoked
// in the newly committed document's realm across a same-site cross-origin
// navigation that reuses the `RenderFrame`.
IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest,
                       RetainedPostMessageClearedAcrossSameSiteNavigation) {
  TestGuestViewManager* manager = GetGuestViewManager();
  TestMimeHandlerViewGuest::RegisterTestGuestViewType(manager);
  ASSERT_TRUE(LoadTestExtension());

  const GURL origin_a_url =
      embedded_test_server()->GetURL("a.example.com", "/basic_page.html");
  const GURL csv_url =
      embedded_test_server()->GetURL("a.example.com", "/testEmbedded.csv");
  const GURL origin_b_url =
      embedded_test_server()->GetURL("b.example.com", "/basic_page.html");

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), origin_a_url));
  content::WebContents* web_contents = GetEmbedderWebContents();
  content::RenderFrameHost* main_rfh = web_contents->GetPrimaryMainFrame();

  ASSERT_TRUE(SetUpReparentedEmbed(main_rfh, csv_url,
                                   /*queue_message_before_reparent=*/false));
  ASSERT_TRUE(content::ExecJs(main_rfh, content::JsReplace(
                                            R"(
            const frame = document.getElementsByName('nav_target_frame')[0];
            const secondEmbed = frame.contentDocument.createElement('embed');
            secondEmbed.type = 'text/csv';
            secondEmbed.src = $1;
            frame.contentDocument.body.appendChild(secondEmbed);
          )",
                                            csv_url)));

  guest_view::GuestViewBase* guest = manager->WaitForNextGuestViewCreated();
  ASSERT_TRUE(guest);
  ASSERT_TRUE(manager->WaitUntilAttachedAndLoaded(guest));

  content::RenderFrameHost* frame_rfh_before =
      content::ChildFrameAt(main_rfh, 0);
  ASSERT_TRUE(frame_rfh_before);
  ASSERT_EQ("nav_target_frame", frame_rfh_before->GetFrameName());
  // Flush the channel-associated interface so `DidLoad()` runs in the renderer
  // before navigating the iframe.
  ASSERT_TRUE(content::ExecJs(frame_rfh_before, "true"));

  const std::string kNavigateAndCheckScript = content::JsReplace(
      R"(
        new Promise(resolve => {
          const frame = document.getElementsByName('nav_target_frame')[0];
          const {port1, port2} = new MessageChannel();
          port1.onmessage = () => {
            resolve(window.invokeAndFlushSavedPostMessage());
          };
          frame.contentWindow.onpagehide = () => port2.postMessage(0);
          frame.src = $1;
        });
      )",
      origin_b_url);

  content::TestNavigationObserver nav_observer(web_contents);
  content::EvalJsResult eval_result =
      content::EvalJs(main_rfh, kNavigateAndCheckScript);
  nav_observer.Wait();

  content::RenderFrameHost* frame_rfh_after =
      content::ChildFrameAt(main_rfh, 0);
  ASSERT_TRUE(frame_rfh_after);
  // First navigation from the initial empty document reuses the RenderFrame.
  ASSERT_EQ(frame_rfh_before, frame_rfh_after);
  ASSERT_EQ(url::Origin::Create(origin_b_url),
            frame_rfh_after->GetLastCommittedOrigin());

  EXPECT_EQ(base::ListValue(), eval_result);
}

// Regression test for crbug.com/586382780: verifies that a queued `postMessage`
// on a reparented `<embed>` from an initial empty document is not activated and
// flushed with the victim's origin when the iframe performs a same-site
// cross-origin navigation (reusing the `RenderFrame`) to a page embedding the
// same resource URL.
IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest,
                       QueuedPostMessageClearedAcrossSameSiteNavigation) {
  TestGuestViewManager* manager = GetGuestViewManager();
  TestMimeHandlerViewGuest::RegisterTestGuestViewType(manager);
  ASSERT_TRUE(LoadTestExtension());

  const GURL origin_a_url =
      embedded_test_server()->GetURL("a.example.com", "/basic_page.html");
  const GURL post_message_csv_url =
      embedded_test_server()->GetURL("b.example.com", "/testPostMessage.csv");
  const GURL post_message_page_url =
      embedded_test_server()->GetURL("b.example.com", "/test_postmessage.html");

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), origin_a_url));
  content::WebContents* web_contents = GetEmbedderWebContents();
  content::RenderFrameHost* main_rfh = web_contents->GetPrimaryMainFrame();

  ASSERT_TRUE(SetUpReparentedEmbed(main_rfh, post_message_csv_url,
                                   /*queue_message_before_reparent=*/true));

  content::RenderFrameHost* frame_rfh_before =
      content::ChildFrameAt(main_rfh, 0);
  ASSERT_TRUE(frame_rfh_before);

  extensions::ResultCatcher catcher;
  content::TestNavigationObserver nav_observer(web_contents);
  ASSERT_TRUE(content::ExecJs(
      main_rfh,
      content::JsReplace(
          "document.getElementsByName('nav_target_frame')[0].src = $1;",
          post_message_page_url)));

  guest_view::GuestViewBase* guest = manager->WaitForNextGuestViewCreated();
  ASSERT_TRUE(guest);
  ASSERT_TRUE(manager->WaitUntilAttachedAndLoaded(guest));
  nav_observer.Wait();

  content::RenderFrameHost* frame_rfh_after =
      content::ChildFrameAt(main_rfh, 0);
  ASSERT_TRUE(frame_rfh_after);
  ASSERT_EQ(frame_rfh_before, frame_rfh_after);
  ASSERT_EQ(url::Origin::Create(post_message_page_url),
            frame_rfh_after->GetLastCommittedOrigin());
  // Flush the channel-associated interface so `DidLoad()` has been processed.
  ASSERT_TRUE(content::ExecJs(frame_rfh_after, "true"));

  EXPECT_EQ(
      base::ListValue(),
      content::EvalJs(main_rfh, "window.invokeAndFlushSavedPostMessage()"));

  // The newly committed document's own `MimeHandlerView` should still activate
  // and complete its `postMessage` exchange.
  EXPECT_TRUE(catcher.GetNextResult()) << catcher.message();
}

// Verifies that reparenting an `<embed>` out of its source frame causes
// `DidLoad()` to discard its stale `MimeHandlerViewFrameContainer` and still
// activate a subsequent `<embed>` with the same resource URL in the same
// document.
IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest,
                       ReparentedEmbedDoesNotHijackDidLoad) {
  TestGuestViewManager* manager = GetGuestViewManager();
  TestMimeHandlerViewGuest::RegisterTestGuestViewType(manager);
  ASSERT_TRUE(LoadTestExtension());

  const GURL page_url =
      embedded_test_server()->GetURL("a.example.com", "/basic_page.html");
  const GURL csv_url =
      embedded_test_server()->GetURL("a.example.com", "/testPostMessage.csv");

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));
  content::RenderFrameHost* main_rfh =
      GetEmbedderWebContents()->GetPrimaryMainFrame();

  ASSERT_TRUE(SetUpReparentedEmbed(main_rfh, csv_url,
                                   /*queue_message_before_reparent=*/true));
  ASSERT_TRUE(content::ExecJs(main_rfh, content::JsReplace(
                                            R"(
            const frame = document.getElementsByName('nav_target_frame')[0];
            const secondEmbed = frame.contentDocument.createElement('embed');
            secondEmbed.type = 'text/csv';
            secondEmbed.src = $1;
            frame.contentDocument.body.appendChild(secondEmbed);
          )",
                                            csv_url)));

  guest_view::GuestViewBase* guest = manager->WaitForNextGuestViewCreated();
  ASSERT_TRUE(guest);
  ASSERT_TRUE(manager->WaitUntilAttachedAndLoaded(guest));

  content::RenderFrameHost* child_rfh = content::ChildFrameAt(main_rfh, 0);
  ASSERT_TRUE(child_rfh);
  ASSERT_TRUE(content::ExecJs(child_rfh, "true"));

  EXPECT_EQ(
      base::ListValue(),
      content::EvalJs(main_rfh, "window.invokeAndFlushSavedPostMessage()"));

  const char kEchoScript[] = R"(
    new Promise(resolve => {
      const frame = document.getElementsByName('nav_target_frame')[0];
      const secondEmbed = frame.contentDocument.querySelector('embed');
      window.addEventListener('message', event => resolve(event.data),
                              {once: true});
      secondEmbed.postMessage('hey');
    });
  )";
  EXPECT_EQ("hey", content::EvalJs(main_rfh, kEchoScript));
}

// Verifies that synchronous destruction of `extensions::PostMessageSupport` via
// JavaScript setters triggered during lazy V8 context initialization inside
// `blink::WebFrame::GlobalProxy()` in
// `extensions::PostMessageSupport::PostJavaScriptMessage()`:
// - does not cause a heap-use-after-free,
// - does not crash the renderer process.
// Regression test for https://crbug.com/569674220.
IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest,
                       PostMessageTargetContextCreationDestroysSupport) {
  // Register the test `extensions::MimeHandlerViewGuest` and navigate to the
  // test page.
  TestGuestViewManager* manager = GetGuestViewManager();
  TestMimeHandlerViewGuest::RegisterTestGuestViewType(manager);
  ASSERT_TRUE(LoadTestExtension());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));

  auto* web_contents = GetEmbedderWebContents();

  // Create an `<iframe>` that loads a `MimeHandlerView` resource so that the
  // `<iframe>`'s document is the template page managed by
  // `extensions::MimeHandlerViewContainerManager`.
  const char kSetupScript[] = R"(
    (() => {
      const iframe = document.createElement('iframe');
      iframe.src = 'testEmbedded.csv';
      document.body.appendChild(iframe);
    })();
  )";
  ASSERT_TRUE(content::ExecJs(web_contents, kSetupScript));

  // Wait for the guest view to be created, attached, and loaded so that
  // `extensions::PostMessageSupport::is_active()` is true.
  {
    SCOPED_TRACE("Waiting for guest view to be created and loaded");
    guest_view::GuestViewBase* guest = manager->WaitForNextGuestViewCreated();
    ASSERT_TRUE(guest);
    ASSERT_TRUE(manager->WaitUntilAttachedAndLoaded(guest));
  }

  // Replace the internal `<embed>` element inside `iframe` with a same-named
  // sandboxed `<iframe>` in the top document whose V8 context is lazily
  // initialized during `savedPostMessage({})`.
  const char kReproScript[] = R"(
    (async () => {
      // Wait for the inner `<embed>` to expose its `postMessage` binding, save
      // a reference to it, and remove the `<embed>` so its frame name
      // (`internalid`) can be reused.
      const iframe = document.querySelector('iframe');
      while (typeof iframe.contentDocument.querySelector('embed')?.postMessage
                 !== 'function') {
        await new Promise(r => setTimeout(r));
      }
      const innerEmbed = iframe.contentDocument.querySelector('embed');
      const internalid = innerEmbed.getAttribute('internalid');
      const savedPostMessage = innerEmbed.postMessage;
      innerEmbed.remove();

      // Create a replacement frame with `name = internalid` and
      // `sandbox="allow-same-origin"` so its main-world V8 context is not
      // initialized until `savedPostMessage({})` accesses its window proxy.
      const target = document.createElement('iframe');
      target.name = internalid;
      target.setAttribute('sandbox', 'allow-same-origin');
      target.srcdoc = '<iframe srcdoc="<iframe name=below></iframe>"></iframe>';
      const targetLoaded = new Promise(resolve => {
        target.onload = resolve;
      });
      document.body.appendChild(target);
      await targetLoaded;

      // Name `target`'s child frame `'chrome'` (reached via its grandchild so
      // `target.contentWindow` is not accessed early) so `window.chrome` on
      // `target` resolves to `child` during lazy V8 context creation.
      const child = window.open('', 'below').parent;
      child.name = 'chrome';

      // When `LoadTimesBindings::Install()` sets `chrome.loadTimes` during
      // `target`'s V8 context creation, remove `iframe` to synchronously
      // destroy `extensions::PostMessageSupport` inside `savedPostMessage({})`.
      let loadTimesSetterRan = false;
      Object.defineProperty(child, 'loadTimes', {
        configurable: true,
        set() {
          loadTimesSetterRan = true;
          iframe.remove();
        }
      });

      if (loadTimesSetterRan) {
        return false;
      }
      savedPostMessage({});
      return loadTimesSetterRan;
    })();
  )";

  // Executing `kReproScript` invokes `savedPostMessage({})` and returns true
  // only if the `loadTimes` setter ran synchronously during that call.
  EXPECT_EQ(true, content::EvalJs(web_contents, kReproScript));
}

// Verifies that synchronous destruction of `extensions::PostMessageSupport`
// during lazy V8 context initialization of the source frame inside
// `extensions::PostMessageSupport::SetActive()` is handled safely without
// crashing the renderer process.
IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest,
                       SetActiveSourceContextCreationDestroysSupport) {
  TestGuestViewManager* manager = GetGuestViewManager();
  TestMimeHandlerViewGuest::RegisterTestGuestViewType(manager);
  ASSERT_TRUE(LoadTestExtension());
  ASSERT_NO_FATAL_FAILURE(SetUpLazyContextSourceDocument());

  content::WebContents* main_contents = GetEmbedderWebContents();

  const char kQueueAndSetupSetterScript[] = R"(
    (async () => {
      const doc = window.lazyContextDoc;
      doc.body.innerHTML =
          '<embed src="/testEmbedded.csv" type="text/csv"><iframe></iframe>';
      const [embed, frame] = doc.body.children;
      const childWin = frame.contentWindow;
      childWin.name = 'chrome';

      while (typeof embed.postMessage !== 'function') {
        await new Promise(r => setTimeout(r, 0));
      }
      const savedPostMessage = embed.postMessage;

      let setterRan = false;
      window.activationSetterDone = new Promise(resolve => {
        Object.defineProperty(childWin, 'loadTimes', {
          configurable: true,
          set() {
            setterRan = true;
            embed.remove();
            savedPostMessage('during_init');
            setTimeout(() => resolve(true), 0);
          }
        });
      });

      if (setterRan) {
        return false;
      }
      savedPostMessage('queued_before_load');
      return !setterRan;
    })();
  )";

  ASSERT_EQ(true, content::EvalJs(main_contents, kQueueAndSetupSetterScript));
  EXPECT_EQ(true,
            content::EvalJs(main_contents, "window.activationSetterDone"));
  manager->WaitForAllGuestsDeleted();
}

// Verifies that if `extensions::PostMessageSupport::SetActive()` ran while the
// message queue was empty (leaving the source frame's V8 context
// uninitialized), detaching the `<embed>` element during lazy source context
// initialization inside `PostMessageSupport::PostJavaScriptMessage()`
// re-validates the target frame and does not dereference a detached frame.
IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest,
                       PostMessageSourceContextCreationDetachesTarget) {
  TestGuestViewManager* manager = GetGuestViewManager();
  TestMimeHandlerViewGuest::RegisterTestGuestViewType(manager);
  ASSERT_TRUE(LoadTestExtension());
  ASSERT_NO_FATAL_FAILURE(SetUpLazyContextSourceDocument());

  content::WebContents* main_contents = GetEmbedderWebContents();

  const char kInsertEmbedScript[] = R"(
    (async () => {
      const doc = window.lazyContextDoc;
      doc.body.innerHTML =
          '<embed src="/testEmbedded.csv" type="text/csv"><iframe></iframe>';
      const [embed, frame] = doc.body.children;
      const childWin = frame.contentWindow;
      childWin.name = 'chrome';

      while (typeof embed.postMessage !== 'function') {
        await new Promise(r => setTimeout(r, 0));
      }
      window.savedPostMessage = embed.postMessage;
      window.targetEmbed = embed;
      window.setterRan = false;
      Object.defineProperty(childWin, 'loadTimes', {
        configurable: true,
        set() {
          window.setterRan = true;
          window.targetEmbed.remove();
        }
      });
      return !window.setterRan;
    })();
  )";

  ASSERT_EQ(true, content::EvalJs(main_contents, kInsertEmbedScript));

  guest_view::GuestViewBase* guest = manager->WaitForSingleGuestViewCreated();
  ASSERT_TRUE(guest);
  ASSERT_TRUE(manager->WaitUntilAttachedAndLoaded(guest));

  // No messages were queued, so `SetActive()` left the source context
  // uninitialized; sending a message now initializes it and detaches `embed`.
  EXPECT_EQ(false, content::EvalJs(main_contents, "window.setterRan"));
  EXPECT_EQ(true, content::EvalJs(main_contents,
                                  "window.savedPostMessage('after_load');"
                                  "window.setterRan"));
  manager->WaitForAllGuestsDeleted();
}

// Verifies that queued messages in a same-origin embedder frame with an
// uninitialized V8 context are still delivered in order once `SetActive()`
// initializes the context without detaching the `<embed>`.
IN_PROC_BROWSER_TEST_P(ChromeMimeHandlerViewTest,
                       SetActiveDeliversQueuedMessagesOnLazyContextCreation) {
  TestGuestViewManager* manager = GetGuestViewManager();
  TestMimeHandlerViewGuest::RegisterTestGuestViewType(manager);
  ASSERT_TRUE(LoadTestExtension());
  ASSERT_NO_FATAL_FAILURE(SetUpLazyContextSourceDocument());

  extensions::ResultCatcher catcher;
  content::WebContents* main_contents = GetEmbedderWebContents();

  const char kQueueMessagesScript[] = R"(
    (async () => {
      const doc = window.lazyContextDoc;
      doc.body.innerHTML =
          '<embed src="/testPostMessage.csv" type="text/csv"><iframe></iframe>';
      const [embed, frame] = doc.body.children;
      const childWin = frame.contentWindow;
      childWin.name = 'chrome';

      while (typeof embed.postMessage !== 'function') {
        await new Promise(r => setTimeout(r, 0));
      }
      const savedPostMessage = embed.postMessage;

      window.setterRan = false;
      Object.defineProperty(childWin, 'loadTimes', {
        configurable: true,
        set() {
          window.setterRan = true;
        }
      });

      if (window.setterRan) {
        return false;
      }
      // Queue the message sequence expected by `testPostMessage` in index.js.
      savedPostMessage('hey');
      savedPostMessage(100);
      savedPostMessage(25.0);
      savedPostMessage('succeed');
      return !window.setterRan;
    })();
  )";

  ASSERT_EQ(true, content::EvalJs(main_contents, kQueueMessagesScript));
  ASSERT_TRUE(catcher.GetNextResult()) << catcher.message();
  EXPECT_EQ(true, content::EvalJs(main_contents, "window.setterRan"));
}
