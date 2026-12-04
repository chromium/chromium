// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_ENTERPRISE_CLIENT_CERTIFICATES_CERTIFICATE_PROVISIONING_SERVICE_FACTORY_IOS_H_
#define IOS_CHROME_BROWSER_ENTERPRISE_CLIENT_CERTIFICATES_CERTIFICATE_PROVISIONING_SERVICE_FACTORY_IOS_H_

#import <memory>

#import "components/enterprise/client_certificates/ios/certificate_provisioning_service_ios.h"
#import "ios/chrome/browser/shared/model/profile/typed_profile_keyed_service_factory_ios.h"

class ProfileIOS;

// Returns the browser-scoped `CertificateProvisioningServiceIOS` if `profile`
// is non-null and allowed to use browser-level client certificates, or
// `nullptr` otherwise.
client_certificates::CertificateProvisioningServiceIOS*
GetBrowserCertificateProvisioningServiceForProfile(const ProfileIOS* profile);

namespace client_certificates {

class CertificateProvisioningServiceFactoryIOS final
    : public TypedProfileKeyedServiceFactoryIOS<
          CertificateProvisioningServiceFactoryIOS,
          CertificateProvisioningServiceIOS> {
 public:
  explicit CertificateProvisioningServiceFactoryIOS(PassKey key);

  // Returns the default factory used to build
  // `CertificateProvisioningServiceIOS`. Can be registered with
  // `AddTestingFactory` to use real instances during testing.
  static TestingFactory GetDefaultFactory();

 private:
  // ProfileKeyedServiceFactoryIOS implementation.
  std::unique_ptr<KeyedService> BuildServiceInstanceFor(
      ProfileIOS& profile) const final;
};

}  // namespace client_certificates

#endif  // IOS_CHROME_BROWSER_ENTERPRISE_CLIENT_CERTIFICATES_CERTIFICATE_PROVISIONING_SERVICE_FACTORY_IOS_H_
