// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_FOCUS_TEST_UTILS_H_
#define CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_FOCUS_TEST_UTILS_H_

class BrowserWindowInterface;

namespace omnibox::test {

// Returns whether `browser`'s omnibox is focused, or false if `browser` is null
// or has no location bar. This is the omnibox edit model's focus state rather
// than Views focus: with the Full WebUI omnibox (`WebUIOmniboxFullPopup`),
// keyboard focus is in a WebUI page, either in a separate popup widget or, with
// the unbounded omnibox (`Omnibox_HostUnboundedInLocationBar`), in the location
// bar, so the Views omnibox never gains focus.
bool IsOmniboxFocused(const BrowserWindowInterface* browser);

// Waits until `IsOmniboxFocused(browser)` is `focused` and returns whether it
// succeeded before the run loop timed out. `browser` may be null
// (`IsOmniboxFocused(nullptr)` returns false).
[[nodiscard]] bool WaitForOmniboxFocus(const BrowserWindowInterface* browser,
                                       bool focused);

}  // namespace omnibox::test

#endif  // CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_FOCUS_TEST_UTILS_H_
