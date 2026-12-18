// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/delivery_optimization_downloader_win.h"

#include <objbase.h>

#include <windows.h>

#include <deliveryoptimization.h>
#include <deliveryoptimizationerrors.h>
#include <stddef.h>
#include <stdint.h>
#include <winerror.h>
#include <wrl/client.h>

#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/files/file.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_logging_settings.h"
#include "base/test/scoped_run_loop_timeout.h"
#include "base/test/task_environment.h"
#include "base/test/test_timeouts.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/unguessable_token.h"
#include "base/win/scoped_com_initializer.h"
#include "base/win/scoped_handle.h"
#include "base/win/windows_version.h"
#include "components/update_client/cancellation.h"
#include "components/update_client/crx_downloader.h"
#include "components/update_client/update_client_errors.h"
#include "components/update_client/utils.h"
#include "crypto/hash.h"
#include "net/http/http_byte_range.h"
#include "net/http/http_status_code.h"
#include "net/http/http_util.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "url/gurl.h"

namespace update_client {
namespace {
constexpr base::FilePath::CharType kTestDirPrefix[] = FILE_PATH_LITERAL(
    "DeliveryOptimizationDownloaderWinTest_chrome_DO_(test)_");
constexpr base::FilePath::CharType kTestDirMatcher[] = FILE_PATH_LITERAL(
    "DeliveryOptimizationDownloaderWinTest_chrome_DO_(test)_*");
constexpr wchar_t kTestDownloadFilename[] = L"test_file.txt";
constexpr char kTestDownloadContent[] = "Hello, World!";

// Matches `FinalDownloadState` values in
// `delivery_optimization_downloader_win.cc`.
constexpr int kFinalDownloadStateFinalized = 4;
constexpr int kFinalDownloadStatePaused = 6;

// Records each url it is asked to download and fails the download. Used as a
// successor in integration tests to observe whether an error causes the url
// to be retried downstream.
class RecordingDownloader : public CrxDownloader {
 public:
  RecordingDownloader() = default;
  RecordingDownloader(const RecordingDownloader&) = delete;
  RecordingDownloader& operator=(const RecordingDownloader&) = delete;

  const std::vector<GURL>& urls() const { return urls_; }

 private:
  // CrxDownloader:
  ~RecordingDownloader() override = default;
  CancelCallback DoStartDownload(const GURL& url) override {
    urls_.push_back(url);
    OnDownloadComplete(
        /*is_handled=*/false,
        {.error = std::to_underlying(CrxDownloaderError::GENERIC_ERROR)},
        {.url = url,
         .downloader = DownloadMetrics::kNone,
         .error = std::to_underlying(CrxDownloaderError::GENERIC_ERROR)});
    return base::DoNothing();
  }

  std::vector<GURL> urls_;
};

// Serializes the DO integration tests across processes with a per-session
// named mutex. All processes of the user share the DO queue, so parallel test
// processes would otherwise see each other's downloads, for example in
// `CleanupUnusableDownloads()`. Call `Acquire()` before the test; the
// destructor releases the mutex.
class ScopedDoTestLock {
 public:
  ScopedDoTestLock() = default;
  ScopedDoTestLock(const ScopedDoTestLock&) = delete;
  ScopedDoTestLock& operator=(const ScopedDoTestLock&) = delete;
  ~ScopedDoTestLock() { Release(); }

  bool Acquire(base::TimeDelta timeout) {
    static constexpr wchar_t kTestMutexName[] =
        L"Local\\ChromeDeliveryOptimizationDownloaderIntegrationTest";
    mutex_.Set(::CreateMutexW(/*lpMutexAttributes=*/nullptr,
                              /*bInitialOwner=*/FALSE, kTestMutexName));
    if (!mutex_.is_valid()) {
      return false;
    }
    const DWORD wait_ms = base::saturated_cast<DWORD>(timeout.InMilliseconds());
    const DWORD result = ::WaitForSingleObject(mutex_.get(), wait_ms);
    acquired_ = (result == WAIT_OBJECT_0 || result == WAIT_ABANDONED);
    return acquired_;
  }

  void Release() {
    if (acquired_ && mutex_.is_valid()) {
      ::ReleaseMutex(mutex_.get());
      acquired_ = false;
    }
    mutex_.Close();
  }

 private:
  base::win::ScopedHandle mutex_;
  bool acquired_ = false;
};

// Returns success if `metrics.error` or `metrics.extra_code1` encodes
// `expected_status`. Unlike the downloader, it doesn't fall back to
// `DODownloadProperty_HttpStatusCode`, so it fails if DO reports a `DO_E_*`
// code without an `HTTP_E_STATUS_*` code.
testing::AssertionResult HasHttpStatus(
    const CrxDownloader::DownloadMetrics& metrics,
    int expected_status,
    const std::vector<std::string>& requests) {
  if (DeliveryOptimizationDownloader::GetHttpStatusFromHresult(metrics.error) ==
          expected_status ||
      DeliveryOptimizationDownloader::GetHttpStatusFromHresult(
          metrics.extra_code1) == expected_status) {
    return testing::AssertionSuccess();
  }
  return testing::AssertionFailure()
         << absl::StrFormat(
                "expected HTTP %d, got error: 0x%x, extra_code1: 0x%x, "
                "requests: ",
                expected_status, metrics.error, metrics.extra_code1)
         << base::JoinString(requests, ", ");
}
}  // namespace

class DeliveryOptimizationDownloaderWinTest : public testing::Test {
 protected:
  // Overrides from testing::Test
  void TearDown() override;

