/*
 * Copyright (c) 2013, Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/platform/loader/fetch/resource_fetcher.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "net/cookies/site_for_cookies.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/ip_address_space.mojom-blink.h"
#include "services/network/public/mojom/link_header.mojom-blink.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/loader/lcp_critical_path_predictor_util.h"
#include "third_party/blink/public/common/scheme_registry.h"
#include "third_party/blink/public/mojom/fetch/fetch_api_request.mojom-blink.h"
#include "third_party/blink/public/mojom/loader/request_context_frame_type.mojom-blink.h"
#include "third_party/blink/public/mojom/security_context/insecure_request_policy.mojom-blink.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/public/platform/web_url_response.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/exported/wrapped_resource_response.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/loader/fetch/console_logger.h"
#include "third_party/blink/renderer/platform/loader/fetch/early_hints_preload_entry.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_initiator_info.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_initiator_type_names.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_parameters.h"
#include "third_party/blink/renderer/platform/loader/fetch/memory_cache.h"
#include "third_party/blink/renderer/platform/loader/fetch/raw_resource.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_error.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_load_observer.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_loader.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_loader_options.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_request.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_response.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_timing_utils.h"
#include "third_party/blink/renderer/platform/loader/fetch/unique_identifier.h"
#include "third_party/blink/renderer/platform/loader/fetch/url_loader/url_loader.h"
#include "third_party/blink/renderer/platform/loader/testing/fetch_testing_platform_support.h"
#include "third_party/blink/renderer/platform/loader/testing/mock_fetch_context.h"
#include "third_party/blink/renderer/platform/loader/testing/mock_resource.h"
#include "third_party/blink/renderer/platform/loader/testing/mock_resource_client.h"
#include "third_party/blink/renderer/platform/loader/testing/test_loader_factory.h"
#include "third_party/blink/renderer/platform/loader/testing/test_resource_fetcher_properties.h"
#include "third_party/blink/renderer/platform/network/http_names.h"
#include "third_party/blink/renderer/platform/testing/mock_context_lifecycle_notifier.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/scoped_mocked_url.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_loader_mock.h"
#include "third_party/blink/renderer/platform/testing/url_loader_mock_factory.h"
#include "third_party/blink/renderer/platform/testing/url_loader_mock_factory_impl.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "url/gurl.h"

namespace blink {

namespace {

constexpr char kTestResourceFilename[] = "white-1x1.png";
constexpr char kTestResourceMimeType[] = "image/png";

class PartialResourceRequest {
 public:
  PartialResourceRequest() : PartialResourceRequest(ResourceRequest()) {}
  PartialResourceRequest(const ResourceRequest& request)
      : is_ad_resource_(request.IsAdResource()),
        priority_(request.Priority()) {}

  bool IsAdResource() const { return is_ad_resource_; }
  ResourceLoadPriority Priority() const { return priority_; }

 private:
  bool is_ad_resource_;
  ResourceLoadPriority priority_;
};

}  // namespace

class ResourceFetcherTestBase : public testing::Test {
 public:
  ResourceFetcherTestBase()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
  ~ResourceFetcherTestBase() override = default;

 protected:
  void SetUp() override {
    scoped_memory_cache_ = std::make_unique<ScopedMemoryCacheForTesting>(
        MakeGarbageCollected<MemoryCache>(
            task_environment_.GetMainThreadTaskRunner()));
    Resource::SetClockForTesting(task_environment_.GetMockClock());
    // The state of global LcppEnabled flag depends on several feature flags
    // which can be enabled/disabled in tests. Clear the global flag value.
    ResetLcppEnabledForTesting();
  }

  void TearDown() override {
    context_lifecycle_notifier_.Reset();
    // ThreadState::CollectAllGarbageForTesting() must be called before
    // resetting `scoped_memory_cache_`. This ensures that any garbage objects
    // (like `ResourceFetcher` which clears preloads in its pre-finalizer) are
    // fully collected and finalized while the test's `MemoryCache` is still
    // active. Otherwise, finalizers running during the GC inside
    // `scoped_memory_cache_.reset()` would call `MemoryCache::Get()` when
    // `g_memory_cache` is already null, causing an illegal allocation during GC
    // sweeping and crashing.
    blink::ThreadState::Current()->CollectAllGarbageForTesting();
    scoped_memory_cache_.reset();
    Resource::SetClockForTesting(nullptr);
  }

  ResourceFetcherTestBase(const ResourceFetcherTestBase&) = delete;
  ResourceFetcherTestBase& operator=(const ResourceFetcherTestBase&) = delete;

  class TestResourceLoadObserver final : public ResourceLoadObserver {
   public:
    explicit TestResourceLoadObserver(ResourceFetcher* fetcher = nullptr)
        : fetcher_(fetcher) {}

    // ResourceLoadObserver implementation.
    void DidStartRequest(const FetchParameters&, ResourceType) override {}
    void WillSendRequest(const ResourceRequest& request,
                         const ResourceResponse& redirect_response,
                         ResourceType,
                         const ResourceLoaderOptions& options,
                         RenderBlockingBehavior,
                         const Resource*) override {
      request_ = PartialResourceRequest(request);
      world_for_csp_ = options.WorldForCsp();
      if (fetcher_) {
        is_initiating_request_during_will_send_ =
            fetcher_->IsInitiatingRequest();
      }
    }
    void DidChangePriority(uint64_t identifier,
                           ResourceLoadPriority,
                           int intra_priority_value) override {}
    void DidReceiveResponse(uint64_t identifier,
                            const ResourceRequest& request,
                            const ResourceResponse& response,
                            const Resource* resource,
                            ResponseSource source) override {}
    void DidReceiveData(uint64_t identifier,
                        base::SpanOrSize<const char> chunk) override {}
    void DidReceiveTransferSizeUpdate(uint64_t identifier,
                                      int transfer_size_diff) override {}
    void DidDownloadToBlob(uint64_t identifier, BlobDataHandle*) override {}
    void DidFinishLoading(uint64_t identifier,
                          base::TimeTicks finish_time,
                          int64_t encoded_data_length,
                          uint64_t encoded_body_length,
                          int64_t decoded_body_length) override {
      if (fetcher_) {
        is_initiating_request_during_finish_ = fetcher_->IsInitiatingRequest();
      }
    }
    void DidFailLoading(const KURL&,
                        uint64_t identifier,
                        const ResourceError&,
                        int64_t encoded_data_length,
                        IsInternalRequest is_internal_request) override {}
    void DidChangeRenderBlockingBehavior(
        Resource* resource,
        const FetchParameters& params) override {}
    bool InterestedInAllRequests() override {
      return interested_in_all_requests_;
    }
    void SetInterestedInAllRequests(bool interested_in_all_requests) {
      interested_in_all_requests_ = interested_in_all_requests;
    }
    const std::optional<PartialResourceRequest>& GetLastRequest() const {
      return request_;
    }
    const DOMWrapperWorld* GetLastWorldForCsp() const {
      return world_for_csp_.Get();
    }
    std::optional<bool> IsInitiatingRequestDuringWillSend() const {
      return is_initiating_request_during_will_send_;
    }
    std::optional<bool> IsInitiatingRequestDuringFinish() const {
      return is_initiating_request_during_finish_;
    }

    void ClearLastRequest() {
      request_ = std::nullopt;
      world_for_csp_ = nullptr;
    }

    void Trace(Visitor* visitor) const override {
      visitor->Trace(fetcher_);
      visitor->Trace(world_for_csp_);
      ResourceLoadObserver::Trace(visitor);
    }

   private:
    Member<ResourceFetcher> fetcher_;
    std::optional<PartialResourceRequest> request_;
    bool interested_in_all_requests_ = false;
    Member<const DOMWrapperWorld> world_for_csp_;
    std::optional<bool> is_initiating_request_during_will_send_;
    std::optional<bool> is_initiating_request_during_finish_;
  };

 protected:
  scoped_refptr<scheduler::FakeTaskRunner> CreateTaskRunner() {
    return base::MakeRefCounted<scheduler::FakeTaskRunner>();
  }

  ResourceFetcher* CreateFetcher(
      const TestResourceFetcherProperties& properties,
      FetchContext* context) {
    return MakeGarbageCollected<ResourceFetcher>(
        ResourceFetcherInit(properties.MakeDetachable(), context,
                            CreateTaskRunner(), CreateTaskRunner(),
                            MakeGarbageCollected<TestLoaderFactory>(
                                platform_->GetURLLoaderMockFactory()),
                            context_lifecycle_notifier_.Notifier(),
                            nullptr /* back_forward_cache_loader_helper */));
  }

  ResourceFetcher* CreateFetcher(
      const TestResourceFetcherProperties& properties) {
    return CreateFetcher(properties, MakeGarbageCollected<MockFetchContext>());
  }

  ResourceFetcher* CreateFetcher() {
    return CreateFetcher(
        *MakeGarbageCollected<TestResourceFetcherProperties>());
  }

  void AddResourceToMemoryCache(Resource* resource) {
    MemoryCache::Get()->Add(resource);
  }

  void RegisterMockedURLLoad(const KURL& url) {
    url_test_helpers::RegisterMockedURLLoad(
        url, test::PlatformTestDataPath(kTestResourceFilename),
        kTestResourceMimeType, platform_->GetURLLoaderMockFactory());
  }

  base::test::TaskEnvironment task_environment_;
  ScopedTestingPlatformSupport<FetchTestingPlatformSupport> platform_;
  std::unique_ptr<ScopedMemoryCacheForTesting> scoped_memory_cache_;
  ScopedMockContextLifecycleNotifier context_lifecycle_notifier_;
};

class ResourceFetcherTest : public ResourceFetcherTestBase,
                            public testing::WithParamInterface<bool> {
 public:
  ResourceFetcherTest() : scoped_preload_link_rel_data_urls_(GetParam()) {}

 private:
  ScopedPreloadLinkRelDataUrlsForTest scoped_preload_link_rel_data_urls_;
};

INSTANTIATE_TEST_SUITE_P(ResourceFetcherTest,
                         ResourceFetcherTest,
                         testing::Bool());

TEST_P(ResourceFetcherTest, StartLoadAfterFrameDetach) {
  KURL secure_url("https://secureorigin.test/image.png");
  // Try to request a url. The request should fail, and a resource in an error
  // state should be returned, and no resource should be present in the cache.
  auto* fetcher = CreateFetcher();
  fetcher->ClearContext();
  ResourceRequest resource_request(secure_url);
  resource_request.SetRequestContext(
      mojom::blink::RequestContextType::INTERNAL);
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(std::move(resource_request));
  Resource* resource = RawResource::Fetch(fetch_params, fetcher, nullptr);
  ASSERT_TRUE(resource);
  EXPECT_TRUE(resource->ErrorOccurred());
  EXPECT_TRUE(resource->GetResourceError().IsAccessCheck());
  EXPECT_FALSE(MemoryCache::Get()->ResourceForURLForTesting(secure_url));

  // Start by calling StartLoad() directly, rather than via RequestResource().
  // This shouldn't crash. Setting the resource type to image, as StartLoad with
  // a single argument is only called on images or fonts.
  fetcher->StartLoad(RawResource::CreateForTest(
      secure_url, SecurityOrigin::CreateUniqueOpaque(), ResourceType::kImage));
}

TEST_P(ResourceFetcherTest, UseExistingResource) {
  base::HistogramTester histogram_tester;
  auto* fetcher = CreateFetcher();

  KURL url("http://127.0.0.1:8000/foo.html");
  ResourceResponse response(url);
  response.SetHttpStatusCode(200);
  response.SetHttpHeaderField(http_names::kCacheControl,
                              AtomicString("max-age=3600"));
  platform_->GetURLLoaderMockFactory()->RegisterURL(
      url, WrappedResourceResponse(response),
      test::PlatformTestDataPath(kTestResourceFilename));

  FetchParameters fetch_params =
      FetchParameters::CreateForTest(ResourceRequest(url));
  Resource* resource = MockResource::Fetch(fetch_params, fetcher, nullptr);
  ASSERT_TRUE(resource);
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_TRUE(resource->IsLoaded());
  EXPECT_TRUE(MemoryCache::Get()->Contains(resource));

  Resource* new_resource = MockResource::Fetch(fetch_params, fetcher, nullptr);
  EXPECT_EQ(resource, new_resource);

  // Test histograms.
  histogram_tester.ExpectTotalCount(
      "Blink.MemoryCache.RevalidationPolicy2.Mock", 2);
  histogram_tester.ExpectBucketCount(
      "Blink.MemoryCache.RevalidationPolicy2.Mock",
      3 /* RevalidationPolicy::kLoad */, 1);
  histogram_tester.ExpectBucketCount(
      "Blink.MemoryCache.RevalidationPolicy2.Mock",
      0 /* RevalidationPolicy::kUse */, 1);

  // Create a new fetcher and load the same resource.
  auto* new_fetcher = CreateFetcher();
  Resource* new_fetcher_resource =
      MockResource::Fetch(fetch_params, new_fetcher, nullptr);
  EXPECT_EQ(resource, new_fetcher_resource);
  histogram_tester.ExpectTotalCount(
      "Blink.MemoryCache.RevalidationPolicy2.Mock", 3);
  histogram_tester.ExpectBucketCount(
      "Blink.MemoryCache.RevalidationPolicy2.Mock",
      3 /* RevalidationPolicy::kLoad */, 1);
  histogram_tester.ExpectBucketCount(
      "Blink.MemoryCache.RevalidationPolicy2.Mock",
      0 /* RevalidationPolicy::kUse */, 2);
}

TEST_P(ResourceFetcherTest, MetricsPerTopFrameSite) {
  base::HistogramTester histogram_tester;

  KURL url("http://127.0.0.1:8000/foo.html");
  ResourceResponse response(url);
  response.SetHttpStatusCode(200);
  response.SetHttpHeaderField(http_names::kCacheControl,
                              AtomicString("max-age=3600"));
  platform_->GetURLLoaderMockFactory()->RegisterURL(
      url, WrappedResourceResponse(response),
      test::PlatformTestDataPath(kTestResourceFilename));

  ResourceRequestHead request_head(url);
  scoped_refptr<const SecurityOrigin> origin_a =
      SecurityOrigin::Create(KURL("https://a.test"));
  request_head.SetTopFrameOrigin(origin_a);
  request_head.SetRequestorOrigin(origin_a);
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(ResourceRequest(request_head));
  auto* fetcher_1 = CreateFetcher();
  Resource* resource_1 = MockResource::Fetch(fetch_params, fetcher_1, nullptr);
  ASSERT_TRUE(resource_1);
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_TRUE(resource_1->IsLoaded());
  EXPECT_TRUE(MemoryCache::Get()->Contains(resource_1));

  auto* fetcher_2 = CreateFetcher();
  ResourceRequestHead request_head_2(url);
  scoped_refptr<const SecurityOrigin> origin_b =
      SecurityOrigin::Create(KURL("https://b.test"));
  request_head_2.SetTopFrameOrigin(origin_b);
  request_head_2.SetRequestorOrigin(origin_a);
  FetchParameters fetch_params_2 =
      FetchParameters::CreateForTest(ResourceRequest(request_head_2));
  Resource* resource_2 =
      MockResource::Fetch(fetch_params_2, fetcher_2, nullptr);
  EXPECT_EQ(resource_1, resource_2);

  // Test histograms.
  histogram_tester.ExpectTotalCount(
      "Blink.MemoryCache.RevalidationPolicy2.Mock", 2);

  histogram_tester.ExpectBucketCount(
      "Blink.MemoryCache.RevalidationPolicy2.Mock",
      3 /* RevalidationPolicy::kLoad */, 1);
  histogram_tester.ExpectBucketCount(
      "Blink.MemoryCache.RevalidationPolicy2.Mock",
      0 /* RevalidationPolicy::kUse */, 1);

  // Now load the same resource with origin_b as top-frame site. The
  // histograms should be incremented.
  auto* fetcher_3 = CreateFetcher();
  ResourceRequestHead request_head_3(url);
  scoped_refptr<const SecurityOrigin> foo_origin_b =
      SecurityOrigin::Create(KURL("https://foo.b.test"));
  request_head_3.SetTopFrameOrigin(foo_origin_b);
  request_head_3.SetRequestorOrigin(origin_a);
  FetchParameters fetch_params_3 =
      FetchParameters::CreateForTest(ResourceRequest(request_head_3));
  Resource* resource_3 =
      MockResource::Fetch(fetch_params_2, fetcher_3, nullptr);
  EXPECT_EQ(resource_1, resource_3);
  histogram_tester.ExpectTotalCount(
      "Blink.MemoryCache.RevalidationPolicy2.Mock", 3);
  histogram_tester.ExpectBucketCount(
      "Blink.MemoryCache.RevalidationPolicy2.Mock",
      0 /* RevalidationPolicy::kUse */, 2);
}

TEST_P(ResourceFetcherTest, MetricsPerTopFrameSiteOpaqueOrigins) {
  base::HistogramTester histogram_tester;

  KURL url("http://127.0.0.1:8000/foo.html");
  ResourceResponse response(url);
  response.SetHttpStatusCode(200);
  response.SetHttpHeaderField(http_names::kCacheControl,
                              AtomicString("max-age=3600"));
  platform_->GetURLLoaderMockFactory()->RegisterURL(
      url, WrappedResourceResponse(response),
      test::PlatformTestDataPath(kTestResourceFilename));

  ResourceRequestHead request_head(url);
  scoped_refptr<const SecurityOrigin> origin_a =
      SecurityOrigin::Create(KURL("https://a.test"));
  scoped_refptr<const SecurityOrigin> opaque_origin1 =
      SecurityOrigin::CreateUniqueOpaque();
  request_head.SetTopFrameOrigin(opaque_origin1);
  request_head.SetRequestorOrigin(origin_a);
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(ResourceRequest(request_head));
  auto* fetcher_1 = CreateFetcher();
  Resource* resource_1 = MockResource::Fetch(fetch_params, fetcher_1, nullptr);
  ASSERT_TRUE(resource_1);
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_TRUE(resource_1->IsLoaded());
  EXPECT_TRUE(MemoryCache::Get()->Contains(resource_1));

  // Create a 2nd opaque top-level origin.
  auto* fetcher_2 = CreateFetcher();
  ResourceRequestHead request_head_2(url);
  scoped_refptr<const SecurityOrigin> opaque_origin2 =
      SecurityOrigin::CreateUniqueOpaque();
  request_head_2.SetTopFrameOrigin(opaque_origin2);
  request_head_2.SetRequestorOrigin(origin_a);
  FetchParameters fetch_params_2 =
      FetchParameters::CreateForTest(ResourceRequest(request_head_2));
  Resource* resource_2 =
      MockResource::Fetch(fetch_params_2, fetcher_2, nullptr);
  EXPECT_EQ(resource_1, resource_2);

  // Test histograms.
  histogram_tester.ExpectTotalCount(
      "Blink.MemoryCache.RevalidationPolicy2.Mock", 2);

  histogram_tester.ExpectBucketCount(
      "Blink.MemoryCache.RevalidationPolicy2.Mock",
      3 /* RevalidationPolicy::kLoad */, 1);
  histogram_tester.ExpectBucketCount(
      "Blink.MemoryCache.RevalidationPolicy2.Mock",
      0 /* RevalidationPolicy::kUse */, 1);

  // Now load the same resource with opaque_origin1 as top-frame site. The
  // histograms should be incremented.
  auto* fetcher_3 = CreateFetcher();
  ResourceRequestHead request_head_3(url);
  request_head_3.SetTopFrameOrigin(opaque_origin2);
  request_head_3.SetRequestorOrigin(origin_a);
  FetchParameters fetch_params_3 =
      FetchParameters::CreateForTest(ResourceRequest(request_head_3));
  Resource* resource_3 =
      MockResource::Fetch(fetch_params_2, fetcher_3, nullptr);
  EXPECT_EQ(resource_1, resource_3);
  histogram_tester.ExpectTotalCount(
      "Blink.MemoryCache.RevalidationPolicy2.Mock", 3);
  histogram_tester.ExpectBucketCount(
      "Blink.MemoryCache.RevalidationPolicy2.Mock",
      0 /* RevalidationPolicy::kUse */, 2);
}

