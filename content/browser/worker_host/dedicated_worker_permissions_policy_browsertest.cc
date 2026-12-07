// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/scoped_observation.h"
#include "base/strings/escape.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "content/browser/worker_host/dedicated_worker_host.h"
#include "content/browser/worker_host/dedicated_worker_service_impl.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/dedicated_worker_creator.h"
#include "content/public/browser/dedicated_worker_service.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/shell/browser/shell.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-shared.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "url/gurl.h"

namespace content {

namespace {

using ::network::mojom::PermissionsPolicyFeature;

constexpr char kWorkerPath[] = "/dedicated_worker_permissions_policy.js";
constexpr char kParentWorkerPath[] =
    "/parent_dedicated_worker_permissions_policy.js";

// Serves a worker script at `kWorkerPath` (empty) or `kParentWorkerPath`
// (spawns a nested worker on message). If the request URL has a query, its
// unescaped value is sent as the `Permissions-Policy` response header.
std::unique_ptr<net::test_server::HttpResponse> HandleWorkerRequest(
    const net::test_server::HttpRequest& request) {
  const GURL url = request.GetURL();
  if (url.path() != kWorkerPath && url.path() != kParentWorkerPath) {
    return nullptr;
  }
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_content_type("text/javascript");
  if (url.has_query()) {
    response->AddCustomHeader("Permissions-Policy",
                              base::UnescapeBinaryURLComponent(url.query()));
  }
  if (url.path() == kParentWorkerPath) {
    response->set_content(
        "onmessage = e => { self.nested = new Worker(e.data.url, "
        "{allow: e.data.allow}); };");
  }
  return response;
}

class WorkerCreatedObserver : public DedicatedWorkerService::Observer {
 public:
  explicit WorkerCreatedObserver(
      DedicatedWorkerService* dedicated_worker_service) {
    observation_.Observe(dedicated_worker_service);
  }

  const std::vector<blink::DedicatedWorkerToken>& worker_tokens() const {
    return worker_tokens_;
  }

  // DedicatedWorkerService::Observer:
  void OnWorkerCreated(const blink::DedicatedWorkerToken& worker_token,
                       ChildProcessId worker_process_id,
                       const url::Origin& security_origin,
                       DedicatedWorkerCreator creator) override {
    worker_tokens_.push_back(worker_token);
  }
  void OnBeforeWorkerDestroyed(const blink::DedicatedWorkerToken& worker_token,
                               DedicatedWorkerCreator creator) override {}
  void OnFinalResponseURLDetermined(
      const blink::DedicatedWorkerToken& worker_token,
      const GURL& url) override {}

