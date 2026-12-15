// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_region_select_overlay.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/i18n/rtl.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/numerics/safe_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "cc/paint/paint_filter.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_shader.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/vector_icons/vector_icons.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPaint.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "third_party/skia/include/core/SkRect.h"
#include "third_party/skia/include/core/SkSamplingOptions.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/cursor/mojom/cursor_type.mojom-shared.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/ui_base_types.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider_key.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_host.h"
#include "ui/views/background.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/image_button_factory.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/focus/focus_search.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/delegating_layout_manager.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/layout/flex_layout_types.h"
#include "ui/views/layout/layout_types.h"
#include "ui/views/layout/proposed_layout.h"
#include "ui/views/style/typography.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/ui/omnibox/omnibox_everywhere/mac_window_util.h"
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_WIN)
#include "ui/display/win/screen_win.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/point_f.h"
#endif

#if defined(USE_AURA)
#include "ui/wm/core/window_animations.h"
#endif

// TODO(crbug.com/591837497): Split this file (and its unit tests) into a
// `region_select/` subdirectory with separate files for the coordinator,
// shared overlay view, unshared access view, and cropping helpers.
namespace omnibox_everywhere {

namespace {

using RegionCaptureSource =
    OmniboxEverywhereRegionSelectOverlay::RegionCaptureSource;

// Lens dark slate base color and derived alphas.
constexpr SkColor kSlateBaseColor = SkColorSetRGB(0x18, 0x1C, 0x22);
constexpr SkColor kChromnientSlateScrim = SkColorSetA(kSlateBaseColor, 165);
constexpr SkColor kToastBackgroundColor = SkColorSetA(kSlateBaseColor, 220);
constexpr SkColor kToastForegroundColor = SkColorSetRGB(0xEE, 0xF0, 0xF9);
constexpr SkColor kToastBorderColor = SkColorSetA(SK_ColorWHITE, 40);

// On macOS, provide extra top clearance to account for the system menu bar
// and MacBook display notches (which occupy up to ~44pt at the top). On
// other platforms, y = 0 is clear of system chrome.
#if BUILDFLAG(IS_MAC)
constexpr int kOverlayTopMargin = 56;
#else
constexpr int kOverlayTopMargin = 28;
#endif  // BUILDFLAG(IS_MAC)
constexpr int kToastHeight = 40;
constexpr int kCloseButtonSize = 36;

constexpr float kSelectionRectStrokeWidth = 2.5f;
constexpr int kSelectionStrokeOutset = 4;
constexpr int kSelectionCornerRadius = 14;

constexpr float kGlifGradientWashAlpha = 0.18f;

constexpr int kMinSelectionSize = 10;

constexpr int kAccessToastIconImageSize = 16;

// Button for the unshared-display toast CTA so Return activates it when focused
// on all platforms (including macOS where
// `PlatformStyle::kReturnClicksFocusedControl` is false), without installing a
// widget-wide default-button Return accelerator.
class ShareScreenButton : public views::MdTextButton {
  METADATA_HEADER(ShareScreenButton, views::MdTextButton)

 public:
  ShareScreenButton(PressedCallback callback, const std::u16string& text)
      : views::MdTextButton(std::move(callback), text) {
    // Allow keyboard focus on macOS even when Full Keyboard Access is disabled.
    SetFocusBehavior(FocusBehavior::ALWAYS);
  }

  ShareScreenButton(const ShareScreenButton&) = delete;
  ShareScreenButton& operator=(const ShareScreenButton&) = delete;
  ~ShareScreenButton() override = default;

  KeyClickAction GetKeyClickActionForEvent(const ui::KeyEvent& event) override {
    if (event.key_code() == ui::VKEY_RETURN) {
      return KeyClickAction::kOnKeyPress;
    }
    return views::MdTextButton::GetKeyClickActionForEvent(event);
  }
};

BEGIN_METADATA(ShareScreenButton)
END_METADATA

// Pill-shaped top toast shown on displays that have not been shared yet.
// Follows the widget's light/dark `ui::ColorProvider` tokens.
class AccessToastView : public views::View {
  METADATA_HEADER(AccessToastView, views::View)

 public:
  AccessToastView(const ui::ImageModel& leading_icon,
                  base::RepeatingClosure on_share_clicked) {
    constexpr gfx::Insets kPillInsets = gfx::Insets::TLBR(6, 14, 6, 6);
    constexpr int kIconContainerSize = 20;
    constexpr int kIconToLabelGap = 6;
    // 2dp trailing padding on the leading group + 14dp gap before the button.
    constexpr int kLabelToButtonGap = 16;
    constexpr int kButtonHeight = 36;

    auto border = std::make_unique<views::BubbleBorder>(
        views::BubbleBorder::NONE, views::BubbleBorder::STANDARD_SHADOW);
    border->set_background_color(ui::kColorSysSurface);
    bubble_border_ = border.get();
    SetBorder(std::move(border));
    SetBackground(std::make_unique<views::BubbleBackground>(bubble_border_));

    auto* layout = SetLayoutManager(std::make_unique<views::FlexLayout>());
    layout->SetOrientation(views::LayoutOrientation::kHorizontal);
    layout->SetCrossAxisAlignment(views::LayoutAlignment::kCenter);
    layout->SetInteriorMargin(kPillInsets);

    auto* icon_view = AddChildView(std::make_unique<views::ImageView>());
    icon_view->SetImage(leading_icon);
    icon_view->SetImageSize(
        gfx::Size(kAccessToastIconImageSize, kAccessToastIconImageSize));
    icon_view->SetPreferredSize(
        gfx::Size(kIconContainerSize, kIconContainerSize));
    icon_view->SetProperty(views::kMarginsKey,
                           gfx::Insets::TLBR(0, 0, 0, kIconToLabelGap));

    auto* label = AddChildView(std::make_unique<views::Label>(
        l10n_util::GetStringUTF16(IDS_OMNIBOX_EVERYWHERE_NAME),
        views::style::CONTEXT_LABEL, views::style::STYLE_BODY_3_MEDIUM));
    label->SetEnabledColor(ui::kColorSysOnSurface);
    label->SetAutoColorReadabilityEnabled(false);
    label->SetSubpixelRenderingEnabled(false);
    label->SetProperty(views::kMarginsKey,
                       gfx::Insets::TLBR(0, 0, 0, kLabelToButtonGap));
    label->SetProperty(
        views::kFlexBehaviorKey,
        views::FlexSpecification(views::LayoutOrientation::kHorizontal,
                                 views::MinimumFlexSizeRule::kScaleToZero));

    auto* share_button = AddChildView(std::make_unique<ShareScreenButton>(
        std::move(on_share_clicked),
        l10n_util::GetStringUTF16(
            IDS_OMNIBOX_EVERYWHERE_REGION_SELECT_SHARE_SCREEN_BUTTON)));
    share_button->SetProperty(
        views::kElementIdentifierKey,
        OmniboxEverywhereRegionSelectOverlay::kShareScreenButtonElementId);
    share_button->SetStyle(ui::ButtonStyle::kProminent);
    // Keep the CTA prominent even while the unshared display's widget is
    // inactive (macOS otherwise paints buttons in inactive widgets disabled).
    share_button->SetAppearDisabledInInactiveWidget(false);
    share_button->SetLabelStyle(views::style::STYLE_BODY_3_MEDIUM);
    share_button->SetCustomPadding(gfx::Insets::VH(8, 16));
    share_button->SetMinSize(gfx::Size(0, kButtonHeight));
    const std::u16string button_description = l10n_util::GetStringUTF16(
        IDS_OMNIBOX_EVERYWHERE_REGION_SELECT_SHARE_SCREEN_BUTTON_DESCRIPTION);
    share_button->GetViewAccessibility().SetDescription(button_description);
  }

  AccessToastView(const AccessToastView&) = delete;
  AccessToastView& operator=(const AccessToastView&) = delete;
  ~AccessToastView() override = default;

  void OnBoundsChanged(const gfx::Rect& previous_bounds) override {
    views::View::OnBoundsChanged(previous_bounds);
    bubble_border_->set_rounded_corners(
        gfx::RoundedCornersF(GetContentsBounds().height() * 0.5f));
  }