TEST_P(ResourceFetcherTest, Vary) {
  scoped_refptr<const SecurityOrigin> source_origin =
      SecurityOrigin::CreateUniqueOpaque();
  KURL url("http://127.0.0.1:8000/foo.html");
  Resource* resource =
      RawResource::CreateForTest(url, source_origin, ResourceType::kRaw);
  AddResourceToMemoryCache(resource);

  ResourceResponse response(url);
  response.SetHttpStatusCode(200);
  response.SetHttpHeaderField(http_names::kCacheControl,
                              AtomicString("max-age=3600"));
  response.SetHttpHeaderField(http_names::kVary, AtomicString("*"));
  resource->ResponseReceived(response);
  resource->FinishForTest();
  ASSERT_TRUE(resource->MustReloadDueToVaryHeader(ResourceRequest(url)));

  auto* fetcher = CreateFetcher(
      *MakeGarbageCollected<TestResourceFetcherProperties>(source_origin));
  ResourceRequest resource_request(url);
  resource_request.SetRequestContext(
      mojom::blink::RequestContextType::INTERNAL);
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(std::move(resource_request));
  platform_->GetURLLoaderMockFactory()->RegisterURL(url, WebURLResponse(), "");
  Resource* new_resource = RawResource::Fetch(fetch_params, fetcher, nullptr);
  EXPECT_NE(resource, new_resource);
  new_resource->Loader()->Cancel();
}

TEST_P(ResourceFetcherTest, VaryOnBack) {
  scoped_refptr<const SecurityOrigin> source_origin =
      SecurityOrigin::CreateUniqueOpaque();
  auto* fetcher = CreateFetcher(
      *MakeGarbageCollected<TestResourceFetcherProperties>(source_origin));

  KURL url("http://127.0.0.1:8000/foo.html");
  Resource* resource =
      RawResource::CreateForTest(url, source_origin, ResourceType::kRaw);
  AddResourceToMemoryCache(resource);

  ResourceResponse response(url);
  response.SetHttpStatusCode(200);
  response.SetHttpHeaderField(http_names::kCacheControl,
                              AtomicString("max-age=3600"));
  response.SetHttpHeaderField(http_names::kVary, AtomicString("*"));
  resource->ResponseReceived(response);
  resource->FinishForTest();
  ASSERT_TRUE(resource->MustReloadDueToVaryHeader(ResourceRequest(url)));

  ResourceRequest resource_request(url);
  resource_request.SetCacheMode(mojom::FetchCacheMode::kForceCache);
  resource_request.SetRequestContext(
      mojom::blink::RequestContextType::INTERNAL);
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(std::move(resource_request));
  Resource* new_resource = RawResource::Fetch(fetch_params, fetcher, nullptr);
  EXPECT_EQ(resource, new_resource);
}

TEST_P(ResourceFetcherTest, VaryResource) {
  auto* fetcher = CreateFetcher();

  KURL url("http://127.0.0.1:8000/foo.html");
  ResourceResponse response(url);
  response.SetHttpStatusCode(200);
  response.SetHttpHeaderField(http_names::kCacheControl,
                              AtomicString("max-age=3600"));
  response.SetHttpHeaderField(http_names::kVary, AtomicString("*"));
  platform_->GetURLLoaderMockFactory()->RegisterURL(
      url, WrappedResourceResponse(response),
      test::PlatformTestDataPath(kTestResourceFilename));

  FetchParameters fetch_params_original =
      FetchParameters::CreateForTest(ResourceRequest(url));
  Resource* resource =
      MockResource::Fetch(fetch_params_original, fetcher, nullptr);
  ASSERT_TRUE(resource);
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  ASSERT_TRUE(resource->MustReloadDueToVaryHeader(ResourceRequest(url)));

  FetchParameters fetch_params =
      FetchParameters::CreateForTest(ResourceRequest(url));
  Resource* new_resource = MockResource::Fetch(fetch_params, fetcher, nullptr);
  EXPECT_EQ(resource, new_resource);
}

// Tests that a cached response with `Vary: User-Agent` is reused only while
// the fetch context's User-Agent matches the one the cached request was sent
// with. The new request is compared before it is prepared, so it has no
// User-Agent of its own yet.
TEST_P(ResourceFetcherTest, VaryUserAgentComparesContextUserAgent) {
  ScopedAllowUserAgentHeaderFromScriptForTest allow_user_agent(true);
  scoped_refptr<const SecurityOrigin> source_origin =
      SecurityOrigin::CreateUniqueOpaque();
  const KURL url("http://example.com/foo.html");
  ResourceRequest cached_request(url);
  cached_request.SetRequestorOrigin(source_origin);
  cached_request.SetContentUserAgent(AtomicString("AgentA/1.0"));
  Resource* resource =
      RawResource::CreateForTest(cached_request, ResourceType::kRaw);
  AddResourceToMemoryCache(resource);

  ResourceResponse response(url);
  response.SetHttpStatusCode(200);
  response.SetHttpHeaderField(http_names::kCacheControl,
                              AtomicString("max-age=3600"));
  response.SetHttpHeaderField(http_names::kVary, http_names::kUserAgent);
  resource->ResponseReceived(response);
  resource->FinishForTest();

  auto* context = MakeGarbageCollected<MockFetchContext>();
  auto* fetcher = CreateFetcher(
      *MakeGarbageCollected<TestResourceFetcherProperties>(source_origin),
      context);
  auto fetch = [&] {
    ResourceRequest resource_request(url);
    resource_request.SetRequestContext(
        mojom::blink::RequestContextType::INTERNAL);
    FetchParameters fetch_params =
        FetchParameters::CreateForTest(std::move(resource_request));
    return RawResource::Fetch(fetch_params, fetcher, nullptr);
  };

  context->set_user_agent("AgentA/1.0");
  EXPECT_EQ(resource, fetch());

  context->set_user_agent("AgentB/1.0");
  platform_->GetURLLoaderMockFactory()->RegisterURL(url, WebURLResponse(), "");
  Resource* new_resource = fetch();
  ASSERT_NE(resource, new_resource);
  ASSERT_TRUE(new_resource->Loader());
  new_resource->Loader()->Cancel();
}

class RequestSameResourceOnComplete
    : public GarbageCollected<RequestSameResourceOnComplete>,
      public RawResourceClient {
 public:
  RequestSameResourceOnComplete(
      URLLoaderMockFactory* mock_factory,
      FetchParameters& params,
      ResourceFetcher* fetcher,
      ContextLifecycleNotifier* context_lifecycle_notifier)
      : mock_factory_(mock_factory),
        source_origin_(fetcher->GetProperties()
                           .GetFetchClientSettingsObject()
                           .GetSecurityOrigin()),
        context_lifecycle_notifier_(context_lifecycle_notifier) {
    MockResource::Fetch(params, fetcher, this);
  }

  void NotifyFinished(Resource* resource) override {
    EXPECT_EQ(GetResource(), resource);
    auto* properties =
        MakeGarbageCollected<TestResourceFetcherProperties>(source_origin_);
    MockFetchContext* context = MakeGarbageCollected<MockFetchContext>();
    auto* fetcher2 = MakeGarbageCollected<ResourceFetcher>(ResourceFetcherInit(
        properties->MakeDetachable(), context,
        base::MakeRefCounted<scheduler::FakeTaskRunner>(),
        base::MakeRefCounted<scheduler::FakeTaskRunner>(),
        MakeGarbageCollected<TestLoaderFactory>(mock_factory_),
        context_lifecycle_notifier_,
        nullptr /* back_forward_cache_loader_helper */));
    ResourceRequest resource_request2(GetResource()->Url());
    resource_request2.SetCacheMode(mojom::FetchCacheMode::kValidateCache);
    FetchParameters fetch_params2 =
        FetchParameters::CreateForTest(std::move(resource_request2));
    Resource* resource2 = MockResource::Fetch(fetch_params2, fetcher2, nullptr);
    EXPECT_EQ(GetResource(), resource2);
    notify_finished_called_ = true;
    ClearResource();
  }
  bool NotifyFinishedCalled() const { return notify_finished_called_; }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(context_lifecycle_notifier_);
    RawResourceClient::Trace(visitor);
  }

  String DebugName() const override { return "RequestSameResourceOnComplete"; }

 private:
  raw_ptr<URLLoaderMockFactory> mock_factory_;
  bool notify_finished_called_ = false;
  scoped_refptr<const SecurityOrigin> source_origin_;
  Member<ContextLifecycleNotifier> context_lifecycle_notifier_;
};

TEST_P(ResourceFetcherTest, DISABLED_RevalidateWhileFinishingLoading) {
  scoped_refptr<const SecurityOrigin> source_origin =
      SecurityOrigin::CreateUniqueOpaque();
  KURL url("http://127.0.0.1:8000/foo.png");

  ResourceResponse response(url);
  response.SetHttpStatusCode(200);
  response.SetHttpHeaderField(http_names::kCacheControl,
                              AtomicString("max-age=3600"));
  response.SetHttpHeaderField(http_names::kETag, AtomicString("1234567890"));
  platform_->GetURLLoaderMockFactory()->RegisterURL(
      url, WrappedResourceResponse(response),
      test::PlatformTestDataPath(kTestResourceFilename));

  ResourceFetcher* fetcher1 = CreateFetcher(
      *MakeGarbageCollected<TestResourceFetcherProperties>(source_origin));
  ResourceRequest request1(url);
  request1.SetHttpHeaderField(http_names::kCacheControl,
                              AtomicString("no-cache"));
  FetchParameters fetch_params1 =
      FetchParameters::CreateForTest(std::move(request1));
  ScopedMockContextLifecycleNotifier notifier2;
  Persistent<RequestSameResourceOnComplete> client =
      MakeGarbageCollected<RequestSameResourceOnComplete>(
          platform_->GetURLLoaderMockFactory(), fetch_params1, fetcher1,
          notifier2.Notifier());
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_TRUE(client->NotifyFinishedCalled());
}

// TODO(crbug.com/850785): Reenable this.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_DontReuseMediaDataUrl DISABLED_DontReuseMediaDataUrl
#else
#define MAYBE_DontReuseMediaDataUrl DontReuseMediaDataUrl
#endif
TEST_P(ResourceFetcherTest, MAYBE_DontReuseMediaDataUrl) {
  auto* fetcher = CreateFetcher();
  ResourceRequest request(KURL("data:text/html,foo"));
  request.SetRequestContext(mojom::blink::RequestContextType::VIDEO);
  ResourceLoaderOptions options(nullptr /* world */);
  options.data_buffering_policy = kDoNotBufferData;
  options.initiator_info.name = fetch_initiator_type_names::kInternal;
  FetchParameters fetch_params(std::move(request), options);
  Resource* resource1 = RawResource::FetchMedia(fetch_params, fetcher, nullptr);
  Resource* resource2 = RawResource::FetchMedia(fetch_params, fetcher, nullptr);
  EXPECT_NE(resource1, resource2);
}

class ServeRequestsOnCompleteClient final
    : public GarbageCollected<ServeRequestsOnCompleteClient>,
      public RawResourceClient {
 public:
  explicit ServeRequestsOnCompleteClient(URLLoaderMockFactory* mock_factory)
      : mock_factory_(mock_factory) {}

  void NotifyFinished(Resource*) override {
    mock_factory_->ServeAsynchronousRequests();
    ClearResource();
  }

  // No callbacks should be received except for the NotifyFinished() triggered
  // by ResourceLoader::Cancel().
  void DataSent(Resource*, uint64_t, uint64_t) override { ASSERT_TRUE(false); }
  void ResponseReceived(Resource*, const ResourceResponse&) override {
    ASSERT_TRUE(false);
  }
  void CachedMetadataReceived(Resource*, mojo_base::BigBuffer) override {
    ASSERT_TRUE(false);
  }
  void DataReceived(Resource*, base::span<const char>) override {
    ASSERT_TRUE(false);
  }
  bool RedirectReceived(Resource*,
                        const ResourceRequest&,
                        const ResourceResponse&) override {
    ADD_FAILURE();
    return true;
  }
  void DataDownloaded(Resource*, uint64_t) override { ASSERT_TRUE(false); }

  void Trace(Visitor* visitor) const override {
    RawResourceClient::Trace(visitor);
  }

  String DebugName() const override { return "ServeRequestsOnCompleteClient"; }

 private:
  raw_ptr<URLLoaderMockFactory, DanglingUntriaged> mock_factory_;
};

// Regression test for http://crbug.com/594072.
// This emulates a modal dialog triggering a nested run loop inside
// ResourceLoader::Cancel(). If the ResourceLoader doesn't promptly cancel its
// URLLoader before notifying its clients, a nested run loop  may send a network
// response, leading to an invalid state transition in ResourceLoader.
TEST_P(ResourceFetcherTest, ResponseOnCancel) {
  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterMockedURLLoad(url);

  auto* fetcher = CreateFetcher();
  ResourceRequest resource_request(url);
  resource_request.SetRequestContext(
      mojom::blink::RequestContextType::INTERNAL);
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(std::move(resource_request));
  Persistent<ServeRequestsOnCompleteClient> client =
      MakeGarbageCollected<ServeRequestsOnCompleteClient>(
          platform_->GetURLLoaderMockFactory());
  Resource* resource = RawResource::Fetch(fetch_params, fetcher, client);
  resource->Loader()->Cancel();
}

class ScopedMockRedirectRequester {
  STACK_ALLOCATED();

 public:
  ScopedMockRedirectRequester(
      URLLoaderMockFactory* mock_factory,
      MockFetchContext* context,
      scoped_refptr<base::SingleThreadTaskRunner> task_runner)
      : mock_factory_(mock_factory),
        context_(context),
        task_runner_(std::move(task_runner)) {}
  ScopedMockRedirectRequester(const ScopedMockRedirectRequester&) = delete;
  ScopedMockRedirectRequester& operator=(const ScopedMockRedirectRequester&) =
      delete;

  void RegisterRedirect(const WebString& from_url, const WebString& to_url) {
    KURL redirect_url(from_url);
    WebURLResponse redirect_response;
    redirect_response.SetCurrentRequestUrl(redirect_url);
    redirect_response.SetHttpStatusCode(301);
    redirect_response.SetHttpHeaderField(http_names::kLocation, to_url);
    redirect_response.SetEncodedDataLength(kRedirectResponseOverheadBytes);

    mock_factory_->RegisterURL(redirect_url, redirect_response, "");
  }

  void RegisterFinalResource(const WebString& url) {
    url_test_helpers::RegisterMockedURLLoad(
        KURL(url), test::PlatformTestDataPath(kTestResourceFilename),
        kTestResourceMimeType, mock_factory_);
  }

  void Request(const WebString& url) {
    auto* properties = MakeGarbageCollected<TestResourceFetcherProperties>();
    auto* fetcher = MakeGarbageCollected<ResourceFetcher>(ResourceFetcherInit(
        properties->MakeDetachable(), context_, task_runner_,
        base::MakeRefCounted<scheduler::FakeTaskRunner>(),
        MakeGarbageCollected<TestLoaderFactory>(mock_factory_),
        context_lifecycle_notifier_.Notifier(),
        nullptr /* back_forward_cache_loader_helper */));
    ResourceRequest resource_request(url);
    resource_request.SetRequestContext(
        mojom::blink::RequestContextType::INTERNAL);
    FetchParameters fetch_params =
        FetchParameters::CreateForTest(std::move(resource_request));
    RawResource::Fetch(fetch_params, fetcher, nullptr);
    mock_factory_->ServeAsynchronousRequests();
  }

 private:
  URLLoaderMockFactory* mock_factory_;
  MockFetchContext* context_;
  const scoped_refptr<base::SingleThreadTaskRunner> task_runner_;
  ScopedMockContextLifecycleNotifier context_lifecycle_notifier_;
};

TEST_P(ResourceFetcherTest, SynchronousRequest) {
  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterMockedURLLoad(url);

  auto* fetcher = CreateFetcher();
  ResourceRequest resource_request(url);
  resource_request.SetRequestContext(
      mojom::blink::RequestContextType::INTERNAL);
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(std::move(resource_request));
  fetch_params.MakeSynchronous();
  Resource* resource = RawResource::Fetch(fetch_params, fetcher, nullptr);
  EXPECT_TRUE(resource->IsLoaded());
  EXPECT_EQ(ResourceLoadPriority::kHighest,
            resource->GetResourceRequest().Priority());
}

TEST_P(ResourceFetcherTest, PingPriority) {
  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterMockedURLLoad(url);

  auto* fetcher = CreateFetcher();
  ResourceRequest resource_request(url);
  resource_request.SetRequestContext(mojom::blink::RequestContextType::PING);
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(std::move(resource_request));
  Resource* resource = RawResource::Fetch(fetch_params, fetcher, nullptr);
  EXPECT_EQ(ResourceLoadPriority::kVeryLow,
            resource->GetResourceRequest().Priority());
}

TEST_P(ResourceFetcherTest, PreloadResourceTwice) {
  auto* fetcher = CreateFetcher();

  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterMockedURLLoad(url);

  FetchParameters fetch_params_original =
      FetchParameters::CreateForTest(ResourceRequest(url));
  fetch_params_original.SetLinkPreload(true);
  Resource* resource =
      MockResource::Fetch(fetch_params_original, fetcher, nullptr);
  ASSERT_TRUE(resource);
  EXPECT_TRUE(resource->IsLinkPreload());
  EXPECT_TRUE(fetcher->ContainsAsPreloadForTesting(resource));
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();

  FetchParameters fetch_params =
      FetchParameters::CreateForTest(ResourceRequest(url));
  fetch_params.SetLinkPreload(true);
  Resource* new_resource = MockResource::Fetch(fetch_params, fetcher, nullptr);
  EXPECT_EQ(resource, new_resource);
  EXPECT_TRUE(fetcher->ContainsAsPreloadForTesting(resource));

  fetcher->ClearPreloads(ResourceFetcher::kClearAllPreloads);
  EXPECT_FALSE(fetcher->ContainsAsPreloadForTesting(resource));
  EXPECT_FALSE(MemoryCache::Get()->Contains(resource));
  EXPECT_TRUE(resource->IsUnusedPreload());
}

TEST_P(ResourceFetcherTest, LinkPreloadResourceAndUse) {
  auto* fetcher = CreateFetcher();

  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterMockedURLLoad(url);

  // Link preload preload scanner
  FetchParameters fetch_params_original =
      FetchParameters::CreateForTest(ResourceRequest(url));
  fetch_params_original.SetLinkPreload(true);
  Resource* resource =
      MockResource::Fetch(fetch_params_original, fetcher, nullptr);
  ASSERT_TRUE(resource);
  EXPECT_TRUE(resource->IsLinkPreload());
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();

  // Resource created by preload scanner
  FetchParameters fetch_params_preload_scanner =
      FetchParameters::CreateForTest(ResourceRequest(url));
  Resource* preload_scanner_resource =
      MockResource::Fetch(fetch_params_preload_scanner, fetcher, nullptr);
  EXPECT_EQ(resource, preload_scanner_resource);
  EXPECT_TRUE(resource->IsLinkPreload());

  // Resource created by parser
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(ResourceRequest(url));
  Persistent<MockResourceClient> client =
      MakeGarbageCollected<MockResourceClient>();
  Resource* new_resource = MockResource::Fetch(fetch_params, fetcher, client);
  EXPECT_EQ(resource, new_resource);
  EXPECT_TRUE(resource->IsLinkPreload());

  // DCL reached
  fetcher->ClearPreloads(ResourceFetcher::kClearSpeculativeMarkupPreloads);
  EXPECT_TRUE(MemoryCache::Get()->Contains(resource));
  EXPECT_FALSE(resource->IsUnusedPreload());
}

