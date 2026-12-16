// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_COLOCATION_COLOCATION_PROOF_SERVICE_FACTORY_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_COLOCATION_COLOCATION_PROOF_SERVICE_FACTORY_H_

#include <memory>

#include "base/functional/callback.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"

class KeyedService;
class Profile;

namespace base {
template <typename T>
class NoDestructor;
}  // namespace base

namespace content {
class BrowserContext;
}  // namespace content

namespace browser_actuator {

class ColocationProofService;
class ColocationProofSigner;

// Creates a `ColocationProofService` for each regular profile when
// `kBrowserActuatorColocationProof` is enabled, Chrome runs from its default
// user data directory, the binary carries the
// `kLocalActuationKeychainAccessGroup` entitlement, and `ProfileManager`,
// `IdentityManager`, and `DeviceInfoSyncService` are present. Returns `nullptr`
// unless a test signer factory is set via `SetSignerFactoryForTesting()`.
class ColocationProofServiceFactory : public ProfileKeyedServiceFactory {
 public:
  using SignerFactoryForTesting =
      base::RepeatingCallback<std::unique_ptr<ColocationProofSigner>(Profile*)>;

  // Returns `nullptr` if no service is built for `profile`. `profile` must not
  // be null.
  static ColocationProofService* GetForProfile(Profile* profile);
  static ColocationProofServiceFactory* GetInstance();

  // Overrides signer creation in tests; pass a null callback to clear.
  static void SetSignerFactoryForTesting(SignerFactoryForTesting factory);

  ColocationProofServiceFactory(const ColocationProofServiceFactory&) = delete;
  ColocationProofServiceFactory& operator=(
      const ColocationProofServiceFactory&) = delete;

 private:
  friend base::NoDestructor<ColocationProofServiceFactory>;

  ColocationProofServiceFactory();
  ~ColocationProofServiceFactory() override;

  // BrowserContextKeyedServiceFactory:
  bool ServiceIsCreatedWithBrowserContext() const override;
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;

  SignerFactoryForTesting signer_factory_for_testing_;
};

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_COLOCATION_COLOCATION_PROOF_SERVICE_FACTORY_H_
