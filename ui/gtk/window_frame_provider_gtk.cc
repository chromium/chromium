// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gtk/window_frame_provider_gtk.h"

#include "base/logging.h"
#include "base/numerics/safe_conversions.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/scoped_canvas.h"
#include "ui/gtk/gtk_compat.h"
#include "ui/gtk/gtk_util.h"
#include "ui/native_theme/native_theme.h"

namespace gtk {

namespace {

// The maximum reasonable size of the frame edges in DIPs.  If a GTK theme draws
// window decorations larger than this, they will be clipped.
constexpr int kMaxFrameSizeDip = 64;

// The maximum reasonable radius of the frame corners in DIPs.  If this
// limit is exceeded, the corners will be drawn correctly, but the compositor
// will get an incorrect hint as to which pixels are fully opaque.
constexpr int kMaxCornerRadiusDip = 32;

GtkCssContext WindowContext(bool solid_frame,
                            bool tiled,
                            bool maximized,
                            bool focused) {
  std::string selector = "window.background.";
  selector += solid_frame ? "solid-csd" : "csd";
  if (tiled) {
    selector += ".tiled";
  }
  if (maximized) {
    selector += ".maximized";
  }
  if (!focused) {
    selector += ":inactive";
  }
  return AppendCssNodeToStyleContext({}, selector);
}

GtkCssContext DecorationContext(bool solid_frame,
                                bool tiled,
                                bool maximized,
                                bool focused) {
  auto context = WindowContext(solid_frame, tiled, maximized, focused);
  // GTK4 renders the decoration directly on the window.
  if (!GtkCheckVersion(4)) {
    context = AppendCssNodeToStyleContext(context, "decoration");
  }
  if (!focused) {
    gtk_style_context_set_state(context, GTK_STATE_FLAG_BACKDROP);
  }

  return context;
}

GtkCssContext HeaderContext(ui::FrameType type,
                            bool solid_frame,
                            bool tiled,
                            bool maximized,
                            bool focused) {
  auto context = WindowContext(solid_frame, tiled, maximized, focused);
  context = AppendCssNodeToStyleContext(
      context, type == ui::FrameType::kBrowser
                   ? "headerbar.header-bar.titlebar"
                   : "headerbar.default-decoration.titlebar");
  if (!focused) {
    gtk_style_context_set_state(context, GTK_STATE_FLAG_BACKDROP);
  }
  if (type == ui::FrameType::kBrowser) {
    ApplyCssToContext(context, "* { border-bottom-style: none; }");
  }
  return context;
}

SkBitmap PaintBitmap(const gfx::Size& bitmap_size,
                     const gfx::RectF& render_bounds,
                     GtkCssContext context,
                     float scale) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(bitmap_size.width(), bitmap_size.height());
  bitmap.eraseColor(SK_ColorTRANSPARENT);

  CairoSurface surface(bitmap);
  cairo_t* cr = surface.cairo();

  double opacity = GetOpacityFromContext(context);
  if (opacity < 1) {
    cairo_push_group(cr);
  }

  cairo_scale(cr, scale, scale);
  gtk_render_background(context, cr, render_bounds.x(), render_bounds.y(),
                        render_bounds.width(), render_bounds.height());
  gtk_render_frame(context, cr, render_bounds.x(), render_bounds.y(),
                   render_bounds.width(), render_bounds.height());

  if (opacity < 1) {
    cairo_pop_group_to_source(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_paint_with_alpha(cr, opacity);
  }

  bitmap.setImmutable();
  return bitmap;
}

SkBitmap PaintHeaderbar(const gfx::Size& size,
                        GtkCssContext context,
                        float scale) {
  gfx::RectF tabstrip_bounds_dip(0, 0, size.width() / scale,
                                 size.height() / scale);
  return PaintBitmap(size, tabstrip_bounds_dip, context, scale);
}

int ComputeCornerRadius(GtkCssContext context, SkRRect::Corner corner) {
  std::string css = R"(* {
    background-image: none;
    background-color: black;
    box-shadow: none;
    border: none;
    outline-style: none;
    outline-width: 0;
    padding: 0;
    margin: 0;
    opacity: 1;
  )";
  if (corner != SkRRect::kUpperLeft_Corner) {
    css += "border-top-left-radius: 0;";
  }
  if (corner != SkRRect::kUpperRight_Corner) {
    css += "border-top-right-radius: 0;";
  }
  if (corner != SkRRect::kLowerRight_Corner) {
    css += "border-bottom-right-radius: 0;";
  }
  if (corner != SkRRect::kLowerLeft_Corner) {
    css += "border-bottom-left-radius: 0;";
  }
  css += "}";
  ApplyCssToContext(context, css);

