// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/delivery_optimization_downloader_win.h"

#include <objbase.h>

#include <unknwn.h>
#include <windows.h>

#include <deliveryoptimization.h>
#include <deliveryoptimizationerrors.h>
#include <objidl.h>
#include <oleauto.h>
#include <stddef.h>
#include <stdint.h>
#include <winerror.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <atomic>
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
#include "base/memory/raw_ptr.h"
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
#include "base/task/execution_fence.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_logging_settings.h"
#include "base/test/scoped_run_loop_timeout.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/test/test_waitable_event.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/pass_key.h"
#include "base/unguessable_token.h"
#include "base/win/scoped_com_initializer.h"
#include "base/win/scoped_handle.h"
#include "base/win/scoped_variant.h"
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

// Valid 64-hex-character SHA-256 placeholder for mock download tests.
constexpr char kTestSha256Hash[] =
    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";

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

// In-memory fake of `IDODownload` for mock downloader unit tests. Methods are
// thread-safe; internal state is synchronized via `lock_` for concurrent access
// from the test main sequence and `com_task_runner_`.
class FakeDoDownload final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IDODownload> {
 public:
  void set_status(const DO_DOWNLOAD_STATUS& status) {
    base::AutoLock lock(lock_);
    status_ = status;
  }

  void set_start_hr(HRESULT hr) {
    base::AutoLock lock(lock_);
    start_hr_ = hr;
  }

  void set_pause_hr(HRESULT hr) {
    base::AutoLock lock(lock_);
    pause_hr_ = hr;
  }

  void set_cost_policy_hr(
      HRESULT hr,
      std::optional<DODownloadState> error_state = std::nullopt) {
    base::AutoLock lock(lock_);
    cost_policy_hr_ = hr;
    cost_policy_error_state_ = error_state;
  }

  std::optional<uint32_t> cost_policy() const {
    base::AutoLock lock(lock_);
    return cost_policy_;
  }

  int start_count() const {
    base::AutoLock lock(lock_);
    return start_count_;
  }

  int resume_start_count() const {
    base::AutoLock lock(lock_);
    return resume_start_count_;
  }

  int pause_count() const {
    base::AutoLock lock(lock_);
    return pause_count_;
  }

  int abort_count() const {
    base::AutoLock lock(lock_);
    return abort_count_;
  }

  int get_status_count() const {
    base::AutoLock lock(lock_);
    return get_status_count_;
  }

  int set_cost_policy_count() const {
    base::AutoLock lock(lock_);
    return set_cost_policy_count_;
  }

  base::FilePath local_path() const {
    base::AutoLock lock(lock_);
    return base::FilePath(local_path_);
  }

  // IDODownload:
  IFACEMETHODIMP Start(const DO_DOWNLOAD_RANGES_INFO* ranges) override;
  IFACEMETHODIMP Pause() override;
  IFACEMETHODIMP Abort() override;
  IFACEMETHODIMP Finalize() override;
  IFACEMETHODIMP GetStatus(DO_DOWNLOAD_STATUS* status) override;
  IFACEMETHODIMP GetProperty(DODownloadProperty property_id,
                             VARIANT* value) override;
  IFACEMETHODIMP SetProperty(DODownloadProperty property_id,
                             const VARIANT* value) override;

 private:
  ~FakeDoDownload() override = default;

  mutable base::Lock lock_;
  DO_DOWNLOAD_STATUS status_ GUARDED_BY(lock_) = {};
  std::wstring uri_ GUARDED_BY(lock_);
  std::wstring local_path_ GUARDED_BY(lock_);
  std::wstring display_name_ GUARDED_BY(lock_);
  std::optional<uint32_t> cost_policy_ GUARDED_BY(lock_);
  HRESULT start_hr_ GUARDED_BY(lock_) = S_OK;
  HRESULT pause_hr_ GUARDED_BY(lock_) = S_OK;
  HRESULT cost_policy_hr_ GUARDED_BY(lock_) = S_OK;
  std::optional<DODownloadState> cost_policy_error_state_ GUARDED_BY(lock_);
  int start_count_ GUARDED_BY(lock_) = 0;
  int resume_start_count_ GUARDED_BY(lock_) = 0;
  int pause_count_ GUARDED_BY(lock_) = 0;
  int abort_count_ GUARDED_BY(lock_) = 0;
  int get_status_count_ GUARDED_BY(lock_) = 0;
  int set_cost_policy_count_ GUARDED_BY(lock_) = 0;
};

IFACEMETHODIMP FakeDoDownload::Start(const DO_DOWNLOAD_RANGES_INFO* ranges) {
  base::AutoLock lock(lock_);
  ++start_count_;
  if (ranges == nullptr) {
    ++resume_start_count_;
  }
  if (FAILED(start_hr_)) {
    return start_hr_;
  }
  status_.State = DODownloadState_Transferring;
  status_.Error = S_OK;
  status_.ExtendedError = S_OK;
  return S_OK;
}

IFACEMETHODIMP FakeDoDownload::Pause() {
  base::AutoLock lock(lock_);
  ++pause_count_;
  if (FAILED(pause_hr_)) {
    return pause_hr_;
  }
  status_.State = DODownloadState_Paused;
  return S_OK;
}

IFACEMETHODIMP FakeDoDownload::Abort() {
  base::AutoLock lock(lock_);
  ++abort_count_;
  status_.State = DODownloadState_Aborted;
  return S_OK;
}

IFACEMETHODIMP FakeDoDownload::Finalize() {
  base::AutoLock lock(lock_);
  status_.State = DODownloadState_Finalized;
  return S_OK;
}

IFACEMETHODIMP FakeDoDownload::GetStatus(DO_DOWNLOAD_STATUS* status) {
  if (!status) {
    return E_POINTER;
  }
  base::AutoLock lock(lock_);
  ++get_status_count_;
  *status = status_;
  return S_OK;
}

IFACEMETHODIMP FakeDoDownload::GetProperty(DODownloadProperty property_id,
                                           VARIANT* value) {
  if (!value) {
    return E_POINTER;
  }
  base::AutoLock lock(lock_);
  base::win::ScopedVariant out;
  switch (property_id) {
    case DODownloadProperty_Uri:
      out.Set(uri_.c_str());
      *value = out.Release();
      return S_OK;
    case DODownloadProperty_LocalPath:
      out.Set(local_path_.c_str());
      *value = out.Release();
      return S_OK;
    case DODownloadProperty_DisplayName:
      out.Set(display_name_.c_str());
      *value = out.Release();
      return S_OK;
    case DODownloadProperty_CostPolicy:
      if (!cost_policy_.has_value()) {
        return E_NOT_SET;
      }
      out.Set(*cost_policy_);
      *value = out.Release();
      return S_OK;
    default:
      return E_NOTIMPL;
  }
}

IFACEMETHODIMP FakeDoDownload::SetProperty(DODownloadProperty property_id,
                                           const VARIANT* value) {
  if (!value) {
    return E_POINTER;
  }
  base::AutoLock lock(lock_);
  switch (property_id) {
    case DODownloadProperty_Uri:
      if (V_VT(value) == VT_BSTR) {
        const BSTR bstr = V_BSTR(value);
        uri_.assign(bstr ? bstr : L"", bstr ? ::SysStringLen(bstr) : 0);
      }
      return S_OK;
    case DODownloadProperty_LocalPath:
      if (V_VT(value) == VT_BSTR) {
        const BSTR bstr = V_BSTR(value);
        local_path_.assign(bstr ? bstr : L"", bstr ? ::SysStringLen(bstr) : 0);
      }
      return S_OK;
    case DODownloadProperty_DisplayName:
      if (V_VT(value) == VT_BSTR) {
        const BSTR bstr = V_BSTR(value);
        display_name_.assign(bstr ? bstr : L"",
                             bstr ? ::SysStringLen(bstr) : 0);
      }
      return S_OK;
    case DODownloadProperty_CostPolicy:
      if (V_VT(value) != VT_UI4) {
        return E_INVALIDARG;
      }
      ++set_cost_policy_count_;
      if (FAILED(cost_policy_hr_)) {
        if (cost_policy_error_state_) {
          status_.State = *cost_policy_error_state_;
        }
        return cost_policy_hr_;
      }
      cost_policy_ = V_UI4(value);
      return S_OK;
    default:
      return S_OK;
  }
}

