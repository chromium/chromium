// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PAGE_CONTENT_SHARING_PAGE_CONTENT_SHARING_SERVICE_H_
#define CHROME_BROWSER_PAGE_CONTENT_SHARING_PAGE_CONTENT_SHARING_SERVICE_H_

#include "components/keyed_service/core/keyed_service.h"

namespace page_content_sharing {

// Profile-keyed service that mediates page content sharing from a single place
// in the browser. Only created when features::kPageContentSharing is enabled.
// Only regular profiles get an instance; Incognito, Guest and System profiles,
// and all off-the-record profiles, get none.
class PageContentSharingService : public KeyedService {
 public:
  PageContentSharingService();
  PageContentSharingService(const PageContentSharingService&) = delete;
  PageContentSharingService& operator=(const PageContentSharingService&) =
      delete;
  ~PageContentSharingService() override;
};

}  // namespace page_content_sharing

#endif  // CHROME_BROWSER_PAGE_CONTENT_SHARING_PAGE_CONTENT_SHARING_SERVICE_H_
