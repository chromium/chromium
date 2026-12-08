// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/wtf/atomic_operations.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/memory/raw_ref.h"
#include "base/memory/raw_span.h"
#include "base/threading/simple_thread.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace blink {

class AtomicOperationsTest : public ::testing::Test {};

template <size_t kBufferSize, size_t kAlignment, typename CopyMethod>
void TestCopyImpl(CopyMethod copy) {
  alignas(kAlignment) std::array<uint8_t, kBufferSize> src;
  for (size_t i = 0; i < kBufferSize; ++i) {
    src[i] = static_cast<uint8_t>(i + 1);
  }
  // Allocating extra memory before and after the buffer to make sure the
  // atomic memcpy doesn't exceed the buffer in any direction.
  alignas(kAlignment) std::array<uint8_t, kBufferSize + (2 * sizeof(size_t))>
      tgt;
  std::ranges::fill(tgt, 0);
  auto target_span = base::span(tgt);
  // SAFETY: `target_span` is constructed from `tgt` which has size `kBufferSize
  // + (2 * sizeof(size_t))`. Therefore, `subspan(sizeof(size_t))` is within
  // bounds and has at least `kBufferSize` elements. The `copy` function will
  // only access `kBufferSize` bytes, which is the size of `src` and is less
  // than or equal to the size of the target subspan.
  UNSAFE_BUFFERS(copy(target_span.subspan(sizeof(size_t)).data(), src.data()));
  // Check nothing before the buffer was changed
  size_t v;
  base::byte_span_from_ref(v).copy_from(target_span.first(sizeof(size_t)));
  EXPECT_EQ(0u, v);
  // Check buffer was copied correctly
  EXPECT_EQ(src, target_span.subspan(sizeof(size_t), kBufferSize));
  // Check nothing after the buffer was changed
  base::byte_span_from_ref(v).copy_from(target_span.last(sizeof(size_t)));
  EXPECT_EQ(0u, v);
}

// Tests for AtomicReadMemcpy
template <size_t buffer_size, size_t alignment>
void TestAtomicReadMemcpy() {
  TestCopyImpl<buffer_size, alignment>(
      AtomicReadMemcpy<buffer_size, alignment>);
}

TEST_F(AtomicOperationsTest, AtomicReadMemcpy_UINT8T) {
  TestAtomicReadMemcpy<sizeof(uint8_t), sizeof(uint32_t)>();
  TestAtomicReadMemcpy<sizeof(uint8_t), sizeof(uintptr_t)>();
}
TEST_F(AtomicOperationsTest, AtomicReadMemcpy_UINT16T) {
  TestAtomicReadMemcpy<sizeof(uint16_t), sizeof(uint32_t)>();
  TestAtomicReadMemcpy<sizeof(uint16_t), sizeof(uintptr_t)>();
}
TEST_F(AtomicOperationsTest, AtomicReadMemcpy_UINT32T) {
  TestAtomicReadMemcpy<sizeof(uint32_t), sizeof(uint32_t)>();
  TestAtomicReadMemcpy<sizeof(uint32_t), sizeof(uintptr_t)>();
}
TEST_F(AtomicOperationsTest, AtomicReadMemcpy_UINT64T) {
  TestAtomicReadMemcpy<sizeof(uint64_t), sizeof(uint32_t)>();
  TestAtomicReadMemcpy<sizeof(uint64_t), sizeof(uintptr_t)>();
}

TEST_F(AtomicOperationsTest, AtomicReadMemcpy_17Bytes) {
  TestAtomicReadMemcpy<17, sizeof(uint32_t)>();
  TestAtomicReadMemcpy<17, sizeof(uintptr_t)>();
}
TEST_F(AtomicOperationsTest, AtomicReadMemcpy_34Bytes) {
  TestAtomicReadMemcpy<34, sizeof(uint32_t)>();
  TestAtomicReadMemcpy<34, sizeof(uintptr_t)>();
}
TEST_F(AtomicOperationsTest, AtomicReadMemcpy_68Bytes) {
  TestAtomicReadMemcpy<68, sizeof(uint32_t)>();
  TestAtomicReadMemcpy<68, sizeof(uintptr_t)>();
}
TEST_F(AtomicOperationsTest, AtomicReadMemcpy_127Bytes) {
  TestAtomicReadMemcpy<127, sizeof(uint32_t)>();
  TestAtomicReadMemcpy<127, sizeof(uintptr_t)>();
}

