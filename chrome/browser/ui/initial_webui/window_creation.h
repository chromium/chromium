// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_INITIAL_WEBUI_WINDOW_CREATION_H_
#define CHROME_BROWSER_UI_INITIAL_WEBUI_WINDOW_CREATION_H_

#include "base/functional/callback.h"
#include "base/time/time.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/initial_webui/initial_webui_utils.h"

class BrowserWindowInterface;

namespace initial_webui {

// Creates a new browser window via `CreateBrowserWindow()` and records
// `creation_source`, the pre-creation timestamp, and `trigger_time` on the
// window's `InitialWebUIWindowMetricsManager` (if present). `trigger_time` is
// the time of the input event that requested the window, or null if unknown.
BrowserWindowInterface* CreateBrowserWindowAndRecordCreationSource(
    BrowserWindowCreateParams create_params,
    NewWindowCreationSource creation_source,
    base::TimeTicks trigger_time = base::TimeTicks());

// Asynchronous overload of `CreateBrowserWindowAndRecordCreationSource()` that
// forwards `create_params` to the callback-based `CreateBrowserWindow()`,
// records `creation_source` and the pre-creation timestamp on the window's
// `InitialWebUIWindowMetricsManager` (if present), and invokes `callback`.
void CreateBrowserWindowAndRecordCreationSource(
    BrowserWindowCreateParams create_params,
    NewWindowCreationSource creation_source,
    base::OnceCallback<void(BrowserWindowInterface*)> callback);

}  // namespace initial_webui

#endif  // CHROME_BROWSER_UI_INITIAL_WEBUI_WINDOW_CREATION_H_
