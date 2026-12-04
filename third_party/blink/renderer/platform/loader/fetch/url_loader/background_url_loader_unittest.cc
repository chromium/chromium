// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/loader/fetch/url_loader/background_url_loader.h"

#include <atomic>
#include <string_view>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/ref_counted_memory.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/strings/string_view_util.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/threading/thread_restrictions.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/data_pipe_utils.h"
#include "net/base/net_errors.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/navigation/renderer_eviction_reason.mojom-blink.h"
#include "third_party/blink/public/platform/resource_load_info_notifier_wrapper.h"
#include "third_party/blink/public/platform/web_background_resource_fetch_assets.h"
#include "third_party/blink/public/platform/web_runtime_features.h"
#include "third_party/blink/public/platform/web_url_error.h"
#include "third_party/blink/public/platform/web_url_response.h"
#include "third_party/blink/renderer/platform/back_forward_cache_buffer_limit_tracker.h"
#include "third_party/blink/renderer/platform/loader/fetch/back_forward_cache_loader_helper.h"
#include "third_party/blink/renderer/platform/loader/fetch/background_code_cache_host.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_loader_options.h"
#include "third_party/blink/renderer/platform/loader/fetch/url_loader/background_response_processor.h"
#include "third_party/blink/renderer/platform/loader/fetch/url_loader/url_loader_client.h"
#include "third_party/blink/renderer/platform/loader/testing/fake_background_resource_fetch_assets.h"
#include "third_party/blink/renderer/platform/loader/testing/fake_url_loader_factory_for_background_thread.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/scheduler/test/fake_task_runner.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/weborigin/scheme_registry.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "url/gurl.h"

namespace blink {

namespace {

constexpr char kTestURL[] = "http://example.com/";
constexpr char kRedirectedURL[] = "http://example.com/redirected";
constexpr int kMaxBufferedBytesPerProcess = 1000;
constexpr std::string kTestBodyString = "test data.";

using MaybeStartFunction =
    CrossThreadOnceFunction<bool(network::mojom::URLResponseHeadPtr&,
                                 mojo::ScopedDataPipeConsumerHandle&,
                                 std::optional<mojo_base::BigBuffer>&,
                                 scoped_refptr<base::SingleThreadTaskRunner>,
                                 scoped_refptr<base::SequencedTaskRunner>,
                                 BackgroundResponseProcessor::Client*)>;

class BackgroundResponseProcessorTestUtil
    : public ThreadSafeRefCounted<BackgroundResponseProcessorTestUtil> {
 public:
  BackgroundResponseProcessorTestUtil() = default;

  BackgroundResponseProcessorTestUtil(
      const BackgroundResponseProcessorTestUtil&) = delete;
  BackgroundResponseProcessorTestUtil& operator=(
      const BackgroundResponseProcessorTestUtil&) = delete;

  void SetSyncReturnFalse() {
    result_of_maybe_start_processing_response_ = false;
  }
  void SetExpectNotReached() {
    expect_maybe_start_processing_response_not_called_ = true;
  }

  std::unique_ptr<BackgroundResponseProcessorFactory> CreateProcessorFactory() {
    return std::make_unique<DummyProcessorFactory>(this);
  }
  bool MaybeStartProcessingResponse(
      network::mojom::URLResponseHeadPtr& head,
      mojo::ScopedDataPipeConsumerHandle& body,
      std::optional<mojo_base::BigBuffer>& cached_metadata_buffer,
      scoped_refptr<base::SequencedTaskRunner> background_task_runner,
      BackgroundResponseProcessor::Client* client) {
    CHECK(!expect_maybe_start_processing_response_not_called_);
    response_received_ = true;
    if (result_of_maybe_start_processing_response_) {
      head_ = std::move(head);
      body_ = std::move(body);
      cached_metadata_buffer_ = std::move(cached_metadata_buffer);
      background_task_runner_ = std::move(background_task_runner);
      client_ = std::move(client);
    }
    run_loop_.Quit();
    return result_of_maybe_start_processing_response_;
  }
  void OnProcessorDeleted() {
    client_ = nullptr;
    if (background_task_runner_) {
      CHECK(background_task_runner_->RunsTasksInCurrentSequence());
    }
    processor_deleted_ = true;
  }

  void WaitUntilMaybeStartProcessingResponse() { run_loop_.Run(); }

  bool response_received() const { return response_received_; }
  network::mojom::URLResponseHeadPtr& head() { return head_; }
  mojo::ScopedDataPipeConsumerHandle& body() { return body_; }
  std::optional<mojo_base::BigBuffer>& cached_metadata_buffer() {
    return cached_metadata_buffer_;
  }
  scoped_refptr<base::SequencedTaskRunner>& background_task_runner() {
    return background_task_runner_;
  }
  BackgroundResponseProcessor::Client* client() { return client_; }
  bool processor_deleted() const { return processor_deleted_; }

 private:
  class DummyProcessor final : public BackgroundResponseProcessor {
   public:
    explicit DummyProcessor(
        scoped_refptr<BackgroundResponseProcessorTestUtil> test_util)
        : test_util_(std::move(test_util)) {}

    DummyProcessor(const DummyProcessor&) = delete;
    DummyProcessor& operator=(const DummyProcessor&) = delete;
    ~DummyProcessor() override { test_util_->OnProcessorDeleted(); }

    bool MaybeStartProcessingResponse(
        network::mojom::URLResponseHeadPtr& head,
        mojo::ScopedDataPipeConsumerHandle& body,
        std::optional<mojo_base::BigBuffer>& cached_metadata_buffer,
        scoped_refptr<base::SequencedTaskRunner> background_task_runner,
        Client* client) override {
      return test_util_->MaybeStartProcessingResponse(
          head, body, cached_metadata_buffer, background_task_runner, client);
    }

   private:
    scoped_refptr<BackgroundResponseProcessorTestUtil> test_util_;
  };

  class DummyProcessorFactory final
      : public BackgroundResponseProcessorFactory {
   public:
    explicit DummyProcessorFactory(
        scoped_refptr<BackgroundResponseProcessorTestUtil> test_util)
        : test_util_(std::move(test_util)) {}

    DummyProcessorFactory(const DummyProcessorFactory&) = delete;
    DummyProcessorFactory& operator=(const DummyProcessorFactory&) = delete;
    ~DummyProcessorFactory() override = default;

    std::unique_ptr<BackgroundResponseProcessor> Create() && override {
      return std::make_unique<DummyProcessor>(std::move(test_util_));
    }
    scoped_refptr<BackgroundResponseProcessorTestUtil> test_util_;
  };

  friend class ThreadSafeRefCounted<BackgroundResponseProcessorTestUtil>;
  ~BackgroundResponseProcessorTestUtil() = default;

  bool result_of_maybe_start_processing_response_ = true;
  bool expect_maybe_start_processing_response_not_called_ = false;

  network::mojom::URLResponseHeadPtr head_;
  mojo::ScopedDataPipeConsumerHandle body_;
  std::optional<mojo_base::BigBuffer> cached_metadata_buffer_;
  scoped_refptr<base::SequencedTaskRunner> background_task_runner_;
  raw_ptr<BackgroundResponseProcessor::Client> client_;
  bool response_received_ = false;
  bool processor_deleted_ = false;

  base::RunLoop run_loop_;
};

mojo::ScopedDataPipeConsumerHandle CreateDataPipeConsumerHandleFilledWithString(
    const std::string& string) {
  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  CHECK_EQ(mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle),
           MOJO_RESULT_OK);
  CHECK(mojo::BlockingCopyFromString(string, producer_handle));
  return consumer_handle;
}

mojo::ScopedDataPipeConsumerHandle CreateTestBody() {
  return CreateDataPipeConsumerHandleFilledWithString(kTestBodyString);
}

SegmentedBuffer CreateTestBodyRawData() {
  SegmentedBuffer result;
  result.Append(kTestBodyString);
  return result;
}

mojo_base::BigBuffer CreateTestCachedMetaData() {
  return mojo_base::BigBuffer(std::vector<uint8_t>({1, 2, 3, 4, 5}));
}

std::unique_ptr<network::ResourceRequest> CreateTestRequest() {
  auto request = std::make_unique<network::ResourceRequest>();
  request->url = GURL(kTestURL);
  return request;
}

network::mojom::URLResponseHeadPtr CreateTestResponse() {
  auto response = network::mojom::URLResponseHead::New();
  response->headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
  response->mime_type = "text/html";
  return response;
}

class FakeBackForwardCacheLoaderHelper final
    : public BackForwardCacheLoaderHelper {
 public:
  FakeBackForwardCacheLoaderHelper() = default;
  ~FakeBackForwardCacheLoaderHelper() = default;

  void EvictFromBackForwardCache(
      mojom::blink::RendererEvictionReason reason) override {
    evicted_reason_ = reason;
  }
  void Detach() override {}
  void Trace(Visitor* visitor) const override {
    BackForwardCacheLoaderHelper::Trace(visitor);
  }

  const std::optional<mojom::blink::RendererEvictionReason>& evicted_reason()
      const {
    return evicted_reason_;
  }

 private:
  std::optional<mojom::blink::RendererEvictionReason> evicted_reason_;
};

class FakeURLLoaderClient : public URLLoaderClient {
 public:
  explicit FakeURLLoaderClient(
      scoped_refptr<base::SingleThreadTaskRunner> unfreezable_task_runner)
      : unfreezable_task_runner_(std::move(unfreezable_task_runner)) {}

  FakeURLLoaderClient(const FakeURLLoaderClient&) = delete;
  FakeURLLoaderClient& operator=(const FakeURLLoaderClient&) = delete;

  ~FakeURLLoaderClient() override = default;

  using WillFollowRedirectCallback =
      base::OnceCallback<bool(const WebURL& new_url)>;
  void AddWillFollowRedirectCallback(
      WillFollowRedirectCallback will_follow_callback) {
    will_follow_callbacks_.push_back(std::move(will_follow_callback));
  }

