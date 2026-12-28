// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/updater/net/chunk_queue.h"

#import <Foundation/Foundation.h>
#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/notreached.h"
#include "base/strings/string_view_util.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "chrome/updater/ipc/ipc_support.h"
#include "mojo/public/c/system/types.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "testing/gtest/include/gtest/gtest.h"

@interface MultiRangeData : NSData {
 @private
  std::vector<std::string> _ranges;
}

- (instancetype)initWithRanges:(std::vector<std::string>)ranges
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;
@end

@implementation MultiRangeData

- (instancetype)initWithRanges:(std::vector<std::string>)ranges {
  if ((self = [super init])) {
    _ranges = std::move(ranges);
  }
  return self;
}

- (id)copyWithZone:(NSZone*)zone {
  return self;
}

- (NSUInteger)length {
  NSUInteger total = 0;
  for (const auto& r : _ranges) {
    total += r.length();
  }
  return total;
}

- (const void*)bytes {
  NOTREACHED();
}

- (void)enumerateByteRangesUsingBlock:
    (void(NS_NOESCAPE ^)(const void* bytes, NSRange byteRange, BOOL* stop))
        block {
  NSUInteger current_offset = 0;
  for (const auto& r : _ranges) {
    BOOL stop = NO;
    block(r.data(), NSMakeRange(current_offset, r.length()), &stop);
    if (stop) {
      break;
    }
    current_offset += r.length();
  }
}
@end

