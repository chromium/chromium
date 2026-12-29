// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/cocoa/tab_contents/web_drag_bookmark_handler_mac.h"

#include "base/functional/callback_helpers.h"
#include "chrome/browser/ui/bookmarks/bookmark_tab_helper.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "components/remote_cocoa/browser/window.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/base_window.h"
#include "ui/gfx/native_ui_types.h"

using content::WebContents;

WebDragBookmarkHandlerMac::WebDragBookmarkHandlerMac()
    : bookmark_tab_helper_(nullptr), web_contents_(nullptr) {}

WebDragBookmarkHandlerMac::~WebDragBookmarkHandlerMac() {}

void WebDragBookmarkHandlerMac::DragInitialize(WebContents* contents) {
  web_contents_ = contents;
  if (!bookmark_tab_helper_) {
    bookmark_tab_helper_ = BookmarkTabHelper::FromWebContents(contents);
  }
  bookmark_drag_data_.Clear();

  if (!bookmark_tab_helper_ ||
      !bookmark_tab_helper_->bookmark_drag_delegate()) {
    return;
  }

  // Do not read the drag pasteboard from the browser process when the
  // WebContents has no window or is hosted in a remote window (such as a PWA
  // app shim). macOS pboard only grants file-URL sandbox extensions to the
  // active drag-destination process. Reading `NSPasteboardNameDrag` here
  // queries `NSPasteboardTypeFileURL` (to inspect `.url` and `.webloc` files),
  // which is denied the sandbox extension while the cursor is over the app
  // shim; CFPasteboard still caches the file URL for that drag generation and
  // never re-requests the extension if the drag later enters a browser-process
  // window. See https://crbug.com/594493381.
  //
  // Checking `bookmark_drag_delegate()` alone is not sufficient because
  // `extensions::TabHelper` attaches `BookmarkManagerPrivateDragEventRouter` to
  // every tab, including PWA tabs.
  gfx::NativeWindow window = contents->GetTopLevelNativeWindow();
  if (!window || remote_cocoa::IsWindowRemote(window)) {
    return;
  }

  // This operation is synchronous on Mac.
  bookmarks::BookmarkNodeData::ReadFromClipboard(
      ui::ClipboardBuffer::kDrag,
      base::BindOnce(
          [](bookmarks::BookmarkNodeData* bookmark_drag_data,
             std::unique_ptr<bookmarks::BookmarkNodeData> data) {
            if (data) {
              *bookmark_drag_data = std::move(*data);
            }
          },
          &bookmark_drag_data_));
}

void WebDragBookmarkHandlerMac::OnDragOver() {
  if (bookmark_tab_helper_ && bookmark_tab_helper_->bookmark_drag_delegate()) {
    bookmark_tab_helper_->bookmark_drag_delegate()->OnDragOver(
        bookmark_drag_data_);
  }
}

void WebDragBookmarkHandlerMac::OnDragEnter() {
  if (bookmark_tab_helper_ && bookmark_tab_helper_->bookmark_drag_delegate()) {
    bookmark_tab_helper_->bookmark_drag_delegate()->OnDragEnter(
        bookmark_drag_data_);
  }
}

void WebDragBookmarkHandlerMac::OnDrop() {
  // This is non-null if the web_contents_ is showing an ExtensionUrlOverrides
  // with support for (at the moment experimental) drag and drop extensions.
  if (bookmark_tab_helper_) {
    if (bookmark_tab_helper_->bookmark_drag_delegate()) {
      bookmark_tab_helper_->bookmark_drag_delegate()->OnDrop(
          bookmark_drag_data_);
    }

    // Focus the target browser.
    BrowserWindowInterface* browser =
        GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(
            web_contents_);
    if (browser) {
      browser->GetWindow()->Show();
    }
  }

  bookmark_drag_data_.Clear();
}

void WebDragBookmarkHandlerMac::OnDragLeave() {
  if (bookmark_tab_helper_ && bookmark_tab_helper_->bookmark_drag_delegate()) {
    bookmark_tab_helper_->bookmark_drag_delegate()->OnDragLeave(
        bookmark_drag_data_);
  }

  bookmark_drag_data_.Clear();
}
