// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_PUBLIC_COMMON_FRAME_FRAME_NAME_DIGEST_MOJOM_TRAITS_H_
#define THIRD_PARTY_BLINK_PUBLIC_COMMON_FRAME_FRAME_NAME_DIGEST_MOJOM_TRAITS_H_

#include <cstdint>

#include "base/containers/span.h"
#include "mojo/public/cpp/bindings/array_traits_span.h"
#include "mojo/public/cpp/bindings/array_traits_stl.h"
#include "mojo/public/cpp/bindings/struct_traits.h"
#include "third_party/blink/public/common/frame/frame_name_digest.h"
#include "third_party/blink/public/mojom/frame/frame_name_digest.mojom-shared.h"

namespace mojo {

template <>
struct StructTraits<blink::mojom::FrameNameDigestDataView,
                    blink::FrameNameDigest> {
  static base::span<const uint8_t, 32> digest(
      const blink::FrameNameDigest& input) {
    return input;
  }

  static bool Read(blink::mojom::FrameNameDigestDataView data,
                   blink::FrameNameDigest* out) {
    return data.ReadDigest(out);
  }
};

}  // namespace mojo

#endif  // THIRD_PARTY_BLINK_PUBLIC_COMMON_FRAME_FRAME_NAME_DIGEST_MOJOM_TRAITS_H_
