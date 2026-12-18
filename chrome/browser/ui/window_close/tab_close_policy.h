// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WINDOW_CLOSE_TAB_CLOSE_POLICY_H_
#define CHROME_BROWSER_UI_WINDOW_CLOSE_TAB_CLOSE_POLICY_H_

#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"

namespace tabs {
class TabInterface;
}  // namespace tabs

// Stateless oracle for hard (non-interactive, synchronous) blocks on closing a
// tab or browser window on Desktop:
//  - Web app `PreventClose` admin policy (per-tab and per-window)
//  - Tabbed web app pinned home tab (cannot be closed individually when other
//    tabs exist, though closing the entire window is allowed)
//  - ChromeOS window locks (unified `LockedStateController`, legacy locked
//    fullscreen, and legacy OnTask lock)
//  - Active tab drag session (window cannot be closed while an originating
//    drag session is active, unless moving the last tab)
//
// All methods are stateless (no pointers are retained) and null-safe: a null
// `browser` is treated as unblocked (`Is*` returns false, `CanCloseTab*`
// returns true, and `CanCloseWindow` returns `kPermitted`). A null `tab` is
// treated as having no tab-specific block (`IsPreventCloseEnabledForTab`
// returns false, `CanCloseTab` returns true, and `CanCloseTabIndividually`
// skips the pinned home tab check while still checking window-level ChromeOS
// locks).
class TabClosePolicy {
 public:
  TabClosePolicy() = delete;

  // Returns true if web app `PreventClose` policy prevents `tab` from being
  // closed in `browser`.
  static bool IsPreventCloseEnabledForTab(const BrowserWindowInterface* browser,
                                          const tabs::TabInterface* tab);

  // Returns true if web app `PreventClose` policy prevents `browser` from being
  // closed.
  static bool IsPreventCloseEnabledForWindow(
      const BrowserWindowInterface* browser);

  // Returns true if a ChromeOS window lock (unified `LockedStateController`,
  // legacy locked fullscreen, or legacy OnTask lock) prevents closing tabs in
  // `browser`. Always returns false on non-ChromeOS platforms.
  static bool IsBlockedByChromeOSLock(const BrowserWindowInterface* browser);

  // Returns true if an active originating tab drag session on `browser`'s tab
  // strip prevents closing the window.
  static bool IsBlockedByTabDrag(const BrowserWindowInterface* browser);

  // Returns true if `tab` may be closed by `TabStripModel` (covering both
  // individual tab closes and `TabStripModel::CloseAllTabs()`). Enforces
  // `PreventClose` unless `bypass_policy` is true. Does not enforce pinned home
  // tab or ChromeOS locks, which only block individual tab closes (see
  // `CanCloseTabIndividually`).
  static bool CanCloseTab(const BrowserWindowInterface* browser,
                          const tabs::TabInterface* tab,
                          bool bypass_policy = false);

  // Returns true if `tab` in `browser` may be closed individually (e.g. via
  // tab close button, middle-click, or `window.close()` /
  // `CanCloseContents()`). Enforces pinned home tab and ChromeOS lock
  // restrictions; does not enforce `PreventClose`, which is checked in
  // `TabStripModel::CloseTabs()` via `CanCloseTab()` so that
  // `TabStripModelObserver::OnTabCloseCancelled()` (and the non-closable app
  // toast) still fires.
  static bool CanCloseTabIndividually(const BrowserWindowInterface* browser,
                                      const tabs::TabInterface* tab);

  // Evaluates hard (non-interactive, synchronous) blocks on closing `browser`:
  //  - Returns `kDeniedByUser` if an active tab drag session prevents closing
  //    the window (never bypassed by `bypass_policy`).
  //  - Returns `kDeniedByPolicy` if web app `PreventClose` is enabled for
  //    `browser` and `bypass_policy` is false.
  //  - Returns `kPermitted` otherwise.
  static BrowserWindowInterface::ClosingStatus CanCloseWindow(
      const BrowserWindowInterface* browser,
      bool bypass_policy = false);

  // Same as `CanCloseWindow()`, but overrides `IsBlockedByTabDrag(browser)`
  // with `!is_tab_strip_closeable` for unit tests without a `BrowserWindow`.
  static BrowserWindowInterface::ClosingStatus CanCloseWindowForTesting(
      const BrowserWindowInterface* browser,
      bool bypass_policy,
      bool is_tab_strip_closeable);
};

#endif  // CHROME_BROWSER_UI_WINDOW_CLOSE_TAB_CLOSE_POLICY_H_