namespace updater {

TEST(ChunkQueueTest, PushAndEmpty) {
  ChunkQueue queue;
  EXPECT_TRUE(queue.empty());

  NSData* data = [@"hello" dataUsingEncoding:NSUTF8StringEncoding];
  queue.Push(data);
  EXPECT_FALSE(queue.empty());
}

TEST(ChunkQueueTest, ConsumeAll) {
  ChunkQueue queue;
  queue.Push([@"hello" dataUsingEncoding:NSUTF8StringEncoding]);
  queue.Push([@" world" dataUsingEncoding:NSUTF8StringEncoding]);

  std::string consumed_data;
  MojoResult result = queue.Consume(base::BindLambdaForTesting(
      [&consumed_data](base::span<const uint8_t> slice, size_t& bytes_written) {
        consumed_data.append_range(base::as_chars(slice));
        bytes_written = slice.size();
        return MOJO_RESULT_OK;
      }));

  EXPECT_EQ(result, MOJO_RESULT_OK);
  EXPECT_EQ(consumed_data, "hello world");
  EXPECT_TRUE(queue.empty());
}

TEST(ChunkQueueTest, ConsumePartial) {
  ChunkQueue queue;
  queue.Push([@"hello" dataUsingEncoding:NSUTF8StringEncoding]);

  std::string consumed_data;
  // First call consumes 2 bytes.
  MojoResult result = queue.Consume(base::BindLambdaForTesting(
      [&consumed_data](base::span<const uint8_t> slice, size_t& bytes_written) {
        bytes_written = std::min<size_t>(slice.size(), 2);
        consumed_data.append_range(base::as_chars(slice.first(bytes_written)));
        return MOJO_RESULT_OK;
      }));

  EXPECT_EQ(result, MOJO_RESULT_SHOULD_WAIT);
  EXPECT_EQ(consumed_data, "he");
  EXPECT_FALSE(queue.empty());

  // Second call consumes the rest.
  result = queue.Consume(base::BindLambdaForTesting(
      [&consumed_data](base::span<const uint8_t> slice, size_t& bytes_written) {
        bytes_written = slice.size();
        consumed_data.append_range(base::as_chars(slice));
        return MOJO_RESULT_OK;
      }));

  EXPECT_EQ(result, MOJO_RESULT_OK);
  EXPECT_EQ(consumed_data, "hello");
  EXPECT_TRUE(queue.empty());
}

TEST(ChunkQueueTest, ConsumeBlocked) {
  ChunkQueue queue;
  queue.Push([@"hello" dataUsingEncoding:NSUTF8StringEncoding]);

  // First call returns SHOULD_WAIT.
  MojoResult result = queue.Consume(base::BindRepeating(
      [](base::span<const uint8_t> slice, size_t& bytes_written) {
        bytes_written = 0;
        return MOJO_RESULT_SHOULD_WAIT;
      }));

  EXPECT_EQ(result, MOJO_RESULT_SHOULD_WAIT);
  EXPECT_FALSE(queue.empty());
}

TEST(ChunkQueueTest, ConsumeError) {
  ChunkQueue queue;
  queue.Push([@"hello" dataUsingEncoding:NSUTF8StringEncoding]);

  MojoResult result = queue.Consume(base::BindRepeating(
      [](base::span<const uint8_t> slice, size_t& bytes_written) {
        bytes_written = 0;
        return MOJO_RESULT_INVALID_ARGUMENT;
      }));

  EXPECT_EQ(result, MOJO_RESULT_INVALID_ARGUMENT);
  EXPECT_FALSE(queue.empty());
}

TEST(ChunkQueueTest, ConsumeMultiRangeData) {
  ChunkQueue queue;
  MultiRangeData* data = [[MultiRangeData alloc] initWithRanges:{"abc", "def"}];
  queue.Push(data);

  std::string consumed_data;
  // First call consumes 4 bytes.
  MojoResult result = queue.Consume(base::BindLambdaForTesting(
      [&consumed_data](base::span<const uint8_t> slice, size_t& bytes_written) {
        bytes_written =
            std::min<size_t>(slice.size(), 4 - consumed_data.size());
        consumed_data.append_range(base::as_chars(slice.first(bytes_written)));
        return MOJO_RESULT_OK;
      }));

  EXPECT_EQ(result, MOJO_RESULT_SHOULD_WAIT);
  EXPECT_EQ(consumed_data, "abcd");
  EXPECT_FALSE(queue.empty());

  // Second call consumes the rest.
  result = queue.Consume(base::BindLambdaForTesting(
      [&consumed_data](base::span<const uint8_t> slice, size_t& bytes_written) {
        bytes_written = slice.size();
        consumed_data.append_range(base::as_chars(slice));
        return MOJO_RESULT_OK;
      }));

  EXPECT_EQ(result, MOJO_RESULT_OK);
  EXPECT_EQ(consumed_data, "abcdef");
  EXPECT_TRUE(queue.empty());
}

TEST(ChunkQueueTest, ConsumeBlockedIgnoresBytesWritten) {
  ChunkQueue queue;
  queue.Push([@"hello" dataUsingEncoding:NSUTF8StringEncoding]);

  // Simulate mojo::DataPipeProducerHandle::WriteData, which leaves
  // `bytes_written` set to `slice.size()` when returning
  // MOJO_RESULT_SHOULD_WAIT.
  MojoResult result = queue.Consume(base::BindRepeating(
      [](base::span<const uint8_t> slice, size_t& bytes_written) {
        bytes_written = slice.size();
        return MOJO_RESULT_SHOULD_WAIT;
      }));

  EXPECT_EQ(result, MOJO_RESULT_SHOULD_WAIT);
  EXPECT_FALSE(queue.empty());

  std::string consumed_data;
  result = queue.Consume(base::BindLambdaForTesting(
      [&consumed_data](base::span<const uint8_t> slice, size_t& bytes_written) {
        bytes_written = slice.size();
        consumed_data.append_range(base::as_chars(slice));
        return MOJO_RESULT_OK;
      }));

  EXPECT_EQ(result, MOJO_RESULT_OK);
  EXPECT_EQ(consumed_data, "hello");
  EXPECT_TRUE(queue.empty());
}

TEST(ChunkQueueTest, ConsumeErrorIgnoresBytesWritten) {
  ChunkQueue queue;
  queue.Push([@"hello" dataUsingEncoding:NSUTF8StringEncoding]);

  MojoResult result = queue.Consume(base::BindRepeating(
      [](base::span<const uint8_t> slice, size_t& bytes_written) {
        bytes_written = slice.size();
        return MOJO_RESULT_FAILED_PRECONDITION;
      }));

  EXPECT_EQ(result, MOJO_RESULT_FAILED_PRECONDITION);
  EXPECT_FALSE(queue.empty());

  std::string consumed_data;
  result = queue.Consume(base::BindLambdaForTesting(
      [&consumed_data](base::span<const uint8_t> slice, size_t& bytes_written) {
        bytes_written = slice.size();
        consumed_data.append_range(base::as_chars(slice));
        return MOJO_RESULT_OK;
      }));

  EXPECT_EQ(result, MOJO_RESULT_OK);
  EXPECT_EQ(consumed_data, "hello");
  EXPECT_TRUE(queue.empty());
}

TEST(ChunkQueueTest, PushIgnoresEmptyChunks) {
  ChunkQueue queue;
  queue.Push(nil);
  queue.Push([NSData data]);
  queue.Push([[MultiRangeData alloc] initWithRanges:{"", ""}]);
  EXPECT_TRUE(queue.empty());
}

TEST(ChunkQueueTest, ConsumeSkipsZeroLengthRanges) {
  ChunkQueue queue;
  MultiRangeData* data =
      [[MultiRangeData alloc] initWithRanges:{"abc", "", "def", ""}];
  queue.Push(data);

  std::string consumed_data;
  MojoResult result = queue.Consume(base::BindLambdaForTesting(
      [&consumed_data](base::span<const uint8_t> slice, size_t& bytes_written) {
        EXPECT_FALSE(slice.empty());
        bytes_written = slice.size();
        consumed_data.append_range(base::as_chars(slice));
        return MOJO_RESULT_OK;
      }));

  EXPECT_EQ(result, MOJO_RESULT_OK);
  EXPECT_EQ(consumed_data, "abcdef");
  EXPECT_TRUE(queue.empty());
}

TEST(ChunkQueueTest, ConsumeTrailingZeroLengthRangeDoesNotBlock) {
  // Verify a trailing 0-length range does not invoke the callback after the
  // sink fills, which would otherwise return SHOULD_WAIT on an empty queue.
  ChunkQueue queue;
  queue.Push([[MultiRangeData alloc] initWithRanges:{"abc", ""}]);
  size_t remaining_capacity = 3;
  std::string bounded_data;
  MojoResult result = queue.Consume(base::BindLambdaForTesting(
      [&remaining_capacity, &bounded_data](base::span<const uint8_t> slice,
                                           size_t& bytes_written) {
        EXPECT_FALSE(slice.empty());
        if (remaining_capacity == 0) {
          return MOJO_RESULT_SHOULD_WAIT;
        }
        bytes_written = std::min(slice.size(), remaining_capacity);
        remaining_capacity -= bytes_written;
        bounded_data.append_range(base::as_chars(slice.first(bytes_written)));
        return MOJO_RESULT_OK;
      }));

  EXPECT_EQ(result, MOJO_RESULT_OK);
  EXPECT_EQ(bounded_data, "abc");
  EXPECT_TRUE(queue.empty());
}

TEST(ChunkQueueTest, ConsumeWithFullMojoDataPipe) {
  base::test::TaskEnvironment task_environment;
  ScopedIPCSupportWrapper ipc_support;

  constexpr size_t kPipeCapacity = 16;
  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  ASSERT_EQ(mojo::CreateDataPipe(kPipeCapacity, producer, consumer),
            MOJO_RESULT_OK);

  ChunkQueue queue;
  // NSURLSession can deliver discontiguous NSData (`_NSDispatchData`). Using
  // `MultiRangeData` here exercises hitting 0 free bytes both between byte
  // ranges within one chunk ("AAAAAAAA" + "BBBBBBBB" fills the 16-byte pipe
  // before "CCCCCCCCCC") and between separate queued chunks ("CCCCCCCCCC" +
  // "DDDDDD" fills the pipe again before "EEEEEE").
  MultiRangeData* data = [[MultiRangeData alloc]
      initWithRanges:{"AAAAAAAA", "BBBBBBBB", "CCCCCCCCCC"}];
  queue.Push(data);
  queue.Push([@"DDDDDD" dataUsingEncoding:NSUTF8StringEncoding]);
  queue.Push([@"EEEEEE" dataUsingEncoding:NSUTF8StringEncoding]);

  auto write_to_pipe = base::BindLambdaForTesting(
      [&producer](base::span<const uint8_t> slice, size_t& bytes_written) {
        return producer->WriteData(slice, MOJO_WRITE_DATA_FLAG_NONE,
                                   bytes_written);
      });

  EXPECT_EQ(queue.Consume(write_to_pipe), MOJO_RESULT_SHOULD_WAIT);
  EXPECT_FALSE(queue.empty());

  std::string received;
  auto drain_pipe = [&]() {
    std::vector<uint8_t> buffer(kPipeCapacity);
    while (true) {
      size_t bytes_read = 0;
      MojoResult rv =
          consumer->ReadData(MOJO_READ_DATA_FLAG_NONE, buffer, bytes_read);
      if (rv == MOJO_RESULT_SHOULD_WAIT) {
        break;
      }
      ASSERT_EQ(rv, MOJO_RESULT_OK);
      received.append(
          base::as_string_view(base::span(buffer).first(bytes_read)));
    }
  };

  drain_pipe();
  EXPECT_EQ(received, "AAAAAAAABBBBBBBB");

  EXPECT_EQ(queue.Consume(write_to_pipe), MOJO_RESULT_SHOULD_WAIT);
  EXPECT_FALSE(queue.empty());

  drain_pipe();
  EXPECT_EQ(received, "AAAAAAAABBBBBBBBCCCCCCCCCCDDDDDD");

  EXPECT_EQ(queue.Consume(write_to_pipe), MOJO_RESULT_OK);
  EXPECT_TRUE(queue.empty());

  drain_pipe();
  EXPECT_EQ(received, "AAAAAAAABBBBBBBBCCCCCCCCCCDDDDDDEEEEEE");
}

}  // namespace updater
