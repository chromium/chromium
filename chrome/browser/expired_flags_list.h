// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXPIRED_FLAGS_LIST_H_
#define CHROME_BROWSER_EXPIRED_FLAGS_LIST_H_

#include <stdint.h>

#include "base/containers/span.h"

namespace flags {

// Returns the sorted 32-bit FNV-1a hashes of expired flag names and their
// parallel expiration milestones. Both spans have the same length.
base::span<const uint32_t> GetExpiredFlagHashes();
base::span<const int16_t> GetExpiredFlagMilestones();

}  // namespace flags

#endif  // CHROME_BROWSER_EXPIRED_FLAGS_LIST_H_
