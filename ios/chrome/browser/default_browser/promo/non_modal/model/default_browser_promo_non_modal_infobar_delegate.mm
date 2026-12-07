// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/promo/non_modal/model/default_browser_promo_non_modal_infobar_delegate.h"

#import <UIKit/UIKit.h>

#import <array>
#import <utility>

#import "base/check_op.h"
#import "base/feature_list.h"
#import "base/notreached.h"
#import "ios/chrome/browser/default_browser/model/features.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/default_browser/promo/public/features.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/public/provider/chrome/browser/branded_images/branded_images_api.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/models/image_model.h"
#import "ui/gfx/image/image.h"

namespace {

// Title and message string IDs of the promo banner.
struct PromoStringIds {
  int title;
  int message;
};

// Strings for the arms of the Omnibox Paste experiment, indexed by arm - 1.
constexpr auto kOmniboxPasteExperimentStrings = std::to_array<PromoStringIds>({
    {IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP1,
     IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP1},
    {IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP2,
     IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP2},
    {IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP3,
     IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP3},
    {IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP4,
     IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP4},
    {IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP5,
     IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP5},
    {IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP6,
     IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP6},
    {IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP7,
     IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP7},
    {IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP8,
     IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP8},
    {IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP9,
     IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP9},
    {IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP10,
     IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP10},
});

// Strings for the arms of the App Switcher experiment, indexed by arm - 1.
constexpr auto kAppSwitcherExperimentStrings = std::to_array<PromoStringIds>({
    {IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_TITLE_EXP1,
     IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_DESCRIPTION_EXP1},
    {IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_TITLE_EXP2,
     IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_DESCRIPTION_EXP2},
    {IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_TITLE_EXP3,
     IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_DESCRIPTION_EXP3},
    {IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_TITLE_EXP4,
     IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_DESCRIPTION_EXP4},
    {IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_TITLE_EXP5,
     IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_DESCRIPTION_EXP5},
});

// Returns the strings of experiment `arm` in `arm_strings`, or `default_ids`
// if the arm is out of range.
template <size_t N>
PromoStringIds GetExperimentStrings(
    const std::array<PromoStringIds, N>& arm_strings,
    int arm,
    PromoStringIds default_ids) {
  if (arm < 1 || static_cast<size_t>(arm) > arm_strings.size()) {
    return default_ids;
  }
  return arm_strings[arm - 1];
}

// Returns the strings for the Omnibox Paste promo.
PromoStringIds GetOmniboxPastePromoStrings() {
  if (IsDefaultBrowserNonModalPromoStringsEnabled()) {
    switch (GetDefaultBrowserNonModalPromoStringsArm()) {
      case DefaultBrowserNonModalPromoStringsArm::kSkipCopyPaste:
        return {
            IDS_IOS_DEFAULT_BROWSER_NON_MODAL_PROMO_STRINGS_SKIP_COPY_PASTE_TITLE,
            IDS_IOS_DEFAULT_BROWSER_NON_MODAL_PROMO_STRINGS_SKIP_COPY_PASTE_SUBTITLE};
      case DefaultBrowserNonModalPromoStringsArm::kFewerSteps:
        return {
            IDS_IOS_DEFAULT_BROWSER_NON_MODAL_PROMO_STRINGS_FEWER_STEPS_TITLE,
            IDS_IOS_DEFAULT_BROWSER_NON_MODAL_PROMO_STRINGS_FEWER_STEPS_SUBTITLE};
    }
  }

  const PromoStringIds default_ids = {
      IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE,
      IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION};
  if (!base::FeatureList::IsEnabled(kOmniboxPastePromoExperiment)) {
    return default_ids;
  }
  return GetExperimentStrings(kOmniboxPasteExperimentStrings,
                              GetOmniboxPastePromoExperimentType(),
                              default_ids);
}

// Returns the strings for the App Switcher promo.
PromoStringIds GetAppSwitcherPromoStrings() {
  const PromoStringIds default_ids = {
      IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_TITLE,
      IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_DESCRIPTION};
  if (!base::FeatureList::IsEnabled(kAppSwitcherPromoExperiment)) {
    return default_ids;
  }
  return GetExperimentStrings(kAppSwitcherExperimentStrings,
                              GetAppSwitcherPromoExperimentType(), default_ids);
}

// Returns the strings of the promo banner for `promo_reason`.
PromoStringIds GetPromoStrings(NonModalDefaultBrowserPromoReason promo_reason) {
  switch (promo_reason) {
    case NonModalDefaultBrowserPromoReason::PromoReasonOmniboxPaste:
      return GetOmniboxPastePromoStrings();
    case NonModalDefaultBrowserPromoReason::PromoReasonAppSwitcher:
      return GetAppSwitcherPromoStrings();
    case NonModalDefaultBrowserPromoReason::PromoReasonShare:
      return {IDS_IOS_DEFAULT_BROWSER_NON_MODAL_SHARE_TITLE,
              IDS_IOS_DEFAULT_BROWSER_NON_MODAL_SHARE_DESCRIPTION};
    case NonModalDefaultBrowserPromoReason::PromoReasonNone:
      NOTREACHED();
  }
}

}  // namespace