 private:
  std::vector<blink::DedicatedWorkerToken> worker_tokens_;
  base::ScopedObservation<DedicatedWorkerService,
                          DedicatedWorkerService::Observer>
      observation_{this};
};

}  // namespace

class DedicatedWorkerPermissionsPolicyBrowserTest : public ContentBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    ContentBrowserTest::SetUpOnMainThread();
    https_server_.RegisterRequestHandler(
        base::BindRepeating(&HandleWorkerRequest));
    https_server_.ServeFilesFromSourceDirectory(GetTestDataFilePath());
    ASSERT_TRUE(https_server_.Start());
    ASSERT_TRUE(NavigateToURL(shell(), https_server_.GetURL("/title1.html")));
    worker_created_observer_ = std::make_unique<WorkerCreatedObserver>(
        shell()
            ->web_contents()
            ->GetBrowserContext()
            ->GetDefaultStoragePartition()
            ->GetDedicatedWorkerService());
  }

  void TearDownOnMainThread() override {
    worker_created_observer_.reset();
    ContentBrowserTest::TearDownOnMainThread();
  }

  std::string BuildWorkerUrl(const std::string& path,
                             const std::string& header) {
    std::string url = path;
    if (!header.empty()) {
      url += "?" + base::EscapeQueryParamValue(header, /*use_plus=*/false);
    }
    return url;
  }

  DedicatedWorkerHost* WaitForWorkerHostWithPolicy(size_t index) {
    if (!base::test::RunUntil([&]() {
          DedicatedWorkerHost* host = GetDedicatedWorkerHost(index);
          return host && host->GetPermissionsPolicy() != nullptr;
        })) {
      return nullptr;
    }
    return GetDedicatedWorkerHost(index);
  }

  DedicatedWorkerHost* StartWorkerWithUrl(const std::string& url,
                                          const std::string& allow) {
    const size_t expected_index =
        worker_created_observer_->worker_tokens().size();
    EXPECT_TRUE(ExecJs(
        shell(),
        JsReplace("window.worker = new Worker($1, {allow: $2});", url, allow)));
    return WaitForWorkerHostWithPolicy(expected_index);
  }

  DedicatedWorkerHost* StartWorker(const std::string& header,
                                   const std::string& allow) {
    return StartWorkerWithUrl(BuildWorkerUrl(kWorkerPath, header), allow);
  }

  DedicatedWorkerHost* GetDedicatedWorkerHost(size_t index) {
    const auto& tokens = worker_created_observer_->worker_tokens();
    if (index >= tokens.size()) {
      return nullptr;
    }
    auto* service = static_cast<DedicatedWorkerServiceImpl*>(
        shell()
            ->web_contents()
            ->GetBrowserContext()
            ->GetDefaultStoragePartition()
            ->GetDedicatedWorkerService());
    return service->GetDedicatedWorkerHostFromToken(tokens[index]);
  }

 private:
  base::test::ScopedFeatureList feature_list_{
      blink::features::kPermissionsPolicyForDedicatedWorkers};
  net::EmbeddedTestServer https_server_{net::EmbeddedTestServer::TYPE_HTTPS};
  std::unique_ptr<WorkerCreatedObserver> worker_created_observer_;
};

IN_PROC_BROWSER_TEST_F(DedicatedWorkerPermissionsPolicyBrowserTest,
                       SameOriginNoHeaderAndNoAllowOption) {
  DedicatedWorkerHost* host = StartWorker("", "");
  ASSERT_TRUE(host);
  EXPECT_TRUE(host->IsFeatureEnabled(PermissionsPolicyFeature::kSerial));
  EXPECT_TRUE(host->IsFeatureEnabled(PermissionsPolicyFeature::kUsb));
  EXPECT_TRUE(host->IsFeatureEnabled(PermissionsPolicyFeature::kHid));
}

IN_PROC_BROWSER_TEST_F(DedicatedWorkerPermissionsPolicyBrowserTest,
                       DataUrlNoAllowOption) {
  DedicatedWorkerHost* host = StartWorkerWithUrl("data:text/javascript,", "");
  ASSERT_TRUE(host);
  EXPECT_FALSE(host->IsFeatureEnabled(PermissionsPolicyFeature::kSerial));
  EXPECT_FALSE(host->IsFeatureEnabled(PermissionsPolicyFeature::kUsb));
  EXPECT_FALSE(host->IsFeatureEnabled(PermissionsPolicyFeature::kHid));
}

IN_PROC_BROWSER_TEST_F(DedicatedWorkerPermissionsPolicyBrowserTest,
                       DataUrlWithAllowOption) {
  DedicatedWorkerHost* host =
      StartWorkerWithUrl("data:text/javascript,", "serial; usb");
  ASSERT_TRUE(host);
  EXPECT_TRUE(host->IsFeatureEnabled(PermissionsPolicyFeature::kSerial));
  EXPECT_TRUE(host->IsFeatureEnabled(PermissionsPolicyFeature::kUsb));
  EXPECT_FALSE(host->IsFeatureEnabled(PermissionsPolicyFeature::kHid));
}

IN_PROC_BROWSER_TEST_F(DedicatedWorkerPermissionsPolicyBrowserTest,
                       AllowOptionRestrictsFeatures) {
  DedicatedWorkerHost* host = StartWorker("", "serial 'none'");
  ASSERT_TRUE(host);
  EXPECT_FALSE(host->IsFeatureEnabled(PermissionsPolicyFeature::kSerial));
  EXPECT_TRUE(host->IsFeatureEnabled(PermissionsPolicyFeature::kUsb));
  EXPECT_TRUE(host->IsFeatureEnabled(PermissionsPolicyFeature::kHid));
}

