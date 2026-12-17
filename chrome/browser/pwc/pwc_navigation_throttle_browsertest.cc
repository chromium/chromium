// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <vector>

#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/pwc/privileged_web_contents.h"
#include "chrome/browser/pwc/pwc_component_policy.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/navigation_handle_observer.h"
#include "net/base/net_errors.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace pwc {
namespace {

std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
    const net::test_server::HttpRequest& request) {
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_content_type("text/html");
  response->set_content("<html><body>ok</body></html>");
  return response;
}

class PwcNavigationThrottleBrowserTest : public InProcessBrowserTest {
 public:
  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    https_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    https_server_.RegisterRequestHandler(base::BindRepeating(&HandleRequest));
    ASSERT_TRUE(https_server_.Start());
  }

 protected:
  net::EmbeddedTestServer https_server_{net::EmbeddedTestServer::TYPE_HTTPS};
};

// The throttle cancels off-allowlist primary-main-frame navigations in a
// PrivilegedWebContents, while allowlisted ones proceed.
IN_PROC_BROWSER_TEST_F(PwcNavigationThrottleBrowserTest,
                       LocksPrimaryMainFrameToAllowlist) {
  const GURL allowed = https_server_.GetURL("a.test", "/allowed.html");
  const GURL blocked = https_server_.GetURL("b.test", "/blocked.html");

  std::unique_ptr<PrivilegedWebContents> privileged =
      PrivilegedWebContents::Create(
          PrivilegedComponent::kTestComponent, browser()->GetProfile(),
          std::make_unique<FixedPwcPolicyDelegate>(
              std::vector<url::Origin>{url::Origin::Create(allowed)},
              std::vector<url::Origin>{url::Origin::Create(allowed)}));
  content::WebContents* web_contents = privileged->web_contents();

  // A navigation to an allowlisted origin commits.
  EXPECT_TRUE(content::NavigateToURL(web_contents, allowed));
  EXPECT_EQ(allowed, web_contents->GetLastCommittedURL());

  // A navigation to an off-allowlist origin is cancelled, leaving the committed
  // URL unchanged.
  EXPECT_FALSE(content::NavigateToURL(web_contents, blocked));
  EXPECT_EQ(allowed, web_contents->GetLastCommittedURL());
}

// A subframe cannot move an off-allowlist origin into the main frame by
// navigating it to about:blank. Such a navigation commits without a URL loader
// (so it never reaches WillStartRequest) and about:blank would inherit the
// subframe's origin; the throttle cancels it via WillCommitWithoutUrlLoader.
IN_PROC_BROWSER_TEST_F(PwcNavigationThrottleBrowserTest,
                       CancelsAboutBlankMainFrameNavigationFromSubframe) {
  const GURL allowed = https_server_.GetURL("a.test", "/allowed.html");
  const GURL subframe_url = https_server_.GetURL("b.test", "/subframe.html");

  std::unique_ptr<PrivilegedWebContents> privileged =
      PrivilegedWebContents::Create(
          PrivilegedComponent::kTestComponent, browser()->GetProfile(),
          std::make_unique<FixedPwcPolicyDelegate>(
              std::vector<url::Origin>{url::Origin::Create(allowed)},
              std::vector<url::Origin>{url::Origin::Create(allowed)}));
  content::WebContents* web_contents = privileged->web_contents();

  // The main frame commits the allowlisted origin and embeds an off-allowlist,
  // cross-origin subframe (subframes are not held to the origin allowlist).
  ASSERT_TRUE(content::NavigateToURL(web_contents, allowed));
  ASSERT_TRUE(content::ExecJs(web_contents, content::JsReplace(R"(
    new Promise((resolve) => {
      const f = document.createElement('iframe');
      f.src = $1;
      f.onload = () => resolve(true);
      document.body.appendChild(f);
    })
  )",
                                                               subframe_url)));
  content::RenderFrameHost* subframe =
      content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);
  ASSERT_EQ(url::Origin::Create(subframe_url),
            subframe->GetLastCommittedOrigin());

  // The subframe navigates the main frame to about:blank. The throttle cancels
  // it, so the main frame stays on the allowlisted origin.
  content::TestNavigationManager nav_manager(web_contents, GURL("about:blank"));
  ASSERT_TRUE(content::ExecJs(subframe, "top.location.href = 'about:blank';"));
  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());
  EXPECT_FALSE(nav_manager.was_committed());
  EXPECT_EQ(allowed, web_contents->GetLastCommittedURL());
  EXPECT_EQ(url::Origin::Create(allowed),
            web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin());
}

