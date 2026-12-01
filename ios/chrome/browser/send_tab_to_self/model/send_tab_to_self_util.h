// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SEND_TAB_TO_SELF_MODEL_SEND_TAB_TO_SELF_UTIL_H_
#define IOS_CHROME_BROWSER_SEND_TAB_TO_SELF_MODEL_SEND_TAB_TO_SELF_UTIL_H_

#include "components/send_tab_to_self/page_context.h"
#include "url/gurl.h"
#include "url/origin.h"

@class OpenNewTabCommand;

class ProfileIOS;

namespace web {
class WebState;
}

namespace send_tab_to_self {

class SendTabToSelfEntry;

// Returns whether the omnibox Send Tab to Self entry point is eligible to be
// shown for `web_state`.
bool IsOmniboxEntryPointEligible(web::WebState* web_state, ProfileIOS* profile);

// Returns whether the omnibox Send Tab to Self IPH is eligible for `web_state`
// and `profile`. Returns `false` if either is `nullptr`.
bool IsOmniboxIPHEligible(web::WebState* web_state, ProfileIOS* profile);

// Creates an OpenNewTabCommand for the given `entry`.
OpenNewTabCommand* CreateOpenNewTabCommand(const SendTabToSelfEntry* entry);

// Creates an OpenNewTabCommand to open the given `entry` in the background.
OpenNewTabCommand* CreateOpenNewBackgroundTabCommand(
    const SendTabToSelfEntry* entry);

// Creates a `PageContext` for `web_state` by extracting form data across all
// active frames when `shared_url` matches the primary main frame's last
// committed URL.
PageContext ExtractFormFieldsFromWebState(web::WebState* web_state,
                                          const GURL& shared_url);

// Fills the forms in the given `web_state` with the data from `page_context` if
// its origin matches `origin`.
void FillWebState(web::WebState* web_state,
                  const url::Origin& origin,
                  const PageContext& page_context);

}  // namespace send_tab_to_self

#endif  // IOS_CHROME_BROWSER_SEND_TAB_TO_SELF_MODEL_SEND_TAB_TO_SELF_UTIL_H_