 private:
  raw_ptr<views::BubbleBorder> bubble_border_ = nullptr;
};

BEGIN_METADATA(AccessToastView)
END_METADATA

struct IntersectingSlice {
  // The screenshot that `phys_rect_in_screenshot` is relative to.
  SkBitmap screenshot;
  gfx::Rect dip_intersection;
  gfx::Rect phys_rect_in_screenshot;
  float scale = 1.0f;
};

gfx::Rect MapDipToPhysicalBounds(const gfx::Rect& dip_rect,
                                 const gfx::Rect& display_bounds,
                                 const gfx::Rect& pixel_bounds) {
  if (display_bounds.IsEmpty()) {
    return gfx::Rect();
  }
  const float scale_x =
      static_cast<float>(pixel_bounds.width()) / display_bounds.width();
  const float scale_y =
      static_cast<float>(pixel_bounds.height()) / display_bounds.height();
  return gfx::ScaleToRoundedRect(dip_rect - display_bounds.OffsetFromOrigin(),
                                 scale_x, scale_y) +
         pixel_bounds.OffsetFromOrigin();
}

SkColor4f ColorWithAlpha(SkColor color, float alpha) {
  SkColor4f c = SkColor4f::FromColor(color);
  c.fA = alpha;
  return c;
}

// Extracts a cropped subset of `source` into a newly allocated buffer.
// This ensures row size matches the cropped width (required for Mojo
// serialization), while releasing the full-desktop SkPixelRef from memory.
SkBitmap ExtractCompactSubset(const SkBitmap& source,
                              const gfx::Rect& crop_rect) {
  if (source.drawsNothing() || crop_rect.IsEmpty()) {
    return SkBitmap();
  }
  gfx::Rect safe_crop = crop_rect;
  safe_crop.Intersect(gfx::Rect(source.width(), source.height()));
  if (safe_crop.IsEmpty()) {
    return SkBitmap();
  }
  // Allocating independent pixels and reading straight from the source offset
  // detaches the result from the source's SkPixelRef without an intermediate
  // subset bitmap.
  SkBitmap compact_copy;
  if (!compact_copy.tryAllocPixels(
          source.info().makeWH(safe_crop.width(), safe_crop.height()))) {
    return SkBitmap();
  }
  if (!source.readPixels(compact_copy.pixmap(), safe_crop.x(), safe_crop.y())) {
    return SkBitmap();
  }
  compact_copy.setImmutable();
  return compact_copy;
}

std::pair<gfx::Rect, float> CalculateActiveBoundsAndScale(
    base::span<const IntersectingSlice> slices) {
  gfx::Rect active_dip_bounds;
  float output_scale = 0.0f;
  int64_t dominant_area = 0;

  for (const auto& slice : slices) {
    active_dip_bounds.Union(slice.dip_intersection);
    const int64_t area = static_cast<int64_t>(slice.dip_intersection.width()) *
                         slice.dip_intersection.height();
    if (area > dominant_area ||
        (area == dominant_area && slice.scale > output_scale)) {
      dominant_area = area;
      output_scale = slice.scale;
    }
  }
  return {active_dip_bounds, output_scale};
}

void DrawSlicesToCanvas(base::span<const IntersectingSlice> slices,
                        const gfx::Rect& active_dip_bounds,
                        float output_scale,
                        SkBitmap& output) {
  // If displays aren't perfectly aligned, then the "nothing" space will be
  // black.
  output.eraseColor(SK_ColorBLACK);

  SkCanvas canvas(output);
  SkPaint sk_paint;
  sk_paint.setBlendMode(SkBlendMode::kSrc);

  for (const auto& item : slices) {
    SkBitmap piece;
    if (!item.screenshot.extractSubset(
            &piece, gfx::RectToSkIRect(item.phys_rect_in_screenshot))) {
      continue;
    }

    const gfx::Rect dest_rect = gfx::ScaleToRoundedRect(
        item.dip_intersection - active_dip_bounds.OffsetFromOrigin(),
        output_scale);
    if (dest_rect.IsEmpty()) {
      continue;
    }

    const bool needs_resample = dest_rect.width() != piece.width() ||
                                dest_rect.height() != piece.height();
    const SkSamplingOptions sampling =
        needs_resample
            ? SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kNone)
            : SkSamplingOptions();

    canvas.drawImageRect(piece.asImage(),
                         SkRect::MakeIWH(piece.width(), piece.height()),
                         gfx::RectToSkRect(dest_rect), sampling, &sk_paint,
                         SkCanvas::kStrict_SrcRectConstraint);
  }
}

gfx::Rect GetDisplayPhysicalBounds(const display::Display& display) {
#if BUILDFLAG(IS_WIN)
  // Queries Windows's raw monitor pixel bounds to avoid layout drift
  // and rounding seams when converting mixed-DPI displays to/from DIPs.
  const display::win::ScreenWin* screen_win = display::win::GetScreenWin();
  if (screen_win && display::Screen::Get() == screen_win) {
    const auto sw_display =
        screen_win->GetScreenWinDisplayWithDisplayId(display.id());
    if (sw_display.display().id() == display.id() &&
        !sw_display.pixel_bounds().IsEmpty()) {
      return sw_display.pixel_bounds();
    }
  }
#endif
  return gfx::ScaleToEnclosingRect(display.bounds(),
                                   display.device_scale_factor());
}

gfx::Rect GetVirtualDesktopPixelBounds(
    const std::vector<display::Display>& displays) {
  gfx::Rect total;
  for (const auto& d : displays) {
    total.Union(GetDisplayPhysicalBounds(d));
  }
  return total;
}

std::vector<display::Display> GetTargetDisplaysForSource(
    const RegionCaptureSource& source) {
  auto* screen = display::Screen::Get();
  if (!screen) {
    return {};
  }

  const auto all_displays = screen->GetAllDisplays();
  if (all_displays.empty()) {
    return {};
  }

  // Single display (e.g. macOS screen picker or display-specific capture).
  if (source.type == RegionCaptureSource::Type::kSpecificDisplay &&
      source.display_id) {
    display::Display display;
    if (screen->GetDisplayWithDisplayId(*source.display_id, &display)) {
      return {display};
    }
    // Fall back to primary display if specified display was disconnected.
    return {screen->GetPrimaryDisplay()};
  }

  // Full virtual desktop (Windows / Linux full desktop capture).
  if (source.type == RegionCaptureSource::Type::kAllDisplays) {
    return all_displays;
  }

  return {screen->GetDisplayNearestPoint(screen->GetCursorScreenPoint())};
}

class InstructionToastChipView : public views::View {
  METADATA_HEADER(InstructionToastChipView, views::View)

 public:
  InstructionToastChipView() {
    SetCanProcessEventsWithinSubtree(false);
    GetViewAccessibility().SetIsIgnored(true);

    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kHorizontal, gfx::Insets::VH(0, 16),
        /*between_child_spacing=*/8));
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);

    constexpr int kIconSize = 20;

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
    const gfx::VectorIcon& icon = vector_icons::kGoogleLensMonochromeLogoIcon;
#else
    const gfx::VectorIcon& icon = vector_icons::kSearchIcon;
#endif

    auto icon_view = std::make_unique<views::ImageView>();
    icon_view->SetImage(
        ui::ImageModel::FromVectorIcon(icon, kToastForegroundColor, kIconSize));
    AddChildView(std::move(icon_view));

    auto label = std::make_unique<views::Label>(l10n_util::GetStringUTF16(
        IDS_LENS_OVERLAY_INITIAL_TOAST_MESSAGE_SIMPLIFIED));
    label->SetEnabledColor(kToastForegroundColor);
    label->SetAutoColorReadabilityEnabled(false);
    label->SetSubpixelRenderingEnabled(false);
    AddChildView(std::move(label));
  }

  InstructionToastChipView(const InstructionToastChipView&) = delete;
  InstructionToastChipView& operator=(const InstructionToastChipView&) = delete;
  ~InstructionToastChipView() override = default;

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    gfx::Size size = views::View::CalculatePreferredSize(available_size);
    return gfx::Size(size.width(), kToastHeight);
  }

  void OnPaintBackground(gfx::Canvas* canvas) override {
    gfx::RectF chip_rect(GetLocalBounds());
    cc::PaintFlags fill_flags;
    fill_flags.setColor(kToastBackgroundColor);
    fill_flags.setStyle(cc::PaintFlags::kFill_Style);
    fill_flags.setAntiAlias(true);
    canvas->DrawRoundRect(chip_rect, height() * 0.5f, fill_flags);
  }

  void OnPaintBorder(gfx::Canvas* canvas) override {
    gfx::RectF border_rect(GetLocalBounds());
    border_rect.Inset(0.5f);
    cc::PaintFlags border_flags;
    border_flags.setStyle(cc::PaintFlags::kStroke_Style);
    border_flags.setStrokeWidth(1.0f);
    border_flags.setColor(kToastBorderColor);
    border_flags.setAntiAlias(true);
    canvas->DrawRoundRect(border_rect, border_rect.height() * 0.5f,
                          border_flags);
  }
};

