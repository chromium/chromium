// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/media/multi_buffer_data_source.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <utility>
#include <vector>

#include "base/containers/heap_array.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/threading/thread.h"
#include "base/time/default_tick_clock.h"
#include "media/base/media_switches.h"
#include "media/base/media_util.h"
#include "media/base/mock_filters.h"
#include "media/base/mock_media_log.h"
#include "media/base/test_helpers.h"
#include "services/network/public/mojom/fetch_api.mojom-blink.h"
#include "third_party/blink/public/platform/web_url.h"
#include "third_party/blink/public/platform/web_url_response.h"
#include "third_party/blink/renderer/platform/media/buffered_data_source_host_impl.h"
#include "third_party/blink/renderer/platform/media/multi_buffer_reader.h"
#include "third_party/blink/renderer/platform/media/resource_multi_buffer_data_provider.h"
#include "third_party/blink/renderer/platform/media/testing/mock_resource_fetch_context.h"
#include "third_party/blink/renderer/platform/media/testing/mock_web_associated_url_loader.h"
#include "third_party/blink/renderer/platform/media/testing/test_response_generator.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {

using ::testing::_;
using ::testing::Assign;
using ::testing::InSequence;
using ::testing::NiceMock;
using ::testing::StrictMock;

class TestMultiBufferDataProvider;

std::set<TestMultiBufferDataProvider*> test_data_providers;

class TestMultiBufferDataProvider : public ResourceMultiBufferDataProvider {
 public:
  TestMultiBufferDataProvider(
      UrlData* url_data,
      MultiBuffer::BlockId pos,
      scoped_refptr<base::SingleThreadTaskRunner> task_runner)
      : ResourceMultiBufferDataProvider(url_data,
                                        pos,
                                        false /* is_client_audio_element */,
                                        std::move(task_runner)) {
    CHECK(test_data_providers.insert(this).second);
  }
  ~TestMultiBufferDataProvider() override {
    CHECK_EQ(static_cast<size_t>(1), test_data_providers.erase(this));
  }

  // ResourceMultiBufferDataProvider overrides.
  void Start() override {
    ResourceMultiBufferDataProvider::Start();
    if (on_start_)
      std::move(on_start_).Run();
  }
  void SetDeferred(bool defer) override {
    deferred_ = defer;
    ResourceMultiBufferDataProvider::SetDeferred(defer);
  }

  bool loading() const { return !!active_loader_; }
  bool deferred() const { return deferred_; }
  void RunOnStart(base::OnceClosure cb) { on_start_ = std::move(cb); }

 private:
  bool deferred_ = false;
  base::OnceClosure on_start_;
};

class TestUrlData;

class TestResourceMultiBuffer : public ResourceMultiBuffer {
 public:
  TestResourceMultiBuffer(
      UrlData* url_data,
      int shift,
      scoped_refptr<base::SingleThreadTaskRunner> task_runner)
      : ResourceMultiBuffer(url_data, shift, task_runner),
        task_runner_(std::move(task_runner)) {}

  std::unique_ptr<MultiBuffer::DataProvider> CreateWriter(const BlockId& pos,
                                                          bool) override {
    auto writer = std::make_unique<TestMultiBufferDataProvider>(url_data_, pos,
                                                                task_runner_);
    writer->Start();
    return writer;
  }

  // TODO: Make these global

  TestMultiBufferDataProvider* GetProvider() {
    EXPECT_EQ(test_data_providers.size(), 1U);
    if (test_data_providers.size() != 1)
      return nullptr;
    return *test_data_providers.begin();
  }
  TestMultiBufferDataProvider* GetProvider_allownull() {
    EXPECT_LE(test_data_providers.size(), 1U);
    if (test_data_providers.size() != 1U)
      return nullptr;
    return *test_data_providers.begin();
  }
  bool HasProvider() const { return test_data_providers.size() == 1U; }
  bool loading() {
    if (test_data_providers.empty())
      return false;
    return GetProvider()->loading();
  }

 private:
  const scoped_refptr<base::SingleThreadTaskRunner> task_runner_;
};

class TestUrlData : public UrlData {
 public:
  TestUrlData(const KURL& url,
              CorsMode cors_mode,
              UrlData::CacheMode cache_mode,
              scoped_refptr<const SecurityOrigin> security_origin,
              media::DataSource::EncodingMode encoding_mode,
              ServiceWorkerMode service_worker_mode,
              const KURL& original_request_url,
              media::DataSource::FrameOriginPolicy frame_origin_policy,
              base::WeakPtr<UrlIndex> url_index,
              scoped_refptr<base::SingleThreadTaskRunner> task_runner)
      : UrlData(url,
                cors_mode,
                cache_mode,
                std::move(security_origin),
                encoding_mode,
                service_worker_mode,
                original_request_url,
                frame_origin_policy,
                url_index,
                task_runner),
        block_shift_(url_index->block_shift()),
        task_runner_(std::move(task_runner)) {}

  ResourceMultiBuffer* multibuffer() override {
    if (!test_multibuffer_.get()) {
      test_multibuffer_ = std::make_unique<TestResourceMultiBuffer>(
          this, block_shift_, task_runner_);
    }
    return test_multibuffer_.get();
  }

  TestResourceMultiBuffer* test_multibuffer() {
    if (!test_multibuffer_.get()) {
      test_multibuffer_ = std::make_unique<TestResourceMultiBuffer>(
          this, block_shift_, task_runner_);
    }
    return test_multibuffer_.get();
  }

 private:
  ~TestUrlData() override = default;

  const int block_shift_;
  std::unique_ptr<TestResourceMultiBuffer> test_multibuffer_;
  const scoped_refptr<base::SingleThreadTaskRunner> task_runner_;
};

class TestUrlIndex : public UrlIndex {
 public:
  TestUrlIndex(ResourceFetchContext* fetch_context,
               scoped_refptr<base::SingleThreadTaskRunner> task_runner)
      : UrlIndex(fetch_context, task_runner),
        task_runner_(std::move(task_runner)) {}

  scoped_refptr<UrlData> NewUrlData(
      const KURL& url,
      UrlData::CorsMode cors_mode,
      UrlData::CacheMode cache_mode,
      scoped_refptr<const SecurityOrigin> security_origin,
      media::DataSource::EncodingMode encoding_mode,
      UrlData::ServiceWorkerMode service_worker_mode,
      const KURL& original_request_url,
      media::DataSource::FrameOriginPolicy frame_origin_policy) override {
    NotifyNewUrlData(url, cors_mode, cache_mode);
    last_url_data_ = base::MakeRefCounted<TestUrlData>(
        url, cors_mode, cache_mode, std::move(security_origin), encoding_mode,
        service_worker_mode, original_request_url, frame_origin_policy,
        weak_factory_.GetWeakPtr(), task_runner_);
    return last_url_data_;
  }

  scoped_refptr<TestUrlData> last_url_data() {
    EXPECT_TRUE(last_url_data_);
    return last_url_data_;
  }

  MOCK_METHOD3(NotifyNewUrlData,
               void(KURL, UrlData::CorsMode, UrlData::CacheMode));

 private:
  scoped_refptr<TestUrlData> last_url_data_;
  const scoped_refptr<base::SingleThreadTaskRunner> task_runner_;
};

class MockBufferedDataSourceHost : public BufferedDataSourceHost {
 public:
  MockBufferedDataSourceHost() = default;
  MockBufferedDataSourceHost(const MockBufferedDataSourceHost&) = delete;
  MockBufferedDataSourceHost& operator=(const MockBufferedDataSourceHost&) =
      delete;
  ~MockBufferedDataSourceHost() override = default;

  MOCK_METHOD1(SetTotalBytes, void(int64_t total_bytes));
  MOCK_METHOD2(AddBufferedByteRange, void(int64_t start, int64_t end));
};

class MockMultiBufferDataSource : public MultiBufferDataSource {
 public:
  MockMultiBufferDataSource(
      const scoped_refptr<base::SingleThreadTaskRunner>& task_runner,
      scoped_refptr<UrlData> url_data,
      media::MediaLog* media_log,
      BufferedDataSourceHost* host)
      : MultiBufferDataSource(
            task_runner,
            std::move(url_data),
            media_log,
            host,
            BindRepeating(&MockMultiBufferDataSource::set_downloading,
                          Unretained(this))),
        downloading_(false) {}

  MockMultiBufferDataSource(const MockMultiBufferDataSource&) = delete;
  MockMultiBufferDataSource& operator=(const MockMultiBufferDataSource&) =
      delete;

  bool downloading() { return downloading_; }
  void set_downloading(bool downloading) { downloading_ = downloading; }
  bool range_supported() { return url_data_->range_supported(); }
  void CallSeekTask() { SeekTask(); }

 private:
  // Whether the resource is downloading or deferred.
  bool downloading_;
};

static const int64_t kFileSize = 5000000;
static const int64_t kFarReadPosition = 3997696;
static const int kDataSize = 32 << 10;

static const char kHttpUrl[] = "http://localhost/foo.webm";
static const char kFileUrl[] = "file:///tmp/bar.webm";
static const char kHttpDifferentPathUrl[] = "http://localhost/bar.webm";
static const char kHttpDifferentOriginUrl[] = "http://127.0.0.1/foo.webm";

class MultiBufferDataSourceTest : public testing::Test {
 public:
  MultiBufferDataSourceTest() : preload_(MultiBufferDataSource::AUTO) {
    ON_CALL(fetch_context_, CreateUrlLoader(_))
        .WillByDefault([](const WebAssociatedURLLoaderOptions&) {
          return std::make_unique<NiceMock<MockWebAssociatedURLLoader>>();
        });
  }

  MultiBufferDataSourceTest(const MultiBufferDataSourceTest&) = delete;
  MultiBufferDataSourceTest& operator=(const MultiBufferDataSourceTest&) =
      delete;

  MOCK_METHOD1(OnInitialize, void(bool));

  void InitializeWithCors(const char* url_string,
                          bool expected,
                          UrlData::CorsMode cors_mode,
                          size_t file_size = kFileSize) {
    KURL url(url_string);
    media_log_ = std::make_unique<NiceMock<media::MockMediaLog>>();
    data_source_ = std::make_unique<MockMultiBufferDataSource>(
        task_runner_,
        url_index_.GetByUrl(url, cors_mode, UrlData::kNormal, security_origin_),
        media_log_.get(), &host_);
    data_source_->SetPreload(preload_);

    response_generator_ =
        std::make_unique<TestResponseGenerator>(url, file_size);
    EXPECT_CALL(*this, OnInitialize(expected));
    data_source_->SetIsClientAudioElement(is_client_audio_element_);
    data_source_->Initialize(
        BindOnce(&MultiBufferDataSourceTest::OnInitialize, Unretained(this)));
    base::RunLoop().RunUntilIdle();

    // Not really loading until after OnInitialize is called.
    EXPECT_EQ(data_source_->downloading(), false);
  }

  void Initialize(const char* url,
                  bool expected,
                  size_t file_size = kFileSize) {
    InitializeWithCors(url, expected, UrlData::CORS_UNSPECIFIED, file_size);
  }

  // Helper to initialize tests with a valid 200 response.
  void InitializeWith200Response() {
    Initialize(kHttpUrl, true);

    EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
    Respond(response_generator_->Generate200());

    EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
    ReceiveData(kDataSize);
  }

  // Helper to initialize tests with a valid 206 response.
  void InitializeWith206Response(size_t file_size = kFileSize) {
    Initialize(kHttpUrl, true, file_size);

    EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
    Respond(response_generator_->Generate206(0));
    EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
    ReceiveData(kDataSize);
  }

  // Helper to initialize tests with a valid file:// response.
  void InitializeWithFileResponse() {
    Initialize(kFileUrl, true);

    EXPECT_CALL(host_, SetTotalBytes(kFileSize));
    EXPECT_CALL(host_, AddBufferedByteRange(0, kFileSize));
    Respond(response_generator_->GenerateFileResponse(0));

    ReceiveData(kDataSize);
  }

  // Starts data source.
  void Start() {
    EXPECT_TRUE(data_provider());
    EXPECT_FALSE(active_loader_allownull());
    data_provider()->Start();
  }

  // Stops any active loaders and shuts down the data source.
  //
  // This typically happens when the page is closed and for our purposes is
  // appropriate to do when tearing down a test.
  void Stop() {
    if (loading()) {
      data_provider()->DidFail(response_generator_->GenerateError());
      base::RunLoop().RunUntilIdle();
    }

    data_source_->Stop();
    base::RunLoop().RunUntilIdle();
  }

  void Respond(const WebURLResponse& response) {
    EXPECT_TRUE(active_loader());
    data_provider()->DidReceiveResponse(response);
    base::RunLoop().RunUntilIdle();
  }

  void ReceiveDataLow(int size) {
    EXPECT_TRUE(active_loader());
    auto data = base::HeapArray<char>::Uninit(size);
    std::ranges::fill(data, 0xA5);  // Arbitrary non-zero value.

    data_provider()->DidReceiveData(data);
  }

  void ReceiveData(int size) {
    ReceiveDataLow(size);
    base::RunLoop().RunUntilIdle();
  }

  void FinishLoading() {
    EXPECT_TRUE(active_loader());
    data_provider()->DidFinishLoading();
    base::RunLoop().RunUntilIdle();
  }

  void FailLoading() {
    data_provider()->DidFail(response_generator_->GenerateError());
    base::RunLoop().RunUntilIdle();
  }

  MOCK_METHOD1(ReadCallback, void(int size));

  void ReadAt(int64_t position, int howmuch = kDataSize) {
    data_source_->Read(
        position,
        base::span(buffer_).first(base::checked_cast<size_t>(howmuch)),
        BindOnce(&MultiBufferDataSourceTest::ReadCallback, Unretained(this)));
    base::RunLoop().RunUntilIdle();
  }

  void ExecuteMixedResponseSuccessTest(const WebURLResponse& response1,
                                       const WebURLResponse& response2) {
    EXPECT_CALL(host_, SetTotalBytes(kFileSize));
    EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 2));
    EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
    EXPECT_CALL(*this, ReadCallback(kDataSize)).Times(2);

    Respond(response1);
    ReceiveData(kDataSize);
    ReadAt(0);
    EXPECT_TRUE(loading());

    FinishLoading();
    Start();
    ReadAt(kDataSize);
    Respond(response2);
    ReceiveData(kDataSize);
    FinishLoading();
    Stop();
  }

  void ExecuteMixedResponseFailureTest(const WebURLResponse& response1,
                                       const WebURLResponse& response2) {
    EXPECT_CALL(host_, SetTotalBytes(kFileSize));
    EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
    EXPECT_CALL(*this, ReadCallback(kDataSize));
    // Stop() will also cause the readback to be called with kReadError, but
    // we want to make sure it was called before Stop().
    bool failed_ = false;
    EXPECT_CALL(*this, ReadCallback(media::DataSource::kReadError))
        .WillOnce(Assign(&failed_, true));

    Respond(response1);
    ReceiveData(kDataSize);
    ReadAt(0);
    EXPECT_TRUE(loading());

    FinishLoading();
    Start();
    ReadAt(kDataSize);
    Respond(response2);
    EXPECT_TRUE(failed_);
    Stop();
  }

  void CheckCapacityDefer() {
    EXPECT_EQ(2 << 20, preload_low());
    EXPECT_EQ(3 << 20, preload_high());
  }

  void CheckReadThenDefer() {
    EXPECT_EQ(2 << 14, preload_low());
    EXPECT_EQ(3 << 14, preload_high());
  }

  void CheckNeverDefer() {
    EXPECT_EQ(1LL << 40, preload_low());
    EXPECT_EQ(1LL << 40, preload_high());
  }

  // Accessors for private variables on |data_source_|.
  MultiBufferReader* loader() { return data_source_->reader_.get(); }

  TestResourceMultiBuffer* multibuffer() {
    return url_index_.last_url_data()->test_multibuffer();
  }

  TestMultiBufferDataProvider* data_provider() {
    return multibuffer()->GetProvider();
  }
  WebAssociatedURLLoader* active_loader() {
    EXPECT_TRUE(data_provider());
    if (!data_provider())
      return nullptr;
    return data_provider()->active_loader_.get();
  }
  WebAssociatedURLLoader* active_loader_allownull() {
    TestMultiBufferDataProvider* data_provider =
        multibuffer()->GetProvider_allownull();
    if (!data_provider)
      return nullptr;
    return data_provider->active_loader_.get();
  }
  bool loading() { return multibuffer()->loading(); }

  MultiBufferDataSource::Preload preload() { return data_source_->preload_; }
  void set_preload(MultiBufferDataSource::Preload preload) {
    preload_ = preload;
  }
  int64_t preload_high() {
    CHECK(loader());
    return loader()->preload_high();
  }
  int64_t preload_low() {
    CHECK(loader());
    return loader()->preload_low();
  }
  int data_source_bitrate() { return data_source_->bitrate_; }
  int64_t max_buffer_forward() { return loader()->max_buffer_forward_; }
  int64_t max_buffer_backward() { return loader()->max_buffer_backward_; }
  int64_t buffer_size() {
    return loader()->current_buffer_size_ * 32768 /* block size */;
  }
  double data_source_playback_rate() { return data_source_->playback_rate_; }
  bool is_local_source() { return data_source_->AssumeFullyBuffered(); }
  bool is_client_audio_element() { return loader()->is_client_audio_element_; }
  scoped_refptr<UrlData> url_data() { return data_source_->url_data_; }
  void set_might_be_reused_from_cache_in_future(bool value) {
    url_data()->set_cacheable(value);
  }
  void set_is_client_audio_element(bool value) {
    is_client_audio_element_ = value;
  }

  media::DataSource::Preload GetPreload(MultiBufferDataSource* source) {
    return source->preload_;
  }
  bool GetIsClientAudioElement(MultiBufferDataSource* source) {
    return source->is_client_audio_element_;
  }
  void CallOnRedirected(MultiBufferDataSource* source,
                        const scoped_refptr<UrlData>& data) {
    source->OnRedirected(data);
  }

 protected:
  base::test::SingleThreadTaskEnvironment task_environment_;
  MultiBufferDataSource::Preload preload_;
  NiceMock<MockResourceFetchContext> fetch_context_;
  const scoped_refptr<base::SingleThreadTaskRunner> task_runner_ =
      task_environment_.GetMainThreadTaskRunner();
  scoped_refptr<const SecurityOrigin> security_origin_ =
      SecurityOrigin::CreateUniqueOpaque();
  TestUrlIndex url_index_{&fetch_context_, task_runner_};

  std::unique_ptr<media::MediaLog> media_log_;
  std::unique_ptr<MockMultiBufferDataSource> data_source_;

  std::unique_ptr<TestResponseGenerator> response_generator_;

  StrictMock<MockBufferedDataSourceHost> host_;

  // Used for calling MultiBufferDataSource::Read().
  uint8_t buffer_[kDataSize * 2];

  bool is_client_audio_element_ = false;
};