  base::test::TaskEnvironment task_environment_;
  scoped_refptr<DeliveryOptimizationDownloader> downloader_ =
      base::MakeRefCounted<DeliveryOptimizationDownloader>(
          nullptr,
          "DeliveryOptimizationDownloaderWinTest");
};

void DeliveryOptimizationDownloaderWinTest::TearDown() {
  base::FilePath dir;
  ASSERT_TRUE(base::GetSecureTempDirectory(&dir));
  CleanupDirectoriesOlderThan(dir, kTestDirMatcher, base::Seconds(0));
}

TEST_F(DeliveryOptimizationDownloaderWinTest, CleansStaleDownloads) {
  base::FilePath download_dir_path;
  ASSERT_TRUE(base::CreateNewTempDirectory(kTestDirPrefix, &download_dir_path));
  ASSERT_TRUE(base::WriteFile(download_dir_path.Append(kTestDownloadFilename),
                              kTestDownloadContent));

  // Manipulate the creation time of the directory.
  FILETIME creation_filetime =
      (base::Time::NowFromSystemTime() - base::Days(5)).ToFileTime();
  base::File download_dir(download_dir_path,
                          base::File::FLAG_OPEN |
                              base::File::FLAG_WIN_BACKUP_SEMANTICS |
                              base::File::FLAG_WRITE_ATTRIBUTES);
  ASSERT_TRUE(download_dir.IsValid());
  ASSERT_TRUE(::SetFileTime(download_dir.GetPlatformFile(), &creation_filetime,
                            nullptr, nullptr));
  download_dir.Close();
  downloader_->CleanupStaleDownloads();
  EXPECT_FALSE(base::DirectoryExists(download_dir_path));
}

TEST_F(DeliveryOptimizationDownloaderWinTest, RetainsRecentDownloads) {
  base::FilePath download_dir_path;
  ASSERT_TRUE(base::CreateNewTempDirectory(kTestDirPrefix, &download_dir_path));
  ASSERT_TRUE(base::WriteFile(download_dir_path.Append(kTestDownloadFilename),
                              kTestDownloadContent));
  downloader_->CleanupStaleDownloads();
  EXPECT_TRUE(base::DirectoryExists(download_dir_path));
}

TEST(DeliveryOptimizationDownloaderHelpersTest, GetHttpStatusFromHresult) {
  using Downloader = DeliveryOptimizationDownloader;
  EXPECT_EQ(Downloader::GetHttpStatusFromHresult(S_OK), 0);
  EXPECT_EQ(Downloader::GetHttpStatusFromHresult(E_FAIL), 0);
  EXPECT_EQ(Downloader::GetHttpStatusFromHresult(HTTP_E_STATUS_NOT_FOUND), 404);
  EXPECT_EQ(Downloader::GetHttpStatusFromHresult(HTTP_E_STATUS_SERVER_ERROR),
            500);
  EXPECT_EQ(Downloader::GetHttpStatusFromHresult(HTTP_E_STATUS_VERSION_NOT_SUP),
            505);

  // Any 5xx code is decoded, not only the standard ones, so that it can be
  // classified as a server error.
  EXPECT_EQ(Downloader::GetHttpStatusFromHresult(
                MAKE_HRESULT(SEVERITY_ERROR, FACILITY_HTTP, 511)),
            511);
  EXPECT_EQ(Downloader::GetHttpStatusFromHresult(
                MAKE_HRESULT(SEVERITY_ERROR, FACILITY_HTTP, 599)),
            599);
  EXPECT_EQ(Downloader::GetHttpStatusFromHresult(
                MAKE_HRESULT(SEVERITY_ERROR, FACILITY_HTTP, 600)),
            0);
  EXPECT_EQ(Downloader::GetHttpStatusFromHresult(
                MAKE_HRESULT(SEVERITY_ERROR, FACILITY_HTTP, 99)),
            0);

  // Other facilities with a plausible low word are not HTTP statuses.
  EXPECT_EQ(Downloader::GetHttpStatusFromHresult(
                MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF, 404)),
            0);
}

TEST(DeliveryOptimizationDownloaderHelpersTest, GetDownloadError) {
  using Downloader = DeliveryOptimizationDownloader;
  DO_DOWNLOAD_STATUS status = {};
  EXPECT_EQ(Downloader::GetDownloadError(status), S_OK);

  status.ExtendedError = HTTP_E_STATUS_SERVER_ERROR;
  EXPECT_EQ(Downloader::GetDownloadError(status), HTTP_E_STATUS_SERVER_ERROR);

  // |Error| takes precedence over |ExtendedError|.
  status.Error = E_ABORT;
  EXPECT_EQ(Downloader::GetDownloadError(status), E_ABORT);

  // Success codes are not errors.
  status.Error = S_FALSE;
  status.ExtendedError = S_FALSE;
  EXPECT_EQ(Downloader::GetDownloadError(status), S_OK);
}

TEST(DeliveryOptimizationDownloaderHelpersTest, GetDownloadByteCount) {
  using Downloader = DeliveryOptimizationDownloader;
  int64_t downloaded_bytes = 0;
  int64_t total_bytes = 0;

  // A total of zero means the size is not known yet.
  DO_DOWNLOAD_STATUS status = {};
  Downloader::GetDownloadByteCount(status, &downloaded_bytes, &total_bytes);
  EXPECT_EQ(downloaded_bytes, 0);
  EXPECT_EQ(total_bytes, -1);

  status.BytesTransferred = 10;
  status.BytesTotal = 100;
  Downloader::GetDownloadByteCount(status, &downloaded_bytes, &total_bytes);
  EXPECT_EQ(downloaded_bytes, 10);
  EXPECT_EQ(total_bytes, 100);

  // Values which do not fit in an int64_t are reported as unknown.
  status.BytesTransferred = std::numeric_limits<uint64_t>::max();
  status.BytesTotal = std::numeric_limits<uint64_t>::max();
  Downloader::GetDownloadByteCount(status, &downloaded_bytes, &total_bytes);
  EXPECT_EQ(downloaded_bytes, -1);
  EXPECT_EQ(total_bytes, -1);
}

TEST(DeliveryOptimizationDownloaderHelpersTest, IsHttpRelatedError) {
  using Downloader = DeliveryOptimizationDownloader;
  EXPECT_TRUE(Downloader::IsHttpRelatedError(HTTP_E_STATUS_UNEXPECTED));
  EXPECT_TRUE(
      Downloader::IsHttpRelatedError(HTTP_E_STATUS_UNEXPECTED_CLIENT_ERROR));
  EXPECT_TRUE(
      Downloader::IsHttpRelatedError(HTTP_E_STATUS_UNEXPECTED_SERVER_ERROR));
  EXPECT_TRUE(Downloader::IsHttpRelatedError(HTTP_E_STATUS_FORBIDDEN));
  EXPECT_TRUE(Downloader::IsHttpRelatedError(
      MAKE_HRESULT(SEVERITY_ERROR, FACILITY_HTTP, 429)));
  EXPECT_TRUE(Downloader::IsHttpRelatedError(WININET_E_HEADER_NOT_FOUND));
  EXPECT_TRUE(Downloader::IsHttpRelatedError(DO_E_HTTP_BLOCKSIZE_MISMATCH));
  EXPECT_TRUE(Downloader::IsHttpRelatedError(DO_E_INSUFFICIENT_RANGE_SUPPORT));
  EXPECT_TRUE(Downloader::IsHttpRelatedError(DO_E_FILE_SIZE_UNKNOWN_HTTP_200));
  EXPECT_TRUE(Downloader::IsHttpRelatedError(DO_E_FILE_SIZE_UNKNOWN_HTTP_206));
  EXPECT_TRUE(Downloader::IsHttpRelatedError(DO_E_FILE_SIZE_UNKNOWN_HTTP_2XX));
  EXPECT_TRUE(Downloader::IsHttpRelatedError(DO_E_UNEXPECTED_HTTP_STATUS_2XX));

  EXPECT_FALSE(Downloader::IsHttpRelatedError(S_OK));
  EXPECT_FALSE(Downloader::IsHttpRelatedError(
      MAKE_HRESULT(SEVERITY_SUCCESS, FACILITY_HTTP, 200)));
  EXPECT_FALSE(Downloader::IsHttpRelatedError(DO_E_BLOCKED_BY_NO_NETWORK));
  EXPECT_FALSE(Downloader::IsHttpRelatedError(DO_E_HTTP_CERT_VALIDATION));
  EXPECT_FALSE(Downloader::IsHttpRelatedError(E_FAIL));
  EXPECT_FALSE(
      Downloader::IsHttpRelatedError(HRESULT_FROM_WIN32(ERROR_TIMEOUT)));
}

