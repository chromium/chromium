// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/wtf/atomic_operations.h"

#include "base/compiler_specific.h"

#if defined(THREAD_SANITIZER)
#include <atomic>
#include <bit>
#include <cstdint>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#endif

namespace blink {

namespace {

// PRECONDITIONS: buffers pointed by `to` and `from` have `bytes` size.
template <typename AlignmentType>
UNSAFE_BUFFER_USAGE void AtomicReadMemcpyImpl(void* to,
                                              const void* from,
                                              size_t bytes) {
  constexpr size_t kAlignment = sizeof(AlignmentType);
  // Check alignment of |to| and |from|.
  DCHECK_EQ(0u, static_cast<AlignmentType>(reinterpret_cast<size_t>(to)) &
                    (kAlignment - 1));
  DCHECK_EQ(0u, static_cast<AlignmentType>(reinterpret_cast<size_t>(from)) &
                    (kAlignment - 1));
  auto* sizet_to = reinterpret_cast<AlignmentType*>(to);
  const auto* sizet_from = reinterpret_cast<const AlignmentType*>(from);
  // SAFETY: required from caller, enforced by UNSAFE_BUFFER_USAGE.
  for (; bytes >= kAlignment;
       bytes -= kAlignment, UNSAFE_BUFFERS(++sizet_to, ++sizet_from)) {
    *sizet_to = AsAtomicPtr(sizet_from)->load(std::memory_order_relaxed);
  }

  uint32_t* uint32t_to = reinterpret_cast<uint32_t*>(sizet_to);
  const uint32_t* uint32t_from = reinterpret_cast<const uint32_t*>(sizet_from);
  if (kAlignment == 8 && bytes >= 4) {
    *uint32t_to = AsAtomicPtr(uint32t_from)->load(std::memory_order_relaxed);
    bytes -= sizeof(uint32_t);
    // SAFETY: required from caller, enforced by UNSAFE_BUFFER_USAGE.
    UNSAFE_BUFFERS(++uint32t_to; ++uint32t_from);
  }

  uint8_t* uint8t_to = reinterpret_cast<uint8_t*>(uint32t_to);
  const uint8_t* uint8t_from = reinterpret_cast<const uint8_t*>(uint32t_from);
  // SAFETY: required from caller, enforced by UNSAFE_BUFFER_USAGE.
  for (; bytes > 0;
       bytes -= sizeof(uint8_t), UNSAFE_BUFFERS(++uint8t_to, ++uint8t_from)) {
    *uint8t_to = AsAtomicPtr(uint8t_from)->load(std::memory_order_relaxed);
  }
  DCHECK_EQ(0u, bytes);
}

// PRECONDITIONS: buffers pointed by `to` and `from` have `bytes` size.
template <typename AlignmentType>
UNSAFE_BUFFER_USAGE void AtomicWriteMemcpyImpl(void* to,
                                               const void* from,
                                               size_t bytes) {
  constexpr size_t kAlignment = sizeof(AlignmentType);
  // Check alignment of |to| and |from|.
  DCHECK_EQ(0u, static_cast<AlignmentType>(reinterpret_cast<size_t>(to)) &
                    (kAlignment - 1));
  DCHECK_EQ(0u, static_cast<AlignmentType>(reinterpret_cast<size_t>(from)) &
                    (kAlignment - 1));
  auto* sizet_to = reinterpret_cast<AlignmentType*>(to);
  const auto* sizet_from = reinterpret_cast<const AlignmentType*>(from);
  // SAFETY: required from caller, enforced by UNSAFE_BUFFER_USAGE.
  for (; bytes >= kAlignment;
       bytes -= kAlignment, UNSAFE_BUFFERS(++sizet_to, ++sizet_from)) {
    AsAtomicPtr(sizet_to)->store(*sizet_from, std::memory_order_relaxed);
  }

  uint32_t* uint32t_to = reinterpret_cast<uint32_t*>(sizet_to);
  const uint32_t* uint32t_from = reinterpret_cast<const uint32_t*>(sizet_from);
  if (kAlignment == 8 && bytes >= 4) {
    AsAtomicPtr(uint32t_to)->store(*uint32t_from, std::memory_order_relaxed);
    bytes -= sizeof(uint32_t);
    // SAFETY: required from caller, enforced by UNSAFE_BUFFER_USAGE.
    UNSAFE_BUFFERS(++uint32t_to; ++uint32t_from);
  }

  uint8_t* uint8t_to = reinterpret_cast<uint8_t*>(uint32t_to);
  const uint8_t* uint8t_from = reinterpret_cast<const uint8_t*>(uint32t_from);
  // SAFETY: required from caller, enforced by UNSAFE_BUFFER_USAGE.
  for (; bytes > 0;
       bytes -= sizeof(uint8_t), UNSAFE_BUFFERS(++uint8t_to, ++uint8t_from)) {
    AsAtomicPtr(uint8t_to)->store(*uint8t_from, std::memory_order_relaxed);
  }
  DCHECK_EQ(0u, bytes);
}

// PRECONDITIONS: buffer pointed by `buf` has `bytes` size.
template <typename AlignmentType>
UNSAFE_BUFFER_USAGE void AtomicMemzeroImpl(void* buf, size_t bytes) {
  constexpr size_t kAlignment = sizeof(AlignmentType);
  // Check alignment of |buf|.
  DCHECK_EQ(0u, static_cast<AlignmentType>(reinterpret_cast<size_t>(buf)) &
                    (kAlignment - 1));
  auto* sizet_buf = reinterpret_cast<AlignmentType*>(buf);
  // SAFETY: required from caller, enforced by UNSAFE_BUFFER_USAGE.
  for (; bytes >= kAlignment;
       bytes -= kAlignment, UNSAFE_BUFFERS(++sizet_buf)) {
    AsAtomicPtr(sizet_buf)->store(0, std::memory_order_relaxed);
  }

  uint32_t* uint32t_buf = reinterpret_cast<uint32_t*>(sizet_buf);
  if (kAlignment == 8 && bytes >= 4) {
    AsAtomicPtr(uint32t_buf)->store(0, std::memory_order_relaxed);
    bytes -= sizeof(uint32_t);
    // SAFETY: required from caller, enforced by UNSAFE_BUFFER_USAGE.
    UNSAFE_BUFFERS(++uint32t_buf);
  }

  uint8_t* uint8t_buf = reinterpret_cast<uint8_t*>(uint32t_buf);
  // SAFETY: required from caller, enforced by UNSAFE_BUFFER_USAGE.
  for (; bytes > 0; bytes -= sizeof(uint8_t), UNSAFE_BUFFERS(++uint8t_buf)) {
    AsAtomicPtr(uint8t_buf)->store(0, std::memory_order_relaxed);
  }
  DCHECK_EQ(0u, bytes);
}

}  // namespace

void AtomicReadMemcpySlow(void* to, const void* from, size_t bytes) {
#if defined(ARCH_CPU_64_BITS)
  const size_t mod_to = reinterpret_cast<size_t>(to) & (sizeof(size_t) - 1);
  const size_t mod_from = reinterpret_cast<size_t>(from) & (sizeof(size_t) - 1);
  if (mod_to != 0 || mod_from != 0) {
    // SAFETY: required from caller, enforced by UNSAFE_BUFFER_USAGE in header.
    UNSAFE_BUFFERS(AtomicReadMemcpyImpl<uint32_t>(to, from, bytes));
    return;
  }
#endif  // defined(ARCH_CPU_64_BITS)
  // SAFETY: required from caller, enforced by UNSAFE_BUFFER_USAGE in header.
  UNSAFE_BUFFERS(AtomicReadMemcpyImpl<uintptr_t>(to, from, bytes));
}

void AtomicWriteMemcpySlow(void* to, const void* from, size_t bytes) {
#if defined(ARCH_CPU_64_BITS)
  const size_t mod_to = reinterpret_cast<size_t>(to) & (sizeof(size_t) - 1);
  const size_t mod_from = reinterpret_cast<size_t>(from) & (sizeof(size_t) - 1);
  if (mod_to != 0 || mod_from != 0) {
    // SAFETY: required from caller, enforced by UNSAFE_BUFFER_USAGE in header.
    UNSAFE_BUFFERS(AtomicWriteMemcpyImpl<uint32_t>(to, from, bytes));
    return;
  }
#endif  // defined(ARCH_CPU_64_BITS)
  // SAFETY: required from caller, enforced by UNSAFE_BUFFER_USAGE in header.
  UNSAFE_BUFFERS(AtomicWriteMemcpyImpl<uintptr_t>(to, from, bytes));
}

void AtomicMemzeroSlow(void* buf, size_t bytes) {
#if defined(ARCH_CPU_64_BITS)
  const size_t mod = reinterpret_cast<size_t>(buf) & (sizeof(size_t) - 1);
  if (mod != 0) {
    // SAFETY: required from caller, enforced by UNSAFE_BUFFER_USAGE in header.
    UNSAFE_BUFFERS(AtomicMemzeroImpl<uint32_t>(buf, bytes));
    return;
  }
#endif  // defined(ARCH_CPU_64_BITS)
  // SAFETY: required from caller, enforced by UNSAFE_BUFFER_USAGE in header.
  UNSAFE_BUFFERS(AtomicMemzeroImpl<uintptr_t>(buf, bytes));
}

#if defined(THREAD_SANITIZER)
void MemcpyFromUntrustedSharedMemory(base::span<uint8_t> dst,
                                     base::span<const uint8_t> src) {
  CHECK_EQ(dst.size(), src.size());
  CHECK(dst.empty() ||
        reinterpret_cast<uintptr_t>(dst.data()) + dst.size() <=
            reinterpret_cast<uintptr_t>(src.data()) ||
        reinterpret_cast<uintptr_t>(src.data()) + src.size() <=
            reinterpret_cast<uintptr_t>(dst.data()));
  static_assert(std::atomic_ref<uint8_t>::required_alignment == 1);
  using Word = uintptr_t;
  static_assert(std::atomic_ref<Word>::is_always_lock_free);
  constexpr size_t kWordAlignment = std::atomic_ref<Word>::required_alignment;
  static_assert(std::has_single_bit(kWordAlignment));
  static_assert(kWordAlignment >= alignof(Word));
  static_assert(sizeof(Word) % kWordAlignment == 0);

  // C++20 std::atomic_ref<T> requires a non-const T (LWG 3508); `const_cast` is
  // safe here because only `.load(std::memory_order_relaxed)` is performed.
  while (!src.empty() && (reinterpret_cast<uintptr_t>(src.data()) &
                          (kWordAlignment - 1)) != 0) {
    uint8_t* src_byte = const_cast<uint8_t*>(src.take_first<1u>().data());
    dst.take_first<1u>()[0] =
        std::atomic_ref<uint8_t>(*src_byte).load(std::memory_order_relaxed);
  }

  while (src.size() >= sizeof(Word)) {
    Word* src_word = reinterpret_cast<Word*>(
        const_cast<uint8_t*>(src.take_first<sizeof(Word)>().data()));
    const Word word =
        std::atomic_ref<Word>(*src_word).load(std::memory_order_relaxed);
    dst.take_first<sizeof(Word)>().copy_from_nonoverlapping(
        base::byte_span_from_ref(word));
  }

  while (!src.empty()) {
    uint8_t* src_byte = const_cast<uint8_t*>(src.take_first<1u>().data());
    dst.take_first<1u>()[0] =
        std::atomic_ref<uint8_t>(*src_byte).load(std::memory_order_relaxed);
  }
}
#endif

}  // namespace blink
