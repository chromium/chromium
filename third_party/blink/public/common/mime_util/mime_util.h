// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_PUBLIC_COMMON_MIME_UTIL_MIME_UTIL_H_
#define THIRD_PARTY_BLINK_PUBLIC_COMMON_MIME_UTIL_MIME_UTIL_H_

#include <string_view>
#include <vector>

#include "third_party/blink/public/common/common_export.h"

namespace blink {

// Check to see if a particular MIME type is in the list of
// supported/recognized MIME types.
bool BLINK_COMMON_EXPORT IsSupportedImageMimeType(std::string_view mime_type);
bool BLINK_COMMON_EXPORT
IsSupportedNonImageMimeType(std::string_view mime_type);
bool BLINK_COMMON_EXPORT IsUnsupportedTextMimeType(std::string_view mime_type);
bool BLINK_COMMON_EXPORT
IsSupportedJavascriptMimeType(std::string_view mime_type);
bool BLINK_COMMON_EXPORT IsWasmMIMEType(std::string_view mime_type);
bool BLINK_COMMON_EXPORT IsJSONMimeType(std::string_view mime_type);
bool BLINK_COMMON_EXPORT IsXMLMimeType(std::string_view mime_type);
bool BLINK_COMMON_EXPORT IsSVGMimeType(std::string_view mime_type);

// Convenience function.
bool BLINK_COMMON_EXPORT IsSupportedMimeType(std::string_view mime_type);

// Returns the list of supported image MIME types.
BLINK_COMMON_EXPORT std::vector<std::string_view> GetSupportedImageMimeTypes();

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_PUBLIC_COMMON_MIME_UTIL_MIME_UTIL_H_
