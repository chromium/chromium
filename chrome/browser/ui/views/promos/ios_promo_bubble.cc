// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/promos/ios_promo_bubble.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "build/branding_buildflags.h"
#include "chrome/browser/desktop_to_mobile_promos/promos_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/views/page_action/page_action_view_interface.h"
#include "chrome/browser/ui/views/promos/ios_promo_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/theme_resources.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/desktop_to_mobile_promos/features.h"
#include "components/desktop_to_mobile_promos/promos_types.h"
#include "components/prefs/pref_service.h"
#include "components/qr_code_generator/bitmap_generator.h"
#include "components/strings/grit/components_strings.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/models/image_model.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/link.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/layout/flex_layout_types.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

namespace {

using desktop_to_mobile_promos::BubbleType;
using desktop_to_mobile_promos::PromoType;

// Generates and returns the QRCode image for the given URL `qr_code_url`.
ui::ImageModel CreateQrCodeImage(const std::string& qr_code_url) {
  // Note that the absence of a quiet zone may interfere with decoding
  // of QR codes even for small codes.
  auto qr_image = qr_code_generator::GenerateImage(
      base::as_byte_span(std::string_view(qr_code_url)),
      qr_code_generator::ModuleStyle::kCircles,
      qr_code_generator::LocatorStyle::kRounded,
      qr_code_generator::CenterImage::kProductLogo,
      qr_code_generator::QuietZone::kIncluded);

  // Generating QR code for `kQRCodeURL` should always succeed (e.g. it
  // can't result in input-too-long error or other errors).
  CHECK(qr_image.has_value());
  return ui::ImageModel::FromImageSkia(qr_image.value());
}

// Sets the shared configuration for the "reminder sent" confirmation bubble.
void SetUpBaseReminderConfirmationConfig(
    IOSPromoConstants::IOSPromoTypeConfigs& config) {
  config.promo_title_id =
      IDS_IOS_DESKTOP_PROMO_BUBBLE_REMINDER_CONFIRMATION_TITLE;
  config.accept_button_text_id =
      IDS_IOS_DESKTOP_PROMO_BUBBLE_REMINDER_CONFIRMATION_BUTTON;
  config.decline_button_text_id = 0;
  ui::ResourceBundle& bundle = ui::ResourceBundle::GetSharedInstance();
  config.promo_image = ui::ImageModel::FromImageSkia(
      *bundle.GetImageSkiaNamed(IDR_SUCCESS_GREEN_CHECKMARK));
}

// Creates and returns IOSPromoTypeConfigs for the Password bubble.
IOSPromoConstants::IOSPromoTypeConfigs SetUpPasswordBubble(
    BubbleType bubble_type) {
  IOSPromoConstants::IOSPromoTypeConfigs config;
  config.with_header = true;
  config.bubble_title_id = IDS_IOS_DESKTOP_PASSWORD_PROMO_BUBBLE_TITLE;
  config.bubble_subtitle_id = IDS_IOS_DESKTOP_PASSWORD_PROMO_BUBBLE_SUBTITLE;
  config.decline_button_text_id =
      IDS_IOS_DESKTOP_PASSWORD_PROMO_BUBBLE_BUTTON_DECLINE;
  switch (bubble_type) {
    case BubbleType::kQRCode:
      config.promo_title_id =
          IDS_IOS_DESKTOP_PASSWORD_PROMO_BUBBLE_FOOTER_TITLE;
      config.promo_description_id =
          IDS_IOS_DESKTOP_PASSWORD_PROMO_BUBBLE_FOOTER_DESCRIPTION_QR;
      config.accept_button_text_id =
          IDS_IOS_DESKTOP_PROMO_BUBBLE_BUTTON_ACCEPT_QR;
      config.promo_image = CreateQrCodeImage(
          IOSPromoConstants::kIOSPromoPasswordBubbleQRCodeURL);
      config.qr_code_url = IOSPromoConstants::kIOSPromoPasswordBubbleQRCodeURL;
      break;
    case BubbleType::kReminder:
      config.promo_title_id =
          IDS_IOS_DESKTOP_PASSWORD_PROMO_BUBBLE_FOOTER_TITLE_REMINDER;
      config.accept_button_text_id =
          IDS_IOS_DESKTOP_PROMO_BUBBLE_BUTTON_ACCEPT_REMINDER;
      config.promo_description_id =
          IDS_IOS_DESKTOP_PASSWORD_PROMO_BUBBLE_FOOTER_DESCRIPTION_REMINDER;
      break;
    case BubbleType::kReminderConfirmation: {
      SetUpBaseReminderConfirmationConfig(config);
      config.promo_description_id =
          IDS_IOS_DESKTOP_PASSWORD_PROMO_REMINDER_CONFIRMATION;
      break;
    }
  }
  return config;
}

// Creates and returns IOSPromoTypeConfigs for the Address bubble.
IOSPromoConstants::IOSPromoTypeConfigs SetUpAddressBubble(
    BubbleType bubble_type) {
  CHECK_EQ(bubble_type, BubbleType::kQRCode);
  IOSPromoConstants::IOSPromoTypeConfigs config;
  config.with_header = true;
  config.bubble_title_id = IDS_IOS_DESKTOP_ADDRESS_PROMO_BUBBLE_TITLE;
  config.bubble_subtitle_id = IDS_IOS_DESKTOP_ADDRESS_PROMO_BUBBLE_SUBTITLE;
  config.promo_title_id = IDS_IOS_DESKTOP_ADDRESS_PROMO_BUBBLE_FOOTER_TITLE;
  config.promo_description_id =
      IDS_IOS_DESKTOP_ADDRESS_PROMO_BUBBLE_FOOTER_DESCRIPTION_QR;
  config.decline_button_text_id =
      IDS_IOS_DESKTOP_ADDRESS_PROMO_BUBBLE_BUTTON_DECLINE;
  config.accept_button_text_id = IDS_IOS_DESKTOP_PROMO_BUBBLE_BUTTON_ACCEPT_QR;
  config.promo_image =
      CreateQrCodeImage(IOSPromoConstants::kIOSPromoAddressBubbleQRCodeURL);
  config.qr_code_url = IOSPromoConstants::kIOSPromoAddressBubbleQRCodeURL;
  return config;
}

// Creates and returns IOSPromoTypeConfigs for the Payment bubble.
IOSPromoConstants::IOSPromoTypeConfigs SetUpPaymentBubble(
    BubbleType bubble_type) {
  CHECK_EQ(bubble_type, BubbleType::kQRCode);
  IOSPromoConstants::IOSPromoTypeConfigs config;
  config.with_header = true;
  config.bubble_title_id =
      IDS_AUTOFILL_SAVE_CARD_CONFIRMATION_SUCCESS_TITLE_TEXT;
  config.bubble_subtitle_id =
      base::FeatureList::IsEnabled(
          autofill::features::kAutofillEnableWalletBrandingV2)
          ? IDS_AUTOFILL_SAVE_CARD_TO_WALLET_CONFIRMATION_SUCCESS_DESCRIPTION_TEXT_V2
          : IDS_AUTOFILL_SAVE_CARD_TO_WALLET_CONFIRMATION_SUCCESS_DESCRIPTION_TEXT;
  config.promo_title_id = IDS_IOS_DESKTOP_PAYMENT_PROMO_BUBBLE_FOOTER_TITLE;
  config.promo_description_id =
      IDS_IOS_DESKTOP_PAYMENT_PROMO_BUBBLE_FOOTER_DESCRIPTION_QR;
  config.decline_button_text_id =
      IDS_IOS_DESKTOP_PAYMENT_PROMO_BUBBLE_BUTTON_DECLINE;
  config.accept_button_text_id = IDS_IOS_DESKTOP_PROMO_BUBBLE_BUTTON_ACCEPT_QR;
  config.promo_image =
      CreateQrCodeImage(IOSPromoConstants::kIOSPromoPaymentBubbleQRCodeURL);
  config.qr_code_url = IOSPromoConstants::kIOSPromoPaymentBubbleQRCodeURL;
  return config;
}

// Creates and returns IOSPromoTypeConfigs for the Enhanced Browsing bubble.
IOSPromoConstants::IOSPromoTypeConfigs SetUpEnhancedBrowsingBubble(
    BubbleType bubble_type) {
  IOSPromoConstants::IOSPromoTypeConfigs config;
  config.with_header = false;
  config.decline_button_text_id = IDS_IOS_DESKTOP_PROMO_BUBBLE_BUTTON_DECLINE;
  switch (bubble_type) {
    case BubbleType::kQRCode:
      config.promo_title_id = IDS_IOS_DESKTOP_ESB_PROMO_BUBBLE_TITLE_QR;
      config.promo_description_id =
          IDS_IOS_DESKTOP_ESB_PROMO_BUBBLE_DESCRIPTION_QR;
      config.accept_button_text_id =
          IDS_IOS_DESKTOP_PROMO_BUBBLE_BUTTON_ACCEPT_QR;
      config.promo_image =
          CreateQrCodeImage(IOSPromoConstants::kIOSPromoESBBubbleQRCodeURL);
      config.qr_code_url = IOSPromoConstants::kIOSPromoESBBubbleQRCodeURL;
      break;
    case BubbleType::kReminder:
      config.promo_title_id = IDS_IOS_DESKTOP_ESB_PROMO_BUBBLE_TITLE_REMINDER;
      config.promo_description_id =
          IDS_IOS_DESKTOP_ESB_PROMO_BUBBLE_DESCRIPTION_REMINDER;
      config.accept_button_text_id =
          IDS_IOS_DESKTOP_PROMO_BUBBLE_BUTTON_ACCEPT_REMINDER;
      config.promo_image =
          ui::ImageModel::FromResourceId(IDR_ENHANCED_BROWSING_ON_IOS);
      break;
    case BubbleType::kReminderConfirmation: {
      SetUpBaseReminderConfirmationConfig(config);
      config.feature_name_id =
          IDS_IOS_DESKTOP_PROMO_BUBBLE_ENHANCED_BROWSING_FEATURE_NAME;
      config.promo_description_id = IDS_IOS_DESKTOP_PROMO_REMINDER_CONFIRMATION;
      break;
    }
  }
  return config;
}

// Creates and returns IOSPromoTypeConfigs for the Lens bubble.
IOSPromoConstants::IOSPromoTypeConfigs SetUpLensBubble(BubbleType bubble_type) {
  IOSPromoConstants::IOSPromoTypeConfigs config;
  config.with_header = false;
  config.decline_button_text_id = IDS_IOS_DESKTOP_PROMO_BUBBLE_BUTTON_DECLINE;
  switch (bubble_type) {
    case BubbleType::kQRCode:
      config.promo_title_id = IDS_IOS_DESKTOP_LENS_PROMO_BUBBLE_TITLE_QR;
      config.promo_description_id =
          IDS_IOS_DESKTOP_LENS_PROMO_BUBBLE_DESCRIPTION_QR;
      config.accept_button_text_id =
          IDS_IOS_DESKTOP_PROMO_BUBBLE_BUTTON_ACCEPT_QR;
      config.promo_image =
          CreateQrCodeImage(IOSPromoConstants::kIOSPromoLensBubbleQRCodeURL);
      config.qr_code_url = IOSPromoConstants::kIOSPromoLensBubbleQRCodeURL;
      break;
    case BubbleType::kReminder:
      config.promo_title_id = IDS_IOS_DESKTOP_LENS_PROMO_BUBBLE_TITLE_REMINDER;
      config.promo_description_id =
          IDS_IOS_DESKTOP_LENS_PROMO_BUBBLE_DESCRIPTION_REMINDER;
      config.accept_button_text_id =
          IDS_IOS_DESKTOP_PROMO_BUBBLE_BUTTON_ACCEPT_REMINDER;
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
      config.promo_image = ui::ImageModel::FromResourceId(IDR_LENS_ON_IOS_ICON);
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)
      break;
    case BubbleType::kReminderConfirmation: {
      SetUpBaseReminderConfirmationConfig(config);
      config.feature_name_id = IDS_IOS_DESKTOP_PROMO_BUBBLE_LENS_FEATURE_NAME;
      config.promo_description_id = IDS_IOS_DESKTOP_PROMO_REMINDER_CONFIRMATION;
      break;
    }
  }
  return config;
}

