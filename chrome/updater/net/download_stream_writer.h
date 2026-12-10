// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_UPDATER_NET_DOWNLOAD_STREAM_WRITER_H_
#define CHROME_UPDATER_NET_DOWNLOAD_STREAM_WRITER_H_

#import <Foundation/Foundation.h>
#include <stddef.h>
#include <stdint.h>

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

  // `download_complete_callback` is posted to the current sequence with the
  // result of the download.
  DownloadStreamWriter(mojo::ScopedDataPipeProducerHandle destination,
                       DownloadCompleteCallback download_complete_callback);

  DownloadStreamWriter(const DownloadStreamWriter&) = delete;
  DownloadStreamWriter& operator=(const DownloadStreamWriter&) = delete;

  ~DownloadStreamWriter();

  // Queues `data` and writes as much queued data to the pipe as fits. If the
  // pipe is full, suspends `data_task` until all queued data has been written.
  // `data_task` must not be nil and is retained while the pipe is being
  // watched. Nil or empty `data` is ignored.
  void OnDataReceived(id<CRUDownloadStreamTask> data_task, NSData* data);

  // Records the outcome of `task`, which must not be nil, and reports it once
  // all queued data has been written. `error` is nil if there was no transport
  // error, in which case `task.response` must be a non-nil NSHTTPURLResponse.
  void OnNetworkComplete(id<CRUDownloadStreamTask> task, NSError* error);

 private:
  // Watches the pipe for writability, if it is not already being watched, and
  // arms the watcher.
  void StartWatching(id<CRUDownloadStreamTask> data_task);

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

  // Closes the pipe and reports `kErrorFailedToWriteFile`.
  void OnMojoError();

  // Closes the pipe and reports the outcome recorded by `OnNetworkComplete`.
  void CompleteDownload();

  SEQUENCE_CHECKER(sequence_checker_);
  mojo::ScopedDataPipeProducerHandle destination_;
  DownloadCompleteCallback completion_callback_;
  scoped_refptr<base::SequencedTaskRunner> callback_runner_;
  mojo::SimpleWatcher watcher_;

  ChunkQueue pending_data_;
  bool completed_ = false;
  NSInteger final_result_ = 0;
  int64_t final_bytes_received_ = 0;
};

}  // namespace updater

#endif  // CHROME_UPDATER_NET_DOWNLOAD_STREAM_WRITER_H_
