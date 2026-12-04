// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SAVED_TAB_GROUPS_MODEL_IOS_TAB_GROUP_SYNC_TEST_UTILS_H_
#define IOS_CHROME_BROWSER_SAVED_TAB_GROUPS_MODEL_IOS_TAB_GROUP_SYNC_TEST_UTILS_H_

#import <string>

class GURL;

namespace web {
class FakeWebState;
}  // namespace web

namespace tab_groups::utils {

// Configures `web_state` with a committed navigation item and a pending
// navigation item owned by a `web::FakeNavigationManager`, setting either the
// pending or committed item as visible. `web_state` must be non-null.
void ConfigurePendingNavigation(web::FakeWebState* web_state,
                                const GURL& committed_url,
                                const std::u16string& committed_title,
                                const GURL& pending_url,
                                const std::u16string& pending_title,
                                bool pending_is_visible = true);

}  // namespace tab_groups::utils

#endif  // IOS_CHROME_BROWSER_SAVED_TAB_GROUPS_MODEL_IOS_TAB_GROUP_SYNC_TEST_UTILS_H_
