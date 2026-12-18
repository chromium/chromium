// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/client_certificates/test/client_certificates_app_interface.h"

#import <optional>
#import <string>

#import "base/strings/sys_string_conversions.h"
#import "components/enterprise/browser/identifiers/profile_id_service.h"
#import "components/enterprise/client_certificates/core/certificate_provisioning_service.h"
#import "components/enterprise/client_certificates/ios/certificate_provisioning_service_ios.h"
#import "ios/chrome/browser/enterprise/client_certificates/certificate_provisioning_service_factory_ios.h"
#import "ios/chrome/browser/enterprise/identifiers/profile_id_service_factory_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/test/app/chrome_test_util.h"
#import "net/cert/x509_certificate.h"

@implementation ClientCertificatesAppInterface

+ (NSString*)profileID {
  ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
  if (!profile) {
    return nil;
  }
  enterprise::ProfileIdService* service =
      enterprise::ProfileIdServiceFactoryIOS::GetForProfile(profile);
  if (!service) {
    return nil;
  }
  std::optional<std::string> profileID = service->GetProfileId();
  return profileID.has_value() ? base::SysUTF8ToNSString(*profileID) : nil;
}

+ (NSString*)profileCertificateSubjectCommonName {
  ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
  if (!profile) {
    return nil;
  }
  client_certificates::CertificateProvisioningServiceIOS* service =
      client_certificates::CertificateProvisioningServiceFactoryIOS::
          GetForProfile(profile);
  if (!service) {
    return nil;
  }
  client_certificates::CertificateProvisioningService::Status status =
      service->GetCurrentStatus();
  if (!status.is_policy_enabled || status.is_provisioning ||
      !status.identity.has_value() || !status.identity->certificate) {
    return nil;
  }
  return base::SysUTF8ToNSString(
      status.identity->certificate->subject().common_name);
}

@end
