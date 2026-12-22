// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_FRAME_LAYOUT_BROWSER_VIEW_APP_LAYOUT_IMPL_H_
#define CHROME_BROWSER_UI_VIEWS_FRAME_LAYOUT_BROWSER_VIEW_APP_LAYOUT_IMPL_H_

#include <memory>
#include <optional>

#include "chrome/browser/ui/views/frame/layout/browser_view_layout_delegate.h"
#include "chrome/browser/ui/views/frame/layout/browser_view_layout_impl.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/layout/layout_types.h"
#include "ui/views/view.h"

// Provides a specialized layout implementation for PWA browser windows.
// Should not be used for other types of windows.
class BrowserViewAppLayoutImpl : public BrowserViewLayoutImpl {
 public:
  BrowserViewAppLayoutImpl(std::unique_ptr<BrowserViewLayoutDelegate> delegate,
                           BrowserViewLayoutViews views,
                           bool is_web_app);
  ~BrowserViewAppLayoutImpl() override;

  // BrowserViewLayoutImpl:
  views::SizeBounds GetAvailableSize(const views::View* host,
                                     const views::View* view) const override;

 protected:
  // BrowserViewLayoutImplCommon:
  gfx::Size GetMinimumSize(const views::View* host) const override;
  ProposedLayout CalculateProposedLayout(
      const BrowserLayoutParams& params) const override;
  gfx::Rect CalculateTopContainerLayout(ProposedLayout& layout,
                                        BrowserLayoutParams params,
                                        bool needs_exclusion) const override;
  void DoPostLayoutVisualAdjustments(const BrowserLayoutParams&) override;

 private:
  // Lays out titlebar elements adding them to `parent`, and updating `params`.
  // It is assumed that this handles the exclusions in `params`.
  void CalculateTitlebarLayout(ProposedLayout& layout,
                               BrowserLayoutParams& params) const;

  mutable std::optional<gfx::Rect> overlay_rect_;
  // Maximum space available to `web_app_frame_toolbar`, kept across layout
  // passes so animating descendants can query it even when the toolbar is sized
  // to its current preferred width (e.g. tabbed mode or WCO).
  mutable std::optional<gfx::Size> web_app_frame_toolbar_available_size_;
  mutable bool web_app_frame_toolbar_needs_relayout_ = false;
  const bool is_web_app_;
};

#endif  // CHROME_BROWSER_UI_VIEWS_FRAME_LAYOUT_BROWSER_VIEW_APP_LAYOUT_IMPL_H_