TEST_F(MultiBufferDataSourceTest, Range_Supported) {
  InitializeWith206Response();

  EXPECT_TRUE(loading());
  EXPECT_FALSE(data_source_->IsStreaming());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Range_InstanceSizeUnknown) {
  Initialize(kHttpUrl, true);

  Respond(response_generator_->Generate206(
      0, TestResponseGenerator::kNoContentRangeInstanceSize));

  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);

  EXPECT_TRUE(loading());
  EXPECT_TRUE(data_source_->IsStreaming());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Range_NotFound) {
  Initialize(kHttpUrl, false);
  Respond(response_generator_->Generate404());

  EXPECT_FALSE(loading());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Range_NotSupported) {
  InitializeWith200Response();

  EXPECT_TRUE(loading());
  EXPECT_TRUE(data_source_->IsStreaming());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Range_NotSatisfiable) {
  Initialize(kHttpUrl, true);
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  Respond(response_generator_->GenerateResponse(416));
  EXPECT_FALSE(loading());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Range_NotSatisfiableOpaque) {
  bool tainted_called = false;
  Initialize(kHttpUrl, false);
  data_source_->SetTaintedCallback(base::BindRepeating(
      [](bool* called, const media::DataSource*) { *called = true; },
      base::Unretained(&tainted_called)));
  WebURLResponse response = response_generator_->GenerateResponse(416);
  response.SetType(network::mojom::blink::FetchResponseType::kOpaque);
  Respond(response);
  EXPECT_TRUE(tainted_called);
  EXPECT_TRUE(data_source_->WouldTaintOrigin());
  EXPECT_FALSE(loading());
  Stop();
}

// Special carve-out for Apache versions that choose to return a 200 for
// Range:0- ("because it's more efficient" than a 206)
TEST_F(MultiBufferDataSourceTest, Range_SupportedButReturned200) {
  Initialize(kHttpUrl, true);
  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  WebURLResponse response = response_generator_->Generate200();
  response.SetHttpHeaderField(WebString("Accept-Ranges"), WebString("bytes"));
  Respond(response);

  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);

  EXPECT_TRUE(loading());
  EXPECT_FALSE(data_source_->IsStreaming());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Range_MissingContentRange) {
  Initialize(kHttpUrl, false);
  Respond(response_generator_->Generate206(
      0, TestResponseGenerator::kNoContentRange));

  EXPECT_FALSE(loading());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Range_MissingContentLength) {
  Initialize(kHttpUrl, true);

  // It'll manage without a Content-Length response.
  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  Respond(response_generator_->Generate206(
      0, TestResponseGenerator::kNoContentLength));

  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);

  EXPECT_TRUE(loading());
  EXPECT_FALSE(data_source_->IsStreaming());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Range_WrongContentRange) {
  Initialize(kHttpUrl, false);

  // Now it's done and will fail.
  Respond(response_generator_->Generate206(1337));

  EXPECT_FALSE(loading());
  Stop();
}

// Test the case where the initial response from the server indicates that
// Range requests are supported, but a later request prove otherwise.
TEST_F(MultiBufferDataSourceTest, Range_ServerLied) {
  InitializeWith206Response();

  // Read causing a new request to be made, we will discard the data that
  // was already read in the first request.
  ReadAt(kFarReadPosition);

  // Return a 200 in response to a range request.
  EXPECT_CALL(*this, ReadCallback(media::DataSource::kReadError));
  Respond(response_generator_->Generate200());

  EXPECT_TRUE(loading());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, GetUrlDataOrigin_NoDataOrigin) {
  InitializeWith200Response();
  // Without a data origin, it should fallback to url() via
  // GetUrlAfterRedirects().
  EXPECT_EQ(data_source_->GetUrlDataOrigin(), GURL(kHttpUrl));
  Stop();
}

TEST_F(MultiBufferDataSourceTest, GetUrlDataOrigin_WithDataOrigin) {
  Initialize(kHttpUrl, true);

  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  WebURLResponse response = response_generator_->Generate200();
  response.SetCurrentRequestUrl(KURL(kHttpDifferentOriginUrl));
  Respond(response);

  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);

  // Without an HTTP redirect, `GetUrlAfterRedirects()` stays at `kHttpUrl`
  // while `GetUrlDataOrigin()` reflects `response.ResponseUrl()`.
  EXPECT_FALSE(data_source_->DidRedirect());
  EXPECT_EQ(data_source_->GetUrlAfterRedirects(), GURL(kHttpUrl));
  EXPECT_EQ(data_source_->GetUrlDataOrigin(), GURL(kHttpDifferentOriginUrl));
  Stop();
}

TEST_F(MultiBufferDataSourceTest,
       GetUrlDataOrigin_SyntheticServiceWorkerResponse) {
  using network::mojom::blink::FetchResponseType;
  constexpr char kSameOriginSyntheticUrl[] =
      "http://localhost/dir/synthetic.m3u8";
  constexpr char kCrossOriginSyntheticUrl[] =
      "http://127.0.0.1/dir/synthetic.m3u8";
  constexpr char kSameOriginForgedUrl[] = "http://localhost/dir/forged.m3u8";
  constexpr char kCrossOriginForgedUrl[] = "http://127.0.0.1/dir/forged.m3u8";
  constexpr char kSameOriginRedirectUrl[] = "http://localhost/dir/redir.m3u8";
  constexpr char kCrossOriginRedirectUrl[] = "http://127.0.0.1/dir/redir.m3u8";
  constexpr char kOpaqueOriginUrl[] = "http://localhost/dir/opaque.m3u8";

  // 1. Same-origin direct `new Response()` preserves the request URL and path.
  security_origin_ = SecurityOrigin::CreateFromString(kHttpUrl);
  InitializeWithCors(kSameOriginSyntheticUrl, true, UrlData::CORS_ANONYMOUS);
  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  WebURLResponse synthetic = response_generator_->Generate200();
  synthetic.SetType(FetchResponseType::kDefault);
  synthetic.SetWasFetchedViaServiceWorker(true);
  Respond(synthetic);
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);
  EXPECT_EQ(data_source_->GetUrlDataOrigin(), GURL(kSameOriginSyntheticUrl));
  Stop();

  // 2. Cross-origin direct `new Response()` resolves to the bare frame origin.
  InitializeWithCors(kCrossOriginSyntheticUrl, true, UrlData::CORS_ANONYMOUS);
  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  synthetic = response_generator_->Generate200();
  synthetic.SetType(FetchResponseType::kDefault);
  synthetic.SetWasFetchedViaServiceWorker(true);
  Respond(synthetic);
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);
  EXPECT_EQ(data_source_->GetUrlDataOrigin(), GURL("http://localhost/"));
  Stop();

  // 3. Cached `kBasic` response with a forged cross-origin URL list resolves to
  // the frame origin (preserving the path only when the request is same-origin)
  // rather than the forged victim URL.
  InitializeWithCors(kSameOriginForgedUrl, true, UrlData::CORS_ANONYMOUS);
  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  WebURLResponse forged = response_generator_->Generate200();
  forged.SetType(FetchResponseType::kBasic);
  forged.SetWasFetchedViaServiceWorker(true);
  forged.SetUrlListViaServiceWorker(
      std::vector<WebURL>{KURL(kCrossOriginForgedUrl)});
  Respond(forged);
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);
  EXPECT_EQ(data_source_->GetUrlDataOrigin(), GURL(kSameOriginForgedUrl));
  Stop();

  InitializeWithCors(kCrossOriginForgedUrl, true, UrlData::CORS_ANONYMOUS);
  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  forged = response_generator_->Generate200();
  forged.SetType(FetchResponseType::kBasic);
  forged.SetWasFetchedViaServiceWorker(true);
  forged.SetUrlListViaServiceWorker(
      std::vector<WebURL>{KURL(kCrossOriginForgedUrl)});
  Respond(forged);
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);
  EXPECT_EQ(data_source_->GetUrlDataOrigin(), GURL("http://localhost/"));
  Stop();

  // 4. Tainted synthetic response (after a no-cors cross-origin SW redirect)
  // returns an empty URL.
  Initialize(kSameOriginRedirectUrl, true);
  WebURLResponse sw_redirect{KURL(kSameOriginRedirectUrl)};
  sw_redirect.SetHttpStatusCode(302);
  sw_redirect.SetWasFetchedViaServiceWorker(true);
  ASSERT_TRUE(data_provider()->WillFollowRedirect(
      WebURL(KURL(kCrossOriginRedirectUrl)), sw_redirect));
  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  synthetic = response_generator_->Generate200();
  synthetic.SetType(FetchResponseType::kDefault);
  synthetic.SetWasFetchedViaServiceWorker(true);
  Respond(synthetic);
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);
  EXPECT_TRUE(data_source_->WouldTaintOrigin());
  EXPECT_TRUE(data_source_->GetUrlDataOrigin().is_empty());
  Stop();

  // 5. Unique opaque `security_origin_` returns an empty URL.
  security_origin_ = SecurityOrigin::CreateUniqueOpaque();
  InitializeWithCors(kOpaqueOriginUrl, true, UrlData::CORS_ANONYMOUS);
  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  synthetic = response_generator_->Generate200();
  synthetic.SetType(FetchResponseType::kDefault);
  synthetic.SetWasFetchedViaServiceWorker(true);
  Respond(synthetic);
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);
  EXPECT_TRUE(data_source_->GetUrlDataOrigin().is_empty());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Http_AbortWhileReading) {
  InitializeWith206Response();

  // Make sure there's a pending read -- we'll expect it to error.
  ReadAt(kFileSize);

  // Abort!!!
  EXPECT_CALL(*this, ReadCallback(media::DataSource::kAborted));
  data_source_->Abort();
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(loading());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, File_AbortWhileReading) {
  InitializeWithFileResponse();

  // Make sure there's a pending read -- we'll expect it to error.
  ReadAt(kFileSize);

  // Abort!!!
  EXPECT_CALL(*this, ReadCallback(media::DataSource::kAborted));
  data_source_->Abort();
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(loading());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Http_Retry) {
  InitializeWith206Response();

  // Read to advance our position.
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(0);

  // Issue a pending read but terminate the connection to force a retry.
  ReadAt(kDataSize);
  FinishLoading();
  Start();
  Respond(response_generator_->Generate206(kDataSize));

  // Complete the read.
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 2));
  ReceiveData(kDataSize);

  EXPECT_TRUE(loading());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Http_RetryOnError) {
  InitializeWith206Response();

  // Read to advance our position.
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(0);

  // Issue a pending read but trigger an error to force a retry.
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 2));
  ReadAt(kDataSize);
  base::RunLoop run_loop;
  data_provider()->DidFail(response_generator_->GenerateError());
  data_provider()->RunOnStart(run_loop.QuitClosure());
  run_loop.Run();
  Respond(response_generator_->Generate206(kDataSize));
  ReceiveData(kDataSize);
  FinishLoading();
  EXPECT_FALSE(loading());
  Stop();
}

// Make sure that we prefetch across partial responses. (crbug.com/41192138).
TEST_F(MultiBufferDataSourceTest, Http_PartialResponsePrefetch) {
  Initialize(kHttpUrl, true);
  WebURLResponse response1 =
      response_generator_->GeneratePartial206(0, kDataSize - 1);
  WebURLResponse response2 =
      response_generator_->GeneratePartial206(kDataSize, kDataSize * 3 - 1);

  EXPECT_CALL(host_, SetTotalBytes(kFileSize));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 3));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 2));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  EXPECT_CALL(*this, ReadCallback(kDataSize));

  Respond(response1);
  ReceiveData(kDataSize);
  ReadAt(0);
  EXPECT_TRUE(loading());

  FinishLoading();
  Start();
  Respond(response2);
  ReceiveData(kDataSize);
  ReceiveData(kDataSize);
  FinishLoading();
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Http_PartialResponse) {
  Initialize(kHttpUrl, true);
  WebURLResponse response1 =
      response_generator_->GeneratePartial206(0, kDataSize - 1);
  WebURLResponse response2 =
      response_generator_->GeneratePartial206(kDataSize, kDataSize * 2 - 1);
  // The origin URL of response1 and response2 are same. So no error should
  // occur.
  ExecuteMixedResponseSuccessTest(response1, response2);
}

TEST_F(MultiBufferDataSourceTest,
       Http_MixedResponse_RedirectedToDifferentPathResponse) {
  Initialize(kHttpUrl, true);
  WebURLResponse response1 =
      response_generator_->GeneratePartial206(0, kDataSize - 1);
  WebURLResponse response2 =
      response_generator_->GeneratePartial206(kDataSize, kDataSize * 2 - 1);
  response2.SetCurrentRequestUrl(KURL(kHttpDifferentPathUrl));
  // The origin URL of response1 and response2 are same. So no error should
  // occur.
  ExecuteMixedResponseSuccessTest(response1, response2);
}

TEST_F(MultiBufferDataSourceTest,
       Http_MixedResponse_RedirectedToDifferentOriginResponse) {
  Initialize(kHttpUrl, true);
  WebURLResponse response1 =
      response_generator_->GeneratePartial206(0, kDataSize - 1);
  WebURLResponse response2 =
      response_generator_->GeneratePartial206(kDataSize, kDataSize * 2 - 1);
  response2.SetCurrentRequestUrl(KURL(kHttpDifferentOriginUrl));
  // The origin URL of response1 and response2 are different. So an error should
  // occur.
  ExecuteMixedResponseFailureTest(response1, response2);
}

TEST_F(MultiBufferDataSourceTest,
       Http_MixedResponse_ServiceWorkerGeneratedResponseAndNormalResponse) {
  Initialize(kHttpUrl, true);
  WebURLResponse response1 =
      response_generator_->GeneratePartial206(0, kDataSize - 1);
  response1.SetWasFetchedViaServiceWorker(true);
  WebURLResponse response2 =
      response_generator_->GeneratePartial206(kDataSize, kDataSize * 2 - 1);
  // response1 is generated in a Service Worker but response2 is from a native
  // server. So an error should occur.
  ExecuteMixedResponseFailureTest(response1, response2);
}

TEST_F(MultiBufferDataSourceTest,
       Http_MixedResponse_ServiceWorkerProxiedAndSameURLResponse) {
  security_origin_ = SecurityOrigin::CreateFromString(kHttpUrl);
  Initialize(kHttpUrl, true);
  WebURLResponse response1 =
      response_generator_->GeneratePartial206(0, kDataSize - 1);
  response1.SetWasFetchedViaServiceWorker(true);
  std::vector<WebURL> url_list = {KURL(kHttpUrl)};
  response1.SetUrlListViaServiceWorker(url_list);
  WebURLResponse response2 =
      response_generator_->GeneratePartial206(kDataSize, kDataSize * 2 - 1);
  // The origin URL of response1 and response2 are same. So no error should
  // occur.
  ExecuteMixedResponseSuccessTest(response1, response2);
}

TEST_F(MultiBufferDataSourceTest,
       Http_MixedResponse_ServiceWorkerProxiedAndDifferentPathResponse) {
  security_origin_ = SecurityOrigin::CreateFromString(kHttpUrl);
  Initialize(kHttpUrl, true);
  WebURLResponse response1 =
      response_generator_->GeneratePartial206(0, kDataSize - 1);
  response1.SetWasFetchedViaServiceWorker(true);
  std::vector<WebURL> url_list = {KURL(kHttpDifferentPathUrl)};
  response1.SetUrlListViaServiceWorker(url_list);
  WebURLResponse response2 =
      response_generator_->GeneratePartial206(kDataSize, kDataSize * 2 - 1);
  // The origin URL of response1 and response2 are same. So no error should
  // occur.
  ExecuteMixedResponseSuccessTest(response1, response2);
}

TEST_F(MultiBufferDataSourceTest,
       Http_MixedResponse_ServiceWorkerProxiedAndDifferentOriginResponse) {
  Initialize(kHttpUrl, true);
  WebURLResponse response1 =
      response_generator_->GeneratePartial206(0, kDataSize - 1);
  response1.SetWasFetchedViaServiceWorker(true);
  std::vector<WebURL> url_list = {KURL(kHttpDifferentOriginUrl)};
  response1.SetUrlListViaServiceWorker(url_list);
  WebURLResponse response2 =
      response_generator_->GeneratePartial206(kDataSize, kDataSize * 2 - 1);
  // The origin URL of response1 and response2 are different. So an error should
  // occur.
  ExecuteMixedResponseFailureTest(response1, response2);
}

TEST_F(MultiBufferDataSourceTest,
       Http_MixedResponse_ServiceWorkerProxiedAndDifferentOriginResponseCors) {
  InitializeWithCors(kHttpUrl, true, UrlData::CORS_ANONYMOUS);
  WebURLResponse response1 =
      response_generator_->GeneratePartial206(0, kDataSize - 1);
  response1.SetWasFetchedViaServiceWorker(true);
  std::vector<WebURL> url_list = {KURL(kHttpDifferentOriginUrl)};
  response1.SetUrlListViaServiceWorker(url_list);
  WebURLResponse response2 =
      response_generator_->GeneratePartial206(kDataSize, kDataSize * 2 - 1);
  // The origin URL of response1 and response2 are different, but a CORS check
  // has been passed for each request, so expect success.
  ExecuteMixedResponseSuccessTest(response1, response2);
}

