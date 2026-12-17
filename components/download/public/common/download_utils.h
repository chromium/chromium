// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_DOWNLOAD_PUBLIC_COMMON_DOWNLOAD_UTILS_H_
#define COMPONENTS_DOWNLOAD_PUBLIC_COMMON_DOWNLOAD_UTILS_H_

#include <stddef.h>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "components/download/database/download_db_entry.h"
#include "components/download/database/in_progress/download_entry.h"
#include "components/download/public/common/download_export.h"
#include "components/download/public/common/download_interrupt_reasons.h"
#include "components/download/public/common/download_item.h"
#include "components/download/public/common/resume_mode.h"
#include "net/base/net_errors.h"
#include "net/cert/cert_status_flags.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/mojom/url_response_head.mojom-forward.h"
#include "url/gurl.h"

namespace net {
class HttpRequestHeaders;
}

namespace network {
struct ResourceRequest;
}

namespace download {
class DownloadItemImpl;
class DownloadUrlParameters;
struct DownloadCreateInfo;
struct DownloadSaveInfo;

// Used to check if the URL is safe. For most cases, this is
// ChildProcessSecurityPolicy::CanRequestURL.
using URLSecurityPolicy =
    base::RepeatingCallback<bool(int /* render_process_id */, const GURL& url)>;

// Handle the url request completion status and return the interrupt reasons.
// |cert_status| is ignored if error_code is not net::ERR_ABORTED.
// |is_served_from_service_worker| reinterprets a net::ERR_ABORTED completion as
// a resumable network failure rather than a user cancellation (see the function
// body for rationale).
COMPONENTS_DOWNLOAD_EXPORT DownloadInterruptReason
HandleRequestCompletionStatus(net::Error error_code,
                              bool has_strong_validators,
                              net::CertStatus cert_status,
                              bool is_partial_request,
                              DownloadInterruptReason abort_reason,
                              bool is_served_from_service_worker);

// Parse the HTTP server response code.
// If |fetch_error_body| is true, most of HTTP response codes will be accepted
// as successful response.
COMPONENTS_DOWNLOAD_EXPORT DownloadInterruptReason
HandleSuccessfulServerResponse(const net::HttpResponseHeaders& http_headers,
                               DownloadSaveInfo* save_info,
                               bool fetch_error_body);

// Parse response headers and update |create_info| accordingly.
COMPONENTS_DOWNLOAD_EXPORT void HandleResponseHeaders(
    const net::HttpResponseHeaders* headers,
    DownloadCreateInfo* create_info);

// Create a ResourceRequest from |params|.
COMPONENTS_DOWNLOAD_EXPORT std::unique_ptr<network::ResourceRequest>
CreateResourceRequest(DownloadUrlParameters* params);

// Gets LoadFlags from |params|.
COMPONENTS_DOWNLOAD_EXPORT int GetLoadFlags(DownloadUrlParameters* params,
                                            bool has_upload_data);

// Gets addtional request headers from |params|.
COMPONENTS_DOWNLOAD_EXPORT std::unique_ptr<net::HttpRequestHeaders>
GetAdditionalRequestHeaders(DownloadUrlParameters* params);

// Helper functions for DownloadItem -> DownloadDBEntry for DownloadDB.
COMPONENTS_DOWNLOAD_EXPORT DownloadDBEntry
CreateDownloadDBEntryFromItem(const DownloadItemImpl& item);

// Helper function to convert DownloadDBEntry to DownloadEntry.
// TODO(qinmin): remove this function after DownloadEntry is deprecated.
COMPONENTS_DOWNLOAD_EXPORT std::unique_ptr<DownloadEntry>
CreateDownloadEntryFromDownloadDBEntry(std::optional<DownloadDBEntry> entry);

COMPONENTS_DOWNLOAD_EXPORT uint64_t GetUniqueDownloadId();

// Given the interrupt reason, and whether restart and user action are required,
// determine the final ResomeMode.
COMPONENTS_DOWNLOAD_EXPORT ResumeMode
GetDownloadResumeMode(const GURL& url,
                      DownloadInterruptReason reason,
                      bool restart_required,
                      bool user_action_required);

// Check if a download is in terminal state given its url, state and interrupt
// reason.
COMPONENTS_DOWNLOAD_EXPORT bool IsDownloadDone(
    const GURL& url,
    DownloadItem::DownloadState state,
    DownloadInterruptReason reason);

COMPONENTS_DOWNLOAD_EXPORT bool DeleteDownloadedFile(
    const base::FilePath& path);

// Rename downloaded file |from_path| to a new |display_name|.
COMPONENTS_DOWNLOAD_EXPORT DownloadItem::DownloadRenameResult
RenameDownloadedFile(const base::FilePath& from_path,
                     const base::FilePath& display_name);

// Callback to be invoked when DetermineLocalPath() completes. The argument
// `file_path` should be the determined local path. It should be non-empty
// on success.
// On Android, `file_path` could be a content Uri (e.g. content://media/1234).
// In such cases, `file_name` is the provider-resolved display name for
// `file_path` (e.g. test.apk), falling back to `virtual_path.BaseName()` only
// when `virtual_path` was not already a content Uri, or empty when
// `virtual_path` was already a content Uri and provider lookup failed
// (implementations must not synthesize a fallback from
// `download->GetFileNameToReportUser()` or `file_path.BaseName()`;
// provider-returned DISPLAY_NAME values pass through verbatim).
// If `file_path` is not a content Uri, `file_name` may be empty and should be
// ignored.
using LocalPathCallback =
    base::OnceCallback<void(const base::FilePath& file_path,
                            const base::FilePath& file_name)>;

// If |virtual_path| is not a local path, should return a possibly temporary
// local path to use for storing the downloaded file. If |virtual_path| is
// already local, then it should return the same path. |callback| should be
// invoked to return the path.
COMPONENTS_DOWNLOAD_EXPORT
void DetermineLocalPath(DownloadItem* download,
                        const base::FilePath& virtual_path,
                        LocalPathCallback callback);

#if BUILDFLAG(IS_ANDROID)
// Determine the file path for the save package file given the `suggested_path`.
COMPONENTS_DOWNLOAD_EXPORT
void DetermineSavePackagePath(const GURL& url,
                              const base::FilePath& suggested_path,
                              LocalPathCallback callback);

using DisplayNames = std::unique_ptr<
    std::map<std::string /*content URI*/, base::FilePath /* display name*/>>;
using GetDisplayNamesCallback = base::OnceCallback<void(DisplayNames)>;

// Gets the display names for the given `content_uris` and runs `callback`.
COMPONENTS_DOWNLOAD_EXPORT
void GetDisplayNamesForDownloads(std::vector<base::FilePath> content_uris,
                                 GetDisplayNamesCallback callback);
#endif

// Finch parameter key value for number of bytes used for content validation
// during resumption.
constexpr char kDownloadContentValidationLengthFinchKey[] =
    "download_validation_length";

// Get the number of bytes to validate from finch configuration.
int64_t GetDownloadValidationLengthConfig();

// Finch parameter key value for the time to delete expired downloads in days.
constexpr char kOverwrittenDownloadDeleteTimeFinchKey[] =
    "overwritten_download_delete_days";

// Finch parameter key value for the buffer size to write to the download file.
constexpr char kDownloadFileBufferSizeFinchKey[] = "download_file_buffer_size";

// Returns the time to delete expired downloads.
COMPONENTS_DOWNLOAD_EXPORT base::TimeDelta GetExpiredDownloadDeleteTime();

// Returns the time in days to delete download that is overwritten by others.
COMPONENTS_DOWNLOAD_EXPORT base::TimeDelta GetOverwrittenDownloadDeleteTime();

// Returns the size of the file buffer that reads data from the data pipe.
COMPONENTS_DOWNLOAD_EXPORT size_t GetDownloadFileBufferSize();

// Utility function to determine whether an interrupted download should be
// auto-resumable.
COMPONENTS_DOWNLOAD_EXPORT
bool IsInterruptedDownloadAutoResumable(download::DownloadItem* download_item,
                                        int auto_resumption_size_limit);

// Utility method to determine whether the response head contains
// content-disposition: attachment.
COMPONENTS_DOWNLOAD_EXPORT
bool IsContentDispositionAttachmentInHead(
    const network::mojom::URLResponseHead& response_head);

// Truncates large `data:` URLs in the URL chain to save memory. If the `data:`
// url is base64 encoded, ensures the truncated URL is a valid
// (strictly-decodable) URL.
COMPONENTS_DOWNLOAD_EXPORT bool TruncateDataUrlAtTheEndIfNeeded(GURL& url);

COMPONENTS_DOWNLOAD_EXPORT bool TruncateDataUrlAtTheEndIfNeeded(
    std::vector<GURL>* url_chain);

// Sanitizes a persisted `danger_type` loaded from `DOWNLOAD_DB` or History:
// resets unknown/deprecated enum values (including out-of-range values) and
// pre-validated danger types on incomplete downloads to
// `DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS`.
COMPONENTS_DOWNLOAD_EXPORT DownloadDangerType
SanitizePersistedDownloadDangerType(DownloadDangerType danger_type,
                                    DownloadItem::DownloadState state);

// Validates persisted `received_slices` for strictly positive, non-overlapping,
// overflow-safe byte ranges summing to `received_bytes`.
COMPONENTS_DOWNLOAD_EXPORT bool AreReceivedSlicesValid(
    const std::vector<DownloadItem::ReceivedSlice>& slices,
    int64_t received_bytes);

// Returns true if a persisted `path` is safe to adopt for an incomplete
// download. Empty paths and (on Android) content URIs are allowed. Otherwise
// `path` must be absolute, contain no parent references or NULs, optionally end
// in `.crdownload`, and when `allowed_dir` is provided, lie inside
// `*allowed_dir` (failing closed if `*allowed_dir` is empty).
COMPONENTS_DOWNLOAD_EXPORT bool IsValidPersistedDownloadPath(
    const base::FilePath& path,
    const std::optional<base::FilePath>& allowed_dir,
    bool require_crdownload_extension);

// Returns true if `candidate_headers` represents a compatible HTTP 206 partial
// resume continuation (Content-Range starting after byte 0) of a 2xx
// `initial_headers` response. Returns false if `initial_headers` is not 2xx,
// `candidate_headers` is not a valid 206 continuation, `candidate_headers`
// drops or changes Access-Control-Allow-Origin or
// Access-Control-Allow-Credentials present on `initial_headers`, or presents a
// conflicting ETag or Last-Modified validator.
COMPONENTS_DOWNLOAD_EXPORT bool IsCompatiblePartialResumeContinuation(
    const net::HttpResponseHeaders& initial_headers,
    const net::HttpResponseHeaders& candidate_headers);

}  // namespace download

#endif  // COMPONENTS_DOWNLOAD_PUBLIC_COMMON_DOWNLOAD_UTILS_H_
