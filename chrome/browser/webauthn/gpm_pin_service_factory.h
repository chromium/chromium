// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_WEBAUTHN_GPM_PIN_SERVICE_FACTORY_H_
#define CHROME_BROWSER_WEBAUTHN_GPM_PIN_SERVICE_FACTORY_H_

#include "base/no_destructor.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"

class Profile;

namespace webauthn {

class GpmPinService;

class GpmPinServiceFactory : public ProfileKeyedServiceFactory {
 public:
  // Returns null if `IsLocalGpmPasskeysEnabled()` is false, `profile` is not a
  // regular profile, or the Trusted Vault frontend is unavailable.
  static GpmPinService* GetForProfile(Profile* profile);
  static GpmPinServiceFactory* GetInstance();

 private:
  friend base::NoDestructor<GpmPinServiceFactory>;

  GpmPinServiceFactory();
  ~GpmPinServiceFactory() override;

  // BrowserContextKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
};

}  // namespace webauthn

#endif  // CHROME_BROWSER_WEBAUTHN_GPM_PIN_SERVICE_FACTORY_H_
