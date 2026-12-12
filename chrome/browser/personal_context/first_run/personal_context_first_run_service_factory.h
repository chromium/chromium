// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PERSONAL_CONTEXT_FIRST_RUN_PERSONAL_CONTEXT_FIRST_RUN_SERVICE_FACTORY_H_
#define CHROME_BROWSER_PERSONAL_CONTEXT_FIRST_RUN_PERSONAL_CONTEXT_FIRST_RUN_SERVICE_FACTORY_H_

#include "base/no_destructor.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"

namespace personal_context {
class PersonalContextFirstRunService;
}

namespace content {
class BrowserContext;
}

class Profile;

class PersonalContextFirstRunServiceFactory
    : public ProfileKeyedServiceFactory {
 public:
  static personal_context::PersonalContextFirstRunService* GetForProfile(
      Profile* profile);
  static PersonalContextFirstRunServiceFactory* GetInstance();

  PersonalContextFirstRunServiceFactory(
      const PersonalContextFirstRunServiceFactory&) = delete;
  PersonalContextFirstRunServiceFactory& operator=(
      const PersonalContextFirstRunServiceFactory&) = delete;

 private:
  friend base::NoDestructor<PersonalContextFirstRunServiceFactory>;
  PersonalContextFirstRunServiceFactory();
  ~PersonalContextFirstRunServiceFactory() override;

  // BrowserContextKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
  bool ServiceIsCreatedWithBrowserContext() const override;
  bool ServiceIsNULLWhileTesting() const override;
};

#endif  // CHROME_BROWSER_PERSONAL_CONTEXT_FIRST_RUN_PERSONAL_CONTEXT_FIRST_RUN_SERVICE_FACTORY_H_
