// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PUSH_MESSAGING_PUSH_MESSAGING_FEATURES_H_
#define COMPONENTS_PUSH_MESSAGING_PUSH_MESSAGING_FEATURES_H_

#include "base/feature_list.h"

namespace features {

// Feature flag to disallow creation of push messages with GCM Sender IDs.
BASE_DECLARE_FEATURE(kPushMessagingDisallowSenderIDs);

// Feature flag to control use of new /wp/ path based Webpush endpoints.
BASE_DECLARE_FEATURE(kPushMessagingGcmEndpointWebpushPath);

// Feature flag to create ML-DSA-44 keys that authenticate requests to the Web
// Push subscription service (go/wps-auth).
BASE_DECLARE_FEATURE(kPushMessagingWebPushPQC);

}  // namespace features

#endif  // COMPONENTS_PUSH_MESSAGING_PUSH_MESSAGING_FEATURES_H_
