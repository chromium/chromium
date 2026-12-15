// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/push_messaging/push_messaging_features.h"

namespace features {

BASE_FEATURE(kPushMessagingDisallowSenderIDs,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kPushMessagingGcmEndpointWebpushPath,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kPushMessagingWebPushPQC, base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace features
