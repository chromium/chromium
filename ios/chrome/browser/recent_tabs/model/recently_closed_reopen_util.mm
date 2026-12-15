// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/recent_tabs/model/recently_closed_reopen_util.h"

#import "base/check.h"
#import "base/time/time.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"

void RecordRecentlyClosedTabReopen(PrefService* prefs) {
  CHECK(prefs);
  prefs->SetTime(prefs::kIosRecentlyClosedLastReopenTime, base::Time::Now());
}
