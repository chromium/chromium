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

#include <algorithm>
#include <atomic>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/sequence_checker.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/threading/scoped_thread_priority.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/pass_key.h"
#include "base/win/com_init_util.h"
#include "base/win/scoped_variant.h"
#include "components/update_client/cancellation.h"
#include "components/update_client/crx_downloader.h"
#include "components/update_client/task_traits.h"
#include "components/update_client/update_client_errors.h"
#include "components/update_client/utils.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "url/gurl.h"

// The class DeliveryOptimizationDownloader in this module is an adapter
// between the CrxDownloader interface and the Windows Delivery Optimization
// (DO) service interfaces. It is modeled after the BITS-based
// BackgroundDownloader in background_downloader_win.cc, and is meant to be
// chained ahead of it: DO -> BITS -> URL fetcher.
//
// The interface exposed on the CrxDownloader code runs on the main sequence,
// while the DO specific code runs in a separate sequence bound to a COM
// apartment. For every url to download, a DO download is created, unless there
// is already an existing download for that url, in which case, the downloader
// connects to it. Once a download is associated with the url, the code looks
// for changes in the DO download state. The checks are triggered by a timer.
// A DO download contains just one file. On metered-network cancellation or
// clean Chrome shutdown (best-effort), `DeliveryOptimizationDownloader`
// pauses the DO download and keeps its partial state for a later launch to
// reopen and resume, purging stale downloads after a few days; if `Pause()`
// does not run before exit, the download may finish in the background.
//
// The download state machine implemented by DO is:
//
// clang-format off
//
//  Created --(Start)--> Transferring ---> Transferred --(Finalize)--> Finalized
//     |                  ^    |     |
//     |         (Start)  |    V     |
//     |                  +-Paused   |
//     |                       |     | (Abort / fatal error)
//     +-----------------------+-----+------------------------------> Aborted
//
// clang-format on
//
// The download is created in the "Created" state. Once |Start| is called, DO
// begins transferring the bytes and moves the download to the "Transferred"
// state after the file has been transferred. When calling |Finalize| for a
// download, the file is made available to the caller, and the download is
// moved to the "Finalized" state.
// At any point, the download can be aborted, in which case, the download is
// moved to the "Aborted" state and removed from the DO queue. Unlike BITS, DO
// does not have a separate "transient error" state: transient errors move the
// download to "Paused" with the error available from the download status, and
// non-recoverable errors move the download to "Aborted".
// If a download makes no progress for a programmable timeout, DO aborts it.
//
// In addition to how DO is managing the life time of the download, there are a
// couple of special cases defined by the DeliveryOptimizationDownloader.
// First, after a 5xx response, or a 429 response whose status DO exposes, the
// downloader ends the download without retrying it, to avoid overloading the
// servers, and does not hand the url to the successor. The downloader also
// ends the download after another 4xx response (except 408, which stays on
// the resume path), an unmapped HTTP status (`HTTP_E_STATUS_UNEXPECTED` or
// `HTTP_E_STATUS_UNEXPECTED_CLIENT_ERROR` before any bytes are transferred,
// including 429 when DO does not expose the status code), or a response DO
// cannot size or transfer (for example, one without Content-Length or Range
// support, or a total size differing from the expected payload size). In these
// cases, it hands the url to the successor, whose request may succeed.
// Second, there is a simple mechanism to detect stuck downloads (including
// shorter timeouts for zero-byte transferring stalls), and allow the rest of
// the code to move on to trying other urls or trying other components.
// Third, if DO is not available on the host (the COM class is not registered,
// the service is disabled by policy, or access is denied), the download fails
// fast and is handed over to the successor in the chain.
// Last, before creating a new download, the downloads which can no longer be
// completed are removed from the DO queue, and, at most once a day, the
// downloads older than a few days are proactively cleaned up.

