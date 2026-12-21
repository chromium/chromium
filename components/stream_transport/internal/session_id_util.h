// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_STREAM_TRANSPORT_INTERNAL_SESSION_ID_UTIL_H_
#define COMPONENTS_STREAM_TRANSPORT_INTERNAL_SESSION_ID_UTIL_H_

#include <cstddef>
#include <string_view>

#include "base/strings/string_util.h"

namespace stream_transport {

// Maximum length in bytes of any `session_id`.
inline constexpr size_t kMaxSessionIdLength = 128;

// Returns true if `session_id` is a non-empty valid UTF-8 string of at most
// `kMaxSessionIdLength` bytes.
inline bool IsValidSessionId(std::string_view session_id) {
  return !session_id.empty() && session_id.size() <= kMaxSessionIdLength &&
         base::IsStringUTF8AllowingNoncharacters(session_id);
}

}  // namespace stream_transport

#endif  // COMPONENTS_STREAM_TRANSPORT_INTERNAL_SESSION_ID_UTIL_H_
