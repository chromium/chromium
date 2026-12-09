// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_FRAME_MULTI_CONTENTS_BACKGROUND_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_FRAME_MULTI_CONTENTS_BACKGROUND_VIEW_H_

#include "base/i18n/rtl.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/views/view.h"

class BrowserView;

// Converts `radii` from leading/trailing order (as used by
// `views::NativeViewHost`) to the physical left/right order of `ui::Layer`.
inline gfx::RoundedCornersF GetLayerRoundedCorners(
    const gfx::RoundedCornersF& radii) {
  if (!base::i18n::IsRTL()) {
    return radii;
  }
  return gfx::RoundedCornersF(radii.upper_right(), radii.upper_left(),
                              radii.lower_left(), radii.lower_right());
}

// Returns the physical layer radii for an opaque background layer drawn
// beneath contents clipped to `radii` (in leading/trailing order). Rounded
// contents corners expose these layers at the anti-aliased edge of the web
// contents, so each rounded corner is enlarged to keep the background out of
// the partially covered edge pixels. Otherwise a light background bleeds
// through as a halo around dark pages.
inline gfx::RoundedCornersF GetUnderlayRoundedCorners(
    const gfx::RoundedCornersF& radii) {
  constexpr float kUnderlayRadiusOutsetDip = 3;
  auto outset = [](float radius) {
    return radius > 0 ? radius + kUnderlayRadiusOutsetDip : 0;
  };
  return GetLayerRoundedCorners(gfx::RoundedCornersF(
      outset(radii.upper_left()), outset(radii.upper_right()),
      outset(radii.lower_right()), outset(radii.lower_left())));
}

// MultiContentsBackgroundView prioritizes using a `ui::LAYER_SOLID_COLOR` for
// background painting whenever possible (or `ui::LAYER_TEXTURED`). This method
// is more efficient than painting directly onto the widget's texture layer.
class MultiContentsBackgroundView : public views::View {
  METADATA_HEADER(MultiContentsBackgroundView, views::View)
 public:
  explicit MultiContentsBackgroundView(BrowserView* browser_view);

  MultiContentsBackgroundView(const MultiContentsBackgroundView&) = delete;
  MultiContentsBackgroundView& operator=(const MultiContentsBackgroundView&) =
      delete;

  ~MultiContentsBackgroundView() override;

  void SetRoundedCorners(const gfx::RoundedCornersF& radii);
  const gfx::RoundedCornersF& GetRoundedCorners() const;

  // views::View:
  void OnThemeChanged() override;
  void OnPaint(gfx::Canvas* canvas) override;

 private:
  ui::LayerType CalculateLayerType() const;

  void UpdateSolidLayerColor();

  const raw_ptr<BrowserView> browser_view_;
  gfx::RoundedCornersF radii_;
};

#endif  // CHROME_BROWSER_UI_VIEWS_FRAME_MULTI_CONTENTS_BACKGROUND_VIEW_H_
