// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_CLIENT_CERTIFICATES_CORE_PROFILE_CONTEXT_DELEGATE_BASE_H_
#define COMPONENTS_ENTERPRISE_CLIENT_CERTIFICATES_CORE_PROFILE_CONTEXT_DELEGATE_BASE_H_

#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/sequence_checker.h"
#include "components/enterprise/client_certificates/core/context_delegate.h"

class PrefService;

namespace device_signals {
class UserPermissionService;
}  // namespace device_signals

namespace enterprise {
class ProfileIdService;
}  // namespace enterprise

namespace client_certificates {

// Shared base implementation of `ContextDelegate` for profile-scoped client
// certificates across Desktop, Android, ChromeOS, and iOS. Subclasses only
// implement platform-specific certificate deletion handling.
class ProfileContextDelegateBase : public ContextDelegate {
 public:
  // `profile_prefs` and `profile_id_service` must be non-null and outlive
  // `this`. `user_permission_service` may be null (e.g. on ChromeOS where
  // `computer_name` is unsupported, or in tests); when null, `computer_name` is
  // not used and `GetExpectedCommonName()` falls back to the profile ID.
  ProfileContextDelegateBase(
      PrefService* profile_prefs,
      enterprise::ProfileIdService* profile_id_service,
      device_signals::UserPermissionService* user_permission_service);
  ~ProfileContextDelegateBase() override;

  // ContextDelegate:
  std::string GetExpectedCommonName() const override;
  std::string GetIdentityName() override;
  std::string GetTemporaryIdentityName() override;
  std::string GetPolicyPref() override;
  std::string GetConfigPolicyPref() const override;
  std::string GetLoggingContext() override;

 private:
  // Evaluates whether the profile user has permission to include
  // `computer_name` in the certificate Common Name, recording the permission
  // metric and fallback log at most once per profile session. Despite being
  // `const`, this mutates `has_recorded_computer_name_permission_` and must
  // only be called on the bound sequence.
  bool CanUseComputerName() const;

  SEQUENCE_CHECKER(sequence_checker_);
  const raw_ref<PrefService> profile_prefs_;
  const raw_ref<enterprise::ProfileIdService> profile_id_service_;
  const raw_ptr<device_signals::UserPermissionService> user_permission_service_;
  mutable bool has_recorded_computer_name_permission_
      GUARDED_BY_CONTEXT(sequence_checker_) = false;
};

}  // namespace client_certificates

#endif  // COMPONENTS_ENTERPRISE_CLIENT_CERTIFICATES_CORE_PROFILE_CONTEXT_DELEGATE_BASE_H_
