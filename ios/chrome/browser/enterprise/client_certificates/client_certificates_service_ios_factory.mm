// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/client_certificates/client_certificates_service_ios_factory.h"

#import <utility>

#import "components/enterprise/client_certificates/ios/certificate_provisioning_service_ios.h"
#import "ios/chrome/browser/content_settings/model/host_content_settings_map_factory.h"
#import "ios/chrome/browser/enterprise/client_certificates/certificate_provisioning_service_factory_ios.h"
#import "ios/chrome/browser/enterprise/client_certificates/client_certificates_service_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"

namespace client_certificates {

ClientCertificatesServiceIOSFactory::ClientCertificatesServiceIOSFactory(
    PassKey key)
    : TypedProfileKeyedServiceFactoryIOS(
          std::move(key),
          "ClientCertificatesServiceIOS",
          ProfileSelection::kOwnInstanceInIncognito) {
  DependsOn(CertificateProvisioningServiceFactoryIOS::GetInstance());
  DependsOn(ios::HostContentSettingsMapFactory::GetInstance());
}

std::unique_ptr<KeyedService>
ClientCertificatesServiceIOSFactory::BuildServiceInstanceFor(
    ProfileIOS& profile) const {
  CertificateProvisioningServiceIOS* profile_service =
      CertificateProvisioningServiceFactoryIOS::GetForProfile(profile);
  CertificateProvisioningServiceIOS* browser_service =
      ::GetBrowserCertificateProvisioningServiceForProfile(&profile);
  if (!profile_service && !browser_service) {
    return nullptr;
  }

  return ClientCertificatesServiceIOS::Create(
      ios::HostContentSettingsMapFactory::GetForProfile(profile),
      profile_service, browser_service);
}

}  // namespace client_certificates
