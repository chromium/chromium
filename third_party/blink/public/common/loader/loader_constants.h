// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_PUBLIC_COMMON_LOADER_LOADER_CONSTANTS_H_
#define THIRD_PARTY_BLINK_PUBLIC_COMMON_LOADER_LOADER_CONSTANTS_H_

#include "third_party/blink/public/common/common_export.h"

namespace blink {

// HTTP header set in requests to indicate they should be marked DoNotTrack.
BLINK_COMMON_EXPORT extern const char kDoNotTrackHeader[];

// HTTP request header `Sec-GPC`, set to "1" when Global Privacy Control is
// enabled for the request.
BLINK_COMMON_EXPORT extern const char kGlobalPrivacyControlHeader[];

// These values indicate the load progress constants shared between both
// //content and //blink.
//
// Initial progress value is set to 0.1 to help provide feedback as soon as a
// load starts.
constexpr double kInitialLoadProgress = 0.1;
constexpr double kFinalLoadProgress = 1.0;

// The description of the error of a request that the network stack throttled
// (net::ERR_TEMPORARILY_THROTTLED). Blink and the DevTools code in //content
// report the same text.
inline constexpr char kThrottledErrorDescription[] =
    "Request throttled. Visit https://dev.chromium.org/throttling for more "
    "information.";

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_PUBLIC_COMMON_LOADER_LOADER_CONSTANTS_H_