TEST_P(ResourceFetcherTest, PreloadMatchWithBypassingCache) {
  auto* fetcher = CreateFetcher();
  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterMockedURLLoad(url);

  FetchParameters fetch_params_original =
      FetchParameters::CreateForTest(ResourceRequest(url));
  fetch_params_original.SetLinkPreload(true);
  Resource* resource =
      MockResource::Fetch(fetch_params_original, fetcher, nullptr);
  ASSERT_TRUE(resource);
  EXPECT_TRUE(resource->IsLinkPreload());
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();

  FetchParameters fetch_params_second =
      FetchParameters::CreateForTest(ResourceRequest(url));
  fetch_params_second.MutableResourceRequest().SetCacheMode(
      mojom::FetchCacheMode::kBypassCache);
  Resource* second_resource =
      MockResource::Fetch(fetch_params_second, fetcher, nullptr);
  EXPECT_EQ(resource, second_resource);
  EXPECT_TRUE(resource->IsLinkPreload());
}

TEST_P(ResourceFetcherTest, CrossFramePreloadMatchIsNotAllowed) {
  auto* fetcher = CreateFetcher();
  auto* fetcher2 = CreateFetcher();

  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterMockedURLLoad(url);

  FetchParameters fetch_params_original =
      FetchParameters::CreateForTest(ResourceRequest(url));
  fetch_params_original.SetLinkPreload(true);
  Resource* resource =
      MockResource::Fetch(fetch_params_original, fetcher, nullptr);
  ASSERT_TRUE(resource);
  EXPECT_TRUE(resource->IsLinkPreload());
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();

  FetchParameters fetch_params_second =
      FetchParameters::CreateForTest(ResourceRequest(url));
  fetch_params_second.MutableResourceRequest().SetCacheMode(
      mojom::FetchCacheMode::kBypassCache);
  Resource* second_resource =
      MockResource::Fetch(fetch_params_second, fetcher2, nullptr);

  EXPECT_NE(resource, second_resource);
  EXPECT_TRUE(resource->IsLinkPreload());
}

TEST_P(ResourceFetcherTest, RepetitiveLinkPreloadShouldBeMerged) {
  auto* fetcher = CreateFetcher();

  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterMockedURLLoad(url);

  FetchParameters fetch_params_for_request =
      FetchParameters::CreateForTest(ResourceRequest(url));
  FetchParameters fetch_params_for_preload =
      FetchParameters::CreateForTest(ResourceRequest(url));
  fetch_params_for_preload.SetLinkPreload(true);

  Resource* resource1 =
      MockResource::Fetch(fetch_params_for_preload, fetcher, nullptr);
  ASSERT_TRUE(resource1);
  EXPECT_TRUE(resource1->IsUnusedPreload());
  EXPECT_TRUE(fetcher->ContainsAsPreloadForTesting(resource1));
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();

  // The second preload fetch returns the first preload.
  Resource* resource2 =
      MockResource::Fetch(fetch_params_for_preload, fetcher, nullptr);
  EXPECT_TRUE(fetcher->ContainsAsPreloadForTesting(resource1));
  EXPECT_TRUE(resource1->IsUnusedPreload());
  EXPECT_EQ(resource1, resource2);

  // preload matching
  Resource* resource3 =
      MockResource::Fetch(fetch_params_for_request, fetcher, nullptr);
  EXPECT_EQ(resource1, resource3);
  EXPECT_FALSE(fetcher->ContainsAsPreloadForTesting(resource1));
  EXPECT_FALSE(resource1->IsUnusedPreload());
}

TEST_P(ResourceFetcherTest, RepetitiveSpeculativePreloadShouldBeMerged) {
  auto* fetcher = CreateFetcher();

  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterMockedURLLoad(url);

  FetchParameters fetch_params_for_request =
      FetchParameters::CreateForTest(ResourceRequest(url));
  FetchParameters fetch_params_for_preload =
      FetchParameters::CreateForTest(ResourceRequest(url));
  fetch_params_for_preload.SetSpeculativePreloadType(
      FetchParameters::SpeculativePreloadType::kInDocument);

  Resource* resource1 =
      MockResource::Fetch(fetch_params_for_preload, fetcher, nullptr);
  ASSERT_TRUE(resource1);
  EXPECT_TRUE(resource1->IsUnusedPreload());
  EXPECT_TRUE(fetcher->ContainsAsPreloadForTesting(resource1));
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();

  // The second preload fetch returns the first preload.
  Resource* resource2 =
      MockResource::Fetch(fetch_params_for_preload, fetcher, nullptr);
  EXPECT_TRUE(fetcher->ContainsAsPreloadForTesting(resource1));
  EXPECT_TRUE(resource1->IsUnusedPreload());
  EXPECT_EQ(resource1, resource2);

  // preload matching
  Resource* resource3 =
      MockResource::Fetch(fetch_params_for_request, fetcher, nullptr);
  EXPECT_EQ(resource1, resource3);
  EXPECT_FALSE(fetcher->ContainsAsPreloadForTesting(resource1));
  EXPECT_FALSE(resource1->IsUnusedPreload());
}

TEST_P(ResourceFetcherTest, SpeculativePreloadShouldBePromotedToLinkPreload) {
  auto* fetcher = CreateFetcher();

  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterMockedURLLoad(url);

  FetchParameters fetch_params_for_request =
      FetchParameters::CreateForTest(ResourceRequest(url));
  FetchParameters fetch_params_for_speculative_preload =
      FetchParameters::CreateForTest(ResourceRequest(url));
  fetch_params_for_speculative_preload.SetSpeculativePreloadType(
      FetchParameters::SpeculativePreloadType::kInDocument);
  FetchParameters fetch_params_for_link_preload =
      FetchParameters::CreateForTest(ResourceRequest(url));
  fetch_params_for_link_preload.SetLinkPreload(true);

  Resource* resource1 = MockResource::Fetch(
      fetch_params_for_speculative_preload, fetcher, nullptr);
  ASSERT_TRUE(resource1);
  EXPECT_TRUE(resource1->IsUnusedPreload());
  EXPECT_FALSE(resource1->IsLinkPreload());
  EXPECT_TRUE(fetcher->ContainsAsPreloadForTesting(resource1));
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();

  // The second preload fetch returns the first preload.
  Resource* resource2 =
      MockResource::Fetch(fetch_params_for_link_preload, fetcher, nullptr);
  EXPECT_TRUE(fetcher->ContainsAsPreloadForTesting(resource1));
  EXPECT_TRUE(resource1->IsUnusedPreload());
  EXPECT_TRUE(resource1->IsLinkPreload());
  EXPECT_EQ(resource1, resource2);

  // preload matching
  Resource* resource3 =
      MockResource::Fetch(fetch_params_for_request, fetcher, nullptr);
  EXPECT_EQ(resource1, resource3);
  EXPECT_FALSE(fetcher->ContainsAsPreloadForTesting(resource1));
  EXPECT_FALSE(resource1->IsUnusedPreload());
  EXPECT_TRUE(resource1->IsLinkPreload());
}

TEST_P(ResourceFetcherTest, Revalidate304) {
  scoped_refptr<const SecurityOrigin> source_origin =
      SecurityOrigin::CreateUniqueOpaque();

  KURL url("http://127.0.0.1:8000/foo.html");
  Resource* resource =
      RawResource::CreateForTest(url, source_origin, ResourceType::kRaw);
  AddResourceToMemoryCache(resource);

  ResourceResponse response(url);
  response.SetHttpStatusCode(304);
  response.SetHttpHeaderField(http_names::kETag, AtomicString("1234567890"));
  resource->ResponseReceived(response);
  resource->FinishForTest();

  auto* fetcher = CreateFetcher(
      *MakeGarbageCollected<TestResourceFetcherProperties>(source_origin));
  ResourceRequest resource_request(url);
  resource_request.SetRequestContext(
      mojom::blink::RequestContextType::INTERNAL);
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(std::move(resource_request));
  platform_->GetURLLoaderMockFactory()->RegisterURL(url, WebURLResponse(), "");
  Resource* new_resource = RawResource::Fetch(fetch_params, fetcher, nullptr);
  fetcher->StopFetching();

  EXPECT_NE(resource, new_resource);
}

TEST_P(ResourceFetcherTest, LinkPreload304MatchClearsUnusedPreload) {
  ScopedSpeculationMeasurementForTest enable_speculation_measurement(true);
  base::HistogramTester histogram_tester;
  auto* fetcher = CreateFetcher();

  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterMockedURLLoad(url);

  // Link preload request
  FetchParameters fetch_params_preload =
      FetchParameters::CreateForTest(ResourceRequest(url));
  fetch_params_preload.SetLinkPreload(true);
  Resource* preload_resource =
      MockResource::Fetch(fetch_params_preload, fetcher, nullptr);
  ASSERT_TRUE(preload_resource);
  EXPECT_TRUE(preload_resource->IsLinkPreload());
  EXPECT_TRUE(preload_resource->IsUnusedPreload());
  EXPECT_TRUE(fetcher->ContainsAsPreloadForTesting(preload_resource));

  // Response returns 304 without body
  ResourceResponse response(url);
  response.SetHttpStatusCode(304);
  preload_resource->ResponseReceived(response);
  preload_resource->FinishForTest();

  // Subsequent actual request matches the preload URL
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(ResourceRequest(url));
  Resource* new_resource = MockResource::Fetch(fetch_params, fetcher, nullptr);

  // The 304 preload resource cannot be reused, so a new Resource is fetched.
  EXPECT_NE(preload_resource, new_resource);
  // But preload_resource should be removed from preloads_ and not considered
  // unused.
  EXPECT_FALSE(fetcher->ContainsAsPreloadForTesting(preload_resource));
  EXPECT_FALSE(preload_resource->IsUnusedPreload());

  const auto& preload_records = fetcher->GetPreloadRecords();
  auto it = preload_records.find(url);
  ASSERT_TRUE(it != preload_records.end());
  EXPECT_TRUE(it->value.used_time.has_value());

  fetcher->ScheduleWarnUnusedPreloads(base::DoNothing());
  static_cast<scheduler::FakeTaskRunner*>(fetcher->GetTaskRunner().get())
      ->RunUntilIdle();
  histogram_tester.ExpectTotalCount("Renderer.Preload.UnusedResource", 0);
  histogram_tester.ExpectTotalCount("Renderer.Preload.UnusedResource2", 0);
  histogram_tester.ExpectTotalCount(
      "Renderer.Preload.UnusedResource2.LinkPreload", 0);
  histogram_tester.ExpectTotalCount("Renderer.Preload.UnusedResourceCount", 0);
}

TEST_P(ResourceFetcherTest, LinkPreload304NeverReferencedWarnsUnused) {
  ScopedSpeculationMeasurementForTest enable_speculation_measurement(true);
  base::HistogramTester histogram_tester;
  auto* fetcher = CreateFetcher();

  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterMockedURLLoad(url);

  // Link preload request receives 304 response
  FetchParameters fetch_params_preload =
      FetchParameters::CreateForTest(ResourceRequest(url));
  fetch_params_preload.SetLinkPreload(true);
  Resource* preload_resource =
      MockResource::Fetch(fetch_params_preload, fetcher, nullptr);
  ASSERT_TRUE(preload_resource);
  EXPECT_TRUE(preload_resource->IsLinkPreload());
  EXPECT_TRUE(preload_resource->IsUnusedPreload());
  EXPECT_TRUE(fetcher->ContainsAsPreloadForTesting(preload_resource));

  ResourceResponse response(url);
  response.SetHttpStatusCode(304);
  preload_resource->ResponseReceived(response);
  preload_resource->FinishForTest();

  // The preload is never referenced by any subsequent request.
  EXPECT_TRUE(fetcher->ContainsAsPreloadForTesting(preload_resource));
  EXPECT_TRUE(preload_resource->IsUnusedPreload());

  const auto& preload_records = fetcher->GetPreloadRecords();
  auto it = preload_records.find(url);
  ASSERT_TRUE(it != preload_records.end());
  EXPECT_FALSE(it->value.used_time.has_value());

  fetcher->ScheduleWarnUnusedPreloads(base::DoNothing());
  static_cast<scheduler::FakeTaskRunner*>(fetcher->GetTaskRunner().get())
      ->RunUntilIdle();
  histogram_tester.ExpectBucketCount(
      "Renderer.Preload.UnusedResource",
      static_cast<int>(preload_resource->GetType()), 1);
  histogram_tester.ExpectBucketCount("Renderer.Preload.UnusedResource2",
                                     preload_resource->GetType(), 1);
  histogram_tester.ExpectBucketCount(
      "Renderer.Preload.UnusedResource2.LinkPreload",
      preload_resource->GetType(), 1);
  histogram_tester.ExpectBucketCount("Renderer.Preload.UnusedResourceCount", 1,
                                     1);
  histogram_tester.ExpectTotalCount("Renderer.Preload.UnusedResource", 1);
  histogram_tester.ExpectTotalCount("Renderer.Preload.UnusedResource2", 1);
  histogram_tester.ExpectTotalCount(
      "Renderer.Preload.UnusedResource2.LinkPreload", 1);
  histogram_tester.ExpectTotalCount("Renderer.Preload.UnusedResourceCount", 1);
}

TEST_P(ResourceFetcherTest,
       LinkPreload304WithParameterMismatchDoesNotClearPreload) {
  ScopedSpeculationMeasurementForTest enable_speculation_measurement(true);
  base::HistogramTester histogram_tester;
  auto* fetcher = CreateFetcher();

  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterMockedURLLoad(url);

  // Link preload request with credentials mode omit
  FetchParameters fetch_params_preload =
      FetchParameters::CreateForTest(ResourceRequest(url));
  fetch_params_preload.SetLinkPreload(true);
  fetch_params_preload.MutableResourceRequest().SetCredentialsMode(
      network::mojom::CredentialsMode::kOmit);
  Resource* preload_resource =
      MockResource::Fetch(fetch_params_preload, fetcher, nullptr);
  ASSERT_TRUE(preload_resource);
  EXPECT_TRUE(preload_resource->IsLinkPreload());
  EXPECT_TRUE(preload_resource->IsUnusedPreload());
  EXPECT_TRUE(fetcher->ContainsAsPreloadForTesting(preload_resource));

  ResourceResponse response(url);
  response.SetHttpStatusCode(304);
  preload_resource->ResponseReceived(response);
  preload_resource->FinishForTest();

  // Subsequent actual request with credentials mode include (mismatched)
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(ResourceRequest(url));
  fetch_params.MutableResourceRequest().SetCredentialsMode(
      network::mojom::CredentialsMode::kInclude);
  Resource* new_resource = MockResource::Fetch(fetch_params, fetcher, nullptr);

  EXPECT_NE(preload_resource, new_resource);
  // Because parameters mismatched, preload_resource should NOT be cleared from
  // preloads_ and should remain unused.
  EXPECT_TRUE(fetcher->ContainsAsPreloadForTesting(preload_resource));
  EXPECT_TRUE(preload_resource->IsUnusedPreload());

  const auto& preload_records = fetcher->GetPreloadRecords();
  auto it = preload_records.find(url);
  ASSERT_TRUE(it != preload_records.end());
  EXPECT_FALSE(it->value.used_time.has_value());

  fetcher->ScheduleWarnUnusedPreloads(base::DoNothing());
  static_cast<scheduler::FakeTaskRunner*>(fetcher->GetTaskRunner().get())
      ->RunUntilIdle();
  histogram_tester.ExpectBucketCount(
      "Renderer.Preload.UnusedResource",
      static_cast<int>(preload_resource->GetType()), 1);
  histogram_tester.ExpectBucketCount("Renderer.Preload.UnusedResource2",
                                     preload_resource->GetType(), 1);
  histogram_tester.ExpectBucketCount(
      "Renderer.Preload.UnusedResource2.LinkPreload",
      preload_resource->GetType(), 1);
  histogram_tester.ExpectBucketCount("Renderer.Preload.UnusedResourceCount", 1,
                                     1);
  histogram_tester.ExpectTotalCount("Renderer.Preload.UnusedResource", 1);
  histogram_tester.ExpectTotalCount("Renderer.Preload.UnusedResource2", 1);
  histogram_tester.ExpectTotalCount(
      "Renderer.Preload.UnusedResource2.LinkPreload", 1);
  histogram_tester.ExpectTotalCount("Renderer.Preload.UnusedResourceCount", 1);
}

TEST_P(ResourceFetcherTest, LinkPreloadResourceMultipleFetchersAndMove) {
  auto* fetcher = CreateFetcher();
  auto* fetcher2 = CreateFetcher();

  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterMockedURLLoad(url);

  FetchParameters fetch_params_original =
      FetchParameters::CreateForTest(ResourceRequest(url));
  fetch_params_original.SetLinkPreload(true);
  Resource* resource =
      MockResource::Fetch(fetch_params_original, fetcher, nullptr);
  ASSERT_TRUE(resource);
  EXPECT_TRUE(resource->IsLinkPreload());
  EXPECT_EQ(0, fetcher->BlockingRequestCount());

  // Resource created by parser on the second fetcher
  FetchParameters fetch_params2 =
      FetchParameters::CreateForTest(ResourceRequest(url));
  Persistent<MockResourceClient> client2 =
      MakeGarbageCollected<MockResourceClient>();
  Resource* new_resource2 =
      MockResource::Fetch(fetch_params2, fetcher2, client2);
  EXPECT_NE(resource, new_resource2);
  EXPECT_EQ(0, fetcher2->BlockingRequestCount());
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
}

// TODO(crbug.com/850785): Reenable this.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_ContentTypeDataURL DISABLED_ContentTypeDataURL
#else
#define MAYBE_ContentTypeDataURL ContentTypeDataURL
#endif
TEST_P(ResourceFetcherTest, MAYBE_ContentTypeDataURL) {
  auto* fetcher = CreateFetcher();
  FetchParameters fetch_params = FetchParameters::CreateForTest(
      ResourceRequest("data:text/testmimetype,foo"));
  Resource* resource = MockResource::Fetch(fetch_params, fetcher, nullptr);
  ASSERT_TRUE(resource);
  EXPECT_EQ(ResourceStatus::kCached, resource->GetStatus());
  EXPECT_EQ("text/testmimetype", resource->GetResponse().MimeType());
  EXPECT_EQ("text/testmimetype", resource->GetResponse().HttpContentType());
}

// Request with the Content-ID scheme must not be canceled, even if there is no
// MHTMLArchive to serve them.
// Note: Not blocking it is important because there are some embedders of
// Android WebView that are intercepting Content-ID URLs and serve their own
// resources. Please see https://crbug.com/739658.
TEST_P(ResourceFetcherTest, ContentIdURL) {
  KURL url("cid:0123456789@example.com");
  ResourceResponse response(url);
  response.SetHttpStatusCode(200);
  platform_->GetURLLoaderMockFactory()->RegisterURL(
      url, WrappedResourceResponse(response),
      test::PlatformTestDataPath(kTestResourceFilename));

  auto* fetcher = CreateFetcher();

  // Subresource case.
  {
    ResourceRequest resource_request(url);
    resource_request.SetRequestContext(mojom::blink::RequestContextType::VIDEO);
    FetchParameters fetch_params =
        FetchParameters::CreateForTest(std::move(resource_request));
    RawResource* resource =
        RawResource::FetchMedia(fetch_params, fetcher, nullptr);
    ASSERT_NE(nullptr, resource);
    EXPECT_FALSE(resource->ErrorOccurred());
  }
}

