// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/url_rewrite/browser/url_request_rewrite_rules_manager.h"

#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/run_until.h"
#include "components/url_rewrite/common/url_loader_throttle.h"
#include "components/url_rewrite/common/url_request_rewrite_rules.h"
#include "components/url_rewrite/mojom/url_request_rewrite.mojom.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_ui_data.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_content_browser_client.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/keep_alive_url_loader_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/shell/browser/shell.h"
#include "net/base/net_errors.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "services/network/public/cpp/resource_request.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/loader/url_loader_throttle.h"
#include "url/gurl.h"

namespace url_rewrite {
namespace {

constexpr char kBlockedHost[] = "127.0.0.1";
constexpr char kAllowedHost[] = "localhost";
// CORS-safelisted header so non-exempt header injection works without CORS
// exemption.
constexpr char kTestHeaderName[] = "Content-Language";

bool IsHeaderCorsExempt(std::string_view header_name) {
  return false;
}

class PathRecorderThrottle final : public blink::URLLoaderThrottle {
 public:
  explicit PathRecorderThrottle(
      base::RepeatingCallback<void(const std::string&)> on_request)
      : on_request_(std::move(on_request)) {}
  ~PathRecorderThrottle() override = default;

  void WillStartRequest(network::ResourceRequest* request,
                        bool* defer) override {
    on_request_.Run(request->url.GetPath());
    *defer = false;
  }

