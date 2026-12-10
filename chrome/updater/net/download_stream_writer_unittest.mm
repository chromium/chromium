// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/updater/net/download_stream_writer.h"

#import <Foundation/Foundation.h>
#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/strings/string_view_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "chrome/updater/constants.h"
#include "chrome/updater/ipc/ipc_support.h"
#include "mojo/public/c/system/data_pipe.h"
#include "mojo/public/c/system/trap.h"
#include "mojo/public/c/system/types.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "mojo/public/cpp/system/handle_signals_state.h"
#include "mojo/public/cpp/system/simple_watcher.h"
#include "testing/gtest/include/gtest/gtest.h"

// A task that counts the calls DownloadStreamWriter makes on it.
@interface FakeDownloadStreamTask : NSObject <CRUDownloadStreamTask>
@property(nonatomic, readonly) int suspendCount;
@property(nonatomic, readonly) int resumeCount;
@property(nonatomic, readonly) int cancelCount;
@property(nonatomic, copy) NSURLResponse* response;
@property(nonatomic) int64_t countOfBytesReceived;
@end

@implementation FakeDownloadStreamTask

@synthesize suspendCount = _suspendCount;
@synthesize resumeCount = _resumeCount;
@synthesize cancelCount = _cancelCount;
@synthesize response = _response;
@synthesize countOfBytesReceived = _countOfBytesReceived;

- (void)suspend {
  ++_suspendCount;
}

- (void)resume {
  ++_resumeCount;
}

- (void)cancel {
  ++_cancelCount;
}

@end

namespace updater {
namespace {

NSData* ToData(std::string_view text) {
  return [NSData dataWithBytes:text.data() length:text.size()];
}

NSHTTPURLResponse* HttpResponse(NSInteger status_code) {
  return [[NSHTTPURLResponse alloc]
       initWithURL:[NSURL URLWithString:@"https://example.com/"]
        statusCode:status_code
       HTTPVersion:@"HTTP/1.1"
      headerFields:nil];
}

class DownloadStreamWriterTest : public ::testing::Test {
 protected:
  // The capacity of the data pipe. It is small so that a test can fill the pipe
  // with a few bytes.
  static constexpr size_t kPipeCapacity = 16;

  void SetUp() override {
    mojo::ScopedDataPipeProducerHandle producer;
    ASSERT_EQ(mojo::CreateDataPipe(kPipeCapacity, producer, consumer_),
              MOJO_RESULT_OK);
    task_.response = HttpResponse(200);
    writer_.emplace(std::move(producer), completion_.GetCallback());
  }

  // Reads `size` bytes from the pipe, running tasks whenever the pipe is empty
  // so that the writer can refill it. Returns fewer bytes only if the writer
  // closes the pipe first.
  std::string Read(size_t size) {
    std::string data;
    std::vector<uint8_t> buffer(kPipeCapacity);
    while (data.size() < size) {
      size_t bytes_read = 0;
      const MojoResult result = consumer_->ReadData(
          MOJO_READ_DATA_FLAG_NONE,
          base::span(buffer).first(std::min(buffer.size(), size - data.size())),
          bytes_read);
      if (result == MOJO_RESULT_SHOULD_WAIT) {
        if (!WaitForPipeEvent()) {
          break;
        }
        continue;
      }
      if (result != MOJO_RESULT_OK) {
        // The writer closed the pipe and everything it wrote has been read.
        EXPECT_EQ(result, MOJO_RESULT_FAILED_PRECONDITION);
        break;
      }
      data.append(base::as_string_view(base::span(buffer).first(bytes_read)));
    }
    return data;
  }

  // Reads from the pipe until the writer closes it.
  std::string ReadUntilClosed() {
    return Read(std::numeric_limits<size_t>::max());
  }

  // Runs the tasks that have already been posted to this sequence.
  void RunPostedTasks() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  base::test::TaskEnvironment task_environment_;
  ScopedIPCSupportWrapper ipc_support_;
  FakeDownloadStreamTask* task_ = [[FakeDownloadStreamTask alloc] init];
  mojo::ScopedDataPipeConsumerHandle consumer_;
  base::test::TestFuture<int, int64_t> completion_;
  std::optional<DownloadStreamWriter> writer_;

