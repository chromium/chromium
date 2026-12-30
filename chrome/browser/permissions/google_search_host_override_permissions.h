// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PERMISSIONS_GOOGLE_SEARCH_HOST_OVERRIDE_PERMISSIONS_H_
#define CHROME_BROWSER_PERMISSIONS_GOOGLE_SEARCH_HOST_OVERRIDE_PERMISSIONS_H_

class Profile;

namespace user_prefs {
class PrefRegistrySyncable;
}

namespace permissions {

// Stores the override host that `CopyGoogleSearchPermissionsToOverrideHost()`
// last copied permissions to.
inline constexpr char kGoogleSearchHostOverridePermissionsCopiedHost[] =
    "google_search_host_override.permissions_copied_host";

// Registers the profile pref that CopyGoogleSearchPermissionsToOverrideHost()
// uses.
void RegisterGoogleSearchHostOverridePermissionsPrefs(
    user_prefs::PrefRegistrySyncable& registry);

// Copies the user's durable decisions for www.google.com to the Google search
// host override for the permissions Google Search pages use, so that those
// pages don't ask again. Copies once per override host; afterwards the two
// hosts keep separate decisions. Does nothing for non-regular profiles, on
// Android, unless the default search engine is the built-in Google engine, or
// while the override is inactive.
//
// TODO(crbug.com/598274344): Remove this, its pref, and its call sites, and
// clear the pref in MigrateObsoleteProfilePrefs(), once the
// GoogleSearchHostOverride experiment concludes.
void CopyGoogleSearchPermissionsToOverrideHost(Profile& profile);

}  // namespace permissions

#endif  // CHROME_BROWSER_PERMISSIONS_GOOGLE_SEARCH_HOST_OVERRIDE_PERMISSIONS_H_
