// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/url_fetcher_downloader.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/update_client/cancellation.h"
#include "components/update_client/crx_downloader.h"
#include "components/update_client/net/network_chromium.h"
#include "components/update_client/network.h"
#include "components/update_client/update_client_errors.h"
#include "components/update_client/update_client_metrics.h"
#include "components/update_client/utils.h"
#include "crypto/hash.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "net/base/net_errors.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_POSIX)
#include <unistd.h>
#endif

namespace update_client {

namespace {

constexpr char kUrl[] = "http://localhost/download/test.crx";
constexpr char kOtherUrl[] = "http://localhost/download/other.crx";
constexpr char kHash[] =
    "6fc4b93fd11134de1300c2c0bb88c12b644a4ec0fd7c9b12cb7cc067667bde87";
constexpr char kPayload[] = "partial-download-resumption-payload";

std::string Sha256Hex(std::string_view data) {
  return base::HexEncodeLower(crypto::hash::Sha256(base::as_byte_span(data)));
}

void AddHttpResponse(network::TestURLLoaderFactory& factory,
                     std::string_view raw_headers,
                     std::string_view body,
                     int net_error = net::OK) {
  auto head = network::mojom::URLResponseHead::New();
  head->headers = net::HttpResponseHeaders::TryToCreate(raw_headers);
  head->content_length = body.size();
  network::URLLoaderCompletionStatus status(net_error);
  status.decoded_body_length = base::ByteSize(body.size());
  factory.AddResponse(GURL(kUrl), std::move(head), body, status);
}

// A network fetcher that never completes on its own and reports completion
// with net::ERR_ABORTED once it is cancelled, as the NetworkFetcher contract
// requires.
class CompletingOnCancelNetworkFetcher : public NetworkFetcher {
 public:
  explicit CompletingOnCancelNetworkFetcher(base::OnceClosure on_start)
      : on_start_(std::move(on_start)) {}
  ~CompletingOnCancelNetworkFetcher() override = default;

  void PostRequest(
      const GURL& url,
      const std::string& post_data,
      const std::string& content_type,
      const base::flat_map<std::string, std::string>& post_additional_headers,
      ResponseStartedCallback response_started_callback,
      ProgressCallback progress_callback,
      PostRequestCompleteCallback post_request_complete_callback) override {
    NOTREACHED();
  }

  base::OnceClosure DownloadToFile(
      const GURL& url,
      const base::FilePath& file_path,
      ResponseStartedCallback response_started_callback,
      ProgressCallback progress_callback,
      DownloadToFileCompleteCallback download_to_file_complete_callback)
      override {
    complete_callback_ = std::move(download_to_file_complete_callback);
    std::move(on_start_).Run();
    // The fetcher must outlive the fetch: the callback is bound unretained.
    return base::BindOnce(&CompletingOnCancelNetworkFetcher::Cancel,
                          base::Unretained(this));
  }

 private:
  void Cancel() {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(complete_callback_),
                                  net::ERR_ABORTED, /*content_size=*/-1));
  }

  base::OnceClosure on_start_;
  DownloadToFileCompleteCallback complete_callback_;
};

class CompletingOnCancelNetworkFetcherFactory : public NetworkFetcherFactory {
 public:
  explicit CompletingOnCancelNetworkFetcherFactory(
      base::RepeatingClosure on_start)
      : on_start_(std::move(on_start)) {}

  std::unique_ptr<NetworkFetcher> Create() const override {
    return std::make_unique<CompletingOnCancelNetworkFetcher>(on_start_);
  }

 private:
  ~CompletingOnCancelNetworkFetcherFactory() override = default;

  base::RepeatingClosure on_start_;
};

// A factory that fails to create network fetchers.
class NullNetworkFetcherFactory : public NetworkFetcherFactory {
 public:
  // NetworkFetcherFactory:
  std::unique_ptr<NetworkFetcher> Create() const override { return nullptr; }

 private:
  ~NullNetworkFetcherFactory() override = default;
};

// A network fetcher that completes synchronously inside DownloadToFile() and
// returns a non-null cancel closure that fails the test if invoked.
class SynchronousCompletingNetworkFetcher : public NetworkFetcher {
 public:
  // `destroyed` and `survived_sync_callback` must be non-null and outlive this
  // instance.
  SynchronousCompletingNetworkFetcher(bool* destroyed,
                                      bool* survived_sync_callback)
      : destroyed_(raw_ref<bool>::from_ptr(destroyed)),
        survived_sync_callback_(
            raw_ref<bool>::from_ptr(survived_sync_callback)) {}
  ~SynchronousCompletingNetworkFetcher() override { *destroyed_ = true; }

  void PostRequest(
      const GURL& url,
      const std::string& post_data,
      const std::string& content_type,
      const base::flat_map<std::string, std::string>& post_additional_headers,
      ResponseStartedCallback response_started_callback,
      ProgressCallback progress_callback,
      PostRequestCompleteCallback post_request_complete_callback) override {
    NOTREACHED();
  }

  base::OnceClosure DownloadToFile(
      const GURL& url,
      const base::FilePath& file_path,
      ResponseStartedCallback response_started_callback,
      ProgressCallback progress_callback,
      DownloadToFileCompleteCallback download_to_file_complete_callback)
      override {
    bool& destroyed = destroyed_.get();
    bool& survived_sync_callback = survived_sync_callback_.get();
    std::move(download_to_file_complete_callback)
        .Run(net::ERR_FAILED, /*content_size=*/-1);
    survived_sync_callback = !destroyed;
    return base::BindOnce([] { ADD_FAILURE() << "stale cancel invoked"; });
  }

 private:
  const raw_ref<bool> destroyed_;
  const raw_ref<bool> survived_sync_callback_;
};

class SynchronousCompletingNetworkFetcherFactory
    : public NetworkFetcherFactory {
 public:
  // `destroyed` and `survived_sync_callback` must be non-null and outlive this
  // instance and any created fetchers.
  SynchronousCompletingNetworkFetcherFactory(bool* destroyed,
                                             bool* survived_sync_callback)
      : destroyed_(raw_ref<bool>::from_ptr(destroyed)),
        survived_sync_callback_(
            raw_ref<bool>::from_ptr(survived_sync_callback)) {}

  std::unique_ptr<NetworkFetcher> Create() const override {
    return std::make_unique<SynchronousCompletingNetworkFetcher>(
        &destroyed_.get(), &survived_sync_callback_.get());
  }

 private:
  ~SynchronousCompletingNetworkFetcherFactory() override = default;

  const raw_ref<bool> destroyed_;
  const raw_ref<bool> survived_sync_callback_;
};

// A network fetcher whose resumable download reports a configured response
// code and outcome, optionally running `on_after_complete` right after
// invoking `complete_callback`.
class FakeResumableNetworkFetcher : public NetworkFetcher {
 public:
  FakeResumableNetworkFetcher(
      std::optional<int> response_code,
      ResumableDownloadResult result,
      base::OnceClosure on_after_complete,
      base::OnceClosure on_before_complete = base::NullCallback())
      : response_code_(response_code),
        result_(result),
        on_after_complete_(std::move(on_after_complete)),
        on_before_complete_(std::move(on_before_complete)) {}
  ~FakeResumableNetworkFetcher() override = default;

  void PostRequest(
      const GURL& url,
      const std::string& post_data,
      const std::string& content_type,
      const base::flat_map<std::string, std::string>& post_additional_headers,
      ResponseStartedCallback response_started_callback,
      ProgressCallback progress_callback,
      PostRequestCompleteCallback post_request_complete_callback) override {
    NOTREACHED();
  }

  base::OnceClosure DownloadToFile(
      const GURL& url,
      const base::FilePath& file_path,
      ResponseStartedCallback response_started_callback,
      ProgressCallback progress_callback,
      DownloadToFileCompleteCallback download_to_file_complete_callback)
      override {
    NOTREACHED();
  }

