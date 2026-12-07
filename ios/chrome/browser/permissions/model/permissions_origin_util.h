// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_PERMISSIONS_MODEL_PERMISSIONS_ORIGIN_UTIL_H_
#define IOS_CHROME_BROWSER_PERMISSIONS_MODEL_PERMISSIONS_ORIGIN_UTIL_H_

class GURL;

// Returns whether `current_url` is still on the origin of `initial_url`, i.e.
// whether site permissions shown for `initial_url` also apply to
// `current_url`. Opaque origins (e.g. `about:blank`) never compare equal, so an
// unchanged URL is accepted too.
bool IsSameOriginOrSameURL(const GURL& current_url, const GURL& initial_url);

#endif  // IOS_CHROME_BROWSER_PERMISSIONS_MODEL_PERMISSIONS_ORIGIN_UTIL_H_
