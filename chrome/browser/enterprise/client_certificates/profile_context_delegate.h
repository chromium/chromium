// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_CLIENT_CERTIFICATES_PROFILE_CONTEXT_DELEGATE_H_
#define CHROME_BROWSER_ENTERPRISE_CLIENT_CERTIFICATES_PROFILE_CONTEXT_DELEGATE_H_

#include "base/memory/raw_ref.h"
#include "components/enterprise/client_certificates/core/profile_context_delegate_base.h"

class Profile;

namespace device_signals {
class UserPermissionService;
}  // namespace device_signals

namespace enterprise {
class ProfileIdService;
}  // namespace enterprise

namespace client_certificates {

class ProfileContextDelegate : public ProfileContextDelegateBase {
 public:
  // `profile` and `profile_id_service` must be non-null and outlive `this`.
  // `user_permission_service` is null on ChromeOS (where `computer_name` is
  // unsupported) and in unit tests where `DeviceTrustConnectorServiceFactory`
  // returns null via `ServiceIsNULLWhileTesting()`; when null, `computer_name`
  // is not used and `GetExpectedCommonName()` falls back to the profile ID.
  ProfileContextDelegate(
      Profile* profile,
      enterprise::ProfileIdService* profile_id_service,
      device_signals::UserPermissionService* user_permission_service);
  ~ProfileContextDelegate() override;

  // ContextDelegate:
  void OnClientCertificateDeleted(
      scoped_refptr<net::X509Certificate> certificate) override;

 private:
  const raw_ref<Profile> profile_;
};

}  // namespace client_certificates

#endif  // CHROME_BROWSER_ENTERPRISE_CLIENT_CERTIFICATES_PROFILE_CONTEXT_DELEGATE_H_