TEST_P(ResourceFetcherTest, StaleWhileRevalidate) {
  scoped_refptr<const SecurityOrigin> source_origin =
      SecurityOrigin::CreateUniqueOpaque();
  auto* observer = MakeGarbageCollected<TestResourceLoadObserver>();
  MockFetchContext* context = MakeGarbageCollected<MockFetchContext>();
  auto* fetcher = CreateFetcher(
      *MakeGarbageCollected<TestResourceFetcherProperties>(source_origin),
      context);
  fetcher->SetResourceLoadObserver(observer);

  KURL url("http://127.0.0.1:8000/foo.html");
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(ResourceRequest(url));

  ResourceResponse response(url);
  response.SetHttpStatusCode(200);
  response.SetHttpHeaderField(
      http_names::kCacheControl,
      AtomicString("max-age=0, stale-while-revalidate=40"));

  platform_->GetURLLoaderMockFactory()->RegisterURL(
      url, WrappedResourceResponse(response),
      test::PlatformTestDataPath(kTestResourceFilename));
  Resource* resource = MockResource::Fetch(fetch_params, fetcher, nullptr);
  ASSERT_TRUE(resource);

  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_TRUE(resource->IsLoaded());
  EXPECT_TRUE(MemoryCache::Get()->Contains(resource));

  ResourceRequest resource_request(url);
  resource_request.SetRequestContext(
      mojom::blink::RequestContextType::INTERNAL);
  FetchParameters fetch_params2 =
      FetchParameters::CreateForTest(std::move(resource_request));
  Resource* new_resource = MockResource::Fetch(fetch_params2, fetcher, nullptr);
  EXPECT_EQ(resource, new_resource);
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_TRUE(resource->IsLoaded());

  // Advance the clock, make sure the original resource gets removed from the
  // memory cache after the revalidation completes.
  task_environment_.AdvanceClock(base::Seconds(1));
  ResourceResponse revalidate_response(url);
  revalidate_response.SetHttpStatusCode(200);
  platform_->GetURLLoaderMockFactory()->UnregisterURL(url);
  platform_->GetURLLoaderMockFactory()->RegisterURL(
      url, WrappedResourceResponse(revalidate_response),
      test::PlatformTestDataPath(kTestResourceFilename));
  new_resource = MockResource::Fetch(fetch_params2, fetcher, nullptr);
  EXPECT_EQ(resource, new_resource);
  EXPECT_TRUE(MemoryCache::Get()->Contains(resource));
  static_cast<scheduler::FakeTaskRunner*>(fetcher->GetTaskRunner().get())
      ->RunUntilIdle();
  std::optional<PartialResourceRequest> swr_request =
      observer->GetLastRequest();
  ASSERT_TRUE(swr_request.has_value());
  EXPECT_EQ(ResourceLoadPriority::kVeryLow, swr_request->Priority());
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_FALSE(MemoryCache::Get()->Contains(resource));
}

TEST_P(ResourceFetcherTest, StaleWhileRevalidatePropagatesIsolatedWorld) {
  scoped_refptr<const SecurityOrigin> source_origin =
      SecurityOrigin::CreateUniqueOpaque();
  auto* observer = MakeGarbageCollected<TestResourceLoadObserver>();
  MockFetchContext* context = MakeGarbageCollected<MockFetchContext>();
  auto* fetcher = CreateFetcher(
      *MakeGarbageCollected<TestResourceFetcherProperties>(source_origin),
      context);
  fetcher->SetResourceLoadObserver(observer);

  KURL url("http://127.0.0.1:8000/foo.html");
  DOMWrapperWorld* isolated_world = DOMWrapperWorld::EnsureIsolatedWorld(
      /*v8::Isolate=*/nullptr, blink::kIsolatedWorldIdLimit - 1);
  FetchParameters fetch_params{ResourceRequest(url),
                               ResourceLoaderOptions(isolated_world)};

  ResourceResponse response(url);
  response.SetHttpStatusCode(200);
  response.SetHttpHeaderField(
      http_names::kCacheControl,
      AtomicString("max-age=0, stale-while-revalidate=40"));

  platform_->GetURLLoaderMockFactory()->RegisterURL(
      url, WrappedResourceResponse(response),
      test::PlatformTestDataPath(kTestResourceFilename));
  Resource* resource = MockResource::Fetch(fetch_params, fetcher, nullptr);
  ASSERT_TRUE(resource);

  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_TRUE(resource->IsLoaded());
  EXPECT_TRUE(MemoryCache::Get()->Contains(resource));
  EXPECT_EQ(isolated_world, observer->GetLastWorldForCsp());

  ResourceRequest resource_request(url);
  resource_request.SetRequestContext(
      mojom::blink::RequestContextType::INTERNAL);
  FetchParameters fetch_params2(std::move(resource_request),
                                ResourceLoaderOptions(isolated_world));
  Resource* new_resource = MockResource::Fetch(fetch_params2, fetcher, nullptr);
  EXPECT_EQ(resource, new_resource);
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_TRUE(resource->IsLoaded());
  EXPECT_EQ(isolated_world, observer->GetLastWorldForCsp());

  // Advance the clock, make sure the original resource gets removed from the
  // memory cache after the revalidation completes.
  task_environment_.AdvanceClock(base::Seconds(1));
  ResourceResponse revalidate_response(url);
  revalidate_response.SetHttpStatusCode(200);
  platform_->GetURLLoaderMockFactory()->UnregisterURL(url);
  platform_->GetURLLoaderMockFactory()->RegisterURL(
      url, WrappedResourceResponse(revalidate_response),
      test::PlatformTestDataPath(kTestResourceFilename));
  new_resource = MockResource::Fetch(fetch_params2, fetcher, nullptr);
  EXPECT_EQ(resource, new_resource);
  EXPECT_TRUE(MemoryCache::Get()->Contains(resource));
  observer->ClearLastRequest();

  static_cast<scheduler::FakeTaskRunner*>(fetcher->GetTaskRunner().get())
      ->AdvanceTimeAndRun(base::Seconds(0));
  std::optional<PartialResourceRequest> swr_request =
      observer->GetLastRequest();
  ASSERT_TRUE(swr_request.has_value());
  EXPECT_EQ(ResourceLoadPriority::kVeryLow, swr_request->Priority());
  EXPECT_EQ(isolated_world, observer->GetLastWorldForCsp());
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_FALSE(MemoryCache::Get()->Contains(resource));
}

TEST_P(ResourceFetcherTest, CachedResourceShouldNotCrashByNullURL) {
  auto* fetcher = CreateFetcher();

  // Make sure |cached_resources_map_| is not empty, so that HashMap lookup
  // won't take a fast path.
  KURL url("http://127.0.0.1:8000/foo.html");
  ResourceResponse response(url);
  response.SetHttpStatusCode(200);
  platform_->GetURLLoaderMockFactory()->RegisterURL(
      url, WrappedResourceResponse(response),
      test::PlatformTestDataPath(kTestResourceFilename));
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(ResourceRequest(url));
  MockResource::Fetch(fetch_params, fetcher, nullptr);
  ASSERT_NE(fetcher->CachedResource(url), nullptr);

  ASSERT_EQ(fetcher->CachedResource(KURL()), nullptr);
}

TEST_P(ResourceFetcherTest, DeprioritizeSubframe) {
  auto& properties = *MakeGarbageCollected<TestResourceFetcherProperties>();
  auto* fetcher = CreateFetcher(properties);
  ResourceRequest request(KURL("https://www.example.com/"));

  {
    // Subframe deprioritization is disabled (main frame case).
    properties.SetIsOutermostMainFrame(true);
    properties.SetIsSubframeDeprioritizationEnabled(false);
    const auto priority = fetcher->ComputeLoadPriorityForTesting(
        ResourceType::kScript, request, ResourcePriority::kNotVisible,
        FetchParameters::DeferOption::kNoDefer,
        FetchParameters::SpeculativePreloadType::kNotSpeculative,
        RenderBlockingBehavior::kNonBlocking,
        mojom::blink::ScriptType::kClassic, false /* is_link_preload */);
    EXPECT_EQ(priority, ResourceLoadPriority::kHigh);
  }

  {
    // Subframe deprioritization is disabled (nested frame case).
    properties.SetIsOutermostMainFrame(false);
    properties.SetIsSubframeDeprioritizationEnabled(false);
    const auto priority = fetcher->ComputeLoadPriorityForTesting(
        ResourceType::kScript, request, ResourcePriority::kNotVisible,
        FetchParameters::DeferOption::kNoDefer,
        FetchParameters::SpeculativePreloadType::kNotSpeculative,
        RenderBlockingBehavior::kNonBlocking,
        mojom::blink::ScriptType::kClassic, false /* is_link_preload */);
    EXPECT_EQ(priority, ResourceLoadPriority::kHigh);
  }

  {
    // Subframe deprioritization is enabled (main frame case), kHigh.
    properties.SetIsOutermostMainFrame(true);
    properties.SetIsSubframeDeprioritizationEnabled(true);
    const auto priority = fetcher->ComputeLoadPriorityForTesting(
        ResourceType::kScript, request, ResourcePriority::kNotVisible,
        FetchParameters::DeferOption::kNoDefer,
        FetchParameters::SpeculativePreloadType::kNotSpeculative,
        RenderBlockingBehavior::kNonBlocking,
        mojom::blink::ScriptType::kClassic, false /* is_link_preload */);
    EXPECT_EQ(priority, ResourceLoadPriority::kHigh);
  }

  {
    // Subframe deprioritization is enabled (nested frame case), kHigh => kLow.
    properties.SetIsOutermostMainFrame(false);
    properties.SetIsSubframeDeprioritizationEnabled(true);
    const auto priority = fetcher->ComputeLoadPriorityForTesting(
        ResourceType::kScript, request, ResourcePriority::kNotVisible,
        FetchParameters::DeferOption::kNoDefer,
        FetchParameters::SpeculativePreloadType::kNotSpeculative,
        RenderBlockingBehavior::kNonBlocking,
        mojom::blink::ScriptType::kClassic, false /* is_link_preload */);
    EXPECT_EQ(priority, ResourceLoadPriority::kLow);
  }
  {
    // Subframe deprioritization is enabled (main frame case), kMedium.
    properties.SetIsOutermostMainFrame(true);
    properties.SetIsSubframeDeprioritizationEnabled(true);
    const auto priority = fetcher->ComputeLoadPriorityForTesting(
        ResourceType::kMock, request, ResourcePriority::kNotVisible,
        FetchParameters::DeferOption::kNoDefer,
        FetchParameters::SpeculativePreloadType::kNotSpeculative,
        RenderBlockingBehavior::kNonBlocking,
        mojom::blink::ScriptType::kClassic, false /* is_link_preload */);
    EXPECT_EQ(priority, ResourceLoadPriority::kMedium);
  }

  {
    // Subframe deprioritization is enabled (nested frame case), kMedium =>
    // kLowest.
    properties.SetIsOutermostMainFrame(false);
    properties.SetIsSubframeDeprioritizationEnabled(true);
    const auto priority = fetcher->ComputeLoadPriorityForTesting(
        ResourceType::kMock, request, ResourcePriority::kNotVisible,
        FetchParameters::DeferOption::kNoDefer,
        FetchParameters::SpeculativePreloadType::kNotSpeculative,
        RenderBlockingBehavior::kNonBlocking,
        mojom::blink::ScriptType::kClassic, false /* is_link_preload */);
    EXPECT_EQ(priority, ResourceLoadPriority::kLowest);
  }
}

TEST_P(ResourceFetcherTest, BoostImagePriority) {
  auto& properties = *MakeGarbageCollected<TestResourceFetcherProperties>();
  auto* fetcher = CreateFetcher(properties);
  ResourceRequest request(KURL("https://www.example.com/"));

  // A "small" image should not get a priority boost or count against the
  // 5-image limit.
  {
    properties.SetIsOutermostMainFrame(true);
    properties.SetIsSubframeDeprioritizationEnabled(false);
    const auto priority = fetcher->ComputeLoadPriorityForTesting(
        ResourceType::kImage, request, ResourcePriority::kNotVisible,
        FetchParameters::DeferOption::kNoDefer,
        FetchParameters::SpeculativePreloadType::kInDocument,
        RenderBlockingBehavior::kNonBlocking,
        mojom::blink::ScriptType::kClassic, false /* is_link_preload */,
        10 /* resource_width*/, 10 /* resource_height*/);
    EXPECT_EQ(priority, ResourceLoadPriority::kLow);
  }

  // Test an image with just one of width or height set to zero but the other
  // dimension not specified to make sure it is also treated as "small"
  {
    properties.SetIsOutermostMainFrame(true);
    properties.SetIsSubframeDeprioritizationEnabled(false);
    const auto priority = fetcher->ComputeLoadPriorityForTesting(
        ResourceType::kImage, request, ResourcePriority::kNotVisible,
        FetchParameters::DeferOption::kNoDefer,
        FetchParameters::SpeculativePreloadType::kInDocument,
        RenderBlockingBehavior::kNonBlocking,
        mojom::blink::ScriptType::kClassic, false /* is_link_preload */,
        0 /* resource_width*/, std::nullopt /* resource_height*/);
    EXPECT_EQ(priority, ResourceLoadPriority::kLow);
  }
  {
    properties.SetIsOutermostMainFrame(true);
    properties.SetIsSubframeDeprioritizationEnabled(false);
    const auto priority = fetcher->ComputeLoadPriorityForTesting(
        ResourceType::kImage, request, ResourcePriority::kNotVisible,
        FetchParameters::DeferOption::kNoDefer,
        FetchParameters::SpeculativePreloadType::kInDocument,
        RenderBlockingBehavior::kNonBlocking,
        mojom::blink::ScriptType::kClassic, false /* is_link_preload */,
        std::nullopt /* resource_width*/, 0 /* resource_height*/);
    EXPECT_EQ(priority, ResourceLoadPriority::kLow);
  }

  // The next 5 images that are not-small should be boosted to Medium priority.
  // Test both an explicit size over 10,000px^2 as well as no size specified
  // which defaults to not-small.
  // #1 - 200x200 = 40000px^2.
  {
    properties.SetIsOutermostMainFrame(true);
    properties.SetIsSubframeDeprioritizationEnabled(false);
    const auto priority = fetcher->ComputeLoadPriorityForTesting(
        ResourceType::kImage, request, ResourcePriority::kNotVisible,
        FetchParameters::DeferOption::kNoDefer,
        FetchParameters::SpeculativePreloadType::kInDocument,
        RenderBlockingBehavior::kNonBlocking,
        mojom::blink::ScriptType::kClassic, false /* is_link_preload */,
        200 /* resource_width*/, 200 /* resource_height*/);
    EXPECT_EQ(priority, ResourceLoadPriority::kMedium);
  }
  // #2 - non-zero width but no height.
  {
    properties.SetIsOutermostMainFrame(true);
    properties.SetIsSubframeDeprioritizationEnabled(false);
    const auto priority = fetcher->ComputeLoadPriorityForTesting(
        ResourceType::kImage, request, ResourcePriority::kNotVisible,
        FetchParameters::DeferOption::kNoDefer,
        FetchParameters::SpeculativePreloadType::kInDocument,
        RenderBlockingBehavior::kNonBlocking,
        mojom::blink::ScriptType::kClassic, false /* is_link_preload */,
        200 /* resource_width*/, std::nullopt /* resource_height*/);
    EXPECT_EQ(priority, ResourceLoadPriority::kMedium);
  }
  // #3 - non-zero height but no width.
  {
    properties.SetIsOutermostMainFrame(true);
    properties.SetIsSubframeDeprioritizationEnabled(false);
    const auto priority = fetcher->ComputeLoadPriorityForTesting(
        ResourceType::kImage, request, ResourcePriority::kNotVisible,
        FetchParameters::DeferOption::kNoDefer,
        FetchParameters::SpeculativePreloadType::kInDocument,
        RenderBlockingBehavior::kNonBlocking,
        mojom::blink::ScriptType::kClassic, false /* is_link_preload */,
        std::nullopt /* resource_width*/, 200 /* resource_height*/);
    EXPECT_EQ(priority, ResourceLoadPriority::kMedium);
  }
  // #4-5 - neither height nor width.
  for (int i = 4; i <= 5; i++) {
    properties.SetIsOutermostMainFrame(true);
    properties.SetIsSubframeDeprioritizationEnabled(false);
    const auto priority = fetcher->ComputeLoadPriorityForTesting(
        ResourceType::kImage, request, ResourcePriority::kNotVisible,
        FetchParameters::DeferOption::kNoDefer,
        FetchParameters::SpeculativePreloadType::kInDocument,
        RenderBlockingBehavior::kNonBlocking,
        mojom::blink::ScriptType::kClassic, false /* is_link_preload */);
    EXPECT_EQ(priority, ResourceLoadPriority::kMedium);
  }

  // After the 5th non-small image, images should get the default Low priority.
  {
    properties.SetIsOutermostMainFrame(true);
    properties.SetIsSubframeDeprioritizationEnabled(false);
    const auto priority = fetcher->ComputeLoadPriorityForTesting(
        ResourceType::kImage, request, ResourcePriority::kNotVisible,
        FetchParameters::DeferOption::kNoDefer,
        FetchParameters::SpeculativePreloadType::kInDocument,
        RenderBlockingBehavior::kNonBlocking,
        mojom::blink::ScriptType::kClassic, false /* is_link_preload */);
    EXPECT_EQ(priority, ResourceLoadPriority::kLow);
  }
}

TEST_P(ResourceFetcherTest, IsPotentiallyLCPElement) {
  for (const auto& test_cases :
       {std::make_pair("medium", ResourceLoadPriority::kMedium),
        std::make_pair("high", ResourceLoadPriority::kHigh),
        std::make_pair("very_high", ResourceLoadPriority::kVeryHigh)}) {
    const char* kPrioritySetting = test_cases.first;
    const ResourceLoadPriority kExpectedPriority = test_cases.second;
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeaturesAndParameters(
        {{features::kLCPCriticalPathPredictor,
          {{features::kLCPCriticalPathAdjustImageLoadPriority.name, "true"},
           {features::kLCPCriticalPathPredictorImageLoadPriority.name,
            kPrioritySetting}}}},
        {});
    auto& properties = *MakeGarbageCollected<TestResourceFetcherProperties>();
    auto* fetcher = CreateFetcher(properties);
    ResourceRequest request(KURL("https://www.example.com/"));

    // Resources for Potentially LCP Elements get a `kExpectedPriority`.
    {
      properties.SetIsOutermostMainFrame(true);
      properties.SetIsSubframeDeprioritizationEnabled(false);
      const auto priority = fetcher->ComputeLoadPriorityForTesting(
          ResourceType::kImage, request, ResourcePriority::kNotVisible,
          FetchParameters::DeferOption::kNoDefer,
          FetchParameters::SpeculativePreloadType::kInDocument,
          RenderBlockingBehavior::kNonBlocking,
          mojom::blink::ScriptType::kClassic, /* is_link_preload=*/false,
          /* resource_width=*/10, /* resource_height=*/10,
          /* is_potentially_lcp_element=*/true);
      EXPECT_EQ(priority, kExpectedPriority)
          << "priority_setting: " << kPrioritySetting;
    }
  }
}

TEST_P(ResourceFetcherTest, Detach) {
  DetachableResourceFetcherProperties& properties =
      MakeGarbageCollected<TestResourceFetcherProperties>()->MakeDetachable();
  auto* const fetcher = MakeGarbageCollected<ResourceFetcher>(
      ResourceFetcherInit(properties, MakeGarbageCollected<MockFetchContext>(),
                          CreateTaskRunner(), CreateTaskRunner(),
                          MakeGarbageCollected<TestLoaderFactory>(
                              platform_->GetURLLoaderMockFactory()),
                          context_lifecycle_notifier_.Notifier(),
                          nullptr /* back_forward_cache_loader_helper */));

  EXPECT_EQ(&properties, &fetcher->GetProperties());
  EXPECT_FALSE(properties.IsDetached());

  fetcher->ClearContext();
  // ResourceFetcher::GetProperties always returns the same object.
  EXPECT_EQ(&properties, &fetcher->GetProperties());

  EXPECT_TRUE(properties.IsDetached());
}

