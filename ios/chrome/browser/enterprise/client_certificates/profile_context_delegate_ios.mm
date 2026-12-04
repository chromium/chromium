// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/client_certificates/profile_context_delegate_ios.h"

#import "base/memory/scoped_refptr.h"
#import "net/cert/x509_certificate.h"

namespace client_certificates {

ProfileContextDelegateIOS::ProfileContextDelegateIOS(
    PrefService* profile_prefs,
    enterprise::ProfileIdService* profile_id_service,
    device_signals::UserPermissionService* user_permission_service)
    : ProfileContextDelegateBase(profile_prefs,
                                 profile_id_service,
                                 user_permission_service) {}

ProfileContextDelegateIOS::~ProfileContextDelegateIOS() = default;

void ProfileContextDelegateIOS::OnClientCertificateDeleted(
    scoped_refptr<net::X509Certificate> certificate) {
  // No cleanup required on iOS. Certificates will be cleaned up upon profile
  // directory deletion.
}

}  // namespace client_certificates