TEST_F(MultiBufferDataSourceTest, File_Retry) {
  InitializeWithFileResponse();

  // Read to advance our position.
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(0);

  // Issue a pending read but terminate the connection to force a retry.
  ReadAt(kDataSize);
  FinishLoading();
  Start();
  Respond(response_generator_->GenerateFileResponse(kDataSize));

  // Complete the read.
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReceiveData(kDataSize);

  EXPECT_TRUE(loading());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Http_TooManyRetries) {
  InitializeWith206Response();

  // Make sure there's a pending read -- we'll expect it to error.
  ReadAt(kDataSize);

  for (int i = 0; i < ResourceMultiBufferDataProvider::kMaxRetries; i++) {
    FailLoading();
    Start();
    Respond(response_generator_->Generate206(kDataSize));
  }

  // Stop() will also cause the readback to be called with kReadError, but
  // we want to make sure it was called during FailLoading().
  bool failed_ = false;
  EXPECT_CALL(*this, ReadCallback(media::DataSource::kReadError))
      .WillOnce(Assign(&failed_, true));
  FailLoading();
  EXPECT_TRUE(failed_);
  EXPECT_FALSE(loading());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, File_TooManyRetries) {
  InitializeWithFileResponse();

  // Make sure there's a pending read -- we'll expect it to error.
  ReadAt(kDataSize);

  for (int i = 0; i < ResourceMultiBufferDataProvider::kMaxRetries; i++) {
    FailLoading();
    Start();
    Respond(response_generator_->Generate206(kDataSize));
  }

  // Stop() will also cause the readback to be called with kReadError, but
  // we want to make sure it was called during FailLoading().
  bool failed_ = false;
  EXPECT_CALL(*this, ReadCallback(media::DataSource::kReadError))
      .WillOnce(Assign(&failed_, true));
  FailLoading();
  EXPECT_TRUE(failed_);
  EXPECT_FALSE(loading());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, File_InstanceSizeUnknown) {
  Initialize(kFileUrl, false);

  Respond(
      response_generator_->GenerateFileResponse(media::DataSource::kReadError));
  ReceiveData(kDataSize);

  EXPECT_FALSE(data_source_->downloading());
  EXPECT_FALSE(loading());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, File_Successful) {
  InitializeWithFileResponse();

  EXPECT_TRUE(loading());
  EXPECT_FALSE(data_source_->IsStreaming());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, StopDuringRead) {
  InitializeWith206Response();

  uint8_t buffer[256];
  data_source_->Read(
      kDataSize, buffer,
      BindOnce(&MultiBufferDataSourceTest::ReadCallback, Unretained(this)));

  // The outstanding read should fail before the stop callback runs.
  {
    InSequence s;
    EXPECT_CALL(*this, ReadCallback(media::DataSource::kReadError));
    data_source_->Stop();
  }
  base::RunLoop().RunUntilIdle();
}

TEST_F(MultiBufferDataSourceTest, DefaultValues) {
  InitializeWith206Response();

  // Ensure we have sane values for default loading scenario.
  EXPECT_EQ(MultiBufferDataSource::AUTO, preload());
  EXPECT_EQ(2 << 20, preload_low());
  EXPECT_EQ(3 << 20, preload_high());

  EXPECT_EQ(0, data_source_bitrate());
  EXPECT_EQ(0.0, data_source_playback_rate());

  EXPECT_TRUE(loading());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, SetBitrate) {
  InitializeWith206Response();

  data_source_->SetBitrate(1234);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1234, data_source_bitrate());

  // Read so far ahead to cause the loader to get recreated.
  TestMultiBufferDataProvider* old_loader = data_provider();
  ReadAt(kFarReadPosition);
  Respond(response_generator_->Generate206(kFarReadPosition));

  // Verify loader changed but still has same bitrate.
  EXPECT_NE(old_loader, data_provider());

  EXPECT_TRUE(loading());
  EXPECT_CALL(*this, ReadCallback(media::DataSource::kReadError));
  Stop();
}

TEST_F(MultiBufferDataSourceTest, MediaPlaybackRateChanged) {
  InitializeWith206Response();

  data_source_->OnMediaPlaybackRateChanged(2.0);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(2.0, data_source_playback_rate());

  // Read so far ahead to cause the loader to get recreated.
  TestMultiBufferDataProvider* old_loader = data_provider();
  ReadAt(kFarReadPosition);
  Respond(response_generator_->Generate206(kFarReadPosition));

  // Verify loader changed but still has same playback rate.
  EXPECT_NE(old_loader, data_provider());

  EXPECT_TRUE(loading());
  EXPECT_CALL(*this, ReadCallback(media::DataSource::kReadError));
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Http_Read) {
  InitializeWith206Response();

  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(0, kDataSize * 2);

  ReadAt(kDataSize, kDataSize);
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  EXPECT_CALL(host_,
              AddBufferedByteRange(kDataSize, kDataSize + kDataSize / 2));
  ReceiveData(kDataSize / 2);
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 2));
  ReceiveData(kDataSize / 2);

  EXPECT_TRUE(data_source_->downloading());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Http_ShareData) {
  InitializeWith206Response();

  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(0, kDataSize * 2);

  ReadAt(kDataSize, kDataSize);
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  EXPECT_CALL(host_,
              AddBufferedByteRange(kDataSize, kDataSize + kDataSize / 2));
  ReceiveData(kDataSize / 2);
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 2));
  ReceiveData(kDataSize / 2);

  EXPECT_TRUE(data_source_->downloading());

  StrictMock<MockBufferedDataSourceHost> host2;
  media_log_ = std::make_unique<NiceMock<media::MockMediaLog>>();
  MockMultiBufferDataSource source2(
      task_runner_,
      url_index_.GetByUrl(KURL(kHttpUrl), UrlData::CORS_UNSPECIFIED,
                          UrlData::kNormal, security_origin_),
      media_log_.get(), &host2);
  source2.SetPreload(preload_);

  EXPECT_CALL(*this, OnInitialize(true));

  // This call would not be expected if we were not sharing data.
  EXPECT_CALL(host2, SetTotalBytes(response_generator_->content_length()));
  EXPECT_CALL(host2, AddBufferedByteRange(0, kDataSize * 2));
  source2.Initialize(
      BindOnce(&MultiBufferDataSourceTest::OnInitialize, Unretained(this)));
  base::RunLoop().RunUntilIdle();

  // Always loading after initialize.
  EXPECT_EQ(source2.downloading(), true);

  Stop();
}

TEST_F(MultiBufferDataSourceTest, Http_ShareData_AtLeastOneProgress) {
  // Initialize the first provider.
  Initialize(kHttpUrl, true, kFileSize);
  ASSERT_EQ(test_data_providers.size(), 1u);
  auto* provider1 = *test_data_providers.begin();

  // Initialize the second provider before the first receives any response.
  StrictMock<MockBufferedDataSourceHost> host2;
  media_log_ = std::make_unique<NiceMock<media::MockMediaLog>>();
  MockMultiBufferDataSource source2(
      task_runner_,
      url_index_.GetByUrl(KURL(kHttpUrl), UrlData::CORS_UNSPECIFIED,
                          UrlData::kNormal, security_origin_),
      media_log_.get(), &host2);
  source2.SetPreload(preload_);
  source2.Initialize(base::DoNothing());

  ASSERT_EQ(test_data_providers.size(), 2u);
  TestMultiBufferDataProvider* provider2 = nullptr;
  for (auto* provider : test_data_providers) {
    if (provider != provider1) {
      provider2 = provider;
      break;
    }
  }
  ASSERT_TRUE(provider2);

  // Respond to the first provider w/ a response and data.
  const auto total_bytes = response_generator_->content_length();
  EXPECT_CALL(host_, SetTotalBytes(total_bytes));
  provider1->DidReceiveResponse(response_generator_->Generate206(0));
  EXPECT_CALL(host_, AddBufferedByteRange(0, testing::Ge(total_bytes)))
      .Times(testing::AtLeast(1));

  auto data =
      base::HeapArray<char>::Uninit(base::checked_cast<size_t>(total_bytes));
  std::ranges::fill(data, 0xA5);  // Arbitrary non-zero value.
  provider1->DidReceiveData(data);
  provider1->DidFinishLoading();
  task_environment_.RunUntilIdle();

  // Now respond to the second provider, it should merge with the first since
  // it can share the previous data. Note: MultiBuffer provides byte ranges in
  // terms of block units, so the buffered range may exceed total bytes.
  EXPECT_CALL(host2, AddBufferedByteRange(0, testing::Ge(total_bytes)));
  EXPECT_CALL(host2, SetTotalBytes(total_bytes));
  provider2->DidReceiveResponse(response_generator_->Generate206(0));
  provider1 = provider2 = nullptr;  // May have been released at this point.

  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(0, kDataSize);
  task_environment_.RunUntilIdle();

  // Expectations should be met before Stop() is called.
  testing::Mock::VerifyAndClear(&host_);
  testing::Mock::VerifyAndClear(&host2);

  data_source_->Stop();
  task_environment_.RunUntilIdle();
}

TEST_F(MultiBufferDataSourceTest, Http_Read_Seek) {
  InitializeWith206Response();

  // Read a bit from the beginning.
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(0);

  // Simulate a seek by reading a bit beyond kDataSize.
  ReadAt(kDataSize * 2);

  // We receive data leading up to but not including our read.
  // No notification will happen, since it's progress outside
  // of our current range.
  ReceiveData(kDataSize);

  // We now receive the rest of the data for our read.
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 3));
  ReceiveData(kDataSize);

  EXPECT_TRUE(data_source_->downloading());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, File_Read) {
  InitializeWithFileResponse();

  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(0, kDataSize * 2);

  ReadAt(kDataSize, kDataSize);
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReceiveData(kDataSize);

  Stop();
}

TEST_F(MultiBufferDataSourceTest, Http_FinishLoading) {
  InitializeWith206Response();

  EXPECT_TRUE(data_source_->downloading());
  // premature didFinishLoading() will cause a retry.
  FinishLoading();
  EXPECT_TRUE(data_source_->downloading());

  Stop();
}

TEST_F(MultiBufferDataSourceTest, File_FinishLoading) {
  InitializeWithFileResponse();

  ReceiveData(kDataSize);

  EXPECT_FALSE(data_source_->downloading());
  // premature didFinishLoading() will cause a retry.
  FinishLoading();
  EXPECT_FALSE(data_source_->downloading());

  Stop();
}

TEST_F(MultiBufferDataSourceTest, LocalResource_DeferStrategy) {
  InitializeWithFileResponse();

  EXPECT_EQ(MultiBufferDataSource::AUTO, preload());
  EXPECT_TRUE(is_local_source());
  CheckCapacityDefer();

  data_source_->OnMediaIsPlaying();
  CheckCapacityDefer();

  Stop();
}

TEST_F(MultiBufferDataSourceTest, LocalResource_PreloadMetadata_DeferStrategy) {
  set_preload(MultiBufferDataSource::METADATA);
  InitializeWithFileResponse();

  EXPECT_EQ(MultiBufferDataSource::METADATA, preload());
  EXPECT_TRUE(is_local_source());
  CheckReadThenDefer();

  data_source_->OnMediaIsPlaying();
  CheckCapacityDefer();

  Stop();
}

TEST_F(MultiBufferDataSourceTest, ExternalResource_Reponse200_DeferStrategy) {
  InitializeWith200Response();

  EXPECT_EQ(MultiBufferDataSource::AUTO, preload());
  EXPECT_FALSE(is_local_source());
  EXPECT_FALSE(data_source_->range_supported());
  CheckCapacityDefer();

  data_source_->OnMediaIsPlaying();
  CheckCapacityDefer();

  Stop();
}

TEST_F(MultiBufferDataSourceTest,
       ExternalResource_Response200_PreloadMetadata_DeferStrategy) {
  set_preload(MultiBufferDataSource::METADATA);
  InitializeWith200Response();

  EXPECT_EQ(MultiBufferDataSource::METADATA, preload());
  EXPECT_FALSE(is_local_source());
  EXPECT_FALSE(data_source_->range_supported());
  CheckReadThenDefer();

  data_source_->OnMediaIsPlaying();
  CheckCapacityDefer();

  Stop();
}

TEST_F(MultiBufferDataSourceTest, ExternalResource_Reponse206_DeferStrategy) {
  InitializeWith206Response();

  EXPECT_EQ(MultiBufferDataSource::AUTO, preload());
  EXPECT_FALSE(is_local_source());
  EXPECT_TRUE(data_source_->range_supported());
  CheckCapacityDefer();

  data_source_->OnMediaIsPlaying();
  CheckCapacityDefer();

  set_might_be_reused_from_cache_in_future(true);
  data_source_->OnMediaIsPlaying();
  CheckCapacityDefer();

  Stop();
}

TEST_F(MultiBufferDataSourceTest,
       ExternalResource_Response206_PreloadMetadata_DeferStrategy) {
  set_preload(MultiBufferDataSource::METADATA);
  InitializeWith206Response();

  EXPECT_EQ(MultiBufferDataSource::METADATA, preload());
  EXPECT_FALSE(is_local_source());
  EXPECT_TRUE(data_source_->range_supported());
  CheckReadThenDefer();

  data_source_->OnMediaIsPlaying();
  CheckCapacityDefer();

  set_might_be_reused_from_cache_in_future(true);
  data_source_->OnMediaIsPlaying();
  CheckCapacityDefer();

  set_might_be_reused_from_cache_in_future(false);
  CheckCapacityDefer();

  Stop();
}

TEST_F(MultiBufferDataSourceTest, ExternalResource_Response206_VerifyDefer) {
  set_preload(MultiBufferDataSource::METADATA);
  InitializeWith206Response();

  EXPECT_EQ(MultiBufferDataSource::METADATA, preload());
  EXPECT_FALSE(is_local_source());
  EXPECT_TRUE(data_source_->range_supported());
  CheckReadThenDefer();

  // Read a bit from the beginning.
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(0);

  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 2));
  ReceiveData(kDataSize);

  ASSERT_TRUE(active_loader());
  EXPECT_TRUE(data_provider()->deferred());
}

TEST_F(MultiBufferDataSourceTest,
       ExternalResource_Response206_CancelAfterDefer) {
  set_preload(MultiBufferDataSource::METADATA);
  InitializeWith206Response();

  EXPECT_EQ(MultiBufferDataSource::METADATA, preload());
  EXPECT_FALSE(is_local_source());

  EXPECT_TRUE(data_source_->range_supported());
  CheckReadThenDefer();

  ReadAt(kDataSize);

  data_source_->StopPreloading();
  ASSERT_TRUE(active_loader());

  EXPECT_CALL(*this, ReadCallback(kDataSize));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 2));
  ReceiveData(kDataSize);

  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 3));
  ReceiveData(kDataSize);

  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 4));
  ReceiveData(kDataSize);

  EXPECT_FALSE(active_loader_allownull());
}

// This test tries to trigger an edge case where the read callback
// never happens because the reader is deleted before that happens.
TEST_F(MultiBufferDataSourceTest,
       ExternalResource_Response206_CancelAfterDefer2) {
  set_preload(MultiBufferDataSource::METADATA);
  InitializeWith206Response();

  EXPECT_EQ(MultiBufferDataSource::METADATA, preload());
  EXPECT_FALSE(is_local_source());

  EXPECT_TRUE(data_source_->range_supported());
  CheckReadThenDefer();

  ReadAt(kDataSize);

  data_source_->StopPreloading();
  ASSERT_TRUE(active_loader());

  EXPECT_CALL(*this, ReadCallback(kDataSize));
  EXPECT_CALL(host_, AddBufferedByteRange(kDataSize, kDataSize + 2000));

  ReceiveDataLow(2000);
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 2 + 2000));
  EXPECT_CALL(host_, AddBufferedByteRange(kDataSize * 2, kDataSize * 2 + 2000));
  ReceiveDataLow(kDataSize);

  base::RunLoop().RunUntilIdle();

  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 3 + 2000));
  ReceiveData(kDataSize);

  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 4 + 2000));
  ReceiveData(kDataSize);

  EXPECT_FALSE(active_loader_allownull());
}

// This test tries to trigger an edge case where the read callback
// never happens because the reader is deleted before that happens.
TEST_F(MultiBufferDataSourceTest,
       ExternalResource_Response206_CancelAfterDefer3) {
  set_preload(MultiBufferDataSource::METADATA);
  InitializeWith206Response();

  EXPECT_EQ(MultiBufferDataSource::METADATA, preload());
  EXPECT_FALSE(is_local_source());

  EXPECT_TRUE(data_source_->range_supported());
  CheckReadThenDefer();

  ReadAt(kDataSize);
  ASSERT_TRUE(active_loader());

  EXPECT_CALL(*this, ReadCallback(kDataSize));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 2));
  ReceiveData(kDataSize);

  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 3));
  ReceiveData(kDataSize);

  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 4));
  ReceiveData(kDataSize);
  EXPECT_EQ(data_source_->downloading(), false);
  data_source_->Read(
      kDataSize * 10,
      base::span(buffer_).first(base::checked_cast<size_t>(kDataSize)),
      BindOnce(&MultiBufferDataSourceTest::ReadCallback, Unretained(this)));
  data_source_->StopPreloading();
  EXPECT_TRUE(active_loader_allownull());
  EXPECT_CALL(*this, ReadCallback(-1));
  Stop();
}

TEST_F(MultiBufferDataSourceTest,
       ExternalResource_Response206_CancelAfterPlay) {
  set_preload(MultiBufferDataSource::METADATA);
  InitializeWith206Response();

  EXPECT_EQ(MultiBufferDataSource::METADATA, preload());
  EXPECT_FALSE(is_local_source());

  EXPECT_TRUE(data_source_->range_supported());
  CheckReadThenDefer();

  ReadAt(kDataSize);

  // Marking the media as playing should prevent deferral. It also tells the
  // data source to start buffering beyond the initial load.
  EXPECT_FALSE(data_source_->cancel_on_defer_for_testing());
  data_source_->OnMediaIsPlaying();
  data_source_->StopPreloading();
  CheckCapacityDefer();
  ASSERT_TRUE(active_loader());

  // Read a bit from the beginning and ensure deferral hasn't happened yet.
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 2));
  ReceiveData(kDataSize);
  ASSERT_TRUE(active_loader());
  data_source_->StopPreloading();
  EXPECT_TRUE(data_source_->cancel_on_defer_for_testing());
  ASSERT_TRUE(active_loader());
  ASSERT_FALSE(data_provider()->deferred());

  // Deliver data until capacity is reached and verify deferral.
  int bytes_received = 0;
  EXPECT_CALL(host_, AddBufferedByteRange(_, _)).Times(testing::AtLeast(1));
  while (active_loader_allownull() && !data_provider()->deferred()) {
    ReceiveData(kDataSize);
    bytes_received += kDataSize;
  }
  EXPECT_GT(bytes_received, 0);
  EXPECT_LT(bytes_received + kDataSize, kFileSize);
  EXPECT_FALSE(active_loader_allownull());

  // Verify playback resumes correctly too.
  data_source_->OnMediaIsPlaying();
  EXPECT_FALSE(data_source_->cancel_on_defer_for_testing());

  // A read from a previously buffered range won't create a new loader yet.
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(kDataSize);
  EXPECT_FALSE(active_loader_allownull());

  // Reads from an unbuffered range will though...
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(kFarReadPosition);

  // Receive enough data to exhaust current capacity which would destroy the
  // loader upon deferral if the flag hasn't been cleared properly.
  for (int i = 0; i <= (preload_high() / kDataSize) + 1; ++i) {
    ReceiveData(kDataSize);
    ASSERT_TRUE(active_loader());
  }
}

