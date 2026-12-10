// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/updater/net/download_stream_writer.h"

#import <Foundation/Foundation.h>
#include <stddef.h>
#include <stdint.h>

#include <utility>

#include "base/check.h"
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
               callback_runner_) {}

DownloadStreamWriter::~DownloadStreamWriter() = default;

void DownloadStreamWriter::OnDataReceived(id<CRUDownloadStreamTask> data_task,
                                          NSData* data) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(data_task);

  // Because data is posted from the NSURLSession's queue to a sequence,
  // chunks may be received even after the pipe has been closed due to a write
  // error. Refuse chunks if the handle has been reset.
  if (!destination_->is_valid()) {
    return;
  }

  if (data.length == 0) {
    return;
  }

  BOOL was_empty = pending_data_.empty();
  pending_data_.Push(data);

  if (was_empty) {
    WritePendingData(data_task);
  }
}

void DownloadStreamWriter::OnNetworkComplete(id<CRUDownloadStreamTask> task,
                                             NSError* error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(task);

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

  completed_ = true;
  final_result_ = result;
  final_bytes_received_ = task.countOfBytesReceived;

  if (pending_data_.empty()) {
    CompleteDownload();
  }
}

void DownloadStreamWriter::StartWatching(id<CRUDownloadStreamTask> data_task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(data_task);
  if (!watcher_.IsWatching()) {
    watcher_.Watch(destination_.get(), MOJO_HANDLE_SIGNAL_WRITABLE,
                   MOJO_TRIGGER_CONDITION_SIGNALS_SATISFIED,
                   base::BindRepeating(&DownloadStreamWriter::OnPipeWritable,
                                       base::Unretained(this), data_task));
  }
  watcher_.ArmOrNotify();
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

  MojoResult result = pending_data_.Consume(base::BindRepeating(
      &DownloadStreamWriter::WriteDataToPipe, base::Unretained(this)));

  if (result == MOJO_RESULT_SHOULD_WAIT) {
    CHECK(!pending_data_.empty());
    [data_task suspend];
    StartWatching(data_task);
    return;
  }

  if (result != MOJO_RESULT_OK) {
    [data_task cancel];
    OnMojoError();
    return;
  }

  CHECK(pending_data_.empty());
  watcher_.Cancel();
  if (completed_) {
    CompleteDownload();
    return;
  }
  [data_task resume];
}

void DownloadStreamWriter::OnPipeWritable(
    id<CRUDownloadStreamTask> data_task,
    MojoResult result,
    const mojo::HandleSignalsState& state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(data_task);
  if (result != MOJO_RESULT_OK) {
    [data_task cancel];
    OnMojoError();
    return;
  }
  WritePendingData(data_task);
}

void DownloadStreamWriter::OnMojoError() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  destination_.reset();
  watcher_.Cancel();
  if (completion_callback_) {
    callback_runner_->PostTask(FROM_HERE,
                               base::BindOnce(std::move(completion_callback_),
                                              kErrorFailedToWriteFile, -1));
  }
}

void DownloadStreamWriter::CompleteDownload() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  destination_.reset();
  watcher_.Cancel();
  // The completion callback may have already been posted if the pipe was
  // closed due to a write error via `OnMojoError`. This function may still be
  // reachable as canceling an NSURLDataSessionTask will invoke
  // `URLSession:task:didCompleteWithError:`.
  if (completion_callback_) {
    callback_runner_->PostTask(
        FROM_HERE, base::BindOnce(std::move(completion_callback_),
                                  final_result_, final_bytes_received_));
  }
}

}  // namespace updater
