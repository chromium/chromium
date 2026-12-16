// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/user_education/ios_promo_bubble_view.h"

#include <string>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/desktop_to_mobile_promos/promos_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/desktop_to_mobile_promos/ios_promo_trigger_service.h"
#include "chrome/browser/ui/desktop_to_mobile_promos/ios_promo_trigger_service_factory.h"
#include "chrome/browser/ui/desktop_to_mobile_promos/ios_promos_utils.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/custom_corners_background.h"
#include "chrome/browser/ui/views/promos/ios_promo_bubble.h"
#include "chrome/browser/ui/views/promos/ios_promo_constants.h"
#include "chrome/browser/ui/views/user_education/impl/browser_user_education_context.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/theme_resources.h"
#include "components/desktop_to_mobile_promos/desktop_to_mobile_promos_metrics.h"
#include "components/desktop_to_mobile_promos/promos_types.h"
#include "components/sync_device_info/device_info.h"
#include "components/user_education/views/help_bubble_views.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/common/referrer.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/color/color_id.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/text_constants.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/theme_tracking_image_view.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/style/typography.h"
#include "ui/views/view.h"
#include "url/gurl.h"

using desktop_to_mobile_promos::DesktopPromoActionType;
using desktop_to_mobile_promos::DesktopPromoBubbleType;
using desktop_to_mobile_promos::LogDesktopPromoAction;
using desktop_to_mobile_promos::LogDesktopPromoBubbleCreated;
using user_education::CustomHelpBubbleUi;

namespace {

// The optional header view for the IOSPromoBubbleView that displays a green
// checkmark with a title and subtitle underneath.
class IOSPromoBubbleHeaderView : public views::View {
  METADATA_HEADER(IOSPromoBubbleHeaderView, views::View)

 public:
  IOSPromoBubbleHeaderView(const std::u16string& title,
                           const std::u16string& subtitle,
                           BrowserView* browser_view,
                           int corner_radius) {
    const auto* layout_provider = views::LayoutProvider::Get();
    const int bottom_margin = layout_provider->GetDistanceMetric(
        views::DISTANCE_DIALOG_CONTENT_MARGIN_BOTTOM_TEXT);
    const int vertical_spacing = layout_provider->GetDistanceMetric(
        views::DISTANCE_RELATED_CONTROL_VERTICAL);
    const gfx::Insets dialog_insets =
        layout_provider->GetInsetsMetric(views::INSETS_DIALOG);
    const gfx::Insets insets =
        gfx::Insets::TLBR(dialog_insets.top(), dialog_insets.left(),
                          bottom_margin, dialog_insets.right());

    SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical, insets, vertical_spacing));

    if (browser_view) {
      auto background = std::make_unique<CustomCornersBackground>(
          *this, *browser_view, ui::kColorSysSurface,
          CustomCornersBackground::FrameTheme(), corner_radius);

      CustomCornersBackground::Corners corners;
      corners[CornerOrientation::kTopLeading] = {
          CustomCornersBackground::CornerType::kRounded};
      corners[CornerOrientation::kTopTrailing] = {
          CustomCornersBackground::CornerType::kRounded};
      corners[CornerOrientation::kBottomLeading] = {
          CustomCornersBackground::CornerType::kSquare};
      corners[CornerOrientation::kBottomTrailing] = {
          CustomCornersBackground::CornerType::kSquare};
      background->SetCorners(corners);
      SetBackground(std::move(background));
    }

    // Add the green checkmark, centered horizontally.
    ui::ResourceBundle& bundle = ui::ResourceBundle::GetSharedInstance();
    AddChildView(
        views::Builder<views::BoxLayoutView>()
            .SetOrientation(views::BoxLayout::Orientation::kHorizontal)
            .SetMainAxisAlignment(views::LayoutAlignment::kCenter)
            .SetInsideBorderInsets(gfx::Insets::VH(vertical_spacing, 0))
            .AddChild(views::Builder<views::ImageView>().SetImage(
                ui::ImageModel::FromImageSkia(
                    *bundle.GetImageSkiaNamed(IDR_SUCCESS_GREEN_CHECKMARK))))
            .Build());