// This test triggers an edge case where request destination is not
// properly set to "audio" (crbug.com/12345). The edge case is triggered when
// preload omitted or is set to metadata, and a read from an unbuffered range
// takes place.
TEST_F(MultiBufferDataSourceTest,
       ExternalResource_Response206_CheckIsClientAudioElement) {
  set_preload(MultiBufferDataSource::METADATA);
  set_is_client_audio_element(true);
  InitializeWith206Response();
  EXPECT_EQ(MultiBufferDataSource::METADATA, preload());
  EXPECT_FALSE(is_local_source());
  EXPECT_TRUE(is_client_audio_element());
  EXPECT_TRUE(data_source_->range_supported());
  CheckReadThenDefer();

  // Reset the reader on defer. As a result, during the next unbuffered range
  // read, a locked resource loader will be created.
  data_source_->StopPreloading();

  // Deliver data until capacity is reached and verify deferral.
  int bytes_received = 0;
  EXPECT_CALL(host_, AddBufferedByteRange(_, _)).Times(testing::AtLeast(1));
  while (active_loader_allownull() && !data_provider()->deferred()) {
    ReceiveData(kDataSize);
    bytes_received += kDataSize;
  }
  EXPECT_GT(bytes_received, 0);
  EXPECT_LT(bytes_received + kDataSize, kFileSize);
  EXPECT_FALSE(active_loader_allownull());

  // Read from an unbuffered range will create a new resource loader.
  ReadAt(kFarReadPosition);
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  EXPECT_CALL(host_, AddBufferedByteRange(kFarReadPosition,
                                          kFarReadPosition + kDataSize));
  EXPECT_TRUE(is_client_audio_element());
  Respond(response_generator_->Generate206(kFarReadPosition));
  ReceiveData(kDataSize);

  Stop();
}

TEST_F(MultiBufferDataSourceTest, SeekPastEOF) {
  KURL url(kHttpUrl);
  media_log_ = std::make_unique<NiceMock<media::MockMediaLog>>();
  data_source_ = std::make_unique<MockMultiBufferDataSource>(
      task_runner_,
      url_index_.GetByUrl(url, UrlData::CORS_UNSPECIFIED, UrlData::kNormal,
                          security_origin_),
      media_log_.get(), &host_);
  data_source_->SetPreload(preload_);

  response_generator_ =
      std::make_unique<TestResponseGenerator>(url, kDataSize + 1);
  EXPECT_CALL(*this, OnInitialize(true));
  data_source_->Initialize(
      BindOnce(&MultiBufferDataSourceTest::OnInitialize, Unretained(this)));
  base::RunLoop().RunUntilIdle();

  // Not really loading until after OnInitialize is called.
  EXPECT_EQ(data_source_->downloading(), false);

  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  Respond(response_generator_->Generate206(0));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);

  // Read a bit from the beginning.
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(0);

  EXPECT_CALL(host_, AddBufferedByteRange(kDataSize, kDataSize + 1));
  ReceiveData(1);
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 3));
  FinishLoading();
  EXPECT_CALL(*this, ReadCallback(0));

  ReadAt(kDataSize + 5, kDataSize * 2);
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Http_RetryThenRedirect) {
  InitializeWith206Response();

  // Read to advance our position.
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(0);

  // Issue a pending read but trigger an error to force a retry.
  EXPECT_CALL(*this, ReadCallback(kDataSize - 10));
  ReadAt(kDataSize + 10, kDataSize - 10);
  base::RunLoop run_loop;
  data_provider()->DidFail(response_generator_->GenerateError());
  data_provider()->RunOnStart(run_loop.QuitClosure());
  run_loop.Run();

  // Server responds with a redirect.
  WebURL url{KURL(kHttpDifferentPathUrl)};
  WebURLResponse response{KURL(kHttpUrl)};
  response.SetHttpStatusCode(307);
  data_provider()->WillFollowRedirect(url, response);

  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 2));
  Respond(response_generator_->Generate206(kDataSize));
  ReceiveData(kDataSize);

  FinishLoading();
  EXPECT_FALSE(loading());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Http_NotStreamingAfterRedirect) {
  Initialize(kHttpUrl, true);

  // Server responds with a redirect.
  WebURL url{KURL(kHttpDifferentPathUrl)};
  WebURLResponse response{KURL(kHttpUrl)};
  response.SetHttpStatusCode(307);
  data_provider()->WillFollowRedirect(url, response);

  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  Respond(response_generator_->Generate206(0));

  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);

  EXPECT_FALSE(data_source_->IsStreaming());

  FinishLoading();
  EXPECT_FALSE(loading());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Http_RangeNotSatisfiableAfterRedirect) {
  Initialize(kHttpUrl, true);

  // Server responds with a redirect.
  WebURL url{KURL(kHttpDifferentPathUrl)};
  WebURLResponse response{KURL(kHttpUrl)};
  response.SetHttpStatusCode(307);
  data_provider()->WillFollowRedirect(url, response);

  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  Respond(response_generator_->GenerateResponse(416));
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Http_404AfterRedirect) {
  Initialize(kHttpUrl, false);

  // Server responds with a redirect.
  WebURL url{KURL(kHttpDifferentPathUrl)};
  WebURLResponse response{KURL(kHttpUrl)};
  response.SetHttpStatusCode(307);
  data_provider()->WillFollowRedirect(url, response);

  Respond(response_generator_->Generate404());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, PreserveCachingModeAfterRedirect) {
  KURL start("https://start.com");
  KURL redir("https://redir.com");
  media_log_ = std::make_unique<NiceMock<media::MockMediaLog>>();
  WebURL url{redir};
  WebURLResponse redirect_response(start);
  redirect_response.SetHttpStatusCode(307);
  WebURLResponse data_response(redir);
  data_response.SetHttpStatusCode(200);
  data_response.SetExpectedContentLength(kDataSize);
  data_response.SetHttpHeaderField(WebString("Accept-Ranges"),
                                   WebString("bytes"));

  // Create a data source for a url which redirects. This will create a new
  // UrlData that bypasses any cache lookups (but can still be added to the
  // cache). This will create a new UrlData object with the bypass flag set.
  // The redirection will create another UrlData object with the new url, which
  // will also be in bypass mode.
  {
    EXPECT_CALL(url_index_,
                NotifyNewUrlData(start, _, UrlData::kCacheDisabled));
    auto data_source = std::make_unique<MockMultiBufferDataSource>(
        task_runner_,
        url_index_.GetByUrl(start, UrlData::CORS_UNSPECIFIED,
                            UrlData::kCacheDisabled, security_origin_),
        media_log_.get(), &host_);
    data_source->SetPreload(preload_);
    auto response_generator =
        std::make_unique<TestResponseGenerator>(start, kFileSize);
    data_source->SetIsClientAudioElement(false);
    EXPECT_CALL(*this, OnInitialize(true));
    data_source->Initialize(
        BindOnce(&MultiBufferDataSourceTest::OnInitialize, Unretained(this)));
    base::RunLoop().RunUntilIdle();
    EXPECT_EQ(data_source->downloading(), false);
    EXPECT_CALL(url_index_,
                NotifyNewUrlData(redir, _, UrlData::kCacheDisabled));
    data_provider()->WillFollowRedirect(url, redirect_response);
    EXPECT_CALL(host_, AddBufferedByteRange(0, _));
    EXPECT_CALL(host_, SetTotalBytes(kDataSize));
    Respond(data_response);
    ReceiveData(kDataSize);
    base::RunLoop().RunUntilIdle();
  }

  // Make another data source for the same URL, but this time, make it in normal
  // cache mode. This will still create a new UrlData for the initial URL
  // because the redirect was temporary (307). The redirect will NOT create a
  // new UrlData however, because that one is cached, as the previous response
  // was a 200.
  {
    EXPECT_CALL(url_index_, NotifyNewUrlData(start, _, UrlData::kNormal));
    auto data_source = std::make_unique<MockMultiBufferDataSource>(
        task_runner_,
        url_index_.GetByUrl(start, UrlData::CORS_UNSPECIFIED, UrlData::kNormal,
                            security_origin_),
        media_log_.get(), &host_);
    data_source->SetPreload(preload_);
    auto response_generator =
        std::make_unique<TestResponseGenerator>(start, kFileSize);
    data_source->SetIsClientAudioElement(false);
    EXPECT_CALL(*this, OnInitialize(true));
    data_source->Initialize(
        BindOnce(&MultiBufferDataSourceTest::OnInitialize, Unretained(this)));
    base::RunLoop().RunUntilIdle();
    EXPECT_EQ(data_source->downloading(), false);
    EXPECT_CALL(url_index_, NotifyNewUrlData(redir, _, _)).Times(0);
    data_provider()->WillFollowRedirect(url, redirect_response);
    EXPECT_CALL(host_, AddBufferedByteRange(0, _)).Times(testing::AtLeast(1));
    EXPECT_CALL(host_, SetTotalBytes(kDataSize));
    Respond(data_response);
    ReceiveData(kDataSize);
    base::RunLoop().RunUntilIdle();
  }

  // Make another data source for the same URL, but again in bypass cache lookup
  // mode. This will create another UrlData object for the first URL, but then
  // will bypass the cached data and create another new UrlData object for the
  // redirection url.
  {
    EXPECT_CALL(url_index_,
                NotifyNewUrlData(start, _, UrlData::kCacheDisabled));
    auto data_source = std::make_unique<MockMultiBufferDataSource>(
        task_runner_,
        url_index_.GetByUrl(start, UrlData::CORS_UNSPECIFIED,
                            UrlData::kCacheDisabled, security_origin_),
        media_log_.get(), &host_);
    data_source->SetPreload(preload_);
    auto response_generator =
        std::make_unique<TestResponseGenerator>(start, kFileSize);
    data_source->SetIsClientAudioElement(false);
    EXPECT_CALL(*this, OnInitialize(true));
    data_source->Initialize(
        BindOnce(&MultiBufferDataSourceTest::OnInitialize, Unretained(this)));
    base::RunLoop().RunUntilIdle();
    EXPECT_EQ(data_source->downloading(), false);
    EXPECT_CALL(url_index_,
                NotifyNewUrlData(redir, _, UrlData::kCacheDisabled));
    data_provider()->WillFollowRedirect(url, redirect_response);
    EXPECT_CALL(host_, AddBufferedByteRange(0, _));
    EXPECT_CALL(host_, SetTotalBytes(kDataSize));
    Respond(data_response);
    ReceiveData(kDataSize);
    base::RunLoop().RunUntilIdle();
  }
}

TEST_F(MultiBufferDataSourceTest, LengthKnownAtEOF) {
  Initialize(kHttpUrl, true);
  // Server responds without content-length.
  WebURLResponse response = response_generator_->Generate200();
  response.ClearHttpHeaderField(WebString("Content-Length"));
  response.SetExpectedContentLength(kPositionNotSpecified);
  Respond(response);
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);
  int64_t len;
  EXPECT_FALSE(data_source_->GetSize(&len));
  EXPECT_TRUE(data_source_->IsStreaming());
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(0);

  ReadAt(kDataSize);
  EXPECT_CALL(host_, SetTotalBytes(kDataSize));
  EXPECT_CALL(*this, ReadCallback(0));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 2));
  FinishLoading();

  // Done loading, now we should know the length.
  EXPECT_TRUE(data_source_->GetSize(&len));
  EXPECT_EQ(kDataSize, len);
  Stop();
}

TEST_F(MultiBufferDataSourceTest, FileSizeLessThanBlockSize) {
  Initialize(kHttpUrl, true);
  KURL url(kHttpUrl);
  WebURLResponse response(url);
  response.SetHttpStatusCode(200);
  response.SetHttpHeaderField(
      WebString("Content-Length"),
      WebString::FromUtf8(base::NumberToString(kDataSize / 2)));
  response.SetExpectedContentLength(kDataSize / 2);
  Respond(response);
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize / 2));
  EXPECT_CALL(host_, SetTotalBytes(kDataSize / 2));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 2));
  ReceiveData(kDataSize / 2);
  FinishLoading();

  int64_t len = 0;
  EXPECT_TRUE(data_source_->GetSize(&len));
  EXPECT_EQ(kDataSize / 2, len);
  Stop();
}

TEST_F(MultiBufferDataSourceTest, ResponseTypeBasic) {
  InitializeWithCors(kHttpUrl, true, UrlData::CORS_ANONYMOUS);
  set_preload(MultiBufferDataSource::NONE);
  WebURLResponse response1 =
      response_generator_->GeneratePartial206(0, kDataSize - 1);
  response1.SetType(network::mojom::blink::FetchResponseType::kBasic);

  EXPECT_CALL(host_, SetTotalBytes(kFileSize));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  EXPECT_CALL(*this, ReadCallback(kDataSize));

  Respond(response1);
  ReceiveData(kDataSize);
  ReadAt(0);
  EXPECT_TRUE(loading());

  FinishLoading();
}

TEST_F(MultiBufferDataSourceTest, ResponseTypeCors) {
  InitializeWithCors(kHttpUrl, true, UrlData::CORS_ANONYMOUS);
  set_preload(MultiBufferDataSource::NONE);
  WebURLResponse response1 =
      response_generator_->GeneratePartial206(0, kDataSize - 1);
  response1.SetType(network::mojom::blink::FetchResponseType::kCors);

  EXPECT_CALL(host_, SetTotalBytes(kFileSize));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  EXPECT_CALL(*this, ReadCallback(kDataSize));

  Respond(response1);
  ReceiveData(kDataSize);
  ReadAt(0);
  EXPECT_TRUE(loading());

  FinishLoading();
}

TEST_F(MultiBufferDataSourceTest, ResponseTypeDefault) {
  InitializeWithCors(kHttpUrl, true, UrlData::CORS_ANONYMOUS);
  set_preload(MultiBufferDataSource::NONE);
  WebURLResponse response1 =
      response_generator_->GeneratePartial206(0, kDataSize - 1);
  response1.SetType(network::mojom::blink::FetchResponseType::kDefault);

  EXPECT_CALL(host_, SetTotalBytes(kFileSize));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  EXPECT_CALL(*this, ReadCallback(kDataSize));

  Respond(response1);
  ReceiveData(kDataSize);
  ReadAt(0);
  EXPECT_TRUE(loading());

  FinishLoading();
}

TEST_F(MultiBufferDataSourceTest, ResponseTypeOpaque) {
  InitializeWithCors(kHttpUrl, true, UrlData::CORS_ANONYMOUS);
  set_preload(MultiBufferDataSource::NONE);
  WebURLResponse response1 =
      response_generator_->GeneratePartial206(0, kDataSize - 1);
  response1.SetType(network::mojom::blink::FetchResponseType::kOpaque);

  EXPECT_CALL(host_, SetTotalBytes(kFileSize));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  EXPECT_CALL(*this, ReadCallback(kDataSize));

  Respond(response1);
  ReceiveData(kDataSize);
  ReadAt(0);
  EXPECT_TRUE(loading());

  FinishLoading();
}

TEST_F(MultiBufferDataSourceTest, ResponseTypeOpaqueOnLaterRange) {
  base::test::ScopedFeatureList feature_list(
      media::kDisallowMixedOpaqueMediaResponses);
  Initialize(kHttpUrl, true);
  WebURLResponse response1 =
      response_generator_->GeneratePartial206(0, kDataSize - 1);
  response1.SetType(network::mojom::blink::FetchResponseType::kCors);
  WebURLResponse response2 =
      response_generator_->GeneratePartial206(kDataSize, kDataSize * 2 - 1);
  response2.SetType(network::mojom::blink::FetchResponseType::kOpaque);
  ExecuteMixedResponseFailureTest(response1, response2);
}

TEST_F(MultiBufferDataSourceTest, ResponseTypeNonOpaqueAfterOpaqueRange) {
  base::test::ScopedFeatureList feature_list(
      media::kDisallowMixedOpaqueMediaResponses);
  Initialize(kHttpUrl, true);
  WebURLResponse response1 =
      response_generator_->GeneratePartial206(0, kDataSize - 1);
  response1.SetType(network::mojom::blink::FetchResponseType::kOpaque);
  WebURLResponse response2 =
      response_generator_->GeneratePartial206(kDataSize, kDataSize * 2 - 1);
  response2.SetType(network::mojom::blink::FetchResponseType::kCors);
  ExecuteMixedResponseFailureTest(response1, response2);
}

TEST_F(MultiBufferDataSourceTest, ResponseTypeOpaqueRedirect) {
  InitializeWithCors(kHttpUrl, true, UrlData::CORS_ANONYMOUS);
  set_preload(MultiBufferDataSource::NONE);
  WebURLResponse response1 =
      response_generator_->GeneratePartial206(0, kDataSize - 1);
  response1.SetType(network::mojom::blink::FetchResponseType::kOpaqueRedirect);

  EXPECT_CALL(host_, SetTotalBytes(kFileSize));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  EXPECT_CALL(*this, ReadCallback(kDataSize));

  Respond(response1);
  ReceiveData(kDataSize);
  ReadAt(0);
  EXPECT_TRUE(loading());

  FinishLoading();
}

TEST_F(MultiBufferDataSourceTest, EtagTest) {
  Initialize(kHttpUrl, true);

  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  WebURLResponse response = response_generator_->Generate206(0);
  const std::string etag("\"arglebargle glop-glyf?\"");
  response.SetHttpHeaderField(WebString("Etag"), WebString::FromUtf8(etag));
  Respond(response);
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);

  EXPECT_EQ(url_data()->etag(), etag);
}

