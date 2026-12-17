// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PAGE_CONTENT_SHARING_PAGE_CONTENT_SHARING_SERVICE_FACTORY_H_
#define CHROME_BROWSER_PAGE_CONTENT_SHARING_PAGE_CONTENT_SHARING_SERVICE_FACTORY_H_

#include <memory>

#include "base/no_destructor.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"

class KeyedService;
class Profile;

namespace content {
class BrowserContext;
}  // namespace content

namespace page_content_sharing {

class PageContentSharingService;

// Owns the PageContentSharingService for each regular profile. Incognito, Guest
// and System profiles, and all off-the-record profiles, get none.
class PageContentSharingServiceFactory : public ProfileKeyedServiceFactory {
 public:
  // Returns the service for `profile`, or nullptr if
  // features::kPageContentSharing is disabled or `profile` is not a regular
  // (original, non-Guest, non-System) profile.
  static PageContentSharingService* GetForProfile(Profile* profile);

  static PageContentSharingServiceFactory* GetInstance();

  PageContentSharingServiceFactory(const PageContentSharingServiceFactory&) =
      delete;
  PageContentSharingServiceFactory& operator=(
      const PageContentSharingServiceFactory&) = delete;

 private:
  friend base::NoDestructor<PageContentSharingServiceFactory>;

  PageContentSharingServiceFactory();
  ~PageContentSharingServiceFactory() override;

  // ProfileKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
};

}  // namespace page_content_sharing

#endif  // CHROME_BROWSER_PAGE_CONTENT_SHARING_PAGE_CONTENT_SHARING_SERVICE_FACTORY_H_
