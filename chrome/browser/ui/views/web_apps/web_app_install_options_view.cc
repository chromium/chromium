// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/web_apps/web_app_install_options_view.h"

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/strings/string_util.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/ui/views/web_apps/web_app_install_flow_dialog_delegate.h"
#include "chrome/browser/ui/views/web_apps/web_app_views_utils.h"
#include "chrome/browser/web_applications/icons/icon_masker.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/browser_resources.h"
#include "chrome/grit/generated_resources.h"
#include "components/vector_icons/vector_icons.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/gfx/image/icon_standardizer.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_operations.h"
#include "ui/gfx/shadow_value.h"
#include "ui/gfx/text_constants.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/layout/flex_layout_types.h"
#include "ui/views/layout/flex_layout_view.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/layout/layout_types.h"
#include "ui/views/layout/table_layout.h"
#include "ui/views/layout/table_layout_view.h"
#include "ui/views/style/typography.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "url/gurl.h"

namespace web_app {

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(WebAppInstallOptionsView, kViewId);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(WebAppInstallOptionsView, kAppIconViewId);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(WebAppInstallOptionsView,
                                      kAppTitleLabelId);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(WebAppInstallOptionsView, kOriginLabelId);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(WebAppInstallOptionsView, kArrowViewId);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(WebAppInstallOptionsView,
                                      kDestinationIconViewId);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(WebAppInstallOptionsView,
                                      kDestinationLabelId);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(WebAppInstallOptionsView,
                                      kCreateShortcutCheckboxId);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(WebAppInstallOptionsView,
                                      kPinToTaskbarCheckboxId);

namespace {

constexpr int kOptionsViewInset = 10;
constexpr int kIconArrowSize = 24;
constexpr int kIllustrationCornerRadius = 8;
constexpr int kMacArrowWidth = 64;
// Small table padding around the Mac arrow: `kPwaInstallArrowCustomIcon`
// already includes internal horizontal SVG margin on each side, so minimal
// extra padding preserves comfortable visual spacing while giving the adjacent
// app and destination columns more room.
constexpr int kMacArrowSpacing = 4;

// A simple implementation of rounded shadows around the icon. The vector
// dimensions correspond to the x and y offset of the shadow. The shadow will
// appear like light is coming from the top.
gfx::ShadowValues GetIconShadowValues() {
  gfx::ShadowValues shadows;
  shadows.emplace_back(gfx::Vector2d(0, 2), 4,
                       SkColorSetA(SK_ColorBLACK, 0x3d));
  shadows.emplace_back(gfx::Vector2d(0, 1), 2,
                       SkColorSetA(SK_ColorBLACK, 0x1f));
  return shadows;
}

gfx::ImageSkia GetStandardizedIcon(const gfx::ImageSkia& image,
                                   bool is_maskable) {
  if (is_maskable) {
    return image;
  }
  image.EnsureRepsForSupportedScales();
  return gfx::CreateStandardAppIconImage(image);
}

gfx::ImageSkia ApplyShadowToIcon(const gfx::ImageSkia& image) {
  return gfx::ImageSkiaOperations::CreateImageWithDropShadow(
      image, GetIconShadowValues());
}

// Builds the aligned app-to-destination icon transfer row shared by kMac and
// kCros, wrapped in a centered flex container so the linked side columns shrink
// symmetrically when the dialog is narrowed below its preferred width.
std::unique_ptr<views::FlexLayoutView> BuildIconTransferRow(
    const gfx::ImageSkia& displayed_image,
    const std::u16string& app_title,
    const GURL& start_url,
    const ui::ImageModel& arrow_image_model,
    const gfx::Size& arrow_size,
    int arrow_spacing,
    const ui::ImageModel& destination_image_model,
    const std::u16string& destination_label_text,
    int destination_corner_radius,
    raw_ptr<views::ImageView>* icon_view_out,
    raw_ptr<views::Label>* app_title_label_out) {
  const gfx::Insets shadow_padding =
      -gfx::ShadowValue::GetMargin(GetIconShadowValues());
  CHECK_EQ(shadow_padding.left(), shadow_padding.right());
  const gfx::Insets balance_insets = gfx::Insets::TLBR(
      std::max(0, shadow_padding.bottom() - shadow_padding.top()), 0,
      std::max(0, shadow_padding.top() - shadow_padding.bottom()), 0);

  const gfx::Size app_image_size = displayed_image.size();
  const gfx::Size app_icon_total_size(
      app_image_size.width() + balance_insets.width(),
      app_image_size.height() + balance_insets.height());
  const gfx::Size destination_image_size(kLargeImageSize, kLargeImageSize);

  const int row_icon_height =
      std::max({app_icon_total_size.height(), arrow_size.height(),
                destination_image_size.height()});
  const int min_column_width =
      std::max(app_icon_total_size.width(), destination_image_size.width());

  const views::LayoutProvider* layout_provider = views::LayoutProvider::Get();
  const int modal_width = layout_provider->GetDistanceMetric(
      views::DISTANCE_MODAL_DIALOG_PREFERRED_WIDTH);
  const int dialog_horizontal_insets =
      layout_provider->GetInsetsMetric(views::INSETS_DIALOG).width();
  // `kMac` and `kCros` configure zero horizontal insets on
  // `WebAppInstallOptionsView`, so only `INSETS_DIALOG` reduces available
  // width.
  const int available_width = modal_width - dialog_horizontal_insets;
  const int max_column_width =
      std::max(min_column_width,
               (available_width - arrow_size.width() - 2 * arrow_spacing) / 2);

  const int vertical_icon_pad = (row_icon_height - kLargeImageSize) / 2;
  const int related_vertical = layout_provider->GetDistanceMetric(
      views::DISTANCE_RELATED_CONTROL_VERTICAL);
  const int label_row_top_padding =
      std::max(0, related_vertical - vertical_icon_pad);

  auto app_icon_view =
      views::Builder<views::ImageView>()
          .SetImage(ui::ImageModel::FromImageSkia(displayed_image))
          .SetImageSize(app_image_size)
          .SetPreferredSize(app_icon_total_size)
          .SetBorder(views::CreateEmptyBorder(balance_insets))
          .SetProperty(views::kElementIdentifierKey,
                       WebAppInstallOptionsView::kAppIconViewId)
          .SetProperty(views::kTableHorizAlignKey,
                       views::LayoutAlignment::kCenter)
          .SetProperty(views::kTableVertAlignKey,
                       views::LayoutAlignment::kCenter);
  if (icon_view_out) {
    app_icon_view.CopyAddressTo(icon_view_out);
  }

  auto arrow_view = views::Builder<views::ImageView>()
                        .SetImage(arrow_image_model)
                        .SetImageSize(arrow_size)
                        .SetPreferredSize(arrow_size)
                        .SetFlipCanvasOnPaintForRTLUI(true)
                        .SetProperty(views::kElementIdentifierKey,
                                     WebAppInstallOptionsView::kArrowViewId)
                        .SetProperty(views::kTableHorizAlignKey,
                                     views::LayoutAlignment::kCenter)
                        .SetProperty(views::kTableVertAlignKey,
                                     views::LayoutAlignment::kCenter);

  auto destination_icon_view =
      views::Builder<views::ImageView>()
          .SetImage(destination_image_model)
          .SetImageSize(destination_image_size)
          .SetPreferredSize(destination_image_size)
          .SetProperty(views::kElementIdentifierKey,
                       WebAppInstallOptionsView::kDestinationIconViewId)
          .SetProperty(views::kTableHorizAlignKey,
                       views::LayoutAlignment::kCenter)
          .SetProperty(views::kTableVertAlignKey,
                       views::LayoutAlignment::kCenter);
  if (destination_corner_radius > 0) {
    destination_icon_view.SetCornerRadius(destination_corner_radius);
  }

  auto app_title_label = CreateNameLabel(
      std::u16string(base::TrimWhitespace(app_title, base::TRIM_ALL)));
  app_title_label->SetHorizontalAlignment(gfx::ALIGN_CENTER);
  app_title_label->SetMaximumWidth(max_column_width);
  app_title_label->SetProperty(views::kElementIdentifierKey,
                               WebAppInstallOptionsView::kAppTitleLabelId);
  if (app_title_label_out) {
    *app_title_label_out = app_title_label.get();
  }

  auto app_origin_label =
      CreateOriginLabelFromStartUrl(start_url, /*is_primary_text=*/false);
  app_origin_label->SetHorizontalAlignment(gfx::ALIGN_CENTER);
  app_origin_label->SetMaximumWidthSingleLine(max_column_width);
  app_origin_label->SetProperty(views::kElementIdentifierKey,
                                WebAppInstallOptionsView::kOriginLabelId);
  // `SetMaximumWidthSingleLine()` causes `Label::GetTextSize()` to return the
  // already-elided width, so `Label::ShouldShowDefaultTooltip()` returns false
  // even when elided. Set the full origin as a custom tooltip while truncated
  // (this does not re-fire on font or DPI changes that leave bounds unchanged).
  app_origin_label->AddDisplayTextTruncationCallback(
      base::BindRepeating([](views::Label* label) {
        label->SetCustomTooltipText(label->IsDisplayTextTruncated()
                                        ? label->GetText()
                                        : std::u16string_view());
      }));

  const views::FlexSpecification shrinkable_label_flex(
      views::MinimumFlexSizeRule::kScaleToMinimum,
      views::MaximumFlexSizeRule::kPreferred);
  app_title_label->SetProperty(views::kFlexBehaviorKey, shrinkable_label_flex);
  app_origin_label->SetProperty(views::kFlexBehaviorKey, shrinkable_label_flex);

  auto app_labels_container =
      views::Builder<views::FlexLayoutView>()
          .SetOrientation(views::LayoutOrientation::kVertical)
          .SetCrossAxisAlignment(views::LayoutAlignment::kStretch)
          .AddChild(views::Builder<views::Label>(std::move(app_title_label)))
          .AddChild(views::Builder<views::Label>(std::move(app_origin_label)));

  auto destination_label = CreateNameLabel(destination_label_text);
  destination_label->SetHorizontalAlignment(gfx::ALIGN_CENTER);
  destination_label->SetMaximumWidth(max_column_width);
  destination_label->SetProperty(views::kElementIdentifierKey,
                                 WebAppInstallOptionsView::kDestinationLabelId);

  const int min_table_width =
      arrow_size.width() + 2 * arrow_spacing + 2 * min_column_width;
  // `TableLayout::SizeRowsAndColumns()` computes `pref.width()` before
  // `Resize()`, so `TableLayoutView::GetMinimumSize()` and
  // `GetPreferredSize(SizeBounds(w, {}))` still report the unshrunk preferred
  // width. Clamp the width with a custom `FlexRule` (floored at
  // `min_table_width`) so `FlexLayout` shrinks `table` symmetrically instead of
  // overflowing when narrowed, while still centering inside wider space.
  auto table_flex_rule = base::BindRepeating(
      [](int min_width, const views::View* view,
         const views::SizeBounds& size_bounds) {
        views::SizeBounds clamped_bounds = size_bounds;
        if (size_bounds.width().is_bounded()) {
          clamped_bounds.set_width(
              std::max(min_width, size_bounds.width().value()));
        }
        gfx::Size size = view->GetPreferredSize(clamped_bounds);
        if (clamped_bounds.width().is_bounded()) {
          size.set_width(
              std::min(size.width(), clamped_bounds.width().value()));
        }
        return size;
      },
      min_table_width);

  auto table =
      views::Builder<views::TableLayoutView>()
          .AddColumn(views::LayoutAlignment::kStretch,
                     views::LayoutAlignment::kStart,
                     /*horizontal_resize=*/1.0f,
                     views::TableLayout::ColumnSize::kUsePreferred,
                     /*fixed_width=*/0, /*min_width=*/0)
          .AddPaddingColumn(views::TableLayout::kFixedSize, arrow_spacing)
          .AddColumn(views::LayoutAlignment::kCenter,
                     views::LayoutAlignment::kCenter,
                     views::TableLayout::kFixedSize,
                     views::TableLayout::ColumnSize::kUsePreferred,
                     /*fixed_width=*/0, /*min_width=*/0)
          .AddPaddingColumn(views::TableLayout::kFixedSize, arrow_spacing)
          .AddColumn(views::LayoutAlignment::kStretch,
                     views::LayoutAlignment::kStart,
                     /*horizontal_resize=*/1.0f,
                     views::TableLayout::ColumnSize::kUsePreferred,
                     /*fixed_width=*/0, /*min_width=*/0)
          .LinkColumnSizes(std::vector<size_t>{0, 4})
          .AddRows(/*n=*/1, views::TableLayout::kFixedSize, /*height=*/0)
          .AddPaddingRow(views::TableLayout::kFixedSize, label_row_top_padding)
          .AddRows(/*n=*/1, views::TableLayout::kFixedSize, /*height=*/0)
          .AddChild(std::move(app_icon_view))
          .AddChild(std::move(arrow_view))
          .AddChild(std::move(destination_icon_view))
          .AddChild(std::move(app_labels_container))
          // Empty cell beneath the arrow.
          .AddChild(views::Builder<views::View>())
          .AddChild(views::Builder<views::Label>(std::move(destination_label)))
          .SetProperty(views::kFlexBehaviorKey,
                       views::FlexSpecification(table_flex_rule));

  return views::Builder<views::FlexLayoutView>()
      .SetOrientation(views::LayoutOrientation::kHorizontal)
      .SetMainAxisAlignment(views::LayoutAlignment::kCenter)
      .SetCrossAxisAlignment(views::LayoutAlignment::kStart)
      .AddChild(std::move(table))
      .Build();
}

}  // namespace

WebAppInstallOptionsView::OptionsData::OptionsData() = default;
WebAppInstallOptionsView::OptionsData::OptionsData(OptionsData&&) noexcept =
    default;
WebAppInstallOptionsView::OptionsData::~OptionsData() = default;

// static
std::unique_ptr<WebAppInstallOptionsView> WebAppInstallOptionsView::Create(
    OptionsData options_data) {
  return base::WrapUnique(
      new WebAppInstallOptionsView(std::move(options_data)));
}

WebAppInstallOptionsView::WebAppInstallOptionsView(OptionsData options_data) {
  if (options_data.os_type == InstallOsType::kMac) {
    CHECK(options_data.folder_image_model.has_value());
    CHECK(options_data.folder_label.has_value());
  } else {
    CHECK(!options_data.folder_image_model.has_value());
    CHECK(!options_data.folder_label.has_value());
  }
  const gfx::Insets layout_insets =
      (options_data.os_type == InstallOsType::kMac ||
       options_data.os_type == InstallOsType::kCros)
          ? gfx::Insets::VH(kOptionsViewInset, 0)
          : gfx::Insets(kOptionsViewInset);
  auto* box_layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, layout_insets,
      kOptionsViewInset));
  SetProperty(views::kElementIdentifierKey, kViewId);
  ui::ResourceBundle& bundle = ui::ResourceBundle::GetSharedInstance();

  switch (options_data.os_type) {
    case InstallOsType::kCros: {
      CHECK_EQ(box_layout->inside_border_insets().width(), 0);
      gfx::ImageSkia displayed_image = ApplyShadowToIcon(GetStandardizedIcon(
          options_data.large_icon_image, options_data.is_maskable));
      const int arrow_spacing = views::LayoutProvider::Get()->GetDistanceMetric(
          views::DISTANCE_RELATED_CONTROL_HORIZONTAL);

      AddChildView(BuildIconTransferRow(
          displayed_image, options_data.title, options_data.start_url,
          ui::ImageModel::FromVectorIcon(features::IsRoundedIconsEnabled()
                                             ? vector_icons::kArrowForwardIcon
                                             : kArrowForwardOldIcon,
                                         ui::kColorIcon),
          gfx::Size(kIconArrowSize, kIconArrowSize), arrow_spacing,
          bundle.GetThemedLottieImageNamed(IDR_WEB_APP_INTERNALS_CROS_LAUNCHER),
          l10n_util::GetStringUTF16(IDS_WEB_APP_INSTALL_LAUNCHER),
          kIllustrationCornerRadius, &icon_view_, &app_title_label_));

      AddChildView(views::Builder<views::Checkbox>()
                       .SetText(l10n_util::GetStringUTF16(
                           IDS_WEB_APP_INSTALL_PIN_TO_SHELF))
                       .SetChecked(true)
                       .CopyAddressTo(&pin_to_shelf_checkbox_)
                       .Build());

      MaybeApplyOsIconMasking(options_data.large_icon_image,
                              options_data.is_maskable);

      break;
    }
    case InstallOsType::kWin: {
      auto container =
          views::Builder<views::BoxLayoutView>()
              .SetOrientation(views::BoxLayout::Orientation::kVertical)
              .SetBetweenChildSpacing(10)
              .AddChildren(
                  views::Builder<views::BoxLayoutView>()
                      .SetOrientation(
                          views::BoxLayout::Orientation::kHorizontal)
                      .SetBetweenChildSpacing(10)
                      .AddChildren(
                          views::Builder<views::ImageView>().SetImage(
                              ui::ImageModel::FromImageSkia(
                                  options_data.icon_image)),
                          views::Builder<views::BoxLayoutView>()
                              .SetOrientation(
                                  views::BoxLayout::Orientation::kVertical)
                              .AddChildren(
                                  views::Builder<views::Label>()
                                      .SetText(l10n_util::GetStringUTF16(
                                          IDS_WEB_APP_INSTALL_ADD_TO_START_MENU))
                                      .SetTextContext(
                                          views::style::CONTEXT_LABEL)
                                      .SetTextStyle(
                                          views::style::STYLE_SECONDARY)
                                      .SetHorizontalAlignment(gfx::ALIGN_LEFT),
                                  views::Builder<views::Label>()
                                      .SetText(l10n_util::GetStringFUTF16(
                                          IDS_WEB_APP_INSTALL_CHROME_APPS_LOCATION,
                                          options_data.title))
                                      .SetTextContext(
                                          views::style::CONTEXT_LABEL)
                                      .SetTextStyle(
                                          views::style::STYLE_EMPHASIZED))),
                  views::Builder<views::Checkbox>()
                      .SetText(l10n_util::GetStringUTF16(
                          IDS_WEB_APP_INSTALL_CREATE_DESKTOP_SHORTCUT))
                      .SetChecked(true)
                      .CopyAddressTo(&add_desktop_shortcut_checkbox_)
                      .SetProperty(views::kElementIdentifierKey,
                                   kCreateShortcutCheckboxId))
              .Build();

      if (base::FeatureList::IsEnabled(features::kWebAppInstallDialogWinPin)) {
        pin_to_task_bar_checkbox_ = container->AddChildView(
            views::Builder<views::Checkbox>()
                .SetText(l10n_util::GetStringUTF16(
                    IDS_WEB_APP_INSTALL_PIN_TO_TASKBAR))
                .SetChecked(true)
                .SetProperty(views::kElementIdentifierKey,
                             kPinToTaskbarCheckboxId)
                .Build());
      }

      AddChildView(std::move(container));
      break;
    }
    case InstallOsType::kMac: {
      CHECK_EQ(box_layout->inside_border_insets().width(), 0);
      gfx::ImageSkia displayed_image =
          ApplyShadowToIcon(options_data.large_icon_image);

      AddChildView(BuildIconTransferRow(
          displayed_image, options_data.title, options_data.start_url,
          ui::ImageModel::FromVectorIcon(kPwaInstallArrowCustomIcon,
                                         ui::kColorIcon, kMacArrowWidth),
          gfx::Size(kMacArrowWidth, kMacArrowWidth), kMacArrowSpacing,
          options_data.folder_image_model.value(),
          options_data.folder_label.value(), /*destination_corner_radius=*/0,
          &icon_view_, &app_title_label_));

      MaybeApplyOsIconMasking(options_data.large_icon_image,
                              options_data.is_maskable);
      break;
    }
    case InstallOsType::kOther:
      NOTREACHED();
  }
}

