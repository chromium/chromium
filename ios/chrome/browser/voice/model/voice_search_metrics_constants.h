// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_VOICE_MODEL_VOICE_SEARCH_METRICS_CONSTANTS_H_
#define IOS_CHROME_BROWSER_VOICE_MODEL_VOICE_SEARCH_METRICS_CONSTANTS_H_

// Histogram name for Auto-Search toggle changes recorded from both the Voice
// Plate pill and the Voice Search Settings screen. Keep in sync with
// //tools/metrics/histograms/metadata/ios/histograms.xml.
inline constexpr char kVoiceSearchAutoSearchToggleActionHistogram[] =
    "IOS.VoiceSearch.AutoSearchToggleAction";

// Histogram name for the Composebox outcome of a Voice Plate Stop-to-Edit or
// manual idle-timeout handoff. Keep in sync with
// //tools/metrics/histograms/metadata/ios/histograms.xml.
inline constexpr char kVoiceSearchManualHandoffOutcomeHistogram[] =
    "IOS.VoiceSearch.ManualHandoffOutcome";

// Entry point values logged to `IOS.VoiceSearch.EntryPoint` and used for
// `{EntryPoint}` patterned histogram suffixes.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(IOSVoiceSearchEntryPoint)
enum class VoiceSearchEntryPoint {
  kNewTabPage = 0,
  kOmnibox = 1,
  kKeyboardAccessory = 2,
  kComposebox = 3,
  kComposeboxWithContext = 4,
  kWidget = 5,
  kExternal = 6,
  kRetrySnackbar = 7,
  kOther = 8,
  kMaxValue = kOther,
};
// LINT.ThenChange(
//     /tools/metrics/histograms/metadata/ios/enums.xml:IOSVoiceSearchEntryPoint,
//     /tools/metrics/histograms/metadata/ios/histograms.xml:IOSVoiceSearchEntryPoint
// )

// Toggle action values logged to `IOS.VoiceSearch.AutoSearchToggleAction`.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(IOSVoiceSearchAutoSearchToggleAction)
enum class VoiceSearchAutoSearchToggleAction {
  kVoicePlateTurnedOff = 0,
  kVoicePlateTurnedOn = 1,
  kVoicePlateSettingsTurnedOff = 2,
  kVoicePlateSettingsTurnedOn = 3,
  kChromeSettingsTurnedOff = 4,
  kChromeSettingsTurnedOn = 5,
  kMaxValue = kChromeSettingsTurnedOn,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:IOSVoiceSearchAutoSearchToggleAction)

// Outcome values logged to `IOS.VoiceSearch.ManualHandoffOutcome`.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(IOSVoiceSearchManualHandoffOutcome)
enum class VoiceSearchManualHandoffOutcome {
  kSubmittedUnmodifiedSRP = 0,
  kSubmittedUnmodifiedAIM = 1,
  kEditedAndSubmittedSRP = 2,
  kEditedAndSubmittedAIM = 3,
  kAddedContextAndSubmitted = 4,
  kNavigatedToURL = 5,
  kAbandoned = 6,
  kMaxValue = kAbandoned,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:IOSVoiceSearchManualHandoffOutcome)

#endif  // IOS_CHROME_BROWSER_VOICE_MODEL_VOICE_SEARCH_METRICS_CONSTANTS_H_
