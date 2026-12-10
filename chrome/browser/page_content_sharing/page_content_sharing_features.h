// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PAGE_CONTENT_SHARING_PAGE_CONTENT_SHARING_FEATURES_H_
#define CHROME_BROWSER_PAGE_CONTENT_SHARING_PAGE_CONTENT_SHARING_FEATURES_H_

#include "base/feature_list.h"

namespace page_content_sharing::features {

// Enables the page content sharing framework, which mediates page content
// sharing from a single place in the browser.
BASE_DECLARE_FEATURE(kPageContentSharing);

}  // namespace page_content_sharing::features

#endif  // CHROME_BROWSER_PAGE_CONTENT_SHARING_PAGE_CONTENT_SHARING_FEATURES_H_
