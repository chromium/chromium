// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/loader/threadable_loader.h"

#include <memory>

#include "base/containers/span.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "services/network/public/mojom/load_timing_info.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/fetch/fetch_api_request.mojom-blink.h"
#include "third_party/blink/public/mojom/timing/resource_timing.mojom-blink-forward.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/public/platform/web_url_request.h"
#include "third_party/blink/public/platform/web_url_response.h"
#include "third_party/blink/public/platform/web_worker_fetch_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/loader/threadable_loader.h"
#include "third_party/blink/renderer/core/loader/threadable_loader_client.h"
#include "third_party/blink/renderer/core/loader/worker_fetch_context.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/core/workers/worker_reporting_proxy.h"
#include "third_party/blink/renderer/core/workers/worker_thread_test_helper.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/loader/fetch/memory_cache.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_error.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_loader_options.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_request.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_response.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_loader_mock_factory.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "ui/gfx/geometry/size.h"

namespace blink {

namespace {

using testing::_;
using testing::ElementsAre;
using testing::InSequence;
using testing::InvokeWithoutArgs;
using testing::Truly;
using Checkpoint = testing::StrictMock<testing::MockFunction<void(int)>>;

constexpr char kFileName[] = "fox-null-terminated.html";

class MockThreadableLoaderClient final
    : public GarbageCollected<MockThreadableLoaderClient>,
      public ThreadableLoaderClient {
 public:
  MockThreadableLoaderClient() = default;
  MOCK_METHOD2(DidSendData, void(uint64_t, uint64_t));
  MOCK_METHOD2(DidReceiveResponse, void(uint64_t, const ResourceResponse&));
  MOCK_METHOD1(DidReceiveData, void(base::span<const char>));
  MOCK_METHOD1(DidReceiveCachedMetadata, void(mojo_base::BigBuffer));
  MOCK_METHOD1(DidFinishLoading, void(uint64_t));
  MOCK_METHOD2(DidFail, void(uint64_t, const ResourceError&));
  MOCK_METHOD1(DidFailRedirectCheck, void(uint64_t));
  MOCK_METHOD1(DidDownloadData, void(uint64_t));
};

bool IsCancellation(const ResourceError& error) {
  return error.IsCancellation();
}

bool IsNotCancellation(const ResourceError& error) {
  return !error.IsCancellation();
}

KURL SuccessURL() {
  return KURL("http://example.com/success");
}
KURL ErrorURL() {
  return KURL("http://example.com/error");
}
KURL RedirectURL() {
  return KURL("http://example.com/redirect");
}

void SetUpSuccessURL() {
  // TODO(crbug.com/751425): We should use the mock functionality
  // via |dummy_page_holder_|.
  url_test_helpers::RegisterMockedURLLoad(
      SuccessURL(), test::CoreTestDataPath(kFileName), "text/html");
}

void SetUpErrorURL() {
  // TODO(crbug.com/751425): We should use the mock functionality
  // via |dummy_page_holder_|.
  url_test_helpers::RegisterMockedErrorURLLoad(ErrorURL());
}

void SetUpRedirectURL() {
  KURL url = RedirectURL();

  network::mojom::LoadTimingInfoPtr timing =
      network::mojom::LoadTimingInfo::New();

  WebURLResponse response;
  response.SetCurrentRequestUrl(url);
  response.SetHttpStatusCode(301);
  response.SetLoadTiming(*timing);
  response.AddHttpHeaderField("Location", SuccessURL().GetString());
  response.AddHttpHeaderField("Access-Control-Allow-Origin", "http://fake.url");

  // TODO(crbug.com/751425): We should use the mock functionality
  // via |dummy_page_holder_|.
  url_test_helpers::RegisterMockedURLLoadWithCustomResponse(
      url, test::CoreTestDataPath(kFileName), response);
}

void SetUpMockURLs() {
  SetUpSuccessURL();
  SetUpErrorURL();
  SetUpRedirectURL();
}

enum ThreadableLoaderToTest {
  kDocumentThreadableLoaderTest,
  kWorkerThreadableLoaderTest,
};

class ThreadableLoaderTestHelper final {
 public:
  ThreadableLoaderTestHelper()
      : dummy_page_holder_(std::make_unique<DummyPageHolder>(gfx::Size(1, 1))) {
    KURL url("http://fake.url/");
    dummy_page_holder_->GetFrame().Loader().CommitNavigation(
        WebNavigationParams::CreateWithEmptyHTMLForTesting(url),
        nullptr /* extra_data */);
    blink::test::RunPendingTasks();
  }

