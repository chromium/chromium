// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_NAVIGATOR_BROWSER_NAVIGATOR_H_
#define CHROME_BROWSER_UI_NAVIGATOR_BROWSER_NAVIGATOR_H_

#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "build/build_config.h"

namespace content {
class NavigationHandle;
}

class BrowserWindowInterface;
struct NavigateParams;

// Navigates according to the configuration specified in |params|.
// Returns the NavigationHandle* for the started navigation, which might be null
// if the navigation couldn't be started.
// Note: Prefer asynchronous version for Android code. On Android, if
// params->disposition would create a new window, this will return a nullptr
// with no navigation.
base::WeakPtr<content::NavigationHandle> Navigate(NavigateParams* params);

// Navigates according to the configuration specified in |params|
// asynchronously. Unlike the synchronous version, callers must make sure that
// |params| outlives the navigation. The NavigationHandle* return value is
// provided to the OnceCallback. Keep in mind that the received NavigationHandle
// may be destroyed before the callback is invoked. Note: Always recommended for
// Android navigations.
void Navigate(NavigateParams* params,
              base::OnceCallback<void(base::WeakPtr<content::NavigationHandle>)>
                  callback);

#if BUILDFLAG(IS_CHROMEOS)
// Returns true if `browser` is currently in a locked state that disallows
// browser navigation (for example extension locked fullscreen, while excluding
// OnTask locked sessions). `browser` may be null, in which case this returns
// false.
bool IsBrowserNavigationBlockedByLockedState(BrowserWindowInterface* browser);
#endif  // BUILDFLAG(IS_CHROMEOS)

// Returns true if any open browser window is currently in a locked state that
// disallows browser navigation (for example extension locked fullscreen on
// ChromeOS, while excluding OnTask locked sessions). Always returns false on
// non-ChromeOS platforms.
bool IsAnyBrowserNavigationBlockedByLockedState();

#endif  // CHROME_BROWSER_UI_NAVIGATOR_BROWSER_NAVIGATOR_H_
