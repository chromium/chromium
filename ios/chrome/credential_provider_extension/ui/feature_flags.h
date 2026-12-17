// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_CREDENTIAL_PROVIDER_EXTENSION_UI_FEATURE_FLAGS_H_
#define IOS_CHROME_CREDENTIAL_PROVIDER_EXTENSION_UI_FEATURE_FLAGS_H_

#import <Foundation/Foundation.h>

#import <optional>

// Whether automatic passkey upgrade is enabled for the user.
BOOL IsAutomaticPasskeyUpgradeEnabled();

// Whether passkey Large Blob support is enabled.
BOOL IsPasskeyLargeBlobEnabled();

// Whether ECDSA P-384 (ES384) passkey creation is enabled.
BOOL IsPasskeyP384CreateEnabled();

// Whether ECDSA P-384 (ES384) passkey assertion is enabled. Defaults to `YES`
// when unset in user defaults, matching `kWebAuthnGpmPasskeysP384Assert`.
BOOL IsPasskeyP384AssertEnabled();

// Whether password creation is enabled for this user by preference.
BOOL IsPasswordCreationUserEnabled();

// Whether password creation enabled/disabled state is controlled by an
// enterprise policy.
BOOL IsPasswordCreationManaged();

// Whether password sync is enabled for this user.
BOOL IsPasswordSyncEnabled();

// Policy about whether passkey saving is allowed. The return value isn't set if
// the policy isn't set in user defaults. The policy itself returns `true` for
// unmanaged users, or for users whose enterprise has not configured this
// policy. IMPORTANT: If `IsPasswordCreationUserEnabled()` is `NO`, that
// supersedes this policy.
std::optional<bool> GetPasskeyCreationPolicy();

#endif  // IOS_CHROME_CREDENTIAL_PROVIDER_EXTENSION_UI_FEATURE_FLAGS_H_
