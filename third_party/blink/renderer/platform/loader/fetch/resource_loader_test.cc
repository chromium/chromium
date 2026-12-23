// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/loader/fetch/resource_loader.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "mojo/public/c/system/data_pipe.h"
#include "net/http/http_connection_info.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/mojom/fetch_api.mojom-blink.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/fetch/fetch_api_request.mojom-blink.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom-blink.h"
#include "third_party/blink/public/platform/resource_load_info_notifier_wrapper.h"
#include "third_party/blink/public/platform/web_url.h"
#include "third_party/blink/public/platform/web_url_request_extra_data.h"
#include "third_party/blink/renderer/platform/exported/wrapped_resource_response.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/loader/fetch/code_cache_host.h"
#include "third_party/blink/renderer/platform/loader/fetch/detachable_use_counter.h"
#include "third_party/blink/renderer/platform/loader/fetch/raw_resource.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_fetcher.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_load_scheduler.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_response.h"
#include "third_party/blink/renderer/platform/loader/fetch/url_loader/url_loader.h"
#include "third_party/blink/renderer/platform/loader/fetch/url_loader/url_loader_factory.h"
#include "third_party/blink/renderer/platform/loader/testing/bytes_consumer_test_reader.h"
#include "third_party/blink/renderer/platform/loader/testing/mock_fetch_context.h"
#include "third_party/blink/renderer/platform/loader/testing/test_resource_fetcher_properties.h"
#include "third_party/blink/renderer/platform/network/http_names.h"
#include "third_party/blink/renderer/platform/scheduler/test/task_environment.h"
#include "third_party/blink/renderer/platform/testing/mock_context_lifecycle_notifier.h"
#include "third_party/blink/renderer/platform/testing/noop_url_loader.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"

namespace blink {

namespace {

using ::testing::_;

class MockUseCounter : public GarbageCollected<MockUseCounter>,
                       public UseCounter {
 public:
  MOCK_METHOD1(CountUse, void(mojom::WebFeature));
  MOCK_METHOD1(CountWebDXFeature, void(mojom::blink::WebDXFeature));
  MOCK_METHOD1(CountDeprecation, void(mojom::WebFeature));
};

}  // namespace

class ResourceLoaderTest : public testing::Test {
 public:
  enum class From {
    kServiceWorker,
    kNetwork,
  };

  ResourceLoaderTest()
      : foo_url_("https://foo.test"), bar_url_("https://bar.test") {}
  ResourceLoaderTest(const ResourceLoaderTest&) = delete;
  ResourceLoaderTest& operator=(const ResourceLoaderTest&) = delete;

 protected:
  using RequestMode = network::mojom::RequestMode;
  using FetchResponseType = network::mojom::FetchResponseType;

  struct TestCase {
    const KURL url;
    const RequestMode request_mode;
    const From from;
    const scoped_refptr<const SecurityOrigin> allowed_origin;
    const FetchResponseType original_response_type;
    const FetchResponseType expectation;
  };

  test::TaskEnvironmentWithMainThreadScheduler task_environment_;
  ScopedTestingPlatformSupport<TestingPlatformSupport> platform_;
  const KURL foo_url_;
  const KURL bar_url_;

  class NoopLoaderFactory final : public ResourceFetcher::LoaderFactory {
    std::unique_ptr<URLLoader> CreateURLLoader(
        const network::ResourceRequest& request,
        const ResourceLoaderOptions& options,
        scoped_refptr<base::SingleThreadTaskRunner> freezable_task_runner,
        scoped_refptr<base::SingleThreadTaskRunner> unfreezable_task_runner,
        BackForwardCacheLoaderHelper* back_forward_cache_loader_helper,
        const std::optional<base::UnguessableToken>&
            service_worker_race_network_request_token,
        bool is_from_origin_dirty_style_sheet) override {
      return std::make_unique<NoopURLLoader>(std::move(freezable_task_runner));
    }
    CodeCacheHost* GetCodeCacheHost() override { return nullptr; }
  };

  scoped_refptr<base::SingleThreadTaskRunner> CreateTaskRunner() {
    return task_environment_.GetMainThreadTaskRunner();
  }

  ResourceFetcher* MakeResourceFetcher(
      TestResourceFetcherProperties* properties,
      FetchContext* context,
      ResourceFetcher::LoaderFactory* loader_factory = nullptr) {
    if (!loader_factory) {
      loader_factory = MakeGarbageCollected<NoopLoaderFactory>();
    }
    ResourceFetcherInit init(properties->MakeDetachable(), context,
                             CreateTaskRunner(), CreateTaskRunner(),
                             loader_factory,
                             context_lifecycle_notifier_.Notifier(),
                             /*back_forward_cache_loader_helper=*/nullptr);
    use_counter_ = MakeGarbageCollected<testing::StrictMock<MockUseCounter>>();
    init.use_counter = MakeGarbageCollected<DetachableUseCounter>(use_counter_);
    return MakeGarbageCollected<ResourceFetcher>(std::move(init));
  }

  MockUseCounter* UseCounter() const { return use_counter_; }

  void CheckOrbWouldBlockMultipartXByterangesUseCounter(
      network::mojom::RequestDestination destination,
      mojom::blink::RequestContextType context_type,
      bool would_be_blocked) {
    SCOPED_TRACE(testing::Message()
                 << "destination=" << destination
                 << ", would_be_blocked=" << would_be_blocked);
    auto* properties = MakeGarbageCollected<TestResourceFetcherProperties>();
    FetchContext* context = MakeGarbageCollected<MockFetchContext>();
    auto* fetcher = MakeResourceFetcher(properties, context);

    KURL url("https://b.test/resource");
    ResourceRequest request(url);
    request.SetRequestContext(context_type);
    request.SetRequestDestination(destination);
    request.SetMode(network::mojom::RequestMode::kNoCors);

    FetchParameters params = FetchParameters::CreateForTest(std::move(request));
    Resource* resource = RawResource::Fetch(params, fetcher, nullptr);
    ResourceLoader* loader = resource->Loader();

    ResourceResponse response(url);
    response.SetHttpStatusCode(206);
    response.SetType(network::mojom::FetchResponseType::kOpaque);
    response.SetWouldBeBlockedByOrbForMultipartXByteranges(would_be_blocked);

    EXPECT_CALL(*UseCounter(),
                CountUse(mojom::WebFeature::kOrbWouldBlockMultipartXByteranges))
        .Times(would_be_blocked ? 1 : 0);

    loader->DidReceiveResponse(WrappedResourceResponse(response),
                               mojo::ScopedDataPipeConsumerHandle(),
                               /*cached_metadata=*/std::nullopt);
    ::testing::Mock::VerifyAndClear(UseCounter());
  }