// Creates and returns IOSPromoTypeConfigs for the Tab Groups bubble.
IOSPromoConstants::IOSPromoTypeConfigs SetUpTabGroupsBubble(
    BubbleType bubble_type) {
  IOSPromoConstants::IOSPromoTypeConfigs config;
  config.with_header = false;
  config.decline_button_text_id = IDS_IOS_DESKTOP_PROMO_BUBBLE_BUTTON_DECLINE;
  switch (bubble_type) {
    case BubbleType::kQRCode:
      config.promo_title_id = IDS_IOS_DESKTOP_TAB_GROUPS_PROMO_BUBBLE_TITLE_QR;
      config.promo_description_id =
          IDS_IOS_DESKTOP_TAB_GROUPS_PROMO_BUBBLE_DESCRIPTION_QR;
      config.accept_button_text_id =
          IDS_IOS_DESKTOP_PROMO_BUBBLE_BUTTON_ACCEPT_QR;
      config.promo_image =
          CreateQrCodeImage(IOSPromoConstants::kIOSPromoTabGroupsQRCodeURL);
      config.qr_code_url = IOSPromoConstants::kIOSPromoTabGroupsQRCodeURL;
      break;
    case BubbleType::kReminder:
      config.promo_title_id =
          IDS_IOS_DESKTOP_TAB_GROUPS_PROMO_BUBBLE_TITLE_REMINDER;
      config.promo_description_id =
          IDS_IOS_DESKTOP_TAB_GROUPS_PROMO_BUBBLE_DESCRIPTION_REMINDER;
      config.accept_button_text_id =
          IDS_IOS_DESKTOP_PROMO_BUBBLE_BUTTON_ACCEPT_REMINDER;
      config.promo_image =
          ui::ImageModel::FromResourceId(IDR_TAB_GROUPS_ON_IOS_ICON);
      break;
    case BubbleType::kReminderConfirmation: {
      SetUpBaseReminderConfirmationConfig(config);
      config.promo_description_id =
          IDS_IOS_DESKTOP_TAB_GROUPS_REMINDER_CONFIRMATION;
      break;
    }
  }
  return config;
}

