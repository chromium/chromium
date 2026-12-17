// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ZUCCHINI_TEST_UTILS_H_
#define COMPONENTS_ZUCCHINI_TEST_UTILS_H_

#include <stddef.h>
#include <stdint.h>

#include <optional>
#include <string>
#include <vector>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/memory/raw_ptr_exclusion.h"
#include "components/zucchini/buffer_view.h"

namespace zucchini {

// Parses space-separated list of byte hex values into list.
std::vector<uint8_t> ParseHexString(const std::string& hex_string);

// Returns a vector that's the contatenation of two vectors of the same type.
// Elements are copied by value.
template <class T>
std::vector<T> Cat(const std::vector<T>& a, const std::vector<T>& b) {
  std::vector<T> ret(a);
  ret.insert(ret.end(), b.begin(), b.end());
  return ret;
}

// Returns a subvector of a vector. Elements are copied by value.
template <class T>
std::vector<T> Sub(const std::vector<T>& a, size_t lo, size_t hi) {
  return std::vector<T>(a.begin() + lo, a.begin() + hi);
}

// Owns an inaccessible OS virtual memory reservation for huge buffer views
// whose bytes are never accessed. Reading or writing the memory crashes.
class ScopedVirtualBuffer {
 public:
  // Reserves `size` bytes of inaccessible address space. Returns `std::nullopt`
  // if `size == 0`, the platform is unsupported, or reservation fails.
  static std::optional<ScopedVirtualBuffer> Create(size_t size);

  ScopedVirtualBuffer(const ScopedVirtualBuffer&) = delete;
  ScopedVirtualBuffer& operator=(const ScopedVirtualBuffer&) = delete;
  ScopedVirtualBuffer(ScopedVirtualBuffer&& other) noexcept;
  ScopedVirtualBuffer& operator=(ScopedVirtualBuffer&& other) noexcept;
  ~ScopedVirtualBuffer();

  // Returns a view of the reserved range, or an empty view if moved-from.
  // Accessing the underlying bytes crashes.
  ConstBufferView as_const_view() const LIFETIME_BOUND {
    return ConstBufferView(span_);
  }

  // Returns a mutable view of the reserved range, or an empty view if
  // moved-from. Accessing the underlying bytes crashes.
  MutableBufferView as_mutable_view() LIFETIME_BOUND {
    return MutableBufferView(span_);
  }

 private:
  explicit ScopedVirtualBuffer(base::span<uint8_t> span);

  void Reset();

  // Owns an inaccessible OS virtual memory reservation outside PartitionAlloc,
  // using `RAW_PTR_EXCLUSION` to skip `RawPtrAsanUnownedImpl` probes, and is
  // empty only when moved-from or after `Reset()`.
  RAW_PTR_EXCLUSION base::span<uint8_t> span_;
};

}  // namespace zucchini

#endif  // COMPONENTS_ZUCCHINI_TEST_UTILS_H_