namespace update_client {

BASE_FEATURE(kDeliveryOptimizationDownloader,
             base::FEATURE_DISABLED_BY_DEFAULT);

namespace {

// All downloads created by this module have a specific display name so they
// can be found at run-time or by using system administration tools.
constexpr wchar_t kDownloadName[] = L"Chrome Component Updater";

// File name used for the downloaded file when the url does not have one.
constexpr wchar_t kDefaultDownloadFilename[] = L"download";

// Minimum delay between two attempts to resume a download which has been
// paused by DO after a transient error.
constexpr int kMinimumRetryDelayMin = 1;

// How long to wait for stuck downloads. Stuck downloads could be created but
// not started, paused for too long, or could not be connecting for any reason.
constexpr int kDownloadStuckTimeoutMin = 15;

// How long DO waits before giving up on a download that has not made any
// progress.
constexpr int kNoProgressTimeoutDays = 1;

// How often the downloads which were started but not completed for any reason
// are cleaned up. Reasons for downloads to be left behind include browser
// restarts, system restarts, etc. Also, the check to purge stale downloads only
// happens at most once a day.
constexpr int kPurgeStaleDownloadsAfterDays = 3;
constexpr int kPurgeStaleDownloadsIntervalBetweenChecksDays = 1;

// Number of maximum DO downloads this downloader can create and queue up.
constexpr int kMaxQueuedDownloads = 10;

// Prefix used for naming the temporary directories for downloads.
constexpr base::FilePath::CharType kDownloadDirectoryPrefix[] =
    FILE_PATH_LITERAL("_chrome_DO_");
constexpr base::FilePath::CharType kDownloadDirectoryPrefixMatcher[] =
    FILE_PATH_LITERAL("_chrome_DO_*");

// Returns true if `error` is a DO-specific incompatibility where the url
// should always be handed off to the successor rather than marked handled.
bool IsDoIncompatibilityError(HRESULT error) {
  return error == MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF,
                               CrxDownloaderError::DO_SIZE_MISMATCH);
}

// Returns the HTTP status encoded in `error`, else in `extended_error`, else
// in `download`'s `DODownloadProperty_HttpStatusCode` if either error is
// HTTP-related, or 0 if none has one. `download` may be null.
int GetDownloadHttpStatus(IDODownload* download,
                          HRESULT error,
                          HRESULT extended_error) {
  if (const int http_status =
          DeliveryOptimizationDownloader::GetHttpStatusFromHresult(error)) {
    return http_status;
  }
  if (const int http_status =
          DeliveryOptimizationDownloader::GetHttpStatusFromHresult(
              extended_error)) {
    return http_status;
  }
  if (download &&
      (DeliveryOptimizationDownloader::IsHttpRelatedError(error) ||
       DeliveryOptimizationDownloader::IsHttpRelatedError(extended_error))) {
    base::win::ScopedVariant status;
    if (SUCCEEDED(download->GetProperty(DODownloadProperty_HttpStatusCode,
                                        status.Receive())) &&
        status.type() == VT_UI4 && V_UI4(status.ptr()) != 0) {
      return static_cast<int>(V_UI4(status.ptr()));
    }
  }
  return 0;
}

HRESULT SetDownloadProperty(IDODownload* download,
                            DODownloadProperty property,
                            const base::win::ScopedVariant& value) {
  const HRESULT hr = download->SetProperty(property, value.ptr());
  VLOG_IF(1, FAILED(hr)) << "Failed to set DO download property " << property
                         << ": " << absl::StreamFormat("%#x", hr);
  return hr;
}

bool IsCostPolicyBlockedError(HRESULT error) {
  return error == DO_E_BLOCKED_BY_COST_TRANSFER_POLICY ||
         error == DO_E_BLOCKED_BY_CELLULAR_POLICY;
}

HRESULT GetCostPolicyBlockedError(HRESULT error,
                                  HRESULT extended_error = S_OK) {
  if (IsCostPolicyBlockedError(error)) {
    return error;
  }
  if (IsCostPolicyBlockedError(extended_error)) {
    return extended_error;
  }
  return S_OK;
}

// Returns a string property of the download, such as its uri or local path.
HRESULT GetDownloadStringProperty(IDODownload* download,
                                  DODownloadProperty property,
                                  std::wstring* value) {
  if (!download) {
    return E_FAIL;
  }
  base::win::ScopedVariant var;
  HRESULT hr = download->GetProperty(property, var.Receive());
  if (FAILED(hr)) {
    return hr;
  }
  if (var.type() != VT_BSTR) {
    return E_UNEXPECTED;
  }
  const BSTR bstr = V_BSTR(var.ptr());
  value->assign(bstr ? bstr : L"", bstr ? ::SysStringLen(bstr) : 0);
  return S_OK;
}

HRESULT GetDownloadLocalPath(IDODownload* download,
                             base::FilePath* local_path) {
  std::wstring path;
  const HRESULT hr =
      GetDownloadStringProperty(download, DODownloadProperty_LocalPath, &path);
  if (FAILED(hr)) {
    return hr;
  }
  *local_path = base::FilePath(path);
  return S_OK;
}

HRESULT GetDownloadStatus(IDODownload* download, DO_DOWNLOAD_STATUS* status) {
  *status = {};
  if (!download) {
    return E_FAIL;
  }
  return download->GetStatus(status);
}

// Finds the component updater downloads matching the given predicate.
// Returns S_OK if the function has found at least one download, returns
// S_FALSE if no download was found, and it returns an error otherwise.
// The enumeration is scoped to the downloads which have the display name used
// by this module. DO only enumerates downloads created by the same caller.
template <class Predicate>
HRESULT FindDownloadsIf(
    Predicate pred,
    IDOManager* do_manager,
    std::vector<Microsoft::WRL::ComPtr<IDODownload>>* downloads) {
  const DO_DOWNLOAD_ENUM_CATEGORY category = {
      .Property = DODownloadProperty_DisplayName, .Value = kDownloadName};

  Microsoft::WRL::ComPtr<IEnumUnknown> enum_downloads;
  HRESULT hr = do_manager->EnumDownloads(&category, &enum_downloads);
  // DO reports an empty queue as an error instead of returning an empty
  // enumerator, which is the common case on a machine where this module has
  // never downloaded anything.
  if (hr == DO_E_NO_DOWNLOADS) {
    return S_FALSE;
  }
  if (FAILED(hr)) {
    return hr;
  }
  if (!enum_downloads) {
    return S_FALSE;
  }

  for (;;) {
    Microsoft::WRL::ComPtr<IUnknown> unknown;
    ULONG fetched = 0;
    if (enum_downloads->Next(1, &unknown, &fetched) != S_OK || !unknown) {
      break;
    }
    Microsoft::WRL::ComPtr<IDODownload> download;
    if (SUCCEEDED(unknown.As(&download)) && download && pred(download.Get())) {
      downloads->push_back(download);
    }
  }

  return downloads->empty() ? S_FALSE : S_OK;
}

bool DownloadUrlEqualPredicate(IDODownload* download, const GURL& url) {
  std::wstring uri;
  return SUCCEEDED(GetDownloadStringProperty(download, DODownloadProperty_Uri,
                                             &uri)) &&
         url == GURL(base::WideToUTF8(uri));
}

// Returns true if the download has a local path and the directory which is
// supposed to contain the downloaded file still exists.
bool HasDownloadDirectory(IDODownload* download, base::FilePath* local_path) {
  return SUCCEEDED(GetDownloadLocalPath(download, local_path)) &&
         !local_path->empty() && base::DirectoryExists(local_path->DirName());
}

// Returns true if the download can never be completed by this module and its
// file can be safely removed: its status can't be retrieved, it has been
// aborted (for instance, by DO in the background after a fatal error or after
// the no-progress timeout expired), or the temporary directory which is
// supposed to contain the downloaded file is gone.
//
// Finalized downloads are not considered unusable. Finalizing a download hands
// its file over to the caller, which may still be verifying or unpacking it,
// possibly from a different instance of this class. Such downloads are only
// removed by the age-based stale download sweep.
//
// When the function returns false, |local_path|, if provided, receives the
// path of the downloaded file.
bool IsDownloadUnusable(IDODownload* download,
                        base::FilePath* local_path = nullptr) {
  DO_DOWNLOAD_STATUS status = {};
  if (FAILED(GetDownloadStatus(download, &status)) ||
      status.State == DODownloadState_Aborted) {
    return true;
  }
  base::FilePath path;
  if (!HasDownloadDirectory(download, &path)) {
    return true;
  }
  if (local_path) {
    *local_path = path;
  }
  return false;
}

// DO does not expose the creation time of a download. The age of a download
// is approximated by the creation time of the temporary directory this module
// creates for each download. Unusable downloads are considered stale as well,
// irrespective of their age. Finalized downloads are only removed here, once
// they are old enough that their file can't be in use anymore.
bool DownloadOlderThanDaysPredicate(IDODownload* download, int num_days) {
  base::FilePath local_path;
  base::File::Info info;
  if (IsDownloadUnusable(download, &local_path) ||
      !base::GetFileInfo(local_path.DirName(), &info)) {
    return true;
  }
  return info.creation_time + base::Days(num_days) < base::Time::Now();
}

// The DO state of a download at the time this downloader stops handling it.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(DeliveryOptimizationFinalDownloadState)
enum class FinalDownloadState {
  // No DO download object exists: DO was unavailable, the queue was full, or
  // creating or starting the download failed.
  kNoDownload = 0,
  kCreated = 1,
  kTransferring = 2,
  kTransferred = 3,
  kFinalized = 4,
  kAborted = 5,
  kPaused = 6,
  kUnknown = 7,
  kMaxValue = kUnknown,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/others/enums.xml:DeliveryOptimizationFinalDownloadState)

void RecordFinalDownloadState(
    bool has_download,
    const std::optional<DO_DOWNLOAD_STATUS>& last_status) {
  FinalDownloadState state = FinalDownloadState::kNoDownload;
  if (has_download) {
    if (!last_status) {
      state = FinalDownloadState::kUnknown;
    } else {
      switch (last_status->State) {
        case DODownloadState_Created:
          state = FinalDownloadState::kCreated;
          break;
        case DODownloadState_Transferring:
          state = FinalDownloadState::kTransferring;
          break;
        case DODownloadState_Transferred:
          state = FinalDownloadState::kTransferred;
          break;
        case DODownloadState_Finalized:
          state = FinalDownloadState::kFinalized;
          break;
        case DODownloadState_Aborted:
          state = FinalDownloadState::kAborted;
          break;
        case DODownloadState_Paused:
          state = FinalDownloadState::kPaused;
          break;
        default:
          state = FinalDownloadState::kUnknown;
          break;
      }
    }
  }
  base::UmaHistogramEnumeration(
      "UpdateClient.DeliveryOptimization.FinalDownloadState2", state);
}

// Allows the DO service to impersonate the caller on calls made through
// `proxy`. DO creates and writes the download file on behalf of the caller,
// which requires an impersonation level of at least RPC_C_IMP_LEVEL_IMPERSONATE
// on the proxy. The process-wide default established by COM when the process
// does not call CoInitializeSecurity, as the browser does not, is
// RPC_C_IMP_LEVEL_IDENTIFY, with which IDODownload::Start fails with
// HRESULT_FROM_WIN32(ERROR_DIRECTORY).
HRESULT SetImpersonateProxyBlanket(IUnknown* proxy) {
  const HRESULT hr = ::CoSetProxyBlanket(
      proxy, RPC_C_AUTHN_DEFAULT, RPC_C_AUTHZ_DEFAULT, COLE_DEFAULT_PRINCIPAL,
      RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr,
      EOAC_DYNAMIC_CLOAKING);
  VLOG_IF(1, FAILED(hr)) << "CoSetProxyBlanket failed: "
                         << absl::StreamFormat("%#x", hr);
  return hr;
}

// Creates an instance of the DO manager. Fails with REGDB_E_CLASSNOTREG on
// hosts where Delivery Optimization is not available.
HRESULT CreateDeliveryOptimizationManager(
    Microsoft::WRL::ComPtr<IDOManager>* do_manager) {
  Microsoft::WRL::ComPtr<IDOManager> local_do_manager;
  HRESULT hr;
  {
    // CoCreateInstance may acquire the loader lock to load a library. Doing it
    // at background priority can cause a priority inversion with the main
    // thread, perceived as a hang by the user.
    // SCOPED_MAY_LOAD_LIBRARY_AT_BACKGROUND_PRIORITY() mitigates this problem
    // by boosting the thread's priority. See crbug.com/1295941.
    SCOPED_MAY_LOAD_LIBRARY_AT_BACKGROUND_PRIORITY();
    hr = ::CoCreateInstance(__uuidof(DeliveryOptimization), nullptr,
                            CLSCTX_LOCAL_SERVER,
                            IID_PPV_ARGS(&local_do_manager));
  }
  base::UmaHistogramSparse(
      "UpdateClient.DeliveryOptimization.ManagerCreateResult2", hr);

  if (FAILED(hr)) {
    VLOG(1) << "Delivery Optimization is not available: "
            << absl::StreamFormat("%#x", hr);
    return hr;
  }
  hr = SetImpersonateProxyBlanket(local_do_manager.Get());
  if (FAILED(hr)) {
    return hr;
  }
  *do_manager = local_do_manager;
  return S_OK;
}

void CleanupDownload(IDODownload* download) {
  if (!download) {
    return;
  }

  // Get the file path associated with this download before aborting it.
  // Aborting removes the download from the DO queue right away, so it is safer
  // to get the path first.
  base::FilePath local_path;
  const bool has_path = SUCCEEDED(GetDownloadLocalPath(download, &local_path));

  // Aborting a finalized download fails with DO_E_INVALID_STATE, since the
  // download is already in a final state; in that case, only the downloaded
  // file and its directory are removed below.
  download->Abort();

  // DO may report an empty local path, and an empty path must not be deleted
  // since its parent directory resolves to the current directory.
  if (has_path && !local_path.empty()) {
    DeleteFileAndEmptyParentDirectory(local_path);
  }
}

// Removes the downloads which can never be completed from the DO queue, so
// that they do not count toward the limit of queued downloads. Unlike the
// stale download sweep, this clean up is not throttled since it only looks at
// the downloads already in the queue, which are few.
void CleanupUnusableDownloads(IDOManager* do_manager) {
  std::vector<Microsoft::WRL::ComPtr<IDODownload>> downloads;
  FindDownloadsIf(
      [](IDODownload* download) { return IsDownloadUnusable(download); },
      do_manager, &downloads);
  for (const auto& download : downloads) {
    CleanupDownload(download.Get());
  }
}

void CheckIsMta() {
  CHECK_EQ(base::win::GetComApartmentTypeForThread(),
           base::win::ComApartmentType::MTA);
}

// Holds the COM proxies of a destroyed `DeliveryOptimizationDownloader` until
// they are released on its `com_task_runner_`.
struct ComObjects {
  Microsoft::WRL::ComPtr<IDOManager> do_manager;
  // Declared after `do_manager` so that it is released first.
  Microsoft::WRL::ComPtr<IDODownload> download;
};

// Pauses `download` so a later attempt can resume it, or leaves/cleans up
// terminal states; `status` is null if unavailable.
void PauseOrCleanupForKeepPartial(IDODownload* download,
                                  const DO_DOWNLOAD_STATUS* status) {
  if (!download) {
    return;
  }
  if (status && (status->State == DODownloadState_Transferred ||
                 status->State == DODownloadState_Paused ||
                 status->State == DODownloadState_Finalized)) {
    // Leave as-is: `QueueDownload()` reopens `Transferred`/`Paused`, and a
    // `Finalized` file may still be in use by another caller.
    return;
  }
  if (status && status->State == DODownloadState_Aborted) {
    CleanupDownload(download);
    return;
  }
  // Keep the download paused so a later download of the same URL reopens and
  // resumes it.
  const HRESULT hr = download->Pause();
  if (FAILED(hr)) {
    VLOG(1) << "Failed to pause DO download: " << absl::StreamFormat("%#x", hr);
    DO_DOWNLOAD_STATUS post_status = {};
    if (FAILED(GetDownloadStatus(download, &post_status)) ||
        (post_status.State != DODownloadState_Transferred &&
         post_status.State != DODownloadState_Paused &&
         post_status.State != DODownloadState_Finalized)) {
      CleanupDownload(download);
    }
  }
}

// Starts a fresh download or resumes a reopened download (`reopened_status` is
// non-null when reopened).
HRESULT StartQueuedDownload(IDODownload* download,
                            const DO_DOWNLOAD_STATUS* reopened_status,
                            int64_t expected_size) {
  if (!reopened_status) {
    // A new download must be started with an empty ranges structure, which
    // requests the entire file.
    DO_DOWNLOAD_RANGES_INFO ranges = {};
    return download->Start(&ranges);
  }
  switch (reopened_status->State) {
    case DODownloadState_Created: {
      // The existing download has never been started, so it is started from
      // scratch; DO rejects resuming a download in this state.
      DO_DOWNLOAD_RANGES_INFO ranges = {};
      return download->Start(&ranges);
    }
    case DODownloadState_Transferring:
    case DODownloadState_Transferred:
      // The download is making progress or only needs to be finalized.
      // Leave it alone.
      return S_OK;
    case DODownloadState_Paused: {
      // Always resume cost-blocked paused downloads so DO re-evaluates the
      // current network's cost policy instead of leaving a stale cost error
      // for `OnStatePaused()`.
      if (FAILED(GetCostPolicyBlockedError(reopened_status->Error,
                                           reopened_status->ExtendedError))) {
        return download->Start(nullptr);
      }
      // Don't force a retry of a download paused on a non-retryable error
      // or with an unexpected total size. `OnStatePaused()` ends the
      // download without retrying it, consistent with downloads that
      // encounter the error while being polled.
      int64_t downloaded_bytes = -1;
      int64_t total_bytes = -1;
      DeliveryOptimizationDownloader::GetDownloadByteCount(
          *reopened_status, &downloaded_bytes, &total_bytes);
      if (!DeliveryOptimizationDownloader::IsUnexpectedTotalSize(
              total_bytes, expected_size)) {
        const int http_status = GetDownloadHttpStatus(
            download, reopened_status->Error, reopened_status->ExtendedError);
        if (!DeliveryOptimizationDownloader::IsNonRetryablePausedError(
                reopened_status->Error, reopened_status->ExtendedError,
                http_status, reopened_status->BytesTransferred)) {
          return download->Start(nullptr);
        }
      }
      return S_OK;
    }
    default:
      return download->Start(nullptr);
  }
}

}  // namespace