// Creates and returns IOSPromoTypeConfigs for the Price Tracking bubble.
IOSPromoConstants::IOSPromoTypeConfigs SetUpPriceTrackingBubble(
    BubbleType bubble_type) {
  IOSPromoConstants::IOSPromoTypeConfigs config;
  config.with_header = false;
  config.decline_button_text_id = IDS_IOS_DESKTOP_PROMO_BUBBLE_BUTTON_DECLINE;
  switch (bubble_type) {
    case BubbleType::kQRCode:
      config.promo_title_id =
          IDS_IOS_DESKTOP_PRICE_TRACKING_PROMO_BUBBLE_TITLE_QR;
      config.promo_description_id =
          IDS_IOS_DESKTOP_PRICE_TRACKING_DESCRIPTION_QR;
      config.accept_button_text_id =
          IDS_IOS_DESKTOP_PROMO_BUBBLE_BUTTON_ACCEPT_QR;
      config.promo_image =
          CreateQrCodeImage(IOSPromoConstants::kIOSPromoPriceTrackingQRCodeURL);
      config.qr_code_url = IOSPromoConstants::kIOSPromoPriceTrackingQRCodeURL;
      break;
    case BubbleType::kReminder:
      config.promo_title_id =
          IDS_IOS_DESKTOP_PRICE_TRACKING_PROMO_BUBBLE_TITLE_REMINDER;
      config.promo_description_id =
          IDS_IOS_DESKTOP_PRICE_TRACKING_PROMO_BUBBLE_DESCRIPTION_REMINDER;
      config.accept_button_text_id =
          IDS_IOS_DESKTOP_PROMO_BUBBLE_BUTTON_ACCEPT_REMINDER;
      config.promo_image =
          ui::ImageModel::FromResourceId(IDR_PRICE_TRACKING_ON_IOS_ICON);
      break;
    case BubbleType::kReminderConfirmation: {
      SetUpBaseReminderConfirmationConfig(config);
      config.promo_description_id =
          IDS_IOS_DESKTOP_PRICE_TRACKING_REMINDER_CONFIRMATION;
      break;
    }
  }
  return config;
}

