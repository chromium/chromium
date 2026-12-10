// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/api/web_request/web_request_api.h"

#include <stdint.h>

#include <optional>
#include <utility>

#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/common/child_process_id.h"
#include "content/public/test/test_browser_context.h"
#include "extensions/browser/api/extensions_api_client.h"
#include "extensions/browser/api/web_request/web_request_proxying_url_loader_factory.h"
#include "extensions/browser/extensions_test.h"
#include "extensions/browser/test_extensions_browser_client.h"
#include "extensions/buildflags/buildflags.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/network/public/cpp/url_loader_factory_builder.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace extensions {

namespace {

class WebRequestIDGeneratorTest : public ExtensionsTest {
 protected:
  static constexpr content::ChildProcessId kProcessId{5};
  static constexpr content::ChildProcessId kOtherProcessId{6};
  static constexpr content::ChildProcessId kNavigationProcessId{};  // null / -1
  static constexpr int32_t kFrameId = 3;
  static constexpr int32_t kViewId = 10;
  static constexpr int32_t kClientId = 42;

  void SetUp() override {
    ExtensionsTest::SetUp();
    WebRequestAPI::GetFactoryInstance();
    WebRequestProxyingURLLoaderFactory::EnsureAssociatedFactoryBuilt();
  }

  void Save(uint64_t request_id, const GURL& url) {
    generator_.SaveID(browser_context(), kProcessId, kFrameId, kViewId,
                      kClientId, request_id, url);
  }

  uint64_t Generate(const GURL& url) {
    return generator_.Generate(browser_context(), kProcessId, kFrameId, kViewId,
                               kClientId, url);
  }

