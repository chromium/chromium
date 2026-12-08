// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_MODEL_PREFS_LOCAL_STATE_PREFS_H_
#define IOS_CHROME_BROWSER_SHARED_MODEL_PREFS_LOCAL_STATE_PREFS_H_

class PrefRegistrySimple;
class PrefService;

// Registers all prefs that will be used via the local state PrefService.
void RegisterLocalStatePrefs(PrefRegistrySimple* registry);

// Migrate/cleanup deprecated prefs in local state. Over time, long deprecated
// prefs should be removed as new ones are added, but this call should never go
// away (even if it becomes an empty call for some time) as it should remain
// *the* place to drop deprecated local state prefs at.
void MigrateObsoleteLocalStatePrefs(PrefService* prefs);

// Migrate/cleanup deprecated prefs from the standard NSUserDefault store. Over
// time, long deprecated prefs should be removed as new ones are added, but this
// call should never go away (even if it becomes an empty call for some time) as
// it should remain *the* place to drop deprecated NSUserDefault at.
void MigrateObsoleteUserDefault();

#endif  // IOS_CHROME_BROWSER_SHARED_MODEL_PREFS_LOCAL_STATE_PREFS_H_