// Creates and returns IOSPromoTypeConfigs for the Safety bubble.
IOSPromoConstants::IOSPromoTypeConfigs SetUpSafetyBubble(
    BubbleType bubble_type) {
  IOSPromoConstants::IOSPromoTypeConfigs config;
  config.with_header = false;
  switch (bubble_type) {
    case BubbleType::kQRCode:
      config.with_banner = true;
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
      config.banner_light_id = IDR_SAFETY_ON_IOS;
      config.banner_dark_id = IDR_SAFETY_ON_IOS_DARK;
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)
      config.promo_title_id = IDS_IOS_DESKTOP_SAFETY_PROMO_BUBBLE_TITLE_QR;
      config.promo_description_id =
          IDS_IOS_DESKTOP_SAFETY_PROMO_BUBBLE_DESCRIPTION_QR;
      config.promo_image =
          CreateQrCodeImage(IOSPromoConstants::kIOSPromoSafetyQRCodeURL);
      config.qr_code_url = IOSPromoConstants::kIOSPromoSafetyQRCodeURL;
      break;
    case BubbleType::kReminder:
      config.with_banner = true;
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
      config.banner_light_id = IDR_SAFETY_ON_IOS;
      config.banner_dark_id = IDR_SAFETY_ON_IOS_DARK;
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)
      config.promo_title_id =
          IDS_IOS_DESKTOP_SAFETY_PROMO_BUBBLE_TITLE_REMINDER;
      config.promo_description_id =
          IDS_IOS_DESKTOP_SAFETY_PROMO_BUBBLE_DESCRIPTION_REMINDER;
      config.accept_button_text_id =
          IDS_IOS_DESKTOP_PROMO_BUBBLE_BUTTON_ACCEPT_REMINDER;
      config.decline_button_text_id =
          IDS_IOS_DESKTOP_PROMO_BUBBLE_BUTTON_DECLINE;
      break;
    case BubbleType::kReminderConfirmation:
      SetUpBaseReminderConfirmationConfig(config);
      config.promo_description_id =
          IDS_IOS_DESKTOP_SAFETY_PROMO_REMINDER_CONFIRMATION;
      break;
  }
  return config;
}

}  // namespace