TEST(DeliveryOptimizationDownloaderHelpersTest, IsNonRetryablePausedError) {
  using Downloader = DeliveryOptimizationDownloader;
  // 4xx (except 408) and 5xx HTTP statuses are non-retryable.
  EXPECT_TRUE(Downloader::IsNonRetryablePausedError(HTTP_E_STATUS_FORBIDDEN,
                                                    S_OK, 403));
  EXPECT_TRUE(Downloader::IsNonRetryablePausedError(
      HTTP_E_STATUS_RANGE_NOT_SATISFIABLE, S_OK, 416));
  EXPECT_TRUE(Downloader::IsNonRetryablePausedError(
      MAKE_HRESULT(SEVERITY_ERROR, FACILITY_HTTP, 429), S_OK, 429));
  EXPECT_TRUE(Downloader::IsNonRetryablePausedError(HTTP_E_STATUS_SERVER_ERROR,
                                                    S_OK, 500));

  // Server responses DO cannot size or transfer are non-retryable whether
  // reported in `Error` or `ExtendedError`.
  EXPECT_TRUE(Downloader::IsNonRetryablePausedError(WININET_E_HEADER_NOT_FOUND,
                                                    S_OK, 200));
  EXPECT_TRUE(Downloader::IsNonRetryablePausedError(
      S_OK, WININET_E_HEADER_NOT_FOUND, 0));
  EXPECT_TRUE(Downloader::IsNonRetryablePausedError(
      DO_E_FILE_SIZE_UNKNOWN_HTTP_200, S_OK, 200));
  EXPECT_TRUE(Downloader::IsNonRetryablePausedError(
      DO_E_FILE_SIZE_UNKNOWN_HTTP_206, S_OK, 206));
  EXPECT_TRUE(Downloader::IsNonRetryablePausedError(
      DO_E_FILE_SIZE_UNKNOWN_HTTP_2XX, S_OK, 200));
  EXPECT_TRUE(Downloader::IsNonRetryablePausedError(
      DO_E_UNEXPECTED_HTTP_STATUS_2XX, S_OK, 200));
  EXPECT_TRUE(Downloader::IsNonRetryablePausedError(
      S_OK, DO_E_INSUFFICIENT_RANGE_SUPPORT, 200));

  // The generic `HTTP_E_STATUS_UNEXPECTED*` codes fail fast unless
  // `http_status` is 408, including when `http_status` is 0, as for a 429
  // that DO doesn't report in `DODownloadProperty_HttpStatusCode`. The two
  // non-server catch-all codes fail fast only before any bytes have arrived.
  EXPECT_TRUE(Downloader::IsNonRetryablePausedError(
      HTTP_E_STATUS_UNEXPECTED_SERVER_ERROR, S_OK, 0));
  EXPECT_TRUE(Downloader::IsNonRetryablePausedError(
      S_OK, HTTP_E_STATUS_UNEXPECTED_SERVER_ERROR, 0));
  EXPECT_TRUE(Downloader::IsNonRetryablePausedError(
      HTTP_E_STATUS_UNEXPECTED_CLIENT_ERROR, S_OK, 0));
  EXPECT_TRUE(
      Downloader::IsNonRetryablePausedError(HTTP_E_STATUS_UNEXPECTED, S_OK, 0));
  EXPECT_TRUE(
      Downloader::IsNonRetryablePausedError(S_OK, HTTP_E_STATUS_UNEXPECTED, 0));
  EXPECT_TRUE(Downloader::IsNonRetryablePausedError(HTTP_E_STATUS_UNEXPECTED,
                                                    S_OK, 429));

  // Once bytes have arrived, the two non-server catch-all codes stay retryable
  // so a transient error mid-download keeps partial progress; explicit HTTP
  // statuses and server errors still fail fast.
  EXPECT_FALSE(Downloader::IsNonRetryablePausedError(
      HTTP_E_STATUS_UNEXPECTED, S_OK, 0, /*bytes_transferred=*/1024));
  EXPECT_FALSE(Downloader::IsNonRetryablePausedError(
      S_OK, HTTP_E_STATUS_UNEXPECTED, 0, /*bytes_transferred=*/1024));
  EXPECT_FALSE(Downloader::IsNonRetryablePausedError(
      HTTP_E_STATUS_UNEXPECTED_CLIENT_ERROR, S_OK, 0,
      /*bytes_transferred=*/1024));
  EXPECT_TRUE(Downloader::IsNonRetryablePausedError(
      HTTP_E_STATUS_UNEXPECTED_SERVER_ERROR, S_OK, 0,
      /*bytes_transferred=*/1024));
  EXPECT_TRUE(Downloader::IsNonRetryablePausedError(
      HTTP_E_STATUS_UNEXPECTED, S_OK, 429, /*bytes_transferred=*/1024));
  EXPECT_TRUE(Downloader::IsNonRetryablePausedError(
      HTTP_E_STATUS_FORBIDDEN, S_OK, 403, /*bytes_transferred=*/1024));

  // 408, transient/generic errors, and non-failure statuses remain retryable.
  EXPECT_FALSE(Downloader::IsNonRetryablePausedError(
      HTTP_E_STATUS_REQUEST_TIMEOUT, S_OK, 408));
  EXPECT_FALSE(Downloader::IsNonRetryablePausedError(
      S_OK, HTTP_E_STATUS_REQUEST_TIMEOUT, 408));
  EXPECT_FALSE(Downloader::IsNonRetryablePausedError(
      HTTP_E_STATUS_UNEXPECTED_SERVER_ERROR, S_OK, 408));
  EXPECT_FALSE(Downloader::IsNonRetryablePausedError(HTTP_E_STATUS_UNEXPECTED,
                                                     S_OK, 408));
  EXPECT_FALSE(Downloader::IsNonRetryablePausedError(DO_E_BLOCKED_BY_NO_NETWORK,
                                                     S_OK, 0));
  // `DO_E_HTTP_BLOCKSIZE_MISMATCH` is left retryable for now.
  EXPECT_FALSE(Downloader::IsNonRetryablePausedError(
      DO_E_HTTP_BLOCKSIZE_MISMATCH, S_OK, 0));
  EXPECT_FALSE(Downloader::IsNonRetryablePausedError(E_FAIL, S_OK, 0));
  EXPECT_FALSE(Downloader::IsNonRetryablePausedError(E_ABORT, S_OK, 0));
  EXPECT_FALSE(Downloader::IsNonRetryablePausedError(
      HRESULT_FROM_WIN32(ERROR_TIMEOUT), S_OK, 0));
  EXPECT_FALSE(Downloader::IsNonRetryablePausedError(S_OK, S_OK, 200));
  EXPECT_FALSE(Downloader::IsNonRetryablePausedError(S_OK, S_OK, 403));
}

