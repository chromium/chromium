// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_FRAME_BROWSER_FRAME_VIEW_LAYOUT_LINUX_NATIVE_H_
#define CHROME_BROWSER_UI_VIEWS_FRAME_BROWSER_FRAME_VIEW_LAYOUT_LINUX_NATIVE_H_

#include <memory>

#include "base/functional/callback.h"
#include "chrome/browser/ui/views/frame/browser_frame_view_layout_linux.h"
#include "ui/linux/nav_button_provider.h"
#include "ui/linux/window_frame_provider.h"

// A specialization of BrowserFrameViewLayoutLinux that is also able
// to layout frame buttons that were rendered by the native toolkit.
class BrowserFrameViewLayoutLinuxNative : public BrowserFrameViewLayoutLinux {
 public:
  using FrameProviderGetter =
      base::RepeatingCallback<ui::WindowFrameProvider*(bool /*tiled*/,
                                                       bool /*maximized*/)>;

  BrowserFrameViewLayoutLinuxNative(
      std::unique_ptr<ui::NavButtonProvider> nav_button_provider,
      FrameProviderGetter frame_provider_getter);
  BrowserFrameViewLayoutLinuxNative(const BrowserFrameViewLayoutLinuxNative&) =
      delete;
  BrowserFrameViewLayoutLinuxNative& operator=(
      const BrowserFrameViewLayoutLinuxNative&) = delete;
  ~BrowserFrameViewLayoutLinuxNative() override;

  ui::WindowFrameProvider* GetFrameProvider() const;
  ui::NavButtonProvider* nav_button_provider() {
    return nav_button_provider_.get();
  }

  // OpaqueBrowserFrameViewLayout:
  int NonClientTopHeight(bool restored) const override;

 protected:
  // OpaqueBrowserFrameViewLayout:
  int CaptionButtonY(views::FrameButton button_id,
                     bool restored) const override;
  gfx::Insets RestoredFrameBorderInsets() const override;
  TopAreaPadding GetTopAreaPadding(bool has_leading_buttons,
                                   bool has_trailing_buttons) const override;
  int GetWindowCaptionSpacing(views::FrameButton button_id,
                              bool leading_spacing,
                              bool is_leading_button) const override;
  void LayoutTitleBar(views::View* host) override;

 private:
  // Returns true when this window should use GTK headerbar metrics and title
  // layout (non-tabbed, non-web-app windows).
  bool ShouldUseNativeHeaderBar() const;

  // Converts a FrameButton to a FrameButtonDisplayType, taking into
  // consideration the maximized state of the browser window.
  ui::NavButtonProvider::FrameButtonDisplayType GetButtonDisplayType(
      views::FrameButton button_id) const;

  std::unique_ptr<ui::NavButtonProvider> nav_button_provider_;
  FrameProviderGetter frame_provider_getter_;
};

#endif  // CHROME_BROWSER_UI_VIEWS_FRAME_BROWSER_FRAME_VIEW_LAYOUT_LINUX_NATIVE_H_