DEFINE_ELEMENT_IDENTIFIER_VALUE(kIOSPromoBubbleElementId);

// Pointer to BubbleDialogDelegate instance.
views::BubbleDialogDelegate* IOSPromoBubble::ios_promo_delegate_ = nullptr;
desktop_to_mobile_promos::PromoType IOSPromoBubble::current_promo_type_;

class IOSPromoBubble::IOSPromoBubbleDelegate : public ui::DialogModelDelegate {
 public:
  IOSPromoBubbleDelegate(Profile* profile,
                         PromoType promo_type,
                         base::ScopedClosureRunner keep_anchor_visible)
      : profile_(profile),
        promo_type_(promo_type),
        ios_promo_prefs_config_(promos_utils::IOSPromoPrefsConfig(promo_type)),
        keep_anchor_visible_(std::move(keep_anchor_visible)) {}

  // Handler for when the window closes.
  void OnWindowClosing() {
    ios_promo_delegate_ = nullptr;
    keep_anchor_visible_.RunAndReset();
  }

  // Callback for when the bubble is dismissed.
  void OnDismissal() {
    // Don't record a histogram if either of the buttons' callbacks have run
    // and a histogram has already been recorded.
    if (!impression_histogram_already_recorded_) {
      RecordIOSDesktopPromoUserInteractionHistogram(
          promo_type_,
          profile_->GetPrefs()->GetInteger(
              ios_promo_prefs_config_.promo_impressions_counter_pref_name),
          promos_utils::DesktopIOSPromoAction::kDismissed);
    }
  }

  // Callback for when the "No thanks" button is clicked.
  void OnNoThanksButtonClicked() {
    impression_histogram_already_recorded_ = true;

    profile_->GetPrefs()->SetBoolean(
        ios_promo_prefs_config_.promo_opt_out_pref_name, true);

    promos_utils::RecordIOSDesktopPromoUserInteractionHistogram(
        promo_type_,
        profile_->GetPrefs()->GetInteger(
            ios_promo_prefs_config_.promo_impressions_counter_pref_name),
        promos_utils::DesktopIOSPromoAction::kNoThanksClicked);

    ios_promo_delegate_->GetWidget()->Close();
  }

  // Callback for when the primary action/acceptance button is clicked.
  void AcceptButtonClicked(BubbleType bubble_type) {
    // TODO(crbug.com/438769954): Handle user action and record metrics.
    ios_promo_delegate_->GetWidget()->Close();
  }

 private:
  // Pointer to the current Profile.
  const raw_ptr<Profile> profile_;

  // Flag tracking whether the impression histogram has already been
  // recorded.
  bool impression_histogram_already_recorded_ = false;

  // Promo type for the current promo bubble.
  const PromoType promo_type_;