// Nested schemes (blob:, filesystem:) whose inner origin matches the allowlist
// are still rejected for the primary main frame because the navigation URL
// itself does not use an HTTP(S) scheme.
IN_PROC_BROWSER_TEST_F(PwcNavigationThrottleBrowserTest,
                       CancelsNestedSchemeMainFrameNavigations) {
  const GURL allowed = https_server_.GetURL("a.test", "/allowed.html");
  const GURL allowed_next = https_server_.GetURL("a.test", "/next.html");
  const url::Origin allowed_origin = url::Origin::Create(allowed);

  std::unique_ptr<PrivilegedWebContents> privileged =
      PrivilegedWebContents::Create(
          PrivilegedComponent::kTestComponent, browser()->GetProfile(),
          std::make_unique<FixedPwcPolicyDelegate>(
              std::vector<url::Origin>{allowed_origin},
              std::vector<url::Origin>{allowed_origin}));
  content::WebContents* web_contents = privileged->web_contents();

  ASSERT_TRUE(content::NavigateToURL(web_contents, allowed));
  ASSERT_EQ(allowed, web_contents->GetLastCommittedURL());

  // Create a live blob: URL on the allowlisted origin. url::Origin::Create()
  // unwraps it to `allowed_origin`, but its outer scheme is blob:.
  const GURL blob_url(
      content::EvalJs(
          web_contents,
          "URL.createObjectURL(new Blob(['<!doctype html><p>blob</p>'], "
          "{type: 'text/html'}))")
          .ExtractString());
  ASSERT_TRUE(blob_url.is_valid());
  ASSERT_TRUE(blob_url.SchemeIsBlob());
  ASSERT_EQ(allowed_origin, url::Origin::Create(blob_url));

  // Browser-initiated navigation to the blob: URL is cancelled.
  EXPECT_FALSE(content::NavigateToURL(web_contents, blob_url));
  EXPECT_EQ(allowed, web_contents->GetLastCommittedURL());

  // Renderer-initiated navigation to the blob: URL is also cancelled.
  content::TestNavigationManager blob_nav(web_contents, blob_url);
  ASSERT_TRUE(content::ExecJs(
      web_contents, content::JsReplace("location.href = $1;", blob_url)));
  ASSERT_TRUE(blob_nav.WaitForNavigationFinished());
  EXPECT_FALSE(blob_nav.was_committed());
  EXPECT_EQ(allowed, web_contents->GetLastCommittedURL());
  EXPECT_EQ(allowed_origin,
            web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin());

  // A filesystem: URL wrapping the allowlisted origin is likewise cancelled.
  const GURL filesystem_url(base::StrCat(
      {"filesystem:", allowed.GetWithEmptyPath().spec(), "temporary/a.html"}));
  ASSERT_TRUE(filesystem_url.is_valid());
  ASSERT_TRUE(filesystem_url.SchemeIsFileSystem());
  ASSERT_EQ(allowed_origin, url::Origin::Create(filesystem_url));
  EXPECT_FALSE(content::NavigateToURL(web_contents, filesystem_url));
  EXPECT_EQ(allowed, web_contents->GetLastCommittedURL());

  // Standard HTTPS navigation on the allowlisted origin continues to succeed.
  EXPECT_TRUE(content::NavigateToURL(web_contents, allowed_next));
  EXPECT_EQ(allowed_next, web_contents->GetLastCommittedURL());
}