  constexpr gfx::Size kSizeDip{kMaxCornerRadiusDip, kMaxCornerRadiusDip};
  const auto bitmap =
      PaintBitmap(kSizeDip, {{0, 0}, gfx::SizeF(kSizeDip)}, context, 1);
  CHECK_EQ(bitmap.width(), bitmap.height(), base::NotFatalUntil::M163);
  const int size = bitmap.width();
  const bool left = corner == SkRRect::kUpperLeft_Corner ||
                    corner == SkRRect::kLowerLeft_Corner;
  const bool upper = corner == SkRRect::kUpperLeft_Corner ||
                     corner == SkRRect::kUpperRight_Corner;
  const int edge_x = left ? 0 : size - 1;
  const int edge_y = upper ? 0 : size - 1;
  for (int i = 0; i < size; ++i) {
    const int x = left ? i : size - 1 - i;
    const int y = upper ? i : size - 1 - i;
    if (SkColorGetA(bitmap.getColor(edge_x, y)) == 255 &&
        SkColorGetA(bitmap.getColor(x, edge_y)) == 255) {
      return i;
    }
  }
  return size;
}

gfx::RoundedCornersF ComputeCornerRadii(ui::FrameType type,
                                        bool solid_frame,
                                        bool tiled,
                                        bool maximized) {
  if (solid_frame || tiled || maximized) {
    return gfx::RoundedCornersF();
  }
  // In GTK4, there is no way to directly obtain CSS values for a context, so
  // the corner radii are determined experimentally by rendering samples.
  // Additionally, in GTK4 the headerbar corners get clipped by the window
  // rather than the headerbar having its own rounded corners.
  auto make_upper_context = [&]() {
    return GtkCheckVersion(4)
               ? DecorationContext(false, tiled, maximized, false)
               : HeaderContext(type, false, tiled, maximized, false);
  };
  auto make_lower_context = [&]() {
    return DecorationContext(false, tiled, maximized, false);
  };
  return gfx::RoundedCornersF(
      ComputeCornerRadius(make_upper_context(), SkRRect::kUpperLeft_Corner),
      ComputeCornerRadius(make_upper_context(), SkRRect::kUpperRight_Corner),
      ComputeCornerRadius(make_lower_context(), SkRRect::kLowerRight_Corner),
      ComputeCornerRadius(make_lower_context(), SkRRect::kLowerLeft_Corner));
}

// Returns true iff any part of the header is transparent (even a single pixel).
// This is used as an optimization hint to the compositor so that it doesn't
// have to composite behind opaque regions.  The consequence of a false-negative
// is rendering artifacts, but the consequence of a false-positive is only a
// slight performance penalty, so this function is intentionally conservative
// in deciding if the header is translucent.
bool HeaderIsTranslucent(ui::FrameType type) {
  // The arbitrary square size to render a sample header.
  constexpr int kHeaderSize = 32;
  auto context = HeaderContext(type, false, false, false, false);
  double opacity = GetOpacityFromContext(context);
  if (opacity < 1.0) {
    return true;
  }
  ApplyCssToContext(context, R"(window, headerbar {
    box-shadow: none;
    border: none;
    border-radius: 0;
  })");
  gfx::Size size_dip{kHeaderSize, kHeaderSize};
  auto bitmap = PaintHeaderbar(size_dip, context, 1);
  for (int x = 0; x < kHeaderSize; x++) {
    for (int y = 0; y < kHeaderSize; y++) {
      if (SkColorGetA(bitmap.getColor(x, y)) != SK_AlphaOPAQUE) {
        return true;
      }
    }
  }
  return false;
}

}  // namespace

WindowFrameProviderGtk::Asset::Asset() = default;

WindowFrameProviderGtk::Asset::Asset(const WindowFrameProviderGtk::Asset& src) =
    default;

