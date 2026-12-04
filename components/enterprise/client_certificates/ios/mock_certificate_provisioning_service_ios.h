// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_CLIENT_CERTIFICATES_IOS_MOCK_CERTIFICATE_PROVISIONING_SERVICE_IOS_H_
#define COMPONENTS_ENTERPRISE_CLIENT_CERTIFICATES_IOS_MOCK_CERTIFICATE_PROVISIONING_SERVICE_IOS_H_

#include <string>

#include "base/functional/callback.h"
#include "components/enterprise/client_certificates/ios/certificate_provisioning_service_ios.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace client_certificates {

class MockCertificateProvisioningServiceIOS
    : public CertificateProvisioningServiceIOS {
 public:
  MockCertificateProvisioningServiceIOS();
  ~MockCertificateProvisioningServiceIOS() override;

  // CertificateProvisioningService:
  MOCK_METHOD(void,
              GetManagedIdentity,
              (GetManagedIdentityCallback),
              (override));
  MOCK_METHOD(void,
              DeleteManagedIdentities,
              (base::OnceCallback<void(bool)>),
              (override));
  MOCK_METHOD(Status, GetCurrentStatus, (), (const, override));
  MOCK_METHOD(std::string, GetLoggingContext, (), (const, override));

  // CertificateProvisioningServiceIOS:
  MOCK_METHOD(void,
              GetManagedIdentityIOS,
              (GetManagedIdentityIOSCallback),
              (override));
};

}  // namespace client_certificates

#endif  // COMPONENTS_ENTERPRISE_CLIENT_CERTIFICATES_IOS_MOCK_CERTIFICATE_PROVISIONING_SERVICE_IOS_H_
