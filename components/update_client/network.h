// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_UPDATE_CLIENT_NETWORK_H_
#define COMPONENTS_UPDATE_CLIENT_NETWORK_H_

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>

#include "base/containers/flat_map.h"
#include "base/functional/callback_forward.h"
#include "base/memory/ref_counted.h"

class GURL;

namespace base {
class FilePath;
}  // namespace base

namespace update_client {

class NetworkFetcher {
 public:
  // If the request does not have an X-Retry-After header, implementations
  // should pass -1 for |xheader_retry_after_sec|.
  using PostRequestCompleteCallback =
      base::OnceCallback<void(std::optional<std::string> response_body,
                              int net_error,
                              const std::string& header_etag,
                              const std::string& header_x_cup_server_proof,
                              const std::string& header_set_cookie,
                              int64_t xheader_retry_after_sec)>;
  using DownloadToFileCompleteCallback =
      base::OnceCallback<void(int net_error, int64_t content_size)>;

  // The result of `DownloadToFileResumable()`.
  struct ResumableDownloadResult {
    // A net error code; `net::OK` (0) on success.
    int net_error = 0;

    // Bytes written by this call, excluding prior file contents. To resume,
    // read the next `initial_offset` from the file's size on disk.
    int64_t content_size = 0;

    // True if the caller must delete the partial file instead of resuming from
    // it.
    bool invalidate_partial_file = false;

    // True if a write or flush failed because the disk is full.
    bool is_disk_full = false;
  };

  using DownloadToFileResumableCompleteCallback =
      base::OnceCallback<void(ResumableDownloadResult result)>;

  // `content_length` is -1 if the value is not known.
  using ResponseStartedCallback =
      base::RepeatingCallback<void(int response_code, int64_t content_length)>;

  // `current` is the number of bytes received thus far.
  using ProgressCallback = base::RepeatingCallback<void(int64_t current)>;

  // The ECSDA signature of the POST response, if signing has been used. Two
  // headers are used for redundancy purposes. The value of the
  // `X-Cup-Server-Proof` is preferred.
  static constexpr char kHeaderEtag[] = "ETag";
  static constexpr char kHeaderXCupServerProof[] = "X-Cup-Server-Proof";

  // Number of seconds to wait before trying to do a subsequent update check.
  // Only the values retrieved over HTTPS are trusted. The server uses the
  // optional X-Retry-After header to indicate that the current request should
  // not be attempted again.
  static constexpr char kHeaderXRetryAfter[] = "X-Retry-After";

  // The HTTP cookie headers. These aren't used by the Omaha update protocol but
  // are necessary for other uses of `NetworkFetcher`.
  static constexpr char kHeaderCookie[] = "Cookie";
  static constexpr char kHeaderSetCookie[] = "Set-Cookie";

  virtual ~NetworkFetcher() = default;

  virtual void PostRequest(
      const GURL& url,
      const std::string& post_data,
      const std::string& content_type,
      const base::flat_map<std::string, std::string>& post_additional_headers,
      ResponseStartedCallback response_started_callback,
      ProgressCallback progress_callback,
      PostRequestCompleteCallback post_request_complete_callback) = 0;

  // Downloads `url` to `file_path`. `download_to_file_complete_callback` is
  // run exactly once, when the download succeeds, fails, or is cancelled; a
  // cancelled download completes with net::ERR_ABORTED. Returns a closure that
  // cancels the download. Running it after the download has completed is a
  // no-op.
  virtual base::OnceClosure DownloadToFile(
      const GURL& url,
      const base::FilePath& file_path,
      ResponseStartedCallback response_started_callback,
      ProgressCallback progress_callback,
      DownloadToFileCompleteCallback download_to_file_complete_callback) = 0;

  // Downloads `url` to `file_path`, appending after `initial_offset` bytes if
  // the server honors the range, or rewriting from the start on HTTP 200.
  //
  // `initial_offset` must be non-negative (enforced by `CHECK`); if positive
  // and the file's size on disk does not match `initial_offset`, the download
  // fails with `invalidate_partial_file` set. `response_started_callback`'s
  // `content_length` is the response body length for this request (the
  // remaining range length on HTTP 206, or -1 if unknown). `progress_callback`
  // and `ResumableDownloadResult::content_size` count only bytes written by
  // this call; read the next `initial_offset` from the file's size on disk when
  // resuming. `complete_callback` runs once; cancellation completes with
  // `net::ERR_ABORTED` and keeps bytes written so far (deleting an empty new
  // file).
  //
  // Returns a closure that cancels the download; running it after completion is
  // a no-op. Do not start another download on this fetcher or to `file_path`
  // until `complete_callback` runs. The default implementation ignores
  // `initial_offset`, delegates to `DownloadToFile()`, and sets
  // `invalidate_partial_file` on failure or cancellation instead of keeping
  // partial bytes.
  virtual base::OnceClosure DownloadToFileResumable(
      const GURL& url,
      const base::FilePath& file_path,
      int64_t initial_offset,
      ResponseStartedCallback response_started_callback,
      ProgressCallback progress_callback,
      DownloadToFileResumableCompleteCallback complete_callback);

 protected:
  NetworkFetcher() = default;
};

class NetworkFetcherFactory
    : public base::RefCountedThreadSafe<NetworkFetcherFactory> {
 public:
  // Returns a new fetcher, or null if creating one fails.
  virtual std::unique_ptr<NetworkFetcher> Create() const = 0;

 protected:
  friend class base::RefCountedThreadSafe<NetworkFetcherFactory>;
  virtual ~NetworkFetcherFactory() = default;
};

}  // namespace update_client

#endif  // COMPONENTS_UPDATE_CLIENT_NETWORK_H_
