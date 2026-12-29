// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/net/resumable_file_writer.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <limits>
#include <optional>
#include <string>
#include <utility>

#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/numerics/safe_conversions.h"
#include "base/sequence_checker.h"
#include "base/types/expected.h"
#include "components/update_client/network.h"
#include "net/base/net_errors.h"

namespace update_client {
namespace {

int FileErrorToNetError(base::File::Error error) {
  const int net_err = net::FileErrorToNetError(error);
  return net_err == net::OK ? net::ERR_FAILED : net_err;
}

base::expected<base::File, NetworkFetcher::ResumableDownloadResult>
OpenAndVerifyLength(const base::FilePath& file_path,
                    uint32_t flags,
                    int64_t expected_offset) {
  base::File file(file_path, flags);
  if (!file.IsValid()) {
    return base::unexpected(NetworkFetcher::ResumableDownloadResult{
        .net_error = FileErrorToNetError(file.error_details()),
        .invalidate_partial_file = true});
  }
  base::File::Info info;
  if (!file.GetInfo(&info)) {
    return base::unexpected(NetworkFetcher::ResumableDownloadResult{
        .net_error = FileErrorToNetError(base::File::GetLastFileError()),
        .invalidate_partial_file = true});
  }
  if (info.is_directory) {
    return base::unexpected(NetworkFetcher::ResumableDownloadResult{
        .net_error = net::ERR_ACCESS_DENIED, .invalidate_partial_file = true});
  }
  if (info.size != expected_offset) {
    return base::unexpected(NetworkFetcher::ResumableDownloadResult{
        .net_error = net::ERR_INVALID_RESPONSE,
        .invalidate_partial_file = true});
  }
  return file;
}

}  // namespace

ResumableFileWriter::ResumableFileWriter(base::FilePath file_path)
    : file_path_(std::move(file_path)) {
  DETACH_FROM_SEQUENCE(sequence_checker_);
}

ResumableFileWriter::~ResumableFileWriter() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

bool ResumableFileWriter::EnsureCanOpen() {
  if (error_outcome_.net_error != net::OK) {
    return false;
  }
  if (state_ != State::kUnopened) {
    file_.Close();
    error_outcome_ = {.net_error = net::ERR_UNEXPECTED,
                      .content_size = bytes_written_,
                      .invalidate_partial_file = true};
    return false;
  }
  return true;
}

NetworkFetcher::ResumableDownloadResult ResumableFileWriter::OpenForAppend(
    int64_t expected_offset) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!EnsureCanOpen()) {
    return error_outcome_;
  }
  if (expected_offset < 0) {
    error_outcome_ = {.net_error = net::ERR_INVALID_ARGUMENT,
                      .invalidate_partial_file = true};
    return error_outcome_;
  }
  base::expected<base::File, NetworkFetcher::ResumableDownloadResult> opened =
      OpenAndVerifyLength(file_path_,
                          base::File::FLAG_OPEN | base::File::FLAG_READ |
                              base::File::FLAG_WRITE |
                              base::File::FLAG_NO_FOLLOW,
                          expected_offset);
  if (!opened.has_value()) {
    error_outcome_ = opened.error();
    return error_outcome_;
  }
  const int64_t seek_pos =
      opened->Seek(base::File::FROM_BEGIN, expected_offset);
  if (seek_pos != expected_offset) {
    const int net_err =
        seek_pos < 0 ? FileErrorToNetError(base::File::GetLastFileError())
                     : net::ERR_FAILED;
    error_outcome_ = {.net_error = net_err, .invalidate_partial_file = true};
    return error_outcome_;
  }
  file_ = std::move(*opened);
  is_append_ = true;
  state_ = State::kOpen;
  return {};
}

NetworkFetcher::ResumableDownloadResult ResumableFileWriter::OpenForTruncate() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!EnsureCanOpen()) {
    return error_outcome_;
  }
  base::File file(file_path_, base::File::FLAG_CREATE_ALWAYS |
                                  base::File::FLAG_WRITE |
                                  base::File::FLAG_NO_FOLLOW);
  if (!file.IsValid()) {
    const int net_err = FileErrorToNetError(file.error_details());
    error_outcome_ = {.net_error = net_err,
                      .invalidate_partial_file = true,
                      .is_disk_full = net_err == net::ERR_FILE_NO_SPACE};
    return error_outcome_;
  }
  file_ = std::move(file);
  is_append_ = false;
  state_ = State::kOpen;
  return {};
}

