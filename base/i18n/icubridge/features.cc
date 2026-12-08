// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/i18n/icubridge/features.h"

namespace base::i18n {

BASE_FEATURE(kUseIcu4xNormalizer, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kUseIcu4xTransliterator, base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace base::i18n
