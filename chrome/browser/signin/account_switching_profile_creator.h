// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SIGNIN_ACCOUNT_SWITCHING_PROFILE_CREATOR_H_
#define CHROME_BROWSER_SIGNIN_ACCOUNT_SWITCHING_PROFILE_CREATOR_H_

#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "google_apis/gaia/core_account_id.h"

static_assert(BUILDFLAG(ENABLE_DICE_SUPPORT));

class BrowserWindowInterface;
class PrefService;
class Profile;
class SigninClient;
class TemplateURLService;

namespace base {
class FilePath;
}

namespace metrics {
class ProfileMetricsService;
}

namespace syncer {
class SyncService;
}

namespace signin {

class IdentityManager;

// Outcome of `StartAccountSwitchingProfileCreation()`, passed to the
// completion callback once profile creation, browser window opening, and any
// conditional first-run experience / Profile Customization dialog finish (or
// abort).
struct AccountSwitchingProfileCreationResult {
  AccountSwitchingProfileCreationResult();
  AccountSwitchingProfileCreationResult(
      base::WeakPtr<Profile> new_profile,
      base::WeakPtr<BrowserWindowInterface> new_browser);
  AccountSwitchingProfileCreationResult(
      const AccountSwitchingProfileCreationResult&);
  AccountSwitchingProfileCreationResult& operator=(
      const AccountSwitchingProfileCreationResult&);
  AccountSwitchingProfileCreationResult(
      AccountSwitchingProfileCreationResult&&);
  AccountSwitchingProfileCreationResult& operator=(
      AccountSwitchingProfileCreationResult&&);
  ~AccountSwitchingProfileCreationResult();

  // Newly created profile signed into the target account, or null if profile
  // creation failed, was disallowed, or the profile was destroyed.
  base::WeakPtr<Profile> new_profile;
  // Open browser window for `new_profile`, or null if opening a browser window
  // failed or the window is closing / was closed before the FRE dialog
  // finished.
  base::WeakPtr<BrowserWindowInterface> new_browser;
};

using AccountSwitchingProfileCreationCallback =
    base::OnceCallback<void(AccountSwitchingProfileCreationResult)>;

// Creates a new Chrome profile signed into `target_account_id`, places it first
// in the Profile Picker order when `switches::kProfilesReordering` is enabled,
// opens a browser window with its web session cookies, and shows Profile
// Customization unless the account already has a synced custom theme (History
// Sync opt-in is skipped). Invokes `callback` asynchronously with the resulting
// profile and browser window, or null pointers on failure/abort.
//
// All `source_*` arguments must belong to a regular profile (for example, as
// guaranteed by `AccountSwitchingManagerFactory`). `source_prefs`,
// `source_signin_client`, `source_identity_manager`,
// `source_profile_metrics_service`, and `source_template_url_service` must be
// non-null, and `source_profile_path` must be non-empty. `source_sync_service`
// may be null (e.g. when Sync is disabled via `--disable-sync`). Only
// `source_identity_manager` is observed asynchronously (until the new profile
// is created or `OnIdentityManagerShutdown()` fires); the remaining pointers
// are used only synchronously during this call.
void StartAccountSwitchingProfileCreation(
    PrefService* source_prefs,
    SigninClient* source_signin_client,
    IdentityManager* source_identity_manager,
    syncer::SyncService* source_sync_service,
    metrics::ProfileMetricsService* source_profile_metrics_service,
    const TemplateURLService* source_template_url_service,
    const base::FilePath& source_profile_path,
    const CoreAccountId& target_account_id,
    AccountSwitchingProfileCreationCallback callback);

}  // namespace signin

#endif  // CHROME_BROWSER_SIGNIN_ACCOUNT_SWITCHING_PROFILE_CREATOR_H_
