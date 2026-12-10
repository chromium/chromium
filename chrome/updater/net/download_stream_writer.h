// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_UPDATER_NET_DOWNLOAD_STREAM_WRITER_H_
#define CHROME_UPDATER_NET_DOWNLOAD_STREAM_WRITER_H_

#import <Foundation/Foundation.h>
#include <stddef.h>
#include <stdint.h>

#include <optional>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "chrome/updater/net/chunk_queue.h"
#include "components/update_client/network.h"
#include "mojo/public/c/system/types.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "mojo/public/cpp/system/simple_watcher.h"

namespace base {
class SequencedTaskRunner;
}  // namespace base

namespace mojo {
struct HandleSignalsState;
}  // namespace mojo

// The subset of NSURLSessionTask that DownloadStreamWriter uses, declared as a
// protocol so that tests can substitute a fake task.
@protocol CRUDownloadStreamTask <NSObject>
- (void)suspend;
- (void)resume;
- (void)cancel;
@property(readonly, copy) NSURLResponse* response;
@property(readonly) int64_t countOfBytesReceived;
@end

// NSURLSessionTask already supports the methods in CRUDownloadStreamTask.
@interface NSURLSessionTask (CRUDownloadStreamTask) <CRUDownloadStreamTask>
@end

namespace updater {

// DownloadStreamWriter receives bytes from a NSURLSessionTask and pushes them
// to a ScopedDataPipeProducerHandle, applying back-pressure by suspending the
// download task if the pipe is full. It must be created, used, and destroyed
// on a single sequence.
class DownloadStreamWriter {
 public:
  using DownloadCompleteCallback =
      ::update_client::NetworkFetcher::DownloadToFileCompleteCallback;

  // `destination` must be valid and `download_complete_callback` must not be
  // null. `download_complete_callback` is posted to the current sequence with
  // the result of the download.
  DownloadStreamWriter(mojo::ScopedDataPipeProducerHandle destination,
                       DownloadCompleteCallback download_complete_callback);

  DownloadStreamWriter(const DownloadStreamWriter&) = delete;
  DownloadStreamWriter& operator=(const DownloadStreamWriter&) = delete;

  ~DownloadStreamWriter();

  // Queues `data` and writes as much queued data to the pipe as fits. If the
  // pipe is full, suspends `data_task` until all queued data has been written.
  // `data_task` must not be nil and is retained while the pipe is being
  // watched. Nil or empty `data` is ignored. Ignored after a write error;
  // unexpected calls after `OnNetworkComplete` are logged and ignored.
  void OnDataReceived(id<CRUDownloadStreamTask> data_task, NSData* data);

  // Records the outcome of `task`, which must not be nil, and reports it once
  // all queued data has been written. If writing fails first,
  // `kErrorFailedToWriteFile` is reported instead. `error` is nil if there was
  // no transport error, in which case `task.response` must be a non-nil
  // NSHTTPURLResponse. Ignored after a write error; duplicate calls are logged
  // and ignored.
  void OnNetworkComplete(id<CRUDownloadStreamTask> task, NSError* error);

 private:
  enum class State {
    // Receiving data from the network task or draining queued data to
    // `destination_`.
    kActive,
    // All received data was written to `destination_` and the network result
    // was reported.
    kCompleted,
    // Writing to `destination_` failed, the task was cancelled, and
    // `kErrorFailedToWriteFile` was reported.
    kFailed,
  };

  struct NetworkResult {
    NSInteger result;
    int64_t bytes_received;
  };

  // Suspends `data_task` and starts watching the pipe for writability. If the
  // pipe is already being watched, `data_task` is already suspended and this
  // only re-arms the watcher.
  void SuspendAndWatch(id<CRUDownloadStreamTask> data_task);

  // Stops watching the pipe and resumes `data_task`, if the pipe was being
  // watched.
  void ResumeAndCancelWatch(id<CRUDownloadStreamTask> data_task);

  // Writes `slice` to the pipe. On MOJO_RESULT_OK, sets `bytes_written` to the
  // number of bytes written; otherwise sets it to 0.
  MojoResult WriteDataToPipe(base::span<const uint8_t> slice,
                             size_t& bytes_written);

  // Writes queued data to the pipe until the queue is empty, the pipe is full,
  // or the pipe fails.
  void WritePendingData(id<CRUDownloadStreamTask> data_task);

  // Invoked by `watcher_` when the pipe has room again, or can never have room
  // again because the consumer closed it.
  void OnPipeWritable(id<CRUDownloadStreamTask> data_task,
                      MojoResult result,
                      const mojo::HandleSignalsState& state);

  // Closes the pipe, reports `kErrorFailedToWriteFile`, and cancels
  // `data_task`.
  void OnMojoError(id<CRUDownloadStreamTask> data_task);

  // Closes the pipe and reports the outcome recorded by `OnNetworkComplete`.
  void CompleteDownload();

  // Transitions from `State::kActive` to `terminal_state`, cancels `watcher_`,
  // closes `destination_`, and posts `completion_callback_`.
  void Finish(State terminal_state, NSInteger result, int64_t bytes_received);

  SEQUENCE_CHECKER(sequence_checker_);
  mojo::ScopedDataPipeProducerHandle destination_;
  DownloadCompleteCallback completion_callback_;
  scoped_refptr<base::SequencedTaskRunner> callback_runner_;

  // While `state_` is `kActive`, watches `destination_` for writability
  // whenever `pending_data_` holds data that did not fit in the pipe.
  // NSURLSessionTask counts calls to -suspend, so `watcher_.IsWatching()` is
  // then also the single record of whether the data task is suspended.
  mojo::SimpleWatcher watcher_;

  ChunkQueue pending_data_;
  State state_ = State::kActive;
  std::optional<NetworkResult> network_result_;
};

}  // namespace updater

#endif  // CHROME_UPDATER_NET_DOWNLOAD_STREAM_WRITER_H_
