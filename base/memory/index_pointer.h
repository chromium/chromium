// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_MEMORY_INDEX_POINTER_H_
#define BASE_MEMORY_INDEX_POINTER_H_

#include <stddef.h>
#include <stdint.h>

#include <iterator>
#include <type_traits>

#include "base/check.h"
#include "base/containers/span.h"

namespace base {

namespace memory_internal {

// Determines the minimum unsigned integer type needed to hold `kSize`.
template <size_t kSize>
struct IndexTypeForSize {
 private:
  static constexpr auto Helper() {
    if constexpr (kSize <= UINT8_MAX) {
      return uint8_t();
    } else if constexpr (kSize <= UINT16_MAX) {
      return uint16_t();
    } else if constexpr (kSize <= UINT32_MAX) {
      return uint32_t();
    } else {
      return size_t();
    }
  }

 public:
  using Type = decltype(Helper());
};

}  // namespace memory_internal

namespace subtle {

// An IndexPointer stores a pointer into a static array `kBase` as a compact
// unsigned index.
//
// See StringSlice and StringTable for similar types specialized for strings.
//
// This should only be used for pointers which are:
//
//  - constant
//  - stored in statically-allocated objects
//  - accessed rarely
//
// Storing pointers in this form avoids relocations, which saves disk space and
// allows storing data structures containing them in `.rodata` (which is truly a
// straight read-only mapping of clean file pages that the OS can discard
// anytime) instead of in `.data.rel.ro` (which has copy-on-write contents
// because the runtime linker writes into it).
//
// This is inspired by how the Linux kernel stores its kallsyms symbol table to
// avoid processing lots of relocations on boot and bloating the kernel image,
// though Linux implements it with a code generator that emits a data-only
// assembly file:
// https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/scripts/kallsyms.c
// (See in particular write_src(), which emits some values as subtractions
// between two labels.)
template <const auto& kBase>
  requires(std::size(kBase) > 0)
class IndexPointer {
 public:
  using ValueType = std::remove_cvref_t<decltype(kBase[0])>;
  using IndexType =
      typename memory_internal::IndexTypeForSize<std::size(kBase) - 1>::Type;

  constexpr IndexPointer() = default;

  explicit constexpr IndexPointer(size_t offset)
      : offset_(static_cast<IndexType>(offset)) {
    CHECK(offset < std::size(kBase));
  }

  constexpr const ValueType& operator*() const {
    return base::span(kBase)[offset_];
  }

  // NOLINTNEXTLINE(google-explicit-constructor)
  constexpr operator const ValueType*() const {
    return &base::span(kBase)[offset_];
  }

 private:
  IndexType offset_ = 0;
};

}  // namespace subtle
}  // namespace base

#endif  // BASE_MEMORY_INDEX_POINTER_H_