  void CreateLoader(ThreadableLoaderClient* client) {
    ResourceLoaderOptions resource_loader_options(nullptr /* world */);
    loader_ = MakeGarbageCollected<ThreadableLoader>(
        *dummy_page_holder_->GetFrame().DomWindow(), client,
        resource_loader_options);
  }

  void StartLoader(ResourceRequest request) {
    loader_->Start(std::move(request));
  }

  void CancelLoader() { loader_->Cancel(); }
  void CancelAndClearLoader() {
    loader_->Cancel();
    loader_ = nullptr;
  }
  void ClearLoader() { loader_ = nullptr; }

  Checkpoint& GetCheckpoint() { return checkpoint_; }
  void CallCheckpoint(int n) { checkpoint_.Call(n); }

  void OnSetUp() { SetUpMockURLs(); }

  void OnServeRequests() { url_test_helpers::ServeAsynchronousRequests(); }

  void OnTearDown() {
    if (loader_) {
      loader_->Cancel();
      loader_ = nullptr;
    }
    url_test_helpers::UnregisterAllURLsAndClearMemoryCache();
  }

 private:
  test::TaskEnvironment task_environment_;
  std::unique_ptr<DummyPageHolder> dummy_page_holder_;
  Checkpoint checkpoint_;
  Persistent<ThreadableLoader> loader_;
};

class ThreadableLoaderTest : public testing::Test {
 public:
  ThreadableLoaderTest()
      : helper_(std::make_unique<ThreadableLoaderTestHelper>()) {}

  void StartLoader(const KURL& url,
                   network::mojom::RequestMode request_mode =
                       network::mojom::RequestMode::kNoCors) {
    ResourceRequest request(url);
    request.SetRequestContext(mojom::blink::RequestContextType::OBJECT);
    request.SetMode(request_mode);
    request.SetTargetAddressSpace(network::mojom::IPAddressSpace::kUnknown);
    request.SetCredentialsMode(network::mojom::CredentialsMode::kOmit);
    helper_->StartLoader(std::move(request));
  }

  void CancelLoader() { helper_->CancelLoader(); }
  void CancelAndClearLoader() { helper_->CancelAndClearLoader(); }
  void ClearLoader() { helper_->ClearLoader(); }

  Checkpoint& GetCheckpoint() { return helper_->GetCheckpoint(); }
  void CallCheckpoint(int n) { helper_->CallCheckpoint(n); }

  void ServeRequests() { helper_->OnServeRequests(); }

  void CreateLoader() { helper_->CreateLoader(Client()); }

  MockThreadableLoaderClient* Client() const { return client_.Get(); }

 private:
  void SetUp() override {
    client_ = MakeGarbageCollected<MockThreadableLoaderClient>();
    helper_->OnSetUp();
  }

