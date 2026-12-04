// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/client_certificates/core/profile_context_delegate_base.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check_deref.h"
#include "base/metrics/histogram_functions.h"
#include "base/sequence_checker.h"
#include "components/device_signals/core/browser/user_permission_service.h"
#include "components/enterprise/browser/identifiers/profile_id_service.h"
#include "components/enterprise/client_certificates/core/constants.h"
#include "components/enterprise/client_certificates/core/prefs.h"
#include "components/policy/core/common/policy_logger.h"
#include "components/prefs/pref_service.h"

namespace client_certificates {

namespace {

constexpr char kLoggingContext[] = "Profile";

std::string_view UserPermissionToString(
    device_signals::UserPermission permission) {
  switch (permission) {
    case device_signals::UserPermission::kUnaffiliated:
      return "Unaffiliated";
    case device_signals::UserPermission::kMissingConsent:
      return "MissingConsent";
    case device_signals::UserPermission::kConsumerUser:
      return "ConsumerUser";
    case device_signals::UserPermission::kUnknownUser:
      return "UnknownUser";
    case device_signals::UserPermission::kMissingUser:
      return "MissingUser";
    case device_signals::UserPermission::kGranted:
      return "Granted";
    case device_signals::UserPermission::kUnsupported:
      return "Unsupported";
  }
}

}  // namespace

ProfileContextDelegateBase::ProfileContextDelegateBase(
    PrefService* profile_prefs,
    enterprise::ProfileIdService* profile_id_service,
    device_signals::UserPermissionService* user_permission_service)
    : profile_prefs_(CHECK_DEREF(profile_prefs)),
      profile_id_service_(CHECK_DEREF(profile_id_service)),
      user_permission_service_(user_permission_service) {}

ProfileContextDelegateBase::~ProfileContextDelegateBase() = default;

std::string ProfileContextDelegateBase::GetExpectedCommonName() const {
  if (IsComputerNameConfigured(&profile_prefs_.get()) && CanUseComputerName()) {
    if (std::optional<std::string> computer_name =
            GetConfiguredComputerName(&profile_prefs_.get())) {
      return *computer_name;
    }
  }
  return profile_id_service_->GetProfileId().value_or(std::string());
}

bool ProfileContextDelegateBase::CanUseComputerName() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!user_permission_service_) {
    if (!std::exchange(has_recorded_computer_name_permission_, true)) {
      VLOG_POLICY(1, DEVICE_TRUST)
          << "[" << kLoggingContext
          << "] Cannot use computer_name for certificate Common Name "
             "(UserPermissionService is null); falling back to profile ID.";
    }
    return false;
  }

  const device_signals::UserPermission permission =
      user_permission_service_->CanCollectUserScopedSignals();
  if (!std::exchange(has_recorded_computer_name_permission_, true)) {
    base::UmaHistogramEnumeration(
        "Enterprise.ClientCertificate.Profile.ComputerNamePermission",
        permission);
    if (permission != device_signals::UserPermission::kGranted) {
      LOG_POLICY(INFO, DEVICE_TRUST)
          << "[" << kLoggingContext
          << "] Cannot use computer_name for certificate Common Name "
             "(UserPermission="
          << UserPermissionToString(permission)
          << "); falling back to profile ID.";
    }
  }
  return permission == device_signals::UserPermission::kGranted;
}

std::string ProfileContextDelegateBase::GetIdentityName() {
  return kManagedProfileIdentityName;
}

std::string ProfileContextDelegateBase::GetTemporaryIdentityName() {
  return kTemporaryManagedProfileIdentityName;
}

std::string ProfileContextDelegateBase::GetPolicyPref() {
  return prefs::kProvisionManagedClientCertificateForUserPrefs;
}

std::string ProfileContextDelegateBase::GetConfigPolicyPref() const {
  return prefs::kManagedClientCertificateForUserConfigPrefs;
}

std::string ProfileContextDelegateBase::GetLoggingContext() {
  return kLoggingContext;
}

}  // namespace client_certificates