TEST(DeliveryOptimizationDownloaderHelpersTest, IsDownloadHandled) {
  using Downloader = DeliveryOptimizationDownloader;
  EXPECT_TRUE(Downloader::IsDownloadHandled(S_OK, S_OK, 0));
  EXPECT_TRUE(
      Downloader::IsDownloadHandled(HTTP_E_STATUS_SERVER_ERROR, S_OK, 500));
  EXPECT_TRUE(
      Downloader::IsDownloadHandled(HTTP_E_STATUS_SERVICE_UNAVAIL, S_OK, 503));
  EXPECT_TRUE(Downloader::IsDownloadHandled(
      MAKE_HRESULT(SEVERITY_ERROR, FACILITY_HTTP, 429), S_OK, 429));
  EXPECT_TRUE(
      Downloader::IsDownloadHandled(HTTP_E_STATUS_UNEXPECTED, S_OK, 429));
  EXPECT_TRUE(
      Downloader::IsDownloadHandled(WININET_E_HEADER_NOT_FOUND, S_OK, 503));
  EXPECT_TRUE(Downloader::IsDownloadHandled(
      HTTP_E_STATUS_UNEXPECTED_SERVER_ERROR, S_OK, 0));
  EXPECT_TRUE(Downloader::IsDownloadHandled(
      E_FAIL, HTTP_E_STATUS_UNEXPECTED_SERVER_ERROR, 0));

  EXPECT_FALSE(
      Downloader::IsDownloadHandled(HTTP_E_STATUS_FORBIDDEN, S_OK, 403));
  EXPECT_FALSE(Downloader::IsDownloadHandled(
      HTTP_E_STATUS_RANGE_NOT_SATISFIABLE, S_OK, 416));
  EXPECT_FALSE(
      Downloader::IsDownloadHandled(HTTP_E_STATUS_REQUEST_TIMEOUT, S_OK, 408));
  EXPECT_FALSE(
      Downloader::IsDownloadHandled(HTTP_E_STATUS_UNEXPECTED, S_OK, 0));
  EXPECT_FALSE(Downloader::IsDownloadHandled(
      HTTP_E_STATUS_UNEXPECTED_CLIENT_ERROR, S_OK, 0));
  EXPECT_FALSE(
      Downloader::IsDownloadHandled(WININET_E_HEADER_NOT_FOUND, S_OK, 200));
  EXPECT_FALSE(Downloader::IsDownloadHandled(E_FAIL, S_OK, 0));

  static constexpr HRESULT kDoSizeMismatch = MAKE_HRESULT(
      SEVERITY_ERROR, FACILITY_ITF, CrxDownloaderError::DO_SIZE_MISMATCH);
  EXPECT_FALSE(Downloader::IsDownloadHandled(kDoSizeMismatch, S_OK, 0));
  EXPECT_FALSE(Downloader::IsDownloadHandled(
      kDoSizeMismatch, HTTP_E_STATUS_UNEXPECTED_SERVER_ERROR, 0));
  EXPECT_FALSE(Downloader::IsDownloadHandled(kDoSizeMismatch, S_OK, 500));
  EXPECT_FALSE(Downloader::IsDownloadHandled(kDoSizeMismatch, S_OK, 429));

  static constexpr HRESULT kDoZeroByteTimeout = MAKE_HRESULT(
      SEVERITY_ERROR, FACILITY_ITF, CrxDownloaderError::DO_ZERO_BYTE_TIMEOUT);
  EXPECT_FALSE(Downloader::IsDownloadHandled(kDoZeroByteTimeout, S_OK, 0));
  EXPECT_TRUE(Downloader::IsDownloadHandled(
      kDoZeroByteTimeout, HTTP_E_STATUS_UNEXPECTED_SERVER_ERROR, 0));
  EXPECT_TRUE(Downloader::IsDownloadHandled(kDoZeroByteTimeout, S_OK, 500));
  EXPECT_TRUE(Downloader::IsDownloadHandled(kDoZeroByteTimeout, S_OK, 429));
}

TEST(DeliveryOptimizationDownloaderHelpersTest, IsUnexpectedTotalSize) {
  using Downloader = DeliveryOptimizationDownloader;
  EXPECT_FALSE(Downloader::IsUnexpectedTotalSize(-1, -1));
  EXPECT_FALSE(Downloader::IsUnexpectedTotalSize(500, -1));
  EXPECT_FALSE(Downloader::IsUnexpectedTotalSize(500, 0));
  EXPECT_FALSE(Downloader::IsUnexpectedTotalSize(-1, 500));
  EXPECT_FALSE(Downloader::IsUnexpectedTotalSize(0, 500));
  EXPECT_FALSE(Downloader::IsUnexpectedTotalSize(500, 500));

  EXPECT_TRUE(Downloader::IsUnexpectedTotalSize(474255, 566538));
  EXPECT_TRUE(Downloader::IsUnexpectedTotalSize(566538, 474255));
}