  // URLLoaderClient implementation:
  bool WillFollowRedirect(const WebURL& new_url,
                          const net::SiteForCookies& new_site_for_cookies,
                          const WebString& new_referrer,
                          network::mojom::ReferrerPolicy new_referrer_policy,
                          const WebString& new_method,
                          const WebURLResponse& passed_redirect_response,
                          bool& report_raw_headers,
                          std::vector<std::string>*,
                          net::HttpRequestHeaders&,
                          bool insecure_scheme_was_upgraded) override {
    DCHECK(unfreezable_task_runner_->BelongsToCurrentThread());
    DCHECK(!will_follow_callbacks_.empty());
    WillFollowRedirectCallback will_follow_callback =
        std::move(will_follow_callbacks_.front());
    will_follow_callbacks_.pop_front();
    return std::move(will_follow_callback).Run(new_url);
  }
  void DidSendData(uint64_t bytes_sent,
                   uint64_t total_bytes_to_be_sent) override {
    NOTREACHED();
  }
  void DidReceiveResponse(
      const WebURLResponse& response,
      std::variant<mojo::ScopedDataPipeConsumerHandle, SegmentedBuffer> body,
      std::optional<mojo_base::BigBuffer> cached_metadata) override {
    DCHECK(unfreezable_task_runner_->BelongsToCurrentThread());
    DCHECK(!response_);
    DCHECK(!response_body_handle_);
    CHECK(response_body_buffer_.empty());
    response_ = response;
    cached_metadata_ = std::move(cached_metadata);
    if (std::holds_alternative<mojo::ScopedDataPipeConsumerHandle>(body)) {
      response_body_handle_ =
          std::move(std::get<mojo::ScopedDataPipeConsumerHandle>(body));
    } else {
      response_body_buffer_ = std::move(std::get<SegmentedBuffer>(body));
    }
  }
  void DidReceiveTransferSizeUpdate(int transfer_size_diff) override {
    DCHECK(unfreezable_task_runner_->BelongsToCurrentThread());
    transfer_size_diffs_.push_back(transfer_size_diff);
  }
  void DidFinishLoading(base::TimeTicks finish_time,
                        int64_t total_encoded_data_length,
                        uint64_t total_encoded_body_length,
                        int64_t total_decoded_body_length) override {
    DCHECK(unfreezable_task_runner_->BelongsToCurrentThread());
    did_finish_ = true;
  }
  void DidFail(const WebURLError& error,
               base::TimeTicks finish_time,
               int64_t total_encoded_data_length,
               uint64_t total_encoded_body_length,
               int64_t total_decoded_body_length) override {
    DCHECK(unfreezable_task_runner_->BelongsToCurrentThread());
    EXPECT_FALSE(did_finish_);
    error_ = error;
  }

  const std::optional<WebURLResponse>& response() const { return response_; }
  const std::optional<mojo_base::BigBuffer>& cached_metadata() const {
    return cached_metadata_;
  }
  const mojo::ScopedDataPipeConsumerHandle& response_body_handle() const {
    return response_body_handle_;
  }
  const SegmentedBuffer& response_body_buffer() const {
    return response_body_buffer_;
  }
  const std::vector<int>& transfer_size_diffs() const {
    return transfer_size_diffs_;
  }
  bool did_finish() const { return did_finish_; }
  const std::optional<WebURLError>& error() const { return error_; }

 private:
  scoped_refptr<base::SingleThreadTaskRunner> unfreezable_task_runner_;

  std::deque<WillFollowRedirectCallback> will_follow_callbacks_;

  std::optional<WebURLResponse> response_;
  std::optional<mojo_base::BigBuffer> cached_metadata_;
  mojo::ScopedDataPipeConsumerHandle response_body_handle_;
  SegmentedBuffer response_body_buffer_;
  std::vector<int> transfer_size_diffs_;
  bool did_finish_ = false;
  std::optional<WebURLError> error_;
};

struct PriorityInfo {
  net::RequestPriority priority;
  int32_t intra_priority_value;
};

class FakeURLLoader : public network::mojom::URLLoader {
 public:
  explicit FakeURLLoader(
      mojo::PendingReceiver<network::mojom::URLLoader> pending_receiver)
      : receiver_(this, std::move(pending_receiver)) {}
  FakeURLLoader(const FakeURLLoader&) = delete;
  FakeURLLoader& operator=(const FakeURLLoader&) = delete;
  ~FakeURLLoader() override = default;

  // network::mojom::URLLoader implementation:
  void FollowRedirect(
      network::HttpRequestHeadersUpdateParams headers_update_params,
      const std::optional<GURL>& new_url) override {
    follow_redirect_called_ = true;
  }
  void SetPriority(net::RequestPriority priority,
                   int32_t intra_priority_value) override {
    set_priority_log_.push_back(PriorityInfo{
        .priority = priority, .intra_priority_value = intra_priority_value});
  }

  bool follow_redirect_called() const { return follow_redirect_called_; }
  const std::vector<PriorityInfo>& set_priority_log() const {
    return set_priority_log_;
  }

  void set_disconnect_handler(base::OnceClosure handler) {
    receiver_.set_disconnect_handler(std::move(handler));
  }

 private:
  bool follow_redirect_called_ = false;
  std::vector<PriorityInfo> set_priority_log_;
  mojo::Receiver<network::mojom::URLLoader> receiver_;
};

// Sets up the message sender override for the unit test.
class BackgroundResourceFecherTest : public testing::Test {
 public:
  explicit BackgroundResourceFecherTest()
      : unfreezable_task_runner_(
            base::MakeRefCounted<scheduler::FakeTaskRunner>()) {}

  BackgroundResourceFecherTest(const BackgroundResourceFecherTest&) = delete;
  BackgroundResourceFecherTest& operator=(const BackgroundResourceFecherTest&) =
      delete;
  ~BackgroundResourceFecherTest() override = default;

  // testing::Test implementation:
  void SetUp() override {
    background_task_runner_ =
        base::ThreadPool::CreateSingleThreadTaskRunner({});
    WebRuntimeFeatures::EnableBackForwardCache(true);
    feature_list_.InitAndEnableFeature(
        blink::features::kLoadingTasksUnfreezable);
    previous_max_buffered_bytes_per_process_ =
        BackForwardCacheBufferLimitTracker::Get()
            .SetMaxBufferedBytesPerProcessForTesting(
                kMaxBufferedBytesPerProcess);
    bfcache_loader_helper_ =
        MakeGarbageCollected<FakeBackForwardCacheLoaderHelper>();
  }
  void TearDown() override {
    // Need to run tasks to avoid memory leak.
    task_environment_.RunUntilIdle();
    unfreezable_task_runner_->RunUntilIdle();
    const size_t remaining = BackForwardCacheBufferLimitTracker::Get()
                                 .total_bytes_buffered_for_testing();
    if (!HasFailure()) {
      EXPECT_EQ(0u, remaining);
    }
    BackForwardCacheBufferLimitTracker::Get().ResetForTesting();
    BackForwardCacheBufferLimitTracker::Get()
        .SetMaxBufferedBytesPerProcessForTesting(
            previous_max_buffered_bytes_per_process_);
  }

 protected:
  class TestPlatformForRedirects final : public TestingPlatformSupport {
   public:
    bool IsRedirectSafe(
        const GURL& from_url,
        const GURL& to_url,
        const std::optional<url::Origin>& request_initiator) override {
      return true;
    }
    scoped_refptr<base::RefCountedMemory> GetDataResourceBytes(
        int resource_id) override {
      get_data_resource_bytes_count_.fetch_add(1, std::memory_order_relaxed);
      return resource_data_;
    }
    std::optional<int> GetWebUIBundledCodeCacheResourceId(
        const GURL& resource_url) override {
      return resource_url == webui_bundled_code_cache_url_
                 ? std::optional<int>(1)
                 : std::nullopt;
    }

    void set_webui_bundled_code_cache_url(const GURL& url) {
      webui_bundled_code_cache_url_ = url;
    }
    int get_data_resource_bytes_count() const {
      return get_data_resource_bytes_count_.load(std::memory_order_relaxed);
    }

   private:
    GURL webui_bundled_code_cache_url_;
    scoped_refptr<base::RefCountedMemory> resource_data_ =
        base::MakeRefCounted<base::RefCountedBytes>(
            std::vector<uint8_t>{1, 2, 3});
    std::atomic<int> get_data_resource_bytes_count_{0};
  };

  std::unique_ptr<BackgroundURLLoader> CreateBackgroundURLLoaderAndStart(
      std::unique_ptr<network::ResourceRequest> request,
      URLLoaderClient* url_loader_client,
      std::unique_ptr<BackgroundResponseProcessorFactory>
          background_processor_factory = nullptr,
      bool should_fetch_code_cache = true,
      scoped_refptr<base::SingleThreadTaskRunner> unfreezable_task_runner =
          nullptr) {
    base::RunLoop run_loop;
    scoped_refptr<WebBackgroundResourceFetchAssets>
        background_resource_fetch_assets =
            base::MakeRefCounted<FakeBackgroundResourceFetchAssets>(
                background_task_runner_,
                base::BindLambdaForTesting(
                    [&](mojo::PendingReceiver<network::mojom::URLLoader> loader,
                        mojo::PendingRemote<network::mojom::URLLoaderClient>
                            client) {
                      DCHECK(background_task_runner_
                                 ->RunsTasksInCurrentSequence());
                      loader_pending_receiver_ = std::move(loader);
                      loader_client_pending_remote_ = std::move(client);
                      run_loop.Quit();
                    }));
    std::unique_ptr<BackgroundURLLoader> background_url_loader =
        std::make_unique<BackgroundURLLoader>(
            std::move(background_resource_fetch_assets),
            /*cors_exempt_header_list=*/Vector<String>(),
            unfreezable_task_runner ? std::move(unfreezable_task_runner)
                                    : unfreezable_task_runner_,
            bfcache_loader_helper_,
            /*background_code_cache_host=*/nullptr);

    CHECK(background_url_loader->CanHandleResponseOnBackground());
    if (background_processor_factory) {
      background_url_loader->SetBackgroundResponseProcessorFactory(
          std::move(background_processor_factory));
    }
    background_url_loader->LoadAsynchronously(
        std::move(request), SecurityOrigin::Create(KURL(kTestURL)),
        /*no_mime_sniffing=*/false,
        std::make_unique<ResourceLoadInfoNotifierWrapper>(
            /*resource_load_info_notifier=*/nullptr),
        /*code_cache_host=*/nullptr, should_fetch_code_cache,
        url_loader_client);
    run_loop.Run();
    return background_url_loader;
  }

