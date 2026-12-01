// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SAVING_RESULT_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SAVING_RESULT_H_

namespace password_manager {

// Outcome of a `RemoteActorCredentialSavingController` save/share operation.
enum class RemoteActorCredentialSavingResult {
  kOtherError = 0,
  kSuccess = 1,
  kUserIdentityOrSyncStateInvalid = 2,
  kNoSyncOrAccountStorage = 3,
  kBlockedByPolicy = 4,
  kSharingServiceUnavailable = 5,
  kSharingFailed = 6,
  kCredentialAlreadyExists = 7,
};

}  // namespace password_manager

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SAVING_RESULT_H_