DeliveryOptimizationDownloader::DeliveryOptimizationDownloader(
    scoped_refptr<CrxDownloader> successor,
    const std::string& prod_id,
    bool allow_updates_on_metered_connection)
    : DeliveryOptimizationDownloader(
          std::move(successor),
          prod_id,
          allow_updates_on_metered_connection,
          base::BindRepeating(&CreateDeliveryOptimizationManager),
          base::BindRepeating(&SetImpersonateProxyBlanket)) {}

DeliveryOptimizationDownloader::DeliveryOptimizationDownloader(
    base::PassKey<DeliveryOptimizationDownloaderWinMockTest>,
    scoped_refptr<CrxDownloader> successor,
    const std::string& prod_id,
    bool allow_updates_on_metered_connection,
    DeliveryOptimizationManagerFactory do_manager_factory,
    ProxyBlanketSetter proxy_blanket_setter)
    : DeliveryOptimizationDownloader(std::move(successor),
                                     prod_id,
                                     allow_updates_on_metered_connection,
                                     std::move(do_manager_factory),
                                     std::move(proxy_blanket_setter)) {}

DeliveryOptimizationDownloader::DeliveryOptimizationDownloader(
    scoped_refptr<CrxDownloader> successor,
    const std::string& prod_id,
    bool allow_updates_on_metered_connection,
    DeliveryOptimizationManagerFactory do_manager_factory,
    ProxyBlanketSetter proxy_blanket_setter)
    : CrxDownloader(std::move(successor)),
      com_task_runner_(base::ThreadPool::CreateSequencedTaskRunner(
          kTaskTraitsBackgroundDownloader)),
      prod_id_(base::UTF8ToWide(prod_id)),
      allow_updates_on_metered_connection_(allow_updates_on_metered_connection),
      do_manager_factory_(std::move(do_manager_factory)),
      proxy_blanket_setter_(std::move(proxy_blanket_setter)) {
  DETACH_FROM_SEQUENCE(com_sequence_checker_);
}

