// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_CLIENT_CERTIFICATES_CERT_UTILS_H_
#define CHROME_BROWSER_ENTERPRISE_CLIENT_CERTIFICATES_CERT_UTILS_H_

#include <memory>

#include "base/memory/scoped_refptr.h"
#include "build/build_config.h"
#include "components/enterprise/client_certificates/core/private_key_factory.h"

class PrefService;
class Profile;
class ProfileSelections;
namespace network {
class SharedURLLoaderFactory;
}  // namespace network
namespace policy {
class DeviceManagementService;
}  // namespace policy

namespace client_certificates {

class CertificateProvisioningService;
class CertificateStore;
class PrivateKeyFactory;

std::unique_ptr<PrivateKeyFactory> CreatePrivateKeyFactory();

// Returns the `ProfileSelections` rule shared across managed client
// certificate factories and profile eligibility checks.
ProfileSelections CreateClientCertProfileSelections();

#if !BUILDFLAG(IS_CHROMEOS)
// Creates and returns a CertificateProvisioningService for the browser
// (machine) scope. This relies on Chrome Browser Cloud Management, which does
// not exist on ChromeOS.
std::unique_ptr<client_certificates::CertificateProvisioningService>
CreateBrowserCertificateProvisioningService(
    PrefService* local_state,
    client_certificates::CertificateStore* certificate_store,
    policy::DeviceManagementService* device_management_service,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory);

// Returns the browser-scoped `CertificateProvisioningService` if `profile` is
// non-null and allowed to use browser-level client certificates, or `nullptr`
// otherwise.
CertificateProvisioningService*
GetBrowserCertificateProvisioningServiceForProfile(Profile* profile);
#endif  // !BUILDFLAG(IS_CHROMEOS)

}  // namespace client_certificates

#endif  // CHROME_BROWSER_ENTERPRISE_CLIENT_CERTIFICATES_CERT_UTILS_H_
