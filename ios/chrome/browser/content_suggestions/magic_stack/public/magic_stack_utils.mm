// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/content_suggestions/magic_stack/public/magic_stack_utils.h"

#import <algorithm>
#import <cmath>

#import "base/i18n/language_tag.h"
#import "components/application_locale_storage/application_locale_storage.h"
#import "components/commerce/core/shopping_service.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/content_suggestions/magic_stack/public/magic_stack_constants.h"
#import "ios/chrome/browser/content_suggestions/price_tracking_promo/model/price_tracking_promo_prefs.h"
#import "ios/chrome/browser/ntp/ui_bundled/discover_feed_constants.h"
#import "ios/chrome/browser/push_notification/model/push_notification_client_id.h"
#import "ios/chrome/browser/push_notification/model/push_notification_settings_util.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"

bool ShouldMagicStackHaveWideLayout(UITraitCollection* traitCollection,
                                    CGFloat viewWidth) {
  return traitCollection.horizontalSizeClass ==
             UIUserInterfaceSizeClassRegular ||
         traitCollection.verticalSizeClass == UIUserInterfaceSizeClassCompact ||
         (viewWidth > 0 && viewWidth >= kDiscoverFeedContentMaxWidth);
}

CGFloat MagicStackModuleNarrowerWidthToAllowPeeking(
    UITraitCollection* traitCollection,
    CGFloat viewWidth) {
  BOOL isLargerWidthLayout =
      ShouldMagicStackHaveWideLayout(traitCollection, viewWidth);
  // For the narrow width layout, make the module just slightly narrower than
  // the inter-module spacing so the UICollectionView renders the adjacent
  // module(s).
  return isLargerWidthLayout ? kMagicStackPeekInsetLandscape
                             : kMagicStackPeekInset;
}

bool IsPriceTrackingPromoCardEnabled(commerce::ShoppingService* service,
                                     AuthenticationService* auth_service,
                                     PrefService* pref_service) {
  id<SystemIdentity> identity = auth_service->GetPrimaryIdentity();
  return GetApplicationContext()->GetApplicationLocaleStorage()->GetTag() ==
             base::i18n::GetKnownLanguageTag("en-US") &&
         !push_notification_settings::
             GetMobileNotificationPermissionStatusForClient(
                 PushNotificationClientId::kCommerce, identity.gaiaId) &&
         !pref_service->GetBoolean(kPriceTrackingPromoDisabled) &&
         service->IsShoppingListEligible();
}

bool isContentOversized(id<UITraitEnvironment> trait_environment) {
  // The preferred content size of the user's device.
  NSString* preferred_content_size =
      trait_environment.traitCollection.preferredContentSizeCategory;
  NSComparisonResult result = UIContentSizeCategoryCompareToCategory(
      preferred_content_size, UIContentSizeCategoryAccessibilityMedium);
  return result != NSOrderedAscending;
}

CGFloat GetMagicStackHeight(id<UITraitEnvironment> trait_environment) {
  // The preferred content size of the user's device.
  NSString* preferred_content_size =
      trait_environment.traitCollection.preferredContentSizeCategory;
  if (isContentOversized(trait_environment)) {
    // The maximum Magic Stack height in px.
    return 190;
  } else if (preferred_content_size ==
             UIContentSizeCategoryExtraExtraExtraLarge) {
    return 180;
  } else if (preferred_content_size == UIContentSizeCategoryExtraExtraLarge) {
    return 170;
  } else if (preferred_content_size == UIContentSizeCategoryExtraLarge) {
    return 160;
  } else {
    // The minimum Magic Stack height in px.
    return 150;
  }
}

NSUInteger MagicStackTargetPage(CGFloat currentOffset,
                                CGFloat velocity,
                                CGFloat pageWidth,
                                NSUInteger totalPageCount) {
  if (totalPageCount <= 1 || pageWidth <= 0) {
    return 0;
  }

  NSInteger closestPage =
      static_cast<NSInteger>(std::round(currentOffset / pageWidth));

  if (velocity <= -kMagicStackMinimumPaginationScrollVelocity) {
    closestPage--;
  } else if (velocity >= kMagicStackMinimumPaginationScrollVelocity) {
    closestPage++;
  }

  closestPage = std::clamp<NSInteger>(
      closestPage, 0, static_cast<NSInteger>(totalPageCount - 1));
  return static_cast<NSUInteger>(closestPage);
}