DeliveryOptimizationDownloader::~DeliveryOptimizationDownloader() {
  DETACH_FROM_SEQUENCE(com_sequence_checker_);
  if (download_ || do_manager_) {
    // `download_` and `do_manager_` are MTA COM proxies bound to
    // `com_task_runner_`. Delete them on that sequence (or intentionally leak
    // them via `DeleteSoon()` if the thread pool has already shut down) rather
    // than calling `IUnknown::Release()` on a non-MTA thread or after COM
    // teardown.
    com_task_runner_->DeleteSoon(
        FROM_HERE,
        base::WrapUnique(new ComObjects{.do_manager = std::move(do_manager_),
                                        .download = std::move(download_)}));
  }
}

// static
int DeliveryOptimizationDownloader::GetHttpStatusFromHresult(HRESULT error) {
  // DO's own error codes (DO_E_*, facility 0xD0) are different from the BITS
  // error codes (BG_E_*), but both services surface HTTP failures using the
  // HTTP_E_STATUS_* codes from winerror.h, which have the high word equal to
  // 0x8019 (FACILITY_HTTP) and the low word equal to the HTTP status code. The
  // upper bound is 599 rather than the last standard status code, so that any
  // 5xx code is classified as a server error by |IsHttpServerError|.
  static constexpr int kHttpStatusFirst = 100;  // Continue.
  static constexpr int kHttpStatusLast = 599;   // Last 5xx code.
  bool is_valid = HIWORD(error) == 0x8019 &&
                  LOWORD(error) >= kHttpStatusFirst &&
                  LOWORD(error) <= kHttpStatusLast;
  return is_valid ? LOWORD(error) : 0;
}

// static
HRESULT DeliveryOptimizationDownloader::GetDownloadError(
    const DO_DOWNLOAD_STATUS& status) {
  if (FAILED(status.Error)) {
    return status.Error;
  }
  if (FAILED(status.ExtendedError)) {
    return status.ExtendedError;
  }
  return S_OK;
}

// static
void DeliveryOptimizationDownloader::GetDownloadByteCount(
    const DO_DOWNLOAD_STATUS& status,
    int64_t* downloaded_bytes,
    int64_t* total_bytes) {
  *downloaded_bytes = -1;
  *total_bytes = -1;

  static constexpr uint64_t kMaxNumBytes =
      static_cast<uint64_t>(std::numeric_limits<int64_t>::max());
  if (status.BytesTransferred <= kMaxNumBytes) {
    *downloaded_bytes = status.BytesTransferred;
  }
  if (status.BytesTotal != 0 && status.BytesTotal <= kMaxNumBytes) {
    *total_bytes = status.BytesTotal;
  }
}

// static
bool DeliveryOptimizationDownloader::IsHttpRelatedError(HRESULT error) {
  if (FAILED(error) && HRESULT_FACILITY(error) == FACILITY_HTTP) {
    return true;
  }
  switch (error) {
    case WININET_E_HEADER_NOT_FOUND:
    case DO_E_HTTP_BLOCKSIZE_MISMATCH:
    case DO_E_INSUFFICIENT_RANGE_SUPPORT:
    case DO_E_FILE_SIZE_UNKNOWN_HTTP_200:
    case DO_E_FILE_SIZE_UNKNOWN_HTTP_206:
    case DO_E_FILE_SIZE_UNKNOWN_HTTP_2XX:
    case DO_E_UNEXPECTED_HTTP_STATUS_2XX:
      return true;
    default:
      return false;
  }
}

// static
bool DeliveryOptimizationDownloader::IsNonRetryablePausedError(
    HRESULT error,
    HRESULT extended_error,
    int http_status,
    uint64_t bytes_transferred) {
  if (SUCCEEDED(error) && SUCCEEDED(extended_error)) {
    return false;
  }
  // 408 is resumed like a transient error.
  static constexpr int kHttpStatusRequestTimeout = 408;
  if (http_status == kHttpStatusRequestTimeout) {
    return false;
  }
  if (IsHttpServerError(http_status) || IsHttpClientError(http_status)) {
    return true;
  }
  auto is_non_retryable_hresult = [bytes_transferred](HRESULT hr) {
    switch (hr) {
      // DO reports a status that has no specific `HTTP_E_STATUS_*` code, such
      // as 429, as one of the `HTTP_E_STATUS_UNEXPECTED*` codes below, and
      // leaves `DODownloadProperty_HttpStatusCode` unset when the initial HEAD
      // probe fails, so `http_status` can be 0 here. DO reports a 408 as
      // `HTTP_E_STATUS_REQUEST_TIMEOUT`, which this switch leaves retryable.
      // For the two non-server catch-all codes, fail fast only before any
      // bytes have arrived so a transient error mid-download keeps partial
      // progress.
      case HTTP_E_STATUS_UNEXPECTED:
      case HTTP_E_STATUS_UNEXPECTED_CLIENT_ERROR:
        return bytes_transferred == 0;
      case HTTP_E_STATUS_UNEXPECTED_SERVER_ERROR:
      case WININET_E_HEADER_NOT_FOUND:
      case DO_E_FILE_SIZE_UNKNOWN_HTTP_200:
      case DO_E_FILE_SIZE_UNKNOWN_HTTP_206:
      case DO_E_FILE_SIZE_UNKNOWN_HTTP_2XX:
      // DO classifies this as transient (e.g. 204), but failing fast lets the
      // successor try the url instead of waiting for the stuck timeout.
      case DO_E_UNEXPECTED_HTTP_STATUS_2XX:
      case DO_E_INSUFFICIENT_RANGE_SUPPORT:
        return true;
      default:
        return false;
    }
  };
  return is_non_retryable_hresult(error) ||
         is_non_retryable_hresult(extended_error);
}

// static
bool DeliveryOptimizationDownloader::IsDownloadHandled(HRESULT error,
                                                       HRESULT extended_error,
                                                       int http_status) {
  if (IsDoIncompatibilityError(error)) {
    return false;
  }
  // A 429 whose status DO reports marks the url as handled, like a 5xx.
  static constexpr int kHttpStatusTooManyRequests = 429;
  return SUCCEEDED(error) || IsHttpServerError(http_status) ||
         http_status == kHttpStatusTooManyRequests ||
         error == HTTP_E_STATUS_UNEXPECTED_SERVER_ERROR ||
         extended_error == HTTP_E_STATUS_UNEXPECTED_SERVER_ERROR;
}

// static
bool DeliveryOptimizationDownloader::IsUnexpectedTotalSize(
    int64_t total_bytes,
    int64_t expected_size) {
  return expected_size > 0 && total_bytes > 0 && total_bytes != expected_size;
}

// static
bool DeliveryOptimizationDownloader::IsZeroByteTransferringStuck(
    base::TimeTicks transferring_begin_time,
    base::TimeTicks now) {
  static constexpr base::TimeDelta kZeroByteTransferringStuckTimeout =
      base::Seconds(60);
  return !transferring_begin_time.is_null() &&
         transferring_begin_time + kZeroByteTransferringStuckTimeout < now;
}

void DeliveryOptimizationDownloader::StartTimer() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_attempt_cancelled_) {
    return;
  }
  static constexpr base::TimeDelta kMaxPollingInterval = base::Seconds(4);
  timer_ = std::make_unique<base::OneShotTimer>();
  timer_->Start(FROM_HERE, polling_interval_, this,
                &DeliveryOptimizationDownloader::OnTimer);
  polling_interval_ = std::min(polling_interval_ * 2, kMaxPollingInterval);
}

void DeliveryOptimizationDownloader::OnTimer() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  timer_ = nullptr;
  com_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&DeliveryOptimizationDownloader::OnDownloading, this));
}

