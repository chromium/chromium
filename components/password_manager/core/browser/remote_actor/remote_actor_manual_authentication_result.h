// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_REMOTE_ACTOR_REMOTE_ACTOR_MANUAL_AUTHENTICATION_RESULT_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_REMOTE_ACTOR_REMOTE_ACTOR_MANUAL_AUTHENTICATION_RESULT_H_

#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"

namespace password_manager {

// Outcome of a remote actor manual authentication request
// (`chrome.requestAgentManualAuthentication`).
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(RemoteActorManualAuthenticationResult)
enum class RemoteActorManualAuthenticationResult {
  kOtherError = 0,
  kSuccess = 1,
  kAccountMismatch = 2,
  kBlockedByPolicy = 3,
  kCancelled = 4,
  kUploadFailed = 5,
  kRequestAlreadyInProgress = 6,
  kMaxValue = kRequestAlreadyInProgress,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/password/enums.xml:RemoteActorManualAuthenticationResult)

// Records `result` to the aggregate
// `PasswordManager.RemoteActorManualAuthentication.Result` histogram and to the
// per-actor
// `PasswordManager.RemoteActorManualAuthentication.{ActorType}.Result`
// histogram.
void LogRemoteActorManualAuthenticationResult(
    RemoteActorManualAuthenticationResult result,
    RemoteActorType actor_type);

}  // namespace password_manager

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_REMOTE_ACTOR_REMOTE_ACTOR_MANUAL_AUTHENTICATION_RESULT_H_