  base::OnceClosure DownloadToFileResumable(
      const GURL& url,
      const base::FilePath& file_path,
      int64_t initial_offset,
      ResponseStartedCallback response_started_callback,
      ProgressCallback progress_callback,
      DownloadToFileResumableCompleteCallback complete_callback) override {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            [](std::optional<int> response_code, ResumableDownloadResult result,
               ResponseStartedCallback response_started_callback,
               base::OnceClosure on_before_complete,
               DownloadToFileResumableCompleteCallback complete_callback,
               base::OnceClosure on_after_complete) {
              if (response_code.has_value()) {
                response_started_callback.Run(*response_code,
                                              result.content_size);
              }
              if (on_before_complete) {
                std::move(on_before_complete).Run();
              }
              std::move(complete_callback).Run(result);
              if (on_after_complete) {
                std::move(on_after_complete).Run();
              }
            },
            response_code_, result_, std::move(response_started_callback),
            std::move(on_before_complete_), std::move(complete_callback),
            std::move(on_after_complete_)));
    return base::DoNothing();
  }

 private:
  const std::optional<int> response_code_;
  const ResumableDownloadResult result_;
  base::OnceClosure on_after_complete_;
  base::OnceClosure on_before_complete_;
};

class FakeResumableNetworkFetcherFactory : public NetworkFetcherFactory {
 public:
  explicit FakeResumableNetworkFetcherFactory(
      NetworkFetcher::ResumableDownloadResult result,
      std::optional<int> response_code = std::nullopt,
      base::RepeatingClosure on_after_complete = base::NullCallback(),
      base::RepeatingClosure on_before_complete = base::NullCallback())
      : response_code_(response_code),
        result_(result),
        on_after_complete_(std::move(on_after_complete)),
        on_before_complete_(std::move(on_before_complete)) {}

  std::unique_ptr<NetworkFetcher> Create() const override {
    return std::make_unique<FakeResumableNetworkFetcher>(
        response_code_, result_, on_after_complete_, on_before_complete_);
  }

 private:
  ~FakeResumableNetworkFetcherFactory() override = default;

  const std::optional<int> response_code_;
  const NetworkFetcher::ResumableDownloadResult result_;
  base::RepeatingClosure on_after_complete_;
  base::RepeatingClosure on_before_complete_;
};

}  // namespace

class UrlFetcherDownloaderTest : public testing::Test {
 protected:
  UrlFetcherDownloaderTest()
      : task_environment_(base::test::TaskEnvironment::MainThreadType::IO),
        shared_url_loader_factory_(
            base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
                &test_url_loader_factory_)) {}

  scoped_refptr<UrlFetcherDownloader> MakeDownloader(
      const std::string& app_id = "app_id",
      std::optional<base::FilePath> cache_root = std::nullopt) {
    return base::MakeRefCounted<UrlFetcherDownloader>(
        /*successor=*/nullptr,
        base::MakeRefCounted<NetworkFetcherChromiumFactory>(
            shared_url_loader_factory_,
            base::BindRepeating([](const GURL& url) { return false; })),
        app_id, "UrlFetcherDownloaderTest", std::move(cache_root));
  }

  base::FilePath PartialFilePath(const base::ScopedTempDir& cache_dir,
                                 const std::string& app_id,
                                 const std::string& hash) {
    return GetPartialDownloadDir(cache_dir.GetPath(), app_id, hash)
        .Append(kPartialPayloadFileName);
  }

  const base::FilePath& download_dir(
      const UrlFetcherDownloader& downloader) const {
    return downloader.download_dir_;
  }

  // Starts `downloader`, streams `first_chunk` while keeping the pipe open,
  // then cancels with `mode`.
  void StreamPartialAndCancel(scoped_refptr<UrlFetcherDownloader> downloader,
                              const std::string& hash,
                              std::string_view first_chunk,
                              int64_t total_size,
                              CancelMode mode) {
    mojo::ScopedDataPipeProducerHandle producer;
    mojo::ScopedDataPipeConsumerHandle consumer;
    ASSERT_EQ(mojo::CreateDataPipe(nullptr, producer, consumer),
              MOJO_RESULT_OK);

    base::RunLoop progress_loop;
    base::RunLoop complete_loop;
    CancelCallback cancel = downloader->StartDownloadFromUrl(
        GURL(kUrl), hash,
        base::BindLambdaForTesting([&](int64_t downloaded, int64_t /*total*/) {
          if (downloaded >= static_cast<int64_t>(first_chunk.size())) {
            progress_loop.Quit();
          }
        }),
        RecordingCallback(complete_loop));

    test_url_loader_factory_.WaitForRequest(GURL(kUrl));
    network::TestURLLoaderFactory::PendingRequest* pending =
        test_url_loader_factory_.GetPendingRequest(0);
    ASSERT_TRUE(pending);

    auto head = network::mojom::URLResponseHead::New();
    head->headers = net::HttpResponseHeaders::TryToCreate(
        base::StrCat({"HTTP/1.1 200 OK\r\nContent-Length: ",
                      base::NumberToString(total_size), "\r\n"}));
    head->content_length = total_size;
    pending->client->OnReceiveResponse(std::move(head), std::move(consumer),
                                       std::nullopt);
    ASSERT_EQ(producer->WriteAllData(base::as_byte_span(first_chunk)),
              MOJO_RESULT_OK);
    progress_loop.Run();

    std::move(cancel).Run(mode);
    complete_loop.Run();
    base::ThreadPoolInstance::Get()->FlushForTesting();
  }

  // Returns a download callback that records the result and quits `run_loop`.
  CrxDownloader::DownloadCallback RecordingCallback(base::RunLoop& run_loop) {
    return base::BindLambdaForTesting([&](const CrxDownloader::Result& result) {
      ++num_complete_calls_;
      result_ = result;
      run_loop.Quit();
    });
  }

  // Drains the pending tasks so that a second completion, if one were posted,
  // would be observed by the count below. There is no condition to wait for
  // here: the expectation is that nothing further happens.
  void ExpectNoFurtherCompletion() {
    const int completions = num_complete_calls_;
    // A completion crosses at most two hops after leaving the thread pool:
    // the network fetcher reports to the downloader, which posts the result
    // to the main thread. Draining twice covers both.
    for (int i = 0; i < 2; ++i) {
      base::ThreadPoolInstance::Get()->FlushForTesting();
      // The sentinel runs after everything queued ahead of it on this
      // sequence, so the loop quits once those tasks have run.
      base::RunLoop drain_loop;
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, drain_loop.QuitClosure());
      drain_loop.Run();
    }
    EXPECT_EQ(completions, num_complete_calls_);
  }

  base::test::TaskEnvironment task_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  scoped_refptr<network::SharedURLLoaderFactory> shared_url_loader_factory_;
  int num_complete_calls_ = 0;
  CrxDownloader::Result result_;
};

// Cancelling before the download directory has been created reports the
// cancellation once, when the directory becomes ready.
TEST_F(UrlFetcherDownloaderTest, CancelBeforeDownloadDirCreated) {
  auto downloader = MakeDownloader();
  base::RunLoop run_loop;
  CancelCallback cancel = downloader->StartDownloadFromUrl(
      GURL(kUrl), kHash, base::DoNothing(), RecordingCallback(run_loop));

  std::move(cancel).Run(CancelMode::kDeletePartialDownload);
  run_loop.Run();

  EXPECT_EQ(1, num_complete_calls_);
  EXPECT_EQ(std::to_underlying(CrxDownloaderError::CANCELLED), result_.error);
  // The download directory, created after the cancellation, is not leaked.
  ASSERT_FALSE(downloader->download_dir_.empty());
  // The deletion runs on the thread pool and reports nothing back.
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_FALSE(base::DirectoryExists(downloader->download_dir_));
}

