// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_FIND_IN_PAGE_MODEL_FIND_IN_PAGE_UTIL_H_
#define IOS_CHROME_BROWSER_FIND_IN_PAGE_MODEL_FIND_IN_PAGE_UTIL_H_

class FindTabHelper;

namespace web {
class WebState;
}

// Returns the `FindTabHelper` for `tab` (or its Reader Mode `WebState` when
// Reader Mode is active), or `nullptr` if `tab` is null or has no
// `FindTabHelper`.
FindTabHelper* GetFindTabHelperForTab(web::WebState* tab);

// Returns true if the find navigator is visible in the tab.
bool IsFindNavigatorVisibleInTab(web::WebState* tab);

#endif  // IOS_CHROME_BROWSER_FIND_IN_PAGE_MODEL_FIND_IN_PAGE_UTIL_H_