TEST(DeliveryOptimizationDownloaderHelpersTest, IsZeroByteTransferringStuck) {
  using Downloader = DeliveryOptimizationDownloader;
  const base::TimeTicks start = base::TimeTicks() + base::Seconds(100);
  EXPECT_FALSE(
      Downloader::IsZeroByteTransferringStuck(base::TimeTicks(), start));
  EXPECT_FALSE(Downloader::IsZeroByteTransferringStuck(start, start));
  EXPECT_FALSE(Downloader::IsZeroByteTransferringStuck(
      start, start + base::Seconds(60)));
  EXPECT_TRUE(Downloader::IsZeroByteTransferringStuck(
      start, start + base::Seconds(61)));
}

// Integration tests which drive a real Delivery Optimization download against
// a local HTTP server, through the public CrxDownloader interface. The tests
// are skipped on hosts where the DO service is not available, since the DO
// COM class is not registered on every Windows build and may be inaccessible
// in some test environments.
class DeliveryOptimizationDownloaderIntegrationTest : public testing::Test {
 protected:
  // The canned responses the server can give instead of serving a file. See
  // `ServeCanned()` and `HandleCannedRequest()`.
  enum class CannedResponse {
    kTooManyRequests,       // 429 for every request.
    kInternalServerError,   // 500 for every request.
    kGzipOnAcceptEncoding,  // Content-Encoding: gzip when gzip is accepted.
  };

  void SetUp() override {
    // Surface the downloader's VLOGs in the test output. Level 1 identifies
    // the DO call that failed when a download does not go through; level 2
    // adds the status of the download at every poll.
    vmodule_switches_.InitWithSwitches(
        "delivery_optimization_downloader_win=2");
    ASSERT_TRUE(do_test_lock_.Acquire(TestTimeouts::action_timeout()));
    // The mutex guarantees no other integration test is running, so any
    // leftover directory from a previously killed run can be removed here.
    // That makes its queued DO download unusable so
    // `CleanupUnusableDownloads()` aborts it instead of letting it count
    // toward `kMaxQueuedDownloads`.
    CleanupDownloadDirectories(base::StrCat(
        {base::UTF8ToWide(kProdIdPrefix), FILE_PATH_LITERAL("*_chrome_DO_*")}));

    // Probe DO availability the same way the downloader does, on the COM MTA.
    // Keep the `ScopedCOMInitializer` local so the main thread does not stay in
    // the MTA during the test (`TaskEnvironment` initializes the MTA on
    // ThreadPool workers).
    {
      base::win::ScopedCOMInitializer com_initializer(
          base::win::ScopedCOMInitializer::kMTA);
      ASSERT_TRUE(com_initializer.Succeeded());
      Microsoft::WRL::ComPtr<IDOManager> do_manager;
      const HRESULT hr =
          ::CoCreateInstance(__uuidof(DeliveryOptimization), nullptr,
                             CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&do_manager));
      if (FAILED(hr)) {
        GTEST_SKIP() << "Delivery Optimization is not available on this host: "
                     << absl::StreamFormat("%#x", hr);
      }
    }