 private:
  base::RepeatingCallback<void(const std::string&)> on_request_;
};

class UrlRewriteTestContentBrowserClient
    : public content::ContentBrowserTestContentBrowserClient {
 public:
  explicit UrlRewriteTestContentBrowserClient(
      UrlRequestRewriteRulesManager* rules_manager)
      : rules_manager_(rules_manager) {}
  ~UrlRewriteTestContentBrowserClient() override = default;

  std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
  CreateURLLoaderThrottles(
      const network::ResourceRequest& request,
      content::BrowserContext* browser_context,
      const base::RepeatingCallback<content::WebContents*()>& wc_getter,
      content::NavigationUIData* navigation_ui_data,
      content::FrameTreeNodeId frame_tree_node_id,
      std::optional<int64_t> navigation_id) override {
    if (frame_tree_node_id.is_null() || !wc_getter.Run()) {
      return {};
    }
    return rules_manager_
        ->CreateURLLoaderThrottleFactory(
            base::BindRepeating(&IsHeaderCorsExempt))
        .Run();
  }

  FetchLaterURLLoaderThrottleFactory CreateFetchLaterURLLoaderThrottleFactory(
      content::WebContents* web_contents) override {
    if (!web_contents) {
      return base::NullCallback();
    }
    auto base_factory = rules_manager_->CreateURLLoaderThrottleFactory(
        base::BindRepeating(&IsHeaderCorsExempt));
    return base::BindRepeating(
        [](base::WeakPtr<UrlRewriteTestContentBrowserClient> self,
           UrlRequestRewriteRulesManager::URLLoaderThrottleFactory base_factory)
            -> std::vector<std::unique_ptr<blink::URLLoaderThrottle>> {
          std::vector<std::unique_ptr<blink::URLLoaderThrottle>> throttles;
          if (self) {
            throttles.emplace_back(
                std::make_unique<PathRecorderThrottle>(base::BindRepeating(
                    &UrlRewriteTestContentBrowserClient::RecordStartedPath,
                    self)));
          }
          auto rewrite_throttles = base_factory.Run();
          throttles.insert(throttles.end(),
                           std::make_move_iterator(rewrite_throttles.begin()),
                           std::make_move_iterator(rewrite_throttles.end()));
          if (self) {
            // Runs after `URLLoaderThrottle`: only reached if the request was
            // not synchronously cancelled by `url_rewrite`.
            throttles.emplace_back(
                std::make_unique<PathRecorderThrottle>(base::BindRepeating(
                    &UrlRewriteTestContentBrowserClient::RecordPassedPath,
                    self)));
          }
          return throttles;
        },
        weak_factory_.GetWeakPtr(), std::move(base_factory));
  }

  bool HasStartedFetchLaterPath(const std::string& path) const {
    return started_fetch_later_paths_.contains(path);
  }

  bool DidPassUrlRewriteThrottle(const std::string& path) const {
    return passed_fetch_later_paths_.contains(path);
  }

 private:
  void RecordStartedPath(const std::string& path) {
    started_fetch_later_paths_.insert(path);
  }

  void RecordPassedPath(const std::string& path) {
    passed_fetch_later_paths_.insert(path);
  }

  const raw_ptr<UrlRequestRewriteRulesManager> rules_manager_;
  std::set<std::string> started_fetch_later_paths_;
  std::set<std::string> passed_fetch_later_paths_;
  base::WeakPtrFactory<UrlRewriteTestContentBrowserClient> weak_factory_{this};
};

mojom::UrlRequestRulePtr MakePolicyRule(
    std::optional<std::vector<std::string>> hosts_filter,
    mojom::UrlRequestAccessPolicy policy) {
  auto rule = mojom::UrlRequestRule::New();
  rule->hosts_filter = std::move(hosts_filter);
  rule->actions.push_back(mojom::UrlRequestAction::NewPolicy(policy));
  return rule;
}

mojom::UrlRequestRulePtr MakeAddHeaderRule(std::string host,
                                           std::string header_name,
                                           std::string header_value) {
  auto rule = mojom::UrlRequestRule::New();
  rule->hosts_filter = std::vector<std::string>{std::move(host)};
  auto add_headers = mojom::UrlRequestRewriteAddHeaders::New();
  auto header =
      mojom::UrlHeader::New(std::move(header_name), std::move(header_value));
  add_headers->headers.push_back(std::move(header));
  rule->actions.push_back(
      mojom::UrlRequestAction::NewAddHeaders(std::move(add_headers)));
  return rule;
}

mojom::UrlRequestRulePtr MakeAppendToQueryRule(std::string host,
                                               std::string query) {
  auto rule = mojom::UrlRequestRule::New();
  rule->hosts_filter = std::vector<std::string>{std::move(host)};
  auto append_to_query =
      mojom::UrlRequestRewriteAppendToQuery::New(std::move(query));
  rule->actions.push_back(
      mojom::UrlRequestAction::NewAppendToQuery(std::move(append_to_query)));
  return rule;
}

}  // namespace

class UrlRequestRewriteRulesManagerBrowserTest
    : public content::ContentBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    base::FilePath root_dir;
    base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &root_dir);
    embedded_test_server()->ServeFilesFromDirectory(
        root_dir.AppendASCII("components/test/data/url_rewrite"));
    embedded_test_server()->RegisterRequestMonitor(base::BindRepeating(
        &UrlRequestRewriteRulesManagerBrowserTest::MonitorRequestOnServerThread,
        base::Unretained(this),
        base::SequencedTaskRunner::GetCurrentDefault()));
    ASSERT_TRUE(embedded_test_server()->Start());
    ContentBrowserTest::SetUpOnMainThread();
  }

  bool HasRequest(const std::string& path) const {
    return requests_.contains(path);
  }

  const net::test_server::HttpRequest& GetRequest(
      const std::string& path) const {
    return requests_.at(path);
  }

  void WaitForRequest(const std::string& path) {
    if (HasRequest(path)) {
      return;
    }
    base::RunLoop run_loop;
    waited_path_ = path;
    quit_waiting_ = run_loop.QuitClosure();
    run_loop.Run();
    waited_path_.clear();
    quit_waiting_.Reset();
  }

  void SetAllowlistRules(
      std::optional<std::string> header_value = std::nullopt) {
    auto rules = mojom::UrlRequestRewriteRules::New();
    rules->rules.push_back(
        MakePolicyRule(std::vector<std::string>{kAllowedHost},
                       mojom::UrlRequestAccessPolicy::kAllow));
    rules->rules.push_back(
        MakePolicyRule(std::nullopt, mojom::UrlRequestAccessPolicy::kDeny));
    if (header_value.has_value()) {
      rules->rules.push_back(MakeAddHeaderRule(kAllowedHost, kTestHeaderName,
                                               std::move(*header_value)));
    }
    ASSERT_TRUE(
        url_request_rewrite_rules_manager_.OnRulesUpdated(std::move(rules)));
  }

  UrlRequestRewriteRulesManager url_request_rewrite_rules_manager_;

 private:
  void MonitorRequestOnServerThread(
      scoped_refptr<base::SequencedTaskRunner> main_task_runner,
      const net::test_server::HttpRequest& request) {
    main_task_runner->PostTask(
        FROM_HERE,
        base::BindOnce(
            &UrlRequestRewriteRulesManagerBrowserTest::MonitorRequestOnMain,
            base::Unretained(this), request));
  }

  void MonitorRequestOnMain(const net::test_server::HttpRequest& request) {
    const std::string path = request.GetURL().GetPath();
    requests_[path] = request;
    if (path == waited_path_ && quit_waiting_) {
      std::move(quit_waiting_).Run();
    }
  }

  std::map<std::string, net::test_server::HttpRequest> requests_;
  std::string waited_path_;
  base::OnceClosure quit_waiting_;
};

