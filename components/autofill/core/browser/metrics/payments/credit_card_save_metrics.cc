// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/metrics/payments/credit_card_save_metrics.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "components/autofill/core/browser/metrics/autofill_metrics.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "url/gurl.h"

namespace autofill::autofill_metrics {

namespace {

using SaveCardOfferUserDecision =
    payments::PaymentsAutofillClient::SaveCardOfferUserDecision;

// Returns the accepted bucket of `submission_source`, which is the first of its
// three buckets, or `std::nullopt` if no card save prompt can result from
// `submission_source`.
std::optional<SaveCardPromptResultPerSubmissionSource>
GetAcceptedBucketForSubmissionSource(
    mojom::SubmissionSource submission_source) {
  switch (submission_source) {
    case mojom::SubmissionSource::NONE:
    case mojom::SubmissionSource::DOM_MUTATION_AFTER_AUTOFILL:
      // `NONE` means that the prompt was not triggered by a submitted form.
      // `BrowserAutofillManager` ignores `DOM_MUTATION_AFTER_AUTOFILL`
      // submissions, so Autofill never imports a card from them.
      return std::nullopt;
    case mojom::SubmissionSource::SAME_DOCUMENT_NAVIGATION:
      return SaveCardPromptResultPerSubmissionSource::
          kSameDocumentNavigationAccepted;
    case mojom::SubmissionSource::XHR_SUCCEEDED:
      return SaveCardPromptResultPerSubmissionSource::kXhrSucceededAccepted;
    case mojom::SubmissionSource::FRAME_DETACHED:
      return SaveCardPromptResultPerSubmissionSource::kFrameDetachedAccepted;
    case mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED:
      return SaveCardPromptResultPerSubmissionSource::
          kProbablyFormSubmittedAccepted;
    case mojom::SubmissionSource::FORM_SUBMISSION:
      return SaveCardPromptResultPerSubmissionSource::kFormSubmissionAccepted;
  }
  NOTREACHED();
}

// Returns the offset of the bucket of `user_decision` from the accepted bucket
// of the same submission source.
int GetBucketOffsetForUserDecision(SaveCardOfferUserDecision user_decision) {
  switch (user_decision) {
    case SaveCardOfferUserDecision::kAccepted:
      return 0;
    case SaveCardOfferUserDecision::kDeclined:
      return 1;
    case SaveCardOfferUserDecision::kIgnored:
      return 2;
  }
  NOTREACHED();
}

}  // namespace

void LogCardUploadDecisionMetrics(int upload_decision_metrics) {
  DCHECK(upload_decision_metrics);
  DCHECK_LT(upload_decision_metrics, 1 << kNumCardUploadDecisionMetrics);

  for (int metric = 0; metric < kNumCardUploadDecisionMetrics; ++metric)
    if (upload_decision_metrics & (1 << metric))
      UMA_HISTOGRAM_ENUMERATION("Autofill.CardUploadDecisionMetric", metric,
                                kNumCardUploadDecisionMetrics);
}

void LogCardUploadDecisionsUkm(ukm::UkmRecorder* ukm_recorder,
                               ukm::SourceId source_id,
                               const GURL& url,
                               int upload_decision_metrics) {
  DCHECK(upload_decision_metrics);
  DCHECK_LT(upload_decision_metrics, 1 << kNumCardUploadDecisionMetrics);
  if (!url.is_valid())
    return;
  ukm::builders::Autofill_CardUploadDecision(source_id)
      .SetUploadDecision(upload_decision_metrics)
      .Record(ukm_recorder);
}

void LogCardUploadEnabledMetric(
    CardUploadEnabled metric_value,
    AutofillMetrics::PaymentsSigninState sync_state) {
  const std::string parent_metric = std::string("Autofill.CardUploadEnabled2");
  base::UmaHistogramEnumeration(parent_metric, metric_value);

  const std::string child_metric =
      parent_metric + AutofillMetrics::GetMetricsSyncStateSuffix(sync_state);
  base::UmaHistogramEnumeration(child_metric, metric_value);
}

void LogCreditCardSaveNotOfferedDueToStrikeDatabaseMetric(
    AutofillMetrics::SaveTypeMetric metric) {
  // Unfortunate outdated naming: As of April 2026, this histogram implies card
  // save was not offered due to the strike database decision, not *necessarily*
  // because of max strikes.
  UMA_HISTOGRAM_ENUMERATION(
      "Autofill.StrikeDatabase.CreditCardSaveNotOfferedDueToMaxStrikes",
      metric);
}

void LogCreditCardUploadLegalMessageLinkClicked() {
  base::RecordAction(base::UserMetricsAction(
      "Autofill_CreditCardUpload_LegalMessageLinkClicked"));
}

void LogSaveCardCardholderNameWasEdited(bool edited) {
  UMA_HISTOGRAM_BOOLEAN("Autofill.SaveCardCardholderNameWasEdited", edited);
}

void LogSaveCreditCardPromptOfferMetric(SaveCardPromptOffer metric,
                                        bool is_upload_save) {
  std::string_view destination = is_upload_save ? ".Server" : ".Local";
  base::UmaHistogramEnumeration(
      base::StrCat({"Autofill.SaveCreditCardPromptOffer", destination}),
      metric);
}

void LogSaveCardPromptOfferMetric(
    SaveCardPromptOffer metric,
    bool is_uploading,
    bool is_reshow,
    payments::PaymentsAutofillClient::SaveCreditCardOptions options,
    AutofillMetrics::PaymentsSigninState sync_state) {
  DCHECK_LE(metric, SaveCardPromptOffer::kMaxValue);
  std::string base_histogram_name = "Autofill.SaveCreditCardPromptOffer";
  std::string destination = is_uploading ? ".Upload" : ".Local";
  std::string show = is_reshow ? ".Reshows" : ".FirstShow";
  std::string metric_with_destination_and_show =
      base::StrCat({base_histogram_name, destination, show});

  base::UmaHistogramEnumeration(metric_with_destination_and_show, metric);

  base::UmaHistogramEnumeration(
      metric_with_destination_and_show +
          AutofillMetrics::GetMetricsSyncStateSuffix(sync_state),
      metric);

  if (options.should_request_name_from_user) {
    base::UmaHistogramEnumeration(
        metric_with_destination_and_show + ".RequestingCardholderName", metric);
  }
  if (options.should_request_expiration_date_from_user) {
    base::UmaHistogramEnumeration(
        metric_with_destination_and_show + ".RequestingExpirationDate", metric);
  }
  if (options.has_multiple_legal_lines) {
    base::UmaHistogramEnumeration(
        metric_with_destination_and_show + ".WithMultipleLegalLines", metric);
  }
  if (options.has_same_last_four_as_server_card_but_different_expiration_date) {
    base::UmaHistogramEnumeration(metric_with_destination_and_show +
                                      ".WithSameLastFourButDifferentExpiration",
                                  metric);
  }
  if (options.card_save_type ==
      payments::PaymentsAutofillClient::CardSaveType::kCardSaveWithCvc) {
    base::UmaHistogramEnumeration(
        metric_with_destination_and_show + ".SavingWithCvc", metric);
  }
}

void LogSaveCreditCardPromptResultMetric(SaveCardPromptResult metric,
                                         bool is_upload_save) {
  std::string_view destination = is_upload_save ? ".Server" : ".Local";
  base::UmaHistogramEnumeration(
      base::StrCat({"Autofill.SaveCreditCardPromptResult", destination}),
      metric);
}

void LogSaveCreditCardPromptResultPerSubmissionSourceMetric(
    SaveCardOfferUserDecision user_decision,
    mojom::SubmissionSource submission_source,
    bool is_upload_save) {
  std::optional<SaveCardPromptResultPerSubmissionSource> accepted_bucket =
      GetAcceptedBucketForSubmissionSource(submission_source);
  if (!accepted_bucket) {
    return;
  }
  std::string_view destination = is_upload_save ? ".Server" : ".Local";
  base::UmaHistogramEnumeration(
      base::StrCat({"Autofill.SaveCreditCardPromptResultPerSubmissionSource",
                    destination}),
      static_cast<SaveCardPromptResultPerSubmissionSource>(
          std::to_underlying(*accepted_bucket) +
          GetBucketOffsetForUserDecision(user_decision)));
}

void LogSaveCardPromptResultMetric(
    LegacySaveCardPromptResult metric,
    bool is_uploading,
    bool is_reshow,
    payments::PaymentsAutofillClient::SaveCreditCardOptions options,
    AutofillMetrics::PaymentsSigninState sync_state,
    bool has_saved_cards) {
  DCHECK_LE(metric, LegacySaveCardPromptResult::kMaxValue);
  std::string base_histogram_name = "Autofill.SaveCreditCardPromptResult";
  std::string destination = is_uploading ? ".Upload" : ".Local";
  std::string show = is_reshow ? ".Reshows" : ".FirstShow";
  std::string metric_with_destination_and_show =
      base::StrCat({base_histogram_name, destination, show});

  base::UmaHistogramEnumeration(metric_with_destination_and_show, metric);

  base::UmaHistogramEnumeration(
      metric_with_destination_and_show +
          AutofillMetrics::GetMetricsSyncStateSuffix(sync_state),
      metric);

  if (options.should_request_name_from_user) {
    base::UmaHistogramEnumeration(
        metric_with_destination_and_show + ".RequestingCardholderName", metric);
  }
  if (options.should_request_expiration_date_from_user) {
    base::UmaHistogramEnumeration(
        metric_with_destination_and_show + ".RequestingExpirationDate", metric);
  }
  if (options.has_multiple_legal_lines) {
    base::UmaHistogramEnumeration(
        metric_with_destination_and_show + ".WithMultipleLegalLines", metric);
  }
  if (options.has_same_last_four_as_server_card_but_different_expiration_date) {
    base::UmaHistogramEnumeration(metric_with_destination_and_show +
                                      ".WithSameLastFourButDifferentExpiration",
                                  metric);
  }
  if (options.card_save_type ==
      payments::PaymentsAutofillClient::CardSaveType::kCardSaveWithCvc) {
    base::UmaHistogramEnumeration(
        metric_with_destination_and_show + ".SavingWithCvc", metric);
  }
  if (!is_reshow) {
    base::UmaHistogramEnumeration(
        base::StrCat(
            {base_histogram_name, destination,
             has_saved_cards ? ".UserHasSavedCards" : ".UserHasNoCards"}),
        metric);
    base::UmaHistogramEnumeration(
        base::StrCat({base_histogram_name, destination, ".Aggregate"}), metric);
  }
}

void LogSaveCvcPromptOfferMetric(SaveCardPromptOffer metric,
                                 bool is_uploading,
                                 bool is_reshow) {
  DCHECK_LE(metric, SaveCardPromptOffer::kMaxValue);
  std::string_view base_histogram_name = "Autofill.SaveCvcPromptOffer";
  std::string_view destination = is_uploading ? ".Upload" : ".Local";
  std::string_view show = is_reshow ? ".Reshows" : ".FirstShow";

  base::UmaHistogramEnumeration(
      base::StrCat({base_histogram_name, destination, show}), metric);
}

void LogSaveCvcPromptResultMetric(LegacySaveCardPromptResult metric,
                                  bool is_uploading,
                                  bool is_reshow) {
  DCHECK_LE(metric, LegacySaveCardPromptResult::kMaxValue);
  std::string_view base_histogram_name = "Autofill.SaveCvcPromptResult";
  std::string_view destination = is_uploading ? ".Upload" : ".Local";
  std::string_view show = is_reshow ? ".Reshows" : ".FirstShow";

  base::UmaHistogramEnumeration(
      base::StrCat({base_histogram_name, destination, show}), metric);
}

void LogCvcInfoBarMetric(AutofillMetrics::InfoBarMetric metric,
                         bool is_uploading) {
  CHECK_LT(metric, AutofillMetrics::InfoBarMetric::NUM_INFO_BAR_METRICS);
  base::UmaHistogramEnumeration(
      base::StrCat(
          {"Autofill.CvcInfoBar", is_uploading ? ".Upload" : ".Local"}),
      metric, AutofillMetrics::InfoBarMetric::NUM_INFO_BAR_METRICS);
}

void LogSaveCardRequestExpirationDateReasonMetric(
    SaveCardRequestExpirationDateReason reason) {
  DCHECK_LE(reason, SaveCardRequestExpirationDateReason::kMaxValue);
  UMA_HISTOGRAM_ENUMERATION("Autofill.SaveCardRequestExpirationDateReason",
                            reason);
}

void LogCreditCardUploadRanLocalSaveFallbackMetric(bool new_local_card_added) {
  base::UmaHistogramBoolean("Autofill.CreditCardUpload.RanLocalSaveFallback",
                            new_local_card_added);
}

void LogCreditCardUploadLoadingViewShownMetric(bool is_shown) {
  base::UmaHistogramBoolean("Autofill.CreditCardUpload.LoadingShown", is_shown);
}

void LogCreditCardUploadConfirmationViewShownMetric(bool is_shown,
                                                    bool is_card_uploaded) {
  std::string_view base_histogram_name =
      "Autofill.CreditCardUpload.ConfirmationShown.";
  std::string_view is_card_uploaded_name =
      is_card_uploaded ? "CardUploaded" : "CardNotUploaded";

  base::UmaHistogramBoolean(
      base::StrCat({base_histogram_name, is_card_uploaded_name}), is_shown);
}

void LogCreditCardUploadLoadingViewResultMetric(
    LegacySaveCardPromptResult metric) {
  CHECK_LE(metric, LegacySaveCardPromptResult::kMaxValue);

  base::UmaHistogramEnumeration("Autofill.CreditCardUpload.LoadingResult",
                                metric);
}

void LogCreditCardUploadConfirmationViewResultMetric(
    LegacySaveCardPromptResult metric,
    bool is_card_uploaded) {
  CHECK_LE(metric, LegacySaveCardPromptResult::kMaxValue);

  std::string_view base_histogram_name =
      "Autofill.CreditCardUpload.ConfirmationResult.";
  std::string_view is_card_uploaded_name =
      is_card_uploaded ? "CardUploaded" : "CardNotUploaded";

  base::UmaHistogramEnumeration(
      base::StrCat({base_histogram_name, is_card_uploaded_name}), metric);
}

void LogGetCardUploadDetailsRequestLatencyMetric(base::TimeDelta duration,
                                                 bool is_successful) {
  std::string_view base_histogram_name =
      "Autofill.PaymentsNetworkInterface.RequestLatency."
      "GetCardUploadDetails";
  std::string_view is_successful_name = is_successful ? ".Success" : ".Failure";

  // Record the metric twice to get the duration for all call types and bucketed
  // based on success.
  base::UmaHistogramLongTimes(base::StrCat({base_histogram_name}), duration);
  base::UmaHistogramLongTimes(
      base::StrCat({base_histogram_name, is_successful_name}), duration);
}

// Clank-specific metrics.
void LogSaveCreditCardPromptResult(
    SaveCreditCardPromptResult event,
    bool is_upload,
    payments::PaymentsAutofillClient::SaveCreditCardOptions options) {
  if (!is_upload) {
    base::UmaHistogramEnumeration("Autofill.CreditCardSaveFlowResult.Local",
                                  event);
    return;
  }
  base::UmaHistogramEnumeration("Autofill.CreditCardSaveFlowResult.Server",
                                event);
  if (options.should_request_expiration_date_from_user) {
    base::UmaHistogramEnumeration(
        "Autofill.CreditCardSaveFlowResult.Server.RequestingExpirationDate",
        event);
  }
  if (options.should_request_name_from_user) {
    base::UmaHistogramEnumeration(
        "Autofill.CreditCardSaveFlowResult.Server.RequestingCardholderName",
        event);
  }
}

}  // namespace autofill::autofill_metrics