// Cancelling while the network fetch is in flight reports the cancellation
// once and stops the fetch.
TEST_F(UrlFetcherDownloaderTest, CancelWhileFetchInFlight) {
  auto downloader = MakeDownloader();
  base::RunLoop request_loop;
  test_url_loader_factory_.SetInterceptor(base::BindLambdaForTesting(
      [&](const network::ResourceRequest&) { request_loop.Quit(); }));

  base::RunLoop run_loop;
  CancelCallback cancel = downloader->StartDownloadFromUrl(
      GURL(kUrl), kHash, base::DoNothing(), RecordingCallback(run_loop));
  // Wait for the fetch to start; the response is never provided.
  request_loop.Run();
  ASSERT_EQ(0, num_complete_calls_);

  std::move(cancel).Run(CancelMode::kDeletePartialDownload);
  run_loop.Run();
  ExpectNoFurtherCompletion();

  EXPECT_EQ(1, num_complete_calls_);
  EXPECT_EQ(std::to_underlying(CrxDownloaderError::CANCELLED), result_.error);
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
  // The cancellation is recorded like any other completion.
  ASSERT_EQ(1u, downloader->download_metrics().size());
  EXPECT_EQ(std::to_underlying(CrxDownloaderError::CANCELLED),
            downloader->download_metrics()[0].error);
}

// Cancelling after the download has completed does nothing.
TEST_F(UrlFetcherDownloaderTest, CancelAfterCompletionIsNoOp) {
  auto downloader = MakeDownloader();
  test_url_loader_factory_.AddResponse(kUrl, "not a crx");

  base::RunLoop run_loop;
  CancelCallback cancel = downloader->StartDownloadFromUrl(
      GURL(kUrl), kHash, base::DoNothing(), RecordingCallback(run_loop));
  run_loop.Run();
  ASSERT_EQ(1, num_complete_calls_);
  // The content does not match the hash, which is the expected outcome here;
  // what matters is that the download completed.
  EXPECT_EQ(std::to_underlying(CrxDownloaderError::BAD_HASH), result_.error);

  std::move(cancel).Run(CancelMode::kDeletePartialDownload);
  ExpectNoFurtherCompletion();
}

// A network fetcher that reports completion asynchronously after being
// cancelled results in exactly one CANCELLED completion, and the fetcher is
// not destroyed while its fetch is in flight.
TEST_F(UrlFetcherDownloaderTest, CancelWithFetcherCompletingOnCancel) {
  base::RunLoop start_loop;
  auto downloader = base::MakeRefCounted<UrlFetcherDownloader>(
      /*successor=*/nullptr,
      base::MakeRefCounted<CompletingOnCancelNetworkFetcherFactory>(
          start_loop.QuitClosure()),
      "app_id", "UrlFetcherDownloaderTest", std::nullopt);

  base::RunLoop run_loop;
  CancelCallback cancel = downloader->StartDownloadFromUrl(
      GURL(kUrl), kHash, base::DoNothing(), RecordingCallback(run_loop));
  start_loop.Run();
  ASSERT_EQ(0, num_complete_calls_);

  std::move(cancel).Run(CancelMode::kDeletePartialDownload);
  run_loop.Run();
  ExpectNoFurtherCompletion();

  EXPECT_EQ(1, num_complete_calls_);
  EXPECT_EQ(std::to_underlying(CrxDownloaderError::CANCELLED), result_.error);
}

// A second cancellation is a no-op.
TEST_F(UrlFetcherDownloaderTest, CancelTwice) {
  auto downloader = MakeDownloader();
  base::RunLoop request_loop;
  test_url_loader_factory_.SetInterceptor(base::BindLambdaForTesting(
      [&](const network::ResourceRequest&) { request_loop.Quit(); }));

  base::RunLoop run_loop;
  CancelCallback cancel = downloader->StartDownloadFromUrl(
      GURL(kUrl), kHash, base::DoNothing(), RecordingCallback(run_loop));
  request_loop.Run();

  std::move(cancel).Run(CancelMode::kDeletePartialDownload);
  downloader->Cancel(CancelMode::kDeletePartialDownload);
  run_loop.Run();
  ExpectNoFurtherCompletion();

  EXPECT_EQ(1, num_complete_calls_);
  EXPECT_EQ(std::to_underlying(CrxDownloaderError::CANCELLED), result_.error);
}

// A factory that fails to create network fetchers fails the download once,
// after trying every URL, without leaking the download directories.
TEST_F(UrlFetcherDownloaderTest, NoNetworkFetcher) {
  auto downloader = base::MakeRefCounted<UrlFetcherDownloader>(
      /*successor=*/nullptr, base::MakeRefCounted<NullNetworkFetcherFactory>(),
      "app_id", "UrlFetcherDownloaderTest", std::nullopt);

  base::RunLoop run_loop;
  downloader->StartDownload({GURL(kUrl), GURL(kOtherUrl)}, kHash,
                            base::DoNothing(), RecordingCallback(run_loop));
  run_loop.Run();
  ExpectNoFurtherCompletion();

  EXPECT_EQ(1, num_complete_calls_);
  EXPECT_EQ(std::to_underlying(CrxDownloaderError::NO_NETWORK_FETCHER),
            result_.error);
  // The downloader doesn't treat this error as handled, so it tries each URL.
  const std::vector<CrxDownloader::DownloadMetrics> metrics =
      downloader->download_metrics();
  ASSERT_EQ(2u, metrics.size());
  EXPECT_EQ(GURL(kUrl), metrics[0].url);
  EXPECT_EQ(GURL(kOtherUrl), metrics[1].url);
  for (const CrxDownloader::DownloadMetrics& attempt : metrics) {
    EXPECT_EQ(std::to_underlying(CrxDownloaderError::NO_NETWORK_FETCHER),
              attempt.error);
  }
  // `download_dir_` holds the directory of the last attempt.
  ASSERT_FALSE(downloader->download_dir_.empty());
  EXPECT_FALSE(base::DirectoryExists(downloader->download_dir_));
}

// Synchronous fetcher completion defers fetcher destruction across stack
// unwinding and does not arm the returned cancel closure.
TEST_F(UrlFetcherDownloaderTest,
       SynchronousFetcherCompletionDefersDeletionAndIgnoresCancel) {
  bool destroyed = false;
  bool destroyed_before_complete = false;
  bool survived_sync_callback = false;
  auto downloader = base::MakeRefCounted<UrlFetcherDownloader>(
      /*successor=*/nullptr,
      base::MakeRefCounted<SynchronousCompletingNetworkFetcherFactory>(
          &destroyed, &survived_sync_callback),
      "app_id", "UrlFetcherDownloaderTest", std::nullopt);

  base::RunLoop run_loop;
  CancelCallback cancel = downloader->StartDownloadFromUrl(
      GURL(kUrl), kHash, base::DoNothing(),
      base::BindLambdaForTesting([&](const CrxDownloader::Result& result) {
        destroyed_before_complete = destroyed;
        ++num_complete_calls_;
        result_ = result;
        run_loop.Quit();
      }));
  run_loop.Run();

  EXPECT_TRUE(survived_sync_callback);
  EXPECT_TRUE(destroyed_before_complete);
  EXPECT_TRUE(destroyed);
  EXPECT_FALSE(downloader->cancel_callback_);
  EXPECT_EQ(1, num_complete_calls_);
  EXPECT_EQ(net::ERR_FAILED, result_.error);

  downloader->Cancel(CancelMode::kDeletePartialDownload);
  std::move(cancel).Run(CancelMode::kDeletePartialDownload);
  ExpectNoFurtherCompletion();
}

