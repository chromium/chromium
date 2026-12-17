// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SIGNIN_GOOGLE_WEB_ACCOUNT_ALIGNMENT_SERVICE_FACTORY_H_
#define CHROME_BROWSER_SIGNIN_GOOGLE_WEB_ACCOUNT_ALIGNMENT_SERVICE_FACTORY_H_

#include <memory>

#include "base/no_destructor.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"
#include "components/signin/public/base/signin_buildflags.h"

static_assert(BUILDFLAG(ENABLE_DICE_SUPPORT));

class GoogleWebAccountAlignmentService;
class Profile;

class GoogleWebAccountAlignmentServiceFactory
    : public ProfileKeyedServiceFactory {
 public:
  static GoogleWebAccountAlignmentService* GetForProfile(Profile* profile);
  static GoogleWebAccountAlignmentServiceFactory* GetInstance();

  // Returns the default production factory callback so tests can opt in despite
  // `ServiceIsNULLWhileTesting()`.
  static TestingFactory GetDefaultFactoryForTesting();

  GoogleWebAccountAlignmentServiceFactory(
      const GoogleWebAccountAlignmentServiceFactory&) = delete;
  GoogleWebAccountAlignmentServiceFactory& operator=(
      const GoogleWebAccountAlignmentServiceFactory&) = delete;

 private:
  friend base::NoDestructor<GoogleWebAccountAlignmentServiceFactory>;

  GoogleWebAccountAlignmentServiceFactory();
  ~GoogleWebAccountAlignmentServiceFactory() override;

  // ProfileKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
  bool ServiceIsCreatedWithBrowserContext() const override;
  bool ServiceIsNULLWhileTesting() const override;
  void RegisterProfilePrefs(
      user_prefs::PrefRegistrySyncable* registry) override;
};

#endif  // CHROME_BROWSER_SIGNIN_GOOGLE_WEB_ACCOUNT_ALIGNMENT_SERVICE_FACTORY_H_
