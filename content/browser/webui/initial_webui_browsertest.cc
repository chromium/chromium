// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ref_counted_memory.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "content/browser/renderer_host/navigation_controller_impl.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/browser/webui/web_ui_data_source_impl.h"
#include "content/common/features.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/webui_config.h"
#include "content/public/browser/webui_config_map.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/common/url_utils.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_content_browser_client.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/test_devtools_protocol_client.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_ui_browsertest_util.h"
#include "content/shell/browser/shell.h"
#include "content/test/content_browser_test_utils_internal.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace content {

namespace {

class TestWebUIV2EnabledConfig : public DefaultWebUIConfig<WebUIController> {
 public:
  explicit TestWebUIV2EnabledConfig(std::string_view host)
      : DefaultWebUIConfig("chrome", host) {}
  bool SupportsInProcessResourceLoadingV2() const override { return true; }
};

class TestInitialWebUIConfig : public TestWebUIV2EnabledConfig {
 public:
  explicit TestInitialWebUIConfig(std::string_view host)
      : TestWebUIV2EnabledConfig(host) {}
  bool IsInitialWebUI() const override { return true; }
};

class TestWebUIV2DisabledConfig : public DefaultWebUIConfig<WebUIController> {
 public:
  explicit TestWebUIV2DisabledConfig(std::string_view host)
      : DefaultWebUIConfig("chrome", host) {}
  bool SupportsInProcessResourceLoadingV2() const override { return false; }
};

class InitialWebUINavigationRecorder : public WebContentsObserver {
 public:
  explicit InitialWebUINavigationRecorder(WebContents* web_contents)
      : WebContentsObserver(web_contents) {}

  void DidStartNavigation(NavigationHandle* navigation_handle) override {
    last_is_initial_webui_ = navigation_handle->IsInitialWebUINavigation();
  }

  std::optional<bool> last_is_initial_webui() const {
    return last_is_initial_webui_;
  }

 private:
  std::optional<bool> last_is_initial_webui_;
};

class TopChromeWebUIContentBrowserClient
    : public ContentBrowserTestContentBrowserClient {
 public:
  TopChromeWebUIContentBrowserClient() = default;

  TopChromeWebUIContentBrowserClient(
      const TopChromeWebUIContentBrowserClient&) = delete;
  TopChromeWebUIContentBrowserClient& operator=(
      const TopChromeWebUIContentBrowserClient&) = delete;

  bool ShouldUseTopChromeWebUIProcess(const GURL& site_url) override {
    return site_url.SchemeIs("chrome") && site_url.DomainIs("top-chrome");
  }
};

class WebUITestWebUIControllerFactory : public WebUIControllerFactory {
 public:
  std::unique_ptr<WebUIController> CreateWebUIControllerForURL(
      WebUI* web_ui,
      const GURL& url) override {
    return HasWebUIScheme(url) ? std::make_unique<WebUIController>(web_ui)
                               : nullptr;
  }
  WebUI::TypeID GetWebUIType(BrowserContext* browser_context,
                             const GURL& url) override {
    return HasWebUIScheme(url) ? reinterpret_cast<WebUI::TypeID>(1) : nullptr;
  }
  bool UseWebUIForURL(BrowserContext* browser_context,
                      const GURL& url) override {
    return HasWebUIScheme(url);
  }
};

}  // namespace

class InitialWebUINavigationBrowserTest : public ContentBrowserTest {
 public:
  InitialWebUINavigationBrowserTest() {
    WebUIControllerFactory::RegisterFactory(&factory_);
    scoped_feature_list_.InitWithFeatures(
        {features::kInitialWebUI, features::kWebUIInProcessResourceLoadingV2},
        {});
  }

 protected:
  WebContentsImpl* contents() const {
    return static_cast<WebContentsImpl*>(shell()->web_contents());
  }

