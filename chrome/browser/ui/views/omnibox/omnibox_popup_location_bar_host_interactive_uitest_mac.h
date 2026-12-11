// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_LOCATION_BAR_HOST_INTERACTIVE_UITEST_MAC_H_
#define CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_LOCATION_BAR_HOST_INTERACTIVE_UITEST_MAC_H_

#include <memory>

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

}  // namespace omnibox_test_mac

#endif  // CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_LOCATION_BAR_HOST_INTERACTIVE_UITEST_MAC_H_