TEST_P(ResourceFetcherTest, DuplicatePreloadAllowsPriorityChange) {
  auto* fetcher = CreateFetcher();

  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterMockedURLLoad(url);

  FetchParameters fetch_params_for_request =
      FetchParameters::CreateForTest(ResourceRequest(url));
  FetchParameters fetch_params_for_preload =
      FetchParameters::CreateForTest(ResourceRequest(url));
  fetch_params_for_preload.SetSpeculativePreloadType(
      FetchParameters::SpeculativePreloadType::kInDocument);
  fetch_params_for_preload.SetFetchPriorityHint(
      mojom::blink::FetchPriorityHint::kLow);

  Resource* resource1 =
      MockResource::Fetch(fetch_params_for_preload, fetcher, nullptr);
  ASSERT_TRUE(resource1);
  EXPECT_TRUE(resource1->IsUnusedPreload());
  EXPECT_TRUE(fetcher->ContainsAsPreloadForTesting(resource1));
  EXPECT_EQ(ResourceLoadPriority::kLow,
            resource1->GetResourceRequest().Priority());

  // The second preload fetch returns the first preload but boosts the priority.
  FetchParameters fetch_params_for_preload2 =
      FetchParameters::CreateForTest(ResourceRequest(url));
  fetch_params_for_preload2.SetSpeculativePreloadType(
      FetchParameters::SpeculativePreloadType::kInDocument);
  fetch_params_for_preload2.SetFetchPriorityHint(
      mojom::blink::FetchPriorityHint::kHigh);
  Resource* resource2 =
      MockResource::Fetch(fetch_params_for_preload2, fetcher, nullptr);

  EXPECT_TRUE(fetcher->ContainsAsPreloadForTesting(resource1));
  EXPECT_TRUE(resource1->IsUnusedPreload());
  EXPECT_EQ(resource1, resource2);
  EXPECT_EQ(ResourceLoadPriority::kHigh,
            resource1->GetResourceRequest().Priority());

  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();

  // preload matching
  Resource* resource3 =
      MockResource::Fetch(fetch_params_for_request, fetcher, nullptr);
  EXPECT_EQ(resource1, resource3);
  EXPECT_FALSE(fetcher->ContainsAsPreloadForTesting(resource1));
  EXPECT_FALSE(resource1->IsUnusedPreload());
}

class ResourceFetcherStrongReferenceThresholdTest : public ResourceFetcherTest {
 public:
  // Upper and lower bound for the size of a resource. The actual size is the
  // sum of overhead (between 3700 and 5200 bytes, varies by platform) and
  // encoded length (103 bytes for `kTestResourceFilename`)
  static constexpr size_t kMockResourceSizeLowerBound = 3700 + 103;
  static constexpr size_t kMockResourceSizeUpperBound = 5200 + 103;

  // Set up the strong reference feature so that the memory cache can keep
  // strong references to 2 resources, but not 3.
  static constexpr size_t kTotalSizeThreshold = kMockResourceSizeUpperBound * 2;
  static constexpr size_t kResourceSizeThreshold = kMockResourceSizeUpperBound;

  ResourceFetcherStrongReferenceThresholdTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {
            {features::kMemoryCacheStrongReference,
             {{"memory_cache_strong_ref_total_size_threshold",
               base::NumberToString(kTotalSizeThreshold)},
              {"memory_cache_strong_ref_resource_size_threshold",
               base::NumberToString(kResourceSizeThreshold)}}},
        },
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         ResourceFetcherStrongReferenceThresholdTest,
                         testing::Bool());

TEST_P(ResourceFetcherStrongReferenceThresholdTest, StrongReferenceThreshold) {
  static_assert(3 * kMockResourceSizeLowerBound > kTotalSizeThreshold);

  ResourceFetcher* fetcher = CreateFetcher();

  // A closure that fetches the given URL with `kTestResourceFilename` and
  // returns whether the memory cache has a strong reference to the resource.
  auto perform_fetch = base::BindLambdaForTesting([&](const KURL& url) {
    ResourceResponse response(url);
    response.SetHttpHeaderField(http_names::kCacheControl,
                                AtomicString("max-age=3600"));
    platform_->GetURLLoaderMockFactory()->RegisterURL(
        url, WrappedResourceResponse(response),
        test::PlatformTestDataPath(kTestResourceFilename));
    FetchParameters fetch_params =
        FetchParameters::CreateForTest(ResourceRequest(url));
    Resource* resource = MockResource::Fetch(fetch_params, fetcher, nullptr);
    platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();

    EXPECT_GE(resource->size(), kMockResourceSizeLowerBound);
    EXPECT_LE(resource->size(), kMockResourceSizeUpperBound);

    return resource;
  });

  auto* r1 = perform_fetch.Run(KURL("http://127.0.0.1:8000/foo.png"));
  EXPECT_TRUE(MemoryCache::Get()->HasStrongReferenceForTesting(r1));

  auto* r2 = perform_fetch.Run(KURL("http://127.0.0.1:8000/bar.png"));
  EXPECT_TRUE(MemoryCache::Get()->HasStrongReferenceForTesting(r1));
  EXPECT_TRUE(MemoryCache::Get()->HasStrongReferenceForTesting(r2));

  auto* r3 = perform_fetch.Run(KURL("http://127.0.0.1:8000/baz.png"));
  // `r3` kicks out `r1` out of the strong references list.
  EXPECT_FALSE(MemoryCache::Get()->HasStrongReferenceForTesting(r1));
  EXPECT_TRUE(MemoryCache::Get()->HasStrongReferenceForTesting(r2));
  EXPECT_TRUE(MemoryCache::Get()->HasStrongReferenceForTesting(r3));

  // Evict resources before `scoped_feature_list` goes out of scope and strong
  // references are disabled. CHECK fail when strong references exist and the
  // feature is disabled.
  MemoryCache::Get()->EvictResources();
}

TEST_F(ResourceFetcherTestBase, PopulateResourceRequestPermissionsPolicy) {
  // TODO(crbug.com/382291442): Remove `scoped_feature_list` once launched.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      network::features::kPopulatePermissionsPolicyOnRequest);

  MockFetchContext* context = MakeGarbageCollected<MockFetchContext>();

  url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  std::unique_ptr<network::PermissionsPolicy> permissions_policy =
      network::PermissionsPolicy::CreateFromParentPolicy(
          /*parent_policy=*/nullptr,
          /*header_policy=*/
          {{{network::mojom::PermissionsPolicyFeature::
                 kPrivateStateTokenIssuance,
             /*allowed_origins=*/{},
             /*self_if_matches=*/std::nullopt,
             /*matches_all_origins=*/false,
             /*matches_opaque_src=*/false}}},
          /*container_policy=*/{}, origin);
  network::PermissionsPolicy* raw_policy_ptr = permissions_policy.get();
  context->SetPermissionsPolicy(std::move(permissions_policy));

  auto* fetcher = CreateFetcher(
      *MakeGarbageCollected<TestResourceFetcherProperties>(), context);
  network::ResourceRequest request;
  fetcher->PopulateResourceRequestPermissionsPolicy(&request);

  EXPECT_EQ(request.permissions_policy, std::make_optional(*raw_policy_ptr));
}

// TODO(crbug.com/382291442): Remove test once feature is launched.
TEST_F(ResourceFetcherTestBase,
       PopulateResourceRequestPermissionsPolicy_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      network::features::kPopulatePermissionsPolicyOnRequest);

  MockFetchContext* context = MakeGarbageCollected<MockFetchContext>();

  url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  context->SetPermissionsPolicy(
      network::PermissionsPolicy::CreateFromParentPolicy(
          /*parent_policy=*/nullptr,
          /*header_policy=*/
          {{{network::mojom::PermissionsPolicyFeature::
                 kPrivateStateTokenIssuance,
             /*allowed_origins=*/{},
             /*self_if_matches=*/std::nullopt,
             /*matches_all_origins=*/false,
             /*matches_opaque_src=*/false}}},
          /*container_policy=*/{}, origin));

  auto* fetcher = CreateFetcher(
      *MakeGarbageCollected<TestResourceFetcherProperties>(), context);
  network::ResourceRequest request;
  fetcher->PopulateResourceRequestPermissionsPolicy(&request);

  EXPECT_FALSE(request.permissions_policy);
}

class ResourceFetcherInspectorTest
    : public ResourceFetcherTestBase,
      public testing::WithParamInterface<std::tuple<bool, bool, bool>> {
 public:
  ResourceFetcherInspectorTest()
      : scoped_skip_callbacks_when_devtools_not_open_(
            IsSkipCallbacksWhenDevToolsNotOpenEnabled()),
        scoped_preload_link_rel_data_urls_(IsPreloadLinkRelDataUrlsEnabled()) {}

 protected:
  bool IsSkipCallbacksWhenDevToolsNotOpenEnabled() {
    return std::get<0>(GetParam());
  }
  bool IsInterestedInAllRequests() { return std::get<1>(GetParam()); }
  bool IsPreloadLinkRelDataUrlsEnabled() { return std::get<2>(GetParam()); }

 private:
  ScopedSkipCallbacksWhenDevToolsNotOpenForTest
      scoped_skip_callbacks_when_devtools_not_open_;
  ScopedPreloadLinkRelDataUrlsForTest scoped_preload_link_rel_data_urls_;
};

INSTANTIATE_TEST_SUITE_P(ResourceFetcherInspectorTest,
                         ResourceFetcherInspectorTest,
                         testing::Combine(testing::Bool(),
                                          testing::Bool(),
                                          testing::Bool()));

TEST_P(ResourceFetcherInspectorTest,
       EmulateLoadStartedForInspectorOncePerResourceDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kEmulateLoadStartedForInspectorOncePerResource);
  auto* observer = MakeGarbageCollected<TestResourceLoadObserver>();
  observer->SetInterestedInAllRequests(IsInterestedInAllRequests());

  // Set up the initial fetcher and mark the resource as cached.
  auto* fetcher = CreateFetcher();
  KURL url("http://127.0.0.1:8000/foo.woff2");
  RegisterMockedURLLoad(url);
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(ResourceRequest(url));
  Resource* resource = MockResource::Fetch(fetch_params, fetcher, nullptr);
  resource->SetStatus(ResourceStatus::kCached);

  ASSERT_NE(fetcher->CachedResource(url), nullptr);
  ASSERT_FALSE(fetcher->ResourceHasBeenEmulatedLoadStartedForInspector(url));

  // Set up the second fetcher.
  auto* other_context_fetcher = CreateFetcher();
  other_context_fetcher->SetResourceLoadObserver(observer);

  // Ensure that the url is initially not marked as cached or
  // emulated and the observer's last request is empty.
  ASSERT_EQ(other_context_fetcher->CachedResource(url), nullptr);
  ASSERT_FALSE(
      other_context_fetcher->ResourceHasBeenEmulatedLoadStartedForInspector(
          url));
  ASSERT_EQ(observer->GetLastRequest(), std::nullopt);

  other_context_fetcher->EmulateLoadStartedForInspector(
      resource, mojom::blink::RequestContextType::FONT,
      network::mojom::RequestDestination::kFont,
      fetch_initiator_type_names::kCSS);

  // After the first emulation, ensure that the url is not cached,
  // is not marked as emulated and the observer's last
  // request is not empty with the feature disabled.
  ASSERT_EQ(other_context_fetcher->CachedResource(url), nullptr);
  ASSERT_FALSE(
      other_context_fetcher->ResourceHasBeenEmulatedLoadStartedForInspector(
          url));
  if (IsSkipCallbacksWhenDevToolsNotOpenEnabled() &&
      !IsInterestedInAllRequests()) {
    ASSERT_EQ(observer->GetLastRequest(), std::nullopt);
  } else {
    ASSERT_NE(observer->GetLastRequest(), std::nullopt);
  }

  // Clear out the last request to start fresh
  observer->ClearLastRequest();

  other_context_fetcher->EmulateLoadStartedForInspector(
      resource, mojom::blink::RequestContextType::FONT,
      network::mojom::RequestDestination::kFont,
      fetch_initiator_type_names::kCSS);

  // After the second emulation, ensure that the url is not cached,
  // the resource is not marked as emulated, and the observer's last
  // request is not empty with the feature disabled. This means that
  // the observer was notified with this emulation.
  ASSERT_EQ(other_context_fetcher->CachedResource(url), nullptr);
  ASSERT_FALSE(
      other_context_fetcher->ResourceHasBeenEmulatedLoadStartedForInspector(
          url));
  if (IsSkipCallbacksWhenDevToolsNotOpenEnabled() &&
      !IsInterestedInAllRequests()) {
    ASSERT_EQ(observer->GetLastRequest(), std::nullopt);
  } else {
    ASSERT_NE(observer->GetLastRequest(), std::nullopt);
  }
}

TEST_P(ResourceFetcherInspectorTest,
       EmulateLoadStartedForInspectorOncePerResourceEnabled) {
  auto* observer = MakeGarbageCollected<TestResourceLoadObserver>();
  observer->SetInterestedInAllRequests(IsInterestedInAllRequests());

  // Set up the initial fetcher and mark the resource as cached.
  auto* fetcher = CreateFetcher();
  KURL url("http://127.0.0.1:8000/foo.woff2");
  RegisterMockedURLLoad(url);
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(ResourceRequest(url));
  Resource* resource = MockResource::Fetch(fetch_params, fetcher, nullptr);
  resource->SetStatus(ResourceStatus::kCached);

  ASSERT_NE(fetcher->CachedResource(url), nullptr);
  ASSERT_FALSE(fetcher->ResourceHasBeenEmulatedLoadStartedForInspector(url));

  // Set up the second fetcher.
  auto* other_context_fetcher = CreateFetcher();
  other_context_fetcher->SetResourceLoadObserver(observer);

  // Ensure that the url is initially not cached, not marked as emulated,
  // and the observer's last request is empty.
  ASSERT_EQ(other_context_fetcher->CachedResource(url), nullptr);
  ASSERT_FALSE(
      other_context_fetcher->ResourceHasBeenEmulatedLoadStartedForInspector(
          url));
  ASSERT_EQ(observer->GetLastRequest(), std::nullopt);

  other_context_fetcher->EmulateLoadStartedForInspector(
      resource, mojom::blink::RequestContextType::FONT,
      network::mojom::RequestDestination::kFont,
      fetch_initiator_type_names::kCSS);

  // After the first emulation, ensure that the url is not cached,
  // marked as emulated, and the observer's last request is not empty with
  // the feature enabled.
  ASSERT_EQ(other_context_fetcher->CachedResource(url), nullptr);
  ASSERT_TRUE(
      other_context_fetcher->ResourceHasBeenEmulatedLoadStartedForInspector(
          url));
  if (IsSkipCallbacksWhenDevToolsNotOpenEnabled() &&
      !IsInterestedInAllRequests()) {
    ASSERT_EQ(observer->GetLastRequest(), std::nullopt);
  } else {
    ASSERT_NE(observer->GetLastRequest(), std::nullopt);
  }

  // Clear out the last request to start fresh
  observer->ClearLastRequest();

  other_context_fetcher->EmulateLoadStartedForInspector(
      resource, mojom::blink::RequestContextType::FONT,
      network::mojom::RequestDestination::kFont,
      fetch_initiator_type_names::kCSS);

  // After the first emulation, ensure that the url is not cached,
  // marked as emulated, and the observer's last request is empty with
  // the feature enabled. This means that the observer was not
  // notified with this emulation.
  ASSERT_EQ(other_context_fetcher->CachedResource(url), nullptr);
  ASSERT_TRUE(
      other_context_fetcher->ResourceHasBeenEmulatedLoadStartedForInspector(
          url));
  ASSERT_EQ(observer->GetLastRequest(), std::nullopt);
}

// Verify that the ad bit is copied to WillSendRequest's request when the
// response is served from the memory cache.
TEST_P(ResourceFetcherInspectorTest, WillSendRequestAdBit) {
  // Add a resource to the memory cache.
  scoped_refptr<const SecurityOrigin> source_origin =
      SecurityOrigin::CreateUniqueOpaque();
  auto* properties =
      MakeGarbageCollected<TestResourceFetcherProperties>(source_origin);
  MockFetchContext* context = MakeGarbageCollected<MockFetchContext>();
  KURL url("http://127.0.0.1:8000/foo.html");
  Resource* resource =
      RawResource::CreateForTest(url, source_origin, ResourceType::kRaw);
  AddResourceToMemoryCache(resource);
  ResourceResponse response(url);
  response.SetHttpStatusCode(200);
  response.SetHttpHeaderField(http_names::kCacheControl,
                              AtomicString("max-age=3600"));
  resource->ResponseReceived(response);
  resource->FinishForTest();

  auto* observer = MakeGarbageCollected<TestResourceLoadObserver>();
  observer->SetInterestedInAllRequests(IsInterestedInAllRequests());
  // Fetch the cached resource. The request to DispatchWillSendRequest should
  // preserve the ad bit.
  auto* fetcher = CreateFetcher(*properties, context);
  fetcher->SetResourceLoadObserver(observer);
  ResourceRequest resource_request(url);
  resource_request.SetIsAdResource();
  resource_request.SetRequestContext(
      mojom::blink::RequestContextType::INTERNAL);
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(std::move(resource_request));
  platform_->GetURLLoaderMockFactory()->RegisterURL(url, WebURLResponse(), "");
  Resource* new_resource = RawResource::Fetch(fetch_params, fetcher, nullptr);

  EXPECT_EQ(resource, new_resource);
  std::optional<PartialResourceRequest> new_request =
      observer->GetLastRequest();
  if (IsSkipCallbacksWhenDevToolsNotOpenEnabled() &&
      !IsInterestedInAllRequests()) {
    EXPECT_FALSE(new_request.has_value());
  } else {
    EXPECT_TRUE(new_request.has_value());
    EXPECT_TRUE(new_request.value().IsAdResource());
  }
}

class DeferUnusedPreloadResourceFetcherTestBase
    : public ResourceFetcherTestBase {
 public:
  DeferUnusedPreloadResourceFetcherTestBase() = default;

  ResourceFetcher* CreateFetcher() {
    MockFetchContext* context = MakeGarbageCollected<MockFetchContext>();
    context->SetPotentiallyUnusedPreload(potentially_unused_preloads_);

    scoped_refptr<const SecurityOrigin> source_origin =
        SecurityOrigin::CreateUniqueOpaque();
    auto* fetcher = ResourceFetcherTestBase::CreateFetcher(
        *MakeGarbageCollected<TestResourceFetcherProperties>(source_origin),
        context);
    fetcher->EnableDeferUnusedPreloadForTesting();
    return fetcher;
  }

  const Vector<KURL>& potentially_unused_preloads() {
    return potentially_unused_preloads_;
  }

 private:
  const Vector<KURL> potentially_unused_preloads_{
      KURL("http://127.0.0.1:8000/test.jpg"),
      KURL("http://127.0.0.1:8000/test2.jpg"),
      KURL("http://127.0.0.1:8000/test3.jpg")};
};

class DeferUnusedPreloadResourceFetcherTest
    : public DeferUnusedPreloadResourceFetcherTestBase,
      public testing::WithParamInterface<bool> {
 public:
  DeferUnusedPreloadResourceFetcherTest()
      : scoped_preload_link_rel_data_urls_(GetParam()) {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kLCPPDeferUnusedPreload,
          {{features::kLcppDeferUnusedPreloadTiming.name, "post_task"}}}},
        {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  ScopedPreloadLinkRelDataUrlsForTest scoped_preload_link_rel_data_urls_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         DeferUnusedPreloadResourceFetcherTest,
                         testing::Bool());