TEST_F(UrlFetcherDownloaderTest,
       KeepPartialDownloadPreservesFileAndResumesWith206) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const std::string payload(kPayload);
  const std::string hash = Sha256Hex(payload);
  const size_t split = payload.size() / 2;
  const std::string_view first_chunk =
      std::string_view(payload).substr(0, split);
  const std::string_view second_chunk = std::string_view(payload).substr(split);

  StreamPartialAndCancel(MakeDownloader("app_id", cache_dir.GetPath()), hash,
                         first_chunk, payload.size(),
                         CancelMode::kKeepPartialDownload);
  EXPECT_EQ(std::to_underlying(CrxDownloaderError::CANCELLED), result_.error);
  const base::FilePath part_file = PartialFilePath(cache_dir, "app_id", hash);
  std::string on_disk;
  ASSERT_TRUE(base::ReadFileToString(part_file, &on_disk));
  EXPECT_EQ(on_disk, first_chunk);

  test_url_loader_factory_.ClearResponses();
  test_url_loader_factory_.pending_requests()->clear();
  std::optional<std::string> range_header;
  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        range_header =
            request.headers.GetHeader(net::HttpRequestHeaders::kRange);
      }));
  AddHttpResponse(
      test_url_loader_factory_,
      base::StrCat({"HTTP/1.1 206 Partial Content\r\nContent-Range: bytes ",
                    base::NumberToString(split), "-",
                    base::NumberToString(payload.size() - 1), "/",
                    base::NumberToString(payload.size()),
                    "\r\nContent-Length: ",
                    base::NumberToString(second_chunk.size()), "\r\n"}),
      second_chunk);

  scoped_refptr<UrlFetcherDownloader> resume_downloader =
      MakeDownloader("app_id", cache_dir.GetPath());
  std::vector<std::pair<int64_t, int64_t>> progress_updates;
  base::RunLoop run_loop;
  resume_downloader->StartDownloadFromUrl(
      GURL(kUrl), hash,
      base::BindLambdaForTesting([&](int64_t downloaded, int64_t total) {
        progress_updates.emplace_back(downloaded, total);
      }),
      RecordingCallback(run_loop));
  run_loop.Run();

  EXPECT_EQ(range_header,
            base::StrCat({"bytes=", base::NumberToString(split), "-"}));
  EXPECT_EQ(0, result_.error);
  ASSERT_FALSE(progress_updates.empty());
  EXPECT_EQ(progress_updates.back(),
            std::make_pair(static_cast<int64_t>(payload.size()),
                           static_cast<int64_t>(payload.size())));
  ASSERT_EQ(1u, resume_downloader->download_metrics().size());
  EXPECT_EQ(static_cast<int64_t>(second_chunk.size()),
            resume_downloader->download_metrics()[0].downloaded_bytes);
  std::string completed;
  ASSERT_TRUE(base::ReadFileToString(result_.response, &completed));
  EXPECT_EQ(completed, payload);
}

TEST_F(UrlFetcherDownloaderTest, DeletePartialDownloadDeletesPartialFile) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const std::string payload(kPayload);
  StreamPartialAndCancel(MakeDownloader("app_id", cache_dir.GetPath()),
                         Sha256Hex(payload), payload.substr(0, 8),
                         payload.size(), CancelMode::kDeletePartialDownload);
  EXPECT_EQ(std::to_underlying(CrxDownloaderError::CANCELLED), result_.error);
  EXPECT_FALSE(base::PathExists(
      GetPartialDownloadAppDir(cache_dir.GetPath(), "app_id")));
}

TEST_F(UrlFetcherDownloaderTest, ServerFallback200TruncatesPartialFile) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const std::string payload(kPayload);
  const std::string hash = Sha256Hex(payload);
  const base::FilePath part_file = PartialFilePath(cache_dir, "app_id", hash);
  ASSERT_TRUE(base::CreateDirectory(part_file.DirName()));
  ASSERT_TRUE(base::WriteFile(part_file, "stale-prefix"));

  AddHttpResponse(test_url_loader_factory_,
                  base::StrCat({"HTTP/1.1 200 OK\r\nContent-Length: ",
                                base::NumberToString(payload.size()), "\r\n"}),
                  payload);

  scoped_refptr<UrlFetcherDownloader> downloader =
      MakeDownloader("app_id", cache_dir.GetPath());
  base::RunLoop run_loop;
  downloader->StartDownloadFromUrl(GURL(kUrl), hash, base::DoNothing(),
                                   RecordingCallback(run_loop));
  run_loop.Run();

  EXPECT_EQ(0, result_.error);
  ASSERT_EQ(1u, downloader->download_metrics().size());
  EXPECT_EQ(static_cast<int64_t>(payload.size()),
            downloader->download_metrics()[0].downloaded_bytes);
  std::string completed;
  ASSERT_TRUE(base::ReadFileToString(result_.response, &completed));
  EXPECT_EQ(completed, payload);
}

TEST_F(UrlFetcherDownloaderTest, Range416VerifiesCompleteOrPurgesCorrupt) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const std::string payload(kPayload);
  const std::string hash = Sha256Hex(payload);
  const base::FilePath part_file = PartialFilePath(cache_dir, "app_id", hash);
  ASSERT_TRUE(base::CreateDirectory(part_file.DirName()));
  ASSERT_TRUE(base::WriteFile(part_file, payload));

  AddHttpResponse(test_url_loader_factory_,
                  base::StrCat({"HTTP/1.1 416 Range Not Satisfiable\r\n"
                                "Content-Range: bytes */",
                                base::NumberToString(payload.size()), "\r\n"}),
                  "");
  scoped_refptr<UrlFetcherDownloader> valid_downloader =
      MakeDownloader("app_id", cache_dir.GetPath());
  {
    base::RunLoop run_loop;
    valid_downloader->StartDownloadFromUrl(GURL(kUrl), hash, base::DoNothing(),
                                           RecordingCallback(run_loop));
    run_loop.Run();
  }
  EXPECT_EQ(0, result_.error);
  ASSERT_EQ(1u, valid_downloader->download_metrics().size());
  EXPECT_EQ(0, valid_downloader->download_metrics()[0].downloaded_bytes);
  EXPECT_EQ(static_cast<int64_t>(payload.size()),
            valid_downloader->download_metrics()[0].total_bytes);

  ASSERT_TRUE(base::WriteFile(part_file, std::string(payload.size(), 'x')));
  scoped_refptr<UrlFetcherDownloader> corrupt_downloader =
      MakeDownloader("app_id", cache_dir.GetPath());
  {
    base::RunLoop run_loop;
    corrupt_downloader->StartDownloadFromUrl(
        GURL(kUrl), hash, base::DoNothing(), RecordingCallback(run_loop));
    run_loop.Run();
  }
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_EQ(std::to_underlying(CrxDownloaderError::BAD_HASH), result_.error);
  EXPECT_EQ(0, result_.extra_code1);
  EXPECT_FALSE(base::PathExists(part_file));
}

TEST_F(UrlFetcherDownloaderTest, Invalid206PurgesAndHttp503PreservesPartial) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const std::string payload(kPayload);
  const std::string hash = Sha256Hex(payload);
  const base::FilePath part_file = PartialFilePath(cache_dir, "app_id", hash);
  ASSERT_TRUE(base::CreateDirectory(part_file.DirName()));
  ASSERT_TRUE(base::WriteFile(part_file, "prefix"));

  AddHttpResponse(test_url_loader_factory_,
                  "HTTP/1.1 503 Service Unavailable\r\n", "");
  {
    base::RunLoop run_loop;
    MakeDownloader("app_id", cache_dir.GetPath())
        ->StartDownloadFromUrl(GURL(kUrl), hash, base::DoNothing(),
                               RecordingCallback(run_loop));
    run_loop.Run();
  }
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_EQ(503, result_.error);
  EXPECT_TRUE(base::PathExists(part_file));

  test_url_loader_factory_.ClearResponses();
  AddHttpResponse(
      test_url_loader_factory_,
      "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 99-105/120\r\n",
      "bad");
  {
    base::RunLoop run_loop;
    MakeDownloader("app_id", cache_dir.GetPath())
        ->StartDownloadFromUrl(GURL(kUrl), hash, base::DoNothing(),
                               RecordingCallback(run_loop));
    run_loop.Run();
  }
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_EQ(206, result_.error);
  EXPECT_EQ(net::ERR_INVALID_RESPONSE, result_.extra_code1);
  EXPECT_FALSE(base::PathExists(part_file));
}

