// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <unistd.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <string_view>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/jni_zero.h"

namespace jni_zero {
namespace {

// NewDirectByteBufferNoCopy returns a writable ByteBuffer, so const
// spans/containers must not implicitly convert to the span overload.
template <typename T>
concept CanCallNewDirectByteBufferNoCopy =
    requires(JNIEnv* env, T arg) { NewDirectByteBufferNoCopy(env, arg); };

static_assert(CanCallNewDirectByteBufferNoCopy<std::span<uint8_t>>);
static_assert(!CanCallNewDirectByteBufferNoCopy<std::span<const uint8_t>>);
static_assert(!CanCallNewDirectByteBufferNoCopy<const std::array<uint8_t, 4>&>);

TEST(CommonApisTest, NewDirectByteBuffer) {
  if (!GetVM()) {
    GTEST_SKIP() << "Requires an initialized JVM";
  }

  JNIEnv* env = AttachCurrentThread();

  std::array<uint8_t, 4> bytes = {1, 2, 3, 4};
  for (bool return_null_on_failure : {false, true}) {
    SCOPED_TRACE(return_null_on_failure);
    ScopedJavaLocalRef<JByteBuffer> alloc_buf =
        NewDirectByteBuffer(env, /*capacity=*/8, return_null_on_failure);
    ASSERT_TRUE(alloc_buf);
    EXPECT_NE(nullptr, env->GetDirectBufferAddress(alloc_buf.obj()));
    EXPECT_EQ(8, env->GetDirectBufferCapacity(alloc_buf.obj()));

    ScopedJavaLocalRef<JByteBuffer> copy_buf =
        NewDirectByteBufferCopying(env, bytes, return_null_on_failure);
    ASSERT_TRUE(copy_buf);
    void* copy_addr = env->GetDirectBufferAddress(copy_buf.obj());
    ASSERT_NE(nullptr, copy_addr);
    EXPECT_NE(bytes.data(), copy_addr);
    ASSERT_EQ(4, env->GetDirectBufferCapacity(copy_buf.obj()));
    // SAFETY: `copy_addr` is non-null with capacity verified equal to 4
    // (`bytes.size()`).
    EXPECT_EQ(0, JNI_ZERO_UNSAFE_BUFFERS(
                     std::memcmp(copy_addr, bytes.data(), bytes.size())));
  }

  // Also exercises the defaulted two-argument forms.
  ScopedJavaLocalRef<JByteBuffer> empty_alloc_buf =
      NewDirectByteBuffer(env, /*capacity=*/0);
  ASSERT_TRUE(empty_alloc_buf);
  EXPECT_EQ(0, env->GetDirectBufferCapacity(empty_alloc_buf.obj()));

  ScopedJavaLocalRef<JByteBuffer> empty_copy_buf =
      NewDirectByteBufferCopying(env, {});
  ASSERT_TRUE(empty_copy_buf);
  EXPECT_EQ(0, env->GetDirectBufferCapacity(empty_copy_buf.obj()));

  ScopedJavaLocalRef<JByteBuffer> raw_buf =
      NewDirectByteBufferNoCopy(env, bytes.data(), bytes.size());
  ASSERT_TRUE(raw_buf);
  EXPECT_EQ(bytes.data(), env->GetDirectBufferAddress(raw_buf.obj()));
  EXPECT_EQ(4, env->GetDirectBufferCapacity(raw_buf.obj()));

  ScopedJavaLocalRef<JByteBuffer> span_buf =
      NewDirectByteBufferNoCopy(env, bytes);
  ASSERT_TRUE(span_buf);
  EXPECT_EQ(bytes.data(), env->GetDirectBufferAddress(span_buf.obj()));
  EXPECT_EQ(4, env->GetDirectBufferCapacity(span_buf.obj()));

  // Also exercises the raw (nullptr, 0) path via the span forwarder.
  ScopedJavaLocalRef<JByteBuffer> empty_span_buf =
      NewDirectByteBufferNoCopy(env, {});
  ASSERT_TRUE(empty_span_buf);
  EXPECT_EQ(0, env->GetDirectBufferCapacity(empty_span_buf.obj()));
}

TEST(CommonApisDeathTest, NewDirectByteBufferInvalidArgs) {
  constexpr size_t kTooLarge =
      static_cast<size_t>(std::numeric_limits<int32_t>::max()) + 1;
  // Use async-signal-safe write() and trap directly instead of calling liblog
  // or locking stderr after fork(), distinguishing JNI_ZERO_CHECK from a
  // null-JNIEnv dereference.
  auto crash_on_fatal = [](LogMessageCallbackArgs args) {
    if (args.level >= kLogFatal) {
      std::string_view msg(args.message);
      [[maybe_unused]] ssize_t ignored =
          ::write(STDERR_FILENO, msg.data(), msg.size());
      JNI_ZERO_IMMEDIATE_CRASH();
    }
  };

  EXPECT_DEATH_IF_SUPPORTED(
      {
        SetLogMessageCallback(crash_on_fatal);
        (void)NewDirectByteBuffer(/*env=*/nullptr, kTooLarge);
      },
      "in_range<int32_t>\\(capacity\\)");

  // Pass a non-null address so this test isolates the capacity check from the
  // null-address check order; `byte` is never dereferenced.
  uint8_t byte = 0;
  EXPECT_DEATH_IF_SUPPORTED(
      {
        SetLogMessageCallback(crash_on_fatal);
        (void)NewDirectByteBufferNoCopy(/*env=*/nullptr, &byte, kTooLarge);
      },
      "in_range<int32_t>\\(capacity\\)");

  EXPECT_DEATH_IF_SUPPORTED(
      {
        SetLogMessageCallback(crash_on_fatal);
        (void)NewDirectByteBufferNoCopy(/*env=*/nullptr, /*address=*/nullptr,
                                        /*capacity=*/1);
      },
      "address != nullptr \\|\\| capacity == 0");
}

}  // namespace
}  // namespace jni_zero