  mojo::PendingReceiver<network::mojom::URLLoader> loader_pending_receiver_;
  mojo::PendingRemote<network::mojom::URLLoaderClient>
      loader_client_pending_remote_;

  scoped_refptr<base::SequencedTaskRunner> background_task_runner_;
  scoped_refptr<scheduler::FakeTaskRunner> unfreezable_task_runner_;
  base::test::TaskEnvironment task_environment_;
  Persistent<FakeBackForwardCacheLoaderHelper> bfcache_loader_helper_;
  ScopedTestingPlatformSupport<TestPlatformForRedirects> platform_;

 private:
  base::test::ScopedFeatureList feature_list_;
  size_t previous_max_buffered_bytes_per_process_ = 0;
};

class BackgroundURLLoaderCanHandleRequestTest : public testing::Test {
 protected:
  void EnableWebUISupport() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        features::kBackgroundResourceFetch,
        {{"BackgroundResourceFetchSupportsWebUI", "true"}});
  }

  void SetWebUIBundledCodeCacheURL(const GURL& url) {
    platform_->set_webui_bundled_code_cache_url(url);
  }

 private:
  class TestPlatform final : public TestingPlatformSupport {
   public:
    std::optional<int> GetWebUIBundledCodeCacheResourceId(
        const GURL& resource_url) override {
      return resource_url == webui_bundled_code_cache_url_
                 ? std::optional<int>(1)
                 : std::nullopt;
    }
    void set_webui_bundled_code_cache_url(const GURL& url) {
      webui_bundled_code_cache_url_ = url;
    }

   private:
    GURL webui_bundled_code_cache_url_;
  };

  base::test::ScopedFeatureList scoped_feature_list_;
  base::test::TaskEnvironment task_environment_;
  ScopedTestingPlatformSupport<TestPlatform> platform_;
};

TEST_F(BackgroundURLLoaderCanHandleRequestTest,
       CanHandleRequestForWebUIScheme) {
  EnableWebUISupport();
  const char kWebUIScheme[] = "webui-test";
  SchemeRegistry::RegisterURLSchemeAsWebUIForTest(kWebUIScheme);

  network::ResourceRequest request;
  request.url = GURL(std::string(kWebUIScheme) + "://host/resource.js");

  EXPECT_TRUE(BackgroundURLLoader::CanHandleRequest(
      request, ResourceLoaderOptions(/*world=*/nullptr),
      /*is_prefech_only_document=*/false));

  SchemeRegistry::RemoveURLSchemeAsWebUIForTest(kWebUIScheme);
}

// WebUI support is gated behind the `BackgroundResourceFetchSupportsWebUI`
// param. With the param disabled, WebUI scheme requests are not handled by the
// background loader.
TEST_F(BackgroundURLLoaderCanHandleRequestTest,
       CannotHandleRequestForWebUISchemeWhenParamDisabled) {
  const char kWebUIScheme[] = "webui-test";
  SchemeRegistry::RegisterURLSchemeAsWebUIForTest(kWebUIScheme);

  network::ResourceRequest request;
  request.url = GURL(std::string(kWebUIScheme) + "://host/resource.js");

  EXPECT_FALSE(BackgroundURLLoader::CanHandleRequest(
      request, ResourceLoaderOptions(/*world=*/nullptr),
      /*is_prefech_only_document=*/false));

  SchemeRegistry::RemoveURLSchemeAsWebUIForTest(kWebUIScheme);
}

TEST_F(BackgroundURLLoaderCanHandleRequestTest,
       CanHandleRequestForWebUIUntrustedScheme) {
  EnableWebUISupport();
  network::ResourceRequest request;
  request.url = GURL("chrome-untrusted://host/resource.js");

  EXPECT_TRUE(BackgroundURLLoader::CanHandleRequest(
      request, ResourceLoaderOptions(/*world=*/nullptr),
      /*is_prefech_only_document=*/false));
}

TEST_F(BackgroundURLLoaderCanHandleRequestTest,
       CannotHandleRequestForNonWebUIScheme) {
  network::ResourceRequest request;
  request.url = GURL("ftp://host/resource.js");

  EXPECT_FALSE(BackgroundURLLoader::CanHandleRequest(
      request, ResourceLoaderOptions(/*world=*/nullptr),
      /*is_prefech_only_document=*/false));
}

// A WebUI request that would be serviced from the WebUI bundled code cache must
// not use the background loader: that static code cache is only serviced on the
// main-thread loading path.
TEST_F(BackgroundURLLoaderCanHandleRequestTest,
       CannotHandleRequestForWebUIBundledCodeCache) {
  EnableWebUISupport();
  const char kWebUIScheme[] = "webui-test";
  const GURL kUrl("webui-test://host/resource.js");
  SchemeRegistry::RegisterURLSchemeAsWebUIForTest(kWebUIScheme);
  SchemeRegistry::RegisterURLSchemeAsWebUIBundledBytecodeForTest(kWebUIScheme);
  SetWebUIBundledCodeCacheURL(kUrl);

  network::ResourceRequest request;
  request.url = kUrl;

  EXPECT_FALSE(BackgroundURLLoader::CanHandleRequest(
      request, ResourceLoaderOptions(/*world=*/nullptr),
      /*is_prefech_only_document=*/false));

  SchemeRegistry::RemoveURLSchemeAsWebUIBundledBytecodeForTest(kWebUIScheme);
  SchemeRegistry::RemoveURLSchemeAsWebUIForTest(kWebUIScheme);
}

TEST_F(BackgroundResourceFecherTest, SimpleRequest) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  auto background_url_loader =
      CreateBackgroundURLLoaderAndStart(CreateTestRequest(), &client);

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(
      CreateTestResponse(), CreateTestBody(), CreateTestCachedMetaData());

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(client.response());
  EXPECT_FALSE(client.cached_metadata());
  EXPECT_FALSE(client.response_body_handle());
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_TRUE(client.response());
  EXPECT_TRUE(client.cached_metadata());
  EXPECT_TRUE(client.response_body_handle());

  loader_client_remote->OnTransferSizeUpdated(10);
  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(client.transfer_size_diffs().empty());
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_THAT(client.transfer_size_diffs(), testing::ElementsAreArray({10}));

  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(client.did_finish());
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_TRUE(client.did_finish());

  EXPECT_FALSE(client.error());
}

TEST_F(BackgroundResourceFecherTest, FailedRequest) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  auto background_url_loader =
      CreateBackgroundURLLoaderAndStart(CreateTestRequest(), &client);

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));

  loader_client_remote->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_FAILED));

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(client.error());
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_TRUE(client.error());
}

TEST_F(BackgroundResourceFecherTest, Redirect) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  KURL redirected_url;
  client.AddWillFollowRedirectCallback(
      base::BindLambdaForTesting([&](const WebURL& new_url) {
        redirected_url = new_url;
        return true;
      }));
  auto background_url_loader =
      CreateBackgroundURLLoaderAndStart(CreateTestRequest(), &client);

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  FakeURLLoader loader(std::move(loader_pending_receiver_));

  net::RedirectInfo redirect_info;
  redirect_info.new_url = GURL(kRedirectedURL);

  loader_client_remote->OnReceiveRedirect(
      redirect_info, network::mojom::URLResponseHead::New());

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(redirected_url.IsEmpty());
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_EQ(KURL(kRedirectedURL), redirected_url);

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(loader.follow_redirect_called());

  loader_client_remote->OnReceiveResponse(CreateTestResponse(),
                                          CreateTestBody(),
                                          /*cached_metadata=*/std::nullopt);
  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));
  task_environment_.RunUntilIdle();
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_TRUE(client.response());
  EXPECT_TRUE(client.did_finish());
}

TEST_F(BackgroundResourceFecherTest, RedirectDoNotFollow) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  KURL redirected_url;
  auto background_url_loader =
      CreateBackgroundURLLoaderAndStart(CreateTestRequest(), &client);

  client.AddWillFollowRedirectCallback(
      base::BindLambdaForTesting([&](const WebURL& new_url) {
        redirected_url = new_url;
        background_url_loader.reset();
        return false;
      }));

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));

  net::RedirectInfo redirect_info;
  redirect_info.new_url = GURL(kRedirectedURL);

  loader_client_remote->OnReceiveRedirect(
      redirect_info, network::mojom::URLResponseHead::New());

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(redirected_url.IsEmpty());
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_EQ(KURL(kRedirectedURL), redirected_url);
}

TEST_F(BackgroundResourceFecherTest, RedirectAndCancelDoNotCrash) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  KURL redirected_url;
  client.AddWillFollowRedirectCallback(
      base::BindLambdaForTesting([&](const WebURL& new_url) {
        redirected_url = new_url;
        return true;
      }));
  auto background_url_loader =
      CreateBackgroundURLLoaderAndStart(CreateTestRequest(), &client);

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  FakeURLLoader loader(std::move(loader_pending_receiver_));

  net::RedirectInfo redirect_info;
  redirect_info.new_url = GURL(kRedirectedURL);

  loader_client_remote->OnReceiveRedirect(
      redirect_info, network::mojom::URLResponseHead::New());

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(redirected_url.IsEmpty());
  // Cancel the request before Context::OnReceivedRedirect() is called in
  // `unfreezable_task_runner_`.
  background_url_loader.reset();
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_TRUE(redirected_url.IsEmpty());
}