WindowFrameProviderGtk::Asset& WindowFrameProviderGtk::Asset::operator=(
    const WindowFrameProviderGtk::Asset& src) = default;

WindowFrameProviderGtk::Asset::~Asset() = default;

WindowFrameProviderGtk::WindowFrameProviderGtk(ui::FrameType type,
                                               bool solid_frame,
                                               bool tiled,
                                               bool maximized)
    : type_(type),
      solid_frame_(solid_frame),
      tiled_(tiled),
      maximized_(maximized) {
  GtkSettings* settings = gtk_settings_get_default();
  // Unretained() is safe since WindowFrameProviderGtk will own the signals.
  auto callback = base::BindRepeating(&WindowFrameProviderGtk::OnThemeChanged,
                                      base::Unretained(this));
  for (const auto& signal : GetThemeChangedSignals(settings)) {
    theme_signals_.emplace_back(settings, signal.c_str(), callback,
                                G_CONNECT_AFTER);
  }
}

WindowFrameProviderGtk::~WindowFrameProviderGtk() = default;

gfx::RoundedCornersF WindowFrameProviderGtk::GetCornerRadiiDip() {
  if (!corner_radii_dip_.has_value()) {
    corner_radii_dip_ =
        ComputeCornerRadii(type_, solid_frame_, tiled_, maximized_);
  }
  return *corner_radii_dip_;
}

bool WindowFrameProviderGtk::IsTopFrameTranslucent() {
  if (!top_frame_is_translucent_.has_value()) {
    top_frame_is_translucent_ = !solid_frame_ && HeaderIsTranslucent(type_);
  }
  return *top_frame_is_translucent_;
}

gfx::Insets WindowFrameProviderGtk::GetFrameThicknessDip() {
  if (!frame_thickness_dip_.has_value()) {
    const auto& asset = GetOrCreateAsset(1.0f);

    // In GTK4, there's no way to obtain the frame thickness from CSS values
    // directly, so we must determine it experimentally based on the drawn
    // bitmaps.
    auto get_inset = [&](auto&& pixel_iterator) -> int {
      for (int i = 0; i < asset.frame_size_px; ++i) {
        if (SkColorGetA(pixel_iterator(i))) {
          return asset.frame_size_px - i;
        }
      }
      return 0;
    };

    frame_thickness_dip_ = gfx::Insets::TLBR(
        get_inset([&](int i) {
          return asset.focused_bitmap.getColor(2 * asset.frame_size_px, i);
        }),
        get_inset([&](int i) {
          return asset.focused_bitmap.getColor(i, 2 * asset.frame_size_px);
        }),
        get_inset([&](int i) {
          return asset.focused_bitmap.getColor(2 * asset.frame_size_px,
                                               BitmapSizePx(asset) - i - 1);
        }),
        get_inset([&](int i) {
          return asset.focused_bitmap.getColor(BitmapSizePx(asset) - i - 1,
                                               2 * asset.frame_size_px);
        }));
  }
  return *frame_thickness_dip_;
}

int WindowFrameProviderGtk::GetTopAreaMinHeightDip() {
  if (!top_area_min_height_dip_.has_value()) {
    auto context = HeaderContext(type_, solid_frame_, tiled_, maximized_, true);
    top_area_min_height_dip_ = GetMinimumContentSize(context).height();
  }
  return *top_area_min_height_dip_;
}

gfx::Insets WindowFrameProviderGtk::GetTopAreaPaddingDip() {
  if (!top_area_padding_dip_.has_value()) {
    auto context = HeaderContext(type_, solid_frame_, tiled_, maximized_, true);
    top_area_padding_dip_ = GtkStyleContextGetPadding(context);
  }
  return *top_area_padding_dip_;
}

gfx::Insets WindowFrameProviderGtk::GetTopAreaBorderDip() {
  if (!top_area_border_dip_.has_value()) {
    auto context = HeaderContext(type_, solid_frame_, tiled_, maximized_, true);
    top_area_border_dip_ = GtkStyleContextGetBorder(context);
  }
  return *top_area_border_dip_;
}