// Tests for AtomicWriteMemcpy
template <size_t buffer_size, size_t alignment>
void TestAtomicWriteMemcpy() {
  TestCopyImpl<buffer_size, alignment>(
      AtomicWriteMemcpy<buffer_size, alignment>);
}

TEST_F(AtomicOperationsTest, AtomicWriteMemcpy_UINT8T) {
  TestAtomicWriteMemcpy<sizeof(uint8_t), sizeof(uint32_t)>();
  TestAtomicWriteMemcpy<sizeof(uint8_t), sizeof(uintptr_t)>();
}
TEST_F(AtomicOperationsTest, AtomicWriteMemcpy_UINT16T) {
  TestAtomicWriteMemcpy<sizeof(uint16_t), sizeof(uint32_t)>();
  TestAtomicWriteMemcpy<sizeof(uint16_t), sizeof(uintptr_t)>();
}
TEST_F(AtomicOperationsTest, AtomicWriteMemcpy_UINT32T) {
  TestAtomicWriteMemcpy<sizeof(uint32_t), sizeof(uint32_t)>();
  TestAtomicWriteMemcpy<sizeof(uint32_t), sizeof(uintptr_t)>();
}
TEST_F(AtomicOperationsTest, AtomicWriteMemcpy_UINT64T) {
  TestAtomicWriteMemcpy<sizeof(uint64_t), sizeof(uint32_t)>();
  TestAtomicWriteMemcpy<sizeof(uint64_t), sizeof(uintptr_t)>();
}

TEST_F(AtomicOperationsTest, AtomicWriteMemcpy_17Bytes) {
  TestAtomicWriteMemcpy<17, sizeof(uint32_t)>();
  TestAtomicWriteMemcpy<17, sizeof(uintptr_t)>();
}
TEST_F(AtomicOperationsTest, AtomicWriteMemcpy_34Bytes) {
  TestAtomicWriteMemcpy<34, sizeof(uint32_t)>();
  TestAtomicWriteMemcpy<34, sizeof(uintptr_t)>();
}
TEST_F(AtomicOperationsTest, AtomicWriteMemcpy_68Bytes) {
  TestAtomicWriteMemcpy<68, sizeof(uint32_t)>();
  TestAtomicWriteMemcpy<68, sizeof(uintptr_t)>();
}
TEST_F(AtomicOperationsTest, AtomicWriteMemcpy_127Bytes) {
  TestAtomicWriteMemcpy<127, sizeof(uint32_t)>();
  TestAtomicWriteMemcpy<127, sizeof(uintptr_t)>();
}

// Tests for AtomicMemzero
template <size_t kBufferSize, size_t kAlignment>
void TestAtomicMemzero() {
  // Allocating extra memory before and after the buffer to make sure the
  // AtomicMemzero doesn't exceed the buffer in any direction.
  alignas(kAlignment) std::array<uint8_t, kBufferSize + (2 * sizeof(size_t))>
      buf;
  std::ranges::fill(buf, ~uint8_t{0});
  auto span = base::span(buf);
  // SAFETY: `span` is constructed from `buf` which has size `kBufferSize + (2 *
  // sizeof(size_t))`. Therefore, `subspan(sizeof(size_t))` is within bounds and
  // has at least `kBufferSize` elements. `AtomicMemzero` will only zero
  // `kBufferSize` bytes, which is less than or equal to the size of the
  // subspan.
  UNSAFE_BUFFERS(AtomicMemzero<kBufferSize, kAlignment>(
      span.subspan(sizeof(size_t)).data()));
  // Check nothing before the buffer was changed
  size_t v;
  base::byte_span_from_ref(v).copy_from(span.first(sizeof(size_t)));
  EXPECT_EQ(~size_t{0}, v);
  // Check buffer was copied correctly
  static const std::array<uint8_t, kBufferSize> for_comparison = {};
  EXPECT_EQ(span.subspan(sizeof(size_t), kBufferSize), for_comparison);
  // Check nothing after the buffer was changed
  base::byte_span_from_ref(v).copy_from(span.last(sizeof(size_t)));
  EXPECT_EQ(~size_t{0}, v);
}