TEST_F(BackgroundResourceFecherTest, AbortWhileHandlingRedirectDoNotCrash) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  KURL redirected_url;
  client.AddWillFollowRedirectCallback(
      base::BindLambdaForTesting([&](const WebURL& new_url) {
        redirected_url = new_url;
        return true;
      }));
  auto background_url_loader =
      CreateBackgroundURLLoaderAndStart(CreateTestRequest(), &client);

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  FakeURLLoader loader(std::move(loader_pending_receiver_));

  net::RedirectInfo redirect_info;
  redirect_info.new_url = GURL(kRedirectedURL);

  loader_client_remote->OnReceiveRedirect(
      redirect_info, network::mojom::URLResponseHead::New());
  loader_client_remote->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_FAILED));

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(redirected_url.IsEmpty());
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_FALSE(redirected_url.IsEmpty());
  task_environment_.RunUntilIdle();
}

TEST_F(BackgroundResourceFecherTest, CancelSoonAfterStart) {
  base::WaitableEvent waitable_event(
      base::WaitableEvent::ResetPolicy::MANUAL,
      base::WaitableEvent::InitialState::NOT_SIGNALED);
  background_task_runner_->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
        waitable_event.Wait();
      }));

  scoped_refptr<WebBackgroundResourceFetchAssets>
      background_resource_fetch_assets =
          base::MakeRefCounted<FakeBackgroundResourceFetchAssets>(
              background_task_runner_,
              base::BindLambdaForTesting(
                  [&](mojo::PendingReceiver<network::mojom::URLLoader> loader,
                      mojo::PendingRemote<network::mojom::URLLoaderClient>
                          client) {
                    // CreateLoaderAndStart should not be called.
                    NOTREACHED();
                  }));
  std::unique_ptr<BackgroundURLLoader> background_url_loader =
      std::make_unique<BackgroundURLLoader>(
          std::move(background_resource_fetch_assets),
          /*cors_exempt_header_list=*/Vector<String>(),
          unfreezable_task_runner_,
          /*back_forward_cache_loader_helper=*/nullptr,
          /*background_code_cache_host*/ nullptr);
  FakeURLLoaderClient client(unfreezable_task_runner_);
  background_url_loader->LoadAsynchronously(
      CreateTestRequest(), SecurityOrigin::Create(KURL(kTestURL)),
      /*no_mime_sniffing=*/false,
      std::make_unique<ResourceLoadInfoNotifierWrapper>(
          /*resource_load_info_notifier=*/nullptr),
      /*code_cache_host=*/nullptr, /*should_fetch_code_cache=*/true, &client);

  background_url_loader.reset();
  waitable_event.Signal();
  task_environment_.RunUntilIdle();
}

TEST_F(BackgroundResourceFecherTest, CancelAfterStart) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  auto background_url_loader =
      CreateBackgroundURLLoaderAndStart(CreateTestRequest(), &client);

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  FakeURLLoader loader(std::move(loader_pending_receiver_));

  bool url_loader_client_dissconnected = false;
  bool url_loader_dissconnected = false;
  loader_client_remote.set_disconnect_handler(base::BindLambdaForTesting(
      [&]() { url_loader_client_dissconnected = true; }));
  loader.set_disconnect_handler(
      base::BindLambdaForTesting([&]() { url_loader_dissconnected = true; }));

  background_url_loader.reset();

  // Call RunUntilIdle() to call Mojo's disconnect handler.
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(url_loader_client_dissconnected);
  EXPECT_TRUE(url_loader_dissconnected);
}

TEST_F(BackgroundResourceFecherTest, CancelAfterReceiveResponse) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  auto background_url_loader =
      CreateBackgroundURLLoaderAndStart(CreateTestRequest(), &client);

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  FakeURLLoader loader(std::move(loader_pending_receiver_));

  bool url_loader_client_dissconnected = false;
  bool url_loader_dissconnected = false;
  loader_client_remote.set_disconnect_handler(base::BindLambdaForTesting(
      [&]() { url_loader_client_dissconnected = true; }));
  loader.set_disconnect_handler(
      base::BindLambdaForTesting([&]() { url_loader_dissconnected = true; }));

  loader_client_remote->OnReceiveResponse(CreateTestResponse(),
                                          CreateTestBody(),
                                          /*cached_metadata=*/std::nullopt);

  // Call RunUntilIdle() to call Mojo's disconnect handler.
  task_environment_.RunUntilIdle();

  background_url_loader.reset();

  // Call RunUntilIdle() to call Mojo's disconnect handler.
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(url_loader_client_dissconnected);
  EXPECT_TRUE(url_loader_dissconnected);

  // Flush all tasks posted to avoid memory leak.
  unfreezable_task_runner_->RunUntilIdle();
}

TEST_F(BackgroundResourceFecherTest, FreezeThenUnfreeze) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  auto background_url_loader =
      CreateBackgroundURLLoaderAndStart(CreateTestRequest(), &client);

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(
      CreateTestResponse(), CreateTestBody(), CreateTestCachedMetaData());
  loader_client_remote->OnTransferSizeUpdated(10);
  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();

  background_url_loader->Freeze(LoaderFreezeMode::kStrict);

  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_FALSE(client.response());
  EXPECT_FALSE(client.cached_metadata());
  EXPECT_FALSE(client.response_body_handle());
  EXPECT_FALSE(client.did_finish());

  background_url_loader->Freeze(LoaderFreezeMode::kNone);

  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_TRUE(client.response());
  EXPECT_TRUE(client.cached_metadata());
  EXPECT_TRUE(client.response_body_handle());
  EXPECT_TRUE(client.did_finish());
}

TEST_F(BackgroundResourceFecherTest, FreezeCancelThenUnfreeze) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  auto background_url_loader =
      CreateBackgroundURLLoaderAndStart(CreateTestRequest(), &client);

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(CreateTestResponse(),
                                          CreateTestBody(),
                                          /*cached_metadata=*/std::nullopt);
  loader_client_remote->OnTransferSizeUpdated(10);
  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();

  background_url_loader->Freeze(LoaderFreezeMode::kStrict);

  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_FALSE(client.response());
  EXPECT_FALSE(client.cached_metadata());
  EXPECT_FALSE(client.response_body_handle());
  EXPECT_FALSE(client.did_finish());

  background_url_loader->Freeze(LoaderFreezeMode::kNone);

  // Cancel the request.
  background_url_loader.reset();

  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_FALSE(client.response());
  EXPECT_FALSE(client.cached_metadata());
  EXPECT_FALSE(client.response_body_handle());
  EXPECT_FALSE(client.did_finish());
}

TEST_F(BackgroundResourceFecherTest, BufferIncomingFreezeAndResume) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  auto background_url_loader =
      CreateBackgroundURLLoaderAndStart(CreateTestRequest(), &client);

  background_url_loader->Freeze(LoaderFreezeMode::kBufferIncoming);

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(CreateTestResponse(),
                                          CreateTestBody(),
                                          /*cached_metadata=*/std::nullopt);
  loader_client_remote->OnTransferSizeUpdated(10);
  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();

  EXPECT_EQ(kTestBodyString.size(), BackForwardCacheBufferLimitTracker::Get()
                                        .total_bytes_buffered_for_testing());
  EXPECT_TRUE(
      BackForwardCacheBufferLimitTracker::Get().IsUnderPerProcessBufferLimit());

  // Methods of `bfcache_loader_helper_` must called at
  // `unfreezable_task_runner_`.
  EXPECT_FALSE(bfcache_loader_helper_->evicted_reason());
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_FALSE(bfcache_loader_helper_->evicted_reason());

  // Restore from BFCache.
  background_url_loader->Freeze(LoaderFreezeMode::kNone);
  task_environment_.RunUntilIdle();
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_EQ(0u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());
  EXPECT_TRUE(client.response());
  EXPECT_TRUE(client.response_body_handle());
  EXPECT_THAT(client.transfer_size_diffs(), testing::ElementsAreArray({10}));
  EXPECT_TRUE(client.did_finish());
  EXPECT_FALSE(client.error());
}

TEST_F(BackgroundResourceFecherTest,
       BufferIncomingFreezeExceedMaxBufferedBytesPerProcess) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  auto background_url_loader =
      CreateBackgroundURLLoaderAndStart(CreateTestRequest(), &client);

  background_url_loader->Freeze(LoaderFreezeMode::kBufferIncoming);
  constexpr size_t kBodySize = kMaxBufferedBytesPerProcess + 1;
  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(
      CreateTestResponse(),
      CreateDataPipeConsumerHandleFilledWithString(std::string(kBodySize, '*')),
      /*cached_metadata=*/std::nullopt);
  loader_client_remote->OnTransferSizeUpdated(kBodySize);
  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(
      BackForwardCacheBufferLimitTracker::Get().IsUnderPerProcessBufferLimit());

  EXPECT_EQ(kBodySize, BackForwardCacheBufferLimitTracker::Get()
                           .total_bytes_buffered_for_testing());

  // Methods of `bfcache_loader_helper_` must called at
  // `unfreezable_task_runner_`.
  EXPECT_FALSE(bfcache_loader_helper_->evicted_reason());
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_THAT(bfcache_loader_helper_->evicted_reason(),
              mojom::blink::RendererEvictionReason::kNetworkExceedsBufferLimit);

  // Cancel the loader to release buffered bytes.
  background_url_loader.reset();
  task_environment_.RunUntilIdle();
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_EQ(0u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());
}

TEST_F(BackgroundResourceFecherTest,
       BufferIncomingFreezeAndResumeBeforeExecutingUnfreezableTask) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  auto background_url_loader =
      CreateBackgroundURLLoaderAndStart(CreateTestRequest(), &client);

  background_url_loader->Freeze(LoaderFreezeMode::kBufferIncoming);

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(CreateTestResponse(),
                                          CreateTestBody(),
                                          /*cached_metadata=*/std::nullopt);
  loader_client_remote->OnTransferSizeUpdated(10);
  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();

  EXPECT_EQ(kTestBodyString.size(), BackForwardCacheBufferLimitTracker::Get()
                                        .total_bytes_buffered_for_testing());

  // Restore from BFCache before running tasks in `unfreezable_task_runner_`.
  background_url_loader->Freeze(LoaderFreezeMode::kNone);

  // `FreezeOnBackground(kNone)` releases the process-wide byte count.
  task_environment_.RunUntilIdle();
  EXPECT_EQ(0u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_EQ(0u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());

  // Methods of `bfcache_loader_helper_` must not be called.
  EXPECT_FALSE(bfcache_loader_helper_->evicted_reason());

  EXPECT_TRUE(client.response());
  EXPECT_TRUE(client.response_body_handle());
  EXPECT_THAT(client.transfer_size_diffs(), testing::ElementsAreArray({10}));
  EXPECT_TRUE(client.did_finish());
  EXPECT_FALSE(client.error());
}