CancelCallback DeliveryOptimizationDownloader::DoStartDownload(
    const GURL& url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  static constexpr base::TimeDelta kInitialPollingInterval = base::Seconds(1);
  polling_interval_ = kInitialPollingInterval;
  is_attempt_cancelled_ = false;
  cancel_requested_.store(false, std::memory_order_release);
  timer_.reset();
  com_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&DeliveryOptimizationDownloader::BeginDownload,
                                this, url, expected_size()));
  return base::BindOnce(&DeliveryOptimizationDownloader::Cancel, this);
}

void DeliveryOptimizationDownloader::Cancel(CancelMode mode) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_attempt_cancelled_) {
    return;
  }
  is_attempt_cancelled_ = true;
  cancel_requested_.store(true, std::memory_order_release);
  timer_.reset();
  com_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&DeliveryOptimizationDownloader::CancelOnComSequence, this,
                     mode, S_OK));
}

// Called one time when this class is asked to do a download.
void DeliveryOptimizationDownloader::BeginDownload(const GURL& url,
                                                   int64_t expected_size) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();

  // This function is called once for each url the downloader is asked to try,
  // so all per-download state is reset here, and not only the timestamps.
  expected_size_ = expected_size;
  is_com_attempt_active_ = true;
  download_start_time_ = base::TimeTicks::Now();
  job_stuck_begin_time_ = download_start_time_;
  last_resume_time_ = download_start_time_;
  stuck_baseline_bytes_ = 0;
  zero_byte_transferring_begin_time_ = base::TimeTicks();
  last_status_.reset();
  downloaded_bytes_ = -1;
  total_bytes_ = -1;
  response_.clear();

  if (cancel_requested_.load(std::memory_order_acquire)) {
    return;
  }

  HRESULT hr = BeginDownloadHelper(url);
  if (FAILED(hr)) {
    if (cancel_requested_.load(std::memory_order_acquire)) {
      return;
    }
    if (IsCostPolicyBlockedError(hr)) {
      CancelOnComSequence(CancelMode::kKeepPartialDownload, hr);
    } else {
      EndDownload(hr);
    }
    return;
  }

  VLOG(1) << "Starting Delivery Optimization download for: " << url.spec();

  main_task_runner()->PostTask(
      FROM_HERE,
      base::BindOnce(&DeliveryOptimizationDownloader::StartTimer, this));
}

// Creates or opens an existing DO download for the |url|.
HRESULT DeliveryOptimizationDownloader::BeginDownloadHelper(const GURL& url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();

  HRESULT hr = do_manager_factory_.Run(&do_manager_);
  if (FAILED(hr)) {
    return hr;
  }

  hr = QueueDownload(url, &download_);
  if (FAILED(hr)) {
    return hr;
  }

  return S_OK;
}

// Called any time the timer fires.
void DeliveryOptimizationDownloader::OnDownloading() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();

  if (!is_com_attempt_active_ ||
      cancel_requested_.load(std::memory_order_acquire)) {
    return;
  }

  DO_DOWNLOAD_STATUS status = {};
  HRESULT hr = GetDownloadStatus(download_.Get(), &status);
  if (cancel_requested_.load(std::memory_order_acquire)) {
    return;
  }
  if (FAILED(hr)) {
    VLOG(1) << "GetStatus failed: " << absl::StreamFormat("%#x", hr);
    EndDownload(hr);
    return;
  }
  VLOG(2) << "DO download status: State=" << status.State
          << ", BytesTransferred=" << status.BytesTransferred
          << ", BytesTotal=" << status.BytesTotal
          << absl::StreamFormat(", Error=%#x, ExtendedError=%#x", status.Error,
                                status.ExtendedError);
  RecordStatus(status);

  if (status.State != DODownloadState_Transferring) {
    zero_byte_transferring_begin_time_ = base::TimeTicks();
  }

  bool is_handled = false;
  switch (status.State) {
    case DODownloadState_Transferred:
      is_handled = OnStateTransferred();
      break;

    case DODownloadState_Aborted:
      is_handled = OnStateAborted(status);
      break;

    case DODownloadState_Finalized:
      is_handled = OnStateFinalized();
      break;

    case DODownloadState_Created:
      is_handled = OnStateCreated();
      break;

    case DODownloadState_Paused:
      is_handled = OnStatePaused(status);
      break;

    case DODownloadState_Transferring:
      is_handled = OnStateTransferring(status);
      break;

    default:
      is_handled = OnStateUnknown();
      break;
  }

  if (is_handled) {
    return;
  }

  main_task_runner()->PostTask(
      FROM_HERE,
      base::BindOnce(&DeliveryOptimizationDownloader::StartTimer, this));
}

// Completes the DO download, picks up the file path of the response, and
// notifies the CrxDownloader. Does nothing if the attempt has already ended or
// been cancelled. `http_status` is the HTTP status of the download, if the
// caller has already retrieved it, which avoids querying DO for it a second
// time.
void DeliveryOptimizationDownloader::EndDownload(
    HRESULT error,
    std::optional<int> http_status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();

  if (!is_com_attempt_active_ ||
      cancel_requested_.load(std::memory_order_acquire)) {
    return;
  }
  is_com_attempt_active_ = false;

  const uint64_t download_time_ms =
      ElapsedMillisecondsSince(download_start_time_);

  // The byte counts and errors are taken from |last_status_|, which is
  // recorded by |OnDownloading| before dispatching to the state handlers. It
  // is not refreshed here since a finalized download may no longer report its
  // byte counts, and since |download_| is null when the download could not be
  // started at all.

  const HRESULT extended_error =
      last_status_ ? last_status_->ExtendedError : S_OK;

  // Consider the url handled if it has been downloaded, or if the server failed
  // (5xx) or DO reported a 429 rate-limit status, so that no other downloader
  // adds to its load.
  if (FAILED(error) && !http_status && !IsDoIncompatibilityError(error)) {
    http_status = GetDownloadHttpStatus(download_.Get(), error, extended_error);
  }
  const bool is_handled =
      IsDownloadHandled(error, extended_error, http_status.value_or(0));

  RecordFinalDownloadState(download_ != nullptr, last_status_);

  if (FAILED(error)) {
    CleanupDownload(download_.Get());
  }

  download_ = nullptr;
  do_manager_ = nullptr;

  const int error_to_report = SUCCEEDED(error) ? 0 : error;
  const int extra_code1 =
      FAILED(error) && extended_error != error ? extended_error : 0;

  const DownloadMetrics download_metrics = {
      .url = url(),
      .downloader = DownloadMetrics::kDeliveryOptimization,
      .error = error_to_report,
      .extra_code1 = extra_code1,
      .downloaded_bytes = downloaded_bytes_,
      .total_bytes = total_bytes_,
      .download_time_ms = download_time_ms};

  Result result = {.error = error_to_report, .extra_code1 = extra_code1};
  if (!result.error) {
    result.response = response_;
  }
  main_task_runner()->PostTask(
      FROM_HERE,
      base::BindOnce(&DeliveryOptimizationDownloader::OnDownloadComplete, this,
                     is_handled, result, download_metrics));
}

void DeliveryOptimizationDownloader::CancelOnComSequence(CancelMode mode,
                                                         HRESULT cost_error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();

  if (!is_com_attempt_active_ ||
      (FAILED(cost_error) &&
       cancel_requested_.load(std::memory_order_acquire))) {
    return;
  }
  is_com_attempt_active_ = false;

  const uint64_t download_time_ms =
      ElapsedMillisecondsSince(download_start_time_);

  DO_DOWNLOAD_STATUS status = {};
  const bool has_status =
      download_ && SUCCEEDED(GetDownloadStatus(download_.Get(), &status));
  if (has_status) {
    RecordStatus(status);
  }

  if (!response_.empty()) {
    // This attempt finalized `download_` before yielding to cancellation;
    // finalized DO downloads cannot be reopened and no caller received
    // `response_`, so delete it regardless of `mode`.
    DeleteFileAndEmptyParentDirectory(response_);
    response_.clear();
  } else {
    switch (mode) {
      case CancelMode::kKeepPartialDownload:
        PauseOrCleanupForKeepPartial(download_.Get(),
                                     has_status ? &status : nullptr);
        break;
      case CancelMode::kDeletePartialDownload:
        if (!has_status || status.State != DODownloadState_Finalized) {
          CleanupDownload(download_.Get());
        }
        break;
    }
  }

  download_ = nullptr;
  do_manager_ = nullptr;

  const int cancelled_error = std::to_underlying(CrxDownloaderError::CANCELLED);
  const bool has_cost_error = FAILED(cost_error);
  const int extra = has_cost_error ? static_cast<int>(cost_error) : 0;
  const DownloadMetrics download_metrics = {
      .url = url(),
      .downloader = DownloadMetrics::kDeliveryOptimization,
      .error = has_cost_error ? extra : cancelled_error,
      .downloaded_bytes = downloaded_bytes_,
      .total_bytes = total_bytes_,
      .download_time_ms = download_time_ms};

  main_task_runner()->PostTask(
      FROM_HERE,
      base::BindOnce(&DeliveryOptimizationDownloader::OnDownloadComplete, this,
                     /*is_handled=*/true,
                     Result{.error = cancelled_error, .extra_code1 = extra},
                     download_metrics));
}

