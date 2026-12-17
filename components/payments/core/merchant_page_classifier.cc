// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/payments/core/merchant_page_classifier.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/check_deref.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/strings/utf_string_conversions.h"
#include "base/supports_user_data.h"
#include "components/payments/core/features.h"
#include "third_party/re2/src/re2/re2.h"
#include "url/gurl.h"

namespace payments {

namespace {

constexpr char kMerchantPageClassifierUserDataKey[] =
    "payments_merchant_page_classifier";

class MerchantPageClassifierData : public base::SupportsUserData::Data {
 public:
  MerchantPageClassifierData() = default;
  MerchantPageClassifierData(const MerchantPageClassifierData&) = delete;
  MerchantPageClassifierData& operator=(const MerchantPageClassifierData&) =
      delete;
  ~MerchantPageClassifierData() override = default;

  const MerchantPageClassifier& classifier() const { return classifier_; }

 private:
  MerchantPageClassifier classifier_;
};

std::unique_ptr<re2::RE2> CompileParamRegex(
    const base::FeatureParam<std::string>& param) {
  const std::string pattern = param.Get();
  if (pattern.empty()) {
    return nullptr;
  }
  re2::RE2::Options options;
  options.set_case_sensitive(false);
  options.set_log_errors(false);
  options.set_never_capture(true);
  auto regex = std::make_unique<re2::RE2>(pattern, options);
  return regex->ok() ? std::move(regex) : nullptr;
}

bool Matches(const re2::RE2* regex, std::string_view text) {
  return regex && !text.empty() && re2::RE2::PartialMatch(text, *regex);
}

WebPaymentsClassifierResult ToWebPaymentsClassifierResult(bool url_matched,
                                                          bool title_matched) {
  if (url_matched && title_matched) {
    return WebPaymentsClassifierResult::kBothUrlAndTitle;
  }
  if (url_matched) {
    return WebPaymentsClassifierResult::kUrlOnly;
  }
  if (title_matched) {
    return WebPaymentsClassifierResult::kTitleOnly;
  }
  return WebPaymentsClassifierResult::kNoMatch;
}

bool IsEligibleNavigation(const MerchantNavigationInfo& info) {
  // Skip non-classifiable navigations: non-HTTP(S) URLs, history/reloads,
  // error pages, HTTP 4xx/5xx responses, and opaque origins.
  const bool is_http_error =
      info.http_status_code >= 400 && info.http_status_code <= 599;
  return info.is_http_or_https && !info.is_history && !info.is_reload &&
         !info.is_error_page && !is_http_error && !info.is_origin_opaque;
}

// Returns a classifier cached on `user_data`, creating one on first access so
// tabs sharing the same profile reuse the compiled regexes. Only called after
// `features::kCheckoutTelemetry` is confirmed enabled, because constructing a
// classifier reads feature params and activates the Finch trial.
const MerchantPageClassifier& GetOrCreateClassifier(
    base::SupportsUserData& user_data) {
  auto* data = static_cast<MerchantPageClassifierData*>(
      user_data.GetUserData(kMerchantPageClassifierUserDataKey));
  if (!data) {
    auto new_data = std::make_unique<MerchantPageClassifierData>();
    data = new_data.get();
    user_data.SetUserData(kMerchantPageClassifierUserDataKey,
                          std::move(new_data));
  }
  return data->classifier();
}

}  // namespace

MerchantPageClassifier::MerchantPageClassifier()
    : order_confirmation_url_regex_(CompileParamRegex(
          features::kCheckoutTelemetryOrderConfirmationUrlRegex)),
      order_confirmation_title_regex_(CompileParamRegex(
          features::kCheckoutTelemetryOrderConfirmationTitleRegex)),
      checkout_url_regex_(
          CompileParamRegex(features::kCheckoutTelemetryCheckoutUrlRegex)),
      checkout_title_regex_(
          CompileParamRegex(features::kCheckoutTelemetryCheckoutTitleRegex)) {}

MerchantPageClassifier::~MerchantPageClassifier() = default;

MerchantClassificationResult MerchantPageClassifier::Classify(
    const GURL& url,
    std::u16string_view page_title) const {
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
    return {};
  }

  const std::string title = base::UTF16ToUTF8(page_title);

  const WebPaymentsClassifierResult order_confirmation_source =
      ToWebPaymentsClassifierResult(
          Matches(order_confirmation_url_regex_.get(), url.spec()),
          Matches(order_confirmation_title_regex_.get(), title));
  if (order_confirmation_source != WebPaymentsClassifierResult::kNoMatch) {
    return {
        .page_type = MerchantPageType::kOrderConfirmationPage,
        .match_source = order_confirmation_source,
    };
  }

  const WebPaymentsClassifierResult checkout_source =
      ToWebPaymentsClassifierResult(
          Matches(checkout_url_regex_.get(), url.spec()),
          Matches(checkout_title_regex_.get(), title));
  if (checkout_source != WebPaymentsClassifierResult::kNoMatch) {
    return {
        .page_type = MerchantPageType::kCheckoutPage,
        .match_source = checkout_source,
    };
  }

  return {};
}

MerchantPageNavigationTracker::MerchantPageNavigationTracker(
    base::SupportsUserData* user_data)
    : user_data_(CHECK_DEREF(user_data)) {}
MerchantPageNavigationTracker::~MerchantPageNavigationTracker() = default;

void MerchantPageNavigationTracker::OnNavigationCommitted(
    const MerchantNavigationInfo& info) {
  const bool eligible =
      IsEligibleNavigation(info) &&
      base::FeatureList::IsEnabled(features::kCheckoutTelemetry);
  // TODO(crbug.com/586561783): Gate classification on the merchant allowlist.
  // Keep this after `IsEnabled(kCheckoutTelemetry)` so the Control group does
  // not load the allowlist into memory.
  state_ = {.eligible = eligible};
}

void MerchantPageNavigationTracker::OnTitleUpdated(
    const GURL& url,
    std::u16string_view page_title) {
  if (!state_.eligible ||
      (state_.classified_checkout && state_.classified_order_confirmation)) {
    return;
  }

  const MerchantClassificationResult result =
      GetOrCreateClassifier(*user_data_).Classify(url, page_title);
  // TODO(crbug.com/574458447): Read `classified_checkout` and
  // `classified_order_confirmation` here to record each UMA histogram at most
  // once per navigation (for now they are only read by `*_for_testing()`).
  if (result.page_type == MerchantPageType::kCheckoutPage) {
    state_.classified_checkout = true;
  } else if (result.page_type == MerchantPageType::kOrderConfirmationPage) {
    state_.classified_order_confirmation = true;
  }
}

}  // namespace payments