 private:
  WebUITestWebUIControllerFactory factory_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(InitialWebUINavigationBrowserTest, CommitInitialWebUI) {
  GURL url("chrome://foo.top-chrome");

  auto& config_map = WebUIConfigMap::GetInstance();
  config_map.AddWebUIConfig(
      std::make_unique<TestInitialWebUIConfig>("foo.top-chrome"));
  base::ScopedClosureRunner cleanup_configs(base::BindLambdaForTesting([&]() {
    WebUIConfigMap::GetInstance().RemoveConfig(GURL("chrome://foo.top-chrome"));
  }));

  // Make `url` a Top Chrome WebUI URL.
  TopChromeWebUIContentBrowserClient content_browser_client;

  // Create a new WebContents, since initial WebUI navigations are only allowed
  // to happen as the first navigation in a new WebContents.
  WebContents::CreateParams new_contents_params(contents()->GetBrowserContext(),
                                                contents()->GetSiteInstance());
  // Make sure the initial SiteInstance for the WebContents uses `url` as the
  // site URL, rather than an empty URL. This is required to make sure that the
  // renderer process flags are clear.
  new_contents_params.site_instance =
      SiteInstance::CreateForURL(contents()->GetBrowserContext(), url);
  new_contents_params.is_for_initial_webui = true;
  std::unique_ptr<WebContents> new_web_contents(
      WebContents::Create(new_contents_params));
  NavigationControllerImpl& controller =
      static_cast<NavigationControllerImpl&>(new_web_contents->GetController());

  // Setup a fake resource path for the body. Note that we're adding a direct
  // string response instead of adding a ResourceBundle resource ID. This is
  // different from what happens in production (which will use a resource ID),
  // but this is significantly easier to test.
  WebUIDataSource* source = WebUIDataSource::CreateAndAdd(
      controller.GetBrowserContext(), "foo.top-chrome");
  source->SetResourcePathToResponse("", "<!doctype html><body>bar</body>");

  // Ensure that there are no navigations yet on the new WebContents.
  FrameTreeNode* root = static_cast<WebContentsImpl*>(new_web_contents.get())
                            ->GetPrimaryFrameTree()
                            .root();
  EXPECT_FALSE(root->navigation_request());

  // Navigate to `url`.
  TestNavigationObserver navigation_observer(url);
  navigation_observer.WatchExistingWebContents();
  controller.LoadURLWithParams(NavigationController::LoadURLParams(url));

  // The navigation reached CommitNavigation synchronously, since it is now
  // owned by the primary main RenderFrameHost instead of the root
  // FrameTreeNode.
  EXPECT_FALSE(root->navigation_request());
  EXPECT_TRUE(
      root->current_frame_host()->HasPendingCommitForCrossDocumentNavigation());
  {
    std::vector<base::SafeRef<NavigationHandle>>
        committing_navigation_requests =
            root->current_frame_host()
                ->GetPendingCommitCrossDocumentNavigations();
    EXPECT_EQ(1u, committing_navigation_requests.size());
    EXPECT_EQ(url, committing_navigation_requests[0]->GetURL());
  }
  navigation_observer.Wait();

  // Ensure the navigation successfully commits and loads the body HTML.
  EXPECT_TRUE(navigation_observer.last_navigation_succeeded());
  EXPECT_EQ(navigation_observer.last_navigation_url(), url);

  RenderFrameHostImplWrapper rfh(root->current_frame_host());
  EXPECT_EQ("bar", EvalJs(rfh.get(), "document.body.innerHTML"));

  // Ensure that the process has the correct flag set.
  EXPECT_TRUE(rfh->GetProcess()->IsForTopChromeWebUI());

  // Check that CSP was set.
  {
    const std::vector<network::mojom::ContentSecurityPolicyPtr>& root_csp =
        rfh->policy_container_host()->policies().content_security_policies;
    EXPECT_EQ(1u, root_csp.size());
    EXPECT_EQ(
        "child-src 'none';"
        "object-src 'none';"
        "require-trusted-types-for 'script';"
        "script-src chrome://resources 'self';"
        "trusted-types;frame-ancestors 'none';",
        root_csp[0]->header->header_value);
  }
}

// Tests that a navigation to an initial WebUI URL is a regular navigation in a
// WebContents that is not created for the initial WebUI, e.g. a tab.
IN_PROC_BROWSER_TEST_F(InitialWebUINavigationBrowserTest,
                       RegularNavigationInOtherWebContents) {
  GURL url("chrome://foo.top-chrome");

  auto& config_map = WebUIConfigMap::GetInstance();
  config_map.AddWebUIConfig(
      std::make_unique<TestInitialWebUIConfig>("foo.top-chrome"));
  base::ScopedClosureRunner cleanup_configs(base::BindLambdaForTesting([&]() {
    WebUIConfigMap::GetInstance().RemoveConfig(GURL("chrome://foo.top-chrome"));
  }));

  // Make `url` a Top Chrome WebUI URL.
  TopChromeWebUIContentBrowserClient content_browser_client;

  // Use `SetRequestFilter()` to serve the main HTML from the browser process,
  // since a regular navigation does not load the response body within the
  // renderer process. Also let the page embed itself in a subframe.
  WebUIDataSource* source = WebUIDataSource::CreateAndAdd(
      contents()->GetBrowserContext(), "foo.top-chrome");
  source->SetRequestFilter(
      base::BindRepeating([](const std::string& path) { return path == ""; }),
      base::BindRepeating([](const std::string& path,
                             URLDataSource::GotDataCallback callback) {
        std::move(callback).Run(base::MakeRefCounted<base::RefCountedString>(
            "<!doctype html><body>bar</body>"));
      }));
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::ChildSrc, "child-src 'self';");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::FrameAncestors,
      "frame-ancestors 'self';");
  source->DisableDenyXFrameOptions();

  // The shell's WebContents is not created for the initial WebUI, so the
  // navigation is not an initial WebUI navigation.
  TestNavigationManager navigation(contents(), url);
  shell()->LoadURL(url);
  ASSERT_TRUE(navigation.WaitForRequestStart());
  EXPECT_FALSE(navigation.GetNavigationHandle()->IsInitialWebUINavigation());
  ASSERT_TRUE(navigation.WaitForNavigationFinished());
  EXPECT_TRUE(navigation.was_successful());

  // Unlike the initial WebUI page, the committed page can be navigated away
  // from.
  EXPECT_TRUE(NavigateToURL(shell(), GURL("data:text/html,foo")));

  // Unlike an initial WebUI navigation, the navigation does not have to start
  // from the initial empty document, e.g. a tab that shows another page can
  // navigate to `url`.
  EXPECT_TRUE(NavigateToURL(shell(), url));

  // Unlike an initial WebUI navigation, the navigation can be
  // renderer-initiated.
  EXPECT_TRUE(NavigateToURLFromRenderer(shell(), url));

  // Unlike an initial WebUI navigation, the navigation can be in a subframe.
  TestNavigationObserver subframe_observer(contents());
  EXPECT_TRUE(ExecJs(shell(), JsReplace(R"(
      const frame = document.createElement('iframe');
      frame.src = $1;
      document.body.appendChild(frame);
  )",
                                        url)));
  subframe_observer.Wait();
  EXPECT_TRUE(subframe_observer.last_navigation_succeeded());
  EXPECT_EQ(subframe_observer.last_navigation_url(), url);
}