    // Serve files from a directory rather than from a canned handler: DO is a
    // range-based downloader which may probe the size with a HEAD request and
    // fetch the file in byte ranges, and the file handler of the test server
    // supports HEAD, Range and Accept-Ranges.
    ASSERT_TRUE(served_dir_.CreateUniqueTempDir());
    test_server_.ServeFilesFromDirectory(served_dir_.GetPath());
    // `base::Unretained(this)` is safe because `test_server_handle_` stops
    // the server's IO thread before
    // `DeliveryOptimizationDownloaderIntegrationTest` destroys the state these
    // callbacks access.
    test_server_.RegisterRequestHandler(base::BindRepeating(
        &DeliveryOptimizationDownloaderIntegrationTest::HandleCannedRequest,
        base::Unretained(this)));
    test_server_.RegisterRequestMonitor(base::BindRepeating(
        &DeliveryOptimizationDownloaderIntegrationTest::MonitorRequest,
        base::Unretained(this)));
    ASSERT_TRUE((test_server_handle_ = test_server_.StartAndReturnHandle()));
  }

  void TearDown() override {
    // Nothing may run the completion callback after this point, and no
    // request may reach |MonitorRequest| once the server is shut down.
    weak_factory_.InvalidateWeakPtrs();
    downloader_ = nullptr;
    test_server_handle_ = net::test_server::EmbeddedTestServerHandle();
    CleanupDownloadDirectories(DownloadDirMatcher());
  }

  // Writes `content` to a file served by the test server and returns its url.
  // The path is unique per test run so that downloads from previous runs
  // still queued in DO are not picked up, and so that DO can't have the
  // content cached.
  GURL Serve(const std::string& content) {
    const testing::TestInfo* const test_info =
        testing::UnitTest::GetInstance()->current_test_info();
    const std::string path =
        base::StrCat({"/", test_info->test_suite_name(), "/", test_info->name(),
                      "/", base::UnguessableToken::Create().ToString(), "/",
                      kTestDownloadFilenameAscii});
    const base::FilePath file =
        served_dir_.GetPath().AppendASCII(path.substr(1));
    CHECK(base::CreateDirectory(file.DirName()));
    CHECK(base::WriteFile(file, content));
    {
      base::AutoLock lock(requests_lock_);
      served_path_ = path;
      canned_response_.reset();
      requests_.clear();
    }
    return test_server_.GetURL(path);
  }

  // Returns a unique url for which the server handles requests according to
  // `response` instead of serving a file.
  GURL ServeCanned(CannedResponse response) {
    static constexpr char kCannedPathPrefix[] = "canned/";
    const testing::TestInfo* const test_info =
        testing::UnitTest::GetInstance()->current_test_info();
    const std::string path = base::StrCat(
        {"/", kCannedPathPrefix, test_info->test_suite_name(), "/",
         test_info->name(), "/", base::UnguessableToken::Create().ToString(),
         "/", kTestDownloadFilenameAscii});
    {
      base::AutoLock lock(requests_lock_);
      served_path_ = path;
      canned_response_ = response;
      requests_.clear();
    }
    return test_server_.GetURL(path);
  }

  // Runs a download of `url` to completion, or fails the test if the download
  // does not complete in a reasonable time, and returns its result.
  //
  // DO downloads from the local server typically complete within the first
  // few status polls (1 s -> 2 s -> 4 s backoff), though `DoSvc` startup or
  // host load can take
  // longer on busy CI bots, so keep the number of real-DO integration tests
  // small and use `action_max_timeout()` (30 s at base, scaled for slow
  // configurations). If it fires, the test fails, and `TearDown()` releases
  // the downloader without aborting its DO download. Removing the download
  // directory makes that download unusable, so the next downloader instance
  // aborts it. The completion callback is bound to a weak pointer so that a
  // late completion can't touch state which no longer exists.
  CrxDownloader::Result Download(
      const GURL& url,
      const std::string& hash,
      scoped_refptr<CrxDownloader> successor = nullptr,
      int64_t expected_size = -1) {
    downloader_ = base::MakeRefCounted<DeliveryOptimizationDownloader>(
        std::move(successor), prod_id_);
    result_.reset();
    // Overrides `TaskEnvironment`'s default RunLoop timeout of
    // `action_timeout()`, so that `timeout` below fires first.
    base::test::ScopedRunLoopTimeout run_loop_timeout(
        FROM_HERE, TestTimeouts::action_max_timeout() + base::Seconds(5));
    base::RunLoop run_loop;
    quit_closure_ = run_loop.QuitClosure();
    downloader_->StartDownloadFromUrl(
        url, hash, base::DoNothing(),
        base::BindOnce(
            &DeliveryOptimizationDownloaderIntegrationTest::OnDownloadComplete,
            weak_factory_.GetWeakPtr()),
        expected_size);
    base::OneShotTimer timeout;
    timeout.Start(FROM_HERE, TestTimeouts::action_max_timeout(),
                  base::BindLambdaForTesting([&] {
                    ADD_FAILURE() << "Download did not complete in time.";
                    result_.emplace().error =
                        std::to_underlying(CrxDownloaderError::GENERIC_ERROR);
                    run_loop.Quit();
                  }));
    run_loop.Run();
    weak_factory_.InvalidateWeakPtrs();
    if (!result_) {
      return {.error = std::to_underlying(CrxDownloaderError::GENERIC_ERROR)};
    }
    return *result_;
  }

  std::vector<CrxDownloader::DownloadMetrics> download_metrics() const {
    return downloader_->download_metrics();
  }

  // The requests the server has seen for the served file, as "METHOD [Range]"
  // strings, in order.
  std::vector<std::string> requests() const {
    base::AutoLock lock(requests_lock_);
    return requests_;
  }

  // Returns the number of download directories of this test instance which
  // currently exist, which should be zero after a failed download.
  size_t CountDownloadDirectories() const {
    base::FilePath dir;
    CHECK(base::GetSecureTempDirectory(&dir));
    size_t count = 0;
    base::FileEnumerator e(dir, false, base::FileEnumerator::DIRECTORIES,
                           DownloadDirMatcher());
    for (base::FilePath p = e.Next(); !p.empty(); p = e.Next()) {
      ++count;
    }
    return count;
  }

 private:
  static constexpr char kProdIdPrefix[] =
      "DeliveryOptimizationDownloaderIntegrationTest_";
  static constexpr char kTestDownloadFilenameAscii[] = "test_file.txt";

  base::FilePath::StringType DownloadDirMatcher() const {
    return base::StrCat(
        {base::UTF8ToWide(prod_id_), FILE_PATH_LITERAL("_chrome_DO_*")});
  }

  static void CleanupDownloadDirectories(
      const base::FilePath::StringType& matcher) {
    base::FilePath dir;
    if (base::GetSecureTempDirectory(&dir)) {
      CleanupDirectoriesOlderThan(dir, matcher, base::Seconds(0));
    }
  }

  void OnDownloadComplete(const CrxDownloader::Result& result) {
    result_ = result;
    std::move(quit_closure_).Run();
  }

  // Called on the IO thread of the test server for every request, before the
  // file handler. Returns the canned response for the url from `ServeCanned()`,
  // or nullptr to let the file handler serve the request.
  std::unique_ptr<net::test_server::HttpResponse> HandleCannedRequest(
      const net::test_server::HttpRequest& request) const {
    std::optional<CannedResponse> canned;
    {
      base::AutoLock lock(requests_lock_);
      if (request.relative_url == served_path_) {
        canned = canned_response_;
      }
    }
    if (!canned) {
      return nullptr;
    }
    switch (*canned) {
      case CannedResponse::kTooManyRequests: {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_TOO_MANY_REQUESTS);
        return response;
      }
      case CannedResponse::kInternalServerError: {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_INTERNAL_SERVER_ERROR);
        return response;
      }
      case CannedResponse::kGzipOnAcceptEncoding:
        return BuildGzipOnAcceptEncodingResponse(request);
    }
    NOTREACHED();
  }

  // Builds a response for a server that varies responses on `Accept-Encoding`:
  // returns a smaller compressed length and distinct ETag when
  // `Accept-Encoding` mentions gzip, and the full identity size/ETag otherwise.
  static std::unique_ptr<net::test_server::HttpResponse>
  BuildGzipOnAcceptEncodingResponse(
      const net::test_server::HttpRequest& request) {
    static constexpr int64_t kIdentitySize = 100'000;
    static constexpr int64_t kGzippedSize = 50'000;
    bool accepts_gzip = false;
    if (const auto accept_encoding_it = request.headers.find("Accept-Encoding");
        accept_encoding_it != request.headers.end()) {
      accepts_gzip =
          base::ToLowerASCII(accept_encoding_it->second).contains("gzip");
    }
    const int64_t total = accepts_gzip ? kGzippedSize : kIdentitySize;
    const std::string etag =
        accepts_gzip ? "\"test-gzip\"" : "\"test-identity\"";
    std::string common_headers = absl::StrFormat(
        "Vary: Accept-Encoding\r\n"
        "Accept-Ranges: bytes\r\n"
        "ETag: %s\r\n",
        etag);
    if (accepts_gzip) {
      common_headers += "Content-Encoding: gzip\r\n";
    }
    if (const auto if_match_it = request.headers.find("If-Match");
        if_match_it != request.headers.end() && if_match_it->second != "*" &&
        if_match_it->second != etag) {
      return std::make_unique<net::test_server::RawHttpResponse>(
          "", absl::StrFormat("HTTP/1.1 412 Precondition Failed\r\n"
                              "Content-Length: 0\r\n%s\r\n",
                              common_headers));
    }
    if (request.method == net::test_server::METHOD_HEAD) {
      return std::make_unique<net::test_server::RawHttpResponse>(
          "", absl::StrFormat("HTTP/1.1 200 OK\r\n"
                              "Content-Length: %lld\r\n%s\r\n",
                              total, common_headers));
    }
    const auto if_range_it = request.headers.find("If-Range");
    const bool range_matches =
        if_range_it == request.headers.end() || if_range_it->second == etag;
    if (range_matches) {
      if (const auto range_it = request.headers.find("Range");
          range_it != request.headers.end()) {
        std::vector<net::HttpByteRange> ranges;
        if (net::HttpUtil::ParseRangeHeader(range_it->second, &ranges) &&
            ranges.size() == 1 && ranges[0].ComputeBounds(total)) {
          const int64_t first = ranges[0].first_byte_position();
          const int64_t last = ranges[0].last_byte_position();
          const int64_t len = last - first + 1;
          return std::make_unique<net::test_server::RawHttpResponse>(
              "", absl::StrFormat("HTTP/1.1 206 Partial Content\r\n"
                                  "Content-Range: bytes %lld-%lld/%lld\r\n"
                                  "Content-Length: %lld\r\n%s\r\n",
                                  first, last, total, len, common_headers) +
                      std::string(base::checked_cast<size_t>(len), 'A'));
        }
      }
    }
    return std::make_unique<net::test_server::RawHttpResponse>(
        "", absl::StrFormat("HTTP/1.1 200 OK\r\n"
                            "Content-Length: %lld\r\n%s\r\n",
                            total, common_headers) +
                std::string(base::checked_cast<size_t>(total), 'A'));
  }

  // Called on the IO thread of the test server for every request.
  void MonitorRequest(const net::test_server::HttpRequest& request) {
    base::AutoLock lock(requests_lock_);
    if (request.relative_url != served_path_) {
      return;
    }
    std::string entry = request.method_string;
    const auto range = request.headers.find("Range");
    if (range != request.headers.end()) {
      base::StrAppend(&entry, {" ", range->second});
    }
    requests_.push_back(std::move(entry));
  }

  // Declared first so that it is destroyed last, as required by the class.
  logging::ScopedVmoduleSwitches vmodule_switches_;
  // Unique per test instance, so that `CountDownloadDirectories()` and the
  // cleanup in `TearDown()` only see this instance's directories.
  const std::string prod_id_ = base::StrCat(
      {kProdIdPrefix, base::UnguessableToken::Create().ToString()});
  // Declared before `task_environment_` so that they are destroyed after all
  // `base::ThreadPool` COM tasks finish: late download directories are removed,
  // then the cross-process mutex is released. `post_teardown_cleanup_` uses
  // `prod_id_`, which must be declared above it.
  ScopedDoTestLock do_test_lock_;
  base::ScopedClosureRunner post_teardown_cleanup_{
      base::BindOnce(&DeliveryOptimizationDownloaderIntegrationTest::
                         CleanupDownloadDirectories,
                     DownloadDirMatcher())};
  base::test::TaskEnvironment task_environment_;
  base::ScopedTempDir served_dir_;

  // The state below is accessed by `MonitorRequest()` and
  // `HandleCannedRequest()` on the IO thread of the test server, so it is
  // declared before the server and its handle, which stops the IO thread when
  // destroyed, and guarded by a lock.
  mutable base::Lock requests_lock_;
  std::string served_path_ GUARDED_BY(requests_lock_);
  std::optional<CannedResponse> canned_response_ GUARDED_BY(requests_lock_);
  std::vector<std::string> requests_ GUARDED_BY(requests_lock_);
  net::test_server::EmbeddedTestServer test_server_;
  net::test_server::EmbeddedTestServerHandle test_server_handle_;

  scoped_refptr<DeliveryOptimizationDownloader> downloader_;
  std::optional<CrxDownloader::Result> result_;
  base::OnceClosure quit_closure_;
  base::WeakPtrFactory<DeliveryOptimizationDownloaderIntegrationTest>
      weak_factory_{this};
};

