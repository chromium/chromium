// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/default_browser/guided_setter_overlay_window_win.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/i18n/rtl.h"
#include "cc/paint/paint_flags.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "third_party/skia/include/core/SkPoint.h"
#include "third_party/skia/include/core/SkRect.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/display/win/screen_win.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/gfx/scoped_canvas.h"
#include "ui/views/layout/layout_types.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace {

class OverlayArrowView : public views::View {
  METADATA_HEADER(OverlayArrowView, views::View)
 public:
  OverlayArrowView() = default;
  OverlayArrowView(const OverlayArrowView&) = delete;
  OverlayArrowView& operator=(const OverlayArrowView&) = delete;
  ~OverlayArrowView() override = default;

  static SkPath GetStemPath() {
    return SkPathBuilder()
        .moveTo(75.007f, 26.0467f)
        .lineTo(76.8242f, 28.8725f)
        .cubicTo(64.3189f, 37.2663f, 42.1f, 53.6201f, 7.63684f, 45.0465f)
        .lineTo(8.35546f, 41.7782f)
        .lineTo(9.07408f, 38.51f)
        .cubicTo(40.5679f, 46.3449f, 60.6419f, 31.643f, 73.1897f, 23.2208f)
        .lineTo(75.007f, 26.0467f)
        .close()
        .detach();
  }

  static SkPath GetHeadPath() {
    return SkPathBuilder()
        .moveTo(4.8164f, 42.8729f)
        .lineTo(2.78675f, 45.1224f)
        .lineTo(kHeadTip)
        .lineTo(3.10647f, 40.2981f)
        .lineTo(4.8164f, 42.8729f)
        .close()
        .moveTo(29.8877f, 66.8789f)
        .lineTo(27.8581f, 69.1284f)
        .lineTo(2.78675f, 45.1224f)
        .lineTo(4.8164f, 42.8729f)
        .lineTo(6.84604f, 40.6234f)
        .lineTo(31.9173f, 64.6294f)
        .lineTo(29.8877f, 66.8789f)
        .close()
        .moveTo(4.8164f, 42.8729f)
        .lineTo(3.10647f, 40.2981f)
        .lineTo(33.6391f, 19.1103f)
        .lineTo(35.349f, 21.6851f)
        .lineTo(37.0589f, 24.2599f)
        .lineTo(6.52632f, 45.4477f)
        .lineTo(4.8164f, 42.8729f)
        .close()
        .detach();
  }

  static gfx::Rect GetVisualBoundsDIP(const gfx::Point& end_dip) {
    SkRect path_bounds = GetStemPath().getBounds();
    path_bounds.join(GetHeadPath().getBounds());

    // The drawing is flipped about the end point in RTL, so it occupies the
    // span on the other side of it. See OnPaint().
    const float left = base::i18n::IsRTL() ? end_dip.x() - path_bounds.fRight
                                           : end_dip.x() + path_bounds.fLeft;
    gfx::RectF arrow_rect(left, path_bounds.fTop + end_dip.y() - kHeadTip.y(),
                          path_bounds.width(), path_bounds.height());

    gfx::Rect bounds = gfx::ToEnclosingRect(arrow_rect);
    bounds.Outset(kPaddingDip);
    return bounds;
  }

  void SetEndpoints(const gfx::Point& start, const gfx::Point& end) {
    start_ = start;
    end_ = end;
    SchedulePaint();
  }

  void SetColor(SkColor color) {
    color_ = color;
    SchedulePaint();
  }

  // views::View:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return GetVisualBoundsDIP(end_).size();
  }

  void OnPaint(gfx::Canvas* canvas) override {
    views::View::OnPaint(canvas);

    if (start_ == end_ || !GetColorProvider()) {
      return;
    }

    cc::PaintFlags flags;
    flags.setStyle(cc::PaintFlags::kFill_Style);
    flags.setColor(
        color_.value_or(GetColorProvider()->GetColor(ui::kColorAccent)));
    flags.setAntiAlias(true);

    // Places the head's tip on `end_`.
    gfx::Transform transform;
    transform.Translate(end_.x(), end_.y() - kHeadTip.y());
    if (base::i18n::IsRTL()) {
      // The paths are drawn head near the origin, tail extending to the
      // right, which points the arrow leftward at the window's right edge. In
      // RTL it has to run the other way, so flip it about the endpoint. The
      // head tip sits a few DIP off the origin, so it lands the same small
      // distance outside the window's edge on either side.
      transform.Scale(-1.0f, 1.0f);
    }

    gfx::ScopedCanvas scoped_canvas(canvas);
    canvas->Transform(transform);
    canvas->DrawPath(GetStemPath(), flags);
    canvas->DrawPath(GetHeadPath(), flags);
  }

 private:
  // The head's tip in path space, as GetHeadPath() draws it. Its x is within
  // a thousandth of a DIP of 0, so only its y offsets the drawing.
  static constexpr SkPoint kHeadTip = {-0.000137253f, 42.4539f};
  static constexpr int kPaddingDip = 15;

  gfx::Point start_;
  gfx::Point end_;

  std::optional<SkColor> color_;
};

BEGIN_METADATA(OverlayArrowView)
END_METADATA

}  // namespace

GuidedSetterOverlayWindowWin::GuidedSetterOverlayWindowWin(
    gfx::NativeWindow parent_context) {
  CreateWidget(parent_context);
}

GuidedSetterOverlayWindowWin::~GuidedSetterOverlayWindowWin() {
  arrow_view_ = nullptr;
  widget_.reset();
}

void GuidedSetterOverlayWindowWin::Hide() {
  widget_->Hide();
}

void GuidedSetterOverlayWindowWin::UpdateAndShow(const gfx::Point& start_screen,
                                                 const gfx::Point& end_screen) {
  const display::win::ScreenWin* screen_win = display::win::GetScreenWin();

  const gfx::Point start_dip =
      screen_win ? gfx::ToFlooredPoint(
                       screen_win->ScreenToDIPPoint(gfx::PointF(start_screen)))
                 : start_screen;
  const gfx::Point end_dip =
      screen_win ? gfx::ToFlooredPoint(
                       screen_win->ScreenToDIPPoint(gfx::PointF(end_screen)))
                 : end_screen;

  gfx::Rect bounds_dip = OverlayArrowView::GetVisualBoundsDIP(end_dip);
  widget_->SetBounds(bounds_dip);

  gfx::Point start_local = start_dip - bounds_dip.OffsetFromOrigin();
  gfx::Point end_local = end_dip - bounds_dip.OffsetFromOrigin();

  static_cast<OverlayArrowView*>(arrow_view_.get())
      ->SetEndpoints(start_local, end_local);

  widget_->ShowInactive();
}

void GuidedSetterOverlayWindowWin::SetArrowColor(SkColor color) {
  static_cast<OverlayArrowView*>(arrow_view_.get())->SetColor(color);
}

void GuidedSetterOverlayWindowWin::CreateWidget(
    gfx::NativeWindow parent_context) {
  widget_ = std::make_unique<views::Widget>();
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
  params.shadow_type = views::Widget::InitParams::ShadowType::kNone;
  params.accept_events = false;
  params.show_state = ui::mojom::WindowShowState::kInactive;
  params.parent = parent_context;
  params.name = "GuidedSetterOverlay";

  widget_->Init(std::move(params));

  arrow_view_ = widget_->SetContentsView(std::make_unique<OverlayArrowView>());
}