// Called when the DO download has been transferred successfully. Completes the
// download by finalizing it and making the download available to the caller.
bool DeliveryOptimizationDownloader::OnStateTransferred() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();
  EndDownload(CompleteDownload());
  return true;
}

// Called when the download has been aborted, either by DO after a
// non-recoverable error or by an external actor.
bool DeliveryOptimizationDownloader::OnStateAborted(
    const DO_DOWNLOAD_STATUS& status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();
  if (const HRESULT cost_error =
          GetCostPolicyBlockedError(status.Error, status.ExtendedError);
      FAILED(cost_error)) {
    CancelOnComSequence(CancelMode::kDeletePartialDownload, cost_error);
    return true;
  }
  const HRESULT error = GetDownloadError(status);
  EndDownload(FAILED(error) ? error : E_UNEXPECTED);
  return true;
}

// Called when the download was finalized by someone else. This notification is
// not seen in the current implementation but provided here as a defensive
// programming measure.
bool DeliveryOptimizationDownloader::OnStateFinalized() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();
  EndDownload(E_UNEXPECTED);
  return true;
}

bool DeliveryOptimizationDownloader::OnStateCreated() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();

  if (!IsStuck()) {
    return false;
  }

  // Terminate the download if it has not started transferring in a while.
  EndDownload(E_ABORT);
  return true;
}

// Called when DO reports a state this module does not know about, which could
// happen if a future version of DO extends the state machine. The download is
// given the benefit of the doubt for a while, then it is abandoned so that the
// successor in the chain gets a chance to download the file.
bool DeliveryOptimizationDownloader::OnStateUnknown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();

  if (!IsStuck()) {
    return false;
  }

  EndDownload(E_UNEXPECTED);
  return true;
}

// Called when the download has been paused by DO (on demand, due to cost
// policy, or after a transient error such as a network disconnect or server
// error).
bool DeliveryOptimizationDownloader::OnStatePaused(
    const DO_DOWNLOAD_STATUS& status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();

  int64_t downloaded_bytes = -1;
  int64_t total_bytes = -1;
  GetDownloadByteCount(status, &downloaded_bytes, &total_bytes);
  const bool unexpected_total_size =
      IsUnexpectedTotalSize(total_bytes, expected_size_);

  if (const HRESULT cost_error =
          GetCostPolicyBlockedError(status.Error, status.ExtendedError);
      FAILED(cost_error)) {
    CancelOnComSequence(downloaded_bytes_ > 0 && !unexpected_total_size
                            ? CancelMode::kKeepPartialDownload
                            : CancelMode::kDeletePartialDownload,
                        cost_error);
    return true;
  }

  const HRESULT error = GetDownloadError(status);
  const int http_status = GetDownloadHttpStatus(download_.Get(), status.Error,
                                                status.ExtendedError);
  if (cancel_requested_.load(std::memory_order_acquire)) {
    return true;
  }
  // `EndDownload()` lets the successors try the url unless the response was
  // a 5xx or a 429 whose status DO reported.
  if (IsNonRetryablePausedError(status.Error, status.ExtendedError, http_status,
                                status.BytesTransferred)) {
    EndDownload(error, http_status);
    return true;
  }

  if (unexpected_total_size) {
    VLOG(1) << "DO download paused with unexpected total size: " << total_bytes
            << ", expected: " << expected_size_;
    EndDownload(MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF,
                             CrxDownloaderError::DO_SIZE_MISMATCH));
    return true;
  }

  if (IsStuck()) {
    EndDownload(FAILED(error) ? error : E_ABORT);
    return true;
  }

  // Try to resume the download, but not more often than once per
  // |kMinimumRetryDelayMin|.
  const base::TimeTicks now = base::TimeTicks::Now();
  if (last_resume_time_ + base::Minutes(kMinimumRetryDelayMin) < now) {
    last_resume_time_ = now;
    const HRESULT hr = download_->Start(nullptr);
    if (cancel_requested_.load(std::memory_order_acquire)) {
      return true;
    }
    if (IsCostPolicyBlockedError(hr)) {
      CancelOnComSequence(downloaded_bytes_ > 0
                              ? CancelMode::kKeepPartialDownload
                              : CancelMode::kDeletePartialDownload,
                          hr);
      return true;
    }
  }

  return false;
}

bool DeliveryOptimizationDownloader::OnStateTransferring(
    const DO_DOWNLOAD_STATUS& status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();

  int64_t downloaded_bytes = -1;
  int64_t total_bytes = -1;
  GetDownloadByteCount(status, &downloaded_bytes, &total_bytes);

  if (IsUnexpectedTotalSize(total_bytes, expected_size_)) {
    VLOG(1) << "DO download transferring with unexpected total size: "
            << total_bytes << ", expected: " << expected_size_;
    EndDownload(MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF,
                             CrxDownloaderError::DO_SIZE_MISMATCH));
    return true;
  }

  // Unlike BITS, DO reports the transferring state as soon as the download is
  // started or resumed, before any bytes have been received. The baseline for
  // detecting a stuck download is therefore only reset when the number of
  // bytes transferred grows, so that a download stalled in this state, or one
  // cycling between the paused and transferring states, still times out.
  const base::TimeTicks now = base::TimeTicks::Now();
  if (downloaded_bytes > stuck_baseline_bytes_) {
    stuck_baseline_bytes_ = downloaded_bytes;
    job_stuck_begin_time_ = now;
    zero_byte_transferring_begin_time_ = base::TimeTicks();
  } else {
    if (stuck_baseline_bytes_ == 0 && total_bytes > 0) {
      if (zero_byte_transferring_begin_time_.is_null()) {
        zero_byte_transferring_begin_time_ = now;
      }
      if (IsZeroByteTransferringStuck(zero_byte_transferring_begin_time_,
                                      now)) {
        VLOG(1) << "DO download stalled at 0 bytes in transferring state";
        EndDownload(MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF,
                                 CrxDownloaderError::DO_ZERO_BYTE_TIMEOUT));
        return true;
      }
    }
    if (IsStuck()) {
      EndDownload(E_ABORT);
      return true;
    }
  }

  main_task_runner()->PostTask(
      FROM_HERE,
      base::BindOnce(&DeliveryOptimizationDownloader::OnDownloadProgress, this,
                     downloaded_bytes, total_bytes));
  return false;
}

