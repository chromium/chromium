// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/views/autofill/payments/offer_notification_bubble_views_test_base.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager_test_api.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill {

class OfferNotificationBubbleViewsBrowserTest
    : public OfferNotificationBubbleViewsTestBase {
 public:
  OfferNotificationBubbleViewsBrowserTest() = default;
  ~OfferNotificationBubbleViewsBrowserTest() override = default;
  OfferNotificationBubbleViewsBrowserTest(
      const OfferNotificationBubbleViewsBrowserTest&) = delete;
  OfferNotificationBubbleViewsBrowserTest& operator=(
      const OfferNotificationBubbleViewsBrowserTest&) = delete;
};

// Tests that the offer notification bubble will not be shown if the offer data
// is invalid (does not have a valid offer details url).
IN_PROC_BROWSER_TEST_F(OfferNotificationBubbleViewsBrowserTest,
                       InvalidOfferData) {
  auto offer_data = CreateWalletDirectOfferDataWithDomains(
      {GetUrl("www.example.com", "/"), GetUrl("www.test.com", "/")});
  offer_data->SetOfferDetailsUrl(GURL());
  test_api(personal_data()->payments_data_manager())
      .AddOfferData(std::move(offer_data));
  personal_data()->NotifyPersonalDataObserver();

  // Neither icon nor bubble should be visible.
  NavigateToAndWaitForForm(GetUrl("www.example.com", "/first"));
  EXPECT_FALSE(IsIconVisible());
  EXPECT_FALSE(GetOfferNotificationBubbleViews());
}

class OfferNotificationBubbleViewsBubbleDisabledBrowserTest
    : public OfferNotificationBubbleViewsTestBase {
 public:
  OfferNotificationBubbleViewsBubbleDisabledBrowserTest() {
    feature_list_.InitAndDisableFeature(
        features::kAutofillEnableWalletDirectOffersNotificationBubble);
  }
  ~OfferNotificationBubbleViewsBubbleDisabledBrowserTest() override = default;
  OfferNotificationBubbleViewsBubbleDisabledBrowserTest(
      const OfferNotificationBubbleViewsBubbleDisabledBrowserTest&) = delete;
  OfferNotificationBubbleViewsBubbleDisabledBrowserTest& operator=(
      const OfferNotificationBubbleViewsBubbleDisabledBrowserTest&) = delete;

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Tests that the offer notification bubble will not be shown if the wallet
// direct offers notification bubble feature is disabled.
IN_PROC_BROWSER_TEST_F(OfferNotificationBubbleViewsBubbleDisabledBrowserTest,
                       NotificationBubbleDisabled) {
  auto offer_data = CreateWalletDirectOfferDataWithDomains(
      {GetUrl("www.example.com", "/"), GetUrl("www.test.com", "/")});
  test_api(personal_data()->payments_data_manager())
      .AddOfferData(std::move(offer_data));
  personal_data()->NotifyPersonalDataObserver();

  // Neither icon nor bubble should be visible.
  NavigateToAndWaitForForm(GetUrl("www.example.com", "/first"));
  EXPECT_FALSE(IsIconVisible());
  EXPECT_FALSE(GetOfferNotificationBubbleViews());
}

}  // namespace autofill