  // The structure that holds the configurations of the current promo type.
  const promos_utils::IOSPromoPrefsConfig ios_promo_prefs_config_;

  // Holds the bubble anchor visible while the promo bubble is open.
  base::ScopedClosureRunner keep_anchor_visible_;
};

// static
IOSPromoConstants::IOSPromoTypeConfigs IOSPromoBubble::SetUpBubble(
    PromoType promo_type,
    BubbleType bubble_type) {
  switch (promo_type) {
    case PromoType::kPassword:
      return SetUpPasswordBubble(bubble_type);
    case PromoType::kAddress:
      return SetUpAddressBubble(bubble_type);
    case PromoType::kPayment:
      return SetUpPaymentBubble(bubble_type);
    case PromoType::kEnhancedBrowsing:
      return SetUpEnhancedBrowsingBubble(bubble_type);
    case PromoType::kLens:
      return SetUpLensBubble(bubble_type);
    case PromoType::kTabGroups:
      return SetUpTabGroupsBubble(bubble_type);
    case PromoType::kPriceTracking:
      return SetUpPriceTrackingBubble(bubble_type);
    case PromoType::kSafety:
      return SetUpSafetyBubble(bubble_type);
  }
}

// static
std::unique_ptr<views::View> IOSPromoBubble::CreateContentView(
    IOSPromoBubble::IOSPromoBubbleDelegate* bubble_delegate,
    const IOSPromoConstants::IOSPromoTypeConfigs& ios_promo_config,
    bool with_title,
    BubbleType bubble_type) {
  auto content_view =
      views::Builder<views::BoxLayoutView>()
          .SetOrientation(views::BoxLayout::Orientation::kVertical)
          .SetBetweenChildSpacing(
              views::LayoutProvider::Get()->GetDistanceMetric(
                  views::DistanceMetric::DISTANCE_UNRELATED_CONTROL_VERTICAL))
          .Build();

  if (with_title) {
    auto title_view =
        views::Builder<views::Label>()
            .SetText(l10n_util::GetStringUTF16(ios_promo_config.promo_title_id))
            .SetTextStyle(views::style::STYLE_BODY_2_MEDIUM)
            .SetMultiLine(true)
            .SetHorizontalAlignment(gfx::HorizontalAlignment::ALIGN_TO_HEAD)
            .SetProperty(
                views::kMarginsKey,
                gfx::Insets::TLBR(
                    (views::LayoutProvider::Get()->GetDistanceMetric(
                        views::DISTANCE_DIALOG_CONTENT_MARGIN_TOP_TEXT)),
                    0, 0, 0))
            .Build();
    content_view->AddChildView(std::move(title_view));
  }

  content_view->AddChildView(
      CreateImageAndBodyTextView(ios_promo_config, bubble_type));
  content_view->AddChildView(
      CreateButtonsView(bubble_delegate, ios_promo_config, bubble_type));

  return content_view;
}

// static
std::unique_ptr<views::View> IOSPromoBubble::CreateButtonsView(
    IOSPromoBubble::IOSPromoBubbleDelegate* bubble_delegate,
    const IOSPromoConstants::IOSPromoTypeConfigs& ios_promo_config,
    BubbleType bubble_type) {
  auto decline_button_callback = base::BindRepeating(
      &IOSPromoBubble::IOSPromoBubbleDelegate::OnNoThanksButtonClicked,
      base::Unretained(bubble_delegate));

  auto decline_button = views::Builder<views::MdTextButton>()
                            .SetText(l10n_util::GetStringUTF16(
                                ios_promo_config.decline_button_text_id))
                            .SetIsDefault(false)
                            .SetCallback(decline_button_callback);

  auto button_container_builder =
      views::Builder<views::BoxLayoutView>()
          .SetOrientation(views::BoxLayout::Orientation::kHorizontal)
          .SetMainAxisAlignment(views::BoxLayout::MainAxisAlignment::kEnd)
          .SetBetweenChildSpacing(
              views::LayoutProvider::Get()->GetDistanceMetric(
                  views::DistanceMetric::DISTANCE_RELATED_BUTTON_HORIZONTAL));
  button_container_builder.AddChild(decline_button);

  // TODO(crbug.com/462698052): Remove once all the mobile-promo-on-desktop
  // promos have been migrated to the user education service.
  if (MobilePromoOnDesktopEnabled()) {
    auto accept_button_callback = base::BindRepeating(
        &IOSPromoBubble::IOSPromoBubbleDelegate::AcceptButtonClicked,
        base::Unretained(bubble_delegate), bubble_type);
    auto accept_button = views::Builder<views::MdTextButton>()
                             .SetText(l10n_util::GetStringUTF16(
                                 ios_promo_config.accept_button_text_id))
                             .SetIsDefault(true)
                             .SetCallback(accept_button_callback);
    button_container_builder.AddChild(accept_button);
  }

  return std::move(button_container_builder).Build();
}

