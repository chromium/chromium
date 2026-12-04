// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_ENTERPRISE_CLIENT_CERTIFICATES_PROFILE_CONTEXT_DELEGATE_IOS_H_
#define IOS_CHROME_BROWSER_ENTERPRISE_CLIENT_CERTIFICATES_PROFILE_CONTEXT_DELEGATE_IOS_H_

#import "components/enterprise/client_certificates/core/profile_context_delegate_base.h"

class PrefService;

namespace device_signals {
class UserPermissionService;
}  // namespace device_signals

namespace enterprise {
class ProfileIdService;
}  // namespace enterprise

namespace client_certificates {

class ProfileContextDelegateIOS : public ProfileContextDelegateBase {
 public:
  // `profile_prefs` and `profile_id_service` must be non-null and outlive
  // `this`. `user_permission_service` may be null in tests; when null,
  // `computer_name` is not used and `GetExpectedCommonName()` falls back to
  // the profile ID.
  ProfileContextDelegateIOS(
      PrefService* profile_prefs,
      enterprise::ProfileIdService* profile_id_service,
      device_signals::UserPermissionService* user_permission_service);
  ~ProfileContextDelegateIOS() override;

  // ContextDelegate:
  void OnClientCertificateDeleted(
      scoped_refptr<net::X509Certificate> certificate) override;
};

}  // namespace client_certificates

#endif  // IOS_CHROME_BROWSER_ENTERPRISE_CLIENT_CERTIFICATES_PROFILE_CONTEXT_DELEGATE_IOS_H_
