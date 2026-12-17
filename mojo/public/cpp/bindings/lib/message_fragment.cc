// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "mojo/public/cpp/bindings/lib/message_fragment.h"

#include <string.h>

#include "base/compiler_specific.h"

namespace mojo::internal {

void* MessageFragmentBase::AllocateFragment(size_t num_bytes) {
  DCHECK(is_null());
  Buffer* buffer = message_.payload_buffer();
  size_t new_index = buffer->Allocate(num_bytes);
  index_ = new_index;
  if (parent_index_ != 0) {
    DCHECK_GT(new_index, parent_index_);
    uint64_t* slot = buffer->Get<uint64_t>(parent_index_);
    DCHECK_EQ(*slot, 0u);
    *slot = new_index - parent_index_;
  }
  return buffer->Get<void>(new_index);
}

NOINLINE void MessageFragmentBase::AllocateUnversionedStructFragment(
    uint32_t num_bytes) {
  void* ptr = AllocateFragment(num_bytes);
  static_cast<StructHeader*>(ptr)->num_bytes = num_bytes;
}

void MessageFragmentBase::AllocateVersionedStructFragment(uint32_t num_bytes,
                                                          uint32_t version) {
  void* ptr = AllocateFragment(num_bytes);
  auto* header = static_cast<StructHeader*>(ptr);
  header->num_bytes = num_bytes;
  header->version = version;
}

void BitPackedArrayMessageFragment::AllocateArrayFragment(
    uint32_t num_bytes,
    uint32_t num_elements) {
  void* ptr = AllocateFragment(num_bytes);
  auto* header = static_cast<ArrayHeader*>(ptr);
  header->num_bytes = num_bytes;
  header->num_elements = num_elements;
}

NOINLINE void* FixedSizeArrayMessageFragment::AllocateArrayFragment(
    size_t num_elements,
    uint32_t element_size) {
  constexpr uint64_t kMaxDataBytes =
      std::numeric_limits<uint32_t>::max() - sizeof(ArrayHeader);
  CHECK(num_elements <= kMaxDataBytes &&
        uint64_t{static_cast<uint32_t>(num_elements)} * element_size <=
            kMaxDataBytes);
  const uint32_t num_bytes =
      sizeof(ArrayHeader) + static_cast<uint32_t>(num_elements) * element_size;
  void* ptr = AllocateFragment(num_bytes);
  auto* header = static_cast<ArrayHeader*>(ptr);
  header->num_bytes = num_bytes;
  header->num_elements = static_cast<uint32_t>(num_elements);
  return ptr;
}

NOINLINE void FixedSizeArrayMessageFragment::AllocateAndCopyArrayFragment(
    const void* data,
    size_t num_elements,
    uint32_t element_size) {
  void* ptr = AllocateArrayFragment(num_elements, element_size);
  if (num_elements > 0) {
    UNSAFE_TODO(memcpy(static_cast<char*>(ptr) + sizeof(ArrayHeader), data,
                       num_elements * element_size));
  }
}

}  // namespace mojo::internal