BEGIN_METADATA(InstructionToastChipView)
END_METADATA

class TeardropCursorChipView : public views::View {
  METADATA_HEADER(TeardropCursorChipView, views::View)

 public:
  static constexpr int kChipSize = 32;
  static constexpr int kPadding = 12;
  static constexpr int kTotalSize = kChipSize + (kPadding * 2);

  TeardropCursorChipView() {
    SetMirrored(false);
    SetCanProcessEventsWithinSubtree(false);
    GetViewAccessibility().SetIsIgnored(true);

    shadow_fill_flags_.setAntiAlias(true);
    shadow_fill_flags_.setStyle(cc::PaintFlags::kFill_Style);
    shadow_fill_flags_.setColor(SK_ColorWHITE);
    shadow_fill_flags_.setImageFilter(sk_make_sp<cc::DropShadowPaintFilter>(
        0.0f, 2.0f, 4.0f, 4.0f, SkColor4f{0.0f, 0.0f, 0.0f, 0.24f},
        cc::DropShadowPaintFilter::ShadowMode::kDrawShadowAndForeground,
        nullptr));

    border_flags_.setStyle(cc::PaintFlags::kStroke_Style);
    border_flags_.setStrokeWidth(1.0f);
    border_flags_.setColor(SkColorSetA(SK_ColorBLACK, 25));
    border_flags_.setAntiAlias(true);
  }

  TeardropCursorChipView(const TeardropCursorChipView&) = delete;
  TeardropCursorChipView& operator=(const TeardropCursorChipView&) = delete;
  ~TeardropCursorChipView() override = default;

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    return gfx::Size(kTotalSize, kTotalSize);
  }

  void OnPaint(gfx::Canvas* canvas) override {
    // Asymmetrical teardrop chip (radii: 4px top-left, 16px other 3
    // corners).
    const SkVector radii[4] = {SkVector::Make(4, 4), SkVector::Make(16, 16),
                               SkVector::Make(16, 16), SkVector::Make(16, 16)};
    SkRRect teardrop_rrect = SkRRect::MakeRectRadii(
        SkRect::MakeXYWH(kPadding, kPadding, kChipSize, kChipSize), radii);
    SkPath teardrop_path = SkPath::RRect(teardrop_rrect);

    canvas->DrawPath(teardrop_path, shadow_fill_flags_);
    canvas->DrawPath(teardrop_path, border_flags_);

    // Magnifying glass icon.
    constexpr int kIconSize = 20;
    const int icon_x = kPadding + (kChipSize - kIconSize) / 2;
    const int icon_y = kPadding + (kChipSize - kIconSize) / 2;
    canvas->Save();
    canvas->Translate(gfx::Vector2d(icon_x, icon_y));
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
    const gfx::VectorIcon& icon = vector_icons::kGoogleLensMonochromeLogoIcon;
#else
    const gfx::VectorIcon& icon = vector_icons::kSearchIcon;
#endif
    gfx::PaintVectorIcon(canvas, icon, kIconSize,
                         SkColorSetRGB(0x1F, 0x1F, 0x1F));
    canvas->Restore();
  }

 private:
  cc::PaintFlags shadow_fill_flags_;
  cc::PaintFlags border_flags_;
};

BEGIN_METADATA(TeardropCursorChipView)
END_METADATA

std::unique_ptr<views::ImageButton> CreateCloseButton(
    views::Button::PressedCallback callback) {
  constexpr int kIconSize = 20;
  constexpr int kRadius = kCloseButtonSize / 2;
  constexpr SkColor kCloseButtonBackgroundColor =
      SkColorSetA(kSlateBaseColor, 153);
  auto button = views::CreateVectorImageButton(std::move(callback));
  button->SetPreferredSize(gfx::Size(kCloseButtonSize, kCloseButtonSize));
  button->SetImageModel(
      views::Button::STATE_NORMAL,
      ui::ImageModel::FromVectorIcon(vector_icons::kCloseIcon, SK_ColorWHITE,
                                     kIconSize));
  const std::u16string close_label = l10n_util::GetStringUTF16(IDS_APP_CLOSE);
  button->GetViewAccessibility().SetName(close_label);
  button->SetTooltipText(close_label);
  button->SetRequestFocusOnPress(false);
  button->SetBackground(
      views::CreateRoundedRectBackground(kCloseButtonBackgroundColor, kRadius));
  views::InstallCircleHighlightPathGenerator(button.get());
  views::InkDrop::Get(button.get())->SetBaseColor(SK_ColorWHITE);
  views::InkDrop::Get(button.get())->SetLayerRegion(views::LayerRegion::kAbove);
  button->SetProperty(
      views::kElementIdentifierKey,
      OmniboxEverywhereRegionSelectOverlay::kCloseButtonElementId);
  return button;
}

// Returns the close button bounds in the host view's coordinate space;
// `is_mirrored` indicates whether the host mirrors automatically in RTL.
gfx::Rect CalculateCloseButtonBounds(int container_width, bool is_mirrored) {
  constexpr int kHorizontalMargin = 26;
  const bool place_on_left = !is_mirrored && base::i18n::IsRTL();
  const int max_x = std::max(0, container_width - kCloseButtonSize);
  const int x = place_on_left ? std::min(kHorizontalMargin, max_x)
                              : std::max(0, max_x - kHorizontalMargin);
  const int y = kOverlayTopMargin + (kToastHeight - kCloseButtonSize) / 2;
  return gfx::Rect(x, y, kCloseButtonSize, kCloseButtonSize);
}

}  // namespace

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(OmniboxEverywhereRegionSelectOverlay,
                                      kCloseButtonElementId);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(OmniboxEverywhereRegionSelectOverlay,
                                      kShareScreenButtonElementId);

