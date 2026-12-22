// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/frame/frame_name_digest.h"

#include <array>
#include <cstddef>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/containers/to_array.h"
#include "third_party/blink/renderer/platform/crypto.h"

namespace blink {

namespace {

constexpr size_t kDigestSize = std::tuple_size_v<FrameNameDigest>;

static_assert(kDigestSize == 32,
              "FrameNameDigest must match the size of SHA-256");

}  // namespace

std::optional<FrameNameDigest> ComputeFrameNameDigest(const String& name) {
  if (name.empty()) {
    return std::nullopt;
  }
  // Pages control both names being compared, so the digest must be collision
  // resistant. Names are converted to UTF-8 leniently, as they were when the
  // name itself was replicated, so that comparisons behave the same.
  Digestor digestor(HashAlgorithm::kSha256);
  digestor.UpdateUtf8(name, Utf8ConversionMode::kLenient);
  DigestValue digest;
  CHECK(digestor.Finish(digest));
  return base::ToArray<kDigestSize>(digest);
}

}  // namespace blink
