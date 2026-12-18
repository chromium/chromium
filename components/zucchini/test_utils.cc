// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/zucchini/test_utils.h"

#include <stddef.h>
#include <stdint.h>

#include <ios>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "build/build_config.h"

#if defined(ARCH_CPU_64_BITS) && BUILDFLAG(IS_WIN)
#include <windows.h>
#elif defined(ARCH_CPU_64_BITS) && BUILDFLAG(IS_POSIX)
#include <sys/mman.h>
#endif  // defined(ARCH_CPU_64_BITS) && BUILDFLAG(IS_WIN)

namespace zucchini {

std::vector<uint8_t> ParseHexString(const std::string& hex_string) {
  std::vector<uint8_t> ret;
  std::istringstream iss(hex_string);
  iss >> std::hex;
  uint32_t temp = 0;  // Cannot be uint8_t: istringstream treats this as char!
  while (iss >> temp) {
    CHECK_LE(temp, 0xFFU);
    ret.push_back(temp);
  }
  return ret;
}

std::optional<ScopedVirtualBuffer> ScopedVirtualBuffer::Create(
    [[maybe_unused]] size_t size) {
#if defined(ARCH_CPU_64_BITS) && BUILDFLAG(IS_WIN)
  void* mapped = VirtualAlloc(nullptr, size, MEM_RESERVE, PAGE_NOACCESS);
  if (mapped == nullptr) {
    return std::nullopt;
  }
  // SAFETY: A non-null `VirtualAlloc()` result reserves `size` contiguous
  // bytes at `mapped`. The pages are `PAGE_NOACCESS` and must not be
  // dereferenced.
  return ScopedVirtualBuffer(
      UNSAFE_BUFFERS(base::span(static_cast<uint8_t*>(mapped), size)));
#elif defined(ARCH_CPU_64_BITS) && BUILDFLAG(IS_POSIX)
  void* mapped = mmap(nullptr, size, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
  if (mapped == MAP_FAILED) {
    return std::nullopt;
  }
  // SAFETY: A successful `mmap()` result reserves `size` contiguous bytes at
  // `mapped`. The pages are `PROT_NONE` and must not be dereferenced.
  return ScopedVirtualBuffer(
      UNSAFE_BUFFERS(base::span(static_cast<uint8_t*>(mapped), size)));
#else
  return std::nullopt;
#endif  // defined(ARCH_CPU_64_BITS) && BUILDFLAG(IS_WIN)
}

ScopedVirtualBuffer::ScopedVirtualBuffer(base::span<uint8_t> span)
    : span_(span) {}

ScopedVirtualBuffer::ScopedVirtualBuffer(ScopedVirtualBuffer&& other) noexcept
    : span_(std::exchange(other.span_, {})) {}

ScopedVirtualBuffer& ScopedVirtualBuffer::operator=(
    ScopedVirtualBuffer&& other) noexcept {
  if (this != &other) {
    Reset();
    span_ = std::exchange(other.span_, {});
  }
  return *this;
}

ScopedVirtualBuffer::~ScopedVirtualBuffer() {
  Reset();
}

void ScopedVirtualBuffer::Reset() {
  if (!span_.empty()) {
#if defined(ARCH_CPU_64_BITS) && BUILDFLAG(IS_WIN)
    CHECK(VirtualFree(span_.data(), 0, MEM_RELEASE));
#elif defined(ARCH_CPU_64_BITS) && BUILDFLAG(IS_POSIX)
    CHECK_EQ(munmap(span_.data(), span_.size()), 0);
#endif  // defined(ARCH_CPU_64_BITS) && BUILDFLAG(IS_WIN)
    span_ = {};
  }
}

}  // namespace zucchini