// In-memory `IEnumUnknown` enumerator over `FakeDoDownload` instances.
class FakeEnumUnknown final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IEnumUnknown> {
 public:
  explicit FakeEnumUnknown(
      std::vector<Microsoft::WRL::ComPtr<FakeDoDownload>> items);

  // IEnumUnknown:
  IFACEMETHODIMP Next(ULONG requested_count,
                      IUnknown** out_items,
                      ULONG* out_fetched_count) override;
  IFACEMETHODIMP Skip(ULONG skip_count) override;
  IFACEMETHODIMP Reset() override;
  IFACEMETHODIMP Clone(IEnumUnknown** out_clone) override;

 private:
  ~FakeEnumUnknown() override = default;

  const std::vector<Microsoft::WRL::ComPtr<FakeDoDownload>> items_;
  size_t index_ = 0;
};

FakeEnumUnknown::FakeEnumUnknown(
    std::vector<Microsoft::WRL::ComPtr<FakeDoDownload>> items)
    : items_(std::move(items)) {}

IFACEMETHODIMP FakeEnumUnknown::Next(ULONG requested_count,
                                     IUnknown** out_items,
                                     ULONG* out_fetched_count) {
  if (requested_count == 0) {
    if (out_fetched_count) {
      *out_fetched_count = 0;
    }
    return S_OK;
  }
  if (!out_items) {
    return E_POINTER;
  }
  if (requested_count != 1) {
    return E_NOTIMPL;
  }
  if (index_ >= items_.size()) {
    if (out_fetched_count) {
      *out_fetched_count = 0;
    }
    return S_FALSE;
  }
  *out_items = items_[index_].Get();
  items_[index_]->AddRef();
  ++index_;
  if (out_fetched_count) {
    *out_fetched_count = 1;
  }
  return S_OK;
}

IFACEMETHODIMP FakeEnumUnknown::Skip(ULONG /*skip_count*/) {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeEnumUnknown::Reset() {
  return E_NOTIMPL;
}

IFACEMETHODIMP FakeEnumUnknown::Clone(IEnumUnknown** /*out_clone*/) {
  return E_NOTIMPL;
}

// In-memory fake of `IDOManager` tracking created downloads for unit tests.
// Methods are thread-safe; internal state is synchronized via `lock_` for
// concurrent access from the test main sequence and `com_task_runner_`, except
// that `CreateDownload()` may block on `create_release_` outside `lock_`.
class FakeDoManager final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IDOManager> {
 public:
  void set_create_download_hr(HRESULT hr) {
    base::AutoLock lock(lock_);
    create_download_hr_ = hr;
  }

  // Blocks `CreateDownload()` after signaling `started` until `release` is
  // signaled. Both pointers remain stored until `ClearCreateDownloadHooks()`
  // is called.
  void SetBlockCreateDownload(base::TestWaitableEvent* started,
                              base::TestWaitableEvent* release) {
    base::AutoLock lock(lock_);
    create_started_ = started;
    create_release_ = release;
  }

  void ClearCreateDownloadHooks() {
    base::AutoLock lock(lock_);
    create_started_ = nullptr;
    create_release_ = nullptr;
  }

  std::vector<Microsoft::WRL::ComPtr<FakeDoDownload>> downloads() {
    base::AutoLock lock(lock_);
    return downloads_;
  }

  int create_download_calls() const {
    base::AutoLock lock(lock_);
    return create_download_calls_;
  }

  // IDOManager:
  IFACEMETHODIMP CreateDownload(IDODownload** download) override;
  IFACEMETHODIMP EnumDownloads(const DO_DOWNLOAD_ENUM_CATEGORY* category,
                               IEnumUnknown** out_enum) override;

 private:
  ~FakeDoManager() override = default;

  mutable base::Lock lock_;
  std::vector<Microsoft::WRL::ComPtr<FakeDoDownload>> downloads_
      GUARDED_BY(lock_);
  HRESULT create_download_hr_ GUARDED_BY(lock_) = S_OK;
  int create_download_calls_ GUARDED_BY(lock_) = 0;
  raw_ptr<base::TestWaitableEvent> create_started_ GUARDED_BY(lock_) = nullptr;
  raw_ptr<base::TestWaitableEvent> create_release_ GUARDED_BY(lock_) = nullptr;
};

IFACEMETHODIMP FakeDoManager::CreateDownload(IDODownload** download) {
  if (!download) {
    return E_POINTER;
  }
  base::TestWaitableEvent* started = nullptr;
  base::TestWaitableEvent* release = nullptr;
  HRESULT hr = S_OK;
  {
    base::AutoLock lock(lock_);
    ++create_download_calls_;
    started = create_started_;
    release = create_release_;
    hr = create_download_hr_;
  }
  if (started) {
    started->Signal();
  }
  if (release) {
    release->Wait();
  }
  if (FAILED(hr)) {
    return hr;
  }
  Microsoft::WRL::ComPtr<FakeDoDownload> item =
      Microsoft::WRL::Make<FakeDoDownload>();
  {
    base::AutoLock lock(lock_);
    downloads_.push_back(item);
  }
  *download = item.Detach();
  return S_OK;
}

IFACEMETHODIMP FakeDoManager::EnumDownloads(
    const DO_DOWNLOAD_ENUM_CATEGORY* /*category*/,
    IEnumUnknown** out_enum) {
  if (!out_enum) {
    return E_POINTER;
  }
  std::vector<Microsoft::WRL::ComPtr<FakeDoDownload>> active;
  {
    base::AutoLock lock(lock_);
    for (const Microsoft::WRL::ComPtr<FakeDoDownload>& item : downloads_) {
      if (item->abort_count() == 0) {
        active.push_back(item);
      }
    }
  }
  if (active.empty()) {
    *out_enum = nullptr;
    return DO_E_NO_DOWNLOADS;
  }
  Microsoft::WRL::ComPtr<FakeEnumUnknown> enumerator =
      Microsoft::WRL::Make<FakeEnumUnknown>(std::move(active));
  *out_enum = enumerator.Detach();
  return S_OK;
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
          "DeliveryOptimizationDownloaderWinTest",
          /*allow_updates_on_metered_connection=*/true);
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
  EXPECT_EQ(Downloader::GetDownloadError({}), S_OK);
  EXPECT_EQ(Downloader::GetDownloadError(
                {.ExtendedError = HTTP_E_STATUS_SERVER_ERROR}),
            HTTP_E_STATUS_SERVER_ERROR);

  // |Error| takes precedence over |ExtendedError|.
  EXPECT_EQ(
      Downloader::GetDownloadError(
          {.Error = E_ABORT, .ExtendedError = HTTP_E_STATUS_SERVER_ERROR}),
      E_ABORT);

  // Success codes are not errors.
  EXPECT_EQ(Downloader::GetDownloadError(
                {.Error = S_FALSE, .ExtendedError = S_FALSE}),
            S_OK);
}

