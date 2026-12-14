// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_PUBLIC_SCAN_CARD_METRICS_H_
#define IOS_CHROME_BROWSER_AUTOFILL_PUBLIC_SCAN_CARD_METRICS_H_

// Name of the histogram that records `ScanCardOfferToSaveAction`.
inline constexpr char kScanCardOfferToSaveHistogram[] =
    "IOS.ScanCardOfferToSave";

// User action on the Scan and Save edit sheet, logged to
// `IOS.ScanCardOfferToSave`. These values are persisted to logs. Entries should
// not be renumbered and numeric values should never be reused.
// LINT.IfChange(ScanCardOfferToSaveAction)
enum class ScanCardOfferToSaveAction {
  kIgnore = 0,
  kAccept = 1,
  kReject = 2,
  kMaxValue = kReject,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:ScanCardOfferToSaveAction)

#endif  // IOS_CHROME_BROWSER_AUTOFILL_PUBLIC_SCAN_CARD_METRICS_H_