TEST_F(BackgroundResourceFecherTest,
       BufferIncomingCancelReleasesProcessWideBufferedBytes) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  auto background_url_loader =
      CreateBackgroundURLLoaderAndStart(CreateTestRequest(), &client);

  background_url_loader->Freeze(LoaderFreezeMode::kBufferIncoming);

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(CreateTestResponse(),
                                          CreateTestBody(),
                                          /*cached_metadata=*/std::nullopt);
  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  task_environment_.RunUntilIdle();
  EXPECT_EQ(kTestBodyString.size(), BackForwardCacheBufferLimitTracker::Get()
                                        .total_bytes_buffered_for_testing());

  // Destroy (cancel) the loader before `unfreezable_task_runner_` executes.
  background_url_loader.reset();
  task_environment_.RunUntilIdle();
  unfreezable_task_runner_->RunUntilIdle();

  EXPECT_EQ(0u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());
}

TEST_F(BackgroundResourceFecherTest,
       BufferIncomingNullHelperReleasesProcessWideBufferedBytes) {
  bfcache_loader_helper_ = nullptr;
  FakeURLLoaderClient client(unfreezable_task_runner_);
  auto background_url_loader =
      CreateBackgroundURLLoaderAndStart(CreateTestRequest(), &client);

  background_url_loader->Freeze(LoaderFreezeMode::kBufferIncoming);

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(CreateTestResponse(),
                                          CreateTestBody(),
                                          /*cached_metadata=*/std::nullopt);
  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  task_environment_.RunUntilIdle();
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_EQ(kTestBodyString.size(), BackForwardCacheBufferLimitTracker::Get()
                                        .total_bytes_buffered_for_testing());

  background_url_loader.reset();
  task_environment_.RunUntilIdle();
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_EQ(0u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());
}

TEST_F(BackgroundResourceFecherTest,
       BufferIncomingExceedLimitThenResumeBeforeEvictionSkipsEviction) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  auto background_url_loader =
      CreateBackgroundURLLoaderAndStart(CreateTestRequest(), &client);

  background_url_loader->Freeze(LoaderFreezeMode::kBufferIncoming);

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(
      CreateTestResponse(),
      CreateDataPipeConsumerHandleFilledWithString(
          std::string(kMaxBufferedBytesPerProcess + 1, '*')),
      /*cached_metadata=*/std::nullopt);
  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  task_environment_.RunUntilIdle();
  EXPECT_FALSE(
      BackForwardCacheBufferLimitTracker::Get().IsUnderPerProcessBufferLimit());

  // Unfreeze before `EvictFromBackForwardCache` runs on
  // `unfreezable_task_runner_`.
  background_url_loader->Freeze(LoaderFreezeMode::kNone);
  task_environment_.RunUntilIdle();
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_FALSE(bfcache_loader_helper_->evicted_reason());
  EXPECT_EQ(0u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());
  EXPECT_TRUE(
      BackForwardCacheBufferLimitTracker::Get().IsUnderPerProcessBufferLimit());
}

TEST_F(BackgroundResourceFecherTest,
       BufferIncomingExceedLimitThenCancelBeforeEvictionSkipsEviction) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  auto background_url_loader =
      CreateBackgroundURLLoaderAndStart(CreateTestRequest(), &client);

  background_url_loader->Freeze(LoaderFreezeMode::kBufferIncoming);

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(
      CreateTestResponse(),
      CreateDataPipeConsumerHandleFilledWithString(
          std::string(kMaxBufferedBytesPerProcess + 1, '*')),
      /*cached_metadata=*/std::nullopt);
  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  task_environment_.RunUntilIdle();
  EXPECT_FALSE(
      BackForwardCacheBufferLimitTracker::Get().IsUnderPerProcessBufferLimit());

  // Cancel before `EvictFromBackForwardCache` runs on
  // `unfreezable_task_runner_`.
  background_url_loader.reset();
  task_environment_.RunUntilIdle();
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_FALSE(bfcache_loader_helper_->evicted_reason());
  EXPECT_EQ(0u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());
}

TEST_F(BackgroundResourceFecherTest,
       BufferIncomingExceedLimitThenUnfreezeAndRefreezeSkipsStaleEviction) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  auto background_url_loader =
      CreateBackgroundURLLoaderAndStart(CreateTestRequest(), &client);

  background_url_loader->Freeze(LoaderFreezeMode::kBufferIncoming);

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(
      CreateTestResponse(),
      CreateDataPipeConsumerHandleFilledWithString(
          std::string(kMaxBufferedBytesPerProcess + 1, '*')),
      /*cached_metadata=*/std::nullopt);
  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  task_environment_.RunUntilIdle();
  EXPECT_FALSE(
      BackForwardCacheBufferLimitTracker::Get().IsUnderPerProcessBufferLimit());

  // Transition kBufferIncoming -> kNone -> kBufferIncoming before
  // `unfreezable_task_runner_` executes the stale eviction task.
  background_url_loader->Freeze(LoaderFreezeMode::kNone);
  background_url_loader->Freeze(LoaderFreezeMode::kBufferIncoming);
  task_environment_.RunUntilIdle();
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_FALSE(bfcache_loader_helper_->evicted_reason());
  EXPECT_EQ(0u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());
}

TEST_F(BackgroundResourceFecherTest,
       BackgroundResponseProcessorCancelBeforeFinishWithRawDataSkipsTracking) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  auto test_util = base::MakeRefCounted<BackgroundResponseProcessorTestUtil>();
  auto background_url_loader = CreateBackgroundURLLoaderAndStart(
      CreateTestRequest(), &client, test_util->CreateProcessorFactory());

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(
      CreateTestResponse(), CreateTestBody(), CreateTestCachedMetaData());
  test_util->WaitUntilMaybeStartProcessingResponse();
  ASSERT_TRUE(test_util->client());

  background_url_loader->Freeze(LoaderFreezeMode::kBufferIncoming);

  // Hold the background task runner so DidFinishBackgroundResponseProcessor
  // is queued before CancelOnBackground() destroys RequestClient, while
  // executing after background_url_loader.reset() sets canceled_ = true.
  base::WaitableEvent allow_finish_event(
      base::WaitableEvent::ResetPolicy::MANUAL,
      base::WaitableEvent::InitialState::NOT_SIGNALED);
  PostCrossThreadTask(
      *test_util->background_task_runner(), FROM_HERE,
      CrossThreadBindOnce(
          [](base::WaitableEvent* event) {
            base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
            event->Wait();
          },
          CrossThreadUnretained(&allow_finish_event)));
  SegmentedBuffer body_raw_data;
  body_raw_data.Append(Vector<char>(kMaxBufferedBytesPerProcess + 1, '*'));
  PostCrossThreadTask(
      *test_util->background_task_runner(), FROM_HERE,
      CrossThreadBindOnce(&BackgroundResponseProcessor::Client::
                              DidFinishBackgroundResponseProcessor,
                          CrossThreadUnretained(test_util->client()),
                          std::move(test_util->head()), std::move(body_raw_data),
                          std::move(test_util->cached_metadata_buffer())));
  background_url_loader.reset();
  allow_finish_event.Signal();
  task_environment_.RunUntilIdle();
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_EQ(0u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());
  EXPECT_FALSE(bfcache_loader_helper_->evicted_reason());
}

TEST_F(BackgroundResourceFecherTest,
       BackgroundResponseProcessorCancelAfterFinishOnBackgroundSkipsTracking) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  auto test_util = base::MakeRefCounted<BackgroundResponseProcessorTestUtil>();
  auto background_url_loader = CreateBackgroundURLLoaderAndStart(
      CreateTestRequest(), &client, test_util->CreateProcessorFactory());

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(
      CreateTestResponse(), CreateTestBody(), CreateTestCachedMetaData());
  test_util->WaitUntilMaybeStartProcessingResponse();
  ASSERT_TRUE(test_util->client());

  background_url_loader->Freeze(LoaderFreezeMode::kBufferIncoming);

  SegmentedBuffer body_raw_data;
  body_raw_data.Append(Vector<char>(kMaxBufferedBytesPerProcess + 1, '*'));
  PostCrossThreadTask(
      *test_util->background_task_runner(), FROM_HERE,
      CrossThreadBindOnce(&BackgroundResponseProcessor::Client::
                              DidFinishBackgroundResponseProcessor,
                          CrossThreadUnretained(test_util->client()),
                          std::move(test_util->head()), std::move(body_raw_data),
                          std::move(test_util->cached_metadata_buffer())));
  task_environment_.RunUntilIdle();

  // Hold the background task runner so `CancelOnBackground()` cannot destroy
  // `Context` until after `unfreezable_task_runner_` executes the queued
  // `DidReadDataByBackgroundResponseProcessor` task.
  base::WaitableEvent allow_cancel_event(
      base::WaitableEvent::ResetPolicy::MANUAL,
      base::WaitableEvent::InitialState::NOT_SIGNALED);
  PostCrossThreadTask(
      *test_util->background_task_runner(), FROM_HERE,
      CrossThreadBindOnce(
          [](base::WaitableEvent* event) {
            base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
            event->Wait();
          },
          CrossThreadUnretained(&allow_cancel_event)));

  // Cancel on the main thread before `unfreezable_task_runner_` executes
  // DidReadDataByBackgroundResponseProcessor.
  background_url_loader.reset();
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_EQ(0u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());
  EXPECT_FALSE(bfcache_loader_helper_->evicted_reason());
  allow_cancel_event.Signal();
  task_environment_.RunUntilIdle();
}

