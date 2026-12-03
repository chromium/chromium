// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/process/process_info.h"

#include <unistd.h>

namespace base {

bool IsCurrentProcessUidInIsolatedRange() {
  // Matches Android's Process.isIsolatedUid using hard-coded UID range
  // constants (UserHandle.PER_USER_RANGE = 100000,
  // Process.FIRST_APP_ZYGOTE_ISOLATED_UID = 90000,
  // Process.LAST_ISOLATED_UID = 99999).
  constexpr uid_t kPerUserRange = 100000;
  constexpr uid_t kFirstAppZygoteIsolatedUid = 90000;
  constexpr uid_t kLastIsolatedUid = 99999;
  const uid_t app_id = getuid() % kPerUserRange;
  return app_id >= kFirstAppZygoteIsolatedUid && app_id <= kLastIsolatedUid;
}

}  // namespace base