 private:
  ScopedMockContextLifecycleNotifier context_lifecycle_notifier_;
  Persistent<MockUseCounter> use_counter_;
};

std::ostream& operator<<(std::ostream& o, const ResourceLoaderTest::From& f) {
  switch (f) {
    case ResourceLoaderTest::From::kServiceWorker:
      o << "service worker";
      break;
    case ResourceLoaderTest::From::kNetwork:
      o << "network";
      break;
  }
  return o;
}

TEST_F(ResourceLoaderTest, LoadResponseBody) {
  auto* properties = MakeGarbageCollected<TestResourceFetcherProperties>();
  FetchContext* context = MakeGarbageCollected<MockFetchContext>();
  auto* fetcher = MakeResourceFetcher(properties, context);

  KURL url("https://www.example.com/");
  ResourceRequest request(url);
  request.SetRequestContext(mojom::blink::RequestContextType::FETCH);

  FetchParameters params = FetchParameters::CreateForTest(std::move(request));
  Resource* resource = RawResource::Fetch(params, fetcher, nullptr);
  ResourceLoader* loader = resource->Loader();

  ResourceResponse response(url);
  response.SetHttpStatusCode(200);

  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  MojoCreateDataPipeOptions options;
  options.struct_size = sizeof(MojoCreateDataPipeOptions);
  options.flags = MOJO_CREATE_DATA_PIPE_FLAG_NONE;
  options.element_num_bytes = 1;
  options.capacity_num_bytes = 3;

  MojoResult result = CreateDataPipe(&options, producer, consumer);
  ASSERT_EQ(result, MOJO_RESULT_OK);

  loader->DidReceiveResponse(WrappedResourceResponse(response),
                             std::move(consumer),
                             /*cached_metadata=*/std::nullopt);
  loader->DidFinishLoading(base::TimeTicks(), 0, 0, 0);

  size_t actually_written_bytes = 0;
  result =
      producer->WriteData(base::byte_span_from_cstring("he"),
                          MOJO_WRITE_DATA_FLAG_NONE, actually_written_bytes);
  ASSERT_EQ(result, MOJO_RESULT_OK);
  ASSERT_EQ(actually_written_bytes, 2u);

  task_environment_.RunUntilIdle();

  result =
      producer->WriteData(base::byte_span_from_cstring("llo"),
                          MOJO_WRITE_DATA_FLAG_NONE, actually_written_bytes);
  ASSERT_EQ(result, MOJO_RESULT_OK);
  ASSERT_EQ(actually_written_bytes, 3u);

  task_environment_.RunUntilIdle();

  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kPending);

  producer.reset();
  task_environment_.RunUntilIdle();

  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kCached);
  scoped_refptr<const SharedBuffer> buffer = resource->ResourceBuffer();
  StringBuilder data;
  for (const auto& span : *buffer) {
    data.Append(base::as_bytes(span));
  }
  EXPECT_EQ(StringView(data), "hello");
}

TEST_F(ResourceLoaderTest, LoadDataURL_AsyncAndNonStream) {
  auto* properties = MakeGarbageCollected<TestResourceFetcherProperties>();
  FetchContext* context = MakeGarbageCollected<MockFetchContext>();
  auto* fetcher = MakeResourceFetcher(properties, context);

  // Fetch a data url.
  KURL url("data:text/plain,Hello%20World!");
  ResourceRequest request(url);
  request.SetRequestContext(mojom::blink::RequestContextType::FETCH);
  FetchParameters params = FetchParameters::CreateForTest(std::move(request));
  Resource* resource = RawResource::Fetch(params, fetcher, nullptr);
  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kPending);
  task_environment_.RunUntilIdle();

  // The resource has a parsed body.
  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kCached);
  scoped_refptr<const SharedBuffer> buffer = resource->ResourceBuffer();
  StringBuilder data;
  for (const auto& span : *buffer) {
    data.Append(base::as_bytes(span));
  }
  EXPECT_EQ(StringView(data), "Hello World!");
}

// Helper class which stores a BytesConsumer passed by RawResource and reads the
// bytes when ReadThroughBytesConsumer is called.
class TestRawResourceClient final
    : public GarbageCollected<TestRawResourceClient>,
      public RawResourceClient {
 public:
  TestRawResourceClient() = default;

  // Implements RawResourceClient.
  void ResponseBodyReceived(Resource* resource,
                            BytesConsumer& bytes_consumer) override {
    body_ = &bytes_consumer;
  }
  String DebugName() const override { return "TestRawResourceClient"; }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(body_);
    RawResourceClient::Trace(visitor);
  }

  BytesConsumer* body() { return body_.Get(); }

 private:
  Member<BytesConsumer> body_;
};

TEST_F(ResourceLoaderTest, LoadDataURL_AsyncAndStream) {
  auto* properties = MakeGarbageCollected<TestResourceFetcherProperties>();
  FetchContext* context = MakeGarbageCollected<MockFetchContext>();
  auto* fetcher = MakeResourceFetcher(properties, context);

  // Fetch a data url as a stream on response.
  KURL url("data:text/plain,Hello%20World!");
  ResourceRequest request(url);
  request.SetRequestContext(mojom::blink::RequestContextType::FETCH);
  request.SetUseStreamOnResponse(true);
  FetchParameters params = FetchParameters::CreateForTest(std::move(request));
  auto* raw_resource_client = MakeGarbageCollected<TestRawResourceClient>();
  Resource* resource = RawResource::Fetch(params, fetcher, raw_resource_client);
  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kPending);
  task_environment_.RunUntilIdle();

  // It's still pending because we don't read the body yet.
  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kPending);

  // Read through the bytes consumer passed back from the ResourceLoader.
  auto* test_reader = MakeGarbageCollected<BytesConsumerTestReader>(
      raw_resource_client->body());
  auto [result, body] = test_reader->Run();
  EXPECT_EQ(result, BytesConsumer::Result::kDone);
  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kCached);
  EXPECT_EQ(std::string(body.data(), body.size()), "Hello World!");

  // The body is not set to ResourceBuffer since the response body is requested
  // as a stream.
  scoped_refptr<const SharedBuffer> buffer = resource->ResourceBuffer();
  EXPECT_FALSE(buffer);
}

