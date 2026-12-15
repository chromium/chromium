// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/renderer_startup_helper.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/url_data_source.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/browser/webui_config.h"
#include "content/public/common/content_features.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "content/public/test/test_navigation_observer.h"
#include "extensions/common/extension_features.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace extensions {

namespace {

constexpr char kInitialWebUIHost[] = "test-initial";

// Marks the test host as a Top Chrome initial WebUI with in-process resource
// loading V2.
class InitialWebUITestConfig : public content::WebUIConfig {
 public:
  InitialWebUITestConfig()
      : WebUIConfig(content::kChromeUIScheme,
                    kInitialWebUIHost,
                    chrome::kChromeUITopChromeDomain) {}
  bool SupportsInProcessResourceLoadingV2() const override { return true; }
  bool IsInitialWebUI() const override { return true; }
  std::unique_ptr<content::WebUIController> CreateWebUIController(
      content::WebUI* web_ui,
      const GURL& url) override {
    return std::make_unique<content::WebUIController>(web_ui);
  }
};

}  // namespace

class RendererStartupHelperBrowserTest : public PlatformBrowserTest {
 public:
  RendererStartupHelperBrowserTest() {
    feature_list_.InitWithFeatures(
        {extensions_features::kInitialWebUIWithoutExtensions,
         features::kInitialWebUI, features::kWebUIInProcessResourceLoadingV2},
        {});
  }

  void SetUpOnMainThread() override {
    PlatformBrowserTest::SetUpOnMainThread();
    // Initial WebUI navigations load the document body in the renderer, which
    // requires in-process resource loading V2.
    config_registration_.emplace(std::make_unique<InitialWebUITestConfig>());
    content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
        browser_context(), kInitialWebUIHost);
    source->SetResourcePathToResponse("", "<!doctype html><body>bar</body>");
    // Serve the HTML from the browser process too so a regular (non-initial)
    // navigation to the same URL can commit in a regular tab.
    source->SetRequestFilter(
        base::BindRepeating([](const std::string& path) { return path == ""; }),
        base::BindRepeating(
            [](const std::string& path,
               content::URLDataSource::GotDataCallback callback) {
              std::move(callback).Run(
                  base::MakeRefCounted<base::RefCountedString>(
                      "<!doctype html><body>bar</body>"));
            }));
  }

  void TearDownOnMainThread() override {
    config_registration_.reset();
    PlatformBrowserTest::TearDownOnMainThread();
  }

 protected:
  static GURL InitialWebUIURL() {
    return GURL(base::StrCat({"chrome://", kInitialWebUIHost, "/"}));
  }

  // Helper to check if a process is initialized for extensions.
  bool IsInitialized(content::RenderProcessHost* process) {
    return RendererStartupHelperFactory::GetForBrowserContext(
               process->GetBrowserContext())
        ->IsProcessInitializedForTesting(process);
  }

  content::BrowserContext* browser_context() {
    return chrome_test_utils::GetProfile(this);
  }

 private:
  std::optional<content::ScopedWebUIConfigRegistration> config_registration_;
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(RendererStartupHelperBrowserTest,
                       DeferredInitializationPerNavigation) {
  GURL initial_url = InitialWebUIURL();

  // Create a new WebContents manually to ensure it is the "first navigation."
  content::WebContents::CreateParams params(browser_context());
  params.site_instance =
      content::SiteInstance::CreateForURL(browser_context(), initial_url);
  params.is_for_initial_webui = true;
  std::unique_ptr<content::WebContents> new_web_contents =
      content::WebContents::Create(params);

  // Force process initialization. This should trigger OnRenderProcessCreated.
  // Because we marked it as Top Chrome WebUI, initialization should be skipped.
  EXPECT_TRUE(new_web_contents->GetPrimaryMainFrame()->GetProcess()->Init());

  content::RenderProcessHost* process =
      new_web_contents->GetPrimaryMainFrame()->GetProcess();

  // Verify the process should NOT be initialized for extensions.
  EXPECT_FALSE(IsInitialized(process));

  // Navigate to the Initial WebUI URL. Initialization should still be skipped
  // when the navigation is ready to commit.
  content::TestNavigationObserver observer1(new_web_contents.get());
  new_web_contents->GetController().LoadURL(initial_url, content::Referrer(),
                                            ui::PAGE_TRANSITION_TYPED,
                                            std::string());
  observer1.Wait();
  EXPECT_TRUE(observer1.last_navigation_succeeded());
  EXPECT_EQ(process, new_web_contents->GetPrimaryMainFrame()->GetProcess());
  EXPECT_FALSE(IsInitialized(process));

  // Navigate a regular tab (where `is_for_initial_webui` is false) to the same
  // Top Chrome WebUI URL. It shares `process`, and because this navigation is
  // not an initial WebUI navigation, `ExtensionWebContentsObserver` should
  // now initialize `process` for extensions.
  content::WebContents* regular_web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  EXPECT_TRUE(
      chrome_test_utils::NavigateToURL(regular_web_contents, initial_url));
  EXPECT_EQ(process, regular_web_contents->GetPrimaryMainFrame()->GetProcess());
  EXPECT_TRUE(IsInitialized(process));
}

}  // namespace extensions