TEST_P(DeferUnusedPreloadResourceFetcherTest, IsPotentiallyUnusedPreload) {
  ResourceFetcher* fetcher = CreateFetcher();
  // A single preload request.
  {
    KURL url = potentially_unused_preloads()[0];
    FetchParameters fetch_params =
        FetchParameters::CreateForTest(ResourceRequest(url));
    fetch_params.SetLinkPreload(/*is_link_preload=*/true);
    ResourceResponse response(url);
    response.SetHttpStatusCode(200);

    platform_->GetURLLoaderMockFactory()->RegisterURL(
        url, WrappedResourceResponse(response),
        test::PlatformTestDataPath(kTestResourceFilename));

    Resource* resource = MockResource::Fetch(fetch_params, fetcher, nullptr);
    ASSERT_TRUE(resource);

    // The resource loading is not started yet because it's delayed with the
    // post task. On the other hand, it's stored in the memory cache at this
    // timing.
    platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
    EXPECT_FALSE(resource->IsLoaded());
    EXPECT_TRUE(MemoryCache::Get()->Contains(resource));

    static_cast<scheduler::FakeTaskRunner*>(fetcher->GetTaskRunner().get())
        ->RunUntilIdle();
    platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
    EXPECT_TRUE(resource->IsLoaded());
    EXPECT_TRUE(MemoryCache::Get()->Contains(resource));
  }

  // A preload request is scheduled, then other preload requests to the same
  // resource are passed to the fetcher.
  {
    KURL url = potentially_unused_preloads()[1];
    FetchParameters fetch_params =
        FetchParameters::CreateForTest(ResourceRequest(url));
    fetch_params.SetLinkPreload(/*is_link_preload=*/true);

    ResourceResponse response(url);
    response.SetHttpStatusCode(200);

    platform_->GetURLLoaderMockFactory()->RegisterURL(
        url, WrappedResourceResponse(response),
        test::PlatformTestDataPath(kTestResourceFilename));

    Resource* resource = MockResource::Fetch(fetch_params, fetcher, nullptr);
    ASSERT_TRUE(resource);

    // The resource loading is not started yet.
    platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
    EXPECT_FALSE(resource->IsLoaded());
    EXPECT_TRUE(MemoryCache::Get()->Contains(resource));

    // Handle another request with the link preload. This request is not sent,
    // and the resource is the same one as the initial preload resource.
    FetchParameters new_fetch_params =
        FetchParameters::CreateForTest(ResourceRequest(url));
    new_fetch_params.SetLinkPreload(/*is_link_preload=*/true);
    Resource* new_resource =
        MockResource::Fetch(new_fetch_params, fetcher, nullptr);
    ASSERT_TRUE(new_resource);
    EXPECT_FALSE(new_resource->IsLoaded());
    ASSERT_EQ(new_resource, resource);

    // Handle another request with the speculative preload. This request is not
    // sent, and the resource is the same one as the initial preload resource.
    FetchParameters another_new_fetch_params =
        FetchParameters::CreateForTest(ResourceRequest(url));
    another_new_fetch_params.SetSpeculativePreloadType(
        FetchParameters::SpeculativePreloadType::kInDocument);
    Resource* another_new_resource =
        MockResource::Fetch(another_new_fetch_params, fetcher, nullptr);
    ASSERT_TRUE(another_new_resource);
    EXPECT_FALSE(another_new_resource->IsLoaded());
    ASSERT_EQ(another_new_resource, resource);

    static_cast<scheduler::FakeTaskRunner*>(fetcher->GetTaskRunner().get())
        ->RunUntilIdle();
    platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
    EXPECT_TRUE(new_resource->IsLoaded());
  }

  // A preload request is scheduled, then another non-preload request to the
  // same resource is passed to the fetcher.
  {
    KURL url = potentially_unused_preloads()[2];
    FetchParameters fetch_params =
        FetchParameters::CreateForTest(ResourceRequest(url));
    fetch_params.SetLinkPreload(/*is_link_preload=*/true);

    ResourceResponse response(url);
    response.SetHttpStatusCode(200);

    platform_->GetURLLoaderMockFactory()->RegisterURL(
        url, WrappedResourceResponse(response),
        test::PlatformTestDataPath(kTestResourceFilename));

    Resource* resource = MockResource::Fetch(fetch_params, fetcher, nullptr);
    ASSERT_TRUE(resource);

    // The resource loading is not started yet.
    platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
    EXPECT_FALSE(resource->IsLoaded());
    EXPECT_TRUE(MemoryCache::Get()->Contains(resource));

    // Handle another request without preloading signals just like the normal
    // resource request. |resource| is the same one as the initial preload
    // resource, but the request is dispatched immediately.
    FetchParameters new_fetch_params =
        FetchParameters::CreateForTest(ResourceRequest(url));
    Resource* new_resource =
        MockResource::Fetch(new_fetch_params, fetcher, nullptr);
    ASSERT_TRUE(new_resource);
    ASSERT_EQ(new_resource, resource);

    platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
    EXPECT_TRUE(new_resource->IsLoaded());

    // Confirm if the scheduled task is processed.
    static_cast<scheduler::FakeTaskRunner*>(fetcher->GetTaskRunner().get())
        ->RunUntilIdle();
  }
}