TEST_F(ResourceLoaderTest, LoadDataURL_AsyncEmptyData) {
  auto* properties = MakeGarbageCollected<TestResourceFetcherProperties>();
  FetchContext* context = MakeGarbageCollected<MockFetchContext>();
  auto* fetcher = MakeResourceFetcher(properties, context);

  // Fetch an empty data url.
  KURL url("data:text/html,");
  ResourceRequest request(url);
  request.SetRequestContext(mojom::blink::RequestContextType::FETCH);
  FetchParameters params = FetchParameters::CreateForTest(std::move(request));
  Resource* resource = RawResource::Fetch(params, fetcher, nullptr);
  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kPending);
  task_environment_.RunUntilIdle();

  // It successfully finishes, and no buffer is propagated.
  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kCached);
  scoped_refptr<const SharedBuffer> buffer = resource->ResourceBuffer();
  EXPECT_FALSE(buffer);
}

TEST_F(ResourceLoaderTest, LoadDataURL_Sync) {
  auto* properties = MakeGarbageCollected<TestResourceFetcherProperties>();
  FetchContext* context = MakeGarbageCollected<MockFetchContext>();
  auto* fetcher = MakeResourceFetcher(properties, context);

  // Fetch a data url synchronously.
  KURL url("data:text/plain,Hello%20World!");
  ResourceRequest request(url);
  request.SetRequestContext(mojom::blink::RequestContextType::FETCH);
  FetchParameters params = FetchParameters::CreateForTest(std::move(request));
  Resource* resource =
      RawResource::FetchSynchronously(params, fetcher, nullptr);

  // The resource has a parsed body.
  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kCached);
  scoped_refptr<const SharedBuffer> buffer = resource->ResourceBuffer();
  StringBuilder data;
  for (const auto& span : *buffer) {
    data.Append(base::as_bytes(span));
  }
  EXPECT_EQ(StringView(data), "Hello World!");
}

TEST_F(ResourceLoaderTest, LoadDataURL_SyncEmptyData) {
  auto* properties = MakeGarbageCollected<TestResourceFetcherProperties>();
  FetchContext* context = MakeGarbageCollected<MockFetchContext>();
  auto* fetcher = MakeResourceFetcher(properties, context);

  // Fetch an empty data url synchronously.
  KURL url("data:text/html,");
  ResourceRequest request(url);
  request.SetRequestContext(mojom::blink::RequestContextType::FETCH);
  FetchParameters params = FetchParameters::CreateForTest(std::move(request));
  Resource* resource =
      RawResource::FetchSynchronously(params, fetcher, nullptr);

  // It successfully finishes, and no buffer is propagated.
  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kCached);
  scoped_refptr<const SharedBuffer> buffer = resource->ResourceBuffer();
  EXPECT_FALSE(buffer);
}

TEST_F(ResourceLoaderTest, LoadDataURL_DefersAsyncAndNonStream) {
  auto* properties = MakeGarbageCollected<TestResourceFetcherProperties>();
  FetchContext* context = MakeGarbageCollected<MockFetchContext>();
  auto* fetcher = MakeResourceFetcher(properties, context);

  // Fetch a data url.
  KURL url("data:text/plain,Hello%20World!");
  ResourceRequest request(url);
  request.SetRequestContext(mojom::blink::RequestContextType::FETCH);
  FetchParameters params = FetchParameters::CreateForTest(std::move(request));
  Resource* resource = RawResource::Fetch(params, fetcher, nullptr);
  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kPending);

  // The resource should still be pending since it's deferred.
  fetcher->SetDefersLoading(LoaderFreezeMode::kStrict);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kPending);

  // The resource should still be pending since it's deferred again.
  fetcher->SetDefersLoading(LoaderFreezeMode::kStrict);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kPending);

  // The resource should still be pending if it's unset and set in a single
  // task.
  fetcher->SetDefersLoading(LoaderFreezeMode::kNone);
  fetcher->SetDefersLoading(LoaderFreezeMode::kStrict);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kPending);

  // The resource has a parsed body.
  fetcher->SetDefersLoading(LoaderFreezeMode::kNone);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kCached);
  scoped_refptr<const SharedBuffer> buffer = resource->ResourceBuffer();
  StringBuilder data;
  for (const auto& span : *buffer) {
    data.Append(base::as_bytes(span));
  }
  EXPECT_EQ(StringView(data), "Hello World!");
}

TEST_F(ResourceLoaderTest, LoadDataURL_DefersAsyncAndStream) {
  auto* properties = MakeGarbageCollected<TestResourceFetcherProperties>();
  FetchContext* context = MakeGarbageCollected<MockFetchContext>();
  auto* fetcher = MakeResourceFetcher(properties, context);

  // Fetch a data url as a stream on response.
  KURL url("data:text/plain,Hello%20World!");
  ResourceRequest request(url);
  request.SetRequestContext(mojom::blink::RequestContextType::FETCH);
  request.SetUseStreamOnResponse(true);
  FetchParameters params = FetchParameters::CreateForTest(std::move(request));
  auto* raw_resource_client = MakeGarbageCollected<TestRawResourceClient>();
  Resource* resource = RawResource::Fetch(params, fetcher, raw_resource_client);
  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kPending);
  fetcher->SetDefersLoading(LoaderFreezeMode::kStrict);
  task_environment_.RunUntilIdle();

  // It's still pending because the body should not provided yet.
  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kPending);
  EXPECT_FALSE(raw_resource_client->body());

  // The body should be provided since not deferring now, but it's still pending
  // since we haven't read the body yet.
  fetcher->SetDefersLoading(LoaderFreezeMode::kNone);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kPending);
  EXPECT_TRUE(raw_resource_client->body());

  // The resource should still be pending when it's set to deferred again. No
  // body is provided when deferred.
  fetcher->SetDefersLoading(LoaderFreezeMode::kStrict);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kPending);
  base::span<const char> buffer;
  BytesConsumer::Result result = raw_resource_client->body()->BeginRead(buffer);
  EXPECT_EQ(BytesConsumer::Result::kShouldWait, result);

  // The resource should still be pending if it's unset and set in a single
  // task. No body is provided when deferred.
  fetcher->SetDefersLoading(LoaderFreezeMode::kNone);
  fetcher->SetDefersLoading(LoaderFreezeMode::kStrict);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kPending);
  result = raw_resource_client->body()->BeginRead(buffer);
  EXPECT_EQ(BytesConsumer::Result::kShouldWait, result);

  // Read through the bytes consumer passed back from the ResourceLoader.
  fetcher->SetDefersLoading(LoaderFreezeMode::kNone);
  task_environment_.RunUntilIdle();
  auto* test_reader = MakeGarbageCollected<BytesConsumerTestReader>(
      raw_resource_client->body());
  Vector<char> body;
  std::tie(result, body) = test_reader->Run();
  EXPECT_EQ(resource->GetStatus(), ResourceStatus::kCached);
  EXPECT_EQ(std::string(body.data(), body.size()), "Hello World!");

  // The body is not set to ResourceBuffer since the response body is requested
  // as a stream.
  EXPECT_FALSE(resource->ResourceBuffer());
}