HRESULT DeliveryOptimizationDownloader::QueueDownload(
    const GURL& url,
    Microsoft::WRL::ComPtr<IDODownload>* download) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();

  // Remove the downloads which can't be completed and some old downloads from
  // the DO queue before creating new ones, so that they do not count toward
  // the limit of queued downloads. The former is done every time, since DO
  // may abort downloads in the background, while the latter is throttled.
  CleanupUnusableDownloads(do_manager_.Get());
  CleanupStaleJobs();

  size_t num_downloads = std::numeric_limits<size_t>::max();
  HRESULT hr = GetDownloaderDownloadCount(&num_downloads);
  if (FAILED(hr)) {
    // Report the actual enumeration error rather than folding it into the
    // queue-full error, so that the cause is visible in telemetry.
    return hr;
  }
  if (num_downloads >= kMaxQueuedDownloads) {
    return MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF,
                        CrxDownloaderError::DO_TOO_MANY_DOWNLOADS);
  }

  Microsoft::WRL::ComPtr<IDODownload> local_download;
  bool is_reopened = false;
  DO_DOWNLOAD_STATUS status = {};
  hr = CreateAndConfigureDownload(url, local_download, is_reopened, status);
  if (FAILED(hr)) {
    return hr;
  }

  hr = StartQueuedDownload(local_download.Get(),
                           is_reopened ? &status : nullptr, expected_size_);
  if (FAILED(hr)) {
    VLOG(1) << "Failed to start DO download: " << absl::StreamFormat("%#x", hr);
    int64_t downloaded_bytes = -1;
    int64_t total_bytes = -1;
    if (is_reopened) {
      GetDownloadByteCount(status, &downloaded_bytes, &total_bytes);
    }
    if (is_reopened && IsCostPolicyBlockedError(hr) &&
        status.BytesTransferred > 0u &&
        !IsUnexpectedTotalSize(total_bytes, expected_size_)) {
      // Keep the paused partial download so a later attempt on an unmetered
      // network can resume it, and retain `download_` so a racing cancel can
      // still abort it.
      RecordStatus(status);
      *download = local_download;
    } else {
      DO_DOWNLOAD_STATUS post_status = {};
      if (!is_reopened ||
          FAILED(GetDownloadStatus(local_download.Get(), &post_status)) ||
          post_status.State != DODownloadState_Finalized) {
        CleanupDownload(local_download.Get());
      }
    }
    return hr;
  }

  *download = local_download;
  return S_OK;
}

HRESULT DeliveryOptimizationDownloader::CreateAndConfigureDownload(
    const GURL& url,
    Microsoft::WRL::ComPtr<IDODownload>& download,
    bool& is_reopened,
    DO_DOWNLOAD_STATUS& status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();

  for (int attempt = 0; attempt < 2; ++attempt) {
    Microsoft::WRL::ComPtr<IDODownload> local_download;
    HRESULT hr = CreateOrOpenDownload(url, &local_download);
    if (FAILED(hr)) {
      CleanupDownload(local_download.Get());
      return hr;
    }
    const bool reopened = (hr == S_FALSE);
    DO_DOWNLOAD_STATUS local_status = {};
    if (reopened) {
      hr = GetDownloadStatus(local_download.Get(), &local_status);
      if (SUCCEEDED(hr)) {
        if (local_status.State == DODownloadState_Finalized) {
          if (attempt == 0) {
            continue;
          }
          return DO_E_INVALID_STATE;
        }
        if (local_status.State == DODownloadState_Aborted) {
          CleanupDownload(local_download.Get());
          if (attempt == 0) {
            continue;
          }
          return DO_E_INVALID_STATE;
        }
        if (local_status.State != DODownloadState_Transferred) {
          hr = ConfigureDownloadCostPolicy(local_download.Get(),
                                           /*is_reopened=*/true);
          if (FAILED(hr)) {
            VLOG(1) << "Failed to update DO cost policy on reopened download: "
                    << absl::StreamFormat("%#x", hr);
            DO_DOWNLOAD_STATUS post_status = {};
            const bool has_post_status = SUCCEEDED(
                GetDownloadStatus(local_download.Get(), &post_status));
            if (has_post_status &&
                post_status.State == DODownloadState_Transferred) {
              local_status = post_status;
              hr = S_OK;
            } else {
              if (!has_post_status ||
                  post_status.State != DODownloadState_Finalized) {
                CleanupDownload(local_download.Get());
              }
              if (attempt == 0) {
                continue;
              }
              return hr;
            }
          }
        }
      }
    } else {
      hr = ConfigureDownloadCostPolicy(local_download.Get(),
                                       /*is_reopened=*/false);
    }
    if (FAILED(hr)) {
      CleanupDownload(local_download.Get());
      return hr;
    }
    download = std::move(local_download);
    is_reopened = reopened;
    status = local_status;
    return S_OK;
  }
  NOTREACHED();
}

HRESULT DeliveryOptimizationDownloader::CreateOrOpenDownload(
    const GURL& url,
    Microsoft::WRL::ComPtr<IDODownload>* download) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();

  std::vector<Microsoft::WRL::ComPtr<IDODownload>> downloads;
  HRESULT hr = FindDownloadsIf(
      [&url](IDODownload* download) {
        return DownloadUrlEqualPredicate(download, url);
      },
      do_manager_.Get(), &downloads);
  if (SUCCEEDED(hr) && !downloads.empty()) {
    for (const auto& existing : downloads) {
      // Aborted downloads can't be resumed, and downloads whose temporary
      // directory is gone can't be completed. Such downloads are normally
      // removed by |CleanupUnusableDownloads| before getting here, but DO may
      // change the state of a download at any time. Clean them up so that a
      // new download can be created below.
      if (IsDownloadUnusable(existing.Get())) {
        CleanupDownload(existing.Get());
        continue;
      }
      // A finalized download can't be resumed either, but its file may still
      // be in use by the caller it was handed over to, so it is left alone for
      // the stale download sweep, and a new download is created below.
      DO_DOWNLOAD_STATUS status = {};
      if (FAILED(GetDownloadStatus(existing.Get(), &status)) ||
          status.State == DODownloadState_Finalized) {
        continue;
      }
      hr = proxy_blanket_setter_.Run(existing.Get());
      if (FAILED(hr)) {
        return hr;
      }
      *download = existing;
      return S_FALSE;
    }
  }

  Microsoft::WRL::ComPtr<IDODownload> local_download;
  hr = do_manager_->CreateDownload(&local_download);
  if (FAILED(hr)) {
    VLOG(1) << "Failed to create DO download: "
            << absl::StreamFormat("%#x", hr);
    CleanupDownload(local_download.Get());
    return hr;
  }

  // The download object is a distinct proxy from the manager and needs its
  // own security blanket.
  hr = proxy_blanket_setter_.Run(local_download.Get());
  if (FAILED(hr)) {
    CleanupDownload(local_download.Get());
    return hr;
  }

  hr = InitializeNewDownload(local_download.Get(), url);
  if (FAILED(hr)) {
    CleanupDownload(local_download.Get());
    return hr;
  }

  *download = local_download;
  return S_OK;
}

HRESULT DeliveryOptimizationDownloader::InitializeNewDownload(
    IDODownload* download,
    const GURL& url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();

  base::FilePath tempdir;
  if (!base::CreateNewTempDirectory(
          base::StrCat({prod_id_, kDownloadDirectoryPrefix}), &tempdir)) {
    return E_FAIL;
  }

  // A url which ends in a slash has no file name, in which case a placeholder
  // name is used, so that the local path never refers to the temporary
  // directory itself.
  std::wstring filename(base::UTF8ToWide(url.ExtractFileName()));
  if (filename.empty()) {
    filename = kDefaultDownloadFilename;
  }
  const base::FilePath local_path = tempdir.Append(filename);
  VLOG(2) << "DO download local path: " << local_path;

  // The local path is set first: once it is set, |CleanupDownload| is able to
  // find and remove the temporary directory if initializing or starting the
  // download fails later on. If setting the local path itself fails, nothing
  // references the temporary directory, so it is removed here.
  HRESULT hr =
      SetDownloadProperty(download, DODownloadProperty_LocalPath,
                          base::win::ScopedVariant(local_path.value().c_str()));
  if (FAILED(hr)) {
    base::DeletePathRecursively(tempdir);
    return hr;
  }

  hr = SetDownloadProperty(download, DODownloadProperty_DisplayName,
                           base::win::ScopedVariant(kDownloadName));
  if (FAILED(hr)) {
    return hr;
  }

  hr = SetDownloadProperty(
      download, DODownloadProperty_Uri,
      base::win::ScopedVariant(base::UTF8ToWide(url.spec()).c_str()));
  if (FAILED(hr)) {
    return hr;
  }

  // Background priority, which is the DO default. Set explicitly for clarity.
  hr = SetDownloadProperty(download, DODownloadProperty_ForegroundPriority,
                           base::win::ScopedVariant(false));
  if (FAILED(hr)) {
    return hr;
  }

  // The property is a VT_UI4 number of seconds.
  base::win::ScopedVariant no_progress_timeout;
  no_progress_timeout.Set(base::checked_cast<uint32_t>(
      base::Days(kNoProgressTimeoutDays).InSeconds()));
  hr =
      SetDownloadProperty(download, DODownloadProperty_NoProgressTimeoutSeconds,
                          no_progress_timeout);
  if (FAILED(hr)) {
    return hr;
  }

  // Ask DO to persist the download across DO service and machine restarts so
  // in-flight or paused downloads survive until resumed or swept as stale. The
  // property is not available on older versions of DO, in which case the
  // failure is ignored and the download is merely not persisted. The property
  // is set directly rather than through `SetDownloadProperty()` so that the
  // expected failure is not logged.
  download->SetProperty(DODownloadProperty_NonVolatile,
                        base::win::ScopedVariant(true).ptr());

  return S_OK;
}