TEST(DeliveryOptimizationDownloaderHelpersTest, GetDownloadByteCount) {
  using Downloader = DeliveryOptimizationDownloader;
  int64_t downloaded_bytes = 0;
  int64_t total_bytes = 0;

  // A total of zero means the size is not known yet.
  Downloader::GetDownloadByteCount({}, &downloaded_bytes, &total_bytes);
  EXPECT_EQ(downloaded_bytes, 0);
  EXPECT_EQ(total_bytes, -1);

  Downloader::GetDownloadByteCount({.BytesTotal = 100, .BytesTransferred = 10},
                                   &downloaded_bytes, &total_bytes);
  EXPECT_EQ(downloaded_bytes, 10);
  EXPECT_EQ(total_bytes, 100);

  // Values which do not fit in an int64_t are reported as unknown.
  Downloader::GetDownloadByteCount(
      {.BytesTotal = std::numeric_limits<uint64_t>::max(),
       .BytesTransferred = std::numeric_limits<uint64_t>::max()},
      &downloaded_bytes, &total_bytes);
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
  // configurations). If it fires, the test fails and cancels the attempt with
  // `kDeletePartialDownload` so `CrxDownloader` drops its cancel-callback
  // reference cycle and DO aborts the download. The completion callback is
  // bound to a weak pointer so that a late completion can't touch state which
  // no longer exists.
  CrxDownloader::Result Download(
      const GURL& url,
      const std::string& hash,
      scoped_refptr<CrxDownloader> successor = nullptr,
      int64_t expected_size = -1) {
    downloader_ = base::MakeRefCounted<DeliveryOptimizationDownloader>(
        std::move(successor), prod_id_,
        /*allow_updates_on_metered_connection=*/true);
    result_.reset();
    // Overrides `TaskEnvironment`'s default RunLoop timeout of
    // `action_timeout()`, so that `timeout` below fires first.
    base::test::ScopedRunLoopTimeout run_loop_timeout(
        FROM_HERE, TestTimeouts::action_max_timeout() + base::Seconds(5));
    base::RunLoop run_loop;
    quit_closure_ = run_loop.QuitClosure();
    CancelCallback cancel = downloader_->StartDownloadFromUrl(
        url, hash, base::DoNothing(),
        base::BindOnce(
            &DeliveryOptimizationDownloaderIntegrationTest::OnDownloadComplete,
            weak_factory_.GetWeakPtr()),
        expected_size);
    base::OneShotTimer timeout;
    timeout.Start(FROM_HERE, TestTimeouts::action_max_timeout(),
                  base::BindLambdaForTesting([&] {
                    ADD_FAILURE() << "Download did not complete in time.";
                    if (cancel) {
                      std::move(cancel).Run(CancelMode::kDeletePartialDownload);
                    }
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
      "UpdateClient.DeliveryOptimization.ManagerCreateResult2", S_OK, 1);
  histograms.ExpectUniqueSample(
      "UpdateClient.DeliveryOptimization.FinalDownloadState2",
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
      "UpdateClient.DeliveryOptimization.FinalDownloadState2",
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
      "UpdateClient.DeliveryOptimization.FinalDownloadState2",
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
      "UpdateClient.DeliveryOptimization.FinalDownloadState2", 1);
  histograms.ExpectBucketCount(
      "UpdateClient.DeliveryOptimization.FinalDownloadState2",
      kFinalDownloadStateTransferred, 0);
  histograms.ExpectBucketCount(
      "UpdateClient.DeliveryOptimization.FinalDownloadState2",
      kFinalDownloadStateFinalized, 0);
}

// Mock-based unit tests exercising cancellation, cost policy, and COM
// state-machine edge cases in `DeliveryOptimizationDownloader`.
class DeliveryOptimizationDownloaderWinMockTest : public testing::Test {
 protected:
  // testing::Test:
  void TearDown() override;

  scoped_refptr<DeliveryOptimizationDownloader> MakeDownloader(
      scoped_refptr<CrxDownloader> successor,
      bool allow_updates_on_metered_connection);

  CancelCallback StartAndWaitForTimer(
      DeliveryOptimizationDownloader* downloader,
      const GURL& url,
      base::test::TestFuture<CrxDownloader::Result>& done,
      int64_t expected_size = -1);

  static bool HasComHandles(const DeliveryOptimizationDownloader* downloader) {
    return downloader->download_ != nullptr ||
           downloader->do_manager_ != nullptr;
  }

  static bool HasTimer(const DeliveryOptimizationDownloader* downloader) {
    return downloader->timer_ != nullptr && downloader->timer_->IsRunning();
  }

  int manager_factory_calls() const {
    return manager_factory_calls_.load(std::memory_order_relaxed);
  }

  int proxy_blanket_calls() const {
    return proxy_blanket_calls_.load(std::memory_order_relaxed);
  }

  // Declared before `task_environment_` so ThreadPool COM tasks complete before
  // these counters are destroyed.
  std::atomic<int> manager_factory_calls_ = 0;
  std::atomic<int> proxy_blanket_calls_ = 0;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  Microsoft::WRL::ComPtr<FakeDoManager> do_manager_ =
      Microsoft::WRL::Make<FakeDoManager>();
};

void DeliveryOptimizationDownloaderWinMockTest::TearDown() {
  do_manager_->ClearCreateDownloadHooks();
  base::ThreadPoolInstance::Get()->FlushForTesting();
  for (const Microsoft::WRL::ComPtr<FakeDoDownload>& download :
       do_manager_->downloads()) {
    if (const base::FilePath path = download->local_path(); !path.empty()) {
      base::DeletePathRecursively(path.DirName());
    }
  }
}

scoped_refptr<DeliveryOptimizationDownloader>
DeliveryOptimizationDownloaderWinMockTest::MakeDownloader(
    scoped_refptr<CrxDownloader> successor,
    bool allow_updates_on_metered_connection) {
  return base::MakeRefCounted<DeliveryOptimizationDownloader>(
      base::PassKey<DeliveryOptimizationDownloaderWinMockTest>(),
      std::move(successor), "DeliveryOptimizationDownloaderWinTest",
      allow_updates_on_metered_connection,
      base::BindRepeating(
          // Safe because `manager_factory_calls_` is declared before
          // `task_environment_` and outlives all ThreadPool COM tasks.
          [](FakeDoManager* manager, std::atomic<int>* calls,
             Microsoft::WRL::ComPtr<IDOManager>* out) {
            ++(*calls);
            *out = manager;
            return S_OK;
          },
          do_manager_, base::Unretained(&manager_factory_calls_)),
      base::BindRepeating(
          // Safe because `proxy_blanket_calls_` is declared before
          // `task_environment_` and outlives all ThreadPool COM tasks.
          [](std::atomic<int>* calls, IUnknown* /*proxy*/) {
            ++(*calls);
            return S_OK;
          },
          base::Unretained(&proxy_blanket_calls_)));
}

CancelCallback DeliveryOptimizationDownloaderWinMockTest::StartAndWaitForTimer(
    DeliveryOptimizationDownloader* downloader,
    const GURL& url,
    base::test::TestFuture<CrxDownloader::Result>& done,
    int64_t expected_size) {
  CancelCallback cancel = downloader->StartDownloadFromUrl(
      url, kTestSha256Hash, base::DoNothing(),
      done.GetCallback<const CrxDownloader::Result&>(), expected_size);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_TRUE(HasTimer(downloader));
  return cancel;
}

// Verifies `CostPolicy` on fresh and reopened downloads across allowed and
// disallowed metered policies, skipping redundant `SetProperty()` calls.
TEST_F(DeliveryOptimizationDownloaderWinMockTest, CostPolicyOnCreateAndReopen) {
  auto run_attempt = [&](const GURL& url, bool allow_metered, CancelMode mode) {
    scoped_refptr<DeliveryOptimizationDownloader> downloader =
        MakeDownloader(nullptr, allow_metered);
    base::test::TestFuture<CrxDownloader::Result> done;
    CancelCallback cancel = StartAndWaitForTimer(downloader.get(), url, done);
    std::move(cancel).Run(mode);
    ASSERT_TRUE(done.Wait());
  };

  // Fresh and reopened never-restricted downloads leave `CostPolicy` unset
  // until disallowed.
  const GURL allowed_url("https://example.com/allowed.crx3");
  run_attempt(allowed_url, /*allow_metered=*/true,
              CancelMode::kKeepPartialDownload);
  ASSERT_EQ(do_manager_->downloads().size(), 1u);
  Microsoft::WRL::ComPtr<FakeDoDownload> allowed_download =
      do_manager_->downloads().front();
  EXPECT_EQ(allowed_download->cost_policy(), std::nullopt);
  EXPECT_EQ(allowed_download->set_cost_policy_count(), 0);
  EXPECT_EQ(proxy_blanket_calls(), 1);

  run_attempt(allowed_url, /*allow_metered=*/true,
              CancelMode::kKeepPartialDownload);
  EXPECT_EQ(do_manager_->create_download_calls(), 1);
  EXPECT_EQ(allowed_download->cost_policy(), std::nullopt);
  EXPECT_EQ(allowed_download->set_cost_policy_count(), 0);
  EXPECT_EQ(proxy_blanket_calls(), 2);

  run_attempt(allowed_url, /*allow_metered=*/false,
              CancelMode::kDeletePartialDownload);
  EXPECT_EQ(do_manager_->create_download_calls(), 1);
  EXPECT_EQ(allowed_download->cost_policy(),
            std::optional<uint32_t>(DODownloadCostPolicy_Unrestricted));
  EXPECT_EQ(allowed_download->set_cost_policy_count(), 1);

  // Disallowed fresh downloads set `Unrestricted`, same-policy reopens skip
  // `SetProperty()`, and allowed reopens restore `Standard`.
  const GURL metered_url("https://example.com/disallowed.crx3");
  run_attempt(metered_url, /*allow_metered=*/false,
              CancelMode::kKeepPartialDownload);
  ASSERT_EQ(do_manager_->downloads().size(), 2u);
  Microsoft::WRL::ComPtr<FakeDoDownload> download =
      do_manager_->downloads().back();
  EXPECT_EQ(download->cost_policy(),
            std::optional<uint32_t>(DODownloadCostPolicy_Unrestricted));
  EXPECT_EQ(download->set_cost_policy_count(), 1);

  run_attempt(metered_url, /*allow_metered=*/false,
              CancelMode::kKeepPartialDownload);
  EXPECT_EQ(do_manager_->create_download_calls(), 2);
  EXPECT_EQ(download->cost_policy(),
            std::optional<uint32_t>(DODownloadCostPolicy_Unrestricted));
  EXPECT_EQ(download->set_cost_policy_count(), 1);

  run_attempt(metered_url, /*allow_metered=*/true,
              CancelMode::kKeepPartialDownload);
  EXPECT_EQ(do_manager_->create_download_calls(), 2);
  EXPECT_EQ(download->cost_policy(),
            std::optional<uint32_t>(DODownloadCostPolicy_Standard));
  EXPECT_EQ(download->set_cost_policy_count(), 2);

  run_attempt(metered_url, /*allow_metered=*/true,
              CancelMode::kDeletePartialDownload);
  EXPECT_EQ(do_manager_->create_download_calls(), 2);
  EXPECT_EQ(download->cost_policy(),
            std::optional<uint32_t>(DODownloadCostPolicy_Standard));
  EXPECT_EQ(download->set_cost_policy_count(), 2);
}

// Verifies reopening a `Transferred` download skips `CostPolicy` updates,
// a raced `Transferred` state during `CostPolicy` update is accepted, and
// other `CostPolicy` failures recreate the download without deleting a raced
// `Finalized` file.
TEST_F(DeliveryOptimizationDownloaderWinMockTest,
       CostPolicySkipsTransferredAndRecreatesOnInvalidState) {
  auto run_attempt = [&](const GURL& url, bool allow_metered, CancelMode mode) {
    scoped_refptr<DeliveryOptimizationDownloader> downloader =
        MakeDownloader(nullptr, allow_metered);
    base::test::TestFuture<CrxDownloader::Result> done;
    CancelCallback cancel = StartAndWaitForTimer(downloader.get(), url, done);
    std::move(cancel).Run(mode);
    ASSERT_TRUE(done.Wait());
  };

  // Reopening a `Transferred` download skips `ConfigureDownloadCostPolicy()`.
  const GURL transferred_url("https://example.com/transferred_policy.crx3");
  run_attempt(transferred_url, /*allow_metered=*/false,
              CancelMode::kKeepPartialDownload);
  ASSERT_EQ(do_manager_->downloads().size(), 1u);
  Microsoft::WRL::ComPtr<FakeDoDownload> transferred =
      do_manager_->downloads().back();
  transferred->set_status({.State = DODownloadState_Transferred});
  run_attempt(transferred_url, /*allow_metered=*/true,
              CancelMode::kDeletePartialDownload);
  EXPECT_EQ(transferred->cost_policy(),
            std::optional<uint32_t>(DODownloadCostPolicy_Unrestricted));
  EXPECT_EQ(transferred->set_cost_policy_count(), 1);

  // If updating `CostPolicy` fails (e.g., `DO_E_INVALID_STATE`), the reopened
  // download is aborted and replaced with a fresh download.
  const GURL invalid_state_url("https://example.com/invalid_state.crx3");
  run_attempt(invalid_state_url, /*allow_metered=*/false,
              CancelMode::kKeepPartialDownload);
  ASSERT_EQ(do_manager_->downloads().size(), 2u);
  Microsoft::WRL::ComPtr<FakeDoDownload> old_download =
      do_manager_->downloads().back();
  old_download->set_cost_policy_hr(DO_E_INVALID_STATE);

  run_attempt(invalid_state_url, /*allow_metered=*/true,
              CancelMode::kDeletePartialDownload);
  EXPECT_EQ(old_download->abort_count(), 1);
  ASSERT_EQ(do_manager_->downloads().size(), 3u);
  EXPECT_EQ(do_manager_->downloads().back()->cost_policy(), std::nullopt);

  // If updating `CostPolicy` fails because the reopened download raced to
  // `Finalized`, it is not aborted or deleted on disk and a fresh download is
  // created instead.
  const GURL finalized_race_url("https://example.com/finalized_race.crx3");
  run_attempt(finalized_race_url, /*allow_metered=*/false,
              CancelMode::kKeepPartialDownload);
  ASSERT_EQ(do_manager_->downloads().size(), 4u);
  Microsoft::WRL::ComPtr<FakeDoDownload> finalized_download =
      do_manager_->downloads().back();
  const base::FilePath finalized_path = finalized_download->local_path();
  ASSERT_TRUE(base::WriteFile(finalized_path, kTestDownloadContent));
  finalized_download->set_cost_policy_hr(DO_E_INVALID_STATE,
                                         DODownloadState_Finalized);

  run_attempt(finalized_race_url, /*allow_metered=*/true,
              CancelMode::kDeletePartialDownload);
  EXPECT_EQ(finalized_download->abort_count(), 0);
  EXPECT_TRUE(base::PathExists(finalized_path));
  ASSERT_EQ(do_manager_->downloads().size(), 5u);
  EXPECT_EQ(do_manager_->downloads().back()->cost_policy(), std::nullopt);

  // If updating `CostPolicy` fails because the reopened download raced to
  // `Transferred`, keep and accept it without aborting or recreating.
  const GURL transferred_race_url("https://example.com/transferred_race.crx3");
  run_attempt(transferred_race_url, /*allow_metered=*/false,
              CancelMode::kKeepPartialDownload);
  ASSERT_EQ(do_manager_->downloads().size(), 6u);
  Microsoft::WRL::ComPtr<FakeDoDownload> transferred_race =
      do_manager_->downloads().back();
  transferred_race->set_cost_policy_hr(DO_E_INVALID_STATE,
                                       DODownloadState_Transferred);

  run_attempt(transferred_race_url, /*allow_metered=*/true,
              CancelMode::kKeepPartialDownload);
  EXPECT_EQ(transferred_race->abort_count(), 0);
  EXPECT_EQ(transferred_race->set_cost_policy_count(), 2);
  EXPECT_EQ(do_manager_->downloads().size(), 6u);
  EXPECT_EQ(transferred_race->start_count(), 1);
  EXPECT_EQ(transferred_race->resume_start_count(), 0);
  EXPECT_EQ(transferred_race->pause_count(), 1);
}

// Verifies that cancelling with `kKeepPartialDownload` pauses the DO download,
// stops polling without recording `FinalDownloadState2`, and lets a later
// downloader reopen and resume the paused transfer.
TEST_F(DeliveryOptimizationDownloaderWinMockTest,
       CancelKeepPartialDownloadPausesAndReopens) {
  base::HistogramTester histograms;
  const GURL url("https://example.com/update.crx3");
  auto successor = base::MakeRefCounted<RecordingDownloader>();
  scoped_refptr<DeliveryOptimizationDownloader> downloader1 =
      MakeDownloader(successor, /*allow_updates_on_metered_connection=*/false);
  base::test::TestFuture<CrxDownloader::Result> done1;
  CancelCallback cancel1 = StartAndWaitForTimer(downloader1.get(), url, done1);
  ASSERT_EQ(do_manager_->downloads().size(), 1u);
  Microsoft::WRL::ComPtr<FakeDoDownload> download =
      do_manager_->downloads().front();
  download->set_status({.BytesTotal = 1000,
                        .BytesTransferred = 500,
                        .State = DODownloadState_Transferring});

  // Observe transferring progress on the initial poll.
  task_environment_.FastForwardBy(base::Seconds(5));
  ASSERT_TRUE(HasTimer(downloader1.get()));
  const int polls_before_cancel = download->get_status_count();
  const int starts_before_cancel = download->start_count();
  const base::FilePath local_path = download->local_path();
  ASSERT_FALSE(local_path.empty());
  ASSERT_TRUE(base::DirectoryExists(local_path.DirName()));

  // Cancel while keeping partial data and verify pause/metrics/histogram.
  std::move(cancel1).Run(CancelMode::kKeepPartialDownload);
  EXPECT_EQ(done1.Get().error,
            std::to_underlying(CrxDownloaderError::CANCELLED));
  EXPECT_EQ(download->pause_count(), 1);
  EXPECT_EQ(download->abort_count(), 0);
  EXPECT_TRUE(base::DirectoryExists(local_path.DirName()));
  EXPECT_FALSE(HasComHandles(downloader1.get()));
  EXPECT_TRUE(successor->urls().empty());
  EXPECT_EQ(proxy_blanket_calls(), 1);
  histograms.ExpectTotalCount(
      "UpdateClient.DeliveryOptimization.FinalDownloadState2", 0);

  const std::vector<CrxDownloader::DownloadMetrics> metrics =
      downloader1->download_metrics();
  ASSERT_EQ(metrics.size(), 1u);
  EXPECT_EQ(metrics[0].downloader,
            CrxDownloader::DownloadMetrics::kDeliveryOptimization);
  EXPECT_EQ(metrics[0].error,
            std::to_underlying(CrxDownloaderError::CANCELLED));
  EXPECT_EQ(metrics[0].downloaded_bytes, 500);
  EXPECT_EQ(metrics[0].total_bytes, 1000);

  const int polls_after_cancel = download->get_status_count();
  EXPECT_GE(polls_after_cancel, polls_before_cancel);

  // Fast-forward past the stuck timeout to confirm polling stopped.
  task_environment_.FastForwardBy(base::Minutes(20));
  EXPECT_EQ(download->get_status_count(), polls_after_cancel);
  EXPECT_EQ(download->start_count(), starts_before_cancel);
  EXPECT_TRUE(successor->urls().empty());

  // Reopen the same URL on a second downloader and verify resume.
  scoped_refptr<DeliveryOptimizationDownloader> downloader2 =
      MakeDownloader(nullptr, /*allow_updates_on_metered_connection=*/false);
  base::test::TestFuture<CrxDownloader::Result> done2;
  CancelCallback cancel2 = StartAndWaitForTimer(downloader2.get(), url, done2);
  EXPECT_EQ(do_manager_->create_download_calls(), 1);
  EXPECT_EQ(download->start_count(), starts_before_cancel + 1);
  EXPECT_EQ(download->resume_start_count(), 1);
  EXPECT_EQ(download->cost_policy(),
            std::optional<uint32_t>(DODownloadCostPolicy_Unrestricted));
  EXPECT_EQ(proxy_blanket_calls(), 2);

  std::move(cancel2).Run(CancelMode::kDeletePartialDownload);
  EXPECT_EQ(done2.Get().error,
            std::to_underlying(CrxDownloaderError::CANCELLED));
}

// Verifies `kKeepPartialDownload` leaves `Transferred` downloads untouched,
// cleans up `Aborted` downloads without `Pause()`, and falls back to cleanup
// when `Pause()` fails.
TEST_F(DeliveryOptimizationDownloaderWinMockTest,
       CancelKeepPartialDownloadHandlesStateAndPauseFailure) {
  // Leaving `DODownloadState_Transferred` alone skips `Pause()` and `Abort()`.
  {
    scoped_refptr<DeliveryOptimizationDownloader> downloader =
        MakeDownloader(nullptr, /*allow_updates_on_metered_connection=*/false);
    base::test::TestFuture<CrxDownloader::Result> done;
    CancelCallback cancel = StartAndWaitForTimer(
        downloader.get(), GURL("https://example.com/transferred.crx3"), done);
    ASSERT_EQ(do_manager_->downloads().size(), 1u);
    Microsoft::WRL::ComPtr<FakeDoDownload> download =
        do_manager_->downloads().back();
    download->set_status({.State = DODownloadState_Transferred});

    std::move(cancel).Run(CancelMode::kKeepPartialDownload);
    EXPECT_EQ(done.Get().error,
              std::to_underlying(CrxDownloaderError::CANCELLED));
    EXPECT_EQ(download->pause_count(), 0);
    EXPECT_EQ(download->abort_count(), 0);
    EXPECT_TRUE(base::DirectoryExists(download->local_path().DirName()));
  }

  // `DODownloadState_Aborted` is cleaned up without calling `Pause()`.
  {
    scoped_refptr<DeliveryOptimizationDownloader> downloader =
        MakeDownloader(nullptr, /*allow_updates_on_metered_connection=*/false);
    base::test::TestFuture<CrxDownloader::Result> done;
    CancelCallback cancel = StartAndWaitForTimer(
        downloader.get(), GURL("https://example.com/aborted.crx3"), done);
    ASSERT_EQ(do_manager_->downloads().size(), 2u);
    Microsoft::WRL::ComPtr<FakeDoDownload> download =
        do_manager_->downloads().back();
    download->set_status({.State = DODownloadState_Aborted});

    std::move(cancel).Run(CancelMode::kKeepPartialDownload);
    EXPECT_EQ(done.Get().error,
              std::to_underlying(CrxDownloaderError::CANCELLED));
    EXPECT_EQ(download->pause_count(), 0);
    EXPECT_EQ(download->abort_count(), 1);
    EXPECT_FALSE(base::DirectoryExists(download->local_path().DirName()));
  }

  // If `Pause()` fails while active, fall back to `CleanupDownload()`.
  {
    scoped_refptr<DeliveryOptimizationDownloader> downloader =
        MakeDownloader(nullptr, /*allow_updates_on_metered_connection=*/false);
    base::test::TestFuture<CrxDownloader::Result> done;
    CancelCallback cancel = StartAndWaitForTimer(
        downloader.get(), GURL("https://example.com/pause_fail.crx3"), done);
    ASSERT_EQ(do_manager_->downloads().size(), 3u);
    Microsoft::WRL::ComPtr<FakeDoDownload> download =
        do_manager_->downloads().back();
    download->set_pause_hr(E_FAIL);

    std::move(cancel).Run(CancelMode::kKeepPartialDownload);
    EXPECT_EQ(done.Get().error,
              std::to_underlying(CrxDownloaderError::CANCELLED));
    EXPECT_EQ(download->pause_count(), 1);
    EXPECT_EQ(download->abort_count(), 1);
    EXPECT_FALSE(base::DirectoryExists(download->local_path().DirName()));
  }
}

// Verifies `kDeletePartialDownload` aborts and deletes an active download
// without recording `FinalDownloadState2`, while preserving an externally
// `Finalized` download on disk.
TEST_F(DeliveryOptimizationDownloaderWinMockTest,
       CancelDeletePartialDownloadAbortsAndDeletesTempDir) {
  base::HistogramTester histograms;
  auto successor = base::MakeRefCounted<RecordingDownloader>();
  scoped_refptr<DeliveryOptimizationDownloader> downloader =
      MakeDownloader(successor, /*allow_updates_on_metered_connection=*/false);
  base::test::TestFuture<CrxDownloader::Result> done;
  CancelCallback cancel = StartAndWaitForTimer(
      downloader.get(), GURL("https://example.com/update.crx3"), done);
  ASSERT_EQ(do_manager_->downloads().size(), 1u);
  Microsoft::WRL::ComPtr<FakeDoDownload> download =
      do_manager_->downloads().front();
  const base::FilePath local_path = download->local_path();
  ASSERT_TRUE(base::WriteFile(local_path, kTestDownloadContent));

  std::move(cancel).Run(CancelMode::kDeletePartialDownload);
  EXPECT_EQ(done.Get().error,
            std::to_underlying(CrxDownloaderError::CANCELLED));
  EXPECT_EQ(download->abort_count(), 1);
  EXPECT_EQ(download->pause_count(), 0);
  EXPECT_FALSE(base::PathExists(local_path));
  EXPECT_FALSE(base::DirectoryExists(local_path.DirName()));
  EXPECT_FALSE(HasComHandles(downloader.get()));
  EXPECT_TRUE(successor->urls().empty());

  // Cancelling with `kDeletePartialDownload` on an externally `Finalized`
  // download must leave its file on disk untouched.
  scoped_refptr<DeliveryOptimizationDownloader> downloader2 =
      MakeDownloader(successor, /*allow_updates_on_metered_connection=*/false);
  base::test::TestFuture<CrxDownloader::Result> done2;
  CancelCallback cancel2 = StartAndWaitForTimer(
      downloader2.get(), GURL("https://example.com/finalized_cancel.crx3"),
      done2);
  ASSERT_EQ(do_manager_->downloads().size(), 2u);
  Microsoft::WRL::ComPtr<FakeDoDownload> finalized_download =
      do_manager_->downloads().back();
  const base::FilePath finalized_path = finalized_download->local_path();
  ASSERT_TRUE(base::WriteFile(finalized_path, kTestDownloadContent));
  finalized_download->set_status({.State = DODownloadState_Finalized});

  std::move(cancel2).Run(CancelMode::kDeletePartialDownload);
  EXPECT_EQ(done2.Get().error,
            std::to_underlying(CrxDownloaderError::CANCELLED));
  EXPECT_EQ(finalized_download->abort_count(), 0);
  EXPECT_TRUE(base::PathExists(finalized_path));
  EXPECT_FALSE(HasComHandles(downloader2.get()));
  EXPECT_TRUE(successor->urls().empty());
  histograms.ExpectTotalCount(
      "UpdateClient.DeliveryOptimization.FinalDownloadState2", 0);
}

// Verifies that cancelling while `IDOManager::CreateDownload()` is in flight
// completes exactly once without starting the polling timer, whether creation
// succeeds or fails.
TEST_F(DeliveryOptimizationDownloaderWinMockTest,
       CancelDuringBeginDownloadCompletesOnce) {
  auto run_blocked_cancel = [&](HRESULT create_hr, const GURL& url) {
    base::HistogramTester histograms;
    base::TestWaitableEvent create_started;
    base::TestWaitableEvent release_create;
    do_manager_->set_create_download_hr(create_hr);
    base::ScopedClosureRunner clear_hooks(
        base::BindOnce(&FakeDoManager::ClearCreateDownloadHooks, do_manager_));
    do_manager_->SetBlockCreateDownload(&create_started, &release_create);

    auto successor = base::MakeRefCounted<RecordingDownloader>();
    scoped_refptr<DeliveryOptimizationDownloader> downloader = MakeDownloader(
        successor, /*allow_updates_on_metered_connection=*/false);
    int completion_count = 0;
    std::optional<CrxDownloader::Result> result;
    base::RunLoop run_loop;
    CancelCallback cancel = downloader->StartDownloadFromUrl(
        url, kTestSha256Hash, base::DoNothing(),
        base::BindLambdaForTesting([&](const CrxDownloader::Result& r) {
          ++completion_count;
          result = r;
          run_loop.Quit();
        }));

    // Wait until `CreateDownload()` is blocked on the COM sequence, cancel,
    // then unblock it.
    create_started.Wait();
    std::move(cancel).Run(CancelMode::kKeepPartialDownload);
    release_create.Signal();
    run_loop.Run();
    EXPECT_FALSE(HasTimer(downloader.get()));

    task_environment_.FastForwardBy(base::Minutes(20));
    EXPECT_EQ(completion_count, 1);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->error, std::to_underlying(CrxDownloaderError::CANCELLED));
    EXPECT_FALSE(HasTimer(downloader.get()));
    EXPECT_TRUE(successor->urls().empty());
    histograms.ExpectTotalCount(
        "UpdateClient.DeliveryOptimization.FinalDownloadState2", 0);
  };

  // Creation succeeds after cancel: the new download is paused, not polled.
  run_blocked_cancel(S_OK, GURL("https://example.com/blocked_ok.crx3"));
  ASSERT_EQ(do_manager_->downloads().size(), 1u);
  EXPECT_EQ(do_manager_->downloads().front()->pause_count(), 1);
  EXPECT_EQ(do_manager_->downloads().front()->abort_count(), 0);
  EXPECT_EQ(do_manager_->downloads().front()->get_status_count(), 1);

  // Creation fails after cancel: still completes once with `CANCELLED`.
  run_blocked_cancel(E_FAIL, GURL("https://example.com/blocked_fail.crx3"));
  EXPECT_EQ(do_manager_->downloads().size(), 1u);
}

TEST_F(DeliveryOptimizationDownloaderWinMockTest,
       CancelBeforeBeginDownloadRunsSkipsJobCreation) {
  base::HistogramTester histograms;
  auto successor = base::MakeRefCounted<RecordingDownloader>();
  scoped_refptr<DeliveryOptimizationDownloader> downloader =
      MakeDownloader(successor, /*allow_updates_on_metered_connection=*/false);
  base::test::TestFuture<CrxDownloader::Result> done;
  {
    base::ScopedThreadPoolExecutionFence fence;
    CancelCallback cancel = downloader->StartDownloadFromUrl(
        GURL("https://example.com/cancel_early.crx3"), kTestSha256Hash,
        base::DoNothing(), done.GetCallback<const CrxDownloader::Result&>());
    std::move(cancel).Run(CancelMode::kKeepPartialDownload);
  }
  EXPECT_EQ(done.Get().error,
            std::to_underlying(CrxDownloaderError::CANCELLED));
  EXPECT_EQ(manager_factory_calls(), 0);
  EXPECT_EQ(do_manager_->create_download_calls(), 0);
  EXPECT_TRUE(successor->urls().empty());
  histograms.ExpectTotalCount(
      "UpdateClient.DeliveryOptimization.FinalDownloadState2", 0);
}

// Verifies cancelling between `OnTimer()` and `OnDownloading()` skips
// polling, and cancelling after `EndDownload()` still completes once with
// `CANCELLED`.
TEST_F(DeliveryOptimizationDownloaderWinMockTest,
       CancelBetweenTimerAndOnDownloadingAndAfterEndDownload) {
  // Cancelling after `OnTimer()` posts `OnDownloading()` but before it runs.
  {
    scoped_refptr<DeliveryOptimizationDownloader> downloader =
        MakeDownloader(nullptr, /*allow_updates_on_metered_connection=*/false);
    base::test::TestFuture<CrxDownloader::Result> done;
    CancelCallback cancel = StartAndWaitForTimer(
        downloader.get(), GURL("https://example.com/race_poll.crx3"), done);
    ASSERT_EQ(do_manager_->downloads().size(), 1u);
    Microsoft::WRL::ComPtr<FakeDoDownload> download =
        do_manager_->downloads().front();
    const int status_calls_before_poll = download->get_status_count();

    {
      base::ScopedThreadPoolExecutionFence fence;
      task_environment_.AdvanceClock(base::Seconds(4));
      base::RunLoop().RunUntilIdle();
      ASSERT_FALSE(HasTimer(downloader.get()));
      std::move(cancel).Run(CancelMode::kKeepPartialDownload);
    }
    EXPECT_EQ(done.Get().error,
              std::to_underlying(CrxDownloaderError::CANCELLED));
    // `OnDownloading()` bailed out on `cancel_requested_`; only
    // `CancelOnComSequence()` called `GetStatus()`.
    EXPECT_EQ(download->get_status_count(), status_calls_before_poll + 1);
  }

  // Cancelling after `EndDownload()` posted `OnDownloadComplete()` but before
  // the main sequence processes it still completes once with `CANCELLED`.
  {
    do_manager_->set_create_download_hr(E_FAIL);
    scoped_refptr<DeliveryOptimizationDownloader> downloader =
        MakeDownloader(nullptr, /*allow_updates_on_metered_connection=*/false);
    int completion_count = 0;
    std::optional<CrxDownloader::Result> result;
    CancelCallback cancel = downloader->StartDownloadFromUrl(
        GURL("https://example.com/race_end.crx3"), kTestSha256Hash,
        base::DoNothing(),
        base::BindLambdaForTesting([&](const CrxDownloader::Result& r) {
          ++completion_count;
          result = r;
        }));
    base::ThreadPoolInstance::Get()->FlushForTesting();
    std::move(cancel).Run(CancelMode::kKeepPartialDownload);
    base::RunLoop().RunUntilIdle();
    base::ThreadPoolInstance::Get()->FlushForTesting();
    base::RunLoop().RunUntilIdle();
    EXPECT_EQ(completion_count, 1);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->error, std::to_underlying(CrxDownloaderError::CANCELLED));
  }
}

// Verifies cost-blocked pauses fail fast with `HRESULT` metrics and no
// successor fallback, keeping partial progress for later resume while
// cleaning up 0-byte and size-mismatched entries and falling back once
// unblocked.
TEST_F(DeliveryOptimizationDownloaderWinMockTest,
       CostBlockedPauseFailsFastAndKeepsPartialProgress) {
  base::HistogramTester histograms;
  const GURL partial_url("https://example.com/cost_partial.crx3");
  auto successor = base::MakeRefCounted<RecordingDownloader>();
  scoped_refptr<DeliveryOptimizationDownloader> downloader1 =
      MakeDownloader(successor, /*allow_updates_on_metered_connection=*/false);
  base::test::TestFuture<CrxDownloader::Result> done1;
  StartAndWaitForTimer(downloader1.get(), partial_url, done1);
  ASSERT_EQ(do_manager_->downloads().size(), 1u);
  Microsoft::WRL::ComPtr<FakeDoDownload> download =
      do_manager_->downloads().front();
  download->set_status({.BytesTotal = 1000,
                        .BytesTransferred = 500,
                        .State = DODownloadState_Paused,
                        .Error = DO_E_BLOCKED_BY_COST_TRANSFER_POLICY});
  const base::FilePath local_path = download->local_path();
  ASSERT_TRUE(base::DirectoryExists(local_path.DirName()));

  // First poll sees the cost-blocked pause and fails fast while preserving the
  // paused partial download.
  task_environment_.FastForwardBy(base::Seconds(5));
  const CrxDownloader::Result result1 = done1.Get();
  EXPECT_EQ(result1.error, std::to_underlying(CrxDownloaderError::CANCELLED));
  EXPECT_EQ(result1.extra_code1, DO_E_BLOCKED_BY_COST_TRANSFER_POLICY);
  ASSERT_EQ(downloader1->download_metrics().size(), 1u);
  EXPECT_EQ(downloader1->download_metrics()[0].error,
            static_cast<int>(DO_E_BLOCKED_BY_COST_TRANSFER_POLICY));
  EXPECT_EQ(downloader1->download_metrics()[0].extra_code1, 0);
  EXPECT_EQ(download->abort_count(), 0);
  EXPECT_EQ(download->pause_count(), 0);
  EXPECT_EQ(download->start_count(), 1);
  EXPECT_TRUE(base::DirectoryExists(local_path.DirName()));
  EXPECT_TRUE(successor->urls().empty());
  histograms.ExpectTotalCount(
      "UpdateClient.DeliveryOptimization.FinalDownloadState2", 0);

  // Reopening while still cost-blocked preserves partial bytes too.
  download->set_start_hr(DO_E_BLOCKED_BY_COST_TRANSFER_POLICY);
  scoped_refptr<DeliveryOptimizationDownloader> downloader2 =
      MakeDownloader(successor, /*allow_updates_on_metered_connection=*/false);
  base::test::TestFuture<CrxDownloader::Result> done2;
  downloader2->StartDownloadFromUrl(
      partial_url, kTestSha256Hash, base::DoNothing(),
      done2.GetCallback<const CrxDownloader::Result&>());
  const CrxDownloader::Result result2 = done2.Get();
  EXPECT_EQ(result2.error, std::to_underlying(CrxDownloaderError::CANCELLED));
  EXPECT_EQ(result2.extra_code1, DO_E_BLOCKED_BY_COST_TRANSFER_POLICY);
  ASSERT_EQ(downloader2->download_metrics().size(), 1u);
  EXPECT_EQ(downloader2->download_metrics()[0].error,
            static_cast<int>(DO_E_BLOCKED_BY_COST_TRANSFER_POLICY));
  EXPECT_EQ(downloader2->download_metrics()[0].extra_code1, 0);
  EXPECT_EQ(download->abort_count(), 0);
  EXPECT_TRUE(base::DirectoryExists(local_path.DirName()));
  EXPECT_TRUE(successor->urls().empty());

  // Once unblocked, reopening resumes the existing download.
  download->set_start_hr(S_OK);
  scoped_refptr<DeliveryOptimizationDownloader> downloader3 =
      MakeDownloader(successor, /*allow_updates_on_metered_connection=*/false);
  base::test::TestFuture<CrxDownloader::Result> done3;
  CancelCallback cancel3 =
      StartAndWaitForTimer(downloader3.get(), partial_url, done3);
  EXPECT_EQ(do_manager_->create_download_calls(), 1);
  EXPECT_EQ(download->resume_start_count(), 2);
  std::move(cancel3).Run(CancelMode::kDeletePartialDownload);
  ASSERT_TRUE(done3.Wait());

  // Cost-blocked pauses with zero transferred bytes clean up the empty entry.
  scoped_refptr<DeliveryOptimizationDownloader> downloader4 =
      MakeDownloader(successor, /*allow_updates_on_metered_connection=*/false);
  base::test::TestFuture<CrxDownloader::Result> done4;
  StartAndWaitForTimer(downloader4.get(),
                       GURL("https://example.com/cost_empty.crx3"), done4);
  ASSERT_EQ(do_manager_->downloads().size(), 2u);
  Microsoft::WRL::ComPtr<FakeDoDownload> empty_download =
      do_manager_->downloads().back();
  empty_download->set_status({.BytesTotal = 1000,
                              .BytesTransferred = 0,
                              .State = DODownloadState_Paused,
                              .Error = DO_E_BLOCKED_BY_CELLULAR_POLICY});

  task_environment_.FastForwardBy(base::Seconds(5));
  const CrxDownloader::Result result4 = done4.Get();
  EXPECT_EQ(result4.error, std::to_underlying(CrxDownloaderError::CANCELLED));
  EXPECT_EQ(result4.extra_code1, DO_E_BLOCKED_BY_CELLULAR_POLICY);
  ASSERT_EQ(downloader4->download_metrics().size(), 1u);
  EXPECT_EQ(downloader4->download_metrics()[0].error,
            static_cast<int>(DO_E_BLOCKED_BY_CELLULAR_POLICY));
  EXPECT_EQ(downloader4->download_metrics()[0].extra_code1, 0);
  EXPECT_EQ(empty_download->abort_count(), 1);
  EXPECT_FALSE(base::DirectoryExists(empty_download->local_path().DirName()));
  EXPECT_TRUE(successor->urls().empty());

  // Live cost-blocked pause with mismatched `BytesTotal` cleans up the
  // unusable entry instead of keeping it.
  {
    scoped_refptr<DeliveryOptimizationDownloader> downloader_live =
        MakeDownloader(successor,
                       /*allow_updates_on_metered_connection=*/false);
    base::test::TestFuture<CrxDownloader::Result> done_live;
    StartAndWaitForTimer(downloader_live.get(),
                         GURL("https://example.com/cost_mismatch_live.crx3"),
                         done_live, /*expected_size=*/1000);
    Microsoft::WRL::ComPtr<FakeDoDownload> mismatched_live =
        do_manager_->downloads().back();
    mismatched_live->set_status(
        {.BytesTotal = 2000,
         .BytesTransferred = 500,
         .State = DODownloadState_Paused,
         .Error = DO_E_BLOCKED_BY_COST_TRANSFER_POLICY});

    task_environment_.FastForwardBy(base::Seconds(5));
    const CrxDownloader::Result result_live = done_live.Get();
    EXPECT_EQ(result_live.error,
              std::to_underlying(CrxDownloaderError::CANCELLED));
    EXPECT_EQ(result_live.extra_code1, DO_E_BLOCKED_BY_COST_TRANSFER_POLICY);
    EXPECT_EQ(mismatched_live->abort_count(), 1);
    EXPECT_FALSE(
        base::DirectoryExists(mismatched_live->local_path().DirName()));
    EXPECT_TRUE(successor->urls().empty());
  }

  auto seed_mismatched_cost_blocked = [&](const GURL& url) {
    scoped_refptr<DeliveryOptimizationDownloader> seed_downloader =
        MakeDownloader(nullptr, /*allow_updates_on_metered_connection=*/false);
    base::test::TestFuture<CrxDownloader::Result> seed_done;
    CancelCallback seed_cancel = StartAndWaitForTimer(
        seed_downloader.get(), url, seed_done, /*expected_size=*/-1);
    std::move(seed_cancel).Run(CancelMode::kKeepPartialDownload);
    EXPECT_TRUE(seed_done.Wait());
    Microsoft::WRL::ComPtr<FakeDoDownload> seeded =
        do_manager_->downloads().back();
    seeded->set_status({.BytesTotal = 2000,
                        .BytesTransferred = 500,
                        .State = DODownloadState_Paused,
                        .Error = DO_E_BLOCKED_BY_COST_TRANSFER_POLICY});
    return seeded;
  };

  // Reopening a pre-existing cost-blocked + size-mismatched download while
  // `Start(nullptr)` is still cost-blocked cleans it up without fallback.
  {
    Microsoft::WRL::ComPtr<FakeDoDownload> mismatched =
        seed_mismatched_cost_blocked(
            GURL("https://example.com/cost_mismatch_reopen_blocked.crx3"));
    mismatched->set_start_hr(DO_E_BLOCKED_BY_COST_TRANSFER_POLICY);

    scoped_refptr<DeliveryOptimizationDownloader> downloader_blocked =
        MakeDownloader(successor,
                       /*allow_updates_on_metered_connection=*/false);
    base::test::TestFuture<CrxDownloader::Result> done_blocked;
    downloader_blocked->StartDownloadFromUrl(
        GURL("https://example.com/cost_mismatch_reopen_blocked.crx3"),
        kTestSha256Hash, base::DoNothing(),
        done_blocked.GetCallback<const CrxDownloader::Result&>(),
        /*expected_size=*/1000);
    const CrxDownloader::Result result_blocked = done_blocked.Get();
    EXPECT_EQ(result_blocked.error,
              std::to_underlying(CrxDownloaderError::CANCELLED));
    EXPECT_EQ(result_blocked.extra_code1, DO_E_BLOCKED_BY_COST_TRANSFER_POLICY);
    EXPECT_EQ(mismatched->resume_start_count(), 1);
    EXPECT_EQ(mismatched->abort_count(), 1);
    EXPECT_FALSE(base::DirectoryExists(mismatched->local_path().DirName()));
    EXPECT_TRUE(successor->urls().empty());
    histograms.ExpectTotalCount(
        "UpdateClient.DeliveryOptimization.FinalDownloadState2", 0);
  }

  // Reopening a pre-existing cost-blocked + size-mismatched download once
  // unblocked resumes it, cleans it up on `DO_SIZE_MISMATCH`, and falls back
  // to the successor.
  {
    const GURL unblocked_url(
        "https://example.com/cost_mismatch_reopen_unblocked.crx3");
    Microsoft::WRL::ComPtr<FakeDoDownload> mismatched =
        seed_mismatched_cost_blocked(unblocked_url);

    scoped_refptr<DeliveryOptimizationDownloader> downloader_unblocked =
        MakeDownloader(successor, /*allow_updates_on_metered_connection=*/true);
    base::test::TestFuture<CrxDownloader::Result> done_unblocked;
    StartAndWaitForTimer(downloader_unblocked.get(), unblocked_url,
                         done_unblocked, /*expected_size=*/1000);
    task_environment_.FastForwardBy(base::Seconds(5));
    ASSERT_TRUE(done_unblocked.Wait());
    EXPECT_EQ(mismatched->resume_start_count(), 1);
    EXPECT_EQ(mismatched->abort_count(), 1);
    EXPECT_FALSE(base::DirectoryExists(mismatched->local_path().DirName()));
    EXPECT_EQ(successor->urls(), std::vector<GURL>{unblocked_url});
    const std::vector<CrxDownloader::DownloadMetrics> metrics =
        downloader_unblocked->download_metrics();
    ASSERT_EQ(metrics.size(), 2u);
    EXPECT_EQ(metrics[0].downloader,
              CrxDownloader::DownloadMetrics::kDeliveryOptimization);
    EXPECT_EQ(metrics[0].error,
              MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF,
                           CrxDownloaderError::DO_SIZE_MISMATCH));
    histograms.ExpectTotalCount(
        "UpdateClient.DeliveryOptimization.FinalDownloadState2", 1);
  }
}