void WebAppInstallOptionsView::OnIconMaskingCompleteWithShadow(
    SkBitmap masked_bitmap) {
  CHECK(icon_view_);
  gfx::Image masked_image = gfx::Image::CreateFrom1xBitmap(masked_bitmap);
  icon_view_->SetImage(ui::ImageModel::FromImageSkia(
      ApplyShadowToIcon(masked_image.AsImageSkia())));
}

void WebAppInstallOptionsView::MaybeApplyOsIconMasking(
    const gfx::ImageSkia& icon_image,
    bool is_maskable) {
  if (is_maskable && icon_view_) {
    web_app::MaskIconOnOs(
        *icon_image.bitmap(),
        base::BindOnce(
            &WebAppInstallOptionsView::OnIconMaskingCompleteWithShadow,
            weak_ptr_factory_.GetWeakPtr()));
  }
}

WebAppInstallOptionsView::~WebAppInstallOptionsView() = default;

void WebAppInstallOptionsView::SetAppTitle(std::u16string_view title) {
  if (app_title_label_) {
    app_title_label_->SetText(base::TrimWhitespace(title, base::TRIM_ALL));
  }
}

bool WebAppInstallOptionsView::IsPinToShelfChecked() const {
  return pin_to_shelf_checkbox_ && pin_to_shelf_checkbox_->GetChecked();
}

