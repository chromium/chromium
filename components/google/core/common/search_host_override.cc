// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/google/core/common/search_host_override.h"

namespace google_util {

BASE_FEATURE(kGoogleSearchHostOverride, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(std::string,
                   kGoogleSearchHostOverrideHostname,
                   &kGoogleSearchHostOverride,
                   "");

}  // namespace google_util
