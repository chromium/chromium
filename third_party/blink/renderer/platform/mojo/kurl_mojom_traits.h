// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_MOJO_KURL_MOJOM_TRAITS_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_MOJO_KURL_MOJOM_TRAITS_H_

#include <string_view>

#include "mojo/public/cpp/bindings/string_traits_string_piece.h"
#include "mojo/public/cpp/bindings/string_traits_wtf.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "url/mojom/url.mojom-shared.h"
#include "url/url_constants.h"

namespace mojo {

template <>
struct StructTraits<url::mojom::UrlDataView, ::blink::KURL> {
  static const blink::String& url(const ::blink::KURL& blinkUrl) {
    if (!blinkUrl.IsValid() ||
        blinkUrl.GetString().length() > url::kMaxURLChars) {
      return blink::g_empty_string;
    }

    return blinkUrl.GetString();
  }
  static bool Read(url::mojom::UrlDataView data, ::blink::KURL* out) {
    std::string_view url_string;
    if (!data.ReadUrl(&url_string)) {
      return false;
    }

    // Bound the raw UTF-8 wire string before decoding/parsing to match GURL
    // traits, then re-check after canonicalization since encoding (e.g.
    // percent-encoding) can expand it past `url::kMaxURLChars`.
    if (url_string.length() > url::kMaxURLChars) {
      return false;
    }

    if (url_string.empty()) {
      *out = ::blink::KURL(::blink::KURL(), blink::g_empty_string);
      return true;
    }

    blink::String blink_url_string = blink::String::FromUtf8(url_string);
    if (blink_url_string.IsNull()) {
      return false;
    }

    *out = ::blink::KURL(::blink::KURL(), blink_url_string);
    if (!out->IsValid() || out->GetString().length() > url::kMaxURLChars) {
      return false;
    }

    return true;
  }
};
}

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_MOJO_KURL_MOJOM_TRAITS_H_
