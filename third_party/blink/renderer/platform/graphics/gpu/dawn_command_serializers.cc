// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/graphics/gpu/dawn_command_serializers.h"

#include "ui/gl/buildflags.h"

#if BUILDFLAG(USE_DAWN)

namespace blink {

DawnNoopCommandSerializer::DawnNoopCommandSerializer() = default;
DawnNoopCommandSerializer::~DawnNoopCommandSerializer() = default;

size_t DawnNoopCommandSerializer::GetMaximumAllocationSize() const {
  return sizeof(buf_);
}

std::optional<std::span<volatile std::byte>>
DawnNoopCommandSerializer::GetCommandSpace(size_t size) {
  if (size > sizeof(buf_)) {
    return std::nullopt;
  }
  return buf_;
}

bool DawnNoopCommandSerializer::Flush() {
  return true;
}

}  // namespace blink

#endif  // BUILDFLAG(USE_DAWN)