NetworkFetcher::ResumableDownloadResult ResumableFileWriter::VerifyFileLength(
    int64_t expected_offset) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!EnsureCanOpen()) {
    return error_outcome_;
  }
  if (expected_offset < 0) {
    error_outcome_ = {.net_error = net::ERR_INVALID_ARGUMENT,
                      .invalidate_partial_file = true};
    return error_outcome_;
  }
  base::expected<base::File, NetworkFetcher::ResumableDownloadResult> opened =
      OpenAndVerifyLength(file_path_,
                          base::File::FLAG_OPEN | base::File::FLAG_READ |
                              base::File::FLAG_NO_FOLLOW,
                          expected_offset);
  if (!opened.has_value()) {
    error_outcome_ = opened.error();
    return error_outcome_;
  }
  return {};
}

NetworkFetcher::ResumableDownloadResult ResumableFileWriter::WriteChunk(
    std::string data) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (error_outcome_.net_error != net::OK) {
    return error_outcome_;
  }
  if (state_ != State::kOpen) {
    error_outcome_ = {.net_error = net::ERR_UNEXPECTED,
                      .content_size = bytes_written_,
                      .invalidate_partial_file = true};
    return error_outcome_;
  }
  base::span<const uint8_t> remaining = base::as_byte_span(data);
  while (!remaining.empty()) {
    base::span<const uint8_t> chunk = remaining.first(
        std::min(remaining.size(),
                 static_cast<size_t>(std::numeric_limits<int>::max())));
    std::optional<size_t> written = file_.WriteAtCurrentPos(chunk);
    if (!written.has_value() || *written == 0) {
      const base::File::Error file_error = written.has_value()
                                               ? base::File::FILE_ERROR_FAILED
                                               : base::File::GetLastFileError();
      const int net_err = FileErrorToNetError(file_error);
      file_.Close();
      error_outcome_ = {
          .net_error = net_err,
          .content_size = bytes_written_,
          .invalidate_partial_file = file_error == base::File::FILE_ERROR_IO ||
                                     net_err == net::ERR_FILE_NO_SPACE,
          .is_disk_full = net_err == net::ERR_FILE_NO_SPACE};
      return error_outcome_;
    }
    bytes_written_ += base::checked_cast<int64_t>(*written);
    remaining = remaining.subspan(*written);
  }
  return {.net_error = net::OK, .content_size = bytes_written_};
}

NetworkFetcher::ResumableDownloadResult ResumableFileWriter::FlushAndClose(
    CloseReason close_reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (state_ == State::kClosed) {
    return error_outcome_.net_error != net::OK
               ? error_outcome_
               : NetworkFetcher::ResumableDownloadResult{
                     .net_error = net::OK, .content_size = bytes_written_};
  }
  const bool delete_empty = state_ == State::kOpen && !is_append_ &&
                            bytes_written_ == 0 &&
                            (close_reason == CloseReason::kRequestFailed ||
                             error_outcome_.net_error != net::OK);
  if (file_.IsValid()) {
    if (!delete_empty && error_outcome_.net_error == net::OK &&
        !file_.Flush()) {
      const int net_err = FileErrorToNetError(base::File::GetLastFileError());
      error_outcome_ = {.net_error = net_err,
                        .invalidate_partial_file = true,
                        .is_disk_full = net_err == net::ERR_FILE_NO_SPACE};
    }
    file_.Close();
  }
  if (delete_empty) {
    base::DeleteFile(file_path_);
  }
  state_ = State::kClosed;
  if (error_outcome_.net_error != net::OK) {
    error_outcome_.content_size = bytes_written_;
    return error_outcome_;
  }
  return {.net_error = net::OK, .content_size = bytes_written_};
}

}  // namespace update_client