TEST_F(UrlFetcherDownloaderTest,
       ExpiredTtlAndStrayEntriesCleanedWhileSiblingHashPreserved) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const std::string payload(kPayload);
  const std::string hash = Sha256Hex(payload);
  const base::FilePath sibling_file =
      PartialFilePath(cache_dir, "app_id", std::string(64, '0'));
  ASSERT_TRUE(base::CreateDirectory(sibling_file.DirName()));
  ASSERT_TRUE(base::WriteFile(sibling_file, "sibling"));

  const base::FilePath expired_file =
      PartialFilePath(cache_dir, "app_id", hash);
  ASSERT_TRUE(base::CreateDirectory(expired_file.DirName()));
  ASSERT_TRUE(base::WriteFile(expired_file, "expired-prefix"));
  const base::FilePath stray_entry =
      expired_file.DirName().Append(FILE_PATH_LITERAL("decoded_xz"));
  ASSERT_TRUE(base::WriteFile(stray_entry, "stray"));
  const base::Time expired_time = base::Time::Now() - base::Days(8);
  ASSERT_TRUE(base::TouchFile(expired_file, expired_time, expired_time));

  std::optional<std::string> range_header;
  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        range_header =
            request.headers.GetHeader(net::HttpRequestHeaders::kRange);
      }));
  AddHttpResponse(test_url_loader_factory_,
                  base::StrCat({"HTTP/1.1 200 OK\r\nContent-Length: ",
                                base::NumberToString(payload.size()), "\r\n"}),
                  payload);

  base::RunLoop run_loop;
  MakeDownloader("app_id", cache_dir.GetPath())
      ->StartDownloadFromUrl(GURL(kUrl), hash, base::DoNothing(),
                             RecordingCallback(run_loop));
  run_loop.Run();

  EXPECT_TRUE(base::PathExists(sibling_file));
  EXPECT_FALSE(base::PathExists(stray_entry));
  EXPECT_EQ(std::nullopt, range_header);
  EXPECT_EQ(0, result_.error);
}

TEST_F(UrlFetcherDownloaderTest, DiskFullPurgesAppPartialDownloads) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const std::string payload(kPayload);
  const std::string hash = Sha256Hex(payload);
  const base::FilePath sibling_file =
      PartialFilePath(cache_dir, "app_id", std::string(64, '0'));
  ASSERT_TRUE(base::CreateDirectory(sibling_file.DirName()));
  ASSERT_TRUE(base::WriteFile(sibling_file, "sibling"));

  auto downloader = base::MakeRefCounted<UrlFetcherDownloader>(
      /*successor=*/nullptr,
      base::MakeRefCounted<FakeResumableNetworkFetcherFactory>(
          NetworkFetcher::ResumableDownloadResult{
              .net_error = net::ERR_FILE_NO_SPACE, .is_disk_full = true}),
      "app_id", "UrlFetcherDownloaderTest", cache_dir.GetPath());
  base::RunLoop run_loop;
  downloader->StartDownloadFromUrl(GURL(kUrl), hash, base::DoNothing(),
                                   RecordingCallback(run_loop));
  run_loop.Run();

  EXPECT_EQ(net::ERR_FILE_NO_SPACE, result_.error);
  EXPECT_FALSE(base::PathExists(
      GetPartialDownloadAppDir(cache_dir.GetPath(), "app_id")));
}

TEST_F(UrlFetcherDownloaderTest, UppercaseExpectedHashNormalizesPartialDir) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const std::string payload(kPayload);
  const std::string lower_hash = Sha256Hex(payload);
  const std::string upper_hash = base::ToUpperASCII(lower_hash);
  const size_t split = payload.size() / 2;
  const std::string_view first_chunk =
      std::string_view(payload).substr(0, split);
  const std::string_view second_chunk = std::string_view(payload).substr(split);

  const base::FilePath part_file =
      PartialFilePath(cache_dir, "app_id", lower_hash);
  ASSERT_TRUE(base::CreateDirectory(part_file.DirName()));
  ASSERT_TRUE(base::WriteFile(part_file, first_chunk));

  std::optional<std::string> range_header;
  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        range_header =
            request.headers.GetHeader(net::HttpRequestHeaders::kRange);
      }));
  AddHttpResponse(
      test_url_loader_factory_,
      base::StrCat({"HTTP/1.1 206 Partial Content\r\nContent-Range: bytes ",
                    base::NumberToString(split), "-",
                    base::NumberToString(payload.size() - 1), "/",
                    base::NumberToString(payload.size()),
                    "\r\nContent-Length: ",
                    base::NumberToString(second_chunk.size()), "\r\n"}),
      second_chunk);

  base::RunLoop run_loop;
  MakeDownloader("app_id", cache_dir.GetPath())
      ->StartDownloadFromUrl(GURL(kUrl), upper_hash, base::DoNothing(),
                             RecordingCallback(run_loop));
  run_loop.Run();

  EXPECT_EQ(range_header,
            base::StrCat({"bytes=", base::NumberToString(split), "-"}));
  EXPECT_EQ(0, result_.error);
  std::string completed;
  ASSERT_TRUE(base::ReadFileToString(result_.response, &completed));
  EXPECT_EQ(completed, payload);
}

#if BUILDFLAG(IS_POSIX)
TEST_F(UrlFetcherDownloaderTest, SymlinkedPartialRootFallsBackToTempDir) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  base::ScopedTempDir external_dir;
  ASSERT_TRUE(external_dir.CreateUniqueTempDir());
  ASSERT_TRUE(base::CreateSymbolicLink(
      external_dir.GetPath(),
      cache_dir.GetPath().AppendUTF8(kUrlFetcherPartialDir)));

  const std::string payload(kPayload);
  const std::string hash = Sha256Hex(payload);
  AddHttpResponse(test_url_loader_factory_,
                  base::StrCat({"HTTP/1.1 200 OK\r\nContent-Length: ",
                                base::NumberToString(payload.size()), "\r\n"}),
                  payload);

  scoped_refptr<UrlFetcherDownloader> downloader =
      MakeDownloader("app_id", cache_dir.GetPath());
  base::RunLoop run_loop;
  downloader->StartDownloadFromUrl(GURL(kUrl), hash, base::DoNothing(),
                                   RecordingCallback(run_loop));
  run_loop.Run();

  EXPECT_EQ(0, result_.error);
  EXPECT_FALSE(downloader->download_dir_.empty());
  EXPECT_FALSE(external_dir.GetPath().IsParent(downloader->download_dir_));
  EXPECT_FALSE(cache_dir.GetPath().IsParent(downloader->download_dir_));
  EXPECT_TRUE(base::IsDirectoryEmpty(external_dir.GetPath()));
  ASSERT_TRUE(RetryFileOperation(&base::DeletePathRecursively,
                                 downloader->download_dir_));
}