 private:
  // Runs tasks until the pipe has data to read or the writer has closed it.
  // Returns false if neither happened before the run loop timed out.
  bool WaitForPipeEvent() {
    base::RunLoop run_loop;
    bool notified = false;
    mojo::SimpleWatcher watcher(FROM_HERE,
                                mojo::SimpleWatcher::ArmingPolicy::MANUAL);
    const MojoResult result = watcher.Watch(
        consumer_.get(),
        MOJO_HANDLE_SIGNAL_READABLE | MOJO_HANDLE_SIGNAL_PEER_CLOSED,
        MOJO_TRIGGER_CONDITION_SIGNALS_SATISFIED,
        base::BindLambdaForTesting(
            [&](MojoResult, const mojo::HandleSignalsState&) {
              notified = true;
              run_loop.Quit();
            }));
    EXPECT_EQ(result, MOJO_RESULT_OK);
    if (result != MOJO_RESULT_OK) {
      return false;
    }
    watcher.ArmOrNotify();
    run_loop.Run();
    return notified;
  }
};

TEST_F(DownloadStreamWriterTest, WritesDataWithoutSuspendingWhenPipeHasRoom) {
  writer_->OnDataReceived(task_, ToData("hello "));
  writer_->OnDataReceived(task_, ToData("world"));

  EXPECT_EQ(Read(11), "hello world");
  EXPECT_EQ(task_.suspendCount, 0);
  EXPECT_EQ(task_.resumeCount, 0);
}

TEST_F(DownloadStreamWriterTest, ReportsSuccessAndClosesPipe) {
  task_.countOfBytesReceived = 5;
  writer_->OnDataReceived(task_, ToData("hello"));
  writer_->OnNetworkComplete(task_, nil);

  EXPECT_EQ(completion_.Get<0>(), 0);
  EXPECT_EQ(completion_.Get<1>(), 5);
  EXPECT_EQ(ReadUntilClosed(), "hello");
}

TEST_F(DownloadStreamWriterTest, ReportsSuccessForEmptyDownload) {
  writer_->OnNetworkComplete(task_, nil);

  EXPECT_EQ(completion_.Get<0>(), 0);
  EXPECT_EQ(completion_.Get<1>(), 0);
  EXPECT_EQ(ReadUntilClosed(), "");
}

TEST_F(DownloadStreamWriterTest, ReportsHttpErrorStatus) {
  task_.response = HttpResponse(404);
  writer_->OnNetworkComplete(task_, nil);

  EXPECT_EQ(completion_.Get<0>(), 404);
}

TEST_F(DownloadStreamWriterTest, ReportsNetworkError) {
  task_.response = nil;
  task_.countOfBytesReceived = 5;
  writer_->OnNetworkComplete(task_, [NSError errorWithDomain:NSURLErrorDomain
                                                        code:NSURLErrorTimedOut
                                                    userInfo:nil]);

  EXPECT_EQ(completion_.Get<0>(), NSURLErrorTimedOut);
  EXPECT_EQ(completion_.Get<1>(), 5);
}

// NSURLSessionTask counts calls to -suspend. While one chunk drains through a
// pipe that fills up again after every read, the task must be suspended only
// once, and resumed once when nothing is left to write.
TEST_F(DownloadStreamWriterTest, SuspendsOnceWhilePipeRepeatedlyFills) {
  const std::string data =
      std::string(kPipeCapacity, 'A') + std::string(kPipeCapacity, 'B') +
      std::string(kPipeCapacity, 'C') + std::string(kPipeCapacity, 'D') +
      std::string(kPipeCapacity, 'E');
  writer_->OnDataReceived(task_, ToData(data));
  EXPECT_EQ(task_.suspendCount, 1);

  // The writer has filled the pipe at least three times and still has at least
  // one pipe capacity queued, so the task must remain suspended.
  EXPECT_EQ(Read(3 * kPipeCapacity), data.substr(0, 3 * kPipeCapacity));
  EXPECT_EQ(task_.suspendCount, 1);
  EXPECT_EQ(task_.resumeCount, 0);

  // Draining the rest of the queue resumes the task once.
  EXPECT_EQ(Read(2 * kPipeCapacity), data.substr(3 * kPipeCapacity));
  EXPECT_EQ(task_.suspendCount, 1);
  EXPECT_EQ(task_.resumeCount, 1);
}

TEST_F(DownloadStreamWriterTest, SuspendsAgainAfterResuming) {
  const std::string data(2 * kPipeCapacity, 'A');
  writer_->OnDataReceived(task_, ToData(data));
  EXPECT_EQ(Read(data.size()), data);
  ASSERT_EQ(task_.suspendCount, 1);
  ASSERT_EQ(task_.resumeCount, 1);

  writer_->OnDataReceived(task_, ToData(data));
  EXPECT_EQ(task_.suspendCount, 2);

  EXPECT_EQ(Read(data.size()), data);
  EXPECT_EQ(task_.resumeCount, 2);
}

// A task that has been asked to suspend may still deliver data that was
// already in flight.
TEST_F(DownloadStreamWriterTest, QueuesDataReceivedWhileSuspended) {
  const std::string first(kPipeCapacity + 8, 'A');
  const std::string second(kPipeCapacity, 'B');
  writer_->OnDataReceived(task_, ToData(first));
  ASSERT_EQ(task_.suspendCount, 1);

  writer_->OnDataReceived(task_, ToData(second));
  EXPECT_EQ(task_.suspendCount, 1);

  EXPECT_EQ(Read(first.size() + second.size()), first + second);
  EXPECT_EQ(task_.suspendCount, 1);
  EXPECT_EQ(task_.resumeCount, 1);
}

// A chunk that fills the pipe exactly leaves nothing queued, so the task keeps
// running. The next chunk cannot be written at all.
TEST_F(DownloadStreamWriterTest, SuspendsWhenDataArrivesAtFullPipe) {
  const std::string first(kPipeCapacity, 'A');
  writer_->OnDataReceived(task_, ToData(first));
  EXPECT_EQ(task_.suspendCount, 0);

  writer_->OnDataReceived(task_, ToData("B"));
  EXPECT_EQ(task_.suspendCount, 1);

  EXPECT_EQ(Read(kPipeCapacity + 1), first + "B");
  EXPECT_EQ(task_.resumeCount, 1);
}

// The task has already finished, so it is not resumed.
TEST_F(DownloadStreamWriterTest, CompletesAfterQueuedDataIsWritten) {
  const std::string data(2 * kPipeCapacity, 'A');
  task_.countOfBytesReceived = data.size();
  writer_->OnDataReceived(task_, ToData(data));
  ASSERT_EQ(task_.suspendCount, 1);
  writer_->OnNetworkComplete(task_, nil);

  EXPECT_EQ(ReadUntilClosed(), data);
  EXPECT_EQ(completion_.Get<0>(), 0);
  EXPECT_EQ(completion_.Get<1>(), static_cast<int64_t>(data.size()));
  EXPECT_EQ(task_.resumeCount, 0);
}

TEST_F(DownloadStreamWriterTest, ReportsWriteErrorIfPipeIsClosedBeforeWriting) {
  consumer_.reset();
  writer_->OnDataReceived(task_, ToData("data"));

  EXPECT_EQ(completion_.Get<0>(), kErrorFailedToWriteFile);
  EXPECT_EQ(completion_.Get<1>(), -1);
  EXPECT_EQ(task_.cancelCount, 1);
}

TEST_F(DownloadStreamWriterTest,
       ReportsWriteErrorIfPipeIsClosedWhileSuspended) {
  writer_->OnDataReceived(task_, ToData(std::string(2 * kPipeCapacity, 'A')));
  ASSERT_EQ(task_.suspendCount, 1);
  consumer_.reset();

  EXPECT_EQ(completion_.Get<0>(), kErrorFailedToWriteFile);
  EXPECT_EQ(completion_.Get<1>(), -1);
  EXPECT_EQ(task_.cancelCount, 1);
  EXPECT_EQ(task_.resumeCount, 0);
}

// The consumer makes room in the pipe, which schedules a refill, and then
// closes the pipe before the refill runs. The refill's write fails.
TEST_F(DownloadStreamWriterTest, ReportsWriteErrorIfPipeIsClosedBeforeRefill) {
  const std::string data(2 * kPipeCapacity, 'A');
  writer_->OnDataReceived(task_, ToData(data));
  ASSERT_EQ(Read(kPipeCapacity), data.substr(0, kPipeCapacity));
  consumer_.reset();

  EXPECT_EQ(completion_.Get<0>(), kErrorFailedToWriteFile);
  EXPECT_EQ(completion_.Get<1>(), -1);
  EXPECT_EQ(task_.cancelCount, 1);
  EXPECT_EQ(task_.resumeCount, 0);
}

// The download did not reach the consumer, even though the task succeeded.
TEST_F(DownloadStreamWriterTest,
       ReportsWriteErrorIfPipeIsClosedAfterNetworkCompletes) {
  writer_->OnDataReceived(task_, ToData(std::string(2 * kPipeCapacity, 'A')));
  writer_->OnNetworkComplete(task_, nil);
  consumer_.reset();

  EXPECT_EQ(completion_.Get<0>(), kErrorFailedToWriteFile);
  EXPECT_EQ(completion_.Get<1>(), -1);
}

// Cancelling a task does not stop callbacks that NSURLSession has already
// queued. They must not touch the closed pipe.
TEST_F(DownloadStreamWriterTest, IgnoresCallbacksAfterWriteError) {
  consumer_.reset();
  writer_->OnDataReceived(task_, ToData("data"));
  ASSERT_EQ(completion_.Get<0>(), kErrorFailedToWriteFile);
  ASSERT_EQ(task_.cancelCount, 1);

  writer_->OnDataReceived(task_, ToData("late data"));
  writer_->OnNetworkComplete(task_, [NSError errorWithDomain:NSURLErrorDomain
                                                        code:NSURLErrorCancelled
                                                    userInfo:nil]);

  EXPECT_EQ(task_.cancelCount, 1);
}

TEST_F(DownloadStreamWriterTest, IgnoresDataAfterNetworkCompletes) {
  const std::string data(2 * kPipeCapacity, 'A');
  task_.countOfBytesReceived = data.size();
  writer_->OnDataReceived(task_, ToData(data));
  writer_->OnNetworkComplete(task_, nil);

  writer_->OnDataReceived(task_, ToData("late"));

  EXPECT_EQ(ReadUntilClosed(), data);
  EXPECT_EQ(completion_.Get<0>(), 0);
  EXPECT_EQ(completion_.Get<1>(), static_cast<int64_t>(data.size()));
}

TEST_F(DownloadStreamWriterTest, IgnoresCallbacksAfterCompletion) {
  task_.countOfBytesReceived = 5;
  writer_->OnDataReceived(task_, ToData("hello"));
  writer_->OnNetworkComplete(task_, nil);
  ASSERT_EQ(completion_.Get<0>(), 0);
  ASSERT_EQ(completion_.Get<1>(), 5);

  task_.response = nil;
  writer_->OnDataReceived(task_, ToData("late"));
  writer_->OnNetworkComplete(task_, nil);

  EXPECT_EQ(ReadUntilClosed(), "hello");
  EXPECT_EQ(task_.suspendCount, 0);
  EXPECT_EQ(task_.cancelCount, 0);
}

TEST_F(DownloadStreamWriterTest, IgnoresNilAndEmptyData) {
  writer_->OnDataReceived(task_, nil);
  writer_->OnDataReceived(task_, [NSData data]);
  writer_->OnNetworkComplete(task_, nil);

  EXPECT_EQ(completion_.Get<0>(), 0);
  EXPECT_EQ(completion_.Get<1>(), 0);
  EXPECT_EQ(ReadUntilClosed(), "");
  EXPECT_EQ(task_.suspendCount, 0);
  EXPECT_EQ(task_.resumeCount, 0);
}

TEST_F(DownloadStreamWriterTest, DestroyingWhileSuspendedClosesPipe) {
  const std::string data(2 * kPipeCapacity, 'A');
  writer_->OnDataReceived(task_, ToData(data));
  ASSERT_EQ(task_.suspendCount, 1);

  writer_.reset();
  RunPostedTasks();

  EXPECT_EQ(ReadUntilClosed(), data.substr(0, kPipeCapacity));
  EXPECT_FALSE(completion_.IsReady());
}

// Reading from the pipe schedules a refill. The refill must not run on a writer
// that has been destroyed in the meantime.
TEST_F(DownloadStreamWriterTest, DestroyingCancelsScheduledRefill) {
  const std::string data(2 * kPipeCapacity, 'A');
  writer_->OnDataReceived(task_, ToData(data));
  ASSERT_EQ(Read(kPipeCapacity), data.substr(0, kPipeCapacity));

  writer_.reset();
  RunPostedTasks();

  EXPECT_EQ(ReadUntilClosed(), "");
  EXPECT_FALSE(completion_.IsReady());
}

}  // namespace
}  // namespace updater