// Verifies that V2 enablement is based on WebUIConfig.
IN_PROC_BROWSER_TEST_F(InitialWebUINavigationBrowserTest,
                       V2EnabledBasedOnWebUIConfig) {
  GURL v2_enabled_url("chrome://v2-enabled");
  GURL v2_disabled_url("chrome://v2-disabled");

  auto& config_map = WebUIConfigMap::GetInstance();
  config_map.AddWebUIConfig(
      std::make_unique<TestWebUIV2EnabledConfig>("v2-enabled"));
  config_map.AddWebUIConfig(
      std::make_unique<TestWebUIV2DisabledConfig>("v2-disabled"));

  // Cleanup configs on teardown.
  base::ScopedClosureRunner cleanup_configs(base::BindLambdaForTesting([&]() {
    WebUIConfigMap::GetInstance().RemoveConfig(GURL("chrome://v2-enabled"));
    WebUIConfigMap::GetInstance().RemoveConfig(GURL("chrome://v2-disabled"));
  }));

  // Test v2_disabled_url (should NOT have V2 resources in config)
  {
    WebContents::CreateParams new_contents_params(
        contents()->GetBrowserContext());
    new_contents_params.site_instance = SiteInstance::CreateForURL(
        contents()->GetBrowserContext(), v2_disabled_url);
    std::unique_ptr<WebContents> new_web_contents(
        WebContents::Create(new_contents_params));
    NavigationControllerImpl& controller =
        static_cast<NavigationControllerImpl&>(
            new_web_contents->GetController());

    WebUIDataSource* source = WebUIDataSource::CreateAndAdd(
        controller.GetBrowserContext(), "v2-disabled");
    // Use SetRequestFilter to serve the main HTML so it loads successfully.
    source->SetRequestFilter(
        base::BindRepeating([](const std::string& path) { return path == ""; }),
        base::BindRepeating([](const std::string& path,
                               URLDataSource::GotDataCallback callback) {
          std::move(callback).Run(base::MakeRefCounted<base::RefCountedString>(
              "<!doctype html><body>disabled</body>"));
        }));
    // Enable strings.m.js generation.
    source->UseStringsJs();
    source->AddString("dummy", "value");

    TestNavigationObserver navigation_observer(v2_disabled_url);
    navigation_observer.WatchExistingWebContents();
    controller.LoadURLWithParams(
        NavigationController::LoadURLParams(v2_disabled_url));
    navigation_observer.Wait();
    EXPECT_TRUE(navigation_observer.last_navigation_succeeded());

    RenderFrameHostImpl* rfh = static_cast<RenderFrameHostImpl*>(
        new_web_contents->GetPrimaryMainFrame());
    auto& config = rfh->local_resource_loader_config_for_testing();
    EXPECT_FALSE(config.is_null());
    auto origin = url::Origin::Create(v2_disabled_url);
    EXPECT_TRUE(config->sources.contains(origin));
    // strings.m.js should NOT be present because V2 is disabled for this
    // origin.
    EXPECT_FALSE(
        config->sources[origin]->path_to_resource_map.contains("strings.m.js"));
  }

  // Test v2_enabled_url (should HAVE V2 resources in config)
  {
    WebContents::CreateParams new_contents_params(
        contents()->GetBrowserContext());
    new_contents_params.site_instance = SiteInstance::CreateForURL(
        contents()->GetBrowserContext(), v2_enabled_url);
    std::unique_ptr<WebContents> new_web_contents(
        WebContents::Create(new_contents_params));
    NavigationControllerImpl& controller =
        static_cast<NavigationControllerImpl&>(
            new_web_contents->GetController());

    WebUIDataSource* source = WebUIDataSource::CreateAndAdd(
        controller.GetBrowserContext(), "v2-enabled");
    // Use SetRequestFilter to serve the main HTML so it loads successfully.
    source->SetRequestFilter(
        base::BindRepeating([](const std::string& path) { return path == ""; }),
        base::BindRepeating([](const std::string& path,
                               URLDataSource::GotDataCallback callback) {
          std::move(callback).Run(base::MakeRefCounted<base::RefCountedString>(
              "<!doctype html><body>enabled</body>"));
        }));
    // Enable strings.m.js generation.
    source->UseStringsJs();
    source->AddString("dummy", "value");

    TestNavigationObserver navigation_observer(v2_enabled_url);
    navigation_observer.WatchExistingWebContents();
    controller.LoadURLWithParams(
        NavigationController::LoadURLParams(v2_enabled_url));
    navigation_observer.Wait();
    EXPECT_TRUE(navigation_observer.last_navigation_succeeded());

    RenderFrameHostImpl* rfh = static_cast<RenderFrameHostImpl*>(
        new_web_contents->GetPrimaryMainFrame());
    auto& config = rfh->local_resource_loader_config_for_testing();
    EXPECT_FALSE(config.is_null());
    auto origin = url::Origin::Create(v2_enabled_url);
    EXPECT_TRUE(config->sources.contains(origin));
    // Generated resources SHOULD be present because V2 is enabled for this
    // origin.
    EXPECT_TRUE(
        config->sources[origin]->path_to_resource_map.contains("strings.m.js"));
  }
}

