// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_saving_result.h"

#include <optional>
#include <string_view>

#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_utils.h"

namespace password_manager {

namespace {

std::string_view GetSaveModeHistogramSuffix(
    RemoteActorCredentialSavingMode save_mode) {
  // LINT.IfChange(RemoteActorCredentialSavingModeVariants)
  switch (save_mode) {
    case RemoteActorCredentialSavingMode::kGpmOnly:
      return ".GpmOnly";
    case RemoteActorCredentialSavingMode::kPassboxOnly:
      return ".PassboxOnly";
    case RemoteActorCredentialSavingMode::kGpmAndPassbox:
      return ".GpmAndPassbox";
  }
  // LINT.ThenChange(//tools/metrics/histograms/metadata/password/histograms.xml:RemoteActorCredentialSavingModeVariants)
  NOTREACHED();
}

}  // namespace

void LogRemoteActorCredentialSavingResult(
    RemoteActorCredentialSavingResult result,
    std::optional<RemoteActorType> actor_type,
    std::optional<RemoteActorCredentialSavingMode> save_mode) {
  base::UmaHistogramEnumeration(
      "PasswordManager.RemoteActorCredentialSaving.Result", result);

  const std::string_view mode_suffix =
      save_mode.has_value() ? GetSaveModeHistogramSuffix(*save_mode) : "";
  if (!mode_suffix.empty()) {
    base::UmaHistogramEnumeration(
        base::StrCat({"PasswordManager.RemoteActorCredentialSaving",
                      mode_suffix, ".Result"}),
        result);
  }

  if (actor_type.has_value()) {
    const std::string_view actor_token =
        GetRemoteActorTypeHistogramToken(*actor_type);
    base::UmaHistogramEnumeration(
        base::StrCat({"PasswordManager.RemoteActorCredentialSaving.",
                      actor_token, ".Result"}),
        result);
    if (!mode_suffix.empty()) {
      base::UmaHistogramEnumeration(
          base::StrCat({"PasswordManager.RemoteActorCredentialSaving.",
                        actor_token, mode_suffix, ".Result"}),
          result);
    }
  }
}

}  // namespace password_manager