TEST_F(BackgroundResourceFecherTest,
       BufferIncomingExceedLimitThenResumePreservesFullBody) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  auto background_url_loader =
      CreateBackgroundURLLoaderAndStart(CreateTestRequest(), &client);

  background_url_loader->Freeze(LoaderFreezeMode::kBufferIncoming);

  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle));

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(CreateTestResponse(),
                                          std::move(consumer_handle),
                                          /*cached_metadata=*/std::nullopt);
  task_environment_.RunUntilIdle();

  auto write_chunk = [&](std::string_view chunk) {
    size_t written = 0;
    ASSERT_EQ(MOJO_RESULT_OK,
              producer_handle->WriteData(base::as_byte_span(chunk),
                                         MOJO_WRITE_DATA_FLAG_NONE, written));
    EXPECT_EQ(chunk.size(), written);
  };

  const std::string chunk1(kMaxBufferedBytesPerProcess + 1, 'a');
  const std::string chunk2 = "tail_chunk";
  const std::string chunk3 = "_end";

  // Exceed the per-process buffer limit on the background thread while frozen.
  write_chunk(chunk1);
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(
      BackForwardCacheBufferLimitTracker::Get().IsUnderPerProcessBufferLimit());
  EXPECT_EQ(chunk1.size(), BackForwardCacheBufferLimitTracker::Get()
                               .total_bytes_buffered_for_testing());

  // Additional data arrives while still frozen and already over the limit;
  // draining stays paused so no additional bytes are accounted.
  write_chunk(chunk2);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(chunk1.size(), BackForwardCacheBufferLimitTracker::Get()
                               .total_bytes_buffered_for_testing());

  // Resume before eviction runs on the main thread.
  background_url_loader->Freeze(LoaderFreezeMode::kNone);
  write_chunk(chunk3);
  producer_handle.reset();
  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  task_environment_.RunUntilIdle();
  unfreezable_task_runner_->RunUntilIdle();
  task_environment_.RunUntilIdle();
  unfreezable_task_runner_->RunUntilIdle();

  EXPECT_EQ(0u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());
  EXPECT_FALSE(bfcache_loader_helper_->evicted_reason());
  ASSERT_TRUE(client.response());
  ASSERT_TRUE(client.response_body_handle());

  std::string received_body;
  while (true) {
    base::span<const uint8_t> available;
    MojoResult rv = client.response_body_handle()->BeginReadData(
        MOJO_READ_DATA_FLAG_NONE, available);
    if (rv == MOJO_RESULT_OK) {
      received_body.append(base::as_string_view(available));
      ASSERT_EQ(MOJO_RESULT_OK,
                client.response_body_handle()->EndReadData(available.size()));
    } else if (rv == MOJO_RESULT_SHOULD_WAIT) {
      task_environment_.RunUntilIdle();
      unfreezable_task_runner_->RunUntilIdle();
    } else {
      ASSERT_EQ(MOJO_RESULT_FAILED_PRECONDITION, rv);
      break;
    }
  }
  task_environment_.RunUntilIdle();
  unfreezable_task_runner_->RunUntilIdle();

  EXPECT_TRUE(client.did_finish());
  EXPECT_FALSE(client.error());
  EXPECT_EQ(chunk1 + chunk2 + chunk3, received_body);
}

TEST_F(BackgroundResourceFecherTest, ChangePriority) {
  FakeURLLoaderClient client(unfreezable_task_runner_);
  auto background_url_loader =
      CreateBackgroundURLLoaderAndStart(CreateTestRequest(), &client);

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  FakeURLLoader loader(std::move(loader_pending_receiver_));

  background_url_loader->DidChangePriority(WebURLRequest::Priority::kVeryHigh,
                                           100);

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();
  ASSERT_EQ(1u, loader.set_priority_log().size());
  EXPECT_EQ(net::RequestPriority::HIGHEST,
            loader.set_priority_log()[0].priority);
  EXPECT_EQ(100, loader.set_priority_log()[0].intra_priority_value);

  loader_client_remote->OnReceiveResponse(CreateTestResponse(),
                                          CreateTestBody(),
                                          /*cached_metadata=*/std::nullopt);
  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));
  task_environment_.RunUntilIdle();
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_TRUE(client.response());
  EXPECT_TRUE(client.did_finish());
}

TEST_F(BackgroundResourceFecherTest,
       BackgroundResponseProcessorSyncReturnFalse) {
  FakeURLLoaderClient client(unfreezable_task_runner_);

  auto test_util = base::MakeRefCounted<BackgroundResponseProcessorTestUtil>();
  test_util->SetSyncReturnFalse();
  auto background_url_loader = CreateBackgroundURLLoaderAndStart(
      CreateTestRequest(), &client, test_util->CreateProcessorFactory());

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(
      CreateTestResponse(), CreateTestBody(), CreateTestCachedMetaData());

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(client.response());
  EXPECT_FALSE(client.cached_metadata());
  EXPECT_FALSE(client.response_body_handle());

  // Wait until MaybeStartProcessingResponse() is called.
  test_util->WaitUntilMaybeStartProcessingResponse();

  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_TRUE(client.response());
  EXPECT_TRUE(client.cached_metadata());
  EXPECT_TRUE(client.response_body_handle());

  loader_client_remote->OnTransferSizeUpdated(10);
  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(client.transfer_size_diffs().empty());
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_THAT(client.transfer_size_diffs(), testing::ElementsAreArray({10}));

  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(client.did_finish());
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_TRUE(client.did_finish());

  EXPECT_FALSE(client.error());
}

TEST_F(BackgroundResourceFecherTest,
       BackgroundResponseProcessorFinishWithPipeBeforeOtherIpc) {
  FakeURLLoaderClient client(unfreezable_task_runner_);

  auto test_util = base::MakeRefCounted<BackgroundResponseProcessorTestUtil>();
  auto background_url_loader = CreateBackgroundURLLoaderAndStart(
      CreateTestRequest(), &client, test_util->CreateProcessorFactory());

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(
      CreateTestResponse(), CreateTestBody(), CreateTestCachedMetaData());

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(client.response());
  EXPECT_FALSE(client.cached_metadata());
  EXPECT_FALSE(client.response_body_handle());

  // Wait until MaybeStartProcessingResponse() is called.
  test_util->WaitUntilMaybeStartProcessingResponse();
  EXPECT_TRUE(test_util->head());
  EXPECT_TRUE(test_util->body());
  EXPECT_TRUE(test_util->cached_metadata_buffer());
  ASSERT_TRUE(test_util->background_task_runner());
  ASSERT_TRUE(test_util->client());

  // `client` should not receive any response yet.
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_FALSE(client.response());
  EXPECT_FALSE(client.cached_metadata());
  EXPECT_FALSE(client.response_body_handle());

  // Call Client::DidFinishBackgroundResponseProcessor() on the background
  // thread.
  PostCrossThreadTask(
      *test_util->background_task_runner(), FROM_HERE,
      CrossThreadBindOnce(&BackgroundResponseProcessor::Client::
                              DidFinishBackgroundResponseProcessor,
                          CrossThreadUnretained(test_util->client()),
                          std::move(test_util->head()),
                          std::move(test_util->body()),
                          std::move(test_util->cached_metadata_buffer())));
  // RunUntilIdle() to run the FinishCallback.
  task_environment_.RunUntilIdle();

  // `client` should receive the response.
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_TRUE(client.response());
  EXPECT_TRUE(client.cached_metadata());
  EXPECT_TRUE(client.response_body_handle());

  loader_client_remote->OnTransferSizeUpdated(10);
  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(client.transfer_size_diffs().empty());
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_THAT(client.transfer_size_diffs(), testing::ElementsAreArray({10}));

  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(client.did_finish());
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_TRUE(client.did_finish());

  EXPECT_FALSE(client.error());
}

TEST_F(BackgroundResourceFecherTest,
       BackgroundResponseProcessorFinishWithRawDataBeforeOtherIpc) {
  FakeURLLoaderClient client(unfreezable_task_runner_);

  auto test_util = base::MakeRefCounted<BackgroundResponseProcessorTestUtil>();
  auto background_url_loader = CreateBackgroundURLLoaderAndStart(
      CreateTestRequest(), &client, test_util->CreateProcessorFactory());

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(
      CreateTestResponse(), CreateTestBody(), CreateTestCachedMetaData());

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(client.response());
  EXPECT_FALSE(client.cached_metadata());
  EXPECT_FALSE(client.response_body_handle());

  // Wait until MaybeStartProcessingResponse() is called.
  test_util->WaitUntilMaybeStartProcessingResponse();
  EXPECT_TRUE(test_util->head());
  EXPECT_TRUE(test_util->body());
  EXPECT_TRUE(test_util->cached_metadata_buffer());
  ASSERT_TRUE(test_util->background_task_runner());
  ASSERT_TRUE(test_util->client());

  // `client` should not receive any response yet.
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_FALSE(client.response());
  EXPECT_FALSE(client.cached_metadata());
  EXPECT_FALSE(client.response_body_handle());

  // Call Client::DidFinishBackgroundResponseProcessor() on the background
  // thread.
  PostCrossThreadTask(
      *test_util->background_task_runner(), FROM_HERE,
      CrossThreadBindOnce(&BackgroundResponseProcessor::Client::
                              DidFinishBackgroundResponseProcessor,
                          CrossThreadUnretained(test_util->client()),
                          std::move(test_util->head()), CreateTestBodyRawData(),
                          std::move(test_util->cached_metadata_buffer())));
  // RunUntilIdle() to run the FinishCallback.
  task_environment_.RunUntilIdle();

  // `client` should receive the response.
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_TRUE(client.response());
  EXPECT_TRUE(client.cached_metadata());
  EXPECT_FALSE(client.response_body_handle());
  EXPECT_THAT(client.response_body_buffer().CopyAs<Vector<char>>(),
              testing::ElementsAreArray(kTestBodyString));

  loader_client_remote->OnTransferSizeUpdated(10);
  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(client.transfer_size_diffs().empty());
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_THAT(client.transfer_size_diffs(), testing::ElementsAreArray({10}));

  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(client.did_finish());
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_TRUE(client.did_finish());

  EXPECT_FALSE(client.error());
}

