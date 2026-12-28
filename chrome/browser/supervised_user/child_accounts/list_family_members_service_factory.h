// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Do not move to components/ until profile dependency is removed.
#ifndef CHROME_BROWSER_SUPERVISED_USER_CHILD_ACCOUNTS_LIST_FAMILY_MEMBERS_SERVICE_FACTORY_H_
#define CHROME_BROWSER_SUPERVISED_USER_CHILD_ACCOUNTS_LIST_FAMILY_MEMBERS_SERVICE_FACTORY_H_

#include <memory>

#include "base/no_destructor.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/supervised_user/core/browser/list_family_members_service.h"
#include "content/public/browser/browser_context.h"

namespace supervised_user {

class ListFamilyMembersServiceFactory : public ProfileKeyedServiceFactory {
 public:
  static ListFamilyMembersService* GetForProfile(Profile* profile);

  static ListFamilyMembersServiceFactory* GetInstance();

  ListFamilyMembersServiceFactory(const ListFamilyMembersServiceFactory&) =
      delete;
  ListFamilyMembersServiceFactory& operator=(
      const ListFamilyMembersServiceFactory&) = delete;

 private:
  friend base::NoDestructor<ListFamilyMembersServiceFactory>;

  ListFamilyMembersServiceFactory();
  ~ListFamilyMembersServiceFactory() override;

  // BrowserContextKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;

  // This is a leaf background service that must be implicitly created. It is
  // required to gather family information specific to the profile.
  bool ServiceIsCreatedWithBrowserContext() const override;
};

}  // namespace supervised_user

#endif  // CHROME_BROWSER_SUPERVISED_USER_CHILD_ACCOUNTS_LIST_FAMILY_MEMBERS_SERVICE_FACTORY_H_