    // Add the header title and subtitle.
    AddChildView(
        views::Builder<views::BoxLayoutView>()
            .SetOrientation(views::BoxLayout::Orientation::kVertical)
            .SetCrossAxisAlignment(views::BoxLayout::CrossAxisAlignment::kStart)
            .AddChild(views::Builder<views::Label>()
                          .SetText(title)
                          .SetMultiLine(true)
                          .SetTextContext(views::style::CONTEXT_DIALOG_TITLE)
                          .SetTextStyle(views::style::STYLE_HEADLINE_4))
            .AddChild(
                views::Builder<views::Label>()
                    .SetText(subtitle)
                    .SetMultiLine(true)
                    .SetTextContext(views::style::CONTEXT_DIALOG_BODY_TEXT)
                    .SetTextStyle(views::style::STYLE_SECONDARY)
                    .SetHorizontalAlignment(
                        gfx::HorizontalAlignment::ALIGN_TO_HEAD))
            .Build());

    SetBorder(views::CreateSolidSidedBorder(gfx::Insets::TLBR(0, 0, 1, 0),
                                            ui::kColorSeparator));
  }
  ~IOSPromoBubbleHeaderView() override = default;
};

BEGIN_METADATA(IOSPromoBubbleHeaderView)
END_METADATA

void OpenQRCodeUrl(const std::string& url,
                   const IOSPromoBubbleView::OpenUrlCallback& open_url_callback,
                   BrowserWindowInterface* browser) {
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          GURL(url), ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui::PAGE_TRANSITION_LINK);

  if (open_url_callback) {
    open_url_callback.Run(params);
    return;
  }

  if (browser) {
    browser->OpenURL(params, /*navigation_handle_callback=*/{});
  }
}

}  // namespace

using desktop_to_mobile_promos::BubbleType;
using desktop_to_mobile_promos::PromoType;

// static
std::unique_ptr<IOSPromoBubbleView> IOSPromoBubbleView::Create(
    PromoType promo_type,
    const scoped_refptr<user_education::UserEducationContext>& context,
    user_education::FeaturePromoSpecification::BuildHelpBubbleParams params) {
  BrowserWindowInterface* const browser =
      context->AsA<BrowserUserEducationContext>()->GetBrowser();
  Profile* profile = browser->GetProfile();
  IOSPromoTriggerService* service =
      IOSPromoTriggerServiceFactory::GetForProfile(profile);
  // If the user has a synced iOS device, show the reminder bubble. Otherwise,
  // show the QR code bubble.
  BubbleType promo_bubble_type = (service && service->GetIOSDeviceToRemind())
                                     ? BubbleType::kReminder
                                     : BubbleType::kQRCode;

  auto* const anchor_element = params.anchor_element.get();
  return std::make_unique<IOSPromoBubbleView>(
      browser, profile, promo_type, promo_bubble_type,
      views::BubbleAnchor(anchor_element),
      user_education::HelpBubbleViews::TranslateArrow(params.arrow));
}