TEST_F(UrlFetcherDownloaderTest, UndeletableSymlinkPayloadFallsBackToTempDir) {
  if (geteuid() == 0) {
    GTEST_SKIP() << "Permissions are not enforced for root.";
  }

  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  base::ScopedTempDir external_dir;
  ASSERT_TRUE(external_dir.CreateUniqueTempDir());
  const base::FilePath target_file =
      external_dir.GetPath().AppendASCII("target");
  ASSERT_TRUE(base::WriteFile(target_file, "untouched"));

  const std::string payload(kPayload);
  const std::string hash = Sha256Hex(payload);
  const base::FilePath part_file = PartialFilePath(cache_dir, "app_id", hash);
  const base::FilePath hash_dir = part_file.DirName();
  ASSERT_TRUE(base::CreateDirectory(hash_dir));
  ASSERT_TRUE(base::CreateSymbolicLink(target_file, part_file));

  // Declared after `cache_dir` so write permission is restored before
  // `ScopedTempDir` deletes `cache_dir` on teardown.
  base::ScopedClosureRunner restore_permissions(base::BindOnce(
      [](const base::FilePath& dir) {
        EXPECT_TRUE(base::SetPosixFilePermissions(
            dir, base::FILE_PERMISSION_USER_MASK));
      },
      hash_dir));
  ASSERT_TRUE(base::SetPosixFilePermissions(
      hash_dir, base::FILE_PERMISSION_READ_BY_USER |
                    base::FILE_PERMISSION_EXECUTE_BY_USER));

  AddHttpResponse(test_url_loader_factory_,
                  base::StrCat({"HTTP/1.1 200 OK\r\nContent-Length: ",
                                base::NumberToString(payload.size()), "\r\n"}),
                  payload);

  scoped_refptr<UrlFetcherDownloader> downloader =
      MakeDownloader("app_id", cache_dir.GetPath());
  base::RunLoop run_loop;
  downloader->StartDownloadFromUrl(GURL(kUrl), hash, base::DoNothing(),
                                   RecordingCallback(run_loop));
  run_loop.Run();

  EXPECT_EQ(0, result_.error);
  EXPECT_FALSE(download_dir(*downloader).empty());
  EXPECT_FALSE(cache_dir.GetPath().IsParent(download_dir(*downloader)));
  std::string completed;
  ASSERT_TRUE(base::ReadFileToString(result_.response, &completed));
  EXPECT_EQ(completed, payload);
  std::string target_contents;
  ASSERT_TRUE(base::ReadFileToString(target_file, &target_contents));
  EXPECT_EQ(target_contents, "untouched");
  ASSERT_TRUE(RetryFileOperation(&base::DeletePathRecursively,
                                 download_dir(*downloader)));
}
#endif  // BUILDFLAG(IS_POSIX)

TEST_F(UrlFetcherDownloaderTest, BlockedPartialDirFallsBackToTempDir) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  ASSERT_TRUE(base::WriteFile(
      cache_dir.GetPath().AppendUTF8(kUrlFetcherPartialDir), "blocker"));

  const std::string payload(kPayload);
  const std::string hash = Sha256Hex(payload);
  AddHttpResponse(test_url_loader_factory_,
                  base::StrCat({"HTTP/1.1 200 OK\r\nContent-Length: ",
                                base::NumberToString(payload.size()), "\r\n"}),
                  payload);

  scoped_refptr<UrlFetcherDownloader> downloader =
      MakeDownloader("app_id", cache_dir.GetPath());
  base::RunLoop run_loop;
  downloader->StartDownloadFromUrl(GURL(kUrl), hash, base::DoNothing(),
                                   RecordingCallback(run_loop));
  run_loop.Run();

  EXPECT_EQ(0, result_.error);
  EXPECT_FALSE(download_dir(*downloader).empty());
  EXPECT_FALSE(cache_dir.GetPath().IsParent(download_dir(*downloader)));
  std::string completed;
  ASSERT_TRUE(base::ReadFileToString(result_.response, &completed));
  EXPECT_EQ(completed, payload);
  ASSERT_TRUE(RetryFileOperation(&base::DeletePathRecursively,
                                 download_dir(*downloader)));
}

TEST_F(UrlFetcherDownloaderTest, Failed416WithNetErrorDoesNotVerifyHash) {
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
  const std::string payload(kPayload);
  const std::string hash = Sha256Hex(payload);
  const base::FilePath part_file = PartialFilePath(cache_dir, "app_id", hash);
  ASSERT_TRUE(base::CreateDirectory(part_file.DirName()));
  ASSERT_TRUE(base::WriteFile(part_file, payload));

  auto downloader = base::MakeRefCounted<UrlFetcherDownloader>(
      /*successor=*/nullptr,
      base::MakeRefCounted<FakeResumableNetworkFetcherFactory>(
          NetworkFetcher::ResumableDownloadResult{.net_error = net::ERR_FAILED},
          /*response_code=*/416),
      "app_id", "UrlFetcherDownloaderTest", cache_dir.GetPath());
  base::RunLoop run_loop;
  downloader->StartDownloadFromUrl(GURL(kUrl), hash, base::DoNothing(),
                                   RecordingCallback(run_loop));
  run_loop.Run();
  base::ThreadPoolInstance::Get()->FlushForTesting();

  EXPECT_EQ(416, result_.error);
  EXPECT_EQ(net::ERR_FAILED, result_.extra_code1);
  EXPECT_TRUE(base::PathExists(part_file));
}

TEST_F(UrlFetcherDownloaderTest,
       LateDeleteCancelPurgesPartialsDuringErrorCleanupAndSuccess) {
  const std::string payload(kPayload);
  const std::string hash = Sha256Hex(payload);

  // Case 1: Cancel(kDeletePartialDownload) arrives while HTTP 503 cleanup is
  // in flight.
  {
    base::ScopedTempDir cache_dir;
    ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
    const base::FilePath part_file = PartialFilePath(cache_dir, "app_id", hash);
    const base::FilePath sibling_file =
        PartialFilePath(cache_dir, "app_id", std::string(64, '0'));
    ASSERT_TRUE(base::CreateDirectory(part_file.DirName()));
    ASSERT_TRUE(base::CreateDirectory(sibling_file.DirName()));
    ASSERT_TRUE(base::WriteFile(part_file, "prefix"));
    ASSERT_TRUE(base::WriteFile(sibling_file, "sibling"));

    CancelCallback cancel;
    auto downloader = base::MakeRefCounted<UrlFetcherDownloader>(
        /*successor=*/nullptr,
        base::MakeRefCounted<FakeResumableNetworkFetcherFactory>(
            NetworkFetcher::ResumableDownloadResult{
                .net_error = net::ERR_HTTP_RESPONSE_CODE_FAILURE},
            /*response_code=*/503, base::BindLambdaForTesting([&] {
              std::move(cancel).Run(CancelMode::kDeletePartialDownload);
            })),
        "app_id", "UrlFetcherDownloaderTest", cache_dir.GetPath());
    base::RunLoop run_loop;
    cancel = downloader->StartDownloadFromUrl(
        GURL(kUrl), hash, base::DoNothing(), RecordingCallback(run_loop));
    run_loop.Run();
    base::ThreadPoolInstance::Get()->FlushForTesting();

    EXPECT_EQ(std::to_underlying(CrxDownloaderError::CANCELLED), result_.error);
    ASSERT_EQ(1u, downloader->download_metrics().size());
    EXPECT_EQ(503, downloader->download_metrics()[0].error);
    EXPECT_FALSE(base::PathExists(
        GetPartialDownloadAppDir(cache_dir.GetPath(), "app_id")));
  }

  // Case 2: Cancel(kDeletePartialDownload) arrives before posted success
  // completion executes.
  {
    base::ScopedTempDir cache_dir;
    ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
    const base::FilePath part_file = PartialFilePath(cache_dir, "app_id", hash);
    const base::FilePath sibling_file =
        PartialFilePath(cache_dir, "app_id", std::string(64, '0'));
    ASSERT_TRUE(base::CreateDirectory(part_file.DirName()));
    ASSERT_TRUE(base::CreateDirectory(sibling_file.DirName()));
    ASSERT_TRUE(base::WriteFile(part_file, payload));
    ASSERT_TRUE(base::WriteFile(sibling_file, "sibling"));

    CancelCallback cancel;
    auto downloader = base::MakeRefCounted<UrlFetcherDownloader>(
        /*successor=*/nullptr,
        base::MakeRefCounted<FakeResumableNetworkFetcherFactory>(
            NetworkFetcher::ResumableDownloadResult{
                .net_error = net::OK,
                .content_size = static_cast<int64_t>(payload.size())},
            /*response_code=*/200, base::BindLambdaForTesting([&] {
              std::move(cancel).Run(CancelMode::kDeletePartialDownload);
            })),
        "app_id", "UrlFetcherDownloaderTest", cache_dir.GetPath());
    base::RunLoop run_loop;
    cancel = downloader->StartDownloadFromUrl(
        GURL(kUrl), hash, base::DoNothing(), RecordingCallback(run_loop));
    run_loop.Run();
    base::ThreadPoolInstance::Get()->FlushForTesting();

    EXPECT_EQ(std::to_underlying(CrxDownloaderError::CANCELLED), result_.error);
    EXPECT_TRUE(result_.response.empty());
    ASSERT_EQ(1u, downloader->download_metrics().size());
    EXPECT_EQ(std::to_underlying(CrxDownloaderError::CANCELLED),
              downloader->download_metrics()[0].error);
    EXPECT_FALSE(base::PathExists(
        GetPartialDownloadAppDir(cache_dir.GetPath(), "app_id")));
  }
}

