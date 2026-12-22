// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AI_PROTOTYPING_UTILS_STREAM_TRANSPORT_UTIL_H_
#define IOS_CHROME_BROWSER_AI_PROTOTYPING_UTILS_STREAM_TRANSPORT_UTIL_H_

#include "components/stream_transport/public/common.h"

namespace ai_prototyping {

// Returns a string representation of `error` for display in the prototyping UI.
const char* StartClientSessionErrorToString(
    stream_transport::StartClientSessionError error);

}  // namespace ai_prototyping

#endif  // IOS_CHROME_BROWSER_AI_PROTOTYPING_UTILS_STREAM_TRANSPORT_UTIL_H_