TEST_F(MultiBufferDataSourceTest, CheckBufferSizes) {
  InitializeWith206Response(1 << 30);  // 1 gb

  data_source_->SetBitrate(1 << 20);  // 1 mbit / s
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1 << 20, data_source_bitrate());
  EXPECT_EQ(2 << 20, preload_low());
  EXPECT_EQ(3 << 20, preload_high());
  EXPECT_EQ(25 << 20, max_buffer_forward());
  EXPECT_EQ(2 << 20, max_buffer_backward());
  EXPECT_EQ(1572864 /* 1.5Mb */, buffer_size());

  data_source_->SetBitrate(8 << 20);  // 8 mbit / s
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(8 << 20, data_source_bitrate());
  EXPECT_EQ(10 << 20, preload_low());
  EXPECT_EQ(11 << 20, preload_high());
  EXPECT_EQ(25 << 20, max_buffer_forward());
  EXPECT_EQ(2 << 20, max_buffer_backward());
  EXPECT_EQ(12 << 20, buffer_size());

  data_source_->SetBitrate(16 << 20);  // 16 mbit / s
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(16 << 20, data_source_bitrate());
  EXPECT_EQ(20 << 20, preload_low());
  EXPECT_EQ(21 << 20, preload_high());
  EXPECT_EQ(25 << 20, max_buffer_forward());
  EXPECT_EQ(4 << 20, max_buffer_backward());
  EXPECT_EQ(24 << 20, buffer_size());

  data_source_->SetBitrate(32 << 20);  // 32 mbit / s
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(32 << 20, data_source_bitrate());
  EXPECT_EQ(40 << 20, preload_low());
  EXPECT_EQ(41 << 20, preload_high());
  EXPECT_EQ(41 << 20, max_buffer_forward());
  EXPECT_EQ(8 << 20, max_buffer_backward());
  EXPECT_EQ(48 << 20, buffer_size());

  data_source_->SetBitrate(80 << 20);  // 80 mbit / s
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(80 << 20, data_source_bitrate());
  EXPECT_EQ(50 << 20, preload_low());
  EXPECT_EQ(51 << 20, preload_high());
  EXPECT_EQ(51 << 20, max_buffer_forward());
  EXPECT_EQ(20 << 20, max_buffer_backward());
  EXPECT_EQ(71 << 20, buffer_size());
}

TEST_F(MultiBufferDataSourceTest, CheckBufferSizeForSmallFiles) {
  InitializeWith206Response();

  data_source_->SetBitrate(1 << 20);  // 1 mbit / s
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1 << 20, data_source_bitrate());
  EXPECT_EQ(2 << 20, preload_low());
  EXPECT_EQ(3 << 20, preload_high());
  EXPECT_EQ(25 << 20, max_buffer_forward());
  EXPECT_EQ(kFileSize * 2, max_buffer_backward());
  EXPECT_EQ(5013504 /* file size rounded up to blocks size */, buffer_size());

  data_source_->SetBitrate(80 << 20);  // 80 mbit / s
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(80 << 20, data_source_bitrate());
  EXPECT_EQ(50 << 20, preload_low());
  EXPECT_EQ(51 << 20, preload_high());
  EXPECT_EQ(51 << 20, max_buffer_forward());
  EXPECT_EQ(20 << 20, max_buffer_backward());
  EXPECT_EQ(5013504 /* file size rounded up to blocks size */, buffer_size());
}

TEST_F(MultiBufferDataSourceTest, CheckBufferSizeAfterReadingALot) {
  InitializeWith206Response();

  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(0);

  const int to_read = 40;

  for (int i = 1; i < to_read; i++) {
    EXPECT_CALL(*this, ReadCallback(kDataSize));
    EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * (i + 1)));
    ReadAt(i * kDataSize);
    ReceiveData(kDataSize);
  }

  data_source_->SetBitrate(1 << 20);  // 1 mbit / s
  base::RunLoop().RunUntilIdle();
  int64_t extra_buffer = to_read / 10 * kDataSize;
  EXPECT_EQ(1 << 20, data_source_bitrate());
  EXPECT_EQ((2 << 20) + extra_buffer, preload_low());
  EXPECT_EQ((3 << 20) + extra_buffer, preload_high());
  EXPECT_EQ(25 << 20, max_buffer_forward());
  EXPECT_EQ(kFileSize * 2, max_buffer_backward());
  EXPECT_EQ(5013504 /* file size rounded up to blocks size */, buffer_size());
}

// Provoke an edge case where the loading state may not end up transitioning
// back to "idle" when we're done loading.
TEST_F(MultiBufferDataSourceTest, Http_CheckLoadingTransition) {
  KURL url(kHttpUrl);
  media_log_ = std::make_unique<NiceMock<media::MockMediaLog>>();
  data_source_ = std::make_unique<MockMultiBufferDataSource>(
      task_runner_,
      url_index_.GetByUrl(url, UrlData::CORS_UNSPECIFIED, UrlData::kNormal,
                          security_origin_),
      media_log_.get(), &host_);
  data_source_->SetPreload(preload_);

  response_generator_ =
      std::make_unique<TestResponseGenerator>(url, kDataSize * 1);
  EXPECT_CALL(*this, OnInitialize(true));
  data_source_->Initialize(
      BindOnce(&MultiBufferDataSourceTest::OnInitialize, Unretained(this)));
  base::RunLoop().RunUntilIdle();

  // Not really loading until after OnInitialize is called.
  EXPECT_EQ(data_source_->downloading(), false);

  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  Respond(response_generator_->Generate206(0));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);

  EXPECT_EQ(data_source_->downloading(), true);
  EXPECT_CALL(host_, AddBufferedByteRange(kDataSize, kDataSize + 1));
  ReceiveDataLow(1);
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 3));
  data_provider()->DidFinishLoading();

  EXPECT_CALL(*this, ReadCallback(1));
  data_source_->Read(
      kDataSize, base::span(buffer_).first<2u>(),
      BindOnce(&MultiBufferDataSourceTest::ReadCallback, Unretained(this)));
  base::RunLoop().RunUntilIdle();

  // Make sure we're not downloading anymore.
  EXPECT_EQ(data_source_->downloading(), false);
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Http_Seek_Back) {
  InitializeWith206Response();

  // Read a bit from the beginning.
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(0);

  ReadAt(kDataSize);
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 2));
  ReceiveData(kDataSize);
  ReadAt(kDataSize * 2);
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 3));
  ReceiveData(kDataSize);

  // Read some data from far ahead.
  ReadAt(kFarReadPosition);
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  EXPECT_CALL(host_, AddBufferedByteRange(kFarReadPosition,
                                          kFarReadPosition + kDataSize));
  Respond(response_generator_->Generate206(kFarReadPosition));
  ReceiveData(kDataSize);

  // This should not close the current connection, because we have
  // more data buffered at this location than at kFarReadPosition.
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(0);
  data_source_->CallSeekTask();
  EXPECT_EQ(kFarReadPosition + kDataSize, loader()->Tell());

  // Again, no seek.
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(0);
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(kDataSize);
  data_source_->CallSeekTask();
  EXPECT_EQ(kFarReadPosition + kDataSize, loader()->Tell());

  // Still no seek
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(kFarReadPosition);
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(0);
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(kDataSize);
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(kDataSize * 2);
  data_source_->CallSeekTask();
  EXPECT_EQ(kFarReadPosition + kDataSize, loader()->Tell());

  // Read some data from far ahead, but right before where we read before.
  // This time we'll have one block buffered.
  ReadAt(kFarReadPosition - kDataSize);
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  EXPECT_CALL(host_, AddBufferedByteRange(kFarReadPosition - kDataSize,
                                          kFarReadPosition + kDataSize));
  Respond(response_generator_->Generate206(kFarReadPosition - kDataSize));
  ReceiveData(kDataSize);

  // No Seek
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(0);
  data_source_->CallSeekTask();
  EXPECT_EQ(kFarReadPosition, loader()->Tell());

  // Seek
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  ReadAt(kDataSize * 2);
  data_source_->CallSeekTask();
  EXPECT_EQ(kDataSize * 3, loader()->Tell());

  Stop();
}

TEST_F(MultiBufferDataSourceTest, FactoryCreation) {
  auto media_log = std::make_unique<NiceMock<media::MockMediaLog>>();
  bool redirect_called = false;
  MultiBufferDataSource::Factory factory(
      std::move(media_log),
      base::BindRepeating(
          [](UrlIndex* url_index,
             scoped_refptr<const SecurityOrigin> security_origin,
             const GURL& url, media::DataSource::CacheMode cache_mode,
             media::DataSource::EncodingMode encoding_mode,
             media::DataSource::CorsMode cors_mode,
             media::DataSource::FrameOriginPolicy frame_origin_policy,
             base::OnceCallback<void(scoped_refptr<UrlData>)> cb) {
            std::move(cb).Run(url_index->GetByUrl(
                KURL(url), UrlData::CORS_UNSPECIFIED,
                cache_mode == media::DataSource::CacheMode::kBypassCache
                    ? UrlData::kCacheDisabled
                    : UrlData::kNormal,
                std::move(security_origin), encoding_mode,
                UrlData::ServiceWorkerMode::kAllow, frame_origin_policy));
          },
          base::Unretained(&url_index_), security_origin_),
      /*is_audio_element=*/true,
      /*preload=*/media::DataSource::METADATA,
      base::BindRepeating(
          [](bool* called, const media::DataSource* source) { *called = true; },
          base::Unretained(&redirect_called)),
      /*tick_clock=*/nullptr, task_runner_);

  std::unique_ptr<media::CrossOriginDataSource> created_source;
  factory.Create(
      GURL(kHttpUrl), media::DataSource::CacheMode::kHitCache,
      media::DataSource::EncodingMode::kIdentity,
      media::DataSource::CorsMode::kDefault,
      media::DataSource::FrameOriginPolicy::kAllow,
      base::BindOnce(
          [](std::unique_ptr<media::CrossOriginDataSource>* out_source,
             std::unique_ptr<media::CrossOriginDataSource> source) {
            *out_source = std::move(source);
          },
          &created_source));
  base::RunLoop().RunUntilIdle();

  ASSERT_TRUE(created_source);
  MultiBufferDataSource* mb_source =
      static_cast<MultiBufferDataSource*>(created_source.get());

  EXPECT_EQ(GetPreload(mb_source), media::DataSource::METADATA);
  EXPECT_TRUE(GetIsClientAudioElement(mb_source));

  scoped_refptr<UrlData> redirected_url_data = url_index_.GetByUrl(
      KURL(kHttpDifferentOriginUrl), UrlData::CORS_UNSPECIFIED,
      UrlData::kNormal, security_origin_);
  redirected_url_data->SetDataOrigin(
      {.origin = KURL(kHttpDifferentOriginUrl), .is_cors_cross_origin = true});
  CallOnRedirected(mb_source, redirected_url_data);
  EXPECT_TRUE(redirect_called);
}

TEST_F(MultiBufferDataSourceTest, FactoryCreationDefault) {
  auto media_log = std::make_unique<NiceMock<media::MockMediaLog>>();
  MultiBufferDataSource::Factory factory(
      /*media_log=*/std::move(media_log),
      /*get_url_data=*/
      base::BindRepeating(
          [](UrlIndex* url_index,
             scoped_refptr<const SecurityOrigin> security_origin,
             const GURL& url, media::DataSource::CacheMode cache_mode,
             media::DataSource::EncodingMode encoding_mode,
             media::DataSource::CorsMode cors_mode,
             media::DataSource::FrameOriginPolicy frame_origin_policy,
             base::OnceCallback<void(scoped_refptr<UrlData>)> cb) {
            std::move(cb).Run(url_index->GetByUrl(
                KURL(url), UrlData::CORS_UNSPECIFIED,
                cache_mode == media::DataSource::CacheMode::kBypassCache
                    ? UrlData::kCacheDisabled
                    : UrlData::kNormal,
                std::move(security_origin), encoding_mode,
                UrlData::ServiceWorkerMode::kAllow, frame_origin_policy));
          },
          base::Unretained(&url_index_), security_origin_),
      /*is_audio_element=*/false,
      /*preload=*/media::DataSource::METADATA, base::DoNothing(), nullptr,
      task_runner_);

  std::unique_ptr<media::CrossOriginDataSource> created_source;
  factory.Create(
      GURL(kHttpUrl), media::DataSource::CacheMode::kHitCache,
      media::DataSource::EncodingMode::kIdentity,
      media::DataSource::CorsMode::kDefault,
      media::DataSource::FrameOriginPolicy::kAllow,
      base::BindOnce(
          [](std::unique_ptr<media::CrossOriginDataSource>* out_source,
             std::unique_ptr<media::CrossOriginDataSource> source) {
            *out_source = std::move(source);
          },
          &created_source));
  base::RunLoop().RunUntilIdle();

  ASSERT_TRUE(created_source);
  MultiBufferDataSource* mb_source =
      static_cast<MultiBufferDataSource*>(created_source.get());

  // Default values from media::DataSource::Factory::ClientMetadata
  EXPECT_EQ(GetPreload(mb_source), media::DataSource::METADATA);
  EXPECT_FALSE(GetIsClientAudioElement(mb_source));

  // Should not crash if tainted_source_cb is not set.
  CallOnRedirected(mb_source,
                   url_index_.GetByUrl(KURL(kHttpDifferentPathUrl),
                                       UrlData::CORS_UNSPECIFIED,
                                       UrlData::kNormal, security_origin_));
}

TEST_F(MultiBufferDataSourceTest, Http_RedirectToCachedUrlWithStopPreloading) {
  // Populate the cache for `kHttpDifferentPathUrl` with 2 blocks (64KB), which
  // exceeds the METADATA preload_high threshold (48KB).
  Initialize(kHttpDifferentPathUrl, true);
  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  Respond(response_generator_->Generate206(0));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 2));
  ReceiveData(kDataSize);
  Stop();

  // Initialize a new data source for `kHttpUrl` with METADATA preload and
  // receive less than one full block (1024 bytes) so `init_cb_` stays pending
  // while `loading_` becomes true. Calling `StopPreloading()` then sets
  // `cancel_on_defer_` without resetting `reader_`. When the partial-data retry
  // redirects to the already-cached `kHttpDifferentPathUrl`, `RedirectTo()`
  // synchronously resets `reader_` and deletes
  // `ResourceMultiBufferDataProvider` while `DidReceiveResponse` is still on
  // the stack.
  set_preload(MultiBufferDataSource::METADATA);
  Initialize(kHttpUrl, false);
  Respond(response_generator_->Generate206(0));
  EXPECT_CALL(host_, AddBufferedByteRange(0, 1024));
  ReceiveData(1024);
  data_source_->StopPreloading();
  ASSERT_TRUE(active_loader());

  base::RunLoop run_loop;
  data_provider()->DidFinishLoading();
  data_provider()->RunOnStart(run_loop.QuitClosure());
  run_loop.Run();

  WebURL redir_url{KURL(kHttpDifferentPathUrl)};
  WebURLResponse redirect_response{KURL(kHttpUrl)};
  redirect_response.SetHttpStatusCode(307);
  // A Service Worker redirect preserves `ServiceWorkerMode::kAllow`, matching
  // the directly-loaded `UrlIndex` entry for `kHttpDifferentPathUrl` above.
  redirect_response.SetWasFetchedViaServiceWorker(true);
  data_provider()->WillFollowRedirect(redir_url, redirect_response);

  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize * 2))
      .Times(testing::AtLeast(1));
  Respond(response_generator_->Generate206(0));

  EXPECT_FALSE(loading());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, Http_RedirectConcurrentWithReadAndAbort) {
  InitializeWith206Response();

  scoped_refptr<UrlData> url_data1 = url_index_.GetByUrl(
      KURL(kHttpDifferentPathUrl), UrlData::CORS_UNSPECIFIED,
      UrlData::kCacheDisabled, security_origin_);
  scoped_refptr<UrlData> url_data2 = url_index_.GetByUrl(
      KURL(kHttpDifferentPathUrl), UrlData::CORS_UNSPECIFIED,
      UrlData::kCacheDisabled, security_origin_);

  base::Thread read_thread("ReadThread");
  ASSERT_TRUE(read_thread.Start());
  read_thread.task_runner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        for (int i = 0; i < 500; ++i) {
          bool aborted = false;
          data_source_->Read(
              kFarReadPosition,
              base::span(buffer_).first(base::checked_cast<size_t>(kDataSize)),
              base::BindLambdaForTesting([&](int size) {
                EXPECT_EQ(size, media::DataSource::kAborted);
                aborted = true;
              }));
          data_source_->Abort();
          EXPECT_TRUE(aborted);
        }
      }));

  for (int i = 0; i < 500; ++i) {
    CallOnRedirected(data_source_.get(), (i % 2 == 0) ? url_data1 : url_data2);
  }

  read_thread.Stop();
  Stop();
}

TEST_F(MultiBufferDataSourceTest,
       CrossOriginForwardRedirectRetargetsAndSkipsServiceWorker) {
  base::test::ScopedFeatureList feature_list{
      media::kDisallowMixedOpaqueMediaResponses};
  security_origin_ = SecurityOrigin::CreateFromString(kHttpUrl);
  bool tainted_called = false;
  Initialize(kHttpUrl, true);
  data_source_->SetTaintedCallback(base::BindRepeating(
      [](bool* called, const media::DataSource*) { *called = true; },
      base::Unretained(&tainted_called)));

  WebURL redir_url{KURL(kHttpDifferentOriginUrl)};
  WebURLResponse redirect_response{KURL(kHttpUrl)};
  redirect_response.SetHttpStatusCode(302);
  ASSERT_TRUE(
      data_provider()->WillFollowRedirect(redir_url, redirect_response));

  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  WebURLResponse response = response_generator_->Generate206(0);
  response.SetCurrentRequestUrl(KURL(kHttpDifferentOriginUrl));
  response.SetType(network::mojom::blink::FetchResponseType::kOpaque);
  Respond(response);

  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);

  EXPECT_TRUE(tainted_called);
  EXPECT_TRUE(data_source_->WouldTaintOrigin());
  EXPECT_TRUE(data_source_->DidRedirect());
  EXPECT_EQ(url_data()->url(), KURL(kHttpDifferentOriginUrl));
  EXPECT_EQ(url_data()->request_url(), KURL(kHttpDifferentOriginUrl));
  EXPECT_EQ(url_data()->service_worker_mode(),
            UrlData::ServiceWorkerMode::kSkip);
  EXPECT_EQ(data_source_->GetUrlAfterRedirects(),
            GURL(kHttpDifferentOriginUrl));
  EXPECT_EQ(data_source_->GetUrlDataOrigin(), GURL(kHttpDifferentOriginUrl));

  // A subsequent unbuffered range request targets the retargeted destination
  // directly while skipping Service Workers.
  ReadAt(kFarReadPosition);
  ASSERT_TRUE(data_provider());
  EXPECT_EQ(url_data()->request_url(), KURL(kHttpDifferentOriginUrl));

  WebURLResponse far_response =
      response_generator_->Generate206(kFarReadPosition);
  far_response.SetCurrentRequestUrl(KURL(kHttpDifferentOriginUrl));
  far_response.SetType(network::mojom::blink::FetchResponseType::kOpaque);
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  EXPECT_CALL(host_, AddBufferedByteRange(kFarReadPosition,
                                          kFarReadPosition + kDataSize));
  Respond(far_response);
  ReceiveData(kDataSize);

  Stop();
}

