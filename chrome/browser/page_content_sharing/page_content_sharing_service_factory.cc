// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/page_content_sharing/page_content_sharing_service_factory.h"

#include <memory>

#include "base/feature_list.h"
#include "base/no_destructor.h"
#include "chrome/browser/page_content_sharing/page_content_sharing_features.h"
#include "chrome/browser/page_content_sharing/page_content_sharing_service.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "content/public/browser/browser_context.h"

namespace page_content_sharing {

// static
PageContentSharingService* PageContentSharingServiceFactory::GetForProfile(
    Profile* profile) {
  return static_cast<PageContentSharingService*>(
      GetInstance()->GetServiceForBrowserContext(profile, /*create=*/true));
}

// static
PageContentSharingServiceFactory*
PageContentSharingServiceFactory::GetInstance() {
  static base::NoDestructor<PageContentSharingServiceFactory> instance;
  return instance.get();
}

PageContentSharingServiceFactory::PageContentSharingServiceFactory()
    : ProfileKeyedServiceFactory("PageContentSharingService",
                                 ProfileSelections::BuildForRegularProfile()) {}

PageContentSharingServiceFactory::~PageContentSharingServiceFactory() = default;

std::unique_ptr<KeyedService>
PageContentSharingServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  if (!base::FeatureList::IsEnabled(features::kPageContentSharing)) {
    return nullptr;
  }
  return std::make_unique<PageContentSharingService>();
}

}  // namespace page_content_sharing