namespace {

bool WillFollowRedirect(
    ResourceLoader* loader,
    KURL new_url,
    std::vector<std::string>* out_removed_headers = nullptr) {
  auto response_head = network::mojom::URLResponseHead::New();
  auto response =
      WebURLResponse::Create(new_url, *response_head,
                             /*report_security_info=*/true, /*request_id=*/1);
  bool has_devtools_request_id = false;
  std::vector<std::string> removed_headers;
  net::HttpRequestHeaders modified_headers;
  bool result = loader->WillFollowRedirect(
      new_url, net::SiteForCookies(), /*new_referrer=*/String(),
      network::mojom::ReferrerPolicy::kAlways, "GET", response,
      has_devtools_request_id, &removed_headers, modified_headers,
      /*insecure_scheme_was_upgraded=*/false);
  if (out_removed_headers) {
    *out_removed_headers = std::move(removed_headers);
  }
  return result;
}

}  // namespace

TEST_F(ResourceLoaderTest, AuthorizationCrossOriginRedirect) {
  auto* properties = MakeGarbageCollected<TestResourceFetcherProperties>();
  FetchContext* context = MakeGarbageCollected<MockFetchContext>();
  auto* fetcher = MakeResourceFetcher(properties, context);

  KURL url("https://a.test/");
  ResourceRequest request(url);
  request.SetRequestContext(mojom::blink::RequestContextType::FETCH);
  request.SetHttpHeaderField(http_names::kAuthorization,
                             AtomicString("Basic foo"));

  FetchParameters params = FetchParameters::CreateForTest(std::move(request));
  Resource* resource = RawResource::Fetch(params, fetcher, nullptr);
  ResourceLoader* loader = resource->Loader();

  // Redirect to the same origin. Expect no UseCounter call.
  {
    KURL new_url("https://a.test/foo");
    ASSERT_TRUE(WillFollowRedirect(loader, new_url));
    ::testing::Mock::VerifyAndClear(UseCounter());
  }

  // Redirect to a cross origin. Expect a single UseCounter call.
  {
    EXPECT_CALL(*UseCounter(),
                CountUse(mojom::WebFeature::kAuthorizationCrossOrigin))
        .Times(1);
    KURL new_url("https://b.test");
    ASSERT_TRUE(WillFollowRedirect(loader, new_url));
    ::testing::Mock::VerifyAndClear(UseCounter());
  }
}

TEST_F(ResourceLoaderTest, CrossOriginRedirect_NoAuthorization) {
  auto* properties = MakeGarbageCollected<TestResourceFetcherProperties>();
  FetchContext* context = MakeGarbageCollected<MockFetchContext>();
  auto* fetcher = MakeResourceFetcher(properties, context);

  KURL url("https://a.test/");
  ResourceRequest request(url);
  request.SetRequestContext(mojom::blink::RequestContextType::FETCH);

  FetchParameters params = FetchParameters::CreateForTest(std::move(request));
  Resource* resource = RawResource::Fetch(params, fetcher, nullptr);
  ResourceLoader* loader = resource->Loader();

  // Redirect to a cross origin without Authorization header. Expect no
  // UseCounter call.
  KURL new_url("https://b.test");
  ASSERT_TRUE(WillFollowRedirect(loader, new_url));
  ::testing::Mock::VerifyAndClear(UseCounter());
}

TEST_F(ResourceLoaderTest, OrbWouldBlockMultipartXByterangesUseCounter) {
  // Both empty (e.g. no-cors fetch) and non-empty (e.g. image) destinations
  // record the UseCounter when the flag is set.
  CheckOrbWouldBlockMultipartXByterangesUseCounter(
      network::mojom::RequestDestination::kEmpty,
      mojom::blink::RequestContextType::FETCH,
      /*would_be_blocked=*/true);
  CheckOrbWouldBlockMultipartXByterangesUseCounter(
      network::mojom::RequestDestination::kImage,
      mojom::blink::RequestContextType::IMAGE,
      /*would_be_blocked=*/true);

  // Flag not set: counter is not recorded.
  CheckOrbWouldBlockMultipartXByterangesUseCounter(
      network::mojom::RequestDestination::kImage,
      mojom::blink::RequestContextType::IMAGE,
      /*would_be_blocked=*/false);
}

