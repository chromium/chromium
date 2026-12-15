// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/features.h"

namespace text_selection::features {

BASE_FEATURE(kTextSelectionActions, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(int, kMaxExtraSelectionChars, &kTextSelectionActions, 15);

BASE_FEATURE_PARAM(bool, kEnableForeignTimezone, &kTextSelectionActions, true);

}  // namespace text_selection::features