// The contents of the overlay widget on a display that has to be shared before
// a region of it can be selected. There is no screenshot to show, so this dims
// the desktop and shows a top-centered toast pill with a button that asks to
// share the display. Only the share and close buttons respond to clicks.
class RegionSelectAccessView : public views::View,
                               public views::LayoutDelegate {
  METADATA_HEADER(RegionSelectAccessView, views::View)

 public:
  RegionSelectAccessView(OmniboxEverywhereRegionSelectOverlay& coordinator,
                         const ui::ImageModel& leading_icon)
      : coordinator_(coordinator) {
    SetBackground(views::CreateSolidBackground(kChromnientSlateScrim));
    GetViewAccessibility().SetRole(ax::mojom::Role::kRegion);
    GetViewAccessibility().SetName(l10n_util::GetStringUTF16(
        IDS_OMNIBOX_EVERYWHERE_REGION_SELECT_ACCESSIBLE_NAME));
    AddAccelerator(ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE));
    SetLayoutManager(std::make_unique<views::DelegatingLayoutManager>(this));

    toast_view_ = AddChildView(std::make_unique<AccessToastView>(
        leading_icon,
        base::BindRepeating(&RegionSelectAccessView::OnShareButtonClicked,
                            base::Unretained(this))));
    close_button_ = AddChildView(CreateCloseButton(
        base::BindRepeating(&RegionSelectAccessView::OnCloseButtonClicked,
                            base::Unretained(this))));
  }

  RegionSelectAccessView(const RegionSelectAccessView&) = delete;
  RegionSelectAccessView& operator=(const RegionSelectAccessView&) = delete;
  ~RegionSelectAccessView() override = default;

  views::ProposedLayout CalculateProposedLayout(
      const views::SizeBounds& size_bounds) const override {
    views::ProposedLayout layout;
    if (!size_bounds.is_fully_bounded()) {
      return layout;
    }
    const gfx::Size host_size(size_bounds.width().value(),
                              size_bounds.height().value());
    layout.host_size = host_size;
    if (toast_view_) {
      // Aligns the painted pill's top edge with `kOverlayTopMargin` (matching
      // `InstructionToastChipView` on shared displays) and centers it
      // horizontally, clamping width to the display so narrow screens elide.
      const gfx::Size toast_size = toast_view_->GetPreferredSize(
          views::SizeBounds(host_size.width(), {}));
      const int toast_width = std::min(host_size.width(), toast_size.width());
      const int toast_x = std::max(0, (host_size.width() - toast_width) / 2);
      const int toast_y =
          std::max(0, kOverlayTopMargin - toast_view_->GetInsets().top());
      layout.child_layouts.emplace_back(
          toast_view_.get(), toast_view_->GetVisible(),
          gfx::Rect(toast_x, toast_y, toast_width, toast_size.height()),
          views::SizeBounds(toast_width, toast_size.height()));
    }
    if (close_button_) {
      layout.child_layouts.emplace_back(
          close_button_.get(), close_button_->GetVisible(),
          CalculateCloseButtonBounds(host_size.width(), GetMirrored()));
    }
    return layout;
  }

  bool AcceleratorPressed(const ui::Accelerator& accelerator) override {
    if (accelerator.key_code() == ui::VKEY_ESCAPE) {
      // This closes the widget, which destroys `this`.
      coordinator_->OnDragCancelled();
      return true;
    }
    return false;
  }

 private:
  void OnCloseButtonClicked() {
    // This closes the widget, which destroys `this`.
    coordinator_->OnDragCancelled();
  }

  void OnShareButtonClicked() {
    // This closes the widget, which destroys `this`.
    coordinator_->OnShareDisplayRequested();
  }

  const raw_ref<OmniboxEverywhereRegionSelectOverlay> coordinator_;
  raw_ptr<AccessToastView> toast_view_ = nullptr;
  raw_ptr<views::ImageButton> close_button_ = nullptr;
};

BEGIN_METADATA(RegionSelectAccessView)
END_METADATA