IOSPromoBubbleView::IOSPromoBubbleView(BrowserWindowInterface* browser,
                                       Profile* profile,
                                       PromoType promo_type,
                                       BubbleType promo_bubble_type,
                                       views::BubbleAnchor anchor,
                                       views::BubbleBorder::Arrow arrow)
    : views::BubbleDialogDelegateView(anchor, arrow),
      browser_(browser),
      profile_(profile),
      promo_type_(promo_type),
      promo_bubble_type_(promo_bubble_type),
      config_(IOSPromoBubble::SetUpBubble(promo_type_, promo_bubble_type_)) {
  IOSPromoTriggerService* service =
      IOSPromoTriggerServiceFactory::GetForProfile(profile_);
  if (service) {
    ios_device_info_ = service->GetIOSDeviceToRemind();
  }

  // Set up the Dialog.
  SetLayoutManager(std::make_unique<views::FillLayout>());
  SetBackgroundColor(ui::kColorSysSurface2);
  SetShowCloseButton(true);
  SetShowTitle(true);

  if (promo_bubble_type_ == BubbleType::kReminder) {
    SetTitle(
        l10n_util::GetStringFUTF16(config_.promo_title_id, GetDeviceName()));
  } else {
    SetTitle(config_.promo_title_id);
  }

  SetWidth((config_.with_header || config_.with_banner)
               ? views::DISTANCE_BUBBLE_PREFERRED_WIDTH
               : views::DISTANCE_MODAL_DIALOG_PREFERRED_WIDTH);
  if (config_.with_banner && promo_bubble_type_ == BubbleType::kQRCode) {
    AddChildView(IOSPromoBubble::CreateImageAndBodyTextView(
        config_, promo_bubble_type_,
        base::BindRepeating(&IOSPromoBubbleView::OnLearnMoreClicked,
                            base::Unretained(this))));
    SetButtons(static_cast<int>(ui::mojom::DialogButton::kNone));
  } else {
    AddChildView(IOSPromoBubble::CreateImageAndBodyTextView(
        config_, promo_bubble_type_));
    // Set up buttons.
    SetButtons(static_cast<int>(ui::mojom::DialogButton::kCancel) |
               static_cast<int>(ui::mojom::DialogButton::kOk));
    SetDefaultButton(static_cast<int>(ui::mojom::DialogButton::kOk));
    SetButtonLabel(ui::mojom::DialogButton::kOk,
                   l10n_util::GetStringUTF16(config_.accept_button_text_id));
    SetButtonLabel(ui::mojom::DialogButton::kCancel,
                   l10n_util::GetStringUTF16(config_.decline_button_text_id));
    SetButtonStyle(ui::mojom::DialogButton::kCancel, ui::ButtonStyle::kDefault);
  }
  SetCloseCallback(
      base::BindOnce(&IOSPromoBubbleView::OnDismissal, base::Unretained(this)));

  set_highlight_button_when_shown(ShouldHighlightAnchorButton());

  LogDesktopPromoBubbleCreated(promo_type_, promo_bubble_type_);

  promos_utils::IOSDesktopPromoShown(profile_, promo_type_);
}

IOSPromoBubbleView::~IOSPromoBubbleView() = default;

void IOSPromoBubbleView::AddedToWidget() {
  BubbleDialogDelegateView::AddedToWidget();
  if (config_.with_header) {
    BrowserView* const browser_view =
        browser_ ? BrowserView::GetBrowserViewForBrowser(browser_) : nullptr;
    SetHeaderView(std::make_unique<IOSPromoBubbleHeaderView>(
        l10n_util::GetStringUTF16(config_.bubble_title_id),
        l10n_util::GetStringUTF16(config_.bubble_subtitle_id), browser_view,
        GetBubbleFrameView()->GetRoundedCorners().upper_left()));
  } else if (config_.with_banner && config_.banner_light_id != -1 &&
             config_.banner_dark_id != -1) {
    const int vertical_padding =
        views::LayoutProvider::Get()->GetDistanceMetric(
            views::DISTANCE_RELATED_CONTROL_VERTICAL);
    const float top_radius =
        GetBubbleFrameView()->GetRoundedCorners().upper_left();
    auto banner_image = std::make_unique<views::ThemeTrackingImageView>(
        ui::ImageModel::FromResourceId(config_.banner_light_id),
        ui::ImageModel::FromResourceId(config_.banner_dark_id),
        ui::kColorSysSurface);
    banner_image->GetViewAccessibility().SetIsIgnored(true);
    banner_image->SetBorder(
        views::CreateEmptyBorder(gfx::Insets::VH(vertical_padding, 0)));
    banner_image->SetBackground(
        views::CreateSolidBackground(ui::kColorSysSurface));
    banner_image->SetPaintToLayer();
    banner_image->layer()->SetFillsBoundsOpaquely(false);
    banner_image->layer()->SetRoundedCornerRadius(
        gfx::RoundedCornersF(top_radius, top_radius, 0, 0));
    banner_image->layer()->SetIsFastRoundedCorner(true);
    SetHeaderView(std::move(banner_image));
  }
}