TEST_F(UrlFetcherDownloaderTest, ResumeOutcomeAndBytesHistograms) {
  base::HistogramTester histograms;
  base::ScopedTempDir cache_dir;
  ASSERT_TRUE(cache_dir.CreateUniqueTempDir());

  // Fresh download (HTTP 200 without cached prefix).
  {
    const std::string payload = "fresh-payload";
    const std::string hash = Sha256Hex(payload);
    AddHttpResponse(
        test_url_loader_factory_,
        base::StrCat({"HTTP/1.1 200 OK\r\nContent-Length: ",
                      base::NumberToString(payload.size()), "\r\n"}),
        payload);
    base::RunLoop run_loop;
    MakeDownloader("app_id", cache_dir.GetPath())
        ->StartDownloadFromUrl(GURL(kUrl), hash, base::DoNothing(),
                               RecordingCallback(run_loop));
    run_loop.Run();
    EXPECT_EQ(0, result_.error);
  }

  // Resumed HTTP 206 and already-complete HTTP 416 with a 2 MiB prefix.
  const std::string large_prefix(2 * 1024 * 1024, 'a');
  const std::string large_suffix = "tail";
  const std::string large_payload = base::StrCat({large_prefix, large_suffix});
  const std::string large_hash = Sha256Hex(large_payload);
  const base::FilePath large_part =
      PartialFilePath(cache_dir, "app_id", large_hash);
  ASSERT_TRUE(base::CreateDirectory(large_part.DirName()));
  ASSERT_TRUE(base::WriteFile(large_part, large_prefix));
  test_url_loader_factory_.ClearResponses();
  AddHttpResponse(
      test_url_loader_factory_,
      base::StrCat({"HTTP/1.1 206 Partial Content\r\nContent-Range: bytes ",
                    base::NumberToString(large_prefix.size()), "-",
                    base::NumberToString(large_payload.size() - 1), "/",
                    base::NumberToString(large_payload.size()),
                    "\r\nContent-Length: ",
                    base::NumberToString(large_suffix.size()), "\r\n"}),
      large_suffix);
  {
    base::RunLoop run_loop;
    MakeDownloader("app_id", cache_dir.GetPath())
        ->StartDownloadFromUrl(GURL(kUrl), large_hash, base::DoNothing(),
                               RecordingCallback(run_loop));
    run_loop.Run();
    EXPECT_EQ(0, result_.error);
  }

  ASSERT_TRUE(base::WriteFile(large_part, large_payload));
  test_url_loader_factory_.ClearResponses();
  AddHttpResponse(
      test_url_loader_factory_,
      base::StrCat(
          {"HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */",
           base::NumberToString(large_payload.size()), "\r\n"}),
      "");
  {
    base::RunLoop run_loop;
    MakeDownloader("app_id", cache_dir.GetPath())
        ->StartDownloadFromUrl(GURL(kUrl), large_hash, base::DoNothing(),
                               RecordingCallback(run_loop));
    run_loop.Run();
    EXPECT_EQ(0, result_.error);
  }

  // Restarted HTTP 200 despite existing cached prefix.
  {
    const std::string payload = "restarted-payload";
    const std::string hash = Sha256Hex(payload);
    const base::FilePath part = PartialFilePath(cache_dir, "app_id", hash);
    ASSERT_TRUE(base::CreateDirectory(part.DirName()));
    ASSERT_TRUE(base::WriteFile(part, "stale-prefix"));
    test_url_loader_factory_.ClearResponses();
    AddHttpResponse(
        test_url_loader_factory_,
        base::StrCat({"HTTP/1.1 200 OK\r\nContent-Length: ",
                      base::NumberToString(payload.size()), "\r\n"}),
        payload);
    base::RunLoop run_loop;
    MakeDownloader("app_id", cache_dir.GetPath())
        ->StartDownloadFromUrl(GURL(kUrl), hash, base::DoNothing(),
                               RecordingCallback(run_loop));
    run_loop.Run();
    EXPECT_EQ(0, result_.error);
  }

  // Range mismatch HTTP 416.
  {
    const std::string payload = "mismatch-payload";
    const std::string hash = Sha256Hex(payload);
    const base::FilePath part = PartialFilePath(cache_dir, "app_id", hash);
    ASSERT_TRUE(base::CreateDirectory(part.DirName()));
    ASSERT_TRUE(base::WriteFile(part, "mismatch-prefix"));
    auto downloader = base::MakeRefCounted<UrlFetcherDownloader>(
        /*successor=*/nullptr,
        base::MakeRefCounted<FakeResumableNetworkFetcherFactory>(
            NetworkFetcher::ResumableDownloadResult{
                .net_error = net::ERR_FAILED, .invalidate_partial_file = true},
            /*response_code=*/416),
        "app_id", "UrlFetcherDownloaderTest", cache_dir.GetPath());
    base::RunLoop run_loop;
    downloader->StartDownloadFromUrl(GURL(kUrl), hash, base::DoNothing(),
                                     RecordingCallback(run_loop));
    run_loop.Run();
    base::ThreadPoolInstance::Get()->FlushForTesting();
    EXPECT_EQ(416, result_.error);
  }

  histograms.ExpectBucketCount(
      "UpdateClient.UrlFetcherDownloader.ResumeOutcome",
      metrics::UrlFetcherResumeOutcome::kFreshDownload, 1);
  histograms.ExpectBucketCount(
      "UpdateClient.UrlFetcherDownloader.ResumeOutcome",
      metrics::UrlFetcherResumeOutcome::kResumed206, 1);
  histograms.ExpectBucketCount(
      "UpdateClient.UrlFetcherDownloader.ResumeOutcome",
      metrics::UrlFetcherResumeOutcome::kRestarted200, 1);
  histograms.ExpectBucketCount(
      "UpdateClient.UrlFetcherDownloader.ResumeOutcome",
      metrics::UrlFetcherResumeOutcome::kRangeMismatch416, 1);
  histograms.ExpectBucketCount(
      "UpdateClient.UrlFetcherDownloader.ResumeOutcome",
      metrics::UrlFetcherResumeOutcome::kAlreadyComplete416, 1);
  histograms.ExpectTotalCount("UpdateClient.UrlFetcherDownloader.ResumeOutcome",
                              5);
  histograms.ExpectBucketCount("UpdateClient.UrlFetcherDownloader.ResumedBytes",
                               2, 2);
  histograms.ExpectTotalCount("UpdateClient.UrlFetcherDownloader.ResumedBytes",
                              2);
}

