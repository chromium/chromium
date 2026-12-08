// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SAVING_RESULT_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SAVING_RESULT_H_

#include <optional>

#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"

namespace password_manager {

// Outcome of a `RemoteActorCredentialSavingController` save/share operation.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(RemoteActorCredentialSavingResult)
enum class RemoteActorCredentialSavingResult {
  kOtherError = 0,
  kSuccess = 1,
  kUserIdentityOrSyncStateInvalid = 2,
  kNoSyncOrAccountStorage = 3,
  kBlockedByPolicy = 4,
  kSharingServiceUnavailable = 5,
  kSharingFailed = 6,
  kCredentialAlreadyExists = 7,
  kCancelled = 8,
  kMaxValue = kCancelled,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/password/enums.xml:RemoteActorCredentialSavingResult)

// Target mode of a `RemoteActorCredentialSavingController` request, used as
// the `{SaveMode}` histogram variant.
enum class RemoteActorCredentialSavingMode {
  kGpmOnly,
  kPassboxOnly,
  kGpmAndPassbox,
};

// Records `result` to the aggregate
// `PasswordManager.RemoteActorCredentialSaving.Result` histogram and, when
// provided, to the `{SaveMode}` and/or `{ActorType}` variant histograms:
// - `PasswordManager.RemoteActorCredentialSaving.{SaveMode}.Result`
// - `PasswordManager.RemoteActorCredentialSaving.{ActorType}.Result`
// - `PasswordManager.RemoteActorCredentialSaving.{ActorType}.{SaveMode}.Result`
void LogRemoteActorCredentialSavingResult(
    RemoteActorCredentialSavingResult result,
    std::optional<RemoteActorType> actor_type,
    std::optional<RemoteActorCredentialSavingMode> save_mode);

}  // namespace password_manager

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SAVING_RESULT_H_