class DeferUnusedPreloadWithPreloadedReasonResourceFetcherTest
    : public DeferUnusedPreloadResourceFetcherTestBase,
      public testing::WithParamInterface<
          std::tuple<features::LcppDeferUnusedPreloadPreloadedReason, bool>> {
 public:
  DeferUnusedPreloadWithPreloadedReasonResourceFetcherTest()
      : scoped_preload_link_rel_data_urls_(std::get<1>(GetParam())) {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kLCPPDeferUnusedPreload,
          {{features::kLcppDeferUnusedPreloadPreloadedReason.name,
            GetParamString()}}}},
        {});
  }

  features::LcppDeferUnusedPreloadPreloadedReason PreloadedReason() {
    return std::get<0>(GetParam());
  }

  std::string GetParamString() {
    switch (PreloadedReason()) {
      case features::LcppDeferUnusedPreloadPreloadedReason::kAll:
        return "all";
      case features::LcppDeferUnusedPreloadPreloadedReason::kLinkPreloadOnly:
        return "link_preload";
      case features::LcppDeferUnusedPreloadPreloadedReason::
          kBrowserSpeculativePreloadOnly:
        return "speculative_preload";
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  ScopedPreloadLinkRelDataUrlsForTest scoped_preload_link_rel_data_urls_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    DeferUnusedPreloadWithPreloadedReasonResourceFetcherTest,
    testing::Combine(
        testing::Values(
            features::LcppDeferUnusedPreloadPreloadedReason::kAll,
            features::LcppDeferUnusedPreloadPreloadedReason::kLinkPreloadOnly,
            features::LcppDeferUnusedPreloadPreloadedReason::
                kBrowserSpeculativePreloadOnly),
        testing::Bool()));

TEST_P(DeferUnusedPreloadWithPreloadedReasonResourceFetcherTest, NotPreload) {
  ResourceFetcher* fetcher = CreateFetcher();
  fetcher->SetDeferUnusedPreloadPreloadedReasonForTesting(PreloadedReason());
  KURL url = potentially_unused_preloads()[0];
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(ResourceRequest(url));

  fetch_params.SetLinkPreload(/*is_link_preload=*/false);
  ASSERT_FALSE(fetch_params.IsLinkPreload());
  ASSERT_FALSE(fetch_params.IsSpeculativePreload());

  ResourceResponse response(url);
  response.SetHttpStatusCode(200);

  platform_->GetURLLoaderMockFactory()->RegisterURL(
      url, WrappedResourceResponse(response),
      test::PlatformTestDataPath(kTestResourceFilename));

  Resource* resource = MockResource::Fetch(fetch_params, fetcher, nullptr);
  ASSERT_TRUE(resource);

  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_TRUE(resource->IsLoaded());
  EXPECT_TRUE(MemoryCache::Get()->Contains(resource));
}

TEST_P(DeferUnusedPreloadWithPreloadedReasonResourceFetcherTest, LinkPreload) {
  ResourceFetcher* fetcher = CreateFetcher();
  fetcher->SetDeferUnusedPreloadPreloadedReasonForTesting(PreloadedReason());
  KURL url = potentially_unused_preloads()[0];
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(ResourceRequest(url));

  fetch_params.SetLinkPreload(/*is_link_preload=*/true);
  ASSERT_FALSE(fetch_params.IsSpeculativePreload());

  ResourceResponse response(url);
  response.SetHttpStatusCode(200);

  platform_->GetURLLoaderMockFactory()->RegisterURL(
      url, WrappedResourceResponse(response),
      test::PlatformTestDataPath(kTestResourceFilename));

  Resource* resource = MockResource::Fetch(fetch_params, fetcher, nullptr);
  ASSERT_TRUE(resource);

  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  switch (PreloadedReason()) {
    case features::LcppDeferUnusedPreloadPreloadedReason::kAll:
      EXPECT_FALSE(resource->IsLoaded());
      break;
    case features::LcppDeferUnusedPreloadPreloadedReason::kLinkPreloadOnly:
      EXPECT_FALSE(resource->IsLoaded());
      break;
    case features::LcppDeferUnusedPreloadPreloadedReason::
        kBrowserSpeculativePreloadOnly:
      EXPECT_TRUE(resource->IsLoaded());
      break;
  }
  EXPECT_TRUE(MemoryCache::Get()->Contains(resource));

  static_cast<scheduler::FakeTaskRunner*>(fetcher->GetTaskRunner().get())
      ->RunUntilIdle();
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_TRUE(resource->IsLoaded());
  EXPECT_TRUE(MemoryCache::Get()->Contains(resource));
}

TEST_P(DeferUnusedPreloadWithPreloadedReasonResourceFetcherTest,
       SpeculativePreload) {
  ResourceFetcher* fetcher = CreateFetcher();
  fetcher->SetDeferUnusedPreloadPreloadedReasonForTesting(PreloadedReason());
  KURL url = potentially_unused_preloads()[0];
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(ResourceRequest(url));

  fetch_params.SetSpeculativePreloadType(
      FetchParameters::SpeculativePreloadType::kInDocument);
  ASSERT_TRUE(fetch_params.IsSpeculativePreload());

  ResourceResponse response(url);
  response.SetHttpStatusCode(200);

  platform_->GetURLLoaderMockFactory()->RegisterURL(
      url, WrappedResourceResponse(response),
      test::PlatformTestDataPath(kTestResourceFilename));

  Resource* resource = MockResource::Fetch(fetch_params, fetcher, nullptr);
  ASSERT_TRUE(resource);

  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  switch (PreloadedReason()) {
    case features::LcppDeferUnusedPreloadPreloadedReason::kAll:
      EXPECT_FALSE(resource->IsLoaded());
      break;
    case features::LcppDeferUnusedPreloadPreloadedReason::kLinkPreloadOnly:
      EXPECT_TRUE(resource->IsLoaded());
      break;
    case features::LcppDeferUnusedPreloadPreloadedReason::
        kBrowserSpeculativePreloadOnly:
      EXPECT_FALSE(resource->IsLoaded());
      break;
  }
  EXPECT_TRUE(MemoryCache::Get()->Contains(resource));

  static_cast<scheduler::FakeTaskRunner*>(fetcher->GetTaskRunner().get())
      ->RunUntilIdle();
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_TRUE(resource->IsLoaded());
  EXPECT_TRUE(MemoryCache::Get()->Contains(resource));
}

class DeferUnusedPreloadWithExcludedResourceTypeResourceFetcherTest
    : public DeferUnusedPreloadResourceFetcherTestBase,
      public testing::WithParamInterface<
          std::tuple<features::LcppDeferUnusedPreloadExcludedResourceType,
                     bool>> {
 public:
  DeferUnusedPreloadWithExcludedResourceTypeResourceFetcherTest()
      : scoped_preload_link_rel_data_urls_(std::get<1>(GetParam())) {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kLCPPDeferUnusedPreload,
          {{features::kLcppDeferUnusedPreloadExcludedResourceType.name,
            GetParamString()}}}},
        {});
  }

  features::LcppDeferUnusedPreloadExcludedResourceType ExcludedResourceType() {
    return std::get<0>(GetParam());
  }

  std::string GetParamString() {
    switch (ExcludedResourceType()) {
      case features::LcppDeferUnusedPreloadExcludedResourceType::kNone:
        return "none";
      case features::LcppDeferUnusedPreloadExcludedResourceType::kStyleSheet:
        return "stylesheet";
      case features::LcppDeferUnusedPreloadExcludedResourceType::kScript:
        return "script";
      case features::LcppDeferUnusedPreloadExcludedResourceType::kMock:
        return "mock";
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  ScopedPreloadLinkRelDataUrlsForTest scoped_preload_link_rel_data_urls_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    DeferUnusedPreloadWithExcludedResourceTypeResourceFetcherTest,
    testing::Combine(
        testing::Values(
            features::LcppDeferUnusedPreloadExcludedResourceType::kNone,
            features::LcppDeferUnusedPreloadExcludedResourceType::kStyleSheet,
            features::LcppDeferUnusedPreloadExcludedResourceType::kScript),
        testing::Bool()));

TEST_P(DeferUnusedPreloadWithExcludedResourceTypeResourceFetcherTest,
       LinkPreload) {
  ResourceFetcher* fetcher = CreateFetcher();
  fetcher->SetDeferUnusedPreloadExcludedResourceType(ExcludedResourceType());
  KURL url = potentially_unused_preloads()[0];
  FetchParameters fetch_params =
      FetchParameters::CreateForTest(ResourceRequest(url));
  fetch_params.SetLinkPreload(/*is_link_preload=*/true);
  ResourceResponse response(url);
  response.SetHttpStatusCode(200);

  platform_->GetURLLoaderMockFactory()->RegisterURL(
      url, WrappedResourceResponse(response),
      test::PlatformTestDataPath(kTestResourceFilename));

  Resource* resource = MockResource::Fetch(fetch_params, fetcher, nullptr);
  ASSERT_TRUE(resource);

  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  switch (ExcludedResourceType()) {
    case features::LcppDeferUnusedPreloadExcludedResourceType::kNone:
      EXPECT_FALSE(resource->IsLoaded());
      break;
    case features::LcppDeferUnusedPreloadExcludedResourceType::kStyleSheet:
      EXPECT_FALSE(resource->IsLoaded());
      break;
    case features::LcppDeferUnusedPreloadExcludedResourceType::kScript:
      EXPECT_FALSE(resource->IsLoaded());
      break;
    case features::LcppDeferUnusedPreloadExcludedResourceType::kMock:
      EXPECT_TRUE(resource->IsLoaded());
      break;
  }

  EXPECT_TRUE(MemoryCache::Get()->Contains(resource));

  static_cast<scheduler::FakeTaskRunner*>(fetcher->GetTaskRunner().get())
      ->RunUntilIdle();
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_TRUE(resource->IsLoaded());
  EXPECT_TRUE(MemoryCache::Get()->Contains(resource));
}

class TransparentPlaceholderResourceFetcherTest
    : public ResourceFetcherTestBase,
      public testing::WithParamInterface<std::tuple<bool, bool>> {
 public:
  TransparentPlaceholderResourceFetcherTest()
      : scoped_skip_callbacks_when_devtools_not_open_(
            IsSkipCallbacksWhenDevToolsNotOpenEnabled()),
        scoped_preload_link_rel_data_urls_(IsPreloadLinkRelDataUrlsEnabled()) {
  }

 protected:
  bool IsSkipCallbacksWhenDevToolsNotOpenEnabled() {
    return std::get<0>(GetParam());
  }

  bool IsPreloadLinkRelDataUrlsEnabled() { return std::get<1>(GetParam()); }

 private:
  ScopedSkipCallbacksWhenDevToolsNotOpenForTest
      scoped_skip_callbacks_when_devtools_not_open_;
  ScopedPreloadLinkRelDataUrlsForTest scoped_preload_link_rel_data_urls_;
};

INSTANTIATE_TEST_SUITE_P(TransparentPlaceholderResourceFetcherTest,
                         TransparentPlaceholderResourceFetcherTest,
                         testing::Combine(testing::Bool(),
                                          testing::Bool()));

TEST_P(TransparentPlaceholderResourceFetcherTest, InspectorAttached) {
  auto* observer = MakeGarbageCollected<TestResourceLoadObserver>();
  observer->SetInterestedInAllRequests(true);

  auto* fetcher = CreateFetcher();
  fetcher->SetResourceLoadObserver(observer);
  KURL url(
      "data:image/gif;base64,R0lGODlhAQABAIAAAP///////"
      "yH5BAEKAAEALAAAAAABAAEAAAICTAEAOw==");
  ResourceRequest request(url);
  request.SetKnownTransparentPlaceholderImageIndex(0);

  FetchParameters fetch_params =
      FetchParameters::CreateForTest(std::move(request));
  Resource* resource = MockResource::Fetch(fetch_params, fetcher, nullptr);
  ASSERT_TRUE(resource);
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_TRUE(resource->IsLoaded());
  EXPECT_TRUE(MemoryCache::Get()->Contains(resource));

  // Use the presence of |last_request| as an indicator that WillSendRequest()
  // was called, which will happen if the feature is disabled or the inspector
  // is open.
  std::optional<PartialResourceRequest> last_request =
      observer->GetLastRequest();
  EXPECT_TRUE(last_request.has_value());
}

TEST_P(TransparentPlaceholderResourceFetcherTest, InspectorNotAttached) {
  auto* observer = MakeGarbageCollected<TestResourceLoadObserver>();
  observer->SetInterestedInAllRequests(false);

  auto* fetcher = CreateFetcher();
  fetcher->SetResourceLoadObserver(observer);
  KURL url(
      "data:image/gif;base64,R0lGODlhAQABAIAAAP///////"
      "yH5BAEKAAEALAAAAAABAAEAAAICTAEAOw==");
  ResourceRequest request(url);
  request.SetKnownTransparentPlaceholderImageIndex(0);

  FetchParameters fetch_params =
      FetchParameters::CreateForTest(std::move(request));
  Resource* resource = MockResource::Fetch(fetch_params, fetcher, nullptr);
  ASSERT_TRUE(resource);
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_TRUE(resource->IsLoaded());
  EXPECT_TRUE(MemoryCache::Get()->Contains(resource));

  // Use the presence of |last_request| as an indicator that WillSendRequest()
  // was called, which will happen if the feature is disabled or the inspector
  // is open.
  std::optional<PartialResourceRequest> last_request =
      observer->GetLastRequest();
  EXPECT_FALSE(last_request.has_value());
}

// Tests that extension resources loaded in one isolated world (or the main
// world) are not reused by requests originating from a different isolated
// world. Regression test for crbug.com/461167648.
TEST_P(ResourceFetcherTest, CrossWorldExtensionResourceMismatch) {
  // Register the scheme to ensure it's recognized as an extension.
  CommonSchemeRegistry::RegisterURLSchemeAsExtension("chrome-extension");

  // Set up the `fetcher` and a mock URL that returns a valid response.
  auto* fetcher = CreateFetcher();
  KURL url("chrome-extension://1234/foo.png");
  ResourceResponse response(url);
  response.SetHttpStatusCode(200);
  response.SetHttpHeaderField(http_names::kCacheControl,
                              AtomicString("max-age=3600"));
  platform_->GetURLLoaderMockFactory()->RegisterURL(
      url, WrappedResourceResponse(response),
      test::PlatformTestDataPath(kTestResourceFilename));

  // Simulate a request from the main world. This request should succeed and
  // populate `MemoryCache` for future fetches.
  ResourceRequest main_world_request(url);
  main_world_request.SetRequestContext(
      mojom::blink::RequestContextType::INTERNAL);
  FetchParameters main_world_fetch_params =
      FetchParameters::CreateForTest(std::move(main_world_request));
  Resource* main_world_resource = MockResource::Fetch(
      main_world_fetch_params, fetcher, /*ResourceClient=*/nullptr);
  ASSERT_TRUE(main_world_resource);
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_TRUE(main_world_resource->IsLoaded());
  EXPECT_TRUE(MemoryCache::Get()->Contains(main_world_resource));

  // Simulate a request from a different isolated world (extension).
  ResourceRequest isolated_world_request(url);
  isolated_world_request.SetRequestContext(
      mojom::blink::RequestContextType::INTERNAL);
  DOMWrapperWorld* isolated_world = DOMWrapperWorld::EnsureIsolatedWorld(
      /*v8::Isolate=*/nullptr, blink::kIsolatedWorldIdLimit - 1);
  FetchParameters isolated_world_fetch_params(
      std::move(isolated_world_request), ResourceLoaderOptions(isolated_world));

  // Verify that the cached resource is not reused in the extension isolated
  // world. Because the initiating worlds differ, this should force a mismatch
  // and cause a fresh fetch, yielding a different `Resource` instance.
  Resource* isolated_world_resource = MockResource::Fetch(
      isolated_world_fetch_params, fetcher, /*ResourceClient=*/nullptr);
  EXPECT_NE(main_world_resource, isolated_world_resource);

  // Clean up the registered scheme.
  CommonSchemeRegistry::RemoveURLSchemeAsExtensionForTest("chrome-extension");
}

namespace {

// A `MockFetchContext` that records the names of reported resource timing
// entries.
class ResourceTimingRecordingFetchContext final : public MockFetchContext {
 public:
  void AddResourceTiming(mojom::blink::ResourceTimingInfoPtr info,
                         const AtomicString& initiator_type) override {
    reported_names_.push_back(info->name);
  }

  Vector<String> TakeReportedNames() { return std::move(reported_names_); }

 private:
  Vector<String> reported_names_;
};

}  // namespace

// Tests that resources served from `MemoryCache` to another `ResourceFetcher`
// (e.g. after a same-origin reload, or in a same-origin <iframe>) are subject
// to the same resource timing restrictions as resources loaded from the
// network.
class ResourceFetcherMemoryCacheResourceTimingTest
    : public ResourceFetcherTestBase {
 protected:
  // Creates a `ResourceFetcher` that records resource timing entries. All the
  // fetchers created by a test share an origin, so they can reuse each other's
  // `MemoryCache` entries.
  ResourceFetcher* CreateRecordingFetcher() {
    auto* fetcher = CreateFetcher(
        *MakeGarbageCollected<TestResourceFetcherProperties>(origin_),
        MakeGarbageCollected<ResourceTimingRecordingFetchContext>());
    // `MemoryCache` hits are only reported when an observer is set.
    fetcher->SetResourceLoadObserver(
        MakeGarbageCollected<TestResourceLoadObserver>());
    return fetcher;
  }

  void RegisterCacheableURL(const KURL& url) {
    ResourceResponse response(url);
    response.SetHttpStatusCode(200);
    response.SetHttpHeaderField(http_names::kCacheControl,
                                AtomicString("max-age=3600"));
    platform_->GetURLLoaderMockFactory()->RegisterURL(
        url, WrappedResourceResponse(response),
        test::PlatformTestDataPath(kTestResourceFilename));
  }

  Resource* Fetch(FetchParameters& params, ResourceFetcher* fetcher) {
    Resource* resource = MockResource::Fetch(params, fetcher, nullptr);
    platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
    return resource;
  }

  // Returns the names of the resource timing entries reported by `fetcher`
  // since the last call, including the ones that are reported asynchronously.
  Vector<String> TakeReportedNames(ResourceFetcher* fetcher) {
    // `MemoryCache` hits are reported by a zero-delay timer, so run the tasks
    // that are already due, without advancing time.
    static_cast<scheduler::FakeTaskRunner*>(fetcher->GetTaskRunner().get())
        ->AdvanceTimeAndRun(base::TimeDelta());
    return static_cast<ResourceTimingRecordingFetchContext&>(fetcher->Context())
        .TakeReportedNames();
  }

 private:
  const scoped_refptr<const SecurityOrigin> origin_ =
      SecurityOrigin::CreateUniqueOpaque();
};

TEST_F(ResourceFetcherMemoryCacheResourceTimingTest, HttpUrl) {
  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterCacheableURL(url);

  ResourceFetcher* fetcher1 = CreateRecordingFetcher();
  FetchParameters params1 =
      FetchParameters::CreateForTest(ResourceRequest(url));
  Resource* resource = Fetch(params1, fetcher1);
  ASSERT_TRUE(resource->IsLoaded());
  EXPECT_THAT(TakeReportedNames(fetcher1),
              testing::ElementsAre(url.GetString()));

  ResourceFetcher* fetcher2 = CreateRecordingFetcher();
  FetchParameters params2 =
      FetchParameters::CreateForTest(ResourceRequest(url));
  EXPECT_EQ(resource, Fetch(params2, fetcher2));
  EXPECT_THAT(TakeReportedNames(fetcher2),
              testing::ElementsAre(url.GetString()));
}

// Non-HTTP(S) URLs, e.g. web accessible extension resources, must not be
// exposed to resource timing, as that would e.g. allow the page to detect
// installed extensions.
TEST_F(ResourceFetcherMemoryCacheResourceTimingTest, NonHttpUrl) {
  KURL url("chrome-extension://1234/foo.png");
  RegisterCacheableURL(url);

  ResourceFetcher* fetcher1 = CreateRecordingFetcher();
  FetchParameters params1 =
      FetchParameters::CreateForTest(ResourceRequest(url));
  Resource* resource = Fetch(params1, fetcher1);
  ASSERT_TRUE(resource->IsLoaded());
  EXPECT_THAT(TakeReportedNames(fetcher1), testing::IsEmpty());

  ResourceFetcher* fetcher2 = CreateRecordingFetcher();
  FetchParameters params2 =
      FetchParameters::CreateForTest(ResourceRequest(url));
  EXPECT_EQ(resource, Fetch(params2, fetcher2));
  EXPECT_THAT(TakeReportedNames(fetcher2), testing::IsEmpty());
}

// Fetches initiated by isolated worlds (e.g. extension content scripts) must
// not be exposed to resource timing.
TEST_F(ResourceFetcherMemoryCacheResourceTimingTest, IsolatedWorld) {
  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterCacheableURL(url);
  DOMWrapperWorld* isolated_world = DOMWrapperWorld::EnsureIsolatedWorld(
      /*v8::Isolate=*/nullptr, blink::kIsolatedWorldIdLimit - 1);

  ResourceFetcher* fetcher1 = CreateRecordingFetcher();
  FetchParameters params1{ResourceRequest(url),
                          ResourceLoaderOptions(isolated_world)};
  Resource* resource = Fetch(params1, fetcher1);
  ASSERT_TRUE(resource->IsLoaded());
  EXPECT_THAT(TakeReportedNames(fetcher1), testing::IsEmpty());

  ResourceFetcher* fetcher2 = CreateRecordingFetcher();
  FetchParameters params2{ResourceRequest(url),
                          ResourceLoaderOptions(isolated_world)};
  EXPECT_EQ(resource, Fetch(params2, fetcher2));
  EXPECT_THAT(TakeReportedNames(fetcher2), testing::IsEmpty());
}

// Fetches initiated by origin-dirty style sheets must not be exposed to
// resource timing, even when the cached resource was fetched by an
// origin-clean context.
TEST_F(ResourceFetcherMemoryCacheResourceTimingTest, OriginDirtyStyleSheet) {
  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterCacheableURL(url);

  ResourceFetcher* fetcher1 = CreateRecordingFetcher();
  FetchParameters params1 =
      FetchParameters::CreateForTest(ResourceRequest(url));
  Resource* resource = Fetch(params1, fetcher1);
  ASSERT_TRUE(resource->IsLoaded());
  EXPECT_THAT(TakeReportedNames(fetcher1),
              testing::ElementsAre(url.GetString()));

  ResourceFetcher* fetcher2 = CreateRecordingFetcher();
  FetchParameters params2 =
      FetchParameters::CreateForTest(ResourceRequest(url));
  params2.SetFromOriginDirtyStyleSheet(true);
  EXPECT_EQ(resource, Fetch(params2, fetcher2));
  EXPECT_THAT(TakeReportedNames(fetcher2), testing::IsEmpty());
}

// Conversely, an origin-clean fetch is reported, even when the cached resource
// was fetched by an origin-dirty style sheet, as it would be when loaded from
// the network.
TEST_F(ResourceFetcherMemoryCacheResourceTimingTest,
       OriginCleanFetchOfResourceFetchedByOriginDirtyStyleSheet) {
  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterCacheableURL(url);

  ResourceFetcher* fetcher1 = CreateRecordingFetcher();
  FetchParameters params1 =
      FetchParameters::CreateForTest(ResourceRequest(url));
  params1.SetFromOriginDirtyStyleSheet(true);
  Resource* resource = Fetch(params1, fetcher1);
  ASSERT_TRUE(resource->IsLoaded());
  EXPECT_THAT(TakeReportedNames(fetcher1), testing::IsEmpty());

  ResourceFetcher* fetcher2 = CreateRecordingFetcher();
  FetchParameters params2 =
      FetchParameters::CreateForTest(ResourceRequest(url));
  EXPECT_EQ(resource, Fetch(params2, fetcher2));
  EXPECT_THAT(TakeReportedNames(fetcher2),
              testing::ElementsAre(url.GetString()));
}

// `EmulateLoadStartedForInspector()` reports cached resources through the same
// path as `MemoryCache` hits.
TEST_F(ResourceFetcherMemoryCacheResourceTimingTest,
       EmulateLoadStartedForInspector) {
  KURL http_url("http://127.0.0.1:8000/foo.png");
  KURL extension_url("chrome-extension://1234/foo.png");
  RegisterCacheableURL(http_url);
  RegisterCacheableURL(extension_url);

  ResourceFetcher* fetcher1 = CreateRecordingFetcher();
  FetchParameters http_params =
      FetchParameters::CreateForTest(ResourceRequest(http_url));
  Resource* http_resource = Fetch(http_params, fetcher1);
  ASSERT_TRUE(http_resource->IsLoaded());
  FetchParameters extension_params =
      FetchParameters::CreateForTest(ResourceRequest(extension_url));
  Resource* extension_resource = Fetch(extension_params, fetcher1);
  ASSERT_TRUE(extension_resource->IsLoaded());

  ResourceFetcher* fetcher2 = CreateRecordingFetcher();
  fetcher2->EmulateLoadStartedForInspector(
      http_resource, mojom::blink::RequestContextType::IMAGE,
      network::mojom::RequestDestination::kImage,
      fetch_initiator_type_names::kCSS);
  fetcher2->EmulateLoadStartedForInspector(
      extension_resource, mojom::blink::RequestContextType::IMAGE,
      network::mojom::RequestDestination::kImage,
      fetch_initiator_type_names::kCSS);
  EXPECT_THAT(TakeReportedNames(fetcher2),
              testing::ElementsAre(http_url.GetString()));
}

// Tests that a preloaded resource fetched via a Service Worker is not reused
// by a request from a different script world, even if the URL and resource
// type match.
//
// Practical Example:
// A main world page preloads a script from a CDN
// (e.g., `https://cdn.com/lib.js`) which is served with a custom response by
// the page's Service Worker. Later, an extension content script (isolated
// world) attempts to fetch the same CDN script. Rather than fetch and reuse
// the Service Worker cached script, the extension should perform a fresh fetch
// to obtain the resource.
TEST_P(ResourceFetcherTest, PreloadMatchServiceWorkerWorldMismatch) {
  auto* fetcher = CreateFetcher();
  KURL url("http://127.0.0.1:8000/foo.js");

  // Register mock response with `SetWasFetchedViaServiceWorker(true)`.
  ResourceResponse response(url);
  response.SetHttpStatusCode(200);
  response.SetWasFetchedViaServiceWorker(true);
  platform_->GetURLLoaderMockFactory()->RegisterURL(
      url, WrappedResourceResponse(response),
      test::PlatformTestDataPath(kTestResourceFilename));

  // 1. Trigger Preload in main world (default world_for_csp is null)
  FetchParameters fetch_params_preload =
      FetchParameters::CreateForTest(ResourceRequest(url));
  fetch_params_preload.SetLinkPreload(true);
  Resource* preload_resource =
      MockResource::Fetch(fetch_params_preload, fetcher, nullptr);
  ASSERT_TRUE(preload_resource);
  EXPECT_TRUE(preload_resource->IsLinkPreload());
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_TRUE(preload_resource->IsLoaded());

  // 2. Fetch in isolated world (different world_for_csp)
  DOMWrapperWorld* isolated_world = DOMWrapperWorld::EnsureIsolatedWorld(
      /*v8::Isolate=*/nullptr, blink::kIsolatedWorldIdLimit - 1);
  FetchParameters fetch_params_load{ResourceRequest(url),
                                    ResourceLoaderOptions(isolated_world)};

  // Verify that the loader detects the script world mismatch for the
  // Service Worker-fetched resource (returning
  // `kCrossWorldServiceWorkerResourceMismatch`). The preload should be
  // rejected for reuse, forcing a new load to start and returning a different
  // resource instance.
  Resource* load_resource =
      MockResource::Fetch(fetch_params_load, fetcher, nullptr);

  EXPECT_NE(preload_resource, load_resource);
}

// Main World Resources (Main World CSP).
TEST_P(ResourceFetcherTest, MainWorldResourceWithMainWorldCsp) {
  KURL url("http://127.0.0.1:8000/foo.js");
  platform_->GetURLLoaderMockFactory()->RegisterURL(url, WebURLResponse(), "");
  FetchParameters params{ResourceRequest(url),
                         ResourceLoaderOptions(/*world_for_csp=*/nullptr)};
  EXPECT_FALSE(params.Options().TargetWorld());
  EXPECT_FALSE(params.Options().WorldForCsp());

  auto* fetcher = CreateFetcher();
  Resource* resource = MockResource::Fetch(params, fetcher, nullptr);
  ASSERT_TRUE(resource);
  EXPECT_FALSE(resource->GetResourceRequest().GetSkipServiceWorker());
  EXPECT_FALSE(resource->Options().TargetWorld());
  EXPECT_FALSE(resource->Options().WorldForCsp());
}

// Main World Resources (Main World CSP), via `CreateForTargetWorld(nullptr)`.
TEST_P(ResourceFetcherTest, MainWorldResourceWithNullCreateForTargetWorld) {
  KURL url("http://127.0.0.1:8000/foo.js");
  platform_->GetURLLoaderMockFactory()->RegisterURL(url, WebURLResponse(), "");
  FetchParameters params{ResourceRequest(url),
                         ResourceLoaderOptions::CreateForTargetWorld(nullptr)};
  EXPECT_FALSE(params.Options().TargetWorld());
  EXPECT_FALSE(params.Options().WorldForCsp());

  auto* fetcher = CreateFetcher();
  Resource* resource = MockResource::Fetch(params, fetcher, nullptr);
  ASSERT_TRUE(resource);
  EXPECT_FALSE(resource->GetResourceRequest().GetSkipServiceWorker());
  EXPECT_FALSE(resource->Options().TargetWorld());
  EXPECT_FALSE(resource->Options().WorldForCsp());
}

// Main World Resources (Isolated World CSP) should obey isolated world CSP
// while still intercepted by ServiceWorker.
TEST_P(ResourceFetcherTest, MainWorldResourceWithIsolatedWorldCsp) {
  KURL url("http://127.0.0.1:8000/foo.js");
  platform_->GetURLLoaderMockFactory()->RegisterURL(url, WebURLResponse(), "");
  DOMWrapperWorld* isolated_world = DOMWrapperWorld::EnsureIsolatedWorld(
      /*v8::Isolate=*/nullptr, blink::kIsolatedWorldIdLimit - 1);
  FetchParameters params{
      ResourceRequest(url),
      ResourceLoaderOptions(/*world_for_csp=*/isolated_world)};
  EXPECT_FALSE(params.Options().TargetWorld());
  EXPECT_EQ(params.Options().WorldForCsp(), isolated_world);

  auto* fetcher = CreateFetcher();
  Resource* resource = MockResource::Fetch(params, fetcher, nullptr);
  ASSERT_TRUE(resource);
  EXPECT_FALSE(resource->GetResourceRequest().GetSkipServiceWorker());
  EXPECT_FALSE(resource->Options().TargetWorld());
  EXPECT_EQ(resource->Options().WorldForCsp(), isolated_world);
}

// Isolated World Resources (Isolated World CSP) should obey isolated world CSP
// and should skip ServiceWorker.
TEST_P(ResourceFetcherTest, IsolatedWorldResourceWithIsolatedWorldCsp) {
  KURL url("http://127.0.0.1:8000/foo.js");
  platform_->GetURLLoaderMockFactory()->RegisterURL(url, WebURLResponse(), "");
  DOMWrapperWorld* isolated_world = DOMWrapperWorld::EnsureIsolatedWorld(
      /*v8::Isolate=*/nullptr, blink::kIsolatedWorldIdLimit - 1);
  FetchParameters params{
      ResourceRequest(url),
      ResourceLoaderOptions::CreateForTargetWorld(isolated_world)};
  EXPECT_EQ(params.Options().TargetWorld(), isolated_world);
  EXPECT_EQ(params.Options().WorldForCsp(), isolated_world);

  auto* fetcher = CreateFetcher();
  Resource* resource = MockResource::Fetch(params, fetcher, nullptr);
  ASSERT_TRUE(resource);
  // TODO(crbug.com/563000235): the `SkipServiceWorker` flag should be set in
  // `ResourceFetcher` in a centralized way after https://crrev.com/c/8391786
  // and thus `GetSkipServiceWorker()` should be true.
  EXPECT_FALSE(resource->GetResourceRequest().GetSkipServiceWorker());
  EXPECT_EQ(resource->Options().TargetWorld(), isolated_world);
  EXPECT_EQ(resource->Options().WorldForCsp(), isolated_world);
}

// Link preloads initiated by isolated worlds (e.g. <link rel=preload> elements
// inserted by extension content scripts) must not be exposed to the page via
// the SpeculationMeasurement API, nor should their use be.
TEST_P(ResourceFetcherTest, IsolatedWorldLinkPreloadIsNotRecorded) {
  ScopedSpeculationMeasurementForTest enable_speculation_measurement(true);
  auto* fetcher = CreateFetcher();
  DOMWrapperWorld* isolated_world = DOMWrapperWorld::EnsureIsolatedWorld(
      /*v8::Isolate=*/nullptr, blink::kIsolatedWorldIdLimit - 1);

  KURL isolated_url("http://127.0.0.1:8000/isolated.png");
  RegisterMockedURLLoad(isolated_url);
  FetchParameters isolated_preload_params{
      ResourceRequest(isolated_url),
      ResourceLoaderOptions(/*world_for_csp=*/isolated_world)};
  isolated_preload_params.SetLinkPreload(true);
  Resource* isolated_preload =
      MockResource::Fetch(isolated_preload_params, fetcher, nullptr);
  ASSERT_TRUE(isolated_preload);
  // The preload itself still happens.
  EXPECT_TRUE(isolated_preload->IsUnusedPreload());
  EXPECT_FALSE(fetcher->GetPreloadRecords().Contains(isolated_url));

  // Using the preload from the isolated world doesn't record it either.
  FetchParameters isolated_params{
      ResourceRequest(isolated_url),
      ResourceLoaderOptions(/*world_for_csp=*/isolated_world)};
  Resource* isolated_resource =
      MockResource::Fetch(isolated_params, fetcher, nullptr);
  EXPECT_EQ(isolated_preload, isolated_resource);
  EXPECT_FALSE(isolated_preload->IsUnusedPreload());
  EXPECT_FALSE(fetcher->GetPreloadRecords().Contains(isolated_url));

  // Main world link preloads are still recorded.
  KURL main_url("http://127.0.0.1:8000/main.png");
  RegisterMockedURLLoad(main_url);
  FetchParameters main_preload_params =
      FetchParameters::CreateForTest(ResourceRequest(main_url));
  main_preload_params.SetLinkPreload(true);
  Resource* main_preload =
      MockResource::Fetch(main_preload_params, fetcher, nullptr);
  ASSERT_TRUE(main_preload);
  EXPECT_TRUE(main_preload->IsUnusedPreload());
  EXPECT_TRUE(fetcher->GetPreloadRecords().Contains(main_url));
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
}

// Preload records are keyed by URL alone, while preloads are matched by URL and
// resource type. An isolated world using its own preload must not mark a main
// world preload of the same URL (but of a different type) as used.
TEST_P(ResourceFetcherTest,
       IsolatedWorldPreloadUseDoesNotMarkMainWorldPreloadAsUsed) {
  ScopedSpeculationMeasurementForTest enable_speculation_measurement(true);
  auto* fetcher = CreateFetcher();
  DOMWrapperWorld* isolated_world = DOMWrapperWorld::EnsureIsolatedWorld(
      /*v8::Isolate=*/nullptr, blink::kIsolatedWorldIdLimit - 1);

  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterMockedURLLoad(url);

  // The main world preloads `url` as a raw resource.
  ResourceRequest main_preload_request(url);
  main_preload_request.SetRequestContext(
      mojom::blink::RequestContextType::FETCH);
  FetchParameters main_preload_params =
      FetchParameters::CreateForTest(std::move(main_preload_request));
  main_preload_params.SetLinkPreload(true);
  Resource* main_preload =
      RawResource::Fetch(main_preload_params, fetcher, nullptr);
  ASSERT_TRUE(main_preload);
  EXPECT_TRUE(main_preload->IsUnusedPreload());

  // The isolated world preloads and uses `url` as a mock resource.
  FetchParameters isolated_preload_params{
      ResourceRequest(url),
      ResourceLoaderOptions(/*world_for_csp=*/isolated_world)};
  isolated_preload_params.SetLinkPreload(true);
  Resource* isolated_preload =
      MockResource::Fetch(isolated_preload_params, fetcher, nullptr);
  ASSERT_TRUE(isolated_preload);
  EXPECT_NE(main_preload, isolated_preload);
  EXPECT_TRUE(isolated_preload->IsUnusedPreload());
  FetchParameters isolated_params{
      ResourceRequest(url),
      ResourceLoaderOptions(/*world_for_csp=*/isolated_world)};
  Resource* isolated_resource =
      MockResource::Fetch(isolated_params, fetcher, nullptr);
  EXPECT_EQ(isolated_preload, isolated_resource);
  EXPECT_FALSE(isolated_preload->IsUnusedPreload());

  // Only the main world preload is recorded, and it's still unused.
  const auto& preload_records = fetcher->GetPreloadRecords();
  EXPECT_EQ(preload_records.size(), 1u);
  auto it = preload_records.find(url);
  ASSERT_NE(it, preload_records.end());
  EXPECT_EQ(it->value.as, "fetch");
  EXPECT_FALSE(it->value.used_time.has_value());

  // Using the main world preload from the main world marks it as used.
  ResourceRequest main_request(url);
  main_request.SetRequestContext(mojom::blink::RequestContextType::FETCH);
  FetchParameters main_params =
      FetchParameters::CreateForTest(std::move(main_request));
  Resource* main_resource = RawResource::Fetch(main_params, fetcher, nullptr);
  EXPECT_EQ(main_preload, main_resource);
  EXPECT_FALSE(main_preload->IsUnusedPreload());
  EXPECT_TRUE(it->value.used_time.has_value());
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
}

// As preloads aren't partitioned by world, a main world link preload can be
// merged into an isolated world's preload of the same resource. The main world
// preload must still be recorded, under its own URL rather than the isolated
// world's.
TEST_P(ResourceFetcherTest,
       MainWorldLinkPreloadMergedIntoIsolatedWorldPreloadIsRecorded) {
  ScopedSpeculationMeasurementForTest enable_speculation_measurement(true);
  auto* fetcher = CreateFetcher();
  DOMWrapperWorld* isolated_world = DOMWrapperWorld::EnsureIsolatedWorld(
      /*v8::Isolate=*/nullptr, blink::kIsolatedWorldIdLimit - 1);

  KURL url("http://127.0.0.1:8000/foo.png");
  KURL isolated_url("http://127.0.0.1:8000/foo.png#isolated");
  RegisterMockedURLLoad(url);
  RegisterMockedURLLoad(isolated_url);

  FetchParameters isolated_preload_params{
      ResourceRequest(isolated_url),
      ResourceLoaderOptions(/*world_for_csp=*/isolated_world)};
  isolated_preload_params.SetLinkPreload(true);
  Resource* isolated_preload =
      MockResource::Fetch(isolated_preload_params, fetcher, nullptr);
  ASSERT_TRUE(isolated_preload);
  EXPECT_TRUE(fetcher->GetPreloadRecords().empty());

  FetchParameters main_preload_params =
      FetchParameters::CreateForTest(ResourceRequest(url));
  main_preload_params.SetLinkPreload(true);
  Resource* main_preload =
      MockResource::Fetch(main_preload_params, fetcher, nullptr);
  EXPECT_EQ(isolated_preload, main_preload);

  const auto& preload_records = fetcher->GetPreloadRecords();
  EXPECT_EQ(preload_records.size(), 1u);
  auto it = preload_records.find(url);
  ASSERT_NE(it, preload_records.end());
  EXPECT_FALSE(it->value.used_time.has_value());

  // The isolated world using the preload doesn't mark it as used.
  FetchParameters isolated_params{
      ResourceRequest(isolated_url),
      ResourceLoaderOptions(/*world_for_csp=*/isolated_world)};
  Resource* isolated_resource =
      MockResource::Fetch(isolated_params, fetcher, nullptr);
  EXPECT_EQ(isolated_preload, isolated_resource);
  EXPECT_FALSE(isolated_preload->IsUnusedPreload());
  EXPECT_FALSE(it->value.used_time.has_value());
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
}

// Early Hints preloads are made on behalf of the document, so loads initiated
// by isolated worlds must not consume them. Otherwise, the page could observe
// such loads, either directly via the SpeculationMeasurement API's `used`
// timestamp, or by its own later load not being attributed to Early Hints (e.g.
// in Resource Timing's `initiatorType`) or marked as used.
TEST_P(ResourceFetcherTest, IsolatedWorldLoadDoesNotConsumeEarlyHintsPreload) {
  ScopedSpeculationMeasurementForTest enable_speculation_measurement(true);
  auto* fetcher = CreateFetcher();
  DOMWrapperWorld* isolated_world = DOMWrapperWorld::EnsureIsolatedWorld(
      /*v8::Isolate=*/nullptr, blink::kIsolatedWorldIdLimit - 1);

  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterMockedURLLoad(url);
  HashMap<KURL, EarlyHintsPreloadEntry> early_hints_preloads;
  early_hints_preloads.insert(
      url, EarlyHintsPreloadEntry(
               network::mojom::LinkAsAttribute::kImage,
               network::mojom::CrossOriginAttribute::kUnspecified));
  fetcher->SetEarlyHintsPreloadedResources(std::move(early_hints_preloads));

  const auto& preload_records = fetcher->GetPreloadRecords();
  auto it = preload_records.find(url);
  ASSERT_NE(it, preload_records.end());
  EXPECT_TRUE(it->value.early_hints);
  EXPECT_FALSE(it->value.used_time.has_value());

  FetchParameters isolated_params{
      ResourceRequest(url),
      ResourceLoaderOptions(/*world_for_csp=*/isolated_world)};
  Resource* isolated_resource =
      MockResource::Fetch(isolated_params, fetcher, nullptr);
  ASSERT_TRUE(isolated_resource);
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_TRUE(isolated_resource->IsLoaded());
  // The isolated world's load is served from the Early Hints preload, but
  // doesn't consume it.
  EXPECT_TRUE(isolated_resource->IsPreloadedByEarlyHints());
  EXPECT_FALSE(it->value.used_time.has_value());

  // A later main world load of the same URL consumes the Early Hints preload.
  FetchParameters main_params =
      FetchParameters::CreateForTest(ResourceRequest(url));
  Resource* main_resource = MockResource::Fetch(main_params, fetcher, nullptr);
  ASSERT_TRUE(main_resource);
  EXPECT_NE(isolated_resource, main_resource);
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_TRUE(main_resource->IsLoaded());
  EXPECT_TRUE(main_resource->IsPreloadedByEarlyHints());
  EXPECT_TRUE(it->value.used_time.has_value());
}

// The `used` timestamp of an Early Hints preload reflects its first use. A
// consumer can match an in-flight <link rel=preload> of the same URL before the
// link preload's response consumes the Early Hints preload, which must not
// overwrite the timestamp.
TEST_P(ResourceFetcherTest, EarlyHintsPreloadKeepsFirstUseTime) {
  ScopedSpeculationMeasurementForTest enable_speculation_measurement(true);
  auto* fetcher = CreateFetcher();

  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterMockedURLLoad(url);
  HashMap<KURL, EarlyHintsPreloadEntry> early_hints_preloads;
  early_hints_preloads.insert(
      url, EarlyHintsPreloadEntry(
               network::mojom::LinkAsAttribute::kImage,
               network::mojom::CrossOriginAttribute::kUnspecified));
  fetcher->SetEarlyHintsPreloadedResources(std::move(early_hints_preloads));

  // A <link rel=preload> of the same URL, whose response hasn't arrived yet.
  FetchParameters preload_params =
      FetchParameters::CreateForTest(ResourceRequest(url));
  preload_params.SetLinkPreload(true);
  Resource* preload = MockResource::Fetch(preload_params, fetcher, nullptr);
  ASSERT_TRUE(preload);

  // A consumer matches the in-flight preload, which marks it as used.
  FetchParameters params = FetchParameters::CreateForTest(ResourceRequest(url));
  Resource* resource = MockResource::Fetch(params, fetcher, nullptr);
  EXPECT_EQ(preload, resource);
  const auto& preload_records = fetcher->GetPreloadRecords();
  ASSERT_TRUE(preload_records.Contains(url));
  const std::optional<base::TimeTicks> first_use_time =
      preload_records.find(url)->value.used_time;
  ASSERT_TRUE(first_use_time.has_value());

  // The preload's response then consumes the Early Hints preload, which
  // doesn't overwrite the time of its first use.
  task_environment_.AdvanceClock(base::Seconds(1));
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_TRUE(preload->IsLoaded());
  EXPECT_TRUE(preload->IsPreloadedByEarlyHints());
  EXPECT_EQ(preload_records.find(url)->value.used_time, first_use_time);
}

// Receiving a response marks Early Hints preloads as used, but receiving a link
// preload's own response must not mark it as used.
TEST_P(ResourceFetcherTest, LinkPreloadResponseDoesNotMarkPreloadAsUsed) {
  ScopedSpeculationMeasurementForTest enable_speculation_measurement(true);
  auto* fetcher = CreateFetcher();
  KURL url("http://127.0.0.1:8000/foo.png");
  RegisterMockedURLLoad(url);

  FetchParameters preload_params =
      FetchParameters::CreateForTest(ResourceRequest(url));
  preload_params.SetLinkPreload(true);
  Resource* preload = MockResource::Fetch(preload_params, fetcher, nullptr);
  ASSERT_TRUE(preload);
  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_TRUE(preload->IsLoaded());

  const auto& preload_records = fetcher->GetPreloadRecords();
  auto it = preload_records.find(url);
  ASSERT_NE(it, preload_records.end());
  EXPECT_FALSE(it->value.early_hints);
  EXPECT_FALSE(it->value.used_time.has_value());
}

// Preconnects triggered by isolated worlds (e.g. <link rel=preconnect> elements
// inserted by extension content scripts, or Link headers on responses to their
// requests) must not be exposed to the page via the SpeculationMeasurement API.
TEST_P(ResourceFetcherTest, IsolatedWorldPreconnectIsNotRecorded) {
  ScopedSpeculationMeasurementForTest enable_speculation_measurement(true);
  auto* fetcher = CreateFetcher();
  DOMWrapperWorld* isolated_world = DOMWrapperWorld::EnsureIsolatedWorld(
      /*v8::Isolate=*/nullptr, blink::kIsolatedWorldIdLimit - 1);

  fetcher->RecordPreconnect(KURL("https://isolated.test/path"),
                            kCrossOriginAttributeNotSet, /*early_hints=*/false,
                            isolated_world);
  EXPECT_TRUE(fetcher->GetPreconnectRecords().empty());

  fetcher->RecordPreconnect(KURL("https://main.test/path"),
                            kCrossOriginAttributeNotSet, /*early_hints=*/false,
                            /*initiator_world=*/nullptr);
  const auto& preconnect_records = fetcher->GetPreconnectRecords();
  ASSERT_EQ(preconnect_records.size(), 1u);
  EXPECT_EQ(preconnect_records.begin()->value.origin, "https://main.test");
}

namespace {

class TestImageResource final : public Resource {
 public:
  TestImageResource(const ResourceRequest& request,
                    const ResourceLoaderOptions& options,
                    base::OnceClosure on_update_resource_info)
      : Resource(request, ResourceType::kImage, options),
        on_update_resource_info_(std::move(on_update_resource_info)) {}

  void SetAboveSpeculativeDecodeSizeThreshold(bool value) {
    above_threshold_ = value;
  }

  bool IsAboveSpeculativeDecodeSizeThreshold() const override {
    return above_threshold_;
  }

  void UpdateResourceInfoFromObservers() override {
    if (on_update_resource_info_) {
      std::move(on_update_resource_info_).Run();
    }
  }

 private:
  bool above_threshold_ = false;
  base::OnceClosure on_update_resource_info_;
};

class TestImageResourceFactory final : public NonTextResourceFactory {
 public:
  explicit TestImageResourceFactory(
      base::OnceClosure on_update_resource_info = base::NullCallback())
      : NonTextResourceFactory(ResourceType::kImage),
        on_update_resource_info_(std::move(on_update_resource_info)) {}

  Resource* Create(const ResourceRequest& request,
                   const ResourceLoaderOptions& options) const override {
    return MakeGarbageCollected<TestImageResource>(
        request, options, std::move(on_update_resource_info_));
  }

 private:
  mutable base::OnceClosure on_update_resource_info_;
};

}  // namespace

// Regression test for crbug.com/576850257.
TEST_P(ResourceFetcherTest, UpdateImagePrioritiesWithAdditionalRequests) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kSpeculativeImageDecodes);

  scoped_refptr<const SecurityOrigin> source_origin =
      SecurityOrigin::CreateUniqueOpaque();
  auto* fetcher = CreateFetcher(
      *MakeGarbageCollected<TestResourceFetcherProperties>(source_origin));

  auto fetch_pending_image = [&](const KURL& url,
                                 base::OnceClosure on_update_info) {
    RegisterMockedURLLoad(url);
    ResourceRequest request(url);
    request.SetRequestContext(mojom::blink::RequestContextType::IMAGE);
    FetchParameters params = FetchParameters::CreateForTest(std::move(request));
    return fetcher->RequestResource(
        params, TestImageResourceFactory(std::move(on_update_info)), nullptr);
  };

  auto fetch_cached_image = [&](const KURL& url,
                                base::OnceClosure on_update_info) {
    ResourceRequest request(url);
    request.SetRequestorOrigin(source_origin);
    request.SetRequestContext(mojom::blink::RequestContextType::IMAGE);
    auto* cached = MakeGarbageCollected<TestImageResource>(
        request, ResourceLoaderOptions(/*world_for_csp=*/nullptr),
        std::move(on_update_info));
    ResourceResponse response(url);
    response.SetHttpStatusCode(200);
    response.SetHttpHeaderField(http_names::kCacheControl,
                                AtomicString("max-age=3600"));
    cached->ResponseReceived(response);
    cached->FinishForTest();
    cached->SetAboveSpeculativeDecodeSizeThreshold(true);
    AddResourceToMemoryCache(cached);
    FetchParameters params = FetchParameters::CreateForTest(std::move(request));
    return fetcher->RequestResource(params, TestImageResourceFactory(),
                                    nullptr);
  };

  // Both callbacks below insert 128 entries into the set that is being
  // iterated. With DCHECKs on, any insertion during the iteration is caught by
  // the `HashTable` iterator's modification check. Without DCHECKs, the count
  // is chosen so that the set grows and rehashes during the iteration; the old
  // backing store is then freed, which ASan reports as use-after-poison. Keep
  // the count large enough if the number of entries set up before the
  // iteration changes.

  // Trigger additional cached image requests when updating candidate images.
  int cached_update_count = 0;
  KURL initial_cached_url("http://127.0.0.1:8000/cached_initial.png");
  fetch_cached_image(
      initial_cached_url, base::BindLambdaForTesting([&]() {
        ++cached_update_count;
        for (int i = 0; i < 128; ++i) {
          KURL extra_url(StrCat({"http://127.0.0.1:8000/cached_extra_",
                                 String::Number(i), ".png"}));
          fetch_cached_image(extra_url, base::NullCallback());
        }
      }));

  // Trigger additional pending image requests when updating not-loaded images.
  int pending_update_count = 0;
  KURL initial_pending_url("http://127.0.0.1:8000/pending_initial.png");
  Resource* pending_resource = fetch_pending_image(
      initial_pending_url, base::BindLambdaForTesting([&]() {
        ++pending_update_count;
        for (int i = 0; i < 128; ++i) {
          KURL extra_url(StrCat({"http://127.0.0.1:8000/pending_extra_",
                                 String::Number(i), ".png"}));
          fetch_pending_image(extra_url, base::NullCallback());
        }
      }));
  ASSERT_TRUE(pending_resource);
  EXPECT_TRUE(pending_resource->IsLoading());

  fetcher->UpdateImagePrioritiesAndSpeculativeDecodes();
  EXPECT_EQ(cached_update_count, 1);
  EXPECT_EQ(pending_update_count, 1);
}