HRESULT DeliveryOptimizationDownloader::ConfigureDownloadCostPolicy(
    IDODownload* download,
    bool is_reopened) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();
  if (!download) {
    return E_POINTER;
  }
  if (allow_updates_on_metered_connection_ && !is_reopened) {
    return S_OK;
  }

  const uint32_t desired_policy = static_cast<uint32_t>(
      allow_updates_on_metered_connection_ ? DODownloadCostPolicy_Standard
                                           : DODownloadCostPolicy_Unrestricted);
  if (is_reopened) {
    base::win::ScopedVariant current_policy;
    const HRESULT get_hr = download->GetProperty(DODownloadProperty_CostPolicy,
                                                 current_policy.Receive());
    if (allow_updates_on_metered_connection_) {
      // Leave never-restricted (`E_NOT_SET`) or already-non-unrestricted
      // reopened downloads untouched.
      if (get_hr == E_NOT_SET ||
          (SUCCEEDED(get_hr) && current_policy.type() == VT_UI4 &&
           V_UI4(current_policy.ptr()) !=
               static_cast<uint32_t>(DODownloadCostPolicy_Unrestricted))) {
        return S_OK;
      }
    } else if (SUCCEEDED(get_hr) && current_policy.type() == VT_UI4 &&
               V_UI4(current_policy.ptr()) == desired_policy) {
      return S_OK;
    }
  }

  base::win::ScopedVariant cost_policy;
  cost_policy.Set(desired_policy);
  return SetDownloadProperty(download, DODownloadProperty_CostPolicy,
                             cost_policy);
}

bool DeliveryOptimizationDownloader::IsStuck() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();
  const base::TimeDelta stuck_timeout(base::Minutes(kDownloadStuckTimeoutMin));
  return job_stuck_begin_time_ + stuck_timeout < base::TimeTicks::Now();
}

void DeliveryOptimizationDownloader::RecordStatus(
    const DO_DOWNLOAD_STATUS& status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  last_status_ = status;

  // The byte counts only ever grow. A finalized or aborted download may report
  // zero byte counts, in which case the last known values are retained.
  int64_t downloaded_bytes = -1;
  int64_t total_bytes = -1;
  GetDownloadByteCount(status, &downloaded_bytes, &total_bytes);
  downloaded_bytes_ = std::max(downloaded_bytes_, downloaded_bytes);
  total_bytes_ = std::max(total_bytes_, total_bytes);
}

HRESULT DeliveryOptimizationDownloader::CompleteDownload() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();

  // Check the byte counts of the transferred download before finalizing it, so
  // that an incomplete or empty download is never finalized, and so that a
  // failure here leaves the download in a state which can still be aborted and
  // cleaned up. |last_status_| was recorded by |OnDownloading| just before
  // this call and is used instead of querying DO again; this also preserves
  // the byte counts, which a finalized download may no longer report.
  CHECK(last_status_);
  CHECK_EQ(last_status_->State, DODownloadState_Transferred);

  // The byte counts must match since the entire file was requested.
  if (last_status_->BytesTotal == 0 ||
      last_status_->BytesTotal != last_status_->BytesTransferred) {
    VLOG(1) << "Transferred download has inconsistent byte counts: "
            << last_status_->BytesTransferred << "/"
            << last_status_->BytesTotal;
    return E_UNEXPECTED;
  }

  int64_t downloaded_bytes = -1;
  int64_t total_bytes = -1;
  GetDownloadByteCount(*last_status_, &downloaded_bytes, &total_bytes);
  if (IsUnexpectedTotalSize(total_bytes, expected_size_)) {
    VLOG(1) << "Transferred DO download has unexpected total size: "
            << total_bytes << ", expected: " << expected_size_;
    return MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF,
                        CrxDownloaderError::DO_SIZE_MISMATCH);
  }

  base::FilePath local_path;
  HRESULT hr = GetDownloadLocalPath(download_.Get(), &local_path);
  if (FAILED(hr)) {
    VLOG(1) << "Failed to get DO download local path: "
            << absl::StreamFormat("%#x", hr);
    return hr;
  }
  if (local_path.empty()) {
    VLOG(1) << "DO download has no local path";
    return E_UNEXPECTED;
  }

  // A transferred download holds its content in the DO cache. The file at the
  // local path is only written when the download is finalized, so the file
  // can't be checked for before this call.
  if (cancel_requested_.load(std::memory_order_acquire)) {
    return E_ABORT;
  }
  hr = download_->Finalize();
  if (FAILED(hr)) {
    VLOG(1) << "Failed to finalize DO download: "
            << absl::StreamFormat("%#x", hr);
    return hr;
  }
  last_status_->State = DODownloadState_Finalized;
  if (!base::PathExists(local_path)) {
    VLOG(1) << "DO download file is missing after finalizing: " << local_path;
    return E_UNEXPECTED;
  }

  response_ = local_path;

  return S_OK;
}

HRESULT DeliveryOptimizationDownloader::GetDownloaderDownloadCount(
    size_t* num_downloads) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();
  CHECK(do_manager_);

  std::vector<Microsoft::WRL::ComPtr<IDODownload>> downloads;
  const HRESULT hr = FindDownloadsIf([](IDODownload*) { return true; },
                                     do_manager_.Get(), &downloads);
  if (FAILED(hr)) {
    return hr;
  }

  *num_downloads = downloads.size();
  return S_OK;
}

void DeliveryOptimizationDownloader::CleanupStaleJobs() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);
  CheckIsMta();
  CHECK(do_manager_);

  // The sweep is throttled process-wide. Each downloader instance runs on its
  // own COM sequence, so the shared state is guarded by a lock. The lock is
  // held only for the check-and-update of the timestamp, not for the sweep.
  {
    static base::NoDestructor<base::Lock> lock;
    static base::Time last_sweep;

    base::AutoLock auto_lock(*lock);
    const base::TimeDelta time_delta(
        base::Days(kPurgeStaleDownloadsIntervalBetweenChecksDays));
    const base::Time current_time(base::Time::Now());
    if (last_sweep + time_delta > current_time) {
      return;
    }
    last_sweep = current_time;
  }

  std::vector<Microsoft::WRL::ComPtr<IDODownload>> downloads;
  FindDownloadsIf(
      [](IDODownload* download) {
        return DownloadOlderThanDaysPredicate(download,
                                              kPurgeStaleDownloadsAfterDays);
      },
      do_manager_.Get(), &downloads);

  for (const auto& download : downloads) {
    CleanupDownload(download.Get());
  }

  CleanupStaleDownloads();
}

void DeliveryOptimizationDownloader::CleanupStaleDownloads() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(com_sequence_checker_);

  base::FilePath dir;
  if (!base::GetSecureTempDirectory(&dir)) {
    return;
  }
  CleanupDirectoriesOlderThan(
      dir, base::StrCat({prod_id_, kDownloadDirectoryPrefixMatcher}),
      base::Days(kPurgeStaleDownloadsAfterDays));
}

}  // namespace update_client