void WebAppInstallOptionsView::SetPinToShelfCheckedForTesting(bool checked) {
  if (pin_to_shelf_checkbox_) {
    pin_to_shelf_checkbox_->SetChecked(checked);
  }
}

bool WebAppInstallOptionsView::IsAddDesktopShortcutChecked() const {
  return add_desktop_shortcut_checkbox_ &&
         add_desktop_shortcut_checkbox_->GetChecked();
}

bool WebAppInstallOptionsView::IsPinToTaskBarChecked() const {
  return pin_to_task_bar_checkbox_ && pin_to_task_bar_checkbox_->GetChecked();
}

void WebAppInstallOptionsView::SetAddDesktopShortcutCheckedForTesting(
    bool checked) {
  if (add_desktop_shortcut_checkbox_) {
    add_desktop_shortcut_checkbox_->SetChecked(checked);
  }
}

void WebAppInstallOptionsView::SetPinToTaskBarCheckedForTesting(bool checked) {
  if (pin_to_task_bar_checkbox_) {
    pin_to_task_bar_checkbox_->SetChecked(checked);
  }
}

base::WeakPtr<WebAppInstallOptionsView> WebAppInstallOptionsView::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

BEGIN_METADATA(WebAppInstallOptionsView)
END_METADATA

}  // namespace web_app
