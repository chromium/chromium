// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_GROUP_HIGHLIGHT_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_GROUP_HIGHLIGHT_VIEW_H_

#include "third_party/skia/include/core/SkPath.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/view.h"

namespace gfx {
class Canvas;
}  // namespace gfx

// Paints the tab-shaped highlight pill behind a horizontal tab group while the
// group is being dragged.
class TabGroupHighlightView : public views::View {
  METADATA_HEADER(TabGroupHighlightView, views::View)

 public:
  TabGroupHighlightView();
  TabGroupHighlightView(const TabGroupHighlightView&) = delete;
  TabGroupHighlightView& operator=(const TabGroupHighlightView&) = delete;
  ~TabGroupHighlightView() override;

  // views::View:
  void OnPaint(gfx::Canvas* canvas) override;

 private:
  SkPath GetPath() const;
};

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_GROUP_HIGHLIGHT_VIEW_H_