void WindowFrameProviderGtk::PaintWindowFrame(gfx::Canvas* canvas,
                                              const gfx::Rect& rect_dip,
                                              int top_area_height_dip,
                                              bool focused,
                                              const gfx::Insets& input_insets) {
  gfx::ScopedCanvas scoped_canvas(canvas);
  float scale = canvas->UndoDeviceScaleFactor();

  // GetFrameThicknessDip() may add an entry to `assets_`, so call it before
  // taking a reference to the asset for `scale`.
  const gfx::Insets frame_thickness_dip = GetFrameThicknessDip();
  const auto& asset = GetOrCreateAsset(scale);

  const auto input_insets_px = gfx::ScaleToRoundedInsets(input_insets, scale);
  auto effective_frame_thickness_px =
      gfx::ScaleToRoundedInsets(frame_thickness_dip, scale);
  effective_frame_thickness_px.SetToMax(input_insets_px);

  auto client_bounds_px = gfx::ScaleToRoundedRect(rect_dip, scale);
  client_bounds_px.Inset(effective_frame_thickness_px);

  gfx::Rect src_rect(gfx::Size(BitmapSizePx(asset), BitmapSizePx(asset)));
  src_rect.Inset(gfx::Insets(asset.frame_size_px) -
                 effective_frame_thickness_px);

  auto corner_w = std::min(asset.frame_size_px, client_bounds_px.width() / 2);
  auto corner_h = std::min(asset.frame_size_px, client_bounds_px.height() / 2);
  auto edge_w = client_bounds_px.width() - 2 * corner_w;
  auto edge_h = client_bounds_px.height() - 2 * corner_h;

  auto corner_insets =
      effective_frame_thickness_px + gfx::Insets::VH(corner_h, corner_w);

  auto image = gfx::ImageSkia::CreateFrom1xBitmap(
      focused ? asset.focused_bitmap : asset.unfocused_bitmap);

  auto draw_image = [&](int src_x, int src_y, int src_w, int src_h, int dst_x,
                        int dst_y, int dst_w, int dst_h) {
    if (src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0) {
      return;
    }
    canvas->DrawImageInt(image, src_x, src_y, src_w, src_h, dst_x, dst_y, dst_w,
                         dst_h, false);
  };

  // Top left corner
  draw_image(src_rect.x(), src_rect.y(), corner_insets.left(),
             corner_insets.top(), 0, 0, corner_insets.left(),
             corner_insets.top());
  // Top right corner
  draw_image(BitmapSizePx(asset) - asset.frame_size_px - corner_w, src_rect.y(),
             corner_insets.right(), corner_insets.top(),
             client_bounds_px.right() - corner_w, 0, corner_insets.right(),
             corner_insets.top());
  // Bottom left corner
  draw_image(src_rect.x(), BitmapSizePx(asset) - asset.frame_size_px - corner_h,
             corner_insets.left(), corner_insets.bottom(), 0,
             client_bounds_px.bottom() - corner_h, corner_insets.left(),
             corner_insets.bottom());
  // Bottom right corner
  draw_image(BitmapSizePx(asset) - asset.frame_size_px - corner_w,
             BitmapSizePx(asset) - asset.frame_size_px - corner_h,
             corner_insets.right(), corner_insets.bottom(),
             client_bounds_px.right() - corner_w,
             client_bounds_px.bottom() - corner_h, corner_insets.right(),
             corner_insets.bottom());
  // Top edge
  draw_image(2 * asset.frame_size_px, src_rect.y(), 1,
             effective_frame_thickness_px.top(), corner_insets.left(), 0,
             edge_w, effective_frame_thickness_px.top());
  // Left edge
  draw_image(src_rect.x(), 2 * asset.frame_size_px,
             effective_frame_thickness_px.left(), 1, 0, corner_insets.top(),
             effective_frame_thickness_px.left(), edge_h);
  // Bottom edge
  draw_image(2 * asset.frame_size_px, BitmapSizePx(asset) - asset.frame_size_px,
             1, effective_frame_thickness_px.bottom(), corner_insets.left(),
             client_bounds_px.bottom(), edge_w,
             effective_frame_thickness_px.bottom());
  // Right edge
  draw_image(BitmapSizePx(asset) - asset.frame_size_px, 2 * asset.frame_size_px,
             effective_frame_thickness_px.right(), 1, client_bounds_px.right(),
             corner_insets.top(), effective_frame_thickness_px.right(), edge_h);

  const int top_area_bottom_dip = rect_dip.y() + top_area_height_dip;
  const int top_area_bottom_px = base::ClampCeil(top_area_bottom_dip * scale);
  const int top_area_height_px = top_area_bottom_px - client_bounds_px.y();

  // Skip when the headerbar has no area
  if (client_bounds_px.width() <= 0 || top_area_height_px <= 0) {
    return;
  }

  auto header = PaintHeaderbar(
      {client_bounds_px.width(), top_area_height_px},
      HeaderContext(type_, solid_frame_, tiled_, maximized_, focused), scale);
  image = gfx::ImageSkia::CreateFrom1xBitmap(header);
  // In GTK4, the headerbar gets clipped by the window.
  if (GtkCheckVersion(4)) {
    gfx::RectF bounds_px =
        gfx::RectF(client_bounds_px.x(), client_bounds_px.y(), header.width(),
                   header.height());
    const gfx::RoundedCornersF radii_dip = GetCornerRadiiDip();
    const float ul = scale * radii_dip.upper_left();
    const float ur = scale * radii_dip.upper_right();
    SkVector radii[4]{{ul, ul}, {ur, ur}, {}, {}};
    SkRRect clip;
    clip.setRectRadii(gfx::RectFToSkRect(bounds_px), radii);
    canvas->sk_canvas()->clipRRect(clip, SkClipOp::kIntersect, true);
  }
  draw_image(0, 0, header.width(), header.height(), client_bounds_px.x(),
             client_bounds_px.y(), header.width(), header.height());
}