// Verifies cost-blocked `Aborted` states clean up without fallback and
// cost-blocked periodic `Start(nullptr)` resumes fail fast while keeping
// partial progress.
TEST_F(DeliveryOptimizationDownloaderWinMockTest,
       CostBlockedOnAbortedAndPausedResumeFailsFast) {
  base::HistogramTester histograms;
  auto successor = base::MakeRefCounted<RecordingDownloader>();

  // Cost-blocked `Aborted` cleans up the unresumable entry and skips fallback.
  {
    scoped_refptr<DeliveryOptimizationDownloader> downloader = MakeDownloader(
        successor, /*allow_updates_on_metered_connection=*/false);
    base::test::TestFuture<CrxDownloader::Result> done;
    StartAndWaitForTimer(downloader.get(),
                         GURL("https://example.com/cost_aborted.crx3"), done);
    ASSERT_EQ(do_manager_->downloads().size(), 1u);
    Microsoft::WRL::ComPtr<FakeDoDownload> download =
        do_manager_->downloads().back();
    const base::FilePath local_path = download->local_path();
    download->set_status({.BytesTotal = 1000,
                          .BytesTransferred = 500,
                          .State = DODownloadState_Aborted,
                          .Error = DO_E_BLOCKED_BY_COST_TRANSFER_POLICY});

    task_environment_.FastForwardBy(base::Seconds(5));
    const CrxDownloader::Result result = done.Get();
    EXPECT_EQ(result.error, std::to_underlying(CrxDownloaderError::CANCELLED));
    EXPECT_EQ(result.extra_code1, DO_E_BLOCKED_BY_COST_TRANSFER_POLICY);
    ASSERT_EQ(downloader->download_metrics().size(), 1u);
    EXPECT_EQ(downloader->download_metrics()[0].error,
              static_cast<int>(DO_E_BLOCKED_BY_COST_TRANSFER_POLICY));
    EXPECT_EQ(downloader->download_metrics()[0].extra_code1, 0);
    EXPECT_EQ(download->abort_count(), 1);
    EXPECT_FALSE(base::DirectoryExists(local_path.DirName()));
    EXPECT_TRUE(successor->urls().empty());
  }

  // Cost-blocked `Start(nullptr)` during periodic paused resume fails fast and
  // keeps partial progress.
  {
    scoped_refptr<DeliveryOptimizationDownloader> downloader = MakeDownloader(
        successor, /*allow_updates_on_metered_connection=*/false);
    base::test::TestFuture<CrxDownloader::Result> done;
    StartAndWaitForTimer(downloader.get(),
                         GURL("https://example.com/cost_resume_paused.crx3"),
                         done);
    ASSERT_EQ(do_manager_->downloads().size(), 2u);
    Microsoft::WRL::ComPtr<FakeDoDownload> download =
        do_manager_->downloads().back();
    const base::FilePath local_path = download->local_path();
    download->set_status({.BytesTotal = 1000,
                          .BytesTransferred = 500,
                          .State = DODownloadState_Paused,
                          .Error = DO_E_BLOCKED_BY_NO_NETWORK});
    download->set_start_hr(DO_E_BLOCKED_BY_COST_TRANSFER_POLICY);

    task_environment_.AdvanceClock(base::Minutes(2));
    task_environment_.FastForwardBy(base::Seconds(5));
    const CrxDownloader::Result result = done.Get();
    EXPECT_EQ(result.error, std::to_underlying(CrxDownloaderError::CANCELLED));
    EXPECT_EQ(result.extra_code1, DO_E_BLOCKED_BY_COST_TRANSFER_POLICY);
    ASSERT_EQ(downloader->download_metrics().size(), 1u);
    EXPECT_EQ(downloader->download_metrics()[0].error,
              static_cast<int>(DO_E_BLOCKED_BY_COST_TRANSFER_POLICY));
    EXPECT_EQ(downloader->download_metrics()[0].extra_code1, 0);
    EXPECT_EQ(download->abort_count(), 0);
    EXPECT_EQ(download->pause_count(), 0);
    EXPECT_EQ(download->resume_start_count(), 1);
    EXPECT_TRUE(base::DirectoryExists(local_path.DirName()));
    EXPECT_TRUE(successor->urls().empty());
  }

  histograms.ExpectTotalCount(
      "UpdateClient.DeliveryOptimization.FinalDownloadState2", 0);
}

}  // namespace update_client