gfx::Rect IOSPromoBubbleView::GetBubbleBounds() {
  gfx::Rect bubble_bounds = BubbleDialogDelegateView::GetBubbleBounds();
  gfx::Rect anchor_rect = GetAnchorRect();

  // Manually position the bubble relative to the anchor. This mimics TOP_RIGHT
  // anchor behavior but without the arrow inset logic. For the Lens promo,
  // the bubble is attached at the top-left corner of the anchor.
  if (promo_type_ == PromoType::kLens) {
    bubble_bounds.set_x(anchor_rect.x());
    bubble_bounds.set_y(anchor_rect.y());
  } else {
    bubble_bounds.set_x(anchor_rect.right() - bubble_bounds.width());
    bubble_bounds.set_y(anchor_rect.bottom());
  }
  return bubble_bounds;
}

bool IOSPromoBubbleView::Cancel() {
  LogDesktopPromoAction(promo_type_, promo_bubble_type_,
                        DesktopPromoActionType::kCancel);

  NotifyUserAction(CustomHelpBubbleUi::UserAction::kCancel);
  return true;
}

bool IOSPromoBubbleView::Accept() {
  LogDesktopPromoAction(promo_type_, promo_bubble_type_,
                        DesktopPromoActionType::kAccept);

  switch (promo_bubble_type_) {
    case BubbleType::kReminder: {
      // Send the reminder to the iOS device and update the promo bubble with
      // the confirmation messaging.
      IOSPromoTriggerService* trigger_service =
          IOSPromoTriggerServiceFactory::GetForProfile(profile_);
      ios_device_info_ = trigger_service->GetIOSDeviceToRemind();
      if (!ios_device_info_) {
        return true;
      }

      trigger_service->SetReminderForIOSDevice(promo_type_,
                                               ios_device_info_->guid());
      promo_bubble_type_ = BubbleType::kReminderConfirmation;
      ShowReminderConfirmation();
      // Return false to prevent the bubble from closing on accept.
      return false;
    }
    case BubbleType::kQRCode: {
      OpenQRCodeUrl(config_.qr_code_url, open_url_callback_, browser_);
      return true;
    }
    case BubbleType::kReminderConfirmation:
      return true;
  }
}

void IOSPromoBubbleView::SetOpenUrlCallbackForTesting(  // IN-TEST
    OpenUrlCallback callback) {
  open_url_callback_ = std::move(callback);
}

void IOSPromoBubbleView::SetWidth(views::DistanceMetric metric) {
  set_fixed_width(views::LayoutProvider::Get()->GetDistanceMetric(metric));
}

void IOSPromoBubbleView::OnDismissal() {
  LogDesktopPromoAction(promo_type_, promo_bubble_type_,
                        DesktopPromoActionType::kDismiss);

  NotifyUserAction(CustomHelpBubbleUi::UserAction::kDismiss);
}

void IOSPromoBubbleView::OnLearnMoreClicked() {
  LogDesktopPromoAction(promo_type_, promo_bubble_type_,
                        DesktopPromoActionType::kAccept);
  std::string url = config_.qr_code_url;
  OpenUrlCallback open_url_callback = open_url_callback_;
  base::WeakPtr<BrowserWindowInterface> browser =
      browser_ ? browser_->GetWeakPtr() : nullptr;
  SetCloseCallback(base::OnceClosure());
  NotifyUserAction(CustomHelpBubbleUi::UserAction::kAction);
  OpenQRCodeUrl(url, open_url_callback, browser.get());
}