TEST_F(AtomicOperationsTest, AtomicMemzero_UINT8T) {
  TestAtomicMemzero<sizeof(uint8_t), sizeof(uint32_t)>();
  TestAtomicMemzero<sizeof(uint8_t), sizeof(uintptr_t)>();
}
TEST_F(AtomicOperationsTest, AtomicMemzero_UINT16T) {
  TestAtomicMemzero<sizeof(uint16_t), sizeof(uint32_t)>();
  TestAtomicMemzero<sizeof(uint16_t), sizeof(uintptr_t)>();
}
TEST_F(AtomicOperationsTest, AtomicMemzero_UINT32T) {
  TestAtomicMemzero<sizeof(uint32_t), sizeof(uint32_t)>();
  TestAtomicMemzero<sizeof(uint32_t), sizeof(uintptr_t)>();
}
TEST_F(AtomicOperationsTest, AtomicMemzero_UINT64T) {
  TestAtomicMemzero<sizeof(uint64_t), sizeof(uint32_t)>();
  TestAtomicMemzero<sizeof(uint64_t), sizeof(uintptr_t)>();
}

TEST_F(AtomicOperationsTest, AtomicMemzero_17Bytes) {
  TestAtomicMemzero<17, sizeof(uint32_t)>();
  TestAtomicMemzero<17, sizeof(uintptr_t)>();
}
TEST_F(AtomicOperationsTest, AtomicMemzero_34Bytes) {
  TestAtomicMemzero<34, sizeof(uint32_t)>();
  TestAtomicMemzero<34, sizeof(uintptr_t)>();
}
TEST_F(AtomicOperationsTest, AtomicMemzero_68Bytes) {
  TestAtomicMemzero<68, sizeof(uint32_t)>();
  TestAtomicMemzero<68, sizeof(uintptr_t)>();
}
TEST_F(AtomicOperationsTest, AtomicMemzero_127Bytes) {
  TestAtomicMemzero<127, sizeof(uint32_t)>();
  TestAtomicMemzero<127, sizeof(uintptr_t)>();
}

TEST_F(AtomicOperationsTest, RuntimeAtomicOperations) {
  alignas(sizeof(size_t)) std::array<size_t, 16> buf;
  alignas(sizeof(size_t)) std::array<size_t, 16> src;
  for (size_t i = 0; i < src.size(); ++i) {
    src[i] = static_cast<size_t>(0x1234567890ABCDEFULL + i);
  }

  // Test AtomicMemzero for 0, 1, 2, 3, 4, and 8 words.
  for (size_t words : {0u, 1u, 2u, 3u, 4u, 8u}) {
    buf.fill(0xAA);
    UNSAFE_BUFFERS(AtomicMemzero(buf.data(), words * sizeof(size_t)));
    for (size_t i = 0; i < words; ++i) {
      EXPECT_EQ(0u, buf[i]);
    }
    for (size_t i = words; i < buf.size(); ++i) {
      EXPECT_EQ(0xAA, buf[i]);
    }
  }

  // Test AtomicWriteMemcpy for 0, 1, 2, 3, 4, and 8 words.
  for (size_t words : {0u, 1u, 2u, 3u, 4u, 8u}) {
    buf.fill(0);
    UNSAFE_BUFFERS(
        AtomicWriteMemcpy(buf.data(), src.data(), words * sizeof(size_t)));
    for (size_t i = 0; i < words; ++i) {
      EXPECT_EQ(src[i], buf[i]);
    }
    for (size_t i = words; i < buf.size(); ++i) {
      EXPECT_EQ(0u, buf[i]);
    }
  }

  // Test AtomicReadMemcpy for 0, 1, 2, 3, 4, and 8 words.
  for (size_t words : {0u, 1u, 2u, 3u, 4u, 8u}) {
    buf.fill(0);
    UNSAFE_BUFFERS(
        AtomicReadMemcpy(buf.data(), src.data(), words * sizeof(size_t)));
    for (size_t i = 0; i < words; ++i) {
      EXPECT_EQ(src[i], buf[i]);
    }
    for (size_t i = words; i < buf.size(); ++i) {
      EXPECT_EQ(0u, buf[i]);
    }
  }
}

