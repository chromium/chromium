// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/mojo/utf8_string_mojom_traits.h"

#include <string_view>
#include <utility>

#include "base/dcheck_is_on.h"
#include "mojo/public/cpp/bindings/string_traits_string_piece.h"
#include "mojo/public/mojom/base/utf8_string.mojom-shared.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

#if DCHECK_IS_ON()
#include "base/check.h"
#include "third_party/blink/renderer/platform/wtf/text/utf16.h"
#endif

namespace mojo {

#if DCHECK_IS_ON()
// static
const blink::String&
StructTraits<mojo_base::mojom::Utf8StringDataView, blink::String>::data(
    const blink::String& input) {
  // Mojo checks `IsNull()` before calling `data()`.
  DCHECK(!input.IsNull());
  // 8-bit `blink::String` holds Latin-1 code points (U+0000..U+00FF), which are
  // always Unicode scalar values; 16-bit strings must have no lone surrogates.
  DCHECK(input.Is8Bit() || blink::IsWellFormed(input.Span16()));
  return input;
}
#endif

// static
bool StructTraits<mojo_base::mojom::Utf8StringDataView, blink::String>::Read(
    mojo_base::mojom::Utf8StringDataView data,
    blink::String* out) {
  std::string_view utf8;
  if (!data.ReadData(&utf8)) {
    return false;
  }
  // `blink::String::FromUtf8()` validates UTF-8 strictly while allowing
  // Unicode noncharacters, matching `base::IsStringUTF8AllowingNoncharacters()`
  // in `StructTraits<mojo_base::mojom::Utf8StringDataView, std::string>::Read`
  // (mojo/public/cpp/base/utf8_string_mojom_traits.cc), and returns a null
  // `blink::String` on invalid bytes (matching
  // `StringTraits<blink::String>::Read()`).
  auto result = blink::String::FromUtf8(utf8);
  if (result.IsNull()) {
    return false;
  }
  *out = std::move(result);
  return true;
}

}  // namespace mojo