// Tests that `Target.getTargets` hides a WebContents created for the initial
// WebUI, while still returning a regular WebContents (e.g. a tab) navigated to
// the same initial WebUI URL.
IN_PROC_BROWSER_TEST_F(InitialWebUINavigationBrowserTest,
                       DevToolsGetTargetsKeepsOtherWebContentsVisible) {
  GURL url("chrome://foo.top-chrome/");

  auto& config_map = WebUIConfigMap::GetInstance();
  config_map.AddWebUIConfig(
      std::make_unique<TestInitialWebUIConfig>("foo.top-chrome"));
  base::ScopedClosureRunner cleanup_configs(base::BindLambdaForTesting(
      [&]() { WebUIConfigMap::GetInstance().RemoveConfig(url); }));

  TopChromeWebUIContentBrowserClient content_browser_client;

  // Serve the main HTML both in-process (for the initial WebUI navigation) and
  // from the browser process (for the regular navigation in `shell()`).
  WebUIDataSource* source = WebUIDataSource::CreateAndAdd(
      contents()->GetBrowserContext(), "foo.top-chrome");
  source->SetResourcePathToResponse("", "<!doctype html><body>bar</body>");
  source->SetRequestFilter(
      base::BindRepeating([](const std::string& path) { return path == ""; }),
      base::BindRepeating([](const std::string& path,
                             URLDataSource::GotDataCallback callback) {
        std::move(callback).Run(base::MakeRefCounted<base::RefCountedString>(
            "<!doctype html><body>bar</body>"));
      }));

  // Commit an initial WebUI navigation in a WebContents created for the initial
  // WebUI.
  WebContents::CreateParams initial_params(
      contents()->GetBrowserContext(),
      SiteInstance::CreateForURL(contents()->GetBrowserContext(), url));
  initial_params.is_for_initial_webui = true;
  std::unique_ptr<WebContents> initial_web_contents =
      WebContents::Create(initial_params);
  TestNavigationObserver initial_observer(initial_web_contents.get());
  initial_web_contents->GetController().LoadURLWithParams(
      NavigationController::LoadURLParams(url));
  initial_observer.Wait();
  ASSERT_TRUE(initial_observer.last_navigation_succeeded());

  // Navigate the shell's regular WebContents to the same URL.
  ASSERT_TRUE(NavigateToURL(shell(), url));

  const std::string initial_id =
      DevToolsAgentHost::GetOrCreateFor(initial_web_contents.get())->GetId();
  const std::string regular_id =
      DevToolsAgentHost::GetOrCreateFor(contents())->GetId();

  TestDevToolsProtocolClient devtools_client;
  devtools_client.AttachToBrowserTarget();
  const base::DictValue* result =
      devtools_client.SendCommandSync("Target.getTargets");
  devtools_client.DetachProtocolClient();
  ASSERT_TRUE(result);
  const base::ListValue* target_infos = result->FindList("targetInfos");
  ASSERT_TRUE(target_infos);

  std::vector<std::string_view> target_ids;
  for (const base::Value& entry : *target_infos) {
    std::optional<std::string_view> id = entry.GetDict().FindStr("targetId");
    ASSERT_TRUE(id.has_value());
    target_ids.push_back(*id);
  }
  EXPECT_THAT(target_ids, testing::Not(testing::Contains(initial_id)));
  EXPECT_THAT(target_ids, testing::Contains(regular_id));
}