// static
std::unique_ptr<views::View> IOSPromoBubble::CreateImageAndBodyTextView(
    const IOSPromoConstants::IOSPromoTypeConfigs& ios_promo_config,
    BubbleType bubble_type,
    base::RepeatingClosure learn_more_callback) {
  const auto* layout_provider = views::LayoutProvider::Get();
  auto container =
      views::Builder<views::BoxLayoutView>()
          .SetOrientation(views::BoxLayout::Orientation::kHorizontal)
          .SetCrossAxisAlignment(views::BoxLayout::CrossAxisAlignment::kCenter)
          .SetBetweenChildSpacing(layout_provider->GetDistanceMetric(
              views::DistanceMetric::DISTANCE_RELATED_CONTROL_HORIZONTAL))
          .Build();

  if (!ios_promo_config.promo_image.IsEmpty()) {
    const int corner_radius =
        layout_provider->GetCornerRadiusMetric(views::Emphasis::kHigh);
    auto image_view_builder =
        views::Builder<views::ImageView>()
            .SetID(IOSPromoConstants::kImageViewID)
            .SetImage(ios_promo_config.promo_image)
            .SetImageSize(gfx::Size(IOSPromoConstants::kImageSize,
                                    IOSPromoConstants::kImageSize))
            // The QR code images have a border thickness of 1. Adjust the
            // corner radius to accommodate for the different inner rounding
            // when the QR code is shown.
            .SetCornerRadius(bubble_type == BubbleType::kQRCode
                                 ? corner_radius - 1
                                 : corner_radius);

    if (bubble_type == BubbleType::kQRCode) {
      image_view_builder.SetAccessibleName(
          l10n_util::GetStringUTF16(IDS_IOS_DESKTOP_PROMO_QR_CODE_ALT_TEXT));
    }

    auto image_container_builder =
        views::Builder<views::View>()
            .SetLayoutManager(std::make_unique<views::FillLayout>())
            .AddChild(std::move(image_view_builder));

    // Add a border if the image is a QRCode.
    if (bubble_type == BubbleType::kQRCode) {
      image_container_builder.SetBorder(views::CreateRoundedRectBorder(
          /*thickness=*/1, corner_radius, SK_ColorLTGRAY));
    }

    container->AddChildView(std::move(image_container_builder).Build());
  }

  auto description_label =
      views::Builder<views::Label>()
          .SetID(IOSPromoConstants::kDescriptionLabelID)
          .SetText(
              l10n_util::GetStringUTF16(ios_promo_config.promo_description_id))
          .SetTextContext(views::style::CONTEXT_DIALOG_BODY_TEXT)
          .SetTextStyle(views::style::STYLE_SECONDARY)
          .SetEnabledColor(kColorDesktopToIOSPromoFooterSubtitleLabel)
          .SetMultiLine(true)
          .SetProperty(views::kFlexBehaviorKey,
                       views::FlexSpecification(
                           views::MinimumFlexSizeRule::kScaleToMinimum,
                           views::MaximumFlexSizeRule::kPreferred,
                           /*adjust_height_for_width=*/true))
          .SetHorizontalAlignment(gfx::HorizontalAlignment::ALIGN_TO_HEAD);

  if (learn_more_callback) {
    auto* text_column = container->AddChildView(
        views::Builder<views::BoxLayoutView>()
            .SetOrientation(views::BoxLayout::Orientation::kVertical)
            .SetCrossAxisAlignment(views::BoxLayout::CrossAxisAlignment::kStart)
            .SetBetweenChildSpacing(layout_provider->GetDistanceMetric(
                views::DISTANCE_RELATED_CONTROL_VERTICAL))
            .AddChild(std::move(description_label))
            .AddChild(views::Builder<views::Link>(
                          std::make_unique<views::Link>(
                              l10n_util::GetStringUTF16(IDS_LEARN_MORE),
                              views::style::CONTEXT_DIALOG_BODY_TEXT,
                              views::style::STYLE_SECONDARY))
                          .SetID(IOSPromoConstants::kLearnMoreLinkID)
                          .SetCallback(std::move(learn_more_callback)))
            .Build());
    container->SetFlexForView(text_column, 1);
  } else {
    container->AddChildView(std::move(description_label).Build());
  }

  return container;
}

