// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_UPDATE_CLIENT_NET_RESUMABLE_FILE_WRITER_H_
#define COMPONENTS_UPDATE_CLIENT_NET_RESUMABLE_FILE_WRITER_H_

#include <stdint.h>

#include <string>

#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/sequence_checker.h"
#include "components/update_client/network.h"

namespace update_client {

// Writes or appends downloaded response bytes to a file on a single blocking
// sequence. Not thread-safe; all calls must run on the same sequence.
//
// Call at most one of `OpenForAppend()` or `OpenForTruncate()` (or
// `VerifyFileLength()` alone), then zero or more `WriteChunk()` calls, then
// `FlushAndClose()`. After an error occurs, every later call returns that
// error.
class ResumableFileWriter {
 public:
  enum class CloseReason {
    kSuccess,
    kRequestFailed,
  };

  explicit ResumableFileWriter(base::FilePath file_path);
  ResumableFileWriter(const ResumableFileWriter&) = delete;
  ResumableFileWriter& operator=(const ResumableFileWriter&) = delete;
  ~ResumableFileWriter();

  // Opens the existing file for reading and writing (without following symlinks
  // on POSIX), verifies it is not a directory (`net::ERR_ACCESS_DENIED`) and
  // its length equals `expected_offset` (`net::ERR_INVALID_RESPONSE` on
  // mismatch), and seeks to `expected_offset`. Rejects negative
  // `expected_offset` with `net::ERR_INVALID_ARGUMENT` and invalid state calls
  // with `net::ERR_UNEXPECTED`. On failure, latches the error with
  // `invalidate_partial_file` set.
  NetworkFetcher::ResumableDownloadResult OpenForAppend(
      int64_t expected_offset);

  // Creates or truncates the file for writing (without following symlinks on
  // POSIX). Rejects invalid state calls with `net::ERR_UNEXPECTED`. On failure,
  // latches the error with `invalidate_partial_file` set (and `is_disk_full` on
  // `net::ERR_FILE_NO_SPACE`).
  NetworkFetcher::ResumableDownloadResult OpenForTruncate();

  // Verifies the existing file is not a directory (`net::ERR_ACCESS_DENIED`)
  // and its length equals `expected_offset` (`net::ERR_INVALID_RESPONSE` on
  // mismatch) without leaving the file open for `WriteChunk()` (without
  // following symlinks on POSIX). Rejects negative `expected_offset` with
  // `net::ERR_INVALID_ARGUMENT` and invalid state calls with
  // `net::ERR_UNEXPECTED`. On failure, latches the error with
  // `invalidate_partial_file` set.
  NetworkFetcher::ResumableDownloadResult VerifyFileLength(
      int64_t expected_offset);

  // Appends `data` at the current position and returns cumulative bytes
  // written by this writer in `content_size`. Requires a prior successful
  // `OpenForAppend()` or `OpenForTruncate()`, else latches
  // `net::ERR_UNEXPECTED` with `invalidate_partial_file` set. On write error,
  // closes the file and latches the error, setting `invalidate_partial_file` on
  // an I/O error or `net::ERR_FILE_NO_SPACE`, and `is_disk_full` on
  // `net::ERR_FILE_NO_SPACE`.
  NetworkFetcher::ResumableDownloadResult WriteChunk(std::string data);

  // Flushes and closes the file, returning any latched or flush error and the
  // cumulative bytes written in `content_size`. Deletes the file if opened
  // with `OpenForTruncate()`, 0 bytes were written, and `close_reason` is
  // `CloseReason::kRequestFailed` or an error occurred. Idempotent after
  // closing.
  NetworkFetcher::ResumableDownloadResult FlushAndClose(
      CloseReason close_reason);

 private:
  enum class State {
    kUnopened,
    kOpen,
    kClosed,
  };

  bool EnsureCanOpen();

  const base::FilePath file_path_;
  base::File file_;
  // Becomes `kOpen` when `OpenForAppend()` or `OpenForTruncate()` succeeds and
  // stays `kOpen` until `FlushAndClose()`, even if an error closes `file_`
  // first.
  State state_ = State::kUnopened;
  // Meaningful only while `state_ == State::kOpen`; true if `OpenForAppend()`
  // opened the file.
  bool is_append_ = false;
  int64_t bytes_written_ = 0;
  // First latched error; `net_error == net::OK` means no error has occurred.
  NetworkFetcher::ResumableDownloadResult error_outcome_;
  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace update_client

#endif  // COMPONENTS_UPDATE_CLIENT_NET_RESUMABLE_FILE_WRITER_H_
