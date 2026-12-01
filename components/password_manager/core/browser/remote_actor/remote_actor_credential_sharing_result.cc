// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"

#include <optional>

#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_utils.h"

namespace password_manager {

void LogRemoteActorCredentialSharingResult(
    RemoteActorCredentialSharingResult result,
    std::optional<RemoteActorType> actor_type) {
  base::UmaHistogramEnumeration(
      "PasswordManager.RemoteActorCredentialSharing.Result", result);
  if (actor_type.has_value()) {
    base::UmaHistogramEnumeration(
        base::StrCat({"PasswordManager.RemoteActorCredentialSharing.",
                      GetRemoteActorTypeHistogramToken(*actor_type),
                      ".Result"}),
        result);
  }
}

}  // namespace password_manager