// Nested schemes (blob:, filesystem:) are also rejected in subframes of a
// PrivilegedWebContents: url::Origin::Create() unwraps them to their inner
// origin, which would otherwise let a blob: document minted in an ordinary tab
// commit in the PWC main frame's privileged origin-keyed process and script
// window.top. Ordinary cross-origin HTTPS and about:blank subframes continue
// to succeed.
IN_PROC_BROWSER_TEST_F(PwcNavigationThrottleBrowserTest,
                       CancelsNestedSchemeSubframeNavigations) {
  const GURL allowed = https_server_.GetURL("a.test", "/allowed.html");
  const GURL subframe_url = https_server_.GetURL("b.test", "/subframe.html");
  const GURL subframe_next = https_server_.GetURL("c.test", "/next.html");
  const url::Origin allowed_origin = url::Origin::Create(allowed);

  // Mint a blob: URL for `allowed_origin` inside an ordinary tab (same default
  // StoragePartition / BlobUrlRegistry as the PrivilegedWebContents).
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), allowed));
  content::WebContents* ordinary_tab =
      browser()->tab_strip_model()->GetActiveWebContents();
  const GURL blob_url(
      content::EvalJs(
          ordinary_tab,
          "URL.createObjectURL(new Blob(['<!doctype html><p>blob</p>'], "
          "{type: 'text/html'}))")
          .ExtractString());
  ASSERT_TRUE(blob_url.is_valid());
  ASSERT_TRUE(blob_url.SchemeIsBlob());
  ASSERT_EQ(allowed_origin, url::Origin::Create(blob_url));

  // Positive control: in an ordinary WebContents (without
  // PwcNavigationThrottle), navigating a cross-origin subframe to the same
  // blob: URL succeeds and commits in `allowed_origin`.
  ASSERT_TRUE(content::ExecJs(ordinary_tab, content::JsReplace(R"(
    new Promise((resolve) => {
      const f = document.createElement('iframe');
      f.src = $1;
      f.onload = () => resolve(true);
      document.body.appendChild(f);
    })
  )",
                                                               subframe_url)));
  content::RenderFrameHost* ordinary_subframe =
      content::ChildFrameAt(ordinary_tab->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(ordinary_subframe);
  {
    content::TestNavigationManager control_nav(ordinary_tab, blob_url);
    content::NavigationController::LoadURLParams control_params(blob_url);
    control_params.frame_tree_node_id = ordinary_subframe->GetFrameTreeNodeId();
    ordinary_tab->GetController().LoadURLWithParams(control_params);
    ASSERT_TRUE(control_nav.WaitForNavigationFinished());
    ASSERT_TRUE(control_nav.was_committed());
    ordinary_subframe =
        content::ChildFrameAt(ordinary_tab->GetPrimaryMainFrame(), 0);
    ASSERT_TRUE(ordinary_subframe);
    ASSERT_EQ(blob_url, ordinary_subframe->GetLastCommittedURL());
    ASSERT_EQ(allowed_origin, ordinary_subframe->GetLastCommittedOrigin());
  }

  std::unique_ptr<PrivilegedWebContents> privileged =
      PrivilegedWebContents::Create(
          PrivilegedComponent::kTestComponent, browser()->GetProfile(),
          std::make_unique<FixedPwcPolicyDelegate>(
              std::vector<url::Origin>{allowed_origin},
              std::vector<url::Origin>{allowed_origin}));
  content::WebContents* web_contents = privileged->web_contents();

  ASSERT_TRUE(content::NavigateToURL(web_contents, allowed));
  ASSERT_TRUE(content::ExecJs(web_contents, content::JsReplace(R"(
    new Promise((resolve) => {
      const f = document.createElement('iframe');
      f.id = 'sub';
      f.src = $1;
      f.onload = () => resolve(true);
      document.body.appendChild(f);
    })
  )",
                                                               subframe_url)));
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* subframe = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(subframe);
  ASSERT_EQ(url::Origin::Create(subframe_url),
            subframe->GetLastCommittedOrigin());
  ASSERT_NE(main_frame->GetProcess(), subframe->GetProcess());

  // Browser-initiated navigation of the cross-origin subframe to the ordinary
  // tab's blob: URL (bypassing Blink's renderer-side CanDisplay() check, as a
  // compromised subframe renderer can) is cancelled with ERR_ABORTED.
  {
    content::NavigationHandleObserver observer(web_contents, blob_url);
    content::TestNavigationManager blob_nav(web_contents, blob_url);
    content::NavigationController::LoadURLParams params(blob_url);
    params.frame_tree_node_id = subframe->GetFrameTreeNodeId();
    web_contents->GetController().LoadURLWithParams(params);
    ASSERT_TRUE(blob_nav.WaitForNavigationFinished());
    EXPECT_FALSE(blob_nav.was_committed());
    EXPECT_EQ(net::ERR_ABORTED, observer.net_error_code());
  }
  subframe = content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);
  EXPECT_EQ(subframe_url, subframe->GetLastCommittedURL());
  EXPECT_EQ(url::Origin::Create(subframe_url),
            subframe->GetLastCommittedOrigin());
  EXPECT_NE(web_contents->GetPrimaryMainFrame()->GetProcess(),
            subframe->GetProcess());

  // Main-frame-initiated iframe navigation to the blob: URL is also cancelled.
  {
    content::NavigationHandleObserver observer(web_contents, blob_url);
    content::TestNavigationManager renderer_blob_nav(web_contents, blob_url);
    ASSERT_TRUE(content::ExecJs(
        web_contents,
        content::JsReplace("document.getElementById('sub').src = $1;",
                           blob_url)));
    ASSERT_TRUE(renderer_blob_nav.WaitForNavigationFinished());
    EXPECT_FALSE(renderer_blob_nav.was_committed());
    EXPECT_EQ(net::ERR_ABORTED, observer.net_error_code());
  }
  subframe = content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);
  EXPECT_EQ(subframe_url, subframe->GetLastCommittedURL());

  // Grandchild frames (nested inside a cross-origin subframe) are also blocked
  // from navigating to the allowlisted origin's blob: URL.
  ASSERT_TRUE(content::ExecJs(subframe, content::JsReplace(R"(
    new Promise((resolve) => {
      const f = document.createElement('iframe');
      f.src = $1;
      f.onload = () => resolve(true);
      document.body.appendChild(f);
    })
  )",
                                                           subframe_next)));
  content::RenderFrameHost* grandchild = content::ChildFrameAt(subframe, 0);
  ASSERT_TRUE(grandchild);
  ASSERT_EQ(subframe_next, grandchild->GetLastCommittedURL());
  {
    content::NavigationHandleObserver observer(web_contents, blob_url);
    content::TestNavigationManager grandchild_nav(web_contents, blob_url);
    content::NavigationController::LoadURLParams gc_params(blob_url);
    gc_params.frame_tree_node_id = grandchild->GetFrameTreeNodeId();
    web_contents->GetController().LoadURLWithParams(gc_params);
    ASSERT_TRUE(grandchild_nav.WaitForNavigationFinished());
    EXPECT_FALSE(grandchild_nav.was_committed());
    EXPECT_EQ(net::ERR_ABORTED, observer.net_error_code());
  }
  grandchild = content::ChildFrameAt(
      content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0), 0);
  ASSERT_TRUE(grandchild);
  EXPECT_EQ(subframe_next, grandchild->GetLastCommittedURL());

  // A filesystem: subframe URL wrapping the allowlisted origin is also
  // cancelled.
  const GURL filesystem_url(base::StrCat(
      {"filesystem:", allowed.GetWithEmptyPath().spec(), "temporary/a.html"}));
  ASSERT_TRUE(filesystem_url.is_valid());
  ASSERT_TRUE(filesystem_url.SchemeIsFileSystem());
  {
    content::NavigationHandleObserver observer(web_contents, filesystem_url);
    content::TestNavigationManager fs_nav(web_contents, filesystem_url);
    content::NavigationController::LoadURLParams fs_params(filesystem_url);
    fs_params.frame_tree_node_id = subframe->GetFrameTreeNodeId();
    web_contents->GetController().LoadURLWithParams(fs_params);
    ASSERT_TRUE(fs_nav.WaitForNavigationFinished());
    EXPECT_FALSE(fs_nav.was_committed());
    EXPECT_EQ(net::ERR_ABORTED, observer.net_error_code());
  }
  subframe = content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);
  EXPECT_EQ(subframe_url, subframe->GetLastCommittedURL());

  // Ordinary cross-origin HTTPS and loaderless about:blank subframe
  // navigations continue to succeed.
  EXPECT_TRUE(content::NavigateIframeToURL(web_contents, "sub", subframe_next));
  subframe = content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);
  EXPECT_EQ(subframe_next, subframe->GetLastCommittedURL());
  EXPECT_EQ(url::Origin::Create(subframe_next),
            subframe->GetLastCommittedOrigin());

  const GURL about_blank("about:blank");
  EXPECT_TRUE(content::NavigateIframeToURL(web_contents, "sub", about_blank));
  subframe = content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);
  EXPECT_EQ(about_blank, subframe->GetLastCommittedURL());
}

}  // namespace
}  // namespace pwc