  void TearDown() override {
    helper_->OnTearDown();
    client_ = nullptr;
    // We need GC here to avoid gmock flakiness.
    ThreadState::Current()->CollectAllGarbageForTesting();
  }
  Persistent<MockThreadableLoaderClient> client_;
  std::unique_ptr<ThreadableLoaderTestHelper> helper_;
};

TEST_F(ThreadableLoaderTest, StartAndStop) {}

TEST_F(ThreadableLoaderTest, CancelAfterStart) {
  InSequence s;
  EXPECT_CALL(GetCheckpoint(), Call(1));
  CreateLoader();
  CallCheckpoint(1);

  EXPECT_CALL(GetCheckpoint(), Call(2))
      .WillOnce(InvokeWithoutArgs(this, &ThreadableLoaderTest::CancelLoader));
  EXPECT_CALL(*Client(), DidFail(_, Truly(IsCancellation)));
  EXPECT_CALL(GetCheckpoint(), Call(3));

  StartLoader(SuccessURL());
  CallCheckpoint(2);
  CallCheckpoint(3);
  ServeRequests();
}

TEST_F(ThreadableLoaderTest, CancelAndClearAfterStart) {
  InSequence s;
  EXPECT_CALL(GetCheckpoint(), Call(1));
  CreateLoader();
  CallCheckpoint(1);

  EXPECT_CALL(GetCheckpoint(), Call(2))
      .WillOnce(
          InvokeWithoutArgs(this, &ThreadableLoaderTest::CancelAndClearLoader));
  EXPECT_CALL(*Client(), DidFail(_, Truly(IsCancellation)));
  EXPECT_CALL(GetCheckpoint(), Call(3));

  StartLoader(SuccessURL());
  CallCheckpoint(2);
  CallCheckpoint(3);
  ServeRequests();
}

TEST_F(ThreadableLoaderTest, CancelInDidReceiveResponse) {
  InSequence s;
  EXPECT_CALL(GetCheckpoint(), Call(1));
  CreateLoader();
  CallCheckpoint(1);

  EXPECT_CALL(GetCheckpoint(), Call(2));
  EXPECT_CALL(*Client(), DidReceiveResponse(_, _))
      .WillOnce(InvokeWithoutArgs(this, &ThreadableLoaderTest::CancelLoader));
  EXPECT_CALL(*Client(), DidFail(_, Truly(IsCancellation)));

  StartLoader(SuccessURL());
  CallCheckpoint(2);
  ServeRequests();
}

TEST_F(ThreadableLoaderTest, CancelAndClearInDidReceiveResponse) {
  InSequence s;
  EXPECT_CALL(GetCheckpoint(), Call(1));
  CreateLoader();
  CallCheckpoint(1);

  EXPECT_CALL(GetCheckpoint(), Call(2));
  EXPECT_CALL(*Client(), DidReceiveResponse(_, _))
      .WillOnce(
          InvokeWithoutArgs(this, &ThreadableLoaderTest::CancelAndClearLoader));
  EXPECT_CALL(*Client(), DidFail(_, Truly(IsCancellation)));

  StartLoader(SuccessURL());
  CallCheckpoint(2);
  ServeRequests();
}

TEST_F(ThreadableLoaderTest, CancelInDidReceiveData) {
  InSequence s;
  EXPECT_CALL(GetCheckpoint(), Call(1));
  CreateLoader();
  CallCheckpoint(1);

  EXPECT_CALL(GetCheckpoint(), Call(2));
  EXPECT_CALL(*Client(), DidReceiveResponse(_, _));
  EXPECT_CALL(*Client(), DidReceiveData(_))
      .WillOnce(InvokeWithoutArgs(this, &ThreadableLoaderTest::CancelLoader));
  EXPECT_CALL(*Client(), DidFail(_, Truly(IsCancellation)));

  StartLoader(SuccessURL());
  CallCheckpoint(2);
  ServeRequests();
}

TEST_F(ThreadableLoaderTest, CancelAndClearInDidReceiveData) {
  InSequence s;
  EXPECT_CALL(GetCheckpoint(), Call(1));
  CreateLoader();
  CallCheckpoint(1);

  EXPECT_CALL(GetCheckpoint(), Call(2));
  EXPECT_CALL(*Client(), DidReceiveResponse(_, _));
  EXPECT_CALL(*Client(), DidReceiveData(_))
      .WillOnce(
          InvokeWithoutArgs(this, &ThreadableLoaderTest::CancelAndClearLoader));
  EXPECT_CALL(*Client(), DidFail(_, Truly(IsCancellation)));

  StartLoader(SuccessURL());
  CallCheckpoint(2);
  ServeRequests();
}

TEST_F(ThreadableLoaderTest, DidFinishLoading) {
  InSequence s;
  EXPECT_CALL(GetCheckpoint(), Call(1));
  CreateLoader();
  CallCheckpoint(1);

  EXPECT_CALL(GetCheckpoint(), Call(2));
  EXPECT_CALL(*Client(), DidReceiveResponse(_, _));
  EXPECT_CALL(*Client(), DidReceiveData(ElementsAre('f', 'o', 'x', '\0')));
  EXPECT_CALL(*Client(), DidFinishLoading(_));

  StartLoader(SuccessURL());
  CallCheckpoint(2);
  ServeRequests();
}

TEST_F(ThreadableLoaderTest, CancelInDidFinishLoading) {
  InSequence s;
  EXPECT_CALL(GetCheckpoint(), Call(1));
  CreateLoader();
  CallCheckpoint(1);

  EXPECT_CALL(GetCheckpoint(), Call(2));
  EXPECT_CALL(*Client(), DidReceiveResponse(_, _));
  EXPECT_CALL(*Client(), DidReceiveData(_));
  EXPECT_CALL(*Client(), DidFinishLoading(_))
      .WillOnce(InvokeWithoutArgs(this, &ThreadableLoaderTest::CancelLoader));

  StartLoader(SuccessURL());
  CallCheckpoint(2);
  ServeRequests();
}

TEST_F(ThreadableLoaderTest, ClearInDidFinishLoading) {
  InSequence s;
  EXPECT_CALL(GetCheckpoint(), Call(1));
  CreateLoader();
  CallCheckpoint(1);

  EXPECT_CALL(GetCheckpoint(), Call(2));
  EXPECT_CALL(*Client(), DidReceiveResponse(_, _));
  EXPECT_CALL(*Client(), DidReceiveData(_));
  EXPECT_CALL(*Client(), DidFinishLoading(_))
      .WillOnce(InvokeWithoutArgs(this, &ThreadableLoaderTest::ClearLoader));

  StartLoader(SuccessURL());
  CallCheckpoint(2);
  ServeRequests();
}

TEST_F(ThreadableLoaderTest, DidFail) {
  InSequence s;
  EXPECT_CALL(GetCheckpoint(), Call(1));
  CreateLoader();
  CallCheckpoint(1);

  EXPECT_CALL(GetCheckpoint(), Call(2));
  EXPECT_CALL(*Client(), DidFail(_, Truly(IsNotCancellation)));

  StartLoader(ErrorURL());
  CallCheckpoint(2);
  ServeRequests();
}

TEST_F(ThreadableLoaderTest, CancelInDidFail) {
  InSequence s;
  EXPECT_CALL(GetCheckpoint(), Call(1));
  CreateLoader();
  CallCheckpoint(1);

  EXPECT_CALL(GetCheckpoint(), Call(2));
  EXPECT_CALL(*Client(), DidFail(_, _))
      .WillOnce(InvokeWithoutArgs(this, &ThreadableLoaderTest::CancelLoader));

  StartLoader(ErrorURL());
  CallCheckpoint(2);
  ServeRequests();
}

TEST_F(ThreadableLoaderTest, ClearInDidFail) {
  InSequence s;
  EXPECT_CALL(GetCheckpoint(), Call(1));
  CreateLoader();
  CallCheckpoint(1);

  EXPECT_CALL(GetCheckpoint(), Call(2));
  EXPECT_CALL(*Client(), DidFail(_, _))
      .WillOnce(InvokeWithoutArgs(this, &ThreadableLoaderTest::ClearLoader));

  StartLoader(ErrorURL());
  CallCheckpoint(2);
  ServeRequests();
}

TEST_F(ThreadableLoaderTest, RedirectDidFinishLoading) {
  InSequence s;
  EXPECT_CALL(GetCheckpoint(), Call(1));
  CreateLoader();
  CallCheckpoint(1);

  EXPECT_CALL(GetCheckpoint(), Call(2));
  EXPECT_CALL(*Client(), DidReceiveResponse(_, _));
  EXPECT_CALL(*Client(), DidReceiveData(ElementsAre('f', 'o', 'x', '\0')));
  EXPECT_CALL(*Client(), DidFinishLoading(_));

  StartLoader(RedirectURL());
  CallCheckpoint(2);
  ServeRequests();
}

TEST_F(ThreadableLoaderTest, CancelInRedirectDidFinishLoading) {
  InSequence s;
  EXPECT_CALL(GetCheckpoint(), Call(1));
  CreateLoader();
  CallCheckpoint(1);

  EXPECT_CALL(GetCheckpoint(), Call(2));
  EXPECT_CALL(*Client(), DidReceiveResponse(_, _));
  EXPECT_CALL(*Client(), DidReceiveData(ElementsAre('f', 'o', 'x', '\0')));
  EXPECT_CALL(*Client(), DidFinishLoading(_))
      .WillOnce(InvokeWithoutArgs(this, &ThreadableLoaderTest::CancelLoader));

  StartLoader(RedirectURL());
  CallCheckpoint(2);
  ServeRequests();
}

TEST_F(ThreadableLoaderTest, ClearInRedirectDidFinishLoading) {
  InSequence s;
  EXPECT_CALL(GetCheckpoint(), Call(1));
  CreateLoader();
  CallCheckpoint(1);

  EXPECT_CALL(GetCheckpoint(), Call(2));
  EXPECT_CALL(*Client(), DidReceiveResponse(_, _));
  EXPECT_CALL(*Client(), DidReceiveData(ElementsAre('f', 'o', 'x', '\0')));
  EXPECT_CALL(*Client(), DidFinishLoading(_))
      .WillOnce(InvokeWithoutArgs(this, &ThreadableLoaderTest::ClearLoader));

  StartLoader(RedirectURL());
  CallCheckpoint(2);
  ServeRequests();
}

// TODO(crbug.com/1356128): Add unit tests to cover histogram logging.

TEST(ThreadableLoaderCCNSTest, IsDomainAllowedForCCNS) {
  test::TaskEnvironment task_environment;

  // When feature is disabled:
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        features::kBackForwardCacheCCNSAllowlist);
    EXPECT_FALSE(ThreadableLoader::IsDomainAllowedForCCNSForTesting(
        KURL("http://example.com")));
  }