namespace {

// A CodeCacheHost that is never used; tests only compare its address.
class FakeCodeCacheHost final : public CodeCacheHost {
 public:
  mojo_base::BigBuffer FetchInlineScriptCacheSync(
      const ParkableString&) override {
    NOTREACHED();
  }
  base::WeakPtr<CodeCacheHost> GetWeakPtr() override { NOTREACHED(); }
  mojom::blink::CodeCacheHost* get() override { NOTREACHED(); }
  mojom::blink::CodeCacheHost& operator*() override { NOTREACHED(); }
  mojom::blink::CodeCacheHost* operator->() override { NOTREACHED(); }
};

// Records the code cache arguments that ResourceLoader passes to
// URLLoader::LoadAsynchronously().
class CodeCacheRecordingLoaderFactory final
    : public ResourceFetcher::LoaderFactory {
 public:
  std::unique_ptr<URLLoader> CreateURLLoader(
      const network::ResourceRequest& request,
      const ResourceLoaderOptions& options,
      scoped_refptr<base::SingleThreadTaskRunner> freezable_task_runner,
      scoped_refptr<base::SingleThreadTaskRunner> unfreezable_task_runner,
      BackForwardCacheLoaderHelper* back_forward_cache_loader_helper,
      const std::optional<base::UnguessableToken>&
          service_worker_race_network_request_token,
      bool is_from_origin_dirty_style_sheet) override {
    return std::make_unique<RecordingURLLoader>(this);
  }
  CodeCacheHost* GetCodeCacheHost() override { return code_cache_host_.get(); }

  bool load_started() const { return load_started_; }
  CodeCacheHost* passed_code_cache_host() const {
    return passed_code_cache_host_;
  }
  bool passed_should_fetch_code_cache() const {
    return passed_should_fetch_code_cache_;
  }

 private:
  class RecordingURLLoader final : public URLLoader {
   public:
    explicit RecordingURLLoader(CodeCacheRecordingLoaderFactory* factory)
        : factory_(factory) {}

    void LoadAsynchronously(
        std::unique_ptr<network::ResourceRequest> request,
        scoped_refptr<const SecurityOrigin> top_frame_origin,
        bool no_mime_sniffing,
        std::unique_ptr<ResourceLoadInfoNotifierWrapper>
            resource_load_info_notifier_wrapper,
        CodeCacheHost* code_cache_host,
        bool should_fetch_code_cache,
        URLLoaderClient* client) override {
      factory_->load_started_ = true;
      factory_->passed_code_cache_host_ = code_cache_host;
      factory_->passed_should_fetch_code_cache_ = should_fetch_code_cache;
    }

   private:
    Persistent<CodeCacheRecordingLoaderFactory> factory_;
  };

  // CodeCacheHost must not live on the Oilpan heap, so keep it out of line.
  std::unique_ptr<FakeCodeCacheHost> code_cache_host_ =
      std::make_unique<FakeCodeCacheHost>();
  bool load_started_ = false;
  raw_ptr<CodeCacheHost> passed_code_cache_host_ = nullptr;
  bool passed_should_fetch_code_cache_ = false;
};

// A resource that opts out of code cache fetching.
class NoCodeCacheResource final : public Resource {
 public:
  NoCodeCacheResource(const ResourceRequest& request,
                      const ResourceLoaderOptions& options)
      : Resource(request, ResourceType::kMock, options) {}

  bool ShouldFetchCodeCache() const override { return false; }
};

class NoCodeCacheResourceFactory final : public NonTextResourceFactory {
 public:
  NoCodeCacheResourceFactory() : NonTextResourceFactory(ResourceType::kMock) {}

  Resource* Create(const ResourceRequest& request,
                   const ResourceLoaderOptions& options) const override {
    return MakeGarbageCollected<NoCodeCacheResource>(request, options);
  }
};

}  // namespace

TEST_F(ResourceLoaderTest, PassesCodeCacheHostByDefault) {
  auto* loader_factory =
      MakeGarbageCollected<CodeCacheRecordingLoaderFactory>();
  auto* fetcher = MakeResourceFetcher(
      MakeGarbageCollected<TestResourceFetcherProperties>(),
      MakeGarbageCollected<MockFetchContext>(), loader_factory);

  ResourceRequest request(KURL("https://www.example.com/"));
  request.SetRequestContext(mojom::blink::RequestContextType::FETCH);
  FetchParameters params = FetchParameters::CreateForTest(std::move(request));
  RawResource::Fetch(params, fetcher, nullptr);

  ASSERT_TRUE(loader_factory->load_started());
  EXPECT_EQ(loader_factory->passed_code_cache_host(),
            loader_factory->GetCodeCacheHost());
  EXPECT_TRUE(loader_factory->passed_should_fetch_code_cache());
}

TEST_F(ResourceLoaderTest, SkipsCodeCacheWhenResourceOptsOut) {
  auto* loader_factory =
      MakeGarbageCollected<CodeCacheRecordingLoaderFactory>();
  auto* fetcher = MakeResourceFetcher(
      MakeGarbageCollected<TestResourceFetcherProperties>(),
      MakeGarbageCollected<MockFetchContext>(), loader_factory);

  ResourceRequest request(KURL("https://www.example.com/"));
  request.SetRequestContext(mojom::blink::RequestContextType::SUBRESOURCE);
  FetchParameters params = FetchParameters::CreateForTest(std::move(request));
  fetcher->RequestResource(params, NoCodeCacheResourceFactory(), nullptr);

  ASSERT_TRUE(loader_factory->load_started());
  EXPECT_FALSE(loader_factory->passed_code_cache_host());
  EXPECT_FALSE(loader_factory->passed_should_fetch_code_cache());
}

TEST_F(ResourceLoaderTest, SkipsCodeCacheWhenDownloadToBlob) {
  auto* loader_factory =
      MakeGarbageCollected<CodeCacheRecordingLoaderFactory>();
  auto* fetcher = MakeResourceFetcher(
      MakeGarbageCollected<TestResourceFetcherProperties>(),
      MakeGarbageCollected<MockFetchContext>(), loader_factory);

  ResourceRequest request(KURL("https://www.example.com/"));
  request.SetRequestContext(mojom::blink::RequestContextType::XML_HTTP_REQUEST);
  request.SetDownloadToBlob(true);
  FetchParameters params = FetchParameters::CreateForTest(std::move(request));
  RawResource::Fetch(params, fetcher, nullptr);

  ASSERT_TRUE(loader_factory->load_started());
  EXPECT_FALSE(loader_factory->passed_code_cache_host());
  EXPECT_FALSE(loader_factory->passed_should_fetch_code_cache());
}

