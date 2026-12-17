// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAYMENTS_CORE_MERCHANT_PAGE_CLASSIFIER_H_
#define COMPONENTS_PAYMENTS_CORE_MERCHANT_PAGE_CLASSIFIER_H_

// Merchant page classification and per-navigation tracking for checkout
// telemetry. `MerchantPageClassifier` is stateless URL and title regex
// matching, shared per profile.
// `MerchantPageNavigationTracker` holds the stateful, policy-related pieces for
// a tab (navigation eligibility and per-navigation classification state).

#include <memory>
#include <string_view>

#include "base/memory/raw_ref.h"

class GURL;

namespace base {
class SupportsUserData;
}  // namespace base

namespace re2 {
class RE2;
}  // namespace re2

namespace payments {

// Page types detected by MerchantPageClassifier.
enum class MerchantPageType {
  kNone = 0,
  kCheckoutPage = 1,
  kOrderConfirmationPage = 2,
};

// Which inputs matched in MerchantPageClassifier, recorded to UMA and UKM.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class WebPaymentsClassifierResult {
  kNoMatch = 0,
  kUrlOnly = 1,
  kTitleOnly = 2,
  kBothUrlAndTitle = 3,
  kMaxValue = kBothUrlAndTitle,
};

// Result returned by MerchantPageClassifier::Classify().
struct MerchantClassificationResult {
  friend bool operator==(const MerchantClassificationResult&,
                         const MerchantClassificationResult&) = default;

  MerchantPageType page_type = MerchantPageType::kNone;
  WebPaymentsClassifierResult match_source =
      WebPaymentsClassifierResult::kNoMatch;
};

// Classifies a merchant webpage as a checkout page, an order confirmation
// page, or neither based on its URL and page title.
class MerchantPageClassifier {
 public:
  MerchantPageClassifier();
  MerchantPageClassifier(const MerchantPageClassifier&) = delete;
  MerchantPageClassifier& operator=(const MerchantPageClassifier&) = delete;
  ~MerchantPageClassifier();

  // Only HTTP and HTTPS pages are classified. The full URL (including query
  // and fragment) and the page title are matched case-insensitively. Order
  // confirmation rules run before checkout rules so URLs like
  // `/checkout/thank-you` return `kOrderConfirmationPage`.
  MerchantClassificationResult Classify(const GURL& url,
                                        std::u16string_view page_title) const;

 private:
  std::unique_ptr<re2::RE2> order_confirmation_url_regex_;
  std::unique_ptr<re2::RE2> order_confirmation_title_regex_;
  std::unique_ptr<re2::RE2> checkout_url_regex_;
  std::unique_ptr<re2::RE2> checkout_title_regex_;
};

// Facts copied from a committed primary main-frame navigation so the tracker
// can decide eligibility without depending on `content/`.
struct MerchantNavigationInfo {
  bool is_http_or_https = false;
  bool is_history = false;
  bool is_reload = false;
  bool is_error_page = false;
  int http_status_code = 0;
  bool is_origin_opaque = false;
};

// Tracks checkout and order confirmation classification for the current
// navigation of a tab.
class MerchantPageNavigationTracker {
 public:
  // `user_data` must be non-null and outlive this tracker. This tracker must
  // only be used on `user_data`'s sequence.
  explicit MerchantPageNavigationTracker(base::SupportsUserData* user_data);
  MerchantPageNavigationTracker(const MerchantPageNavigationTracker&) = delete;
  MerchantPageNavigationTracker& operator=(
      const MerchantPageNavigationTracker&) = delete;
  ~MerchantPageNavigationTracker();

  // Resets tracking for a newly committed navigation. Starts tracking only when
  // `info` is eligible and `features::kCheckoutTelemetry` is enabled.
  void OnNavigationCommitted(const MerchantNavigationInfo& info);

  // Classifies `url` and `page_title` for the active navigation when eligible.
  void OnTitleUpdated(const GURL& url, std::u16string_view page_title);

  // TODO(crbug.com/574458447): Remove these getters once checkout telemetry
  // UMA histograms are recorded.
  bool classified_checkout_for_testing() const {
    return state_.classified_checkout;
  }
  bool classified_order_confirmation_for_testing() const {
    return state_.classified_order_confirmation;
  }

 private:
  struct State {
    bool eligible = false;
    bool classified_checkout = false;
    bool classified_order_confirmation = false;
  };

  const raw_ref<base::SupportsUserData> user_data_;
  State state_;
};

}  // namespace payments

#endif  // COMPONENTS_PAYMENTS_CORE_MERCHANT_PAGE_CLASSIFIER_H_