TEST_F(UrlFetcherDownloaderTest, ResumeOutcomeCachePurgedAndUnrecordedCases) {
  base::HistogramTester histograms;
  const std::string payload = kPayload;
  const std::string hash = Sha256Hex(payload);

  // Disk full triggers `kCachePurged`.
  {
    base::ScopedTempDir cache_dir;
    ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
    const base::FilePath part = PartialFilePath(cache_dir, "app_id", hash);
    ASSERT_TRUE(base::CreateDirectory(part.DirName()));
    ASSERT_TRUE(base::WriteFile(part, "prefix"));
    auto downloader = base::MakeRefCounted<UrlFetcherDownloader>(
        /*successor=*/nullptr,
        base::MakeRefCounted<FakeResumableNetworkFetcherFactory>(
            NetworkFetcher::ResumableDownloadResult{
                .net_error = net::ERR_FILE_NO_SPACE, .is_disk_full = true},
            /*response_code=*/206),
        "app_id", "UrlFetcherDownloaderTest", cache_dir.GetPath());
    base::RunLoop run_loop;
    downloader->StartDownloadFromUrl(GURL(kUrl), hash, base::DoNothing(),
                                     RecordingCallback(run_loop));
    run_loop.Run();
    base::ThreadPoolInstance::Get()->FlushForTesting();
  }

  // Late `CancelMode::kDeletePartialDownload` overrides success to
  // `kCachePurged`.
  {
    base::ScopedTempDir cache_dir;
    ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
    const base::FilePath part = PartialFilePath(cache_dir, "app_id", hash);
    ASSERT_TRUE(base::CreateDirectory(part.DirName()));
    ASSERT_TRUE(base::WriteFile(part, payload));
    CancelCallback cancel;
    auto downloader = base::MakeRefCounted<UrlFetcherDownloader>(
        /*successor=*/nullptr,
        base::MakeRefCounted<FakeResumableNetworkFetcherFactory>(
            NetworkFetcher::ResumableDownloadResult{
                .net_error = net::OK,
                .content_size = static_cast<int64_t>(payload.size())},
            /*response_code=*/200, base::BindLambdaForTesting([&cancel] {
              std::move(cancel).Run(CancelMode::kDeletePartialDownload);
            })),
        "app_id", "UrlFetcherDownloaderTest", cache_dir.GetPath());
    base::RunLoop run_loop;
    cancel = downloader->StartDownloadFromUrl(
        GURL(kUrl), hash, base::DoNothing(), RecordingCallback(run_loop));
    run_loop.Run();
    base::ThreadPoolInstance::Get()->FlushForTesting();
  }

  // HTTP 503 preserves partial cache and emits no `ResumeOutcome`.
  {
    base::ScopedTempDir cache_dir;
    ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
    const base::FilePath part = PartialFilePath(cache_dir, "app_id", hash);
    ASSERT_TRUE(base::CreateDirectory(part.DirName()));
    ASSERT_TRUE(base::WriteFile(part, "prefix"));
    AddHttpResponse(test_url_loader_factory_,
                    "HTTP/1.1 503 Service Unavailable\r\n", "");
    base::RunLoop run_loop;
    MakeDownloader("app_id", cache_dir.GetPath())
        ->StartDownloadFromUrl(GURL(kUrl), hash, base::DoNothing(),
                               RecordingCallback(run_loop));
    run_loop.Run();
    base::ThreadPoolInstance::Get()->FlushForTesting();
  }

  // Mid-stream network errors and `CancelMode::kKeepPartialDownload` preserve
  // the prefix and emit no `ResumeOutcome` or `ResumedBytes`.
  for (int response_code : {200, 206, 416}) {
    base::ScopedTempDir cache_dir;
    ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
    const base::FilePath part = PartialFilePath(cache_dir, "app_id", hash);
    ASSERT_TRUE(base::CreateDirectory(part.DirName()));
    ASSERT_TRUE(base::WriteFile(part, "prefix"));
    auto downloader = base::MakeRefCounted<UrlFetcherDownloader>(
        /*successor=*/nullptr,
        base::MakeRefCounted<FakeResumableNetworkFetcherFactory>(
            NetworkFetcher::ResumableDownloadResult{
                .net_error = net::ERR_CONNECTION_RESET},
            response_code),
        "app_id", "UrlFetcherDownloaderTest", cache_dir.GetPath());
    base::RunLoop run_loop;
    downloader->StartDownloadFromUrl(GURL(kUrl), hash, base::DoNothing(),
                                     RecordingCallback(run_loop));
    run_loop.Run();
    base::ThreadPoolInstance::Get()->FlushForTesting();
  }
  for (int response_code : {206, 416}) {
    base::ScopedTempDir cache_dir;
    ASSERT_TRUE(cache_dir.CreateUniqueTempDir());
    const base::FilePath part = PartialFilePath(cache_dir, "app_id", hash);
    ASSERT_TRUE(base::CreateDirectory(part.DirName()));
    ASSERT_TRUE(base::WriteFile(
        part, response_code == 416 ? std::string_view(payload) : "prefix"));
    CancelCallback cancel;
    auto downloader = base::MakeRefCounted<UrlFetcherDownloader>(
        /*successor=*/nullptr,
        base::MakeRefCounted<FakeResumableNetworkFetcherFactory>(
            NetworkFetcher::ResumableDownloadResult{
                .net_error = response_code == 416 ? net::OK : net::ERR_ABORTED,
                .content_size = response_code == 416
                                    ? static_cast<int64_t>(payload.size())
                                    : -1},
            response_code, base::NullCallback(),
            base::BindLambdaForTesting([&cancel] {
              std::move(cancel).Run(CancelMode::kKeepPartialDownload);
            })),
        "app_id", "UrlFetcherDownloaderTest", cache_dir.GetPath());
    base::RunLoop run_loop;
    cancel = downloader->StartDownloadFromUrl(
        GURL(kUrl), hash, base::DoNothing(), RecordingCallback(run_loop));
    run_loop.Run();
    base::ThreadPoolInstance::Get()->FlushForTesting();
    EXPECT_EQ(std::to_underlying(CrxDownloaderError::CANCELLED), result_.error);
  }

  // Downloads without a cache root emit no `ResumeOutcome`.
  {
    test_url_loader_factory_.ClearResponses();
    AddHttpResponse(
        test_url_loader_factory_,
        base::StrCat({"HTTP/1.1 200 OK\r\nContent-Length: ",
                      base::NumberToString(payload.size()), "\r\n"}),
        payload);
    scoped_refptr<UrlFetcherDownloader> downloader =
        MakeDownloader("app_id", std::nullopt);
    base::RunLoop run_loop;
    downloader->StartDownloadFromUrl(GURL(kUrl), hash, base::DoNothing(),
                                     RecordingCallback(run_loop));
    run_loop.Run();
    EXPECT_EQ(0, result_.error);
    ASSERT_TRUE(RetryFileOperation(&base::DeletePathRecursively,
                                   download_dir(*downloader)));
  }

  histograms.ExpectUniqueSample(
      "UpdateClient.UrlFetcherDownloader.ResumeOutcome",
      metrics::UrlFetcherResumeOutcome::kCachePurged, 2);
  histograms.ExpectTotalCount("UpdateClient.UrlFetcherDownloader.ResumedBytes",
                              0);
}

}  // namespace update_client
