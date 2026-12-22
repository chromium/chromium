// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/net/features.h"

namespace features {

// Unconditionally send TLS Trust Anchor IDs for trusted Merkle Tree
// Certificate CA from the builtin certificate manager and enterprise policies.
// Note that sending a non-standard TAI list may be used as a tracking
// fingerprint, so this feature should not be enabled by default without
// careful consideration and/or changes to the implementation.
BASE_FEATURE(kTlsTrustAnchorIdsForLocalMtcCas,
             base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace features