DefaultBrowserPromoNonModalInfoBarDelegate::
    DefaultBrowserPromoNonModalInfoBarDelegate(
        NonModalDefaultBrowserPromoReason promo_reason,
        base::OnceClosure accept_callback,
        base::OnceClosure destroyed_callback)
    : promo_reason_(promo_reason),
      accept_callback_(std::move(accept_callback)),
      destroyed_callback_(std::move(destroyed_callback)) {
  CHECK_NE(promo_reason_, NonModalDefaultBrowserPromoReason::PromoReasonNone);
}

DefaultBrowserPromoNonModalInfoBarDelegate::
    ~DefaultBrowserPromoNonModalInfoBarDelegate() {
  if (destroyed_callback_) {
    std::move(destroyed_callback_).Run();
  }
}

infobars::InfoBarDelegate::InfoBarIdentifier
DefaultBrowserPromoNonModalInfoBarDelegate::GetIdentifier() const {
  return DEFAULT_BROWSER_NON_MODAL_PROMO_INFOBAR_DELEGATE_IOS;
}

std::u16string DefaultBrowserPromoNonModalInfoBarDelegate::GetTitleText()
    const {
  return l10n_util::GetStringUTF16(GetPromoStrings(promo_reason_).title);
}

std::u16string DefaultBrowserPromoNonModalInfoBarDelegate::GetMessageText()
    const {
  return l10n_util::GetStringUTF16(GetPromoStrings(promo_reason_).message);
}

int DefaultBrowserPromoNonModalInfoBarDelegate::GetButtons() const {
  return BUTTON_OK;
}

std::u16string DefaultBrowserPromoNonModalInfoBarDelegate::GetButtonLabel(
    InfoBarButton button) const {
  CHECK_EQ(button, BUTTON_OK);
  return l10n_util::GetStringUTF16(
      IDS_IOS_DEFAULT_NON_MODAL_PRIMARY_BUTTON_TEXT);
}

ui::ImageModel DefaultBrowserPromoNonModalInfoBarDelegate::GetIcon() const {
  UIImage* image = ios::provider::GetBrandedImage(
      ios::provider::BrandedImage::kNonModalDefaultBrowserPromo);
  return image ? ui::ImageModel::FromImage(gfx::Image(image))
               : ui::ImageModel();
}

bool DefaultBrowserPromoNonModalInfoBarDelegate::UseIconBackgroundTint() const {
  // The branded promo image is shown as is.
  return false;
}

bool DefaultBrowserPromoNonModalInfoBarDelegate::Accept() {
  if (accept_callback_) {
    std::move(accept_callback_).Run();
  }
  return true;
}

bool DefaultBrowserPromoNonModalInfoBarDelegate::ShouldExpire(
    const NavigationDetails& details) const {
  // The promo isn't related to the page content, so it stays until it is
  // dismissed.
  return false;
}