class RegionSelectOverlayView : public views::View,
                                public views::LayoutDelegate {
  METADATA_HEADER(RegionSelectOverlayView, views::View)

 public:
  RegionSelectOverlayView(OmniboxEverywhereRegionSelectOverlay& coordinator,
                          const SkBitmap& screenshot,
                          const display::Display& display)
      : coordinator_(coordinator),
        display_(display),
#if BUILDFLAG(IS_WIN)
        display_physical_offset_(
            GetDisplayPhysicalBounds(display).OffsetFromOrigin()),
#endif
        bitmap_(screenshot),
        image_(!bitmap_.empty() ? gfx::ImageSkia::CreateFromBitmap(bitmap_, 1.f)
                                : gfx::ImageSkia()) {
    SetMirrored(false);
    SetFocusBehavior(FocusBehavior::ALWAYS);
    GetViewAccessibility().SetRole(ax::mojom::Role::kImage);
    GetViewAccessibility().SetName(l10n_util::GetStringUTF16(
        IDS_OMNIBOX_EVERYWHERE_REGION_SELECT_ACCESSIBLE_NAME));
    AddAccelerator(ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE));
    SetLayoutManager(std::make_unique<views::DelegatingLayoutManager>(this));

    toast_chip_ = AddChildView(std::make_unique<InstructionToastChipView>());
    cursor_chip_ = AddChildView(std::make_unique<TeardropCursorChipView>());
    cursor_chip_->SetVisible(false);
    cursor_chip_->SetProperty(views::kViewIgnoredByLayoutKey, true);
    close_button_ = AddChildView(CreateCloseButton(
        base::BindRepeating(&RegionSelectOverlayView::OnCloseButtonClicked,
                            base::Unretained(this))));
  }

  RegionSelectOverlayView(const RegionSelectOverlayView&) = delete;
  RegionSelectOverlayView& operator=(const RegionSelectOverlayView&) = delete;
  ~RegionSelectOverlayView() override = default;

  // Returns `event`'s location in the virtual desktop's DIP coordinate space,
  // i.e. the same space as `display::Display::bounds()`.
  //
  // A mouse drag holds pointer capture and can therefore travel onto a monitor
  // other than the one hosting this widget. So simply offsetting it by this
  // widget's display origin would drift further from true cursor position.
  gfx::Point GetScreenPointForEvent(const ui::LocatedEvent& event) const {
#if BUILDFLAG(IS_WIN)
    // A confined selection stays on `display_`, so keep the point in its scale.
    // Converting it with a neighbor monitor's scale would distort the clipped
    // rect on mixed-DPI setups.
    if (!coordinator_->confine_selection_to_display() &&
        !GetLocalBounds().Contains(event.location())) {
      if (const auto* screen_win = display::win::GetScreenWin();
          screen_win && display::Screen::Get() == screen_win) {
        const gfx::PointF phys_pt =
            gfx::ScalePoint(event.location_f(),
                            display_.device_scale_factor()) +
            display_physical_offset_;
        return gfx::ToRoundedPoint(screen_win->ScreenToDIPPoint(phys_pt));
      }
    }
#endif
    return display_.bounds().origin() + event.location().OffsetFromOrigin();
  }

  gfx::Rect GetGlobalSelectionRect(const ui::LocatedEvent& event) const {
    return gfx::BoundingRect(drag_start_screen_, GetScreenPointForEvent(event));
  }

  void HideOverlayControls() {
    if (toast_chip_) {
      toast_chip_->SetVisible(false);
    }
    if (close_button_) {
      close_button_->SetVisible(false);
    }
  }

  void SetGlobalSelectionRect(const gfx::Rect& global_rect) {
    gfx::Rect new_rect;
    if (!global_rect.IsEmpty()) {
      new_rect = global_rect;
      new_rect.Offset(-display_.bounds().OffsetFromOrigin());
      // Cull selections that do not intersect this display widget's bounds to
      // prevent scheduling invalidations on non-intersecting monitors. The
      // outset keeps the sliver of border that spills across a monitor seam.
      gfx::Rect visible_bounds = GetLocalBounds();
      visible_bounds.Outset(kSelectionStrokeOutset);
      if (!new_rect.Intersects(visible_bounds)) {
        new_rect = gfx::Rect();
      }
    }
    UpdateSelectionRect(new_rect);
  }

  ui::Cursor GetCursor(const ui::MouseEvent& event) override {
    return ui::Cursor(ui::mojom::CursorType::kCross);
  }

  int64_t display_id() const { return display_.id(); }

  bool is_dragging() const { return is_dragging_; }

  const SkBitmap& bitmap_for_testing() const { return bitmap_; }

  void AddedToWidget() override {
    views::View::AddedToWidget();
    if (views::Widget* widget = GetWidget(); widget && widget->GetRootView()) {
      widget->GetRootView()->SetMirrored(false);
    }
  }

  views::ProposedLayout CalculateProposedLayout(
      const views::SizeBounds& size_bounds) const override {
    views::ProposedLayout layout;
    if (!size_bounds.is_fully_bounded()) {
      return layout;
    }
    const gfx::Size host_size(size_bounds.width().value(),
                              size_bounds.height().value());
    layout.host_size = host_size;
    if (toast_chip_) {
      const gfx::Size toast_size = toast_chip_->GetPreferredSize();
      const int toast_x =
          std::max(0, (host_size.width() - toast_size.width()) / 2);
      layout.child_layouts.emplace_back(
          toast_chip_.get(), toast_chip_->GetVisible(),
          gfx::Rect(toast_x, kOverlayTopMargin, toast_size.width(),
                    toast_size.height()));
    }
    if (close_button_) {
      layout.child_layouts.emplace_back(
          close_button_.get(), close_button_->GetVisible(),
          CalculateCloseButtonBounds(host_size.width(), GetMirrored()));
    }
    return layout;
  }

  void DrawScreenshotImage(gfx::Canvas* canvas) {
    CHECK(!image_.isNull());
    canvas->DrawImageInt(image_, /*src_x=*/0, /*src_y=*/0,
                         /*src_w=*/image_.width(), /*src_h=*/image_.height(),
                         /*dest_x=*/0, /*dest_y=*/0,
                         /*dest_w=*/width(), /*dest_h=*/height(),
                         /*filter=*/true);
  }

  void OnPaint(gfx::Canvas* canvas) override {
    views::View::OnPaint(canvas);
    if (bitmap_.empty() || image_.isNull() || width() <= 0 || height() <= 0) {
      canvas->DrawColor(SK_ColorBLACK);
      return;
    }

    // 1. Draw base un-dimmed screenshot.
    DrawScreenshotImage(canvas);

    const bool has_selection = !selection_rect_.IsEmpty();

    if (has_selection) {
      canvas->Save();
      // Clip out the selection so the scrim and rainbow wash are applied only
      // to unselected regions.
      ClipSelection(canvas);
    }

    // 2. Apply dark scrim over the unselected area.
    canvas->FillRect(GetLocalBounds(), kChromnientSlateScrim);

    // 3. GLIF rainbow gradient wash over the unselected area.
    DrawRainbowGradientWash(canvas);

    if (has_selection) {
      canvas->Restore();

      // 4. Perimeter border with rounded corners.
      DrawSelectionBorder(canvas);
    }
  }

  void OnMouseMoved(const ui::MouseEvent& event) override {
    UpdateCursorChipPosition(event.location());
  }

  void OnMouseEntered(const ui::MouseEvent& event) override {
    UpdateCursorChipPosition(event.location());
  }

  void OnMouseExited(const ui::MouseEvent& event) override {
    if (cursor_chip_) {
      cursor_chip_->SetVisible(false);
    }
  }

  bool OnMousePressed(const ui::MouseEvent& event) override {
    if (event.IsOnlyLeftMouseButton()) {
      is_dragging_ = true;
      // Move focus onto `this` before hiding `close_button_` so
      // `View::SetVisible(false)` does not bounce focus to another widget and
      // Tab suppression applies on secondary shared displays too.
      RequestFocus();
      drag_start_screen_ = GetScreenPointForEvent(event);
      if (cursor_chip_) {
        cursor_chip_->SetVisible(false);
      }
      coordinator_->OnDragStarted();
      coordinator_->OnDragUpdated(
          display_id(), gfx::Rect(drag_start_screen_, gfx::Size(0, 0)));
      return true;
    }
    return views::View::OnMousePressed(event);
  }

  bool OnMouseDragged(const ui::MouseEvent& event) override {
    if (is_dragging_) {
      coordinator_->OnDragUpdated(display_id(), GetGlobalSelectionRect(event));
      return true;
    }
    return views::View::OnMouseDragged(event);
  }

  void OnMouseReleased(const ui::MouseEvent& event) override {
    if (is_dragging_ && event.IsLeftMouseButton()) {
      is_dragging_ = false;
      coordinator_->OnDragCompleted(display_id(),
                                    GetGlobalSelectionRect(event));
    }
  }

  void OnMouseCaptureLost() override {
    if (is_dragging_) {
      is_dragging_ = false;
      coordinator_->OnDragCancelled();
    }
  }

  void OnGestureEvent(ui::GestureEvent* event) override {
    switch (event->type()) {
      case ui::EventType::kGestureTapDown:
        event->SetHandled();
        break;
      case ui::EventType::kGestureTapCancel:
        if (is_dragging_) {
          is_dragging_ = false;
          coordinator_->OnDragCancelled();
        }
        event->SetHandled();
        break;
      case ui::EventType::kGestureScrollBegin:
        is_dragging_ = true;
        // Move focus onto `this` before hiding `close_button_` so
        // `View::SetVisible(false)` does not bounce focus to another widget and
        // Tab suppression applies on secondary shared displays too.
        RequestFocus();
        drag_start_screen_ = GetScreenPointForEvent(*event);
        if (cursor_chip_) {
          cursor_chip_->SetVisible(false);
        }
        coordinator_->OnDragStarted();
        coordinator_->OnDragUpdated(
            display_id(), gfx::Rect(drag_start_screen_, gfx::Size(0, 0)));
        event->SetHandled();
        break;
      case ui::EventType::kGestureScrollUpdate:
        if (is_dragging_) {
          coordinator_->OnDragUpdated(display_id(),
                                      GetGlobalSelectionRect(*event));
          event->SetHandled();
        }
        break;
      case ui::EventType::kGestureScrollEnd:
      case ui::EventType::kGestureEnd:
        if (is_dragging_) {
          is_dragging_ = false;
          coordinator_->OnDragCompleted(display_id(),
                                        GetGlobalSelectionRect(*event));
          event->SetHandled();
        }
        break;
      default:
        break;
    }
  }

  bool AcceleratorPressed(const ui::Accelerator& accelerator) override {
    if (accelerator.key_code() == ui::VKEY_ESCAPE) {
      is_dragging_ = false;
      coordinator_->OnDragCancelled();
      return true;
    }
    return false;
  }

 private:
  void OnCloseButtonClicked() {
    // This closes the widget, which destroys `this`.
    coordinator_->OnDragCancelled();
  }

  void UpdateCursorChipPosition(const gfx::Point& pos) {
    if (!cursor_chip_) {
      return;
    }
    if (is_dragging_) {
      cursor_chip_->SetVisible(false);
      return;
    }

    constexpr int kVisualOffset = 10;
    constexpr int kOffset = kVisualOffset - TeardropCursorChipView::kPadding;
    cursor_chip_->SetBounds(pos.x() + kOffset, pos.y() + kOffset,
                            TeardropCursorChipView::kTotalSize,
                            TeardropCursorChipView::kTotalSize);
    cursor_chip_->SetVisible(true);
  }

  void DrawRainbowGradientWash(gfx::Canvas* canvas) {
    if (width() <= 0 || height() <= 0) {
      return;
    }
    // GLIF rainbow gradient.
    const SkColor4f kGlifColors[] = {
        ColorWithAlpha(gfx::kGoogleBlue500, kGlifGradientWashAlpha),
        ColorWithAlpha(gfx::kGoogleRed500, kGlifGradientWashAlpha),
        ColorWithAlpha(gfx::kGoogleYellow500, kGlifGradientWashAlpha),
        ColorWithAlpha(gfx::kGoogleGreen500, kGlifGradientWashAlpha),
        ColorWithAlpha(gfx::kGoogleBlue500, kGlifGradientWashAlpha),
    };
    SkPoint points[2] = {SkPoint::Make(0, 0), SkPoint::Make(width(), height())};
    cc::PaintFlags gradient_flags;
    gradient_flags.setAntiAlias(true);
    gradient_flags.setStyle(cc::PaintFlags::kFill_Style);
    gradient_flags.setShader(cc::PaintShader::MakeLinearGradient(
        points, kGlifColors, nullptr, std::size(kGlifColors),
        SkTileMode::kClamp));
    canvas->DrawRect(gfx::RectF(GetLocalBounds()), gradient_flags);
  }

  SkPath GetSelectionPath() const {
    if (selection_rect_.IsEmpty()) {
      return SkPath();
    }
    const float corner_radius = std::min({
        static_cast<float>(kSelectionCornerRadius),
        selection_rect_.width() / 2.0f,
        selection_rect_.height() / 2.0f,
    });

    SkRect sk_sel_rect =
        SkRect::MakeXYWH(selection_rect_.x(), selection_rect_.y(),
                         selection_rect_.width(), selection_rect_.height());
    return SkPath::RRect(
        SkRRect::MakeRectXY(sk_sel_rect, corner_radius, corner_radius));
  }

  void ClipSelection(gfx::Canvas* canvas) {
    if (selection_rect_.IsEmpty()) {
      return;
    }
    // Clip out the selection so the scrim and rainbow wash are applied only
    // to unselected regions.
    canvas->ClipPath(GetSelectionPath(), /*do_anti_alias=*/true,
                     SkClipOp::kDifference);
  }

  void DrawSelectionBorder(gfx::Canvas* canvas) {
    if (selection_rect_.IsEmpty()) {
      return;
    }
    // Perimeter border with rounded corners.
    cc::PaintFlags stroke_flags;
    stroke_flags.setColor(SK_ColorWHITE);
    stroke_flags.setStyle(cc::PaintFlags::kStroke_Style);
    stroke_flags.setStrokeWidth(kSelectionRectStrokeWidth);
    stroke_flags.setAntiAlias(true);
    canvas->DrawPath(GetSelectionPath(), stroke_flags);
  }

  void UpdateSelectionRect(const gfx::Rect& new_rect) {
    if (new_rect == selection_rect_) {
      return;
    }
    gfx::Rect damage_rect = gfx::UnionRects(selection_rect_, new_rect);
    // Expand by stroke width plus anti-aliasing margin so the perimeter
    // border is completely cleared and redrawn.
    damage_rect.Outset(kSelectionStrokeOutset);
    // The selection can extend past this monitor; only invalidate what is
    // actually painted.
    damage_rect.Intersect(GetLocalBounds());
    selection_rect_ = new_rect;
    SchedulePaintInRect(damage_rect);
  }

  const raw_ref<OmniboxEverywhereRegionSelectOverlay> coordinator_;
  const display::Display display_;