// static
void IOSPromoBubble::ShowPromoBubble(
    Anchor anchor,
    page_actions::PageActionViewInterface* highlighted_button,
    std::optional<ui::ElementIdentifier> highlighted_element,
    Profile* profile,
    PromoType promo_type,
    BubbleType bubble_type) {
  IOSPromoConstants::IOSPromoTypeConfigs ios_promo_config =
      SetUpBubble(promo_type, bubble_type);
  CHECK(!ios_promo_config.with_banner);

  if (ios_promo_delegate_) {
    return;
  }

  auto bubble_delegate_unique = std::make_unique<IOSPromoBubbleDelegate>(
      profile, promo_type, std::move(anchor.keep_anchor_visible));
  IOSPromoBubbleDelegate* bubble_delegate = bubble_delegate_unique.get();

  auto dialog_model_builder =
      ui::DialogModel::Builder(std::move(bubble_delegate_unique));

  dialog_model_builder.SetDialogDestroyingCallback(
      base::BindOnce(&IOSPromoBubbleDelegate::OnWindowClosing,
                     base::Unretained(bubble_delegate)));
  dialog_model_builder.SetCloseActionCallback(base::BindOnce(
      &IOSPromoBubbleDelegate::OnDismissal, base::Unretained(bubble_delegate)));

  if (ios_promo_config.with_header) {
    ui::ResourceBundle& bundle = ui::ResourceBundle::GetSharedInstance();
    auto banner_image = ui::ImageModel::FromImageSkia(
        *bundle.GetImageSkiaNamed(IDR_SUCCESS_GREEN_CHECKMARK));
    dialog_model_builder.SetBannerImage(banner_image);
    dialog_model_builder.SetTitle(
        l10n_util::GetStringUTF16(ios_promo_config.bubble_title_id));
    dialog_model_builder.SetSubtitle(
        l10n_util::GetStringUTF16(ios_promo_config.bubble_subtitle_id));
  } else {
    dialog_model_builder.SetTitle(
        l10n_util::GetStringUTF16(ios_promo_config.promo_title_id));
    dialog_model_builder.AddCustomField(
        std::make_unique<views::BubbleDialogModelHost::CustomView>(
            CreateContentView(bubble_delegate, ios_promo_config,
                              /*with_title=*/false, bubble_type),
            views::BubbleDialogModelHost::FieldType::kControl));
  }

  auto promo_bubble = std::make_unique<views::BubbleDialogModelHost>(
      dialog_model_builder.Build(), anchor.anchor_base, anchor.arrow);

  if (ios_promo_config.with_header) {
    promo_bubble->SetFootnoteView(CreateContentView(
        bubble_delegate, ios_promo_config, /*with_title=*/true, bubble_type));
  }

  ios_promo_delegate_ = promo_bubble.get();
  current_promo_type_ = promo_type;

  if (highlighted_element) {
    promo_bubble->SetHighlightedElement(*highlighted_element);
  } else {
    promo_bubble->set_highlight_button_when_shown(false);
  }

  views::Widget* const widget =
      views::BubbleDialogDelegate::CreateBubbleDeprecated(
          std::move(promo_bubble),
          views::Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET);
  widget->Show();
  widget->GetContentsView()->SetProperty(views::kElementIdentifierKey,
                                         kIOSPromoBubbleElementId);

  // `highlighted_button` can be null when the promo_bubble's page action is
  // anchored to the right hand side/RHS of the omnibox.
  if (highlighted_button) {
    highlighted_button->SetVisible(true);
  }
}

// static
void IOSPromoBubble::Hide() {
  if (ios_promo_delegate_) {
    ios_promo_delegate_->GetWidget()->Close();
  }
}

// static
bool IOSPromoBubble::IsPromoTypeVisible(PromoType promo_type) {
  if (!ios_promo_delegate_) {
    return false;
  }

  return current_promo_type_ == promo_type;
}
