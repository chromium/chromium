// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_BIDI_MAPPER_FEATURES_H_
#define COMPONENTS_BIDI_MAPPER_FEATURES_H_

#include "base/feature_list.h"

namespace bidi_mapper::features {

// TODO(crbug.com/585298118): Limiting connections to restricted sessions only,
// target and URL restrictions, an active automation indicator, permission
// warnings, and decoupling from DevTools availability policy will follow before
// enabling by default.
BASE_DECLARE_FEATURE(kChromeDriverExtensionApi);

}  // namespace bidi_mapper::features

#endif  // COMPONENTS_BIDI_MAPPER_FEATURES_H_