#if BUILDFLAG(IS_WIN)
  const gfx::Vector2d display_physical_offset_;
#endif
  SkBitmap bitmap_;
  gfx::ImageSkia image_;
  raw_ptr<InstructionToastChipView> toast_chip_ = nullptr;
  raw_ptr<TeardropCursorChipView> cursor_chip_ = nullptr;
  raw_ptr<views::ImageButton> close_button_ = nullptr;
  gfx::Point drag_start_screen_;
  gfx::Rect selection_rect_;
  bool is_dragging_ = false;
};

BEGIN_METADATA(RegionSelectOverlayView)
END_METADATA

// Links the overlay's separate top-level display widgets into a single Tab
// focus cycle via `Widget::SetFocusTraversableParent()`.
class OmniboxEverywhereRegionSelectOverlay::OverlayFocusTraversable
    : public views::FocusTraversable,
      public views::FocusSearch {
 public:
  explicit OverlayFocusTraversable(
      const OmniboxEverywhereRegionSelectOverlay& coordinator)
      : views::FocusSearch(/*root=*/nullptr,
                           /*cycle=*/false,
                           /*accessibility_mode=*/false),
        coordinator_(coordinator) {}

  OverlayFocusTraversable(const OverlayFocusTraversable&) = delete;
  OverlayFocusTraversable& operator=(const OverlayFocusTraversable&) = delete;
  ~OverlayFocusTraversable() override = default;

  // views::FocusTraversable:
  views::FocusSearch* GetFocusSearch() override { return this; }
  views::FocusTraversable* GetFocusTraversableParent() override {
    return nullptr;
  }
  views::View* GetFocusTraversableParentView() override { return nullptr; }

  // views::FocusSearch:
  views::View* FindNextFocusableView(
      views::View* starting_view,
      SearchDirection search_direction,
      TraversalDirection traversal_direction,
      StartingViewPolicy check_starting_view,
      AnchoredDialogPolicy can_go_into_anchored_dialog,
      views::FocusTraversable** focus_traversable,
      views::View** focus_traversable_view) override {
    *focus_traversable = nullptr;
    *focus_traversable_view = nullptr;

    // Suppress cross-widget traversal while any display is mid-drag (its close
    // button is already hidden, so returning nullptr keeps Tab pinned on the
    // dragging view).
    const bool is_dragging =
        std::ranges::any_of(coordinator_->widgets_, [](const auto& widget) {
          if (!widget || widget->IsClosed()) {
            return false;
          }
          const auto* overlay_view =
              views::AsViewClass<RegionSelectOverlayView>(
                  widget->GetContentsView());
          return overlay_view && overlay_view->is_dragging();
        });
    if (is_dragging) {
      return nullptr;
    }

    const views::Widget* source_widget =
        starting_view ? starting_view->GetWidget() : nullptr;
    if (!source_widget) {
      return nullptr;
    }

    std::vector<views::Widget*> widgets;
    widgets.reserve(coordinator_->widgets_.size() +
                    coordinator_->access_widgets_.size());
    for (const auto& widget : coordinator_->widgets_) {
      if (widget && !widget->IsClosed() && widget->IsVisible()) {
        widgets.push_back(widget.get());
      }
    }
    for (const auto& widget : coordinator_->access_widgets_) {
      if (widget && !widget->IsClosed() && widget->IsVisible()) {
        widgets.push_back(widget.get());
      }
    }
    if (widgets.size() < 2) {
      return nullptr;
    }

    const auto it = std::ranges::find(widgets, source_widget);
    if (it == widgets.end()) {
      return nullptr;
    }

    const size_t count = widgets.size();
    const size_t current_index = static_cast<size_t>(it - widgets.begin());
    const bool reverse = search_direction == SearchDirection::kBackwards;

    for (size_t step = 1; step < count; ++step) {
      const size_t candidate_index =
          reverse ? (current_index + count - step) % count
                  : (current_index + step) % count;
      views::Widget* candidate = widgets[candidate_index];
      views::FocusTraversable* traversable = candidate->GetFocusTraversable();
      if (!traversable || !traversable->GetFocusSearch() ||
          !candidate->GetContentsView()) {
        continue;
      }
      views::FocusTraversable* ignored_traversable = nullptr;
      views::View* ignored_view = nullptr;
      views::View* next = traversable->GetFocusSearch()->FindNextFocusableView(
          /*starting_view=*/nullptr, search_direction,
          TraversalDirection::kDown, StartingViewPolicy::kCheckStartingView,
          AnchoredDialogPolicy::kSkipAnchoredDialog, &ignored_traversable,
          &ignored_view);
      if (next) {
        // When entering a focusable contents view backwards (e.g.
        // `RegionSelectOverlayView`), `RootView`'s `FocusSearch` stops at the
        // contents view without descending into its children (such as
        // `close_button_`). Search its subtree backwards so Shift+Tab mirrors
        // forward Tab order.
        if (reverse && next == candidate->GetContentsView() &&
            !next->children().empty()) {
          views::FocusSearch contents_search(next, /*cycle=*/false,
                                             /*accessibility_mode=*/false);
          if (views::View* descendant = contents_search.FindNextFocusableView(
                  /*starting_view=*/nullptr, search_direction,
                  TraversalDirection::kDown,
                  StartingViewPolicy::kCheckStartingView,
                  AnchoredDialogPolicy::kSkipAnchoredDialog,
                  &ignored_traversable, &ignored_view)) {
            return descendant;
          }
        }
        return next;
      }
    }
    return nullptr;
  }

 private:
  const raw_ref<const OmniboxEverywhereRegionSelectOverlay> coordinator_;
};

// static
std::unique_ptr<OmniboxEverywhereRegionSelectOverlay>
OmniboxEverywhereRegionSelectOverlay::Create(const SkBitmap& screenshot,
                                             const RegionCaptureSource& source,
                                             CompleteCallback callback,
                                             gfx::NativeWindow context) {
  CHECK(callback);
  auto overlay = base::WrapUnique(new OmniboxEverywhereRegionSelectOverlay(
      base::BindOnce(
          [](CompleteCallback callback,
             const RegionSelectDisplaysResult& result) {
            std::move(callback).Run(result.bitmap);
          },
          std::move(callback)),
      /*confine_selection_to_display=*/false));
  overlay->Initialize(screenshot, source, context);
  return overlay;
}

// static
std::unique_ptr<OmniboxEverywhereRegionSelectOverlay>
OmniboxEverywhereRegionSelectOverlay::CreateForDisplays(
    const RegionSelectDisplaysParams& params,
    RegionSelectDisplaysCallback callback,
    gfx::NativeWindow context,
    const ui::ImageModel& access_toast_icon,
    std::optional<ui::ColorProviderKey::ColorMode> color_mode_override) {
  CHECK(callback);
  auto overlay = base::WrapUnique(new OmniboxEverywhereRegionSelectOverlay(
      std::move(callback), /*confine_selection_to_display=*/true));
  overlay->InitializeForDisplays(params, context, access_toast_icon,
                                 color_mode_override);
  return overlay;
}

OmniboxEverywhereRegionSelectOverlay::OmniboxEverywhereRegionSelectOverlay(
    RegionSelectDisplaysCallback callback,
    bool confine_selection_to_display)
    : callback_(std::move(callback)),
      confine_selection_to_display_(confine_selection_to_display),
      focus_traversable_(std::make_unique<OverlayFocusTraversable>(*this)) {}