class ResourceFetcherSiteForCookiesTest : public ResourceFetcherTestBase {
 protected:
  void SetUp() override {
    ResourceFetcherTestBase::SetUp();
    ResourceResponse response(url_);
    response.SetHttpStatusCode(200);
    response.SetHttpHeaderField(http_names::kCacheControl,
                                AtomicString("private, max-age=3600"));
    platform_->GetURLLoaderMockFactory()->RegisterURL(
        url_, WrappedResourceResponse(response),
        test::PlatformTestDataPath(kTestResourceFilename));
  }

  Resource* FetchAndServe(const net::SiteForCookies& site_for_cookies) {
    ResourceRequest request(url_);
    request.SetRequestorOrigin(origin_);
    request.SetSiteForCookies(site_for_cookies);
    FetchParameters fetch_params =
        FetchParameters::CreateForTest(std::move(request));
    Resource* resource =
        MockResource::Fetch(fetch_params, CreateFetcher(), nullptr);
    if (!resource) {
      return nullptr;
    }
    platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
    EXPECT_TRUE(resource->IsLoaded());
    EXPECT_TRUE(MemoryCache::Get()->Contains(resource));
    return resource;
  }

  const KURL url_{"http://127.0.0.1:8000/foo.js"};
  const scoped_refptr<const SecurityOrigin> origin_ =
      SecurityOrigin::Create(url_);
  const net::SiteForCookies first_party_site_ =
      net::SiteForCookies::FromUrl(GURL(url_));
};

TEST_F(ResourceFetcherSiteForCookiesTest, MismatchFirstPartyToCrossSite) {
  // Fetch the resource in a first-party context.
  Resource* resource_1 = FetchAndServe(first_party_site_);
  ASSERT_TRUE(resource_1);

  // A subsequent fetch with an equivalent first-party SiteForCookies should
  // reuse the cached resource.
  Resource* resource_2 = FetchAndServe(first_party_site_);
  EXPECT_EQ(resource_1, resource_2);

  // A subsequent fetch from the same origin in a cross-site context (null
  // SiteForCookies) must not reuse the first-party cached resource.
  Resource* resource_3 = FetchAndServe(net::SiteForCookies());
  ASSERT_TRUE(resource_3);
  EXPECT_NE(resource_1, resource_3);
}

TEST_F(ResourceFetcherSiteForCookiesTest, MismatchCrossSiteToFirstParty) {
  // Fetch the resource in a cross-site context (null SiteForCookies).
  Resource* resource_1 = FetchAndServe(net::SiteForCookies());
  ASSERT_TRUE(resource_1);

  // A subsequent fetch in a first-party context must not reuse the resource
  // cached with a null (cross-site) SiteForCookies.
  Resource* resource_2 = FetchAndServe(first_party_site_);
  ASSERT_TRUE(resource_2);
  EXPECT_NE(resource_1, resource_2);
}

TEST_P(ResourceFetcherTest, IsInitiatingRequestDuringDirectStartLoad) {
  auto* fetcher = CreateFetcher();
  auto* observer = MakeGarbageCollected<TestResourceLoadObserver>(fetcher);
  fetcher->SetResourceLoadObserver(observer);

  KURL url("https://example.com/image.png");
  RegisterMockedURLLoad(url);
  ResourceRequest request(url);
  request.SetRequestContext(mojom::blink::RequestContextType::IMAGE);
  FetchParameters params = FetchParameters::CreateForTest(std::move(request));
  params.SetLazyImageDeferred();
  Resource* resource =
      fetcher->RequestResource(params, TestImageResourceFactory(), nullptr);
  ASSERT_TRUE(resource);
  ASSERT_TRUE(resource->StillNeedsLoad());

  EXPECT_FALSE(fetcher->IsInitiatingRequest());
  EXPECT_TRUE(fetcher->StartLoad(resource));
  EXPECT_FALSE(fetcher->IsInitiatingRequest());
  EXPECT_EQ(observer->IsInitiatingRequestDuringWillSend(), true);
  EXPECT_EQ(observer->IsInitiatingRequestDuringFinish(), std::nullopt);

  platform_->GetURLLoaderMockFactory()->ServeAsynchronousRequests();
  EXPECT_EQ(observer->IsInitiatingRequestDuringFinish(), false);
}

}  // namespace blink