IN_PROC_BROWSER_TEST_F(UrlRequestRewriteRulesManagerBrowserTest,
                       AddRemoveWebContentsSucceeds) {
  ASSERT_TRUE(url_request_rewrite_rules_manager_.AddWebContents(
      shell()->web_contents()));
  ASSERT_FALSE(url_request_rewrite_rules_manager_.AddWebContents(
      shell()->web_contents()));
  ASSERT_TRUE(url_request_rewrite_rules_manager_.RemoveWebContents(
      shell()->web_contents()));
}

IN_PROC_BROWSER_TEST_F(UrlRequestRewriteRulesManagerBrowserTest,
                       RulesUpdatedWithSingleWebContents) {
  ASSERT_TRUE(url_request_rewrite_rules_manager_.AddWebContents(
      shell()->web_contents()));

  // Load a simple HTML page.
  GURL url = embedded_test_server()->GetURL("/single_web_contents.html");
  content::TestNavigationObserver navigation_observer(shell()->web_contents());
  ASSERT_TRUE(NavigateToURL(shell(), url));
  navigation_observer.Wait();

  ASSERT_EQ(url_request_rewrite_rules_manager_.GetUpdatersSizeForTesting(), 1u);
  ASSERT_TRUE(url_request_rewrite_rules_manager_.OnRulesUpdated(
      mojom::UrlRequestRewriteRules::New()));
}

IN_PROC_BROWSER_TEST_F(UrlRequestRewriteRulesManagerBrowserTest,
                       RulesUpdatedWithMultipleWebContents) {
  GURL url = embedded_test_server()->GetURL("/single_web_contents.html");

  // Load a URL in two separate contents -- the default, and a second shell.
  // Both contents should be registered with
  // |url_request_rewrite_rules_manager_| and rewrite rules' update will be
  // verified.

  {
    ASSERT_TRUE(url_request_rewrite_rules_manager_.AddWebContents(
        shell()->web_contents()));
    content::TestNavigationObserver navigation_observer(
        shell()->web_contents());
    ASSERT_TRUE(NavigateToURL(shell(), url));
    navigation_observer.Wait();
  }

  {
    content::TestNavigationObserver navigation_observer(url);
    navigation_observer.StartWatchingNewWebContents();
    auto* second_shell = content::Shell::CreateNewWindow(
        shell()->web_contents()->GetBrowserContext(), url, nullptr, {800, 600});
    ASSERT_TRUE(url_request_rewrite_rules_manager_.AddWebContents(
        second_shell->web_contents()));
    navigation_observer.Wait();
  }

  ASSERT_EQ(url_request_rewrite_rules_manager_.GetUpdatersSizeForTesting(), 2u);
  ASSERT_TRUE(url_request_rewrite_rules_manager_.OnRulesUpdated(
      mojom::UrlRequestRewriteRules::New()));
}

// Tests that adding a WebContents after a navigation has already occurred
// does not trigger a DCHECK on destruction. This is a regression test for
// https://crbug.com/1152930.
IN_PROC_BROWSER_TEST_F(UrlRequestRewriteRulesManagerBrowserTest,
                       WebContentsAddedAfterNavigation) {
  // Load a simple HTML page.
  GURL url = embedded_test_server()->GetURL("/single_web_contents.html");
  content::TestNavigationObserver navigation_observer(shell()->web_contents());
  ASSERT_TRUE(NavigateToURL(shell(), url));
  navigation_observer.Wait();

  // Add the WebContents to the manager. At this point, an RFH has already been
  // created. Eventually, it will be destroyed.
  ASSERT_TRUE(url_request_rewrite_rules_manager_.AddWebContents(
      shell()->web_contents()));

  ASSERT_TRUE(url_request_rewrite_rules_manager_.OnRulesUpdated(
      mojom::UrlRequestRewriteRules::New()));
}