void IOSPromoBubbleView::ShowReminderConfirmation() {
  if (!ios_device_info_) {
    return;
  }

  const bool had_banner = config_.with_banner;
  config_ = IOSPromoBubble::SetUpBubble(promo_type_,
                                        BubbleType::kReminderConfirmation);

  std::u16string device_name = GetDeviceName();

  // Update the title.
  SetTitle(l10n_util::GetStringFUTF16(config_.promo_title_id, device_name));

  if (had_banner) {
    SetHeaderView(nullptr);
    SetWidth(views::DISTANCE_MODAL_DIALOG_PREFERRED_WIDTH);
    // Banner-based reminders have no body image, so rebuild the body view to
    // add the confirmation checkmark image.
    RemoveAllChildViews();
    AddChildView(IOSPromoBubble::CreateImageAndBodyTextView(
        config_, promo_bubble_type_));
  } else if (auto* image = views::AsViewClass<views::ImageView>(
                 GetViewByID(IOSPromoConstants::kImageViewID))) {
    image->SetImage(config_.promo_image);
  }

  // Update description based on promo type.
  if (auto* description = views::AsViewClass<views::Label>(
          GetViewByID(IOSPromoConstants::kDescriptionLabelID))) {
    description->SetText(GetConfirmationDescriptionText(device_name));
  }

  // Reconfigure buttons to remove the kCancel button and update the title of
  // the kOk button.
  SetButtons(static_cast<int>(ui::mojom::DialogButton::kOk));
  SetDefaultButton(static_cast<int>(ui::mojom::DialogButton::kOk));
  SetButtonLabel(ui::mojom::DialogButton::kOk,
                 l10n_util::GetStringUTF16(config_.accept_button_text_id));
  SetCloseCallback(
      base::BindOnce(&IOSPromoBubbleView::OnDismissal, base::Unretained(this)));

  LogDesktopPromoBubbleCreated(promo_type_, promo_bubble_type_);

  // Trigger a resize and layout pass.
  GetWidget()->UpdateWindowTitle();
  SizeToContents();
}

std::u16string IOSPromoBubbleView::GetConfirmationDescriptionText(
    const std::u16string& device_name) {
  switch (promo_type_) {
    case PromoType::kPassword:
    case PromoType::kTabGroups:
    case PromoType::kPriceTracking:
    case PromoType::kSafety:
      return l10n_util::GetStringFUTF16(config_.promo_description_id,
                                        device_name);
    case PromoType::kEnhancedBrowsing:
    case PromoType::kLens:
      return l10n_util::GetStringFUTF16(
          config_.promo_description_id,
          l10n_util::GetStringUTF16(config_.feature_name_id));
    case PromoType::kAddress:
    case PromoType::kPayment:
      // These types do not have a reminder flow.
      NOTREACHED();
  }
}

std::u16string IOSPromoBubbleView::GetDeviceName() const {
  // If the device info is not available, default to iPhone.
  if (!ios_device_info_) {
    return l10n_util::GetStringUTF16(IDS_IOS_DEVICE_TYPE_IPHONE);
  }

  switch (ios_device_info_->form_factor()) {
    case syncer::DeviceInfo::FormFactor::kTablet:
      return l10n_util::GetStringUTF16(IDS_IOS_DEVICE_TYPE_IPAD);
    case syncer::DeviceInfo::FormFactor::kPhone:
      return l10n_util::GetStringUTF16(IDS_IOS_DEVICE_TYPE_IPHONE);
    default:
      NOTREACHED();
  }
}

bool IOSPromoBubbleView::ShouldHighlightAnchorButton() const {
  switch (promo_type_) {
    case PromoType::kPassword:
      return true;
    case PromoType::kLens:
    case PromoType::kEnhancedBrowsing:
    case PromoType::kAddress:
    case PromoType::kPayment:
    case PromoType::kTabGroups:
    case PromoType::kPriceTracking:
    case PromoType::kSafety:
      return false;
  }
}

BEGIN_METADATA(IOSPromoBubbleView)
END_METADATA