class InitialWebUINavigationFeatureEnabledBrowserTest
    : public InitialWebUINavigationBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  InitialWebUINavigationFeatureEnabledBrowserTest() {
    if (ShouldAllowDebug()) {
      feature_list_.InitAndEnableFeature(features::kDebugTopChromeWebUI);
    } else {
      feature_list_.InitAndDisableFeature(features::kDebugTopChromeWebUI);
    }
  }

 protected:
  bool ShouldAllowDebug() { return GetParam(); }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         InitialWebUINavigationFeatureEnabledBrowserTest,
                         testing::Bool());

// Tests that a WebContents created for one initial WebUI only treats loads and
// reloads of that WebUI as initial WebUI navigations, and does not treat a
// different WebUI (whether a non-initial V2 WebUI or another initial WebUI) as
// an initial WebUI navigation.
IN_PROC_BROWSER_TEST_F(InitialWebUINavigationBrowserTest,
                       OnlyTreatsOwnInitialWebUIAsInitialNavigation) {
  GURL foo_url("chrome://foo.top-chrome/");
  GURL bar_url("chrome://bar.top-chrome/");
  GURL v2_only_url("chrome://v2-only/");

  auto& config_map = WebUIConfigMap::GetInstance();
  config_map.AddWebUIConfig(
      std::make_unique<TestInitialWebUIConfig>("foo.top-chrome"));
  config_map.AddWebUIConfig(
      std::make_unique<TestInitialWebUIConfig>("bar.top-chrome"));
  config_map.AddWebUIConfig(
      std::make_unique<TestWebUIV2EnabledConfig>("v2-only"));
  base::ScopedClosureRunner cleanup_configs(base::BindLambdaForTesting([&]() {
    WebUIConfigMap::GetInstance().RemoveConfig(foo_url);
    WebUIConfigMap::GetInstance().RemoveConfig(bar_url);
    WebUIConfigMap::GetInstance().RemoveConfig(v2_only_url);
  }));

  TopChromeWebUIContentBrowserClient content_browser_client;

  WebUIDataSource::CreateAndAdd(contents()->GetBrowserContext(),
                                "foo.top-chrome")
      ->SetResourcePathToResponse("", "<!doctype html><body>foo</body>");
  WebUIDataSource::CreateAndAdd(contents()->GetBrowserContext(),
                                "bar.top-chrome")
      ->SetResourcePathToResponse("", "<!doctype html><body>bar</body>");
  WebUIDataSource::CreateAndAdd(contents()->GetBrowserContext(), "v2-only")
      ->SetResourcePathToResponse("", "<!doctype html><body>v2-only</body>");

  auto create_foo_web_contents = [&]() {
    WebContents::CreateParams params(
        contents()->GetBrowserContext(),
        SiteInstance::CreateForURL(contents()->GetBrowserContext(), foo_url));
    params.is_for_initial_webui = true;
    return WebContents::Create(params);
  };

  // A WebContents created for `foo_url` does not treat a non-initial V2 WebUI
  // as an initial WebUI navigation, even on its first navigation.
  {
    std::unique_ptr<WebContents> web_contents = create_foo_web_contents();
    InitialWebUINavigationRecorder recorder(web_contents.get());
    TestNavigationObserver observer(web_contents.get(), 1);
    web_contents->GetController().LoadURLWithParams(
        NavigationController::LoadURLParams(v2_only_url));
    observer.Wait();
    EXPECT_EQ(false, recorder.last_is_initial_webui());
    EXPECT_FALSE(observer.last_navigation_succeeded());
  }

  // A WebContents created for `foo_url` does not treat a different initial
  // WebUI (`bar_url`) as an initial WebUI navigation, even on its first
  // navigation.
  {
    std::unique_ptr<WebContents> web_contents = create_foo_web_contents();
    InitialWebUINavigationRecorder recorder(web_contents.get());
    TestNavigationObserver observer(web_contents.get(), 1);
    web_contents->GetController().LoadURLWithParams(
        NavigationController::LoadURLParams(bar_url));
    observer.Wait();
    EXPECT_EQ(false, recorder.last_is_initial_webui());
    EXPECT_FALSE(observer.last_navigation_succeeded());
  }

  // Loads and reloads of `foo_url` in that WebContents are initial WebUI
  // navigations, while navigating away to `bar_url` after commit is not and is
  // blocked.
  {
    std::unique_ptr<WebContents> web_contents = create_foo_web_contents();
    InitialWebUINavigationRecorder recorder(web_contents.get());
    {
      TestNavigationObserver observer(web_contents.get(), 1);
      web_contents->GetController().LoadURLWithParams(
          NavigationController::LoadURLParams(foo_url));
      observer.Wait();
      EXPECT_EQ(true, recorder.last_is_initial_webui());
      ASSERT_TRUE(observer.last_navigation_succeeded());
    }
    {
      TestNavigationObserver observer(web_contents.get(), 1);
      web_contents->GetController().Reload(ReloadType::NORMAL, false);
      observer.Wait();
      EXPECT_EQ(true, recorder.last_is_initial_webui());
      EXPECT_TRUE(observer.last_navigation_succeeded());
    }
    EXPECT_FALSE(NavigateToURL(web_contents.get(), bar_url));
    EXPECT_EQ(false, recorder.last_is_initial_webui());
    EXPECT_EQ(foo_url, web_contents->GetLastCommittedURL());
  }
}