// Verifies that `fetchLater()` requests with `activateAfter: 0` are blocked by
// a `kDeny` policy rule and allowed for non-denied hosts.
IN_PROC_BROWSER_TEST_F(UrlRequestRewriteRulesManagerBrowserTest,
                       FetchLaterEnforcesDenyRuleWithActivateAfter) {
  UrlRewriteTestContentBrowserClient browser_client(
      &url_request_rewrite_rules_manager_);
  ASSERT_TRUE(url_request_rewrite_rules_manager_.AddWebContents(
      shell()->web_contents()));

  auto rules = mojom::UrlRequestRewriteRules::New();
  rules->rules.push_back(MakePolicyRule(std::vector<std::string>{kBlockedHost},
                                        mojom::UrlRequestAccessPolicy::kDeny));
  ASSERT_TRUE(
      url_request_rewrite_rules_manager_.OnRulesUpdated(std::move(rules)));

  const GURL page_url =
      embedded_test_server()->GetURL(kAllowedHost, "/single_web_contents.html");
  ASSERT_TRUE(content::NavigateToURL(shell(), page_url));

  content::KeepAliveURLLoadersTestObserver loaders_observer(
      shell()->web_contents()->GetBrowserContext());

  const GURL blocked_url =
      embedded_test_server()->GetURL(kBlockedHost, "/blocked-fetch-later");
  const GURL allowed_url =
      embedded_test_server()->GetURL(kAllowedHost, "/allowed-fetch-later");

  ASSERT_TRUE(content::ExecJs(
      shell(), content::JsReplace(
                   "fetchLater($1, {method: 'POST', body: 'sample_data', "
                   "activateAfter: 0});"
                   "fetchLater($2, {method: 'POST', body: 'allowed_data', "
                   "activateAfter: 0});",
                   blocked_url, allowed_url)));

  loaders_observer.WaitForTotalOnCancelWithStatus({net::ERR_ABORTED});
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return browser_client.HasStartedFetchLaterPath("/blocked-fetch-later");
  }));
  WaitForRequest("/allowed-fetch-later");
  EXPECT_EQ("allowed_data", GetRequest("/allowed-fetch-later").content);
  EXPECT_TRUE(browser_client.DidPassUrlRewriteThrottle("/allowed-fetch-later"));
  EXPECT_FALSE(
      browser_client.DidPassUrlRewriteThrottle("/blocked-fetch-later"));
  EXPECT_FALSE(HasRequest("/blocked-fetch-later"));

  ASSERT_TRUE(url_request_rewrite_rules_manager_.RemoveWebContents(
      shell()->web_contents()));
}