IN_PROC_BROWSER_TEST_F(DedicatedWorkerPermissionsPolicyBrowserTest,
                       HeaderRestrictsDelegatedFeatures) {
  DedicatedWorkerHost* host = StartWorker("serial=()", "usb 'none'");
  ASSERT_TRUE(host);
  EXPECT_FALSE(host->IsFeatureEnabled(PermissionsPolicyFeature::kSerial));
  EXPECT_FALSE(host->IsFeatureEnabled(PermissionsPolicyFeature::kUsb));
  EXPECT_TRUE(host->IsFeatureEnabled(PermissionsPolicyFeature::kHid));
}

IN_PROC_BROWSER_TEST_F(DedicatedWorkerPermissionsPolicyBrowserTest,
                       HeaderCannotEnableFeaturesThatWereNotDelegated) {
  DedicatedWorkerHost* host = StartWorker("usb=(self)", "usb 'none'");
  ASSERT_TRUE(host);
  EXPECT_TRUE(host->IsFeatureEnabled(PermissionsPolicyFeature::kSerial));
  EXPECT_FALSE(host->IsFeatureEnabled(PermissionsPolicyFeature::kUsb));
}

IN_PROC_BROWSER_TEST_F(DedicatedWorkerPermissionsPolicyBrowserTest,
                       UnrecognizedFeatureIsIgnored) {
  DedicatedWorkerHost* host = StartWorker("serial=(), unknown-feature=()", "");
  ASSERT_TRUE(host);
  // The recognized part of the header is still applied.
  EXPECT_FALSE(host->IsFeatureEnabled(PermissionsPolicyFeature::kSerial));
  EXPECT_TRUE(host->IsFeatureEnabled(PermissionsPolicyFeature::kUsb));
}

IN_PROC_BROWSER_TEST_F(DedicatedWorkerPermissionsPolicyBrowserTest,
                       InvalidHeaderIsIgnored) {
  DedicatedWorkerHost* host = StartWorker("serial=(", "");
  ASSERT_TRUE(host);
  EXPECT_TRUE(host->IsFeatureEnabled(PermissionsPolicyFeature::kSerial));
  EXPECT_TRUE(host->IsFeatureEnabled(PermissionsPolicyFeature::kUsb));
}

IN_PROC_BROWSER_TEST_F(DedicatedWorkerPermissionsPolicyBrowserTest,
                       NestedWorkerInheritsAndRestrictsPolicy) {
  // Worker 1 has `serial` disabled by its Permissions-Policy header and `usb`
  // disabled by its `allow` option.
  DedicatedWorkerHost* parent_host = StartWorkerWithUrl(
      BuildWorkerUrl(kParentWorkerPath, "serial=()"), "usb 'none'");
  ASSERT_TRUE(parent_host);
  EXPECT_FALSE(
      parent_host->IsFeatureEnabled(PermissionsPolicyFeature::kSerial));
  EXPECT_FALSE(parent_host->IsFeatureEnabled(PermissionsPolicyFeature::kUsb));
  EXPECT_TRUE(parent_host->IsFeatureEnabled(PermissionsPolicyFeature::kHid));
  EXPECT_TRUE(
      parent_host->IsFeatureEnabled(PermissionsPolicyFeature::kGeolocation));

  // Worker 1 spawns nested Worker 2 with `hid` disabled by its header.
  const std::string child_url = BuildWorkerUrl(kWorkerPath, "hid=()");
  ASSERT_TRUE(
      ExecJs(shell(), JsReplace("window.worker.postMessage({url: $1, allow: "
                                "$2});",
                                child_url, "")));

  DedicatedWorkerHost* nested_host = WaitForWorkerHostWithPolicy(1);
  ASSERT_TRUE(nested_host);
  EXPECT_FALSE(
      nested_host->IsFeatureEnabled(PermissionsPolicyFeature::kSerial));
  EXPECT_FALSE(nested_host->IsFeatureEnabled(PermissionsPolicyFeature::kUsb));
  EXPECT_FALSE(nested_host->IsFeatureEnabled(PermissionsPolicyFeature::kHid));
  EXPECT_TRUE(
      nested_host->IsFeatureEnabled(PermissionsPolicyFeature::kGeolocation));
}

}  // namespace content