// Test that we can navigate away from the initial web UI if and only if
// debugging is enabled.
IN_PROC_BROWSER_TEST_P(InitialWebUINavigationFeatureEnabledBrowserTest,
                       NavigateAwayFromInitialWebUIWithDebugEnabled) {
  GURL initial_webui_url("chrome://foo.top-chrome");

  auto& config_map = WebUIConfigMap::GetInstance();
  config_map.AddWebUIConfig(
      std::make_unique<TestInitialWebUIConfig>("foo.top-chrome"));
  base::ScopedClosureRunner cleanup_configs(base::BindLambdaForTesting([&]() {
    WebUIConfigMap::GetInstance().RemoveConfig(GURL("chrome://foo.top-chrome"));
  }));

  TopChromeWebUIContentBrowserClient content_browser_client;

  // Setup data source for the WebUI.
  WebUIDataSource* source = WebUIDataSource::CreateAndAdd(
      contents()->GetBrowserContext(), "foo.top-chrome");
  source->SetResourcePathToResponse("", "<!doctype html><body>bar</body>");

  // Create a new WebContents to navigate to initial WebUI.
  WebContents::CreateParams new_contents_params(
      contents()->GetBrowserContext());
  new_contents_params.site_instance = SiteInstance::CreateForURL(
      contents()->GetBrowserContext(), initial_webui_url);
  new_contents_params.is_for_initial_webui = true;
  std::unique_ptr<WebContents> new_web_contents(
      WebContents::Create(new_contents_params));
  NavigationControllerImpl& controller =
      static_cast<NavigationControllerImpl&>(new_web_contents->GetController());

  InitialWebUINavigationRecorder recorder(new_web_contents.get());

  // Navigate to initial WebUI.
  {
    TestNavigationObserver navigation_observer(new_web_contents.get(), 1);
    controller.LoadURLWithParams(
        NavigationController::LoadURLParams(initial_webui_url));
    navigation_observer.Wait();
    EXPECT_EQ(true, recorder.last_is_initial_webui());
    EXPECT_TRUE(navigation_observer.last_navigation_succeeded());
  }

  // Now try to navigate away to `about:blank`. With `kDebugTopChromeWebUI`
  // enabled, this should succeed as a regular navigation.
  ASSERT_EQ(NavigateToURL(new_web_contents.get(), GURL(url::kAboutBlankURL)),
            ShouldAllowDebug());
  EXPECT_EQ(false, recorder.last_is_initial_webui());

  if (ShouldAllowDebug()) {
    // Navigating back to the initial WebUI after `about:blank` should still be
    // treated as an initial WebUI navigation.
    TestNavigationObserver navigation_observer(new_web_contents.get(), 1);
    controller.LoadURLWithParams(
        NavigationController::LoadURLParams(initial_webui_url));
    navigation_observer.Wait();
    EXPECT_EQ(true, recorder.last_is_initial_webui());
    EXPECT_TRUE(navigation_observer.last_navigation_succeeded());
    EXPECT_EQ(initial_webui_url, new_web_contents->GetLastCommittedURL());
  }
}

}  // namespace content