// Verifies that `fetchLater()` requests sent upon document destruction during
// navigation enforce allowlist/deny policy rules and apply header rewrites.
IN_PROC_BROWSER_TEST_F(UrlRequestRewriteRulesManagerBrowserTest,
                       FetchLaterEnforcesRulesOnNavigation) {
  UrlRewriteTestContentBrowserClient browser_client(
      &url_request_rewrite_rules_manager_);
  ASSERT_TRUE(url_request_rewrite_rules_manager_.AddWebContents(
      shell()->web_contents()));
  SetAllowlistRules("en-US");

  shell()
      ->web_contents()
      ->GetController()
      .GetBackForwardCache()
      .DisableForTesting(content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  const GURL page_url =
      embedded_test_server()->GetURL(kAllowedHost, "/single_web_contents.html");
  ASSERT_TRUE(content::NavigateToURL(shell(), page_url));

  const GURL blocked_url =
      embedded_test_server()->GetURL(kBlockedHost, "/blocked-on-navigate");
  const GURL allowed_url =
      embedded_test_server()->GetURL(kAllowedHost, "/allowed-on-navigate");

  ASSERT_TRUE(content::ExecJs(
      shell(), content::JsReplace(
                   "fetchLater($1, {method: 'POST', body: 'blocked_body'});"
                   "fetchLater($2, {method: 'POST', body: 'allowed_body'});",
                   blocked_url, allowed_url)));

  ASSERT_TRUE(content::NavigateToURL(
      shell(), embedded_test_server()->GetURL(kAllowedHost, "/title1.html")));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return browser_client.HasStartedFetchLaterPath("/blocked-on-navigate");
  }));
  WaitForRequest("/allowed-on-navigate");
  const auto& allowed_request = GetRequest("/allowed-on-navigate");
  EXPECT_EQ("allowed_body", allowed_request.content);
  auto header_it = allowed_request.headers.find(kTestHeaderName);
  ASSERT_NE(header_it, allowed_request.headers.end());
  EXPECT_EQ("en-US", header_it->second);
  EXPECT_FALSE(
      browser_client.DidPassUrlRewriteThrottle("/blocked-on-navigate"));
  EXPECT_FALSE(HasRequest("/blocked-on-navigate"));

  ASSERT_TRUE(url_request_rewrite_rules_manager_.RemoveWebContents(
      shell()->web_contents()));
}

// Verifies that `fetchLater()` requests queued inside a navigated child iframe
// enforce policy rules when triggered by removing the iframe from the document.
IN_PROC_BROWSER_TEST_F(UrlRequestRewriteRulesManagerBrowserTest,
                       FetchLaterEnforcesRulesOnIframeRemoval) {
  UrlRewriteTestContentBrowserClient browser_client(
      &url_request_rewrite_rules_manager_);
  ASSERT_TRUE(url_request_rewrite_rules_manager_.AddWebContents(
      shell()->web_contents()));
  SetAllowlistRules();

  const GURL page_url =
      embedded_test_server()->GetURL(kAllowedHost, "/single_web_contents.html");
  ASSERT_TRUE(content::NavigateToURL(shell(), page_url));

  const GURL iframe_url =
      embedded_test_server()->GetURL(kAllowedHost, "/title1.html");
  const GURL blocked_url =
      embedded_test_server()->GetURL(kBlockedHost, "/blocked-on-iframe-remove");
  const GURL allowed_url =
      embedded_test_server()->GetURL(kAllowedHost, "/allowed-on-iframe-remove");

  ASSERT_TRUE(content::ExecJs(
      shell(),
      content::JsReplace("new Promise(resolve => {"
                         "  const iframe = document.createElement('iframe');"
                         "  iframe.onload = () => {"
                         "    iframe.contentWindow.fetchLater("
                         "        $2, {method: 'POST', body: 'blocked_body'});"
                         "    iframe.contentWindow.fetchLater("
                         "        $3, {method: 'POST', body: 'allowed_body'});"
                         "    iframe.remove();"
                         "    resolve();"
                         "  };"
                         "  iframe.src = $1;"
                         "  document.body.appendChild(iframe);"
                         "});",
                         iframe_url, blocked_url, allowed_url)));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return browser_client.HasStartedFetchLaterPath("/blocked-on-iframe-remove");
  }));
  WaitForRequest("/allowed-on-iframe-remove");
  EXPECT_EQ("allowed_body", GetRequest("/allowed-on-iframe-remove").content);
  EXPECT_FALSE(
      browser_client.DidPassUrlRewriteThrottle("/blocked-on-iframe-remove"));
  EXPECT_FALSE(HasRequest("/blocked-on-iframe-remove"));

  ASSERT_TRUE(url_request_rewrite_rules_manager_.RemoveWebContents(
      shell()->web_contents()));
}

