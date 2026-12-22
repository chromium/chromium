// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAYMENTS_CORE_PAYMENT_PREFS_H_
#define COMPONENTS_PAYMENTS_CORE_PAYMENT_PREFS_H_

#include "build/build_config.h"

namespace user_prefs {
class PrefRegistrySyncable;
}

namespace payments {

// True if the profile has already successfully completed at least one payment
// request transaction.
inline constexpr char kPaymentsFirstTransactionCompleted[] =
    "payments.first_transaction_completed";

// True if the user allows sites to query whether payment methods are available.
// When false, for non-Secure Payment Confirmation (SPC) PaymentRequest calls,
// canMakePayment() returns true, hasEnrolledInstrument() returns false, and
// payment app queries (such as Service Worker CanMakePaymentEvent and, on
// Android, IS_READY_TO_PAY) are skipped. The underlying pref string remains
// "payments.can_make_payment_enabled" for backwards compatibility.
inline constexpr char kPaymentMethodQueriesEnabled[] =
    "payments.can_make_payment_enabled";

#if BUILDFLAG(IS_ANDROID)
// Dictionary from payment app identifier to the number of times the app was
// used. Migrated from the Android SharedPreferences keys
// "payment_instrument_use_count_<app identifier>".
inline constexpr char kPaymentsAppUseCounts[] = "payments.app_use_counts";

// Dictionary from payment app identifier to the time the app was last used, in
// milliseconds since the Unix epoch, stored with base::Int64ToValue(). Migrated
// from the Android SharedPreferences keys
// "payment_instrument_use_date_<app identifier>".
inline constexpr char kPaymentsAppUseDates[] = "payments.app_use_dates";
#endif  // BUILDFLAG(IS_ANDROID)

void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);

}  // namespace payments

#endif  // COMPONENTS_PAYMENTS_CORE_PAYMENT_PREFS_H_
