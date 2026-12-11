// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/sharing/ui_bundled/sharing_utils.h"

#import "ios/web/public/web_state.h"
#import "url/gurl.h"

bool HasCommittedVisibleURL(const web::WebState* web_state) {
  return web_state &&
         web_state->GetVisibleURL() == web_state->GetLastCommittedURL();
}
