// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_UI_HELPER_ANDROID_H_
#define CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_UI_HELPER_ANDROID_H_

#include <vector>

#include "base/auto_reset.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"

struct BrowserWindowCreateParams;
class BrowserWindowInterface;

namespace content {
class WebContents;
}  // namespace content

namespace bookmarks {

class BookmarkNode;

// Opens the given bookmark `nodes` (and immediate URL children of folders) on
// Android by dispatching tab, tab-group, and window creation through
// `TabModel`, `CreateBrowserWindow()`, and `WebContents::OpenURL()`. This is
// the Android counterpart to `bookmarks::OpenAllIfAllowed()`, which is
// Desktop-only due to `Browser` / `TabStripModel` dependencies.
void OpenBookmarksAndroid(content::WebContents* web_contents,
                          const std::vector<raw_ptr<const BookmarkNode>>& nodes,
                          ui::mojom::WindowOpenDisposition disposition,
                          bool open_in_group);

using CreateBrowserWindowCallbackForTesting = base::RepeatingCallback<void(
    BrowserWindowCreateParams,
    base::OnceCallback<void(BrowserWindowInterface*)>)>;

// Overrides `CreateBrowserWindow()` in `OpenBookmarksAndroid()` for unit tests.
[[nodiscard]] base::AutoReset<CreateBrowserWindowCallbackForTesting>
SetCreateBrowserWindowForTesting(
    CreateBrowserWindowCallbackForTesting callback);

}  // namespace bookmarks

#endif  // CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_UI_HELPER_ANDROID_H_