  // When feature is enabled with allowed domains:
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        features::kBackForwardCacheCCNSAllowlist,
        {{features::kBackForwardCacheCCNSAllowedDomains.name,
          "example.com, allowed.org, test.net"}});

    EXPECT_TRUE(ThreadableLoader::IsDomainAllowedForCCNSForTesting(
        KURL("http://example.com/path")));
    EXPECT_TRUE(ThreadableLoader::IsDomainAllowedForCCNSForTesting(
        KURL("https://allowed.org:8080/foo?bar=1")));
    EXPECT_TRUE(ThreadableLoader::IsDomainAllowedForCCNSForTesting(
        KURL("http://test.net")));

    // Subdomains or other domains are not allowed:
    EXPECT_FALSE(ThreadableLoader::IsDomainAllowedForCCNSForTesting(
        KURL("http://sub.example.com")));
    EXPECT_FALSE(ThreadableLoader::IsDomainAllowedForCCNSForTesting(
        KURL("http://disallowed.com")));
    EXPECT_FALSE(ThreadableLoader::IsDomainAllowedForCCNSForTesting(
        KURL("http://example.com.evil.com")));
    EXPECT_FALSE(ThreadableLoader::IsDomainAllowedForCCNSForTesting(KURL()));
  }
}

TEST(ThreadableLoaderCCNSTest, ClassifyCCNSResponse) {
  test::TaskEnvironment task_environment;
  using Classification = ThreadableLoader::CCNSResponseClassification;
  using RequestContext = mojom::blink::RequestContextType;
  using ResponseType = network::mojom::FetchResponseType;

  auto make_empty_opaque_204 = [](bool include_credentials) {
    ResourceResponse response(KURL("https://analytics.example/g/collect"));
    response.SetHttpStatusCode(204);
    response.SetExpectedContentLength(-1);
    response.SetType(ResponseType::kOpaque);
    response.SetTimingAllowPassed(false);
    response.SetRequestIncludeCredentials(include_credentials);
    response.SetHttpHeaderField(AtomicString("Cache-Control"),
                                AtomicString("no-store"));
    return response;
  };

  auto make_empty_opaque_200 = [](bool include_credentials) {
    ResourceResponse response(KURL("https://ads.example/ccm/collect"));
    response.SetHttpStatusCode(200);
    response.SetExpectedContentLength(0);
    response.SetType(ResponseType::kOpaque);
    response.SetTimingAllowPassed(false);
    response.SetRequestIncludeCredentials(include_credentials);
    response.SetHttpHeaderField(AtomicString("Cache-Control"),
                                AtomicString("no-store"));
    response.SetHttpHeaderField(AtomicString("Content-Length"),
                                AtomicString("0"));
    return response;
  };

  ResourceResponse r_204_cred = make_empty_opaque_204(true);
  ResourceResponse r_204_omit = make_empty_opaque_204(false);
  ResourceResponse r_200_cl0 = make_empty_opaque_200(true);

  EXPECT_EQ(ThreadableLoader::ClassifyCCNSResponseForTesting(
                RequestContext::FETCH, r_204_cred),
            Classification::kOpaqueFetchEmptyNoTAOCredentialed);
  EXPECT_EQ(ThreadableLoader::ClassifyCCNSResponseForTesting(
                RequestContext::FETCH, r_204_omit),
            Classification::kOpaqueFetchEmptyNoTAOUncredentialed);
  EXPECT_EQ(ThreadableLoader::ClassifyCCNSResponseForTesting(
                RequestContext::FETCH, r_200_cl0),
            Classification::kOpaqueFetchEmptyNoTAOCredentialed);

  // Non-FETCH `ThreadableLoader` callers must never be classified as fetch
  // (guards DedicatedWorker `importScripts()`, `<video>`/`<audio>`, icons,
  // and XHR).
  for (RequestContext non_fetch_context :
       {RequestContext::SCRIPT, RequestContext::VIDEO, RequestContext::AUDIO,
        RequestContext::IMAGE, RequestContext::XML_HTTP_REQUEST}) {
    EXPECT_EQ(ThreadableLoader::ClassifyCCNSResponseForTesting(
                  non_fetch_context, r_204_omit),
              Classification::kNonFetchContext);
  }

  // Same-origin (`kBasic`) and CORS (`kCors`) 204 responses must be rejected.
  ResourceResponse r_basic_204 = make_empty_opaque_204(false);
  r_basic_204.SetType(ResponseType::kBasic);
  EXPECT_EQ(ThreadableLoader::ClassifyCCNSResponseForTesting(
                RequestContext::FETCH, r_basic_204),
            Classification::kNonOpaqueFetchEmpty);

  ResourceResponse r_cors_204 = make_empty_opaque_204(false);
  r_cors_204.SetType(ResponseType::kCors);
  EXPECT_EQ(ThreadableLoader::ClassifyCCNSResponseForTesting(
                RequestContext::FETCH, r_cors_204),
            Classification::kNonOpaqueFetchEmpty);

  ResourceResponse r_basic_nonempty = make_empty_opaque_200(false);
  r_basic_nonempty.SetType(ResponseType::kBasic);
  r_basic_nonempty.SetExpectedContentLength(12);
  r_basic_nonempty.SetHttpHeaderField(AtomicString("Content-Length"),
                                      AtomicString("12"));
  EXPECT_EQ(ThreadableLoader::ClassifyCCNSResponseForTesting(
                RequestContext::FETCH, r_basic_nonempty),
            Classification::kNonOpaqueFetchNonEmpty);

  // `Timing-Allow-Origin` passed exposes `Server-Timing` and body sizes.
  ResourceResponse r_tao = make_empty_opaque_204(false);
  r_tao.SetTimingAllowPassed(true);
  EXPECT_EQ(ThreadableLoader::ClassifyCCNSResponseForTesting(
                RequestContext::FETCH, r_tao),
            Classification::kOpaqueFetchEmptyWithTimingAllow);

  // Non-empty, unknown-length, default-0 without `Content-Length`, chunked,
  // and Service Worker responses fail closed.
  ResourceResponse r_nonempty = make_empty_opaque_200(false);
  r_nonempty.SetExpectedContentLength(64);
  r_nonempty.SetHttpHeaderField(AtomicString("Content-Length"),
                                AtomicString("64"));
  EXPECT_EQ(ThreadableLoader::ClassifyCCNSResponseForTesting(
                RequestContext::FETCH, r_nonempty),
            Classification::kOpaqueFetchNonEmpty);

  ResourceResponse r_unknown_len = make_empty_opaque_200(false);
  r_unknown_len.SetExpectedContentLength(-1);
  r_unknown_len.ClearHttpHeaderField(AtomicString("Content-Length"));
  EXPECT_EQ(ThreadableLoader::ClassifyCCNSResponseForTesting(
                RequestContext::FETCH, r_unknown_len),
            Classification::kOpaqueFetchNonEmpty);

  // Default-initialized `expected_content_length_ == 0` without an explicit
  // `Content-Length` header must fail closed.
  ResourceResponse r_default_zero(KURL("https://ads.example/synthetic"));
  r_default_zero.SetHttpStatusCode(200);
  r_default_zero.SetType(ResponseType::kOpaque);
  EXPECT_EQ(ThreadableLoader::ClassifyCCNSResponseForTesting(
                RequestContext::FETCH, r_default_zero),
            Classification::kOpaqueFetchNonEmpty);

  // `Transfer-Encoding: chunked` overrides `Content-Length: 0`.
  ResourceResponse r_chunked_cl0 = make_empty_opaque_200(false);
  r_chunked_cl0.SetHttpHeaderField(AtomicString("Transfer-Encoding"),
                                   AtomicString("chunked"));
  EXPECT_EQ(ThreadableLoader::ClassifyCCNSResponseForTesting(
                RequestContext::FETCH, r_chunked_cl0),
            Classification::kOpaqueFetchNonEmpty);

  // Service Worker responses fail closed.
  ResourceResponse r_sw_204 = make_empty_opaque_204(false);
  r_sw_204.SetWasFetchedViaServiceWorker(true);
  EXPECT_EQ(ThreadableLoader::ClassifyCCNSResponseForTesting(
                RequestContext::FETCH, r_sw_204),
            Classification::kOpaqueFetchNonEmpty);
}

