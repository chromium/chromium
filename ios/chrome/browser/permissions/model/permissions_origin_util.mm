// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/permissions/model/permissions_origin_util.h"

#import "url/gurl.h"
#import "url/origin.h"

bool IsSameOriginOrSameURL(const GURL& current_url, const GURL& initial_url) {
  return current_url == initial_url ||
         url::IsSameOriginWith(current_url, initial_url);
}
