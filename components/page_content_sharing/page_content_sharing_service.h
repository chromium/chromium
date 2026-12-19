// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAGE_CONTENT_SHARING_PAGE_CONTENT_SHARING_SERVICE_H_
#define COMPONENTS_PAGE_CONTENT_SHARING_PAGE_CONTENT_SHARING_SERVICE_H_

#include "components/keyed_service/core/keyed_service.h"

namespace page_content_sharing {

// Profile-keyed service that mediates page content sharing from a single place
// in the browser. It will hold the per-tab sharing state, keyed by an opaque
// tab identifier. Embedders create it through their own KeyedService factory
// and decide which profiles get an instance.
class PageContentSharingService : public KeyedService {
 public:
  PageContentSharingService();
  PageContentSharingService(const PageContentSharingService&) = delete;
  PageContentSharingService& operator=(const PageContentSharingService&) =
      delete;
  ~PageContentSharingService() override;
};

}  // namespace page_content_sharing

#endif  // COMPONENTS_PAGE_CONTENT_SHARING_PAGE_CONTENT_SHARING_SERVICE_H_
