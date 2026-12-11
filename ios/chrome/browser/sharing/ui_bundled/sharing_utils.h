// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARING_UI_BUNDLED_SHARING_UTILS_H_
#define IOS_CHROME_BROWSER_SHARING_UI_BUNDLED_SHARING_UTILS_H_

namespace web {
class WebState;
}  // namespace web

// Returns true if `web_state` is non-null and its visible URL matches its last
// committed URL (no uncommitted navigation is currently displayed).
bool HasCommittedVisibleURL(const web::WebState* web_state);

#endif  // IOS_CHROME_BROWSER_SHARING_UI_BUNDLED_SHARING_UTILS_H_
