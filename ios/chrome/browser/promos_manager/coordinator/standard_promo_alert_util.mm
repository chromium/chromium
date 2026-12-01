// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/promos_manager/coordinator/standard_promo_alert_util.h"

#import "base/check.h"
#import "ios/chrome/browser/promos_manager/coordinator/standard_promo_alert_provider.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util_mac.h"

UIAlertController* CreateStandardPromoAlert(
    id<StandardPromoAlertProvider> provider,
    PromoAlertActionBlock default_action_block,
    PromoAlertActionBlock cancel_action_block) {
  CHECK(provider);
  UIAlertController* alert =
      [UIAlertController alertControllerWithTitle:provider.title
                                          message:provider.message
                                   preferredStyle:UIAlertControllerStyleAlert];

  NSString* default_action_title =
      [provider respondsToSelector:@selector(defaultActionButtonText)]
          ? provider.defaultActionButtonText
          : l10n_util::GetNSString(
                IDS_IOS_PROMOS_MANAGER_ALERT_PROMO_DEFAULT_PRIMARY_BUTTON_TEXT);
  NSString* cancel_action_title =
      [provider respondsToSelector:@selector(cancelActionButtonText)]
          ? provider.cancelActionButtonText
          : l10n_util::GetNSString(
                IDS_IOS_PROMOS_MANAGER_ALERT_PROMO_DEFAULT_CANCEL_BUTTON_TEXT);

  UIAlertAction* default_action =
      [UIAlertAction actionWithTitle:default_action_title
                               style:UIAlertActionStyleDefault
                             handler:default_action_block];
  UIAlertAction* cancel_action =
      [UIAlertAction actionWithTitle:cancel_action_title
                               style:UIAlertActionStyleCancel
                             handler:cancel_action_block];
  [alert addAction:default_action];
  [alert addAction:cancel_action];
  alert.preferredAction = default_action;

  return alert;
}