OmniboxEverywhereRegionSelectOverlay::~OmniboxEverywhereRegionSelectOverlay() {
  auto callback = std::move(callback_);
  ResetWidgets();
  if (callback) {
    std::move(callback).Run({});
  }
}

size_t OmniboxEverywhereRegionSelectOverlay::GetActiveWidgetIndex() const {
  if (widgets_.empty()) {
    return 0;
  }
  auto* screen = display::Screen::Get();
  if (screen) {
    const gfx::Point cursor = screen->GetCursorScreenPoint();
    // Display bounds are the source of truth for which monitor owns the
    // cursor, and are unaffected by any window-manager adjustment of the
    // widget frame.
    for (size_t i = 0; i < display_slices_.size() && i < widgets_.size(); ++i) {
      if (display_slices_[i].display.bounds().Contains(cursor)) {
        return i;
      }
    }
    // `display_slices_` is cleared by Finish(), so fall back to the widget
    // bounds once the overlay has completed.
    for (size_t i = 0; i < widgets_.size(); ++i) {
      if (widgets_[i] &&
          widgets_[i]->GetWindowBoundsInScreen().Contains(cursor)) {
        return i;
      }
    }
  }
  return 0;
}

views::Widget*
OmniboxEverywhereRegionSelectOverlay::GetActiveWidgetForTesting() {
  return widgets_.empty() ? nullptr : widgets_[GetActiveWidgetIndex()].get();
}

const views::Widget*
OmniboxEverywhereRegionSelectOverlay::GetActiveWidgetForTesting() const {
  return widgets_.empty() ? nullptr : widgets_[GetActiveWidgetIndex()].get();
}

const SkBitmap&
OmniboxEverywhereRegionSelectOverlay::GetBitmapForWidgetForTesting(
    size_t widget_index) const {
  CHECK_LT(widget_index, widgets_.size());
  auto* view = static_cast<const RegionSelectOverlayView*>(
      widgets_[widget_index]->GetContentsView());
  return view->bitmap_for_testing();  // IN-TEST
}

void OmniboxEverywhereRegionSelectOverlay::Initialize(
    const SkBitmap& screenshot,
    const RegionCaptureSource& source,
    gfx::NativeWindow context) {
  std::vector<display::Display> target_displays =
      GetTargetDisplaysForSource(source);
  if (target_displays.empty() || screenshot.drawsNothing()) {
    PostEmptyFinish();
    return;
  }

  const gfx::Rect total_pixel_bounds =
      GetVirtualDesktopPixelBounds(target_displays);
  const gfx::Point virtual_origin = total_pixel_bounds.origin();
  const gfx::Rect screenshot_bounds(0, 0, screenshot.width(),
                                    screenshot.height());

  // Every slice refers to the same pixels, those of the one screenshot.
  SkBitmap shared_screenshot = screenshot;
  shared_screenshot.setImmutable();

  for (const auto& display : target_displays) {
    gfx::Rect sub_rect;
    if (target_displays.size() == 1) {
      sub_rect = screenshot_bounds;
    } else {
      const gfx::Rect physical_bounds = GetDisplayPhysicalBounds(display);
      sub_rect = physical_bounds - virtual_origin.OffsetFromOrigin();
    }
    display_slices_.push_back({display, shared_screenshot, sub_rect});
  }
  CreateWidgets(context);
}

void OmniboxEverywhereRegionSelectOverlay::InitializeForDisplays(
    const RegionSelectDisplaysParams& params,
    gfx::NativeWindow context,
    const ui::ImageModel& access_toast_icon,
    std::optional<ui::ColorProviderKey::ColorMode> color_mode_override) {
  auto* screen = display::Screen::Get();
  if (!screen) {
    PostEmptyFinish();
    return;
  }

  // Going through the connected displays leaves out the screenshots of
  // displays that are no longer connected.
  std::vector<display::Display> access_displays;
  for (const auto& display : screen->GetAllDisplays()) {
    const auto it = params.screenshots.find(display.id());
    if (it == params.screenshots.end() || it->second.drawsNothing()) {
      access_displays.push_back(display);
      continue;
    }
    SkBitmap screenshot = it->second;
    screenshot.setImmutable();
    const gfx::Rect screenshot_bounds = gfx::SkIRectToRect(screenshot.bounds());
    display_slices_.push_back(
        {display, std::move(screenshot), screenshot_bounds});
  }

  // The toasts are only shown next to a screenshot, so there is nothing to
  // show without one.
  if (display_slices_.empty()) {
    PostEmptyFinish();
    return;
  }
  if (!access_displays.empty()) {
    CreateAccessWidgets(access_displays, context, access_toast_icon,
                        color_mode_override);
  }
  CreateWidgets(context);
}

void OmniboxEverywhereRegionSelectOverlay::PostEmptyFinish() {
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&OmniboxEverywhereRegionSelectOverlay::Finish,
                     weak_factory_.GetWeakPtr(), RegionSelectDisplaysResult{}));
}

void OmniboxEverywhereRegionSelectOverlay::CreateWidgets(
    gfx::NativeWindow context) {
  CHECK(!display_slices_.empty());

  // Determine which display should be active/focused (display nearest cursor).
  auto* screen = display::Screen::Get();
  int64_t active_display_id =
      screen
          ? screen->GetDisplayNearestPoint(screen->GetCursorScreenPoint()).id()
          : display_slices_[0].display.id();

  views::Widget* active_widget = nullptr;

  for (const auto& slice : display_slices_) {
    const gfx::Rect crop_rect =
        gfx::IntersectRects(slice.sub_rect_in_screenshot,
                            gfx::SkIRectToRect(slice.screenshot.bounds()));

    SkBitmap display_bitmap;
    if (!crop_rect.IsEmpty()) {
      slice.screenshot.extractSubset(&display_bitmap,
                                     gfx::RectToSkIRect(crop_rect));
    }

    // Screenshot overlay widgets use hardcoded dark colors, so force dark mode
    // to keep button ink-drops and focus rings legible in OS light mode.
    std::unique_ptr<views::Widget> widget =
        CreateWidgetForDisplay(slice.display,
                               std::make_unique<RegionSelectOverlayView>(
                                   *this, display_bitmap, slice.display),
                               context, ui::ColorProviderKey::ColorMode::kDark);

    if (slice.display.id() == active_display_id) {
      active_widget = widget.get();
    }

    widgets_.push_back(std::move(widget));
  }

  // Fallback to the first display's widget if the cursor is not located within
  // any target display.
  if (!active_widget && !widgets_.empty()) {
    active_widget = widgets_[0].get();
  }

  for (const auto& widget : widgets_) {
    if (widget.get() == active_widget) {
      widget->Show();
    } else {
      widget->ShowInactive();
    }
  }

  if (active_widget) {
    active_widget->Activate();
#if BUILDFLAG(IS_MAC)
    ActivateWindowOnMac(active_widget->GetNativeWindow());
#endif  // BUILDFLAG(IS_MAC)
    if (auto* contents = active_widget->GetContentsView()) {
      contents->RequestFocus();
    }
  }
}

void OmniboxEverywhereRegionSelectOverlay::CreateAccessWidgets(
    const std::vector<display::Display>& displays,
    gfx::NativeWindow context,
    const ui::ImageModel& access_toast_icon,
    std::optional<ui::ColorProviderKey::ColorMode> color_mode_override) {
  const ui::ImageModel leading_icon =
      access_toast_icon.IsEmpty()
          ? ui::ImageModel::FromVectorIcon(vector_icons::kSearchIcon,
                                           ui::kColorSysOnSurface,
                                           kAccessToastIconImageSize)
          : access_toast_icon;
  for (const auto& display : displays) {
    std::unique_ptr<views::Widget> widget = CreateWidgetForDisplay(
        display, std::make_unique<RegionSelectAccessView>(*this, leading_icon),
        context, color_mode_override);
    // Only a widget that shows a screenshot is activated, which
    // `CreateWidgets()` does.
    widget->ShowInactive();
    access_widgets_.push_back(std::move(widget));
  }
}

