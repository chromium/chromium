// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TEST_VERTICAL_TABS_BROWSER_TEST_MIXIN_H_
#define CHROME_BROWSER_UI_VIEWS_TEST_VERTICAL_TABS_BROWSER_TEST_MIXIN_H_

#include <concepts>
#include <utility>
#include <vector>

#include "chrome/browser/ui/views/test/tab_strip_browser_test_mixin.h"
#include "chrome/test/base/in_process_browser_test.h"

// Template to be used as a mixin class for vertical tabs tests extending
// InProcessBrowserTest. Starts in vertical tabs mode without forcing
// `tabs::kTabStripUnification`.
template <typename T>
  requires(std::derived_from<T, InProcessBrowserTest>)
class VerticalTabsBrowserTestMixin : public TabStripBrowserTestMixin<T> {
 public:
  template <class... Args>
  explicit VerticalTabsBrowserTestMixin(Args&&... args)
      : TabStripBrowserTestMixin<T>(std::forward<Args>(args)...) {}

  ~VerticalTabsBrowserTestMixin() override = default;

  VerticalTabsBrowserTestMixin(const VerticalTabsBrowserTestMixin&) = delete;
  VerticalTabsBrowserTestMixin& operator=(const VerticalTabsBrowserTestMixin&) =
      delete;

  TabStripOrientation GetInitialOrientation() const override {
    return TabStripOrientation::kVertical;
  }

  const std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures()
      override {
    return {};
  }

  TabStripCollectionController* vertical_tab_strip_controller() {
    return TabStripBrowserTestMixin<T>::tab_strip_collection_controller();
  }
};

#endif  // CHROME_BROWSER_UI_VIEWS_TEST_VERTICAL_TABS_BROWSER_TEST_MIXIN_H_
