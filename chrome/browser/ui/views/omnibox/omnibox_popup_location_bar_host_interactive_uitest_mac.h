// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_LOCATION_BAR_HOST_INTERACTIVE_UITEST_MAC_H_
#define CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_LOCATION_BAR_HOST_INTERACTIVE_UITEST_MAC_H_

#include <memory>

#include "ui/gfx/native_ui_types.h"

namespace gfx {
class Rect;
}  // namespace gfx

namespace omnibox_test_mac {

// Observes AppKit `NSMenu` tracking notifications, counts shown menus and their
// item counts, and cancels tracking so interactive tests do not block in
// AppKit's modal menu loop.
class ScopedNativeMenuObserver {
 public:
  ScopedNativeMenuObserver();
  ScopedNativeMenuObserver(const ScopedNativeMenuObserver&) = delete;
  ScopedNativeMenuObserver& operator=(const ScopedNativeMenuObserver&) = delete;
  ~ScopedNativeMenuObserver();

  int menu_show_count() const { return menu_show_count_; }
  int last_item_count() const { return last_item_count_; }

 private:
  struct ObjCStorage;
  std::unique_ptr<ObjCStorage> storage_;
  int menu_show_count_ = 0;
  int last_item_count_ = 0;
};

// Returns the `UnboundedNSWindow` child attached to `parent_window`, or an
// empty handle if none is attached.
gfx::NativeWindow GetUnboundedSurfaceWindow(gfx::NativeWindow parent_window);

// Returns `window`'s frame in top-left screen coordinates.
gfx::Rect GetWindowBoundsInScreen(gfx::NativeWindow window);

}  // namespace omnibox_test_mac

#endif  // CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_LOCATION_BAR_HOST_INTERACTIVE_UITEST_MAC_H_