TEST_F(MultiBufferDataSourceTest,
       CrossOriginBounceBackTaintsAndReplaysOriginalUrl) {
  security_origin_ = SecurityOrigin::CreateFromString(kHttpUrl);
  bool tainted_called = false;
  Initialize(kHttpDifferentOriginUrl, true);
  data_source_->SetTaintedCallback(base::BindRepeating(
      [](bool* called, const media::DataSource*) { *called = true; },
      base::Unretained(&tainted_called)));

  WebURL redir_url{KURL(kHttpUrl)};
  WebURLResponse redirect_response{KURL(kHttpDifferentOriginUrl)};
  redirect_response.SetHttpStatusCode(302);
  ASSERT_TRUE(
      data_provider()->WillFollowRedirect(redir_url, redirect_response));

  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  WebURLResponse response = response_generator_->Generate206(0);
  response.SetCurrentRequestUrl(KURL(kHttpUrl));
  response.SetType(network::mojom::blink::FetchResponseType::kBasic);
  Respond(response);

  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);

  EXPECT_TRUE(tainted_called);
  EXPECT_TRUE(data_source_->WouldTaintOrigin());
  EXPECT_TRUE(data_source_->DidRedirect());
  EXPECT_EQ(url_data()->url(), KURL(kHttpUrl));
  EXPECT_EQ(url_data()->request_url(), KURL(kHttpDifferentOriginUrl));
  EXPECT_EQ(data_source_->GetUrlAfterRedirects(), GURL(kHttpUrl));
  EXPECT_EQ(data_source_->GetUrlDataOrigin(), GURL(kHttpUrl));

  // Follow-up range requests replay `kHttpDifferentOriginUrl` rather than
  // issuing direct same-origin requests to `kHttpUrl`.
  ReadAt(kFarReadPosition);
  ASSERT_TRUE(data_provider());
  EXPECT_EQ(url_data()->request_url(), KURL(kHttpDifferentOriginUrl));
  ASSERT_TRUE(
      data_provider()->WillFollowRedirect(redir_url, redirect_response));

  WebURLResponse far_response =
      response_generator_->Generate206(kFarReadPosition);
  far_response.SetCurrentRequestUrl(KURL(kHttpUrl));
  far_response.SetType(network::mojom::blink::FetchResponseType::kBasic);
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  EXPECT_CALL(host_, AddBufferedByteRange(kFarReadPosition,
                                          kFarReadPosition + kDataSize));
  Respond(far_response);
  ReceiveData(kDataSize);

  Stop();
}

TEST_F(MultiBufferDataSourceTest,
       MultiHopBounceBackToSameOriginTaintsDataSource) {
  security_origin_ = SecurityOrigin::CreateFromString(kHttpUrl);
  bool tainted_called = false;
  Initialize(kHttpUrl, true);
  data_source_->SetTaintedCallback(base::BindRepeating(
      [](bool* called, const media::DataSource*) { *called = true; },
      base::Unretained(&tainted_called)));

  WebURL bounce_url{KURL(kHttpDifferentOriginUrl)};
  WebURL final_url{KURL(kHttpDifferentPathUrl)};
  WebURLResponse redir1{KURL(kHttpUrl)};
  redir1.SetHttpStatusCode(302);
  WebURLResponse redir2{bounce_url};
  redir2.SetHttpStatusCode(302);
  ASSERT_TRUE(data_provider()->WillFollowRedirect(bounce_url, redir1));
  ASSERT_TRUE(data_provider()->WillFollowRedirect(final_url, redir2));

  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  WebURLResponse response = response_generator_->Generate206(0);
  response.SetCurrentRequestUrl(KURL(kHttpDifferentPathUrl));
  response.SetType(network::mojom::blink::FetchResponseType::kBasic);
  Respond(response);

  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);

  EXPECT_TRUE(tainted_called);
  EXPECT_TRUE(data_source_->WouldTaintOrigin());
  EXPECT_TRUE(data_source_->DidRedirect());
  EXPECT_EQ(data_source_->GetUrlAfterRedirects(), GURL(kHttpDifferentPathUrl));
  EXPECT_EQ(url_data()->request_url(), KURL(kHttpUrl));
  Stop();
}

TEST_F(MultiBufferDataSourceTest,
       UniversalAccessCrossOriginRedirectDoesNotCrash) {
  scoped_refptr<SecurityOrigin> origin =
      SecurityOrigin::CreateFromString(kHttpUrl);
  origin->GrantUniversalAccess();
  security_origin_ = origin;
  Initialize(kHttpUrl, true);

  WebURL redir_url{KURL(kHttpDifferentOriginUrl)};
  WebURLResponse redirect_response{KURL(kHttpUrl)};
  redirect_response.SetHttpStatusCode(302);
  ASSERT_TRUE(
      data_provider()->WillFollowRedirect(redir_url, redirect_response));

  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  WebURLResponse response = response_generator_->Generate206(0);
  response.SetCurrentRequestUrl(KURL(kHttpDifferentOriginUrl));
  Respond(response);

  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);
  EXPECT_TRUE(data_source_->WouldTaintOrigin());
  EXPECT_TRUE(data_source_->DidRedirect());

  // Follow-up range requests replay `kHttpUrl` so `CorsURLLoader` tainting
  // stays consistent rather than mixing redirected opaque and direct basic
  // responses under `GrantUniversalAccess()`.
  ReadAt(kFarReadPosition);
  ASSERT_TRUE(data_provider());
  EXPECT_EQ(url_data()->request_url(), KURL(kHttpUrl));
  ASSERT_TRUE(
      data_provider()->WillFollowRedirect(redir_url, redirect_response));
  WebURLResponse far_response =
      response_generator_->Generate206(kFarReadPosition);
  far_response.SetCurrentRequestUrl(KURL(kHttpDifferentOriginUrl));
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  EXPECT_CALL(host_, AddBufferedByteRange(kFarReadPosition,
                                          kFarReadPosition + kDataSize));
  Respond(far_response);
  ReceiveData(kDataSize);
  Stop();
}

TEST_F(MultiBufferDataSourceTest,
       MidStreamSameOriginRedirectOnCrossOriginResourceSucceeds) {
  base::test::ScopedFeatureList feature_list{
      media::kDisallowMixedOpaqueMediaResponses};
  security_origin_ = SecurityOrigin::CreateFromString("http://embedder.test");
  InitializeWith206Response();
  EXPECT_FALSE(data_source_->DidRedirect());
  EXPECT_EQ(data_source_->GetUrlAfterRedirects(), GURL(kHttpUrl));

  ReadAt(kFarReadPosition);
  WebURL redir_url{KURL(kHttpDifferentPathUrl)};
  WebURLResponse redirect_response{KURL(kHttpUrl)};
  redirect_response.SetHttpStatusCode(307);
  EXPECT_TRUE(
      data_provider()->WillFollowRedirect(redir_url, redirect_response));

  WebURLResponse far_response =
      response_generator_->Generate206(kFarReadPosition);
  far_response.SetCurrentRequestUrl(KURL(kHttpDifferentPathUrl));
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  EXPECT_CALL(host_, AddBufferedByteRange(kFarReadPosition,
                                          kFarReadPosition + kDataSize));
  Respond(far_response);
  ReceiveData(kDataSize);
  EXPECT_TRUE(data_source_->DidRedirect());
  EXPECT_EQ(data_source_->GetUrlAfterRedirects(), GURL(kHttpDifferentPathUrl));
  EXPECT_EQ(url_data()->service_worker_mode(),
            UrlData::ServiceWorkerMode::kSkip);
  Stop();
}

TEST_F(
    MultiBufferDataSourceTest,
    SameOriginRedirectOnCrossOriginResourceReportsRedirectAndPostRedirectUrl) {
  base::test::ScopedFeatureList feature_list{
      media::kDisallowMixedOpaqueMediaResponses};
  security_origin_ = SecurityOrigin::CreateFromString("http://embedder.test");
  InitializeWithCors(kHttpUrl, true, UrlData::CORS_ANONYMOUS);

  WebURL redir_url{KURL(kHttpDifferentPathUrl)};
  WebURLResponse redirect_response{KURL(kHttpUrl)};
  redirect_response.SetHttpStatusCode(302);
  ASSERT_TRUE(
      data_provider()->WillFollowRedirect(redir_url, redirect_response));

  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  WebURLResponse response = response_generator_->Generate206(0);
  response.SetCurrentRequestUrl(KURL(kHttpDifferentPathUrl));
  response.SetType(network::mojom::blink::FetchResponseType::kCors);
  Respond(response);

  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);

  EXPECT_EQ(url_data()->url(), KURL(kHttpDifferentPathUrl));
  EXPECT_EQ(url_data()->service_worker_mode(),
            UrlData::ServiceWorkerMode::kSkip);
  EXPECT_TRUE(data_source_->DidRedirect());
  EXPECT_FALSE(data_source_->WouldTaintOrigin());
  EXPECT_EQ(data_source_->GetUrlAfterRedirects(), GURL(kHttpDifferentPathUrl));
  EXPECT_EQ(data_source_->GetUrlDataOrigin(), GURL(kHttpDifferentPathUrl));
  Stop();
}

TEST_F(MultiBufferDataSourceTest,
       MidStreamCorsCrossOriginRedirectReportsRedirectWithoutCrash) {
  InitializeWithCors(kHttpUrl, true, UrlData::CORS_ANONYMOUS);
  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  WebURLResponse init_response = response_generator_->Generate206(0);
  init_response.SetType(network::mojom::blink::FetchResponseType::kBasic);
  Respond(init_response);
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);

  EXPECT_FALSE(data_source_->DidRedirect());
  EXPECT_FALSE(data_source_->WouldTaintOrigin());

  ReadAt(kFarReadPosition);
  WebURL redir_url{KURL(kHttpDifferentOriginUrl)};
  WebURLResponse redirect_response{KURL(kHttpUrl)};
  redirect_response.SetHttpStatusCode(307);
  ASSERT_TRUE(
      data_provider()->WillFollowRedirect(redir_url, redirect_response));

  WebURLResponse far_response =
      response_generator_->Generate206(kFarReadPosition);
  far_response.SetCurrentRequestUrl(KURL(kHttpDifferentOriginUrl));
  far_response.SetType(network::mojom::blink::FetchResponseType::kCors);
  EXPECT_CALL(*this, ReadCallback(kDataSize));
  EXPECT_CALL(host_, AddBufferedByteRange(kFarReadPosition,
                                          kFarReadPosition + kDataSize));
  Respond(far_response);
  ReceiveData(kDataSize);

  EXPECT_EQ(url_data()->url(), KURL(kHttpDifferentOriginUrl));
  EXPECT_TRUE(data_source_->DidRedirect());
  EXPECT_FALSE(data_source_->WouldTaintOrigin());
  EXPECT_EQ(data_source_->GetUrlAfterRedirects(),
            GURL(kHttpDifferentOriginUrl));
  Stop();
}

TEST_F(
    MultiBufferDataSourceTest,
    ServiceWorkerProxiedResponseDoesNotAffectUrlAfterRedirectsOrDidRedirect) {
  // 1. Direct load intercepted by a Service Worker `respondWith(fetch(...))`
  // without any HTTP redirect: `DidRedirect()` stays false and
  // `GetUrlAfterRedirects()` stays at `kHttpUrl`, while `GetUrlDataOrigin()`
  // returns the Service Worker's fetched URL.
  InitializeWithCors(kHttpUrl, true, UrlData::CORS_ANONYMOUS);
  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  WebURLResponse sw_response = response_generator_->Generate206(0);
  sw_response.SetType(network::mojom::blink::FetchResponseType::kCors);
  sw_response.SetWasFetchedViaServiceWorker(true);
  sw_response.SetUrlListViaServiceWorker(
      std::vector<WebURL>{KURL(kHttpDifferentOriginUrl)});
  Respond(sw_response);
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);

  EXPECT_FALSE(data_source_->DidRedirect());
  EXPECT_EQ(data_source_->GetUrlAfterRedirects(), GURL(kHttpUrl));
  EXPECT_EQ(data_source_->GetUrlDataOrigin(), GURL(kHttpDifferentOriginUrl));
  Stop();

  // 2. Synthetic Service Worker redirect (`Response.redirect(...)`) where a
  // Service Worker proxies `kHttpDifferentPathUrl` from
  // `kHttpDifferentOriginUrl`: `DidRedirect()` is true,
  // `GetUrlAfterRedirects()` returns `kHttpDifferentPathUrl` (not the SW's
  // internal URL), `service_worker_mode()` stays `kAllow` for offline SW
  // caching, and `GetUrlDataOrigin()` returns `kHttpDifferentOriginUrl`.
  constexpr char kRedirectStartUrl[] = "http://localhost/redirect_start.webm";
  InitializeWithCors(kRedirectStartUrl, true, UrlData::CORS_ANONYMOUS);
  WebURL redir_url{KURL(kHttpDifferentPathUrl)};
  WebURLResponse redirect_response{KURL(kRedirectStartUrl)};
  redirect_response.SetHttpStatusCode(302);
  redirect_response.SetWasFetchedViaServiceWorker(true);
  ASSERT_TRUE(
      data_provider()->WillFollowRedirect(redir_url, redirect_response));

  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  Respond(sw_response);
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);

  EXPECT_EQ(url_data()->service_worker_mode(),
            UrlData::ServiceWorkerMode::kAllow);
  EXPECT_TRUE(data_source_->DidRedirect());
  EXPECT_EQ(data_source_->GetUrlAfterRedirects(), GURL(kHttpDifferentPathUrl));
  EXPECT_EQ(data_source_->GetUrlDataOrigin(), GURL(kHttpDifferentOriginUrl));
  EXPECT_FALSE(data_source_->HasOpaqueServiceWorkerSubstitution());
  Stop();
}

TEST_F(MultiBufferDataSourceTest, HasOpaqueServiceWorkerSubstitution) {
  Initialize(kHttpUrl, true);
  EXPECT_CALL(host_, SetTotalBytes(response_generator_->content_length()));
  WebURLResponse sw_response = response_generator_->Generate200();
  sw_response.SetType(network::mojom::blink::FetchResponseType::kOpaque);
  sw_response.SetWasFetchedViaServiceWorker(true);
  sw_response.SetUrlListViaServiceWorker(
      std::vector<WebURL>{KURL(kHttpDifferentPathUrl)});
  Respond(sw_response);
  EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
  ReceiveData(kDataSize);

  EXPECT_TRUE(data_source_->WouldTaintOrigin());
  EXPECT_TRUE(data_source_->HasOpaqueServiceWorkerSubstitution());
  Stop();
}

TEST_F(MultiBufferDataSourceTest,
       SetTaintedCallbackNotifiesImmediatelyWhenAlreadyTainted) {
  // Disable kDisallowOpaqueMediaUrlIndexing so UrlIndex returns the pre-tainted
  // entry and this test keeps covering Factory's immediate callback path.
  base::test::ScopedFeatureList disable_opaque_indexing;
  disable_opaque_indexing.InitAndDisableFeature(
      kDisallowOpaqueMediaUrlIndexing);

  scoped_refptr<UrlData> cached_url_data = url_index_.GetByUrl(
      KURL(kHttpDifferentOriginUrl), UrlData::CORS_UNSPECIFIED,
      UrlData::kNormal, security_origin_);
  cached_url_data->SetDataOrigin(
      {.origin = KURL(kHttpDifferentOriginUrl), .is_cors_cross_origin = true});
  cached_url_data->set_range_supported();
  cached_url_data->Use();
  ASSERT_TRUE(cached_url_data->Valid());
  ASSERT_EQ(url_index_.TryInsert(cached_url_data), cached_url_data);

  // Creating a data source via Factory over the cached pre-tainted UrlData must
  // fire the tainted callback immediately without requiring Initialize().
  auto media_log = std::make_unique<NiceMock<media::MockMediaLog>>();
  int tainted_count = 0;
  MultiBufferDataSource::Factory factory(
      std::move(media_log),
      base::BindRepeating(
          [](UrlIndex* url_index,
             scoped_refptr<const SecurityOrigin> security_origin,
             const GURL& url, media::DataSource::CacheMode cache_mode,
             media::DataSource::EncodingMode encoding_mode,
             media::DataSource::CorsMode cors_mode,
             media::DataSource::FrameOriginPolicy frame_origin_policy,
             base::OnceCallback<void(scoped_refptr<UrlData>)> cb) {
            std::move(cb).Run(url_index->GetByUrl(
                KURL(url), UrlData::CORS_UNSPECIFIED,
                cache_mode == media::DataSource::CacheMode::kBypassCache
                    ? UrlData::kCacheDisabled
                    : UrlData::kNormal,
                std::move(security_origin), encoding_mode,
                UrlData::ServiceWorkerMode::kAllow, frame_origin_policy));
          },
          base::Unretained(&url_index_), security_origin_),
      /*is_audio_element=*/false,
      /*preload=*/media::DataSource::METADATA,
      base::BindRepeating(
          [](int* count, const media::DataSource*) { ++(*count); },
          base::Unretained(&tainted_count)),
      /*tick_clock=*/nullptr, task_runner_);

  base::test::TestFuture<std::unique_ptr<media::CrossOriginDataSource>> future;
  factory.Create(
      GURL(kHttpDifferentOriginUrl), media::DataSource::CacheMode::kHitCache,
      media::DataSource::EncodingMode::kIdentity,
      media::DataSource::CorsMode::kDefault,
      media::DataSource::FrameOriginPolicy::kAllow, future.GetCallback());

  std::unique_ptr<media::CrossOriginDataSource> created_source = future.Take();
  ASSERT_TRUE(created_source);
  EXPECT_TRUE(created_source->WouldTaintOrigin());
  EXPECT_EQ(tainted_count, 1);
}