// Verifies that `fetchLater()` requests still enforce updated policy rules and
// header rewrites when the initiating WebContents is closed before the deferred
// request starts.
IN_PROC_BROWSER_TEST_F(UrlRequestRewriteRulesManagerBrowserTest,
                       FetchLaterEnforcesRulesOnWebContentsClose) {
  UrlRewriteTestContentBrowserClient browser_client(
      &url_request_rewrite_rules_manager_);

  const GURL page_url =
      embedded_test_server()->GetURL(kAllowedHost, "/single_web_contents.html");
  content::TestNavigationObserver navigation_observer(page_url);
  navigation_observer.StartWatchingNewWebContents();
  content::Shell* second_shell = content::Shell::CreateNewWindow(
      shell()->web_contents()->GetBrowserContext(), page_url, nullptr,
      {800, 600});
  ASSERT_TRUE(url_request_rewrite_rules_manager_.AddWebContents(
      second_shell->web_contents()));
  navigation_observer.Wait();

  content::KeepAliveURLLoadersTestObserver loaders_observer(
      second_shell->web_contents()->GetBrowserContext());

  const GURL blocked_url =
      embedded_test_server()->GetURL(kBlockedHost, "/blocked-on-close");
  const GURL allowed_url =
      embedded_test_server()->GetURL(kAllowedHost, "/allowed-on-close");

  ASSERT_TRUE(content::ExecJs(
      second_shell,
      content::JsReplace(
          "fetchLater($1, {method: 'POST', body: 'blocked_body'});"
          "fetchLater($2, {method: 'POST', body: 'allowed_body'});",
          blocked_url, allowed_url)));

  // Update rules AFTER fetchLater() was queued and BEFORE closing WebContents,
  // verifying dynamic updates are enforced post-close.
  SetAllowlistRules("fr-CA");

  ASSERT_TRUE(url_request_rewrite_rules_manager_.RemoveWebContents(
      second_shell->web_contents()));
  second_shell->Close();

  loaders_observer.WaitForTotalOnCancelWithStatus({net::ERR_ABORTED});
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return browser_client.HasStartedFetchLaterPath("/blocked-on-close");
  }));
  WaitForRequest("/allowed-on-close");
  const auto& allowed_request = GetRequest("/allowed-on-close");
  EXPECT_EQ("allowed_body", allowed_request.content);
  auto header_it = allowed_request.headers.find(kTestHeaderName);
  ASSERT_NE(header_it, allowed_request.headers.end());
  EXPECT_EQ("fr-CA", header_it->second);
  EXPECT_FALSE(browser_client.DidPassUrlRewriteThrottle("/blocked-on-close"));
  EXPECT_FALSE(HasRequest("/blocked-on-close"));
}

// Verifies that URL-modifying `url_rewrite` rules (`AppendToQuery`) work for
// `fetchLater()` requests through `ThrottlingURLLoader`'s internal 307 redirect
// and `KeepAliveURLLoader::EndReceiveRedirect()`.
IN_PROC_BROWSER_TEST_F(UrlRequestRewriteRulesManagerBrowserTest,
                       FetchLaterEnforcesAppendToQueryUrlRewrite) {
  UrlRewriteTestContentBrowserClient browser_client(
      &url_request_rewrite_rules_manager_);
  ASSERT_TRUE(url_request_rewrite_rules_manager_.AddWebContents(
      shell()->web_contents()));

  const GURL page_url =
      embedded_test_server()->GetURL(kAllowedHost, "/single_web_contents.html");
  ASSERT_TRUE(content::NavigateToURL(shell(), page_url));

  auto rules = mojom::UrlRequestRewriteRules::New();
  rules->rules.push_back(MakeAppendToQueryRule(kAllowedHost, "rewritten=1"));
  ASSERT_TRUE(
      url_request_rewrite_rules_manager_.OnRulesUpdated(std::move(rules)));

  const GURL request_url = embedded_test_server()->GetURL(
      kAllowedHost, "/rewrite-query-fetch-later?orig=1");
  ASSERT_TRUE(content::ExecJs(
      shell(),
      content::JsReplace("fetchLater($1, {method: 'POST', body: 'query_body', "
                         "activateAfter: 0});",
                         request_url)));

  WaitForRequest("/rewrite-query-fetch-later");
  const auto& request = GetRequest("/rewrite-query-fetch-later");
  EXPECT_EQ("orig=1&rewritten=1", request.GetURL().GetQuery());
  EXPECT_EQ("query_body", request.content);
  EXPECT_TRUE(
      browser_client.DidPassUrlRewriteThrottle("/rewrite-query-fetch-later"));

  ASSERT_TRUE(url_request_rewrite_rules_manager_.RemoveWebContents(
      shell()->web_contents()));
}

}  // namespace url_rewrite