TEST_F(AtomicOperationsTest, AtomicMemzeroRange) {
  // Test range-based AtomicMemzero for size_t.
  alignas(sizeof(size_t)) std::array<size_t, 16> buf;
  for (size_t count : {0u, 1u, 2u, 3u, 4u, 8u}) {
    buf.fill(0xAA);
    UNSAFE_BUFFERS(AtomicMemzero(buf.data(), buf.data() + count));
    for (size_t i = 0; i < count; ++i) {
      EXPECT_EQ(0u, buf[i]);
    }
    for (size_t i = count; i < buf.size(); ++i) {
      EXPECT_EQ(0xAA, buf[i]);
    }
  }

  // Test range-based AtomicMemzero for uint32_t.
  alignas(sizeof(uint32_t)) std::array<uint32_t, 16> buf32;
  for (size_t count : {0u, 1u, 2u, 3u, 4u, 8u}) {
    buf32.fill(0x55);
    UNSAFE_BUFFERS(AtomicMemzero(buf32.data(), buf32.data() + count));
    for (size_t i = 0; i < count; ++i) {
      EXPECT_EQ(0u, buf32[i]);
    }
    for (size_t i = count; i < buf32.size(); ++i) {
      EXPECT_EQ(0x55, buf32[i]);
    }
  }
}

TEST_F(AtomicOperationsTest, MemcpyFromUntrustedSharedMemory) {
  std::array<uint8_t, 64> source_pattern;
  for (size_t i = 0; i < source_pattern.size(); ++i) {
    source_pattern[i] = static_cast<uint8_t>((i * 37u + 11u) & 0xFFu);
  }
  alignas(16) std::array<uint8_t, 64> shared_storage = source_pattern;
  base::span<const uint8_t> shared_span = shared_storage;

  for (size_t src_offset = 0; src_offset < 16; ++src_offset) {
    for (size_t dst_offset = 0; dst_offset < 8; ++dst_offset) {
      for (size_t len = 0; len <= 33; ++len) {
        alignas(16) std::array<uint8_t, 48> dst_storage;
        dst_storage.fill(0xCCu);
        base::span<uint8_t> dst =
            base::span(dst_storage).subspan(dst_offset, len);
        base::span<const uint8_t> src = shared_span.subspan(src_offset, len);

        MemcpyFromUntrustedSharedMemory(dst, src);

        EXPECT_EQ(dst, base::span(source_pattern).subspan(src_offset, len));
        EXPECT_TRUE(
            std::ranges::all_of(base::span(dst_storage).first(dst_offset),
                                [](uint8_t b) { return b == 0xCCu; }));
        EXPECT_TRUE(std::ranges::all_of(
            base::span(dst_storage).subspan(dst_offset + len),
            [](uint8_t b) { return b == 0xCCu; }));
      }
    }
  }

  // Exercise concurrent relaxed atomic stores on a background thread while
  // copying an unaligned subspan.
  class WriterThread : public base::SimpleThread {
   public:
    WriterThread(base::span<uint8_t> target, std::atomic<bool>& stop)
        : base::SimpleThread("MemcpyFromUntrustedSharedMemoryWriter"),
          target_(target),
          stop_(stop) {}

    void Run() override {
      uint8_t value = 0x11u;
      while (!stop_->load(std::memory_order_relaxed)) {
        value ^= 0x33u;
        for (uint8_t& byte : target_) {
          std::atomic_ref<uint8_t>(byte).store(value,
                                               std::memory_order_relaxed);
        }
      }
    }

   private:
    const base::raw_span<uint8_t> target_;
    const base::raw_ref<std::atomic<bool>> stop_;
  };

  std::atomic<bool> stop_writer{false};
  WriterThread writer(shared_storage, stop_writer);
  writer.Start();

  std::array<uint8_t, 29> snapshot;
  for (int i = 0; i < 64; ++i) {
    MemcpyFromUntrustedSharedMemory(
        snapshot, base::span(shared_storage).subspan(3u, 29u));
    for (size_t j = 0; j < snapshot.size(); ++j) {
      const uint8_t b = snapshot[j];
      EXPECT_TRUE(b == 0x11u || b == 0x22u || b == source_pattern[3u + j]);
    }
  }

  stop_writer.store(true, std::memory_order_relaxed);
  writer.Join();
}

}  // namespace blink