  ExtensionsAPIClient api_client_;
  WebRequestAPI::RequestIDGenerator generator_;
};

TEST_F(WebRequestIDGeneratorTest, ZeroArgAndOneTimeReclaim) {
  const GURL redirect_url("https://example.com/redirected");
  const GURL updated_url("https://example.com/redirected_v2");

  const uint64_t initial_id = Generate(GURL("https://example.com/initial"));
  EXPECT_EQ(1u, initial_id);

  // Zero-arg Generate() allocates fresh IDs without consuming saved mappings.
  Save(initial_id, redirect_url);
  const uint64_t fresh_id = generator_.Generate();
  EXPECT_GT(fresh_id, initial_id);

  // Matching scope + URL reclaims the saved ID once.
  EXPECT_EQ(initial_id, Generate(redirect_url));
  EXPECT_NE(initial_id, Generate(redirect_url));

  // Saving again for the same key overwrites the prior entry.
  Save(initial_id, redirect_url);
  Save(fresh_id, updated_url);
  EXPECT_EQ(fresh_id, Generate(updated_url));
}

TEST_F(WebRequestIDGeneratorTest, UrlValidationForChildAndNavigationRequests) {
  const GURL redirect_url("https://example.com/redirected");
  const GURL other_url("https://other.example/path");
  const uint64_t initial_id = generator_.Generate();

  // A mismatched or invalid request URL for a child process does not reclaim
  // and clears the entry.
  for (const GURL& bad_url : {other_url, GURL()}) {
    Save(initial_id, redirect_url);
    EXPECT_NE(initial_id, Generate(bad_url));
    EXPECT_NE(initial_id, Generate(redirect_url));
  }

  // Trusted browser-initiated navigations (`kNavigationProcessId` / -1) can
  // reclaim their saved ID even if an interceptor rewrites the URL, while child
  // processes remain isolated from it.
  const uint64_t nav_id = generator_.Generate();
  generator_.SaveID(browser_context(), kNavigationProcessId, kFrameId, kViewId,
                    kClientId, nav_id, GURL("http://example.com/redirected"));
  EXPECT_NE(nav_id, Generate(GURL("http://example.com/redirected")));
  EXPECT_EQ(nav_id,
            generator_.Generate(browser_context(), kNavigationProcessId,
                                kFrameId, kViewId, kClientId,
                                GURL("https://example.com/redirected")));
}

TEST_F(WebRequestIDGeneratorTest, ScopeIsolationAndInvalidInputs) {
  const GURL redirect_url("https://example.com/redirected");
  const uint64_t initial_id = generator_.Generate();

  // Mismatches in context, process, routing IDs, or client ID neither reclaim
  // nor clear the saved entry.
  Save(initial_id, redirect_url);
  EXPECT_NE(initial_id,
            generator_.Generate(browser_context(), kOtherProcessId, kFrameId,
                                kViewId, kClientId, redirect_url));
  EXPECT_NE(initial_id,
            generator_.Generate(browser_context(), kNavigationProcessId,
                                kFrameId, kViewId, kClientId, redirect_url));
  EXPECT_NE(initial_id,
            generator_.Generate(browser_context(), kProcessId, kFrameId + 1,
                                kViewId, kClientId, redirect_url));
  EXPECT_NE(initial_id,
            generator_.Generate(browser_context(), kProcessId, kFrameId,
                                kViewId + 1, kClientId, redirect_url));
  EXPECT_NE(initial_id,
            generator_.Generate(browser_context(), kProcessId, kFrameId,
                                kViewId, kClientId + 1, redirect_url));
  EXPECT_NE(initial_id,
            generator_.Generate(incognito_context(), kProcessId, kFrameId,
                                kViewId, kClientId, redirect_url));
  EXPECT_EQ(initial_id, Generate(redirect_url));

  // Invalid SaveID inputs are ignored and do not overwrite valid entries.
  Save(initial_id, redirect_url);
  generator_.SaveID(/*browser_context=*/nullptr, kProcessId, kFrameId, kViewId,
                    kClientId, /*request_id=*/997, redirect_url);
  generator_.SaveID(browser_context(), kProcessId, kFrameId, kViewId,
                    /*request_id_from_client=*/0, /*request_id=*/998,
                    redirect_url);
  Save(/*request_id=*/999, GURL());
  EXPECT_NE(997u,
            generator_.Generate(/*browser_context=*/nullptr, kProcessId,
                                kFrameId, kViewId, kClientId, redirect_url));
  EXPECT_NE(998u, generator_.Generate(browser_context(), kProcessId, kFrameId,
                                      kViewId, /*request_id_from_client=*/0,
                                      redirect_url));
  EXPECT_EQ(initial_id, Generate(redirect_url));
}

TEST_F(WebRequestIDGeneratorTest, PerScopeEvictionIsIsolated) {
  const GURL redirect_url("https://example.com/redirected");

  // Save entries in sibling scopes: another renderer process, a browser
  // navigation, and the paired incognito context.
  const uint64_t other_process_id = generator_.Generate();
  const uint64_t nav_id = generator_.Generate();
  const uint64_t otr_id = generator_.Generate();
  generator_.SaveID(browser_context(), kOtherProcessId, kFrameId, kViewId,
                    kClientId, other_process_id, redirect_url);
  generator_.SaveID(browser_context(), kNavigationProcessId, kFrameId, kViewId,
                    kClientId, nav_id, redirect_url);
  generator_.SaveID(incognito_context(), kProcessId, kFrameId, kViewId,
                    kClientId, otr_id, redirect_url);

  // Flood `kProcessId` beyond `kMaxSavedIDsPerScope`; only its oldest entry
  // should be evicted.
  constexpr int32_t kBaseClientId = 1000;
  const uint64_t oldest_id = generator_.Generate();
  generator_.SaveID(browser_context(), kProcessId, kFrameId, kViewId,
                    kBaseClientId, oldest_id, redirect_url);
  uint64_t newest_id = 0;
  for (size_t i = 1;
       i <= WebRequestAPI::RequestIDGenerator::kMaxSavedIDsPerScope; ++i) {
    newest_id = generator_.Generate();
    generator_.SaveID(browser_context(), kProcessId, kFrameId, kViewId,
                      kBaseClientId + static_cast<int32_t>(i), newest_id,
                      redirect_url);
  }

  EXPECT_NE(oldest_id,
            generator_.Generate(browser_context(), kProcessId, kFrameId,
                                kViewId, kBaseClientId, redirect_url));
  EXPECT_EQ(
      newest_id,
      generator_.Generate(
          browser_context(), kProcessId, kFrameId, kViewId,
          kBaseClientId +
              static_cast<int32_t>(
                  WebRequestAPI::RequestIDGenerator::kMaxSavedIDsPerScope),
          redirect_url));

  // Sibling scopes remain untouched by `kProcessId`'s eviction.
  EXPECT_EQ(other_process_id,
            generator_.Generate(browser_context(), kOtherProcessId, kFrameId,
                                kViewId, kClientId, redirect_url));
  EXPECT_EQ(nav_id,
            generator_.Generate(browser_context(), kNavigationProcessId,
                                kFrameId, kViewId, kClientId, redirect_url));
  EXPECT_EQ(otr_id,
            generator_.Generate(incognito_context(), kProcessId, kFrameId,
                                kViewId, kClientId, redirect_url));
}

// TODO(crbug.com/595579635): Fails in batch across all platforms because
// WebRequestAPI::GetFactoryInstance()->Get(browser_context()) returns null.
TEST_F(WebRequestIDGeneratorTest,
       DISABLED_ClearSavedIDsOnOtrBrowserContextShutdown) {
  const GURL redirect_url("https://example.com/redirected");

  // Direct context clearing removes only the targeted context's entries.
  const uint64_t regular_id = generator_.Generate();
  const uint64_t otr_id = generator_.Generate();
  Save(regular_id, redirect_url);
  generator_.SaveID(incognito_context(), kProcessId, kFrameId, kViewId,
                    kClientId, otr_id, redirect_url);
  generator_.ClearSavedIDsForBrowserContext(incognito_context());
  EXPECT_NE(otr_id,
            generator_.Generate(incognito_context(), kProcessId, kFrameId,
                                kViewId, kClientId, redirect_url));
  EXPECT_EQ(regular_id, Generate(redirect_url));

  // End-to-end WebRequestAPI OTR shutdown subscription: proxying for a
  // separate OTR BrowserContext subscribes to its shutdown and automatically
  // purges its saved redirect IDs without affecting the regular context.
  content::TestBrowserContext local_otr;
  local_otr.set_is_off_the_record(true);
  BrowserContextDependencyManager::GetInstance()->MarkBrowserContextLive(
      &local_otr);
  extensions_browser_client()->SetIncognitoContext(&local_otr);
  BrowserContextDependencyManager::GetInstance()
      ->CreateBrowserContextServicesForTest(&local_otr);

  WebRequestAPI* web_request_api =
      WebRequestAPI::GetFactoryInstance()->Get(browser_context());
  ASSERT_TRUE(web_request_api);
  web_request_api->ForceProxyForTesting();

  network::URLLoaderFactoryBuilder factory_builder;
  mojo::PendingRemote<network::mojom::TrustedURLLoaderHeaderClient>
      header_client;
  EXPECT_TRUE(web_request_api->MaybeProxyURLLoaderFactory(
      &local_otr, /*frame=*/nullptr, kProcessId.GetUnsafeValue(),
      content::ContentBrowserClient::URLLoaderFactoryType::kDocumentSubResource,
      /*navigation_id=*/std::nullopt, ukm::kInvalidSourceIdObj, factory_builder,
      &header_client, /*navigation_response_task_runner=*/nullptr));

  WebRequestAPI::RequestIDGenerator* api_generator =
      web_request_api->request_id_generator_for_testing();
  const uint64_t api_regular_id = api_generator->Generate();
  const uint64_t api_otr_id = api_generator->Generate();
  api_generator->SaveID(browser_context(), kProcessId, kFrameId, kViewId,
                        kClientId, api_regular_id, redirect_url);
  api_generator->SaveID(&local_otr, kProcessId, kFrameId, kViewId, kClientId,
                        api_otr_id, redirect_url);

  BrowserContextDependencyManager::GetInstance()->DestroyBrowserContextServices(
      &local_otr);
  extensions_browser_client()->SetIncognitoContext(incognito_context());

  EXPECT_NE(api_otr_id,
            api_generator->Generate(&local_otr, kProcessId, kFrameId, kViewId,
                                    kClientId, redirect_url));
  EXPECT_EQ(api_regular_id,
            api_generator->Generate(browser_context(), kProcessId, kFrameId,
                                    kViewId, kClientId, redirect_url));
}

}  // namespace

}  // namespace extensions