TEST(ThreadableLoaderCCNSTest, ShouldExemptEmptyOpaqueFetchForCCNS) {
  test::TaskEnvironment task_environment;
  using RequestContext = mojom::blink::RequestContextType;
  using ResponseType = network::mojom::FetchResponseType;

  auto make_empty_opaque_204 = [](bool include_credentials) {
    ResourceResponse response(KURL("https://analytics.example/g/collect"));
    response.SetHttpStatusCode(204);
    response.SetExpectedContentLength(-1);
    response.SetType(ResponseType::kOpaque);
    response.SetTimingAllowPassed(false);
    response.SetRequestIncludeCredentials(include_credentials);
    response.SetHttpHeaderField(AtomicString("Cache-Control"),
                                AtomicString("no-store"));
    return response;
  };

  auto make_empty_opaque_200 = [](bool include_credentials) {
    ResourceResponse response(KURL("https://ads.example/ccm/collect"));
    response.SetHttpStatusCode(200);
    response.SetExpectedContentLength(0);
    response.SetType(ResponseType::kOpaque);
    response.SetTimingAllowPassed(false);
    response.SetRequestIncludeCredentials(include_credentials);
    response.SetHttpHeaderField(AtomicString("Cache-Control"),
                                AtomicString("no-store"));
    response.SetHttpHeaderField(AtomicString("Content-Length"),
                                AtomicString("0"));
    return response;
  };

  // Feature disabled (default): never exempt.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        features::kBackForwardCacheCCNSExemptEmptyOpaqueFetch);
    EXPECT_FALSE(
        ThreadableLoader::ShouldExemptEmptyOpaqueFetchForCCNSForTesting(
            RequestContext::FETCH, make_empty_opaque_204(false)));
    EXPECT_FALSE(
        ThreadableLoader::ShouldExemptEmptyOpaqueFetchForCCNSForTesting(
            RequestContext::FETCH, make_empty_opaque_200(true)));
  }

  // Feature enabled: exempts empty opaque `fetch()` regardless of credentials.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        features::kBackForwardCacheCCNSExemptEmptyOpaqueFetch);
    EXPECT_TRUE(ThreadableLoader::ShouldExemptEmptyOpaqueFetchForCCNSForTesting(
        RequestContext::FETCH, make_empty_opaque_204(true)));
    EXPECT_TRUE(ThreadableLoader::ShouldExemptEmptyOpaqueFetchForCCNSForTesting(
        RequestContext::FETCH, make_empty_opaque_204(false)));
    EXPECT_TRUE(ThreadableLoader::ShouldExemptEmptyOpaqueFetchForCCNSForTesting(
        RequestContext::FETCH, make_empty_opaque_200(true)));
    EXPECT_TRUE(ThreadableLoader::ShouldExemptEmptyOpaqueFetchForCCNSForTesting(
        RequestContext::FETCH, make_empty_opaque_200(false)));

    // Guards still reject non-FETCH, TAO, non-opaque, and non-empty responses.
    EXPECT_FALSE(
        ThreadableLoader::ShouldExemptEmptyOpaqueFetchForCCNSForTesting(
            RequestContext::SCRIPT, make_empty_opaque_204(false)));
    ResourceResponse r_tao = make_empty_opaque_204(false);
    r_tao.SetTimingAllowPassed(true);
    EXPECT_FALSE(
        ThreadableLoader::ShouldExemptEmptyOpaqueFetchForCCNSForTesting(
            RequestContext::FETCH, r_tao));
    ResourceResponse r_cors = make_empty_opaque_204(false);
    r_cors.SetType(ResponseType::kCors);
    EXPECT_FALSE(
        ThreadableLoader::ShouldExemptEmptyOpaqueFetchForCCNSForTesting(
            RequestContext::FETCH, r_cors));
  }
}

TEST_F(ThreadableLoaderTest, RecordsCCNSResponseClassificationHistogram) {
  base::HistogramTester histogram_tester;
  KURL ccns_url("http://example.com/ccns-no-body");
  WebURLResponse response(ccns_url);
  response.SetHttpStatusCode(204);
  response.SetExpectedContentLength(-1);
  response.AddHttpHeaderField("Cache-Control", "no-store");
  url_test_helpers::RegisterMockedURLLoadWithCustomResponse(
      ccns_url, test::CoreTestDataPath(kFileName), response);

  CreateLoader();
  EXPECT_CALL(*Client(), DidReceiveResponse(_, _));
  EXPECT_CALL(*Client(), DidReceiveData(_)).Times(testing::AnyNumber());
  EXPECT_CALL(*Client(), DidFinishLoading(_));

  // `StartLoader` uses `RequestContextType::OBJECT`, which should record
  // `kNonFetchContext`.
  StartLoader(ccns_url);
  ServeRequests();

  histogram_tester.ExpectUniqueSample(
      "BackForwardCache.CCNS.JSNetworkRequestResponseClassification",
      ThreadableLoader::CCNSResponseClassification::kNonFetchContext, 1);
}

}  // namespace
}  // namespace blink
