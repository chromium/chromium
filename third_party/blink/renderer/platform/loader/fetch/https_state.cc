// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/loader/fetch/https_state.h"

#include "base/feature_list.h"
#include "third_party/blink/renderer/platform/loader/fetch/https_state_features.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"

namespace blink {

BASE_FEATURE(kHttpsStateFromPrecursorOrigin, base::FEATURE_ENABLED_BY_DEFAULT);

HttpsState CalculateHttpsState(const SecurityOrigin* security_origin,
                               std::optional<HttpsState> parent_https_state) {
  if (security_origin) {
    if (security_origin->Protocol() == "https") {
      return HttpsState::kModern;
    }
    if (security_origin->IsOpaque() &&
        security_origin->GetOriginOrPrecursorOriginIfOpaque()->Protocol() ==
            "https" &&
        base::FeatureList::IsEnabled(kHttpsStateFromPrecursorOrigin)) {
      return HttpsState::kModern;
    }
  }

  if (parent_https_state && *parent_https_state != HttpsState::kNone)
    return *parent_https_state;

  return HttpsState::kNone;
}

}  // namespace blink
