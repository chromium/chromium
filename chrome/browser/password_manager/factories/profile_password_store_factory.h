// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PASSWORD_MANAGER_FACTORIES_PROFILE_PASSWORD_STORE_FACTORY_H_
#define CHROME_BROWSER_PASSWORD_MANAGER_FACTORIES_PROFILE_PASSWORD_STORE_FACTORY_H_

#include "base/no_destructor.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/refcounted_profile_keyed_service_factory.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/password_manager/core/browser/password_store/password_store_context_tracker.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"

class Profile;

// Singleton that owns all PasswordStores and associates them with
// Profiles.
class ProfilePasswordStoreFactory
    : public RefcountedProfileKeyedServiceFactory {
 public:
  static scoped_refptr<password_manager::PasswordStoreInterface> GetForProfile(
      Profile* profile,
      ServiceAccessType set);

  // Returns whether a PasswordStore was created for `profile`. GetForProfile()
  // can't be used because it creates the store if one doesn't exist yet.
  static bool HasStore(Profile* profile);

  static ProfilePasswordStoreFactory* GetInstance();

  ProfilePasswordStoreFactory(const ProfilePasswordStoreFactory&) = delete;
  ProfilePasswordStoreFactory& operator=(const ProfilePasswordStoreFactory&) =
      delete;

  // Returns the default factory, useful in tests where the service is null by
  // default.
  static TestingFactory GetDefaultFactoryForTesting();

 private:
  friend base::NoDestructor<ProfilePasswordStoreFactory>;

  ProfilePasswordStoreFactory();
  ~ProfilePasswordStoreFactory() override;

  // RefcountedBrowserContextKeyedServiceFactory:
  scoped_refptr<RefcountedKeyedService> BuildServiceInstanceFor(
      content::BrowserContext* context) const override;
  bool ServiceIsNULLWhileTesting() const override;
  void BrowserContextShutdown(content::BrowserContext* context) override;
  void BrowserContextDestroyed(content::BrowserContext* context) override;

  // TODO(crbug.com/595110688): Remove once PasswordStoreInterface is a
  // KeyedService.
  password_manager::PasswordStoreContextTracker context_tracker_;
};

#endif  // CHROME_BROWSER_PASSWORD_MANAGER_FACTORIES_PROFILE_PASSWORD_STORE_FACTORY_H_
