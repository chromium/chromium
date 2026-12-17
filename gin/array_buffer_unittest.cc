// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gin/array_buffer.h"

#include <array>
#include <cstdint>
#include <utility>

#include "base/check_op.h"
#include "base/containers/span.h"
#include "build/build_config.h"
#include "gin/per_isolate_data.h"
#include "gin/public/isolate_holder.h"
#include "gin/test/v8_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "v8/include/v8-array-buffer.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-typed-array.h"

namespace gin {

using ArrayBufferTest = V8Test;

namespace {
const size_t kBufferLength = 65536;
}

// Make sure we can allocate, access and free memory.
TEST_F(ArrayBufferTest, AllocateAndFreeBuffer) {
  v8::Isolate* const isolate = instance_->isolate();
  v8::ArrayBuffer::Allocator* const allocator =
      PerIsolateData::From(isolate)->allocator();

  void* buffer = allocator->Allocate(kBufferLength);
  char* buffer0 = reinterpret_cast<char*>(buffer);
  *buffer0 = '0';  // ASCII zero
  CHECK_EQ('0', *buffer0);
  allocator->Free(buffer, kBufferLength);
}

TEST_F(ArrayBufferTest, SpanAccessors) {
  v8::Isolate* const isolate = instance_->isolate();
  v8::HandleScope handle_scope(isolate);
  v8::Context::Scope context_scope(context_.Get(isolate));

  ArrayBuffer default_buffer;
  EXPECT_TRUE(default_buffer.span().empty());
  EXPECT_TRUE(std::as_const(default_buffer).span().empty());

  ArrayBufferView default_view;
  EXPECT_TRUE(default_view.span().empty());
  EXPECT_TRUE(std::as_const(default_view).span().empty());

  v8::Local<v8::ArrayBuffer> zero_v8_buffer = v8::ArrayBuffer::New(isolate, 0);
  ArrayBuffer zero_buffer(zero_v8_buffer);
  EXPECT_TRUE(zero_buffer.span().empty());
  EXPECT_TRUE(std::as_const(zero_buffer).span().empty());

  constexpr std::array<uint8_t, 8> kBytes = {1, 2, 3, 4, 5, 6, 7, 8};
  v8::Local<v8::ArrayBuffer> v8_buffer =
      v8::ArrayBuffer::New(isolate, kBytes.size());
  ArrayBuffer buffer(v8_buffer);
  buffer.span().copy_from(kBytes);
  EXPECT_THAT(std::as_const(buffer).span(), testing::ElementsAreArray(kBytes));
  EXPECT_THAT(base::span(v8_buffer->ByteSpan()),
              testing::ElementsAreArray(kBytes));

  v8::Local<v8::Uint8Array> v8_view = v8::Uint8Array::New(v8_buffer, 2, 4);
  ArrayBufferView view(v8_view);
  EXPECT_THAT(std::as_const(view).span(), testing::ElementsAre(3, 4, 5, 6));
  view.span()[0] = 99;
  EXPECT_EQ(std::as_const(buffer).span()[2], 99);
}

}  // namespace gin
