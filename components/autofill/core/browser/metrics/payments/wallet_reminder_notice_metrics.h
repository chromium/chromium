// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_METRICS_PAYMENTS_WALLET_REMINDER_NOTICE_METRICS_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_METRICS_PAYMENTS_WALLET_REMINDER_NOTICE_METRICS_H_

#include "components/autofill/core/browser/payments/payments_request_details.h"

namespace autofill::autofill_metrics {

// The user's interaction on the Wallet Reminder Notice bottom sheet or dialog.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.components.autofill.payments
// LINT.IfChange(WalletReminderNoticeInteraction)
enum class WalletReminderNoticeInteraction {
  // User clicked the primary "Got it" button.
  kAcknowledgedCta = 0,
  // User clicked a link in the legal disclaimer and navigated away.
  kClickedLink = 1,
  // User dismissed the notice by clicking outside or swiping down.
  kDismissed = 2,
  kMaxValue = kDismissed,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/autofill/enums.xml:AutofillWalletReminderNoticeInteraction)

// The outcome of attempting to show the Wallet Reminder Notice.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(WalletReminderNoticeShowResult)
enum class WalletReminderNoticeShowResult {
  // Notice was successfully displayed to the user.
  kShown = 0,
  // Not shown because the user already acknowledged the notice according to the
  // server.
  kNotShownAlreadyAcknowledgedAccordingToServer = 1,
  // Not shown because the user already acknowledged the notice according to the
  // pref, meaning a server call was not made.
  kNotShownAlreadyAcknowledgedAccordingToPref = 2,
  // Not shown because the user is ineligible according to the server (or a
  // network/server error).
  kNotShownNetworkOrServerError = 3,
  // Not shown due to Mandatory Reauth.
  kNotShownDueToMandatoryReauth = 4,
  // Not shown due to VCN Enrollment.
  kNotShownDueToVcnEnrollment = 5,
  // Not shown due to card or CVC save.
  kNotShownDueToCardOrCvcSave = 6,
  // Not shown due to the cardholder name update.
  kNotShownDueToCardholderNameUpdate = 7,
  // Not shown due to Autofill AI save/update/migration prompt.
  kNotShownDueToAutofillAi = 8,
  // Not shown due to IBAN save.
  kNotShownDueToIbanSave = 9,
  // Not shown due to address save/update/migration prompt.
  kNotShownDueToAddressSave = 10,
  kMaxValue = kNotShownDueToAddressSave,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/autofill/enums.xml:AutofillWalletReminderNoticeShowResult)

// Logs the user interaction with the Wallet Reminder Notice.
void LogWalletReminderNoticeInteraction(
    WalletReminderNoticeInteraction interaction);

// Logs the outcome of attempting to show the Wallet Reminder Notice, both in
// aggregate and broken down by `flow_type`.
void LogWalletReminderNoticeShowResult(
    WalletReminderNoticeShowResult show_result,
    payments::RecordLegalReminderAcknowledgmentRequestDetails::FlowType
        flow_type);

}  // namespace autofill::autofill_metrics

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_METRICS_PAYMENTS_WALLET_REMINDER_NOTICE_METRICS_H_
