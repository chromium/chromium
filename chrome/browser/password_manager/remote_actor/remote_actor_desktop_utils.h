// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PASSWORD_MANAGER_REMOTE_ACTOR_REMOTE_ACTOR_DESKTOP_UTILS_H_
#define CHROME_BROWSER_PASSWORD_MANAGER_REMOTE_ACTOR_REMOTE_ACTOR_DESKTOP_UTILS_H_

#include <memory>
#include <string_view>

#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"

class GURL;
class Profile;

namespace password_manager {

class PasswordStoreInterface;
class RemoteActorCredentialSavingController;
struct RemoteActorConfig;

// Checks if the enterprise `PasswordManagerBlocklist` policy disallows saving
// credentials for `url`.
bool IsUrlDisallowedByPasswordManagerBlocklist(Profile* profile,
                                               const GURL& url);

// Checks if enterprise policy (`GeminiSparkSettings` for `kGemini`,
// `AIModeSettings` for `kSearch`) permits remote actor credential sharing.
bool IsAllowedByRemoteActorPolicy(Profile* profile, RemoteActorType actor_type);

// Returns the active synced password store when password saving is enabled,
// `profile`'s signed-in primary account matches `gaia_id` (with no persistent
// auth error), the sync vault is unlocked, and the store is ready for saving,
// or `nullptr` otherwise.
PasswordStoreInterface* GetReadySyncedPasswordStoreForProfile(
    Profile* profile,
    std::string_view gaia_id);

// Creates a `RemoteActorCredentialSavingController` wired to `profile`'s
// services and configured with `actor_config`. `profile` must not be
// off-the-record.
std::unique_ptr<RemoteActorCredentialSavingController>
CreateRemoteActorSavingController(Profile* profile,
                                  const RemoteActorConfig& actor_config);

}  // namespace password_manager

#endif  // CHROME_BROWSER_PASSWORD_MANAGER_REMOTE_ACTOR_REMOTE_ACTOR_DESKTOP_UTILS_H_