// Regression test for crbug.com/599756713: a Service Worker redirect from
// HTTP(S) to a non-HTTP(S) scheme (such as `wss:`) followed by an opaque
// cross-origin response must not be treated as locally buffered by
// `AssumeFullyBuffered()`. Otherwise `StartCallback()` forces
// `streaming_ = false` (enabling seek `Range:` probes despite
// `range_supported() == false`) and fails unknown-length chunked streams.
TEST_F(MultiBufferDataSourceTest,
       ServiceWorkerNonHttpRedirectNotAssumedFullyBuffered) {
  using network::mojom::blink::FetchResponseSource;
  using network::mojom::blink::FetchResponseType;
  constexpr char kAttackerUrl[] = "https://attacker.example/clip.ogg";
  constexpr char kWssHopUrl[] = "wss://attacker.example/hop.ogg";
  constexpr char kVictimUrl[] = "https://victim.example/private.ogg";

  security_origin_ = SecurityOrigin::CreateFromString(kAttackerUrl);
  set_preload(MultiBufferDataSource::METADATA);

  // 1. Known-length opaque SW response behind a `wss:` redirect stays
  // non-local (`AssumeFullyBuffered() == false`) and streaming, and any seek
  // fails before creating a follow-up URL loader.
  {
    Initialize(kAttackerUrl, /*expected=*/true);

    WebURLResponse sw_redirect{KURL(kAttackerUrl)};
    sw_redirect.SetHttpStatusCode(302);
    sw_redirect.SetWasFetchedViaServiceWorker(true);
    ASSERT_TRUE(data_provider()->WillFollowRedirect(WebURL(KURL(kWssHopUrl)),
                                                    sw_redirect));

    WebURLResponse sw_response{KURL(kWssHopUrl)};
    sw_response.SetHttpStatusCode(200);
    sw_response.SetHttpHeaderField(WebString::FromLatin1("Accept-Ranges"),
                                   WebString::FromLatin1("bytes"));
    sw_response.SetExpectedContentLength(kFileSize);
    sw_response.SetType(FetchResponseType::kOpaque);
    sw_response.SetWasFetchedViaServiceWorker(true);
    sw_response.SetServiceWorkerResponseSource(FetchResponseSource::kNetwork);
    sw_response.SetHasRangeRequested(false);
    sw_response.SetUrlListViaServiceWorker(
        std::vector<WebURL>{KURL(kVictimUrl)});

    EXPECT_CALL(host_, SetTotalBytes(kFileSize));
    EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
    Respond(sw_response);
    ReceiveData(kDataSize);

    EXPECT_EQ(url_data()->url(), KURL(kWssHopUrl));
    EXPECT_EQ(url_data()->request_url(), KURL(kAttackerUrl));
    EXPECT_FALSE(is_local_source());
    EXPECT_FALSE(data_source_->range_supported());
    EXPECT_TRUE(data_source_->IsStreaming());
    EXPECT_TRUE(data_source_->WouldTaintOrigin());

    // Defense in depth: even if a reader attempts a seek past the buffered
    // stream, `Start()` fails without creating a loader or sending a `Range`
    // request to the Service Worker.
    EXPECT_CALL(fetch_context_, CreateUrlLoader(_)).Times(0);
    EXPECT_CALL(*this, ReadCallback(media::DataSource::kReadError));
    ReadAt(kFarReadPosition);
    testing::Mock::VerifyAndClearExpectations(&fetch_context_);

    Stop();
  }

  // 2. Unknown-length (chunked) opaque SW response behind a `wss:` redirect
  // initializes as streaming rather than failing `AssumeFullyBuffered()`'s
  // known-length requirement.
  {
    constexpr char kChunkedUrl[] = "https://attacker.example/chunked.ogg";
    Initialize(kChunkedUrl, /*expected=*/true);

    WebURLResponse sw_redirect{KURL(kChunkedUrl)};
    sw_redirect.SetHttpStatusCode(302);
    sw_redirect.SetWasFetchedViaServiceWorker(true);
    ASSERT_TRUE(data_provider()->WillFollowRedirect(WebURL(KURL(kWssHopUrl)),
                                                    sw_redirect));

    WebURLResponse chunked_response{KURL(kWssHopUrl)};
    chunked_response.SetHttpStatusCode(200);
    chunked_response.SetExpectedContentLength(kPositionNotSpecified);
    chunked_response.SetType(FetchResponseType::kOpaque);
    chunked_response.SetWasFetchedViaServiceWorker(true);
    chunked_response.SetServiceWorkerResponseSource(
        FetchResponseSource::kNetwork);
    chunked_response.SetHasRangeRequested(false);
    chunked_response.SetUrlListViaServiceWorker(
        std::vector<WebURL>{KURL(kVictimUrl)});

    EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
    Respond(chunked_response);
    ReceiveData(kDataSize);

    EXPECT_FALSE(is_local_source());
    EXPECT_TRUE(data_source_->IsStreaming());
    EXPECT_TRUE(data_source_->WouldTaintOrigin());
    Stop();
  }
}

// Verifies that `AssumeFullyBuffered()` rejects opaque / HTTP-backed Service
// Worker responses on non-HTTP schemes (such as `chrome-extension:`), while
// preserving `AssumeFullyBuffered() == true` for local `chrome-extension:` SW
// responses and `file:` URLs (even with cross-file opaque origins).
TEST_F(MultiBufferDataSourceTest,
       NonHttpAssumeFullyBufferedOpaqueSwVsLocalResources) {
  using network::mojom::blink::FetchResponseSource;
  using network::mojom::blink::FetchResponseType;
  constexpr char kExtensionProxyUrl[] =
      "chrome-extension://abcdefghijklmnopabcdefghijklmnop/proxy.ogg";
  constexpr char kExtensionLocalUrl[] =
      "chrome-extension://abcdefghijklmnopabcdefghijklmnop/local.ogg";
  constexpr char kVictimUrl[] = "https://victim.example/private.ogg";

  // 1. `chrome-extension:` URL answered by a SW with an opaque HTTP(S)
  // response (no redirect) must not be assumed fully buffered.
  {
    security_origin_ = SecurityOrigin::CreateFromString(kExtensionProxyUrl);
    Initialize(kExtensionProxyUrl, /*expected=*/true);

    WebURLResponse opaque_sw_response{KURL(kExtensionProxyUrl)};
    opaque_sw_response.SetHttpStatusCode(200);
    opaque_sw_response.SetExpectedContentLength(kFileSize);
    opaque_sw_response.SetType(FetchResponseType::kOpaque);
    opaque_sw_response.SetWasFetchedViaServiceWorker(true);
    opaque_sw_response.SetServiceWorkerResponseSource(
        FetchResponseSource::kNetwork);
    opaque_sw_response.SetHasRangeRequested(false);
    opaque_sw_response.SetUrlListViaServiceWorker(
        std::vector<WebURL>{KURL(kVictimUrl)});

    EXPECT_CALL(host_, SetTotalBytes(kFileSize));
    EXPECT_CALL(host_, AddBufferedByteRange(0, kDataSize));
    Respond(opaque_sw_response);
    ReceiveData(kDataSize);

    EXPECT_FALSE(is_local_source());
    EXPECT_TRUE(data_source_->IsStreaming());
    EXPECT_TRUE(data_source_->WouldTaintOrigin());
    Stop();
  }

  // 2. Non-opaque local `chrome-extension:` SW response remains fully buffered.
  {
    security_origin_ = SecurityOrigin::CreateFromString(kExtensionLocalUrl);
    Initialize(kExtensionLocalUrl, /*expected=*/true);

    WebURLResponse local_sw_response{KURL(kExtensionLocalUrl)};
    local_sw_response.SetHttpStatusCode(200);
    local_sw_response.SetExpectedContentLength(kFileSize);
    local_sw_response.SetType(FetchResponseType::kBasic);
    local_sw_response.SetWasFetchedViaServiceWorker(true);
    local_sw_response.SetUrlListViaServiceWorker(
        std::vector<WebURL>{KURL(kExtensionLocalUrl)});

    EXPECT_CALL(host_, SetTotalBytes(kFileSize));
    EXPECT_CALL(host_, AddBufferedByteRange(0, kFileSize));
    Respond(local_sw_response);
    ReceiveData(kDataSize);

    EXPECT_TRUE(is_local_source());
    EXPECT_FALSE(data_source_->IsStreaming());
    Stop();
  }

  // 3. Cross-file `file:` URL with opaque response remains fully buffered.
  {
    security_origin_ = SecurityOrigin::CreateUniqueOpaque();
    Initialize(kFileUrl, /*expected=*/true);

    WebURLResponse file_response = response_generator_->GenerateFileResponse(0);
    file_response.SetType(FetchResponseType::kOpaque);

    EXPECT_CALL(host_, SetTotalBytes(kFileSize));
    EXPECT_CALL(host_, AddBufferedByteRange(0, kFileSize));
    Respond(file_response);
    ReceiveData(kDataSize);

    EXPECT_TRUE(is_local_source());
    EXPECT_FALSE(data_source_->IsStreaming());
    EXPECT_TRUE(data_source_->WouldTaintOrigin());
    Stop();
  }
}

TEST_F(MultiBufferDataSourceTest,
       ServiceWorkerNonHttpRedirectKillSwitchRestoresAssumeFullyBuffered) {
  using network::mojom::blink::FetchResponseSource;
  using network::mojom::blink::FetchResponseType;
  base::test::ScopedFeatureList disable_hardening;
  disable_hardening.InitAndDisableFeature(
      media::kDisallowMixedOpaqueMediaResponses);

  constexpr char kAttackerUrl[] = "https://attacker.example/legacy.ogg";
  constexpr char kWssHopUrl[] = "wss://attacker.example/legacy_hop.ogg";
  constexpr char kVictimUrl[] = "https://victim.example/private.ogg";

  security_origin_ = SecurityOrigin::CreateFromString(kAttackerUrl);
  Initialize(kAttackerUrl, /*expected=*/true);

  WebURLResponse sw_redirect{KURL(kAttackerUrl)};
  sw_redirect.SetHttpStatusCode(302);
  sw_redirect.SetWasFetchedViaServiceWorker(true);
  ASSERT_TRUE(data_provider()->WillFollowRedirect(WebURL(KURL(kWssHopUrl)),
                                                  sw_redirect));

  WebURLResponse sw_response{KURL(kWssHopUrl)};
  sw_response.SetHttpStatusCode(200);
  sw_response.SetExpectedContentLength(kFileSize);
  sw_response.SetType(FetchResponseType::kOpaque);
  sw_response.SetWasFetchedViaServiceWorker(true);
  sw_response.SetServiceWorkerResponseSource(FetchResponseSource::kNetwork);
  sw_response.SetHasRangeRequested(false);
  sw_response.SetUrlListViaServiceWorker(std::vector<WebURL>{KURL(kVictimUrl)});

  EXPECT_CALL(host_, SetTotalBytes(kFileSize));
  EXPECT_CALL(host_, AddBufferedByteRange(0, kFileSize));
  Respond(sw_response);
  ReceiveData(kDataSize);

  EXPECT_TRUE(is_local_source());
  EXPECT_FALSE(data_source_->IsStreaming());
  Stop();
}

namespace {

constexpr char kSrcOutcomeHistogram[] = "Media.UrlIndex.SharingOutcome.SRC";
constexpr char kHlsOutcomeHistogram[] = "Media.UrlIndex.SharingOutcome.HLS";
constexpr char kSimpleConcurrencyHistogram[] =
    "Media.UrlIndex.SharedLoadConcurrency.Simple";
constexpr char kOtherConcurrencyHistogram[] =
    "Media.UrlIndex.SharedLoadConcurrency.Other";

void DeliverBytes(TestMultiBufferDataProvider* provider, int size) {
  auto data = base::HeapArray<char>::Uninit(size);
  std::ranges::fill(data, 0xA5);
  provider->DidReceiveData(data);
}

TestMultiBufferDataProvider* FindAddedProvider(
    const std::set<TestMultiBufferDataProvider*>& before) {
  TestMultiBufferDataProvider* added = nullptr;
  for (TestMultiBufferDataProvider* provider : test_data_providers) {
    if (!before.contains(provider)) {
      EXPECT_EQ(added, nullptr);
      added = provider;
    }
  }
  return added;
}

void FollowRedirect(TestMultiBufferDataProvider* provider,
                    const char* from_url,
                    const char* to_url,
                    bool via_service_worker = false) {
  WebURLResponse redirect{KURL(from_url)};
  redirect.SetHttpStatusCode(302);
  if (via_service_worker) {
    redirect.SetWasFetchedViaServiceWorker(true);
  }
  ASSERT_TRUE(provider->WillFollowRedirect(WebURL(KURL(to_url)), redirect));
}

}  // namespace

class MultiBufferDataSourceSharingMetricsTest
    : public MultiBufferDataSourceTest {
 protected:
  using Outcome = MultiBufferDataSource::SharingOutcome;

  void SetUp() override {
    security_origin_ = SecurityOrigin::CreateFromString(kHttpUrl);
  }

  void TearDown() override { StopAndClearSources(); }

  TestMultiBufferDataProvider* StartSource(
      const char* url,
      base::test::TestFuture<bool>* init,
      UrlData::CorsMode cors_mode = UrlData::CORS_UNSPECIFIED,
      UrlData::CacheMode cache_mode = UrlData::kNormal) {
    const auto before = test_data_providers;
    sources_.push_back(std::make_unique<MockMultiBufferDataSource>(
        task_runner_,
        url_index_.GetByUrl(KURL(url), cors_mode, cache_mode, security_origin_),
        &sharing_media_log_, &sharing_host_));
    sources_.back()->Initialize(init->GetCallback());
    return FindAddedProvider(before);
  }

  TestMultiBufferDataProvider* SeedLoad(
      const char* url,
      const WebURLResponse& response,
      bool finish = false,
      UrlData::CorsMode cors_mode = UrlData::CORS_UNSPECIFIED,
      UrlData::CacheMode cache_mode = UrlData::kNormal) {
    base::test::TestFuture<bool> init;
    TestMultiBufferDataProvider* provider =
        StartSource(url, &init, cors_mode, cache_mode);
    EXPECT_TRUE(provider);
    if (!provider) {
      return nullptr;
    }
    provider->DidReceiveResponse(response);
    DeliverBytes(provider, kDataSize);
    if (finish) {
      provider->DidFinishLoading();
    }
    base::RunLoop().RunUntilIdle();
    EXPECT_TRUE(init.Get());
    return provider;
  }

  void ExpectCacheHit(const char* url,
                      UrlData::CorsMode cors_mode = UrlData::CORS_UNSPECIFIED) {
    base::test::TestFuture<bool> init;
    EXPECT_EQ(StartSource(url, &init, cors_mode), nullptr);
    base::RunLoop().RunUntilIdle();
    EXPECT_TRUE(init.Get());
  }

  void StopAndClearSources() {
    for (const auto& source : sources_) {
      source->Stop();
    }
    base::RunLoop().RunUntilIdle();
    sources_.clear();
  }

  NiceMock<media::MockMediaLog> sharing_media_log_;
  NiceMock<MockBufferedDataSourceHost> sharing_host_;
  std::vector<std::unique_ptr<MockMultiBufferDataSource>> sources_;
  base::HistogramTester histograms_;
};

TEST_F(MultiBufferDataSourceSharingMetricsTest,
       HitPartialSnapshottedBeforeFullyCached) {
  TestResponseGenerator generator(KURL(kHttpUrl), kDataSize * 2);
  TestMultiBufferDataProvider* provider1 =
      SeedLoad(kHttpUrl, generator.Generate206(0));
  ASSERT_TRUE(provider1);
  scoped_refptr<UrlData> shared_entry = url_index_.last_url_data();

  // Attach while only block 0 of 2 is present, then finish block 1 before the
  // posted `StartCallback()` runs to verify `HitPartial` is snapshotted at
  // construction time.
  base::test::TestFuture<bool> init2;
  EXPECT_EQ(StartSource(kHttpUrl, &init2), nullptr);
  DeliverBytes(provider1, kDataSize);
  provider1->DidFinishLoading();
  ASSERT_TRUE(shared_entry->FullyCached());
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(init2.Get());

  ExpectCacheHit(kHttpUrl);

  EXPECT_THAT(
      histograms_.GetAllSamples(kSrcOutcomeHistogram),
      testing::ElementsAre(base::Bucket(Outcome::kNotShared, 1),
                           base::Bucket(Outcome::kHitFullyCachedSameOrigin, 1),
                           base::Bucket(Outcome::kHitPartialSameOrigin, 1)));
  EXPECT_THAT(histograms_.GetAllSamples(kSimpleConcurrencyHistogram),
              testing::ElementsAre(base::Bucket(2, 1), base::Bucket(3, 1)));
  histograms_.ExpectTotalCount(kOtherConcurrencyHistogram, 0);
  histograms_.ExpectTotalCount(kHlsOutcomeHistogram, 0);
}

TEST_F(MultiBufferDataSourceSharingMetricsTest, SequentialReuseAfterDetach) {
  TestResponseGenerator generator(KURL(kHttpUrl), kDataSize);
  SeedLoad(kHttpUrl, generator.Generate206(0), /*finish=*/true);
  scoped_refptr<UrlData> shared_entry = url_index_.last_url_data();

  StopAndClearSources();
  EXPECT_EQ(shared_entry->active_consumer_count(), 0);

  ExpectCacheHit(kHttpUrl);
  StopAndClearSources();
  EXPECT_EQ(shared_entry->active_consumer_count(), 0);

  EXPECT_THAT(histograms_.GetAllSamples(kSrcOutcomeHistogram),
              testing::ElementsAre(
                  base::Bucket(Outcome::kNotShared, 1),
                  base::Bucket(Outcome::kHitFullyCachedSameOrigin, 1)));
  histograms_.ExpectUniqueSample(kSimpleConcurrencyHistogram, 1, 1);
  histograms_.ExpectTotalCount(kOtherConcurrencyHistogram, 0);
}

