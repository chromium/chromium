// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/remote_actor/remote_actor_manual_authentication_result.h"

#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_utils.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"

namespace password_manager {

void LogRemoteActorManualAuthenticationResult(
    RemoteActorManualAuthenticationResult result,
    RemoteActorType actor_type) {
  base::UmaHistogramEnumeration(
      "PasswordManager.RemoteActorManualAuthentication.Result", result);
  base::UmaHistogramEnumeration(
      base::StrCat({"PasswordManager.RemoteActorManualAuthentication.",
                    GetRemoteActorTypeHistogramToken(actor_type), ".Result"}),
      result);
}

}  // namespace password_manager
