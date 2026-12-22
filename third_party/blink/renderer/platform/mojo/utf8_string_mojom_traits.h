// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_MOJO_UTF8_STRING_MOJOM_TRAITS_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_MOJO_UTF8_STRING_MOJOM_TRAITS_H_

#include "base/dcheck_is_on.h"
// Required to serialize the `blink::String` returned by `data()`.
#include "mojo/public/cpp/bindings/string_traits_wtf.h"
#include "mojo/public/cpp/bindings/struct_traits.h"
#include "mojo/public/mojom/base/utf8_string.mojom-shared.h"
#include "third_party/blink/renderer/platform/platform_export.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace mojo {

template <>
struct PLATFORM_EXPORT
    StructTraits<mojo_base::mojom::Utf8StringDataView, blink::String> {
  static bool IsNull(const blink::String& input) { return input.IsNull(); }
  static void SetToNull(blink::String* output) { *output = blink::String(); }

#if DCHECK_IS_ON()
  static const blink::String& data(const blink::String& input);
#else
  static const blink::String& data(const blink::String& input) { return input; }
#endif

  static bool Read(mojo_base::mojom::Utf8StringDataView data,
                   blink::String* out);
};

}  // namespace mojo

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_MOJO_UTF8_STRING_MOJOM_TRAITS_H_