TEST_F(ResourceLoaderTest, PingFromRedirect) {
  struct TestCase {
    const char* name;
    const char* initial_url;
    const char* redirect_url;
    const char* ping_from;
    scoped_refptr<const SecurityOrigin> requestor_origin;
    mojom::blink::RequestContextType request_context;
    network::mojom::RequestMode mode;
    bool expect_removed;
  } cases[] = {
      {"https_same_origin", "https://a.test/ping", "https://a.test/ping2",
       "https://a.test/page.html",
       SecurityOrigin::Create(KURL("https://a.test")),
       mojom::blink::RequestContextType::PING,
       network::mojom::RequestMode::kNoCors, false},
      {"https_cross_origin", "https://a.test/ping", "https://b.test/ping",
       "https://a.test/page.html",
       SecurityOrigin::Create(KURL("https://a.test")),
       mojom::blink::RequestContextType::PING,
       network::mojom::RequestMode::kNoCors, true},
      {"http_cross_origin", "http://a.test/ping", "http://b.test/ping",
       "http://a.test/page.html", SecurityOrigin::Create(KURL("http://a.test")),
       mojom::blink::RequestContextType::PING,
       network::mojom::RequestMode::kNoCors, false},
      {"opaque_origin_same_url", "http://a.test/ping", "http://a.test/ping2",
       "http://a.test/page.html", SecurityOrigin::CreateUniqueOpaque(),
       mojom::blink::RequestContextType::PING,
       network::mojom::RequestMode::kNoCors, true},
      {"malformed_http_ping_from", "https://a.test/ping", "https://b.test/ping",
       "http://", SecurityOrigin::Create(KURL("https://a.test")),
       mojom::blink::RequestContextType::PING,
       network::mojom::RequestMode::kNoCors, true},
      {"no_cors_fetch_cross_origin", "https://a.test/fetch",
       "https://b.test/fetch", "https://a.test/page.html",
       SecurityOrigin::Create(KURL("https://a.test")),
       mojom::blink::RequestContextType::FETCH,
       network::mojom::RequestMode::kNoCors, true},
      {"cors_fetch_cross_origin", "https://a.test/fetch",
       "https://b.test/fetch", "https://a.test/page.html",
       SecurityOrigin::Create(KURL("https://a.test")),
       mojom::blink::RequestContextType::FETCH,
       network::mojom::RequestMode::kCors, false},
  };

  for (const auto& test_case : cases) {
    SCOPED_TRACE(test_case.name);
    auto* properties = MakeGarbageCollected<TestResourceFetcherProperties>();
    FetchContext* context = MakeGarbageCollected<MockFetchContext>();
    auto* fetcher = MakeResourceFetcher(properties, context);

    ResourceRequest request(KURL(test_case.initial_url));
    request.SetRequestContext(test_case.request_context);
    request.SetMode(test_case.mode);
    request.SetRequestorOrigin(test_case.requestor_origin);
    request.SetHttpHeaderField(http_names::kPingFrom,
                               AtomicString(test_case.ping_from));

    FetchParameters params = FetchParameters::CreateForTest(std::move(request));
    Resource* resource = RawResource::Fetch(params, fetcher, nullptr);
    std::vector<std::string> removed_headers;
    EXPECT_TRUE(WillFollowRedirect(
        resource->Loader(), KURL(test_case.redirect_url), &removed_headers));
    if (test_case.expect_removed) {
      EXPECT_THAT(removed_headers,
                  testing::Contains(net::HttpRequestHeaders::kPingFrom));
    } else {
      EXPECT_THAT(
          removed_headers,
          testing::Not(testing::Contains(net::HttpRequestHeaders::kPingFrom)));
    }
  }
}

