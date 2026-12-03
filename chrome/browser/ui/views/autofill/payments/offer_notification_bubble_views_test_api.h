// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AUTOFILL_PAYMENTS_OFFER_NOTIFICATION_BUBBLE_VIEWS_TEST_API_H_
#define CHROME_BROWSER_UI_VIEWS_AUTOFILL_PAYMENTS_OFFER_NOTIFICATION_BUBBLE_VIEWS_TEST_API_H_

#include "base/memory/raw_ref.h"
#include "chrome/browser/ui/views/autofill/payments/offer_notification_bubble_views.h"

namespace views {
class StyledLabel;
}  // namespace views

namespace autofill {

class OfferNotificationBubbleViewsTestApi {
 public:
  explicit OfferNotificationBubbleViewsTestApi(
      OfferNotificationBubbleViews* view)
      : view_(*view) {}

  views::StyledLabel* wallet_direct_offer_label() && {
    return view_->wallet_direct_offer_label_;
  }

  void OnOfferDetailsLinkClicked() && { view_->OnOfferDetailsLinkClicked(); }

  void OnManageOffersLinkClicked() && { view_->OnManageOffersLinkClicked(); }

 private:
  const raw_ref<OfferNotificationBubbleViews> view_;
};

inline OfferNotificationBubbleViewsTestApi test_api(
    OfferNotificationBubbleViews& view) {
  return OfferNotificationBubbleViewsTestApi(&view);
}

}  // namespace autofill

#endif  // CHROME_BROWSER_UI_VIEWS_AUTOFILL_PAYMENTS_OFFER_NOTIFICATION_BUBBLE_VIEWS_TEST_API_H_