WindowFrameProviderGtk::Asset& WindowFrameProviderGtk::GetOrCreateAsset(
    float scale) {
  auto it = assets_.find(scale);
  if (it != assets_.end()) {
    return it->second;
  }
  auto& asset = assets_[scale];

  asset.frame_size_px = std::ceil(kMaxFrameSizeDip * scale);

  gfx::Rect frame_bounds_dip(kMaxFrameSizeDip, kMaxFrameSizeDip,
                             2 * kMaxFrameSizeDip, 2 * kMaxFrameSizeDip);
  auto focused_context =
      DecorationContext(solid_frame_, tiled_, maximized_, true);
  auto unfocused_context =
      DecorationContext(solid_frame_, tiled_, maximized_, false);
  if (!solid_frame_) {
    // Clear the window background so anti-aliased rounded window contents
    // composited over the frame corners do not blend with the GTK background
    // color. Outer box-shadow and border rendering remain intact.
    constexpr char kTransparentBackgroundCss[] =
        "* { background-color: transparent; background-image: none; }";
    ApplyCssToContext(focused_context, kTransparentBackgroundCss);
    ApplyCssToContext(unfocused_context, kTransparentBackgroundCss);
  }
  frame_bounds_dip.Inset(-GtkStyleContextGetPadding(focused_context));
  frame_bounds_dip.Inset(-GtkStyleContextGetBorder(focused_context));
  gfx::Size bitmap_size(BitmapSizePx(asset), BitmapSizePx(asset));
  asset.focused_bitmap = PaintBitmap(bitmap_size, gfx::RectF(frame_bounds_dip),
                                     focused_context, scale);
  asset.unfocused_bitmap = PaintBitmap(
      bitmap_size, gfx::RectF(frame_bounds_dip), unfocused_context, scale);

  return asset;
}

int WindowFrameProviderGtk::BitmapSizePx(const Asset& asset) const {
  // The window decoration will be rendered into a square with this side length.
  // The left and right sides of the decoration add 2 * kMaxDecorationThickness,
  // and the window itself has size 2 * kMaxDecorationThickness.
  return 4 * asset.frame_size_px;
}

void WindowFrameProviderGtk::OnThemeChanged(GtkSettings* settings,
                                            GtkParamSpec* param) {
  assets_.clear();
  frame_thickness_dip_ = std::nullopt;
  corner_radii_dip_ = std::nullopt;
  top_frame_is_translucent_ = std::nullopt;
  top_area_min_height_dip_ = std::nullopt;
  top_area_padding_dip_ = std::nullopt;
  top_area_border_dip_ = std::nullopt;
}

}  // namespace gtk