class ResourceLoaderSubresourceFilterCnameAliasTest
    : public ResourceLoaderTest {
 public:
  ResourceLoaderSubresourceFilterCnameAliasTest() = default;
  ~ResourceLoaderSubresourceFilterCnameAliasTest() override = default;

  void SetUp() override {
    feature_list_.InitAndEnableFeature(
        features::kSendCnameAliasesToSubresourceFilterFromRenderer);
    ResourceLoaderTest::SetUp();
  }

  void SetMockSubresourceFilterBlockLists(Vector<String> blocked_urls,
                                          Vector<String> tagged_urls) {
    blocked_urls_ = blocked_urls;
    tagged_urls_ = tagged_urls;
  }

  Resource* CreateResource(ResourceRequest request) {
    FetchParameters params = FetchParameters::CreateForTest(std::move(request));
    auto* fetcher = MakeResourceFetcherWithMockSubresourceFilter();
    return RawResource::Fetch(params, fetcher, nullptr);
  }

  void GiveResponseToLoader(ResourceResponse response, ResourceLoader* loader) {
    CreateMojoDataPipe();
    loader->DidReceiveResponse(WrappedResourceResponse(response),
                               /*body=*/mojo::ScopedDataPipeConsumerHandle(),
                               /*cached_metadata=*/std::nullopt);
  }

 protected:
  FetchContext* MakeFetchContextWithMockSubresourceFilter(
      Vector<String> blocked_urls,
      Vector<String> tagged_urls) {
    auto* context = MakeGarbageCollected<MockFetchContext>();
    context->set_blocked_urls(blocked_urls);
    context->set_tagged_urls(tagged_urls);
    return context;
  }

  ResourceFetcher* MakeResourceFetcherWithMockSubresourceFilter() {
    auto* properties = MakeGarbageCollected<TestResourceFetcherProperties>();
    FetchContext* context =
        MakeFetchContextWithMockSubresourceFilter(blocked_urls_, tagged_urls_);
    return MakeResourceFetcher(properties, context);
  }

  void CreateMojoDataPipe() {
    mojo::ScopedDataPipeProducerHandle producer;
    mojo::ScopedDataPipeConsumerHandle consumer;
    MojoCreateDataPipeOptions options;
    options.struct_size = sizeof(MojoCreateDataPipeOptions);
    options.flags = MOJO_CREATE_DATA_PIPE_FLAG_NONE;
    options.element_num_bytes = 1;
    options.capacity_num_bytes = 3;

    MojoResult result = CreateDataPipe(&options, producer, consumer);
    ASSERT_EQ(result, MOJO_RESULT_OK);
  }

  void ExpectCnameAliasInfoMatching(CnameAliasInfoForTesting info,
                                    ResourceLoader* loader) {
    EXPECT_EQ(loader->cname_alias_info_for_testing_.has_aliases,
              info.has_aliases);

    if (info.has_aliases) {
      EXPECT_EQ(
          loader->cname_alias_info_for_testing_.was_ad_tagged_based_on_alias,
          info.was_ad_tagged_based_on_alias);
      EXPECT_EQ(
          loader->cname_alias_info_for_testing_.was_blocked_based_on_alias,
          info.was_blocked_based_on_alias);
      EXPECT_EQ(loader->cname_alias_info_for_testing_.list_length,
                info.list_length);
      EXPECT_EQ(loader->cname_alias_info_for_testing_.invalid_count,
                info.invalid_count);
      EXPECT_EQ(loader->cname_alias_info_for_testing_.redundant_count,
                info.redundant_count);
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  Vector<String> blocked_urls_;
  Vector<String> tagged_urls_;
};

TEST_F(ResourceLoaderSubresourceFilterCnameAliasTest,
       DnsAliasesCheckedBySubresourceFilterDisallowed_TaggedAndBlocked) {
  // Set the blocklists: the first for blocking, the second for ad-tagging.
  Vector<String> blocked_urls = {"https://bad-ad.com/some_path.html"};
  Vector<String> tagged_urls = {"https://ad.com/some_path.html"};
  SetMockSubresourceFilterBlockLists(blocked_urls, tagged_urls);

  // Create the request.
  KURL url("https://www.example.com/some_path.html");
  ResourceRequest request(url);
  request.SetRequestContext(mojom::blink::RequestContextType::FETCH);

  // Create the resource and loader.
  Resource* resource = CreateResource(std::move(request));
  ResourceLoader* loader = resource->Loader();

  // Create the response.
  ResourceResponse response(url);
  response.SetHttpStatusCode(200);

  // Set the CNAME aliases.
  Vector<String> aliases({"ad.com", "bad-ad.com", "alias3.com"});
  response.SetDnsAliases(aliases);

  // Give the response to the loader.
  GiveResponseToLoader(response, loader);

  // Test the histograms to verify that the CNAME aliases were detected.
  // Expect that the resource was tagged as a ad, due to first alias.
  // Expect that the resource was blocked, due to second alias.
  CnameAliasInfoForTesting info = {.has_aliases = true,
                                   .was_ad_tagged_based_on_alias = true,
                                   .was_blocked_based_on_alias = true,
                                   .list_length = 3,
                                   .invalid_count = 0,
                                   .redundant_count = 0};

  ExpectCnameAliasInfoMatching(info, loader);
}

TEST_F(ResourceLoaderSubresourceFilterCnameAliasTest,
       DnsAliasesCheckedBySubresourceFilterDisallowed_BlockedOnly) {
  // Set the blocklists: the first for blocking, the second for ad-tagging.
  Vector<String> blocked_urls = {"https://bad-ad.com/some_path.html"};
  Vector<String> tagged_urls = {};
  SetMockSubresourceFilterBlockLists(blocked_urls, tagged_urls);

  // Create the request.
  KURL url("https://www.example.com/some_path.html");
  ResourceRequest request(url);
  request.SetRequestContext(mojom::blink::RequestContextType::FETCH);

  // Create the resource and loader.
  Resource* resource = CreateResource(std::move(request));
  ResourceLoader* loader = resource->Loader();

  // Create the response.
  ResourceResponse response(url);
  response.SetHttpStatusCode(200);

  // Set the CNAME aliases.
  Vector<String> aliases({"ad.com", "bad-ad.com", "alias3.com"});
  response.SetDnsAliases(aliases);

  // Give the response to the loader.
  GiveResponseToLoader(response, loader);

  // Test the histograms to verify that the CNAME aliases were detected.
  // Expect that the resource was blocked, due to second alias.
  CnameAliasInfoForTesting info = {.has_aliases = true,
                                   .was_ad_tagged_based_on_alias = false,
                                   .was_blocked_based_on_alias = true,
                                   .list_length = 3,
                                   .invalid_count = 0,
                                   .redundant_count = 0};

  ExpectCnameAliasInfoMatching(info, loader);
}

TEST_F(ResourceLoaderSubresourceFilterCnameAliasTest,
       DnsAliasesCheckedBySubresourceFilterDisallowed_TaggedOnly) {
  // Set the blocklists: the first for blocking, the second for ad-tagging.
  Vector<String> blocked_urls = {};
  Vector<String> tagged_urls = {"https://bad-ad.com/some_path.html"};
  SetMockSubresourceFilterBlockLists(blocked_urls, tagged_urls);

  // Create the request.
  KURL url("https://www.example.com/some_path.html");
  ResourceRequest request(url);
  request.SetRequestContext(mojom::blink::RequestContextType::FETCH);

  // Create the resource and loader.
  Resource* resource = CreateResource(std::move(request));
  ResourceLoader* loader = resource->Loader();

  // Create the response.
  ResourceResponse response(url);
  response.SetHttpStatusCode(200);

  // Set the CNAME aliases.
  Vector<String> aliases({"ad.com", "", "alias3.com", "bad-ad.com"});
  response.SetDnsAliases(aliases);

  // Give the response to the loader.
  GiveResponseToLoader(response, loader);

  // Test the histograms to verify that the CNAME aliases were detected.
  // Expect that the resource was tagged, due to fourth alias.
  // Expect that the invalid empty alias is counted as such.
  CnameAliasInfoForTesting info = {.has_aliases = true,
                                   .was_ad_tagged_based_on_alias = true,
                                   .was_blocked_based_on_alias = false,
                                   .list_length = 4,
                                   .invalid_count = 1,
                                   .redundant_count = 0};

  ExpectCnameAliasInfoMatching(info, loader);
}

TEST_F(ResourceLoaderSubresourceFilterCnameAliasTest,
       DnsAliasesCheckedBySubresourceFilterAllowed_NotBlockedOrTagged) {
  // Set the blocklists: the first for blocking, the second for ad-tagging.
  Vector<String> blocked_urls = {};
  Vector<String> tagged_urls = {};
  SetMockSubresourceFilterBlockLists(blocked_urls, tagged_urls);

  // Create the request.
  KURL url("https://www.example.com/some_path.html");
  ResourceRequest request(url);
  request.SetRequestContext(mojom::blink::RequestContextType::FETCH);

  // Create the resource and loader.
  Resource* resource = CreateResource(std::move(request));
  ResourceLoader* loader = resource->Loader();

  // Create the response.
  ResourceResponse response(url);
  response.SetHttpStatusCode(200);

  // Set the CNAME aliases.
  Vector<String> aliases(
      {"non-ad.com", "?", "alias3.com", "not-an-ad.com", "www.example.com"});
  response.SetDnsAliases(aliases);

  // Give the response to the loader.
  GiveResponseToLoader(response, loader);

  // Test the histograms to verify that the CNAME aliases were detected.
  // Expect that the resource was neither tagged nor blocked.
  // Expect that the invalid alias is counted as such.
  // Expect that the redundant (i.e. matching the request URL) fifth alias to be
  // counted as such.
  CnameAliasInfoForTesting info = {.has_aliases = true,
                                   .was_ad_tagged_based_on_alias = false,
                                   .was_blocked_based_on_alias = false,
                                   .list_length = 5,
                                   .invalid_count = 1,
                                   .redundant_count = 1};

  ExpectCnameAliasInfoMatching(info, loader);
}

TEST_F(ResourceLoaderSubresourceFilterCnameAliasTest,
       DnsAliasesCheckedBySubresourceFilterNoAliases_NoneDetected) {
  // Set the blocklists: the first for blocking, the second for ad-tagging.
  Vector<String> blocked_urls = {};
  Vector<String> tagged_urls = {};
  SetMockSubresourceFilterBlockLists(blocked_urls, tagged_urls);

  // Create the request.
  KURL url("https://www.example.com/some_path.html");
  ResourceRequest request(url);
  request.SetRequestContext(mojom::blink::RequestContextType::FETCH);

  // Create the resource and loader.
  Resource* resource = CreateResource(std::move(request));
  ResourceLoader* loader = resource->Loader();

  // Create the response.
  ResourceResponse response(url);
  response.SetHttpStatusCode(200);

  // Set the CNAME aliases.
  Vector<String> aliases;
  response.SetDnsAliases(aliases);

  // Give the response to the loader.
  GiveResponseToLoader(response, loader);

  // Test the histogram to verify that no aliases were detected.
  CnameAliasInfoForTesting info = {.has_aliases = false};

  ExpectCnameAliasInfoMatching(info, loader);
}

class ResourceLoaderBlockPartialResponseWithoutRangeTest
    : public ResourceLoaderTest,
      public testing::WithParamInterface<bool> {
 public:
  ResourceLoaderBlockPartialResponseWithoutRangeTest() {
    scoped_feature_list_.InitWithFeatureState(
        features::kBlockPartialResponseWithoutRange, GetParam());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_P(ResourceLoaderBlockPartialResponseWithoutRangeTest,
       BlockOpaque416ResponseToNonRangeRequest) {
  auto* properties = MakeGarbageCollected<TestResourceFetcherProperties>();
  FetchContext* context = MakeGarbageCollected<MockFetchContext>();
  auto* fetcher = MakeResourceFetcher(properties, context);

  KURL url("https://www.example.com/");
  ResourceRequest request(url);
  request.SetRequestContext(mojom::blink::RequestContextType::FETCH);
  ASSERT_FALSE(request.HttpHeaderFields().Contains(http_names::kRange));

  FetchParameters params = FetchParameters::CreateForTest(std::move(request));
  Resource* resource = RawResource::Fetch(params, fetcher, nullptr);
  ResourceLoader* loader = resource->Loader();

  ResourceResponse response(url);
  response.SetHttpStatusCode(416);
  response.SetType(network::mojom::FetchResponseType::kOpaque);
  response.SetHasRangeRequested(true);

  loader->DidReceiveResponse(WrappedResourceResponse(response),
                             mojo::ScopedDataPipeConsumerHandle(),
                             /*cached_metadata=*/std::nullopt);

  if (GetParam()) {
    EXPECT_EQ(resource->GetStatus(), ResourceStatus::kLoadError);
  } else {
    EXPECT_EQ(resource->GetStatus(), ResourceStatus::kPending);
  }
}

INSTANTIATE_TEST_SUITE_P(All,
                         ResourceLoaderBlockPartialResponseWithoutRangeTest,
                         testing::Bool());

struct Http1HeadResponseTestCase {
  const char* name;
  const char* method;
  net::HttpConnectionInfo connection_info;
  bool network_accessed;
  bool expected_counted;
};

class ResourceLoaderHttp1HeadResponseTest
    : public ResourceLoaderTest,
      public testing::WithParamInterface<Http1HeadResponseTestCase> {};

TEST_P(ResourceLoaderHttp1HeadResponseTest, UseCounter) {
  const auto& test_case = GetParam();
  auto* properties = MakeGarbageCollected<TestResourceFetcherProperties>();
  FetchContext* context = MakeGarbageCollected<MockFetchContext>();
  auto* fetcher = MakeResourceFetcher(properties, context);

  KURL url("https://www.example.com/");
  ResourceRequest request(url);
  request.SetRequestContext(mojom::blink::RequestContextType::FETCH);
  request.SetHttpMethod(AtomicString(test_case.method));
  FetchParameters params = FetchParameters::CreateForTest(std::move(request));
  Resource* resource = RawResource::Fetch(params, fetcher, nullptr);

  if (test_case.expected_counted) {
    EXPECT_CALL(*UseCounter(),
                CountUse(mojom::WebFeature::kHttp1ResponseToHeadRequest))
        .Times(1);
  }

  ResourceResponse response(url);
  response.SetHttpStatusCode(200);
  response.SetConnectionInfo(test_case.connection_info);
  response.SetNetworkAccessed(test_case.network_accessed);
  resource->Loader()->DidReceiveResponse(WrappedResourceResponse(response),
                                         mojo::ScopedDataPipeConsumerHandle(),
                                         /*cached_metadata=*/std::nullopt);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ResourceLoaderHttp1HeadResponseTest,
    testing::Values(Http1HeadResponseTestCase{"HeadHttp09", "HEAD",
                                              net::HttpConnectionInfo::kHTTP0_9,
                                              true, true},
                    Http1HeadResponseTestCase{"HeadHttp10", "HEAD",
                                              net::HttpConnectionInfo::kHTTP1_0,
                                              true, true},
                    Http1HeadResponseTestCase{"HeadHttp11", "HEAD",
                                              net::HttpConnectionInfo::kHTTP1_1,
                                              true, true},
                    Http1HeadResponseTestCase{"HeadHttp2", "HEAD",
                                              net::HttpConnectionInfo::kHTTP2,
                                              true, false},
                    Http1HeadResponseTestCase{
                        "HeadQuic", "HEAD",
                        net::HttpConnectionInfo::kQUIC_RFC_V1, true, false},
                    Http1HeadResponseTestCase{"HeadUnknown", "HEAD",
                                              net::HttpConnectionInfo::kUNKNOWN,
                                              true, false},
                    Http1HeadResponseTestCase{
                        "HeadHttp11NotNetworkAccessed", "HEAD",
                        net::HttpConnectionInfo::kHTTP1_1, false, false},
                    Http1HeadResponseTestCase{"GetHttp11", "GET",
                                              net::HttpConnectionInfo::kHTTP1_1,
                                              true, false}),
    [](const testing::TestParamInfo<Http1HeadResponseTestCase>& info) {
      return info.param.name;
    });

}  // namespace blink
