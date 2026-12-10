// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/updater/net/download_stream_writer.h"

#import <Foundation/Foundation.h>
#include <stddef.h>
#include <stdint.h>

#include <optional>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/sequence_checker.h"
#include "base/strings/sys_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/updater/constants.h"
#include "chrome/updater/net/chunk_queue.h"
#include "mojo/public/c/system/trap.h"
#include "mojo/public/c/system/types.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "mojo/public/cpp/system/handle_signals_state.h"
#include "mojo/public/cpp/system/simple_watcher.h"

namespace updater {

DownloadStreamWriter::DownloadStreamWriter(
    mojo::ScopedDataPipeProducerHandle destination,
    DownloadCompleteCallback download_complete_callback)
    : destination_(std::move(destination)),
      completion_callback_(std::move(download_complete_callback)),
      callback_runner_(base::SequencedTaskRunner::GetCurrentDefault()),
      watcher_(FROM_HERE,
               mojo::SimpleWatcher::ArmingPolicy::MANUAL,
               callback_runner_) {
  CHECK(destination_.is_valid());
  CHECK(completion_callback_);
}

DownloadStreamWriter::~DownloadStreamWriter() = default;

void DownloadStreamWriter::OnDataReceived(id<CRUDownloadStreamTask> data_task,
                                          NSData* data) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(data_task);

  // NSURLSession's serial delegate queue invokes `didCompleteWithError:` after
  // all `didReceiveData:` calls, so receiving data after `OnNetworkComplete`
  // is unexpected.
  if (network_result_.has_value()) {
    LOG(ERROR) << "Received " << data.length
               << " bytes after network completion; ignoring.";
    return;
  }

  // Because data is posted from NSURLSession's queue to a sequence, chunks may
  // still arrive after a write error cancels the task.
  if (state_ == State::kFailed) {
    return;
  }
  CHECK_EQ(state_, State::kActive);
  CHECK(destination_.is_valid());

  if (data.length == 0) {
    return;
  }

  BOOL was_empty = pending_data_.empty();
  pending_data_.Push(data);

  if (was_empty) {
    // The pipe is only watched while `pending_data_` holds data that could not
    // be written, so it is not being watched here.
    CHECK(!watcher_.IsWatching());
    WritePendingData(data_task);
  }
}

void DownloadStreamWriter::OnNetworkComplete(id<CRUDownloadStreamTask> task,
                                             NSError* error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(task);

  // NSURLSession invokes `URLSession:task:didCompleteWithError:` at most once
  // per task.
  if (network_result_.has_value()) {
    LOG(ERROR) << "Duplicate OnNetworkComplete call; ignoring.";
    return;
  }

  // Cancelling an NSURLSessionTask after a write error still invokes
  // `URLSession:task:didCompleteWithError:`.
  if (state_ == State::kFailed) {
    return;
  }
  CHECK_EQ(state_, State::kActive);

  NSInteger result = 0;
  if (error) {
    result = error.code;
    VLOG(1) << "NSError code: " << result
            << ". NSErrorDomain: " << base::SysNSStringToUTF8(error.domain)
            << ". NSError description: "
            << base::SysNSStringToUTF8(error.description);
  } else {
    NSHTTPURLResponse* response = (NSHTTPURLResponse*)task.response;
    CHECK(response);
    NSInteger statusCode = response.statusCode;
    result = statusCode == 200 ? 0 : response.statusCode;
  }

  network_result_ = NetworkResult{
      .result = result,
      .bytes_received = task.countOfBytesReceived,
  };

  if (pending_data_.empty()) {
    CompleteDownload();
  }
}

void DownloadStreamWriter::SuspendAndWatch(
    id<CRUDownloadStreamTask> data_task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(data_task);
  if (!watcher_.IsWatching()) {
    const MojoResult result = watcher_.Watch(
        destination_.get(), MOJO_HANDLE_SIGNAL_WRITABLE,
        MOJO_TRIGGER_CONDITION_SIGNALS_SATISFIED,
        base::BindRepeating(&DownloadStreamWriter::OnPipeWritable,
                            base::Unretained(this), data_task));
    CHECK_EQ(result, MOJO_RESULT_OK);
    [data_task suspend];
  }
  watcher_.ArmOrNotify();
}

void DownloadStreamWriter::ResumeAndCancelWatch(
    id<CRUDownloadStreamTask> data_task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(data_task);
  if (watcher_.IsWatching()) {
    watcher_.Cancel();
    [data_task resume];
  }
}

MojoResult DownloadStreamWriter::WriteDataToPipe(
    base::span<const uint8_t> slice,
    size_t& bytes_written) {
  MojoResult result =
      destination_->WriteData(slice, MOJO_WRITE_DATA_FLAG_NONE, bytes_written);
  if (result != MOJO_RESULT_OK) {
    bytes_written = 0;
  }
  return result;
}

void DownloadStreamWriter::WritePendingData(
    id<CRUDownloadStreamTask> data_task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(data_task);
  CHECK_EQ(state_, State::kActive);

  MojoResult result = pending_data_.Consume(base::BindRepeating(
      &DownloadStreamWriter::WriteDataToPipe, base::Unretained(this)));

  if (result == MOJO_RESULT_SHOULD_WAIT) {
    CHECK(!pending_data_.empty());
    SuspendAndWatch(data_task);
    return;
  }

  if (result != MOJO_RESULT_OK) {
    OnMojoError(data_task);
    return;
  }

  CHECK(pending_data_.empty());
  if (network_result_.has_value()) {
    CompleteDownload();
    return;
  }
  ResumeAndCancelWatch(data_task);
}

void DownloadStreamWriter::OnPipeWritable(
    id<CRUDownloadStreamTask> data_task,
    MojoResult result,
    const mojo::HandleSignalsState& state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(data_task);
  CHECK_EQ(state_, State::kActive);
  if (result != MOJO_RESULT_OK) {
    OnMojoError(data_task);
    return;
  }
  WritePendingData(data_task);
}

void DownloadStreamWriter::OnMojoError(id<CRUDownloadStreamTask> data_task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(data_task);
  Finish(State::kFailed, kErrorFailedToWriteFile, -1);
  [data_task cancel];
}

void DownloadStreamWriter::CompleteDownload() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(network_result_.has_value());
  Finish(State::kCompleted, network_result_->result,
         network_result_->bytes_received);
}

void DownloadStreamWriter::Finish(State terminal_state,
                                  NSInteger result,
                                  int64_t bytes_received) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_EQ(state_, State::kActive);
  CHECK_NE(terminal_state, State::kActive);
  state_ = terminal_state;
  watcher_.Cancel();
  destination_.reset();
  callback_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(std::move(completion_callback_), result, bytes_received));
}

}  // namespace updater