TEST_F(BackgroundResourceFecherTest,
       BackgroundResponseProcessorFinishAfterOnTransferSizeUpdatedIpc) {
  FakeURLLoaderClient client(unfreezable_task_runner_);

  auto test_util = base::MakeRefCounted<BackgroundResponseProcessorTestUtil>();
  auto background_url_loader = CreateBackgroundURLLoaderAndStart(
      CreateTestRequest(), &client, test_util->CreateProcessorFactory());

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(
      CreateTestResponse(), CreateTestBody(), CreateTestCachedMetaData());

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(client.response());
  EXPECT_FALSE(client.cached_metadata());
  EXPECT_FALSE(client.response_body_handle());

  // Wait until MaybeStartProcessingResponse() is called.
  test_util->WaitUntilMaybeStartProcessingResponse();
  EXPECT_TRUE(test_util->head());
  EXPECT_TRUE(test_util->body());
  EXPECT_TRUE(test_util->cached_metadata_buffer());
  ASSERT_TRUE(test_util->background_task_runner());
  ASSERT_TRUE(test_util->client());

  loader_client_remote->OnTransferSizeUpdated(5);
  loader_client_remote->OnTransferSizeUpdated(5);
  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();

  // `client` should not receive any response yet.
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_FALSE(client.response());
  EXPECT_FALSE(client.cached_metadata());
  EXPECT_FALSE(client.response_body_handle());

  // Call Client::DidFinishBackgroundResponseProcessor() on the background
  // thread.
  PostCrossThreadTask(
      *test_util->background_task_runner(), FROM_HERE,
      CrossThreadBindOnce(&BackgroundResponseProcessor::Client::
                              DidFinishBackgroundResponseProcessor,
                          CrossThreadUnretained(test_util->client()),
                          std::move(test_util->head()), CreateTestBodyRawData(),
                          std::move(test_util->cached_metadata_buffer())));
  // RunUntilIdle() to run the FinishCallback.
  task_environment_.RunUntilIdle();

  // `client` should receive the response and the transfer size update.
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_TRUE(client.response());
  EXPECT_TRUE(client.cached_metadata());
  EXPECT_FALSE(client.response_body_handle());
  EXPECT_THAT(client.response_body_buffer().CopyAs<Vector<char>>(),
              testing::ElementsAreArray(kTestBodyString));
  EXPECT_THAT(client.transfer_size_diffs(), testing::ElementsAreArray({10}));

  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(client.did_finish());
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_TRUE(client.did_finish());

  EXPECT_FALSE(client.error());
}

TEST_F(BackgroundResourceFecherTest,
       BackgroundResponseProcessorFinishAfterOnCompleteIpc) {
  FakeURLLoaderClient client(unfreezable_task_runner_);

  auto test_util = base::MakeRefCounted<BackgroundResponseProcessorTestUtil>();
  auto background_url_loader = CreateBackgroundURLLoaderAndStart(
      CreateTestRequest(), &client, test_util->CreateProcessorFactory());

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(
      CreateTestResponse(), CreateTestBody(), CreateTestCachedMetaData());

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(client.response());
  EXPECT_FALSE(client.cached_metadata());
  EXPECT_FALSE(client.response_body_handle());

  // Wait until MaybeStartProcessingResponse() is called.
  test_util->WaitUntilMaybeStartProcessingResponse();
  EXPECT_TRUE(test_util->head());
  EXPECT_TRUE(test_util->body());
  EXPECT_TRUE(test_util->cached_metadata_buffer());
  ASSERT_TRUE(test_util->background_task_runner());
  ASSERT_TRUE(test_util->client());

  loader_client_remote->OnTransferSizeUpdated(5);
  loader_client_remote->OnTransferSizeUpdated(5);
  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();

  // `client` should not receive any response yet.
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_FALSE(client.response());
  EXPECT_FALSE(client.cached_metadata());
  EXPECT_FALSE(client.response_body_handle());
  EXPECT_FALSE(client.did_finish());

  // Call Client::DidFinishBackgroundResponseProcessor() on the background
  // thread.
  PostCrossThreadTask(
      *test_util->background_task_runner(), FROM_HERE,
      CrossThreadBindOnce(&BackgroundResponseProcessor::Client::
                              DidFinishBackgroundResponseProcessor,
                          CrossThreadUnretained(test_util->client()),
                          std::move(test_util->head()), CreateTestBodyRawData(),
                          std::move(test_util->cached_metadata_buffer())));
  // RunUntilIdle() to run the FinishCallback.
  task_environment_.RunUntilIdle();

  // `client` should receive the response and the transfer size update and
  // finish callback.
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_TRUE(client.response());
  EXPECT_TRUE(client.cached_metadata());
  EXPECT_FALSE(client.response_body_handle());
  EXPECT_THAT(client.response_body_buffer().CopyAs<Vector<char>>(),
              testing::ElementsAreArray(kTestBodyString));
  EXPECT_THAT(client.transfer_size_diffs(), testing::ElementsAreArray({10}));
  EXPECT_TRUE(client.did_finish());
  EXPECT_FALSE(client.error());
}

TEST_F(BackgroundResourceFecherTest,
       BackgroundResponseProcessorFreezeBeforeReceiveResponse) {
  FakeURLLoaderClient client(unfreezable_task_runner_);

  auto test_util = base::MakeRefCounted<BackgroundResponseProcessorTestUtil>();
  auto background_url_loader = CreateBackgroundURLLoaderAndStart(
      CreateTestRequest(), &client, test_util->CreateProcessorFactory());

  background_url_loader->Freeze(LoaderFreezeMode::kBufferIncoming);

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(CreateTestResponse(),
                                          CreateTestBody(),
                                          /*cached_metadata=*/std::nullopt);
  loader_client_remote->OnTransferSizeUpdated(10);
  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();

  EXPECT_EQ(kTestBodyString.size(), BackForwardCacheBufferLimitTracker::Get()
                                        .total_bytes_buffered_for_testing());
  EXPECT_TRUE(
      BackForwardCacheBufferLimitTracker::Get().IsUnderPerProcessBufferLimit());

  // Methods of `bfcache_loader_helper_` must called at
  // `unfreezable_task_runner_`.
  EXPECT_FALSE(bfcache_loader_helper_->evicted_reason());
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_FALSE(bfcache_loader_helper_->evicted_reason());

  // `background_processor` should not have received response yet.
  EXPECT_FALSE(test_util->response_received());

  // Restore from BFCache.
  background_url_loader->Freeze(LoaderFreezeMode::kNone);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(0u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());

  // Wait until MaybeStartProcessingResponse() is called.
  test_util->WaitUntilMaybeStartProcessingResponse();
  EXPECT_TRUE(test_util->response_received());
  EXPECT_TRUE(test_util->head());
  EXPECT_TRUE(test_util->body());
  EXPECT_FALSE(test_util->cached_metadata_buffer());
  ASSERT_TRUE(test_util->background_task_runner());
  ASSERT_TRUE(test_util->client());

  // Call Client::DidFinishBackgroundResponseProcessor() on the background
  // thread.
  PostCrossThreadTask(
      *test_util->background_task_runner(), FROM_HERE,
      CrossThreadBindOnce(&BackgroundResponseProcessor::Client::
                              DidFinishBackgroundResponseProcessor,
                          CrossThreadUnretained(test_util->client()),
                          std::move(test_util->head()), CreateTestBodyRawData(),
                          std::move(test_util->cached_metadata_buffer())));
  // RunUntilIdle() to run the FinishCallback.
  task_environment_.RunUntilIdle();

  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_TRUE(client.response());
  EXPECT_FALSE(client.response_body_handle());
  EXPECT_THAT(client.response_body_buffer().CopyAs<Vector<char>>(),
              testing::ElementsAreArray(kTestBodyString));
  EXPECT_THAT(client.transfer_size_diffs(), testing::ElementsAreArray({10}));
  EXPECT_TRUE(client.did_finish());
  EXPECT_FALSE(client.error());
}

TEST_F(BackgroundResourceFecherTest,
       BackgroundResponseProcessorFreezeAfterReceiveResponse) {
  FakeURLLoaderClient client(unfreezable_task_runner_);

  auto test_util = base::MakeRefCounted<BackgroundResponseProcessorTestUtil>();
  auto background_url_loader = CreateBackgroundURLLoaderAndStart(
      CreateTestRequest(), &client, test_util->CreateProcessorFactory());

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(CreateTestResponse(),
                                          CreateTestBody(),
                                          /*cached_metadata=*/std::nullopt);
  loader_client_remote->OnTransferSizeUpdated(10);
  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();

  // Wait until MaybeStartProcessingResponse() is called.
  test_util->WaitUntilMaybeStartProcessingResponse();
  EXPECT_TRUE(test_util->response_received());
  EXPECT_TRUE(test_util->head());
  EXPECT_TRUE(test_util->body());
  EXPECT_FALSE(test_util->cached_metadata_buffer());
  ASSERT_TRUE(test_util->background_task_runner());
  ASSERT_TRUE(test_util->client());

  background_url_loader->Freeze(LoaderFreezeMode::kBufferIncoming);

  // Call Client::DidFinishBackgroundResponseProcessor() on the background
  // thread.
  PostCrossThreadTask(
      *test_util->background_task_runner(), FROM_HERE,
      CrossThreadBindOnce(&BackgroundResponseProcessor::Client::
                              DidFinishBackgroundResponseProcessor,
                          CrossThreadUnretained(test_util->client()),
                          std::move(test_util->head()), CreateTestBodyRawData(),
                          std::move(test_util->cached_metadata_buffer())));
  // RunUntilIdle() to run the FinishCallback.
  task_environment_.RunUntilIdle();

  // Methods of `bfcache_loader_helper_` must called at
  // `unfreezable_task_runner_`.
  EXPECT_FALSE(bfcache_loader_helper_->evicted_reason());
  unfreezable_task_runner_->RunUntilIdle();

  EXPECT_FALSE(bfcache_loader_helper_->evicted_reason());
  EXPECT_EQ(kTestBodyString.size(), BackForwardCacheBufferLimitTracker::Get()
                                        .total_bytes_buffered_for_testing());
  EXPECT_TRUE(
      BackForwardCacheBufferLimitTracker::Get().IsUnderPerProcessBufferLimit());

  // Restore from BFCache.
  background_url_loader->Freeze(LoaderFreezeMode::kNone);

  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_EQ(0u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());
  EXPECT_TRUE(client.response());
  EXPECT_FALSE(client.response_body_handle());
  EXPECT_THAT(client.response_body_buffer().CopyAs<Vector<char>>(),
              testing::ElementsAreArray(kTestBodyString));
  EXPECT_THAT(client.transfer_size_diffs(), testing::ElementsAreArray({10}));
  EXPECT_TRUE(client.did_finish());
  EXPECT_FALSE(client.error());
}