// TODO(crbug.com/594528382): Re-enable once win10 e4 failures are fixed.
TEST_F(DeliveryOptimizationDownloaderIntegrationTest, DISABLED_DownloadsFile) {
  base::HistogramTester histograms;
  const std::string content(100'000, 'A');
  const GURL url = Serve(content);

  const CrxDownloader::Result result =
      Download(url, base::HexEncode(crypto::hash::Sha256(content)));

  EXPECT_EQ(result.error, 0)
      << "error: " << absl::StreamFormat("%#x", result.error)
      << ", requests: " << base::JoinString(requests(), ", ");
  EXPECT_EQ(result.extra_code1, 0)
      << "extra_code1: " << absl::StreamFormat("%#x", result.extra_code1);
  ASSERT_FALSE(result.response.empty());
  std::string downloaded;
  ASSERT_TRUE(base::ReadFileToString(result.response, &downloaded));
  EXPECT_EQ(downloaded, content);

  // The content came from this server and not from a DO cache: the url is
  // unique to this run. DO decides for itself whether to probe with HEAD or
  // fetch in ranges, so only the fact that the file was requested is checked.
  EXPECT_FALSE(requests().empty());

  const std::vector<CrxDownloader::DownloadMetrics> metrics =
      download_metrics();
  ASSERT_EQ(metrics.size(), 1u);
  EXPECT_EQ(metrics[0].url, url);
  EXPECT_EQ(metrics[0].downloader,
            CrxDownloader::DownloadMetrics::kDeliveryOptimization);
  EXPECT_EQ(metrics[0].error, 0);
  EXPECT_EQ(metrics[0].downloaded_bytes,
            base::checked_cast<int64_t>(content.size()));
  EXPECT_EQ(metrics[0].total_bytes,
            base::checked_cast<int64_t>(content.size()));

  histograms.ExpectUniqueSample(
      "UpdateClient.DeliveryOptimization.ManagerCreateResult", S_OK, 1);
  histograms.ExpectUniqueSample(
      "UpdateClient.DeliveryOptimization.FinalDownloadState",
      kFinalDownloadStateFinalized, 1);

  // The file is handed over to the caller, who owns it from now on.
  EXPECT_TRUE(base::DeleteFile(result.response));
}

// A download whose content does not match the expected hash is rejected, and
// the downloaded file and its directory are removed.
// TODO(crbug.com/594528382): Re-enable once win10 e4 failures are fixed.
TEST_F(DeliveryOptimizationDownloaderIntegrationTest, DISABLED_RejectsBadHash) {
  const std::string content = "Hello, World!";
  const GURL url = Serve(content);

  const CrxDownloader::Result result =
      Download(url, base::HexEncode(crypto::hash::Sha256("other")));

  EXPECT_EQ(result.error, std::to_underlying(CrxDownloaderError::BAD_HASH))
      << absl::StreamFormat("error: %#x, extra_code1: %#x", result.error,
                            result.extra_code1);
  EXPECT_TRUE(result.response.empty());
  EXPECT_EQ(CountDownloadDirectories(), 0u);
}

// A 429 response must fail fast instead of waiting for the stuck timeout.
// `winerror.h` has no `HTTP_E_STATUS_*` constant for 429, so DO reports
// `HTTP_E_STATUS_UNEXPECTED`. DO also leaves
// `DODownloadProperty_HttpStatusCode` unset when the initial HEAD probe
// fails, so the downloader hands the url to the successor. If a DO build
// sets that property to 429, the downloader marks the url handled instead.
TEST_F(DeliveryOptimizationDownloaderIntegrationTest,
       FailsFastOnTooManyRequests) {
  // TODO(crbug.com/594528382): Run on Windows 10 once win10 e4 timeouts are
  // investigated.
  if (base::win::GetVersion() < base::win::Version::WIN11) {
    GTEST_SKIP() << "Skipped on Windows 10 due to crbug.com/594528382";
  }
  base::HistogramTester histograms;
  const GURL url = ServeCanned(CannedResponse::kTooManyRequests);
  auto successor = base::MakeRefCounted<RecordingDownloader>();

  const CrxDownloader::Result result =
      Download(url, base::HexEncode(crypto::hash::Sha256("unused")), successor);
  EXPECT_FALSE(requests().empty());

  const std::vector<CrxDownloader::DownloadMetrics> metrics =
      download_metrics();
  ASSERT_FALSE(metrics.empty());
  EXPECT_EQ(metrics[0].downloader,
            CrxDownloader::DownloadMetrics::kDeliveryOptimization);
  EXPECT_NE(metrics[0].error, 0);
  EXPECT_TRUE(HasHttpStatus(metrics[0], 429, requests()) ||
              metrics[0].error == HTTP_E_STATUS_UNEXPECTED ||
              metrics[0].extra_code1 == HTTP_E_STATUS_UNEXPECTED ||
              metrics[0].error == HTTP_E_STATUS_UNEXPECTED_CLIENT_ERROR ||
              metrics[0].extra_code1 == HTTP_E_STATUS_UNEXPECTED_CLIENT_ERROR)
      << absl::StreamFormat("error: %#x, extra_code1: %#x", metrics[0].error,
                            metrics[0].extra_code1);
  if (successor->urls().empty()) {
    EXPECT_EQ(metrics.size(), 1u);
  } else {
    EXPECT_EQ(metrics.size(), 2u);
    EXPECT_EQ(successor->urls(), std::vector<GURL>{url});
  }
  EXPECT_TRUE(result.response.empty());
  EXPECT_EQ(CountDownloadDirectories(), 0u);
  histograms.ExpectUniqueSample(
      "UpdateClient.DeliveryOptimization.FinalDownloadState",
      kFinalDownloadStatePaused, 1);
}

// Unlike most 4xx, a 5xx response marks the url as handled, so that the
// successor does not retry it either.
TEST_F(DeliveryOptimizationDownloaderIntegrationTest, FailsFastOnServerError) {
  base::HistogramTester histograms;
  const GURL url = ServeCanned(CannedResponse::kInternalServerError);
  auto successor = base::MakeRefCounted<RecordingDownloader>();

  const CrxDownloader::Result result =
      Download(url, base::HexEncode(crypto::hash::Sha256("unused")), successor);

  const std::vector<CrxDownloader::DownloadMetrics> metrics =
      download_metrics();
  ASSERT_EQ(metrics.size(), 1u);
  EXPECT_EQ(metrics[0].downloader,
            CrxDownloader::DownloadMetrics::kDeliveryOptimization);
  EXPECT_NE(metrics[0].error, 0);
  EXPECT_TRUE(HasHttpStatus(metrics[0], 500, requests()));
  EXPECT_TRUE(successor->urls().empty());
  EXPECT_TRUE(result.response.empty());
  EXPECT_EQ(CountDownloadDirectories(), 0u);
  histograms.ExpectUniqueSample(
      "UpdateClient.DeliveryOptimization.FinalDownloadState",
      kFinalDownloadStatePaused, 1);
}

// Reproduces crbug.com/597909520: when the server returns a gzipped length on
// DO's Accept-Encoding probe that differs from the expected Omaha payload size,
// DO must fail fast instead of stalling for 15 minutes and hand the url to
// the successor.
TEST_F(DeliveryOptimizationDownloaderIntegrationTest,
       FailsFastOnGzippedSizeMismatch) {
  if (base::win::GetVersion() < base::win::Version::WIN11) {
    GTEST_SKIP() << "Skipped on Windows 10 due to crbug.com/594528382";
  }
  base::HistogramTester histograms;
  const GURL url = ServeCanned(CannedResponse::kGzipOnAcceptEncoding);
  auto successor = base::MakeRefCounted<RecordingDownloader>();

  const CrxDownloader::Result result =
      Download(url, base::HexEncode(crypto::hash::Sha256("unused")), successor,
               /*expected_size=*/100'000);
  EXPECT_FALSE(requests().empty());

  const std::vector<CrxDownloader::DownloadMetrics> metrics =
      download_metrics();
  ASSERT_EQ(metrics.size(), 2u);
  EXPECT_EQ(metrics[0].downloader,
            CrxDownloader::DownloadMetrics::kDeliveryOptimization);
  EXPECT_EQ(metrics[0].error,
            MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF,
                         CrxDownloaderError::DO_SIZE_MISMATCH));
  EXPECT_EQ(successor->urls(), std::vector<GURL>{url});
  EXPECT_TRUE(result.response.empty());
  EXPECT_EQ(CountDownloadDirectories(), 0u);
  // Matches `FinalDownloadState::kTransferred` in
  // `delivery_optimization_downloader_win.cc`.
  static constexpr int kFinalDownloadStateTransferred = 3;
  histograms.ExpectTotalCount(
      "UpdateClient.DeliveryOptimization.FinalDownloadState", 1);
  histograms.ExpectBucketCount(
      "UpdateClient.DeliveryOptimization.FinalDownloadState",
      kFinalDownloadStateTransferred, 0);
  histograms.ExpectBucketCount(
      "UpdateClient.DeliveryOptimization.FinalDownloadState",
      kFinalDownloadStateFinalized, 0);
}

}  // namespace update_client