std::unique_ptr<views::Widget>
OmniboxEverywhereRegionSelectOverlay::CreateWidgetForDisplay(
    const display::Display& display,
    std::unique_ptr<views::View> contents_view,
    gfx::NativeWindow context,
    std::optional<ui::ColorProviderKey::ColorMode> color_mode_override) {
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  params.name = "OmniboxEverywhereRegionSelectOverlay";
  params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;
  params.shadow_type = views::Widget::InitParams::ShadowType::kNone;
#if BUILDFLAG(IS_MAC)
  // Required to support Widget::SetActivationIndependence().
  params.z_order = ui::ZOrderLevel::kFloatingWindow;
#else
  params.z_order = ui::ZOrderLevel::kFloatingUIElement;
#endif
  params.activatable = views::Widget::InitParams::Activatable::kYes;
  params.visible_on_all_workspaces = true;
  params.bounds = display.bounds();
  if (context) {
    params.context = context;
  }

  auto widget = std::make_unique<views::Widget>();
  if (color_mode_override.has_value()) {
    widget->SetColorModeOverride(*color_mode_override);
  }
  widget->Init(std::move(params));
#if BUILDFLAG(IS_MAC)
  widget->SetActivationIndependence(true);
  widget->SetCanAppearInExistingFullscreenSpaces(true);
#endif
  widget->MakeCloseSynchronous(base::BindOnce(
      &OmniboxEverywhereRegionSelectOverlay::OnWidgetCloseRequested,
      weak_factory_.GetWeakPtr()));

#if defined(USE_AURA)
  wm::SetWindowVisibilityAnimationTransition(widget->GetNativeView(),
                                             wm::ANIMATE_NONE);
#endif

  widget->SetContentsView(std::move(contents_view));
  widget->SetFocusTraversableParent(focus_traversable_.get());
  widget->SetFocusTraversableParentView(widget->GetRootView());

  return widget;
}

void OmniboxEverywhereRegionSelectOverlay::OnDragStarted() {
  for (const auto& widget : widgets_) {
    if (widget) {
      if (auto* overlay_view = views::AsViewClass<RegionSelectOverlayView>(
              widget->GetContentsView())) {
        overlay_view->HideOverlayControls();
      }
    }
  }
}

void OmniboxEverywhereRegionSelectOverlay::OnDragUpdated(
    int64_t source_display_id,
    const gfx::Rect& global_selection_rect) {
  const gfx::Rect selection_rect =
      MaybeConfineSelection(source_display_id, global_selection_rect);
  for (const auto& widget : widgets_) {
    if (widget) {
      if (auto* overlay_view = views::AsViewClass<RegionSelectOverlayView>(
              widget->GetContentsView())) {
        const gfx::Rect rect_for_view =
            confine_selection_to_display_ &&
                    overlay_view->display_id() != source_display_id
                ? gfx::Rect()
                : selection_rect;
        overlay_view->SetGlobalSelectionRect(rect_for_view);
      }
    }
  }
}

void OmniboxEverywhereRegionSelectOverlay::OnDragCompleted(
    int64_t source_display_id,
    const gfx::Rect& global_selection_rect) {
  const gfx::Rect selection_rect =
      MaybeConfineSelection(source_display_id, global_selection_rect);
  SkBitmap cropped = CropGlobalSelection(source_display_id, selection_rect);
  if (cropped.empty()) {
    Finish({});
    return;
  }
  Finish({.outcome = RegionSelectDisplaysResult::Outcome::kSelected,
          .bitmap = std::move(cropped)});
}

void OmniboxEverywhereRegionSelectOverlay::OnDragCancelled() {
  Finish({});
}

gfx::Rect OmniboxEverywhereRegionSelectOverlay::MaybeConfineSelection(
    int64_t source_display_id,
    const gfx::Rect& global_selection_rect) const {
  if (!confine_selection_to_display_) {
    return global_selection_rect;
  }
  const auto it = std::ranges::find(
      display_slices_, source_display_id,
      [](const DisplaySliceInfo& slice) { return slice.display.id(); });
  // Every view reports the id of a display in `display_slices_`.
  CHECK(it != display_slices_.end());
  return gfx::IntersectRects(global_selection_rect, it->display.bounds());
}

SkBitmap OmniboxEverywhereRegionSelectOverlay::CropGlobalSelection(
    int64_t source_display_id,
    const gfx::Rect& global_selection_rect) const {
  if (global_selection_rect.IsEmpty()) {
    return SkBitmap();
  }

  std::vector<IntersectingSlice> intersecting;

  for (const auto& slice : display_slices_) {
    if (confine_selection_to_display_ &&
        slice.display.id() != source_display_id) {
      continue;
    }
    // Find the intersection of the selection with the display.
    // Skip if no intersection.
    // Otherwise, map into physical bounds and union with the rest of the
    // selection.
    const gfx::Rect inter_dip =
        gfx::IntersectRects(global_selection_rect, slice.display.bounds());
    if (inter_dip.IsEmpty()) {
      continue;
    }

    gfx::Rect phys_crop = MapDipToPhysicalBounds(
        inter_dip, slice.display.bounds(), slice.sub_rect_in_screenshot);
    phys_crop.Intersect(slice.sub_rect_in_screenshot);
    phys_crop.Intersect(gfx::SkIRectToRect(slice.screenshot.bounds()));
    if (phys_crop.IsEmpty()) {
      continue;
    }

    const float slice_scale =
        std::max(static_cast<float>(slice.sub_rect_in_screenshot.width()) /
                     slice.display.bounds().width(),
                 static_cast<float>(slice.sub_rect_in_screenshot.height()) /
                     slice.display.bounds().height());

    intersecting.push_back(
        {slice.screenshot, inter_dip, phys_crop, slice_scale});
  }

  const auto [active_dip_bounds, output_scale] =
      CalculateActiveBoundsAndScale(intersecting);
  if (active_dip_bounds.width() < kMinSelectionSize ||
      active_dip_bounds.height() < kMinSelectionSize) {
    return SkBitmap();
  }

  if (intersecting.size() == 1) {
    return ExtractCompactSubset(intersecting[0].screenshot,
                                intersecting[0].phys_rect_in_screenshot);
  }

  const int out_width =
      std::max(1, base::ClampRound(active_dip_bounds.width() * output_scale));
  const int out_height =
      std::max(1, base::ClampRound(active_dip_bounds.height() * output_scale));

  SkBitmap output;
  if (!output.tryAllocPixels(
          intersecting[0].screenshot.info().makeWH(out_width, out_height))) {
    return SkBitmap();
  }

  DrawSlicesToCanvas(intersecting, active_dip_bounds, output_scale, output);

  output.setImmutable();
  return output;
}

void OmniboxEverywhereRegionSelectOverlay::Finish(
    const RegionSelectDisplaysResult& result) {
  if (!callback_) {
    return;
  }
  auto callback = std::move(callback_);
  ResetWidgets();
  std::move(callback).Run(result);
}

void OmniboxEverywhereRegionSelectOverlay::OnShareDisplayRequested() {
  Finish(
      {.outcome = RegionSelectDisplaysResult::Outcome::kShareDisplayRequested});
}

void OmniboxEverywhereRegionSelectOverlay::ResetWidgets() {
  weak_factory_.InvalidateWeakPtrs();
  auto detach_focus_traversable =
      [](const std::vector<std::unique_ptr<views::Widget>>& widgets) {
        for (const auto& widget : widgets) {
          if (widget && widget->GetRootView()) {
            widget->SetFocusTraversableParent(nullptr);
            widget->SetFocusTraversableParentView(nullptr);
          }
        }
      };
  auto hide_widgets =
      [](const std::vector<std::unique_ptr<views::Widget>>& widgets) {
        for (const auto& widget : widgets) {
          if (widget && !widget->IsClosed()) {
            // Hide before destroying so this fullscreen overlay skips any
            // platform close animation and prevents paint flashes.
            widget->Hide();
          }
        }
      };
  detach_focus_traversable(widgets_);
  detach_focus_traversable(access_widgets_);
  hide_widgets(widgets_);
  hide_widgets(access_widgets_);
  widgets_.clear();
  access_widgets_.clear();
  display_slices_.clear();
}

void OmniboxEverywhereRegionSelectOverlay::OnWidgetCloseRequested(
    views::Widget::ClosedReason reason) {
  Finish({});
}

}  // namespace omnibox_everywhere