TEST_F(BackgroundResourceFecherTest,
       BackgroundResponseProcessorExceedMaxBufferedBytesPerProcess) {
  FakeURLLoaderClient client(unfreezable_task_runner_);

  auto test_util = base::MakeRefCounted<BackgroundResponseProcessorTestUtil>();
  auto background_url_loader = CreateBackgroundURLLoaderAndStart(
      CreateTestRequest(), &client, test_util->CreateProcessorFactory());

  constexpr size_t kBodySize = kMaxBufferedBytesPerProcess + 1;
  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(
      CreateTestResponse(),
      CreateDataPipeConsumerHandleFilledWithString(std::string(kBodySize, '*')),
      /*cached_metadata=*/std::nullopt);
  loader_client_remote->OnTransferSizeUpdated(10);
  loader_client_remote->OnComplete(network::URLLoaderCompletionStatus(net::OK));

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();

  // Wait until MaybeStartProcessingResponse() is called.
  test_util->WaitUntilMaybeStartProcessingResponse();
  EXPECT_TRUE(test_util->response_received());
  EXPECT_TRUE(test_util->head());
  EXPECT_TRUE(test_util->body());
  EXPECT_FALSE(test_util->cached_metadata_buffer());
  ASSERT_TRUE(test_util->background_task_runner());
  ASSERT_TRUE(test_util->client());

  background_url_loader->Freeze(LoaderFreezeMode::kBufferIncoming);

  SegmentedBuffer body_raw_data;
  body_raw_data.Append(Vector<char>(kBodySize, '*'));

  // Call Client::DidFinishBackgroundResponseProcessor() on the background
  // thread.
  PostCrossThreadTask(
      *test_util->background_task_runner(), FROM_HERE,
      CrossThreadBindOnce(&BackgroundResponseProcessor::Client::
                              DidFinishBackgroundResponseProcessor,
                          CrossThreadUnretained(test_util->client()),
                          std::move(test_util->head()),
                          std::move(body_raw_data),
                          std::move(test_util->cached_metadata_buffer())));
  // RunUntilIdle() to run the FinishCallback.
  task_environment_.RunUntilIdle();

  // Methods of `bfcache_loader_helper_` must called at
  // `unfreezable_task_runner_`.
  EXPECT_FALSE(bfcache_loader_helper_->evicted_reason());
  unfreezable_task_runner_->RunUntilIdle();

  EXPECT_THAT(bfcache_loader_helper_->evicted_reason(),
              mojom::blink::RendererEvictionReason::kNetworkExceedsBufferLimit);

  // Cancel the loader to release buffered bytes.
  background_url_loader.reset();
  task_environment_.RunUntilIdle();
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_EQ(0u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());
}

TEST_F(BackgroundResourceFecherTest,
       BackgroundResponseProcessorCancelBeforeReceiveResponse) {
  FakeURLLoaderClient client(unfreezable_task_runner_);

  auto test_util = base::MakeRefCounted<BackgroundResponseProcessorTestUtil>();
  auto background_url_loader = CreateBackgroundURLLoaderAndStart(
      CreateTestRequest(), &client, test_util->CreateProcessorFactory());
  background_url_loader.reset();

  // Call RunUntilIdle() to run tasks on the background thread.
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(test_util->processor_deleted());
}

TEST_F(BackgroundResourceFecherTest,
       BackgroundResponseProcessorCancelAfterReceiveResponse) {
  FakeURLLoaderClient client(unfreezable_task_runner_);

  auto test_util = base::MakeRefCounted<BackgroundResponseProcessorTestUtil>();
  auto background_url_loader = CreateBackgroundURLLoaderAndStart(
      CreateTestRequest(), &client, test_util->CreateProcessorFactory());

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(
      CreateTestResponse(), CreateTestBody(), CreateTestCachedMetaData());

  // Wait until MaybeStartProcessingResponse() is called.
  test_util->WaitUntilMaybeStartProcessingResponse();
  EXPECT_TRUE(test_util->client());

  background_url_loader.reset();

  // Call RunUntilIdle() to run tasks on the background thread.
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(test_util->processor_deleted());
}

TEST_F(BackgroundResourceFecherTest,
       BackgroundResponseProcessorCancelAfterReceiveResponseAndCallFinish) {
  FakeURLLoaderClient client(unfreezable_task_runner_);

  auto test_util = base::MakeRefCounted<BackgroundResponseProcessorTestUtil>();
  auto background_url_loader = CreateBackgroundURLLoaderAndStart(
      CreateTestRequest(), &client, test_util->CreateProcessorFactory());

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));
  loader_client_remote->OnReceiveResponse(
      CreateTestResponse(), CreateTestBody(), CreateTestCachedMetaData());

  // Wait until MaybeStartProcessingResponse() is called.
  test_util->WaitUntilMaybeStartProcessingResponse();
  EXPECT_TRUE(test_util->client());

  background_url_loader.reset();

  // Call RunUntilIdle() to run tasks on the background thread.
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(test_util->processor_deleted());
  EXPECT_FALSE(test_util->client());
}

TEST_F(BackgroundResourceFecherTest,
       BackgroundResponseProcessorCompleteWithoutResponse) {
  FakeURLLoaderClient client(unfreezable_task_runner_);

  auto test_util = base::MakeRefCounted<BackgroundResponseProcessorTestUtil>();
  test_util->SetExpectNotReached();
  auto background_url_loader = CreateBackgroundURLLoaderAndStart(
      CreateTestRequest(), &client, test_util->CreateProcessorFactory());

  mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
      std::move(loader_client_pending_remote_));

  // OnComplete IPC call without receiving response must be handled correctly.
  loader_client_remote->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_FAILED));

  // Call RunUntilIdle() to receive Mojo IPC.
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(client.did_finish());
  unfreezable_task_runner_->RunUntilIdle();
  EXPECT_FALSE(client.did_finish());
  EXPECT_TRUE(client.error());
}

TEST_F(BackgroundResourceFecherTest,
       ShouldFetchCodeCacheFalseSkipsCodeCacheFetch) {
  SchemeRegistry::RegisterURLSchemeAsWebUIBundledBytecodeForTest("http");
  platform_->set_webui_bundled_code_cache_url(GURL(kTestURL));

  scoped_refptr<base::SingleThreadTaskRunner> main_thread_task_runner =
      task_environment_.GetMainThreadTaskRunner();
  auto flush_tasks = [&]() {
    base::RunLoop bg_loop;
    background_task_runner_->PostTask(FROM_HERE, bg_loop.QuitClosure());
    bg_loop.Run();
    base::RunLoop main_loop;
    main_thread_task_runner->PostTask(FROM_HERE, main_loop.QuitClosure());
    main_loop.Run();
  };

  // First verify `should_fetch_code_cache = true` fetches the bundled code
  // cache (with `code_cache_host == nullptr`) so the disabled check below is
  // non-vacuous.
  {
    auto request = CreateTestRequest();
    request->destination = network::mojom::RequestDestination::kScript;
    FakeURLLoaderClient client(main_thread_task_runner);
    auto background_url_loader = CreateBackgroundURLLoaderAndStart(
        std::move(request), &client,
        /*background_processor_factory=*/nullptr,
        /*should_fetch_code_cache=*/true, main_thread_task_runner);

    mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
        std::move(loader_client_pending_remote_));
    loader_client_remote->OnReceiveResponse(CreateTestResponse(),
                                            CreateTestBody(),
                                            /*cached_metadata=*/std::nullopt);
    loader_client_remote->OnComplete(
        network::URLLoaderCompletionStatus(net::OK));
    ASSERT_TRUE(base::test::RunUntil([&]() { return client.did_finish(); }));

    EXPECT_EQ(1, platform_->get_data_resource_bytes_count());
    EXPECT_TRUE(client.response());
    EXPECT_TRUE(client.cached_metadata());
    EXPECT_TRUE(client.did_finish());
    EXPECT_FALSE(client.error());

    background_url_loader.reset();
    flush_tasks();
  }

  // Now verify `should_fetch_code_cache = false` skips the code cache fetch.
  {
    auto request = CreateTestRequest();
    request->destination = network::mojom::RequestDestination::kScript;
    FakeURLLoaderClient client(main_thread_task_runner);
    auto background_url_loader = CreateBackgroundURLLoaderAndStart(
        std::move(request), &client,
        /*background_processor_factory=*/nullptr,
        /*should_fetch_code_cache=*/false, main_thread_task_runner);

    mojo::Remote<network::mojom::URLLoaderClient> loader_client_remote(
        std::move(loader_client_pending_remote_));
    loader_client_remote->OnReceiveResponse(CreateTestResponse(),
                                            CreateTestBody(),
                                            /*cached_metadata=*/std::nullopt);
    loader_client_remote->OnComplete(
        network::URLLoaderCompletionStatus(net::OK));
    ASSERT_TRUE(base::test::RunUntil([&]() { return client.did_finish(); }));

    EXPECT_EQ(1, platform_->get_data_resource_bytes_count());
    EXPECT_TRUE(client.response());
    EXPECT_FALSE(client.cached_metadata());
    EXPECT_TRUE(client.did_finish());
    EXPECT_FALSE(client.error());

    background_url_loader.reset();
    flush_tasks();
  }

  SchemeRegistry::RemoveURLSchemeAsWebUIBundledBytecodeForTest("http");
}

}  // namespace
}  // namespace blink