TEST_F(MultiBufferDataSourceSharingMetricsTest,
       ConcurrentDirectLoadsJoinOnResponse) {
  TestResponseGenerator generator(KURL(kHttpUrl), kFileSize);
  base::test::TestFuture<bool> init1;
  base::test::TestFuture<bool> init2;
  TestMultiBufferDataProvider* prov1 = StartSource(kHttpUrl, &init1);
  TestMultiBufferDataProvider* prov2 = StartSource(kHttpUrl, &init2);
  ASSERT_TRUE(prov1);
  ASSERT_TRUE(prov2);

  // `p1` must stay NotShared even though `p2` merges onto `p1`'s entry before
  // `p1`'s `StartCallback()` runs. `MultiBuffer::AddProvider()` replaces
  // `prov1` with `prov2` at block 0.
  prov1->DidReceiveResponse(generator.Generate206(0));
  prov2->DidReceiveResponse(generator.Generate206(0));
  DeliverBytes(prov2, kDataSize);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(init1.Get());
  EXPECT_TRUE(init2.Get());

  EXPECT_THAT(histograms_.GetAllSamples(kSrcOutcomeHistogram),
              testing::ElementsAre(
                  base::Bucket(Outcome::kNotShared, 1),
                  base::Bucket(Outcome::kJoinedOnResponseSameOrigin, 1)));
  histograms_.ExpectUniqueSample(kSimpleConcurrencyHistogram, 2, 1);
  histograms_.ExpectTotalCount(kOtherConcurrencyHistogram, 0);
}

TEST_F(MultiBufferDataSourceSharingMetricsTest,
       NonServiceWorkerRedirectsJoinAndStayIsolatedFromDirect) {
  constexpr char kRedirect1[] = "http://localhost/r1.webm";
  constexpr char kRedirect2[] = "http://localhost/r2.webm";
  constexpr char kFinalUrl[] = "http://localhost/final.webm";
  TestResponseGenerator final_gen(KURL(kFinalUrl), kFileSize);

  // `TryInsert()` runs before `RedirectTo()`, so `r1` must still record
  // NotShared while `r2` records JoinedOnResponseRedirected.
  base::test::TestFuture<bool> init_r1;
  TestMultiBufferDataProvider* prov_r1 = StartSource(kRedirect1, &init_r1);
  ASSERT_TRUE(prov_r1);
  FollowRedirect(prov_r1, kRedirect1, kFinalUrl);
  prov_r1->DidReceiveResponse(final_gen.Generate206(0));
  DeliverBytes(prov_r1, kDataSize);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(init_r1.Get());

  base::test::TestFuture<bool> init_r2;
  TestMultiBufferDataProvider* prov_r2 = StartSource(kRedirect2, &init_r2);
  ASSERT_TRUE(prov_r2);
  FollowRedirect(prov_r2, kRedirect2, kFinalUrl);
  prov_r2->DidReceiveResponse(final_gen.Generate206(0));
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(init_r2.Get());

  // A direct load uses `ServiceWorkerMode::kAllow` and misses the `kSkip` entry
  // created by `r1`.
  SeedLoad(kFinalUrl, final_gen.Generate206(0));

  EXPECT_THAT(histograms_.GetAllSamples(kSrcOutcomeHistogram),
              testing::ElementsAre(
                  base::Bucket(Outcome::kNotShared, 2),
                  base::Bucket(Outcome::kJoinedOnResponseRedirected, 1)));
  histograms_.ExpectTotalCount(kSimpleConcurrencyHistogram, 0);
  histograms_.ExpectUniqueSample(kOtherConcurrencyHistogram, 2, 1);
}

TEST_F(MultiBufferDataSourceSharingMetricsTest,
       ServiceWorkerRedirectTakesPrecedenceOverRedirected) {
  TestResponseGenerator generator(KURL(kHttpUrl), kFileSize);
  SeedLoad(kHttpUrl, generator.Generate206(0));

  base::test::TestFuture<bool> init_redir;
  TestMultiBufferDataProvider* prov_redir =
      StartSource(kHttpDifferentPathUrl, &init_redir);
  ASSERT_TRUE(prov_redir);
  FollowRedirect(prov_redir, kHttpDifferentPathUrl, kHttpUrl,
                 /*via_service_worker=*/true);
  prov_redir->DidReceiveResponse(generator.Generate206(0));
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(init_redir.Get());

  ExpectCacheHit(kHttpUrl);

  EXPECT_THAT(histograms_.GetAllSamples(kSrcOutcomeHistogram),
              testing::ElementsAre(
                  base::Bucket(Outcome::kNotShared, 1),
                  base::Bucket(Outcome::kHitPartialServiceWorker, 1),
                  base::Bucket(Outcome::kJoinedOnResponseServiceWorker, 1)));
  histograms_.ExpectTotalCount(kSimpleConcurrencyHistogram, 0);
  EXPECT_THAT(histograms_.GetAllSamples(kOtherConcurrencyHistogram),
              testing::ElementsAre(base::Bucket(2, 1), base::Bucket(3, 1)));
}

TEST_F(MultiBufferDataSourceSharingMetricsTest, DirectCorsHit) {
  WebURLResponse response =
      TestResponseGenerator(KURL(kHttpDifferentOriginUrl), kFileSize)
          .Generate206(0);
  response.SetType(network::mojom::blink::FetchResponseType::kCors);
  SeedLoad(kHttpDifferentOriginUrl, response, /*finish=*/false,
           UrlData::CORS_ANONYMOUS);
  ExpectCacheHit(kHttpDifferentOriginUrl, UrlData::CORS_ANONYMOUS);

  EXPECT_THAT(
      histograms_.GetAllSamples(kSrcOutcomeHistogram),
      testing::ElementsAre(base::Bucket(Outcome::kNotShared, 1),
                           base::Bucket(Outcome::kHitPartialDirectCors, 1)));
  histograms_.ExpectUniqueSample(kSimpleConcurrencyHistogram, 2, 1);
  histograms_.ExpectTotalCount(kOtherConcurrencyHistogram, 0);
}

TEST_F(MultiBufferDataSourceSharingMetricsTest, BlobFullyCachedHit) {
  constexpr char kBlobUrl[] = "blob:http://localhost/video-id";
  WebURLResponse response{KURL(kBlobUrl)};
  response.SetExpectedContentLength(kDataSize);
  response.SetType(network::mojom::blink::FetchResponseType::kBasic);
  SeedLoad(kBlobUrl, response, /*finish=*/true);
  ExpectCacheHit(kBlobUrl);

  EXPECT_THAT(
      histograms_.GetAllSamples(kSrcOutcomeHistogram),
      testing::ElementsAre(base::Bucket(Outcome::kNotShared, 1),
                           base::Bucket(Outcome::kHitFullyCachedBlob, 1)));
  histograms_.ExpectUniqueSample(kSimpleConcurrencyHistogram, 2, 1);
  histograms_.ExpectTotalCount(kOtherConcurrencyHistogram, 0);
}

TEST_F(MultiBufferDataSourceSharingMetricsTest, NonHttpFileHitIsOther) {
  WebURLResponse response =
      TestResponseGenerator(KURL(kFileUrl), kDataSize).GenerateFileResponse(0);
  SeedLoad(kFileUrl, response, /*finish=*/true);
  ExpectCacheHit(kFileUrl);

  EXPECT_THAT(
      histograms_.GetAllSamples(kSrcOutcomeHistogram),
      testing::ElementsAre(base::Bucket(Outcome::kNotShared, 1),
                           base::Bucket(Outcome::kHitFullyCachedOther, 1)));
  histograms_.ExpectTotalCount(kSimpleConcurrencyHistogram, 0);
  histograms_.ExpectUniqueSample(kOtherConcurrencyHistogram, 2, 1);
}

TEST_F(MultiBufferDataSourceSharingMetricsTest,
       CrossOriginNonCorsNonOpaqueHitIsOther) {
  WebURLResponse response =
      TestResponseGenerator(KURL(kHttpDifferentOriginUrl), kFileSize)
          .Generate206(0);
  response.SetType(network::mojom::blink::FetchResponseType::kBasic);
  SeedLoad(kHttpDifferentOriginUrl, response);
  ExpectCacheHit(kHttpDifferentOriginUrl);

  EXPECT_THAT(histograms_.GetAllSamples(kSrcOutcomeHistogram),
              testing::ElementsAre(base::Bucket(Outcome::kNotShared, 1),
                                   base::Bucket(Outcome::kHitPartialOther, 1)));
  histograms_.ExpectTotalCount(kSimpleConcurrencyHistogram, 0);
  histograms_.ExpectUniqueSample(kOtherConcurrencyHistogram, 2, 1);
}

TEST_F(MultiBufferDataSourceSharingMetricsTest,
       CacheDisabledAndSubsequentNormalHit) {
  // `TryInsert()` still indexes a `kCacheDisabled` entry into an empty slot, so
  // a later `kNormal` load hitting it must record HitPartialSameOrigin rather
  // than CacheDisabled.
  SeedLoad(
      kHttpUrl, TestResponseGenerator(KURL(kHttpUrl), kFileSize).Generate206(0),
      /*finish=*/false, UrlData::CORS_UNSPECIFIED, UrlData::kCacheDisabled);
  ExpectCacheHit(kHttpUrl);

  EXPECT_THAT(
      histograms_.GetAllSamples(kSrcOutcomeHistogram),
      testing::ElementsAre(base::Bucket(Outcome::kCacheDisabled, 1),
                           base::Bucket(Outcome::kHitPartialSameOrigin, 1)));
  histograms_.ExpectUniqueSample(kSimpleConcurrencyHistogram, 2, 1);
  histograms_.ExpectTotalCount(kOtherConcurrencyHistogram, 0);
}

TEST_F(MultiBufferDataSourceSharingMetricsTest,
       OpaqueRedirectRecordedAsNotShared) {
  base::test::TestFuture<bool> init;
  TestMultiBufferDataProvider* provider = StartSource(kHttpUrl, &init);
  ASSERT_TRUE(provider);
  FollowRedirect(provider, kHttpUrl, kHttpDifferentOriginUrl);

  WebURLResponse opaque_resp =
      TestResponseGenerator(KURL(kHttpDifferentOriginUrl), kFileSize)
          .Generate206(0);
  opaque_resp.SetType(network::mojom::blink::FetchResponseType::kOpaque);
  provider->DidReceiveResponse(opaque_resp);
  EXPECT_EQ(url_index_.last_url_data()->cache_lookup_mode(),
            UrlData::kCacheDisabled);
  DeliverBytes(provider, kDataSize);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(init.Get());

  histograms_.ExpectUniqueSample(kSrcOutcomeHistogram, Outcome::kNotShared, 1);
  histograms_.ExpectTotalCount(kSimpleConcurrencyHistogram, 0);
  histograms_.ExpectTotalCount(kOtherConcurrencyHistogram, 0);
}

TEST_F(MultiBufferDataSourceSharingMetricsTest,
       FailedRedirectAndStoppedLoadOmitted) {
  TestResponseGenerator generator(KURL(kHttpUrl), kFileSize);
  SeedLoad(kHttpUrl, generator.Generate206(0));
  scoped_refptr<UrlData> entry = url_index_.last_url_data();

  // SW redirect hits `entry` during lookup before failing validation on 404.
  base::test::TestFuture<bool> init_failed;
  TestMultiBufferDataProvider* prov_failed =
      StartSource(kHttpDifferentPathUrl, &init_failed);
  ASSERT_TRUE(prov_failed);
  FollowRedirect(prov_failed, kHttpDifferentPathUrl, kHttpUrl,
                 /*via_service_worker=*/true);
  prov_failed->DidReceiveResponse(generator.Generate404());
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(init_failed.Get());
  EXPECT_EQ(entry->active_consumer_count(), 1);

  base::test::TestFuture<bool> init_stopped;
  ASSERT_TRUE(StartSource("http://localhost/stopped.webm", &init_stopped));
  sources_.back()->Stop();
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(init_stopped.IsReady());

  histograms_.ExpectUniqueSample(kSrcOutcomeHistogram, Outcome::kNotShared, 1);
  histograms_.ExpectTotalCount(kSimpleConcurrencyHistogram, 0);
  histograms_.ExpectTotalCount(kOtherConcurrencyHistogram, 0);
}

TEST_F(MultiBufferDataSourceSharingMetricsTest,
       RacingNonRangeResponsesStayNotShared) {
  // `DidFinishLoading()` discards the return value of `TryInsert()`, so racing
  // non-range loads both record NotShared and a third load sees concurrency 2.
  WebURLResponse ok_no_range{KURL(kHttpUrl)};
  ok_no_range.SetHttpStatusCode(200);
  ok_no_range.SetExpectedContentLength(kDataSize);

  base::test::TestFuture<bool> init1;
  base::test::TestFuture<bool> init2;
  TestMultiBufferDataProvider* prov1 = StartSource(kHttpUrl, &init1);
  TestMultiBufferDataProvider* prov2 = StartSource(kHttpUrl, &init2);
  ASSERT_TRUE(prov1);
  ASSERT_TRUE(prov2);
  prov1->DidReceiveResponse(ok_no_range);
  prov2->DidReceiveResponse(ok_no_range);
  DeliverBytes(prov1, kDataSize);
  DeliverBytes(prov2, kDataSize);
  prov1->DidFinishLoading();
  prov2->DidFinishLoading();
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(init1.Get());
  EXPECT_TRUE(init2.Get());

  ExpectCacheHit(kHttpUrl);

  EXPECT_THAT(histograms_.GetAllSamples(kSrcOutcomeHistogram),
              testing::ElementsAre(
                  base::Bucket(Outcome::kNotShared, 2),
                  base::Bucket(Outcome::kHitFullyCachedSameOrigin, 1)));
  histograms_.ExpectUniqueSample(kSimpleConcurrencyHistogram, 2, 1);
  histograms_.ExpectTotalCount(kOtherConcurrencyHistogram, 0);
}

TEST_F(MultiBufferDataSourceSharingMetricsTest,
       HlsUsesHlsHistogramAndSkipsConcurrency) {
  MultiBufferDataSource::Factory factory(
      std::make_unique<NiceMock<media::MockMediaLog>>(),
      base::BindRepeating(
          [](UrlIndex* url_index,
             scoped_refptr<const SecurityOrigin> security_origin,
             const GURL& url, media::DataSource::CacheMode cache_mode,
             media::DataSource::EncodingMode encoding_mode,
             media::DataSource::CorsMode cors_mode,
             media::DataSource::FrameOriginPolicy frame_origin_policy,
             base::OnceCallback<void(scoped_refptr<UrlData>)> cb) {
            std::move(cb).Run(url_index->GetByUrl(
                KURL(url), UrlData::CORS_UNSPECIFIED,
                cache_mode == media::DataSource::CacheMode::kBypassCache
                    ? UrlData::kCacheDisabled
                    : UrlData::kNormal,
                std::move(security_origin), encoding_mode,
                UrlData::ServiceWorkerMode::kAllow, frame_origin_policy));
          },
          base::Unretained(&url_index_), security_origin_),
      /*is_audio_element=*/false, media::DataSource::AUTO, base::DoNothing(),
      base::DefaultTickClock::GetInstance(), task_runner_);

  std::vector<std::unique_ptr<media::CrossOriginDataSource>> hls_sources;
  auto create_and_init = [&](const char* url,
                             media::DataSource::CacheMode cache_mode,
                             base::test::TestFuture<bool>* init) {
    base::test::TestFuture<std::unique_ptr<media::CrossOriginDataSource>>
        created;
    factory.Create(
        GURL(url), cache_mode, media::DataSource::EncodingMode::kIdentity,
        media::DataSource::CorsMode::kDefault,
        media::DataSource::FrameOriginPolicy::kAllow, created.GetCallback());
    hls_sources.push_back(created.Take());
    const auto before = test_data_providers;
    hls_sources.back()->Initialize(init->GetCallback());
    return FindAddedProvider(before);
  };

  constexpr char kManifestUrl[] = "http://localhost/playlist.m3u8";
  base::test::TestFuture<bool> init_manifest;
  TestMultiBufferDataProvider* prov_manifest = create_and_init(
      kManifestUrl, media::DataSource::CacheMode::kBypassCache, &init_manifest);
  ASSERT_TRUE(prov_manifest);
  prov_manifest->DidReceiveResponse(
      TestResponseGenerator(KURL(kManifestUrl), kFileSize).Generate206(0));
  DeliverBytes(prov_manifest, kDataSize);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(init_manifest.Get());

  base::test::TestFuture<bool> init_seg1;
  TestMultiBufferDataProvider* prov_seg1 = create_and_init(
      kHttpUrl, media::DataSource::CacheMode::kHitCache, &init_seg1);
  ASSERT_TRUE(prov_seg1);
  prov_seg1->DidReceiveResponse(
      TestResponseGenerator(KURL(kHttpUrl), kFileSize).Generate206(0));
  DeliverBytes(prov_seg1, kDataSize);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(init_seg1.Get());

  base::test::TestFuture<bool> init_seg2;
  EXPECT_EQ(create_and_init(kHttpUrl, media::DataSource::CacheMode::kHitCache,
                            &init_seg2),
            nullptr);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(init_seg2.Get());

  for (const auto& source : hls_sources) {
    source->Stop();
  }
  base::RunLoop().RunUntilIdle();

  EXPECT_THAT(
      histograms_.GetAllSamples(kHlsOutcomeHistogram),
      testing::ElementsAre(base::Bucket(Outcome::kCacheDisabled, 1),
                           base::Bucket(Outcome::kNotShared, 1),
                           base::Bucket(Outcome::kHitPartialSameOrigin, 1)));
  histograms_.ExpectTotalCount(kSrcOutcomeHistogram, 0);
  histograms_.ExpectTotalCount(kSimpleConcurrencyHistogram, 0);
  histograms_.ExpectTotalCount(kOtherConcurrencyHistogram, 0);
}

}  // namespace blink
