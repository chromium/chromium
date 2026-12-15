// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_METRICS_CRITICAL_USER_JOURNEYS_FEATURES_H_
#define CHROME_BROWSER_METRICS_CRITICAL_USER_JOURNEYS_FEATURES_H_

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "build/build_config.h"

namespace metrics {

BASE_DECLARE_FEATURE(kCriticalUserJourneyService);

#if !BUILDFLAG(IS_ANDROID)

// Dedicated feature flags for each journey.
BASE_DECLARE_FEATURE(kChroMenuSearchJourney);
BASE_DECLARE_FEATURE(kClearBrowsingHistoryJourney);
BASE_DECLARE_FEATURE(kViewDownloadedFileJourney);
BASE_DECLARE_FEATURE(kViewDownloadedFileFromAppMenuJourney);
BASE_DECLARE_FEATURE(kPinExtensionJourney);
BASE_DECLARE_FEATURE(kPrintPreviewJourney);
BASE_DECLARE_FEATURE(kSettingsGlowupJourneys);
BASE_DECLARE_FEATURE(kSettingsAppearanceThemesJourney);
BASE_DECLARE_FEATURE(kSettingsClearBrowsingDataJourney);
BASE_DECLARE_FEATURE(kSettingsNavIAJourney);
BASE_DECLARE_FEATURE(kSettingsSearchEngineJourney);
BASE_DECLARE_FEATURE(kSettingsSitesDashboardJourney);
BASE_DECLARE_FEATURE(kSettingsSuperchargedSearchJourney);
BASE_DECLARE_FEATURE(kCustomizeChromeJourney);
BASE_DECLARE_FEATURE(kEditPdfJourney);
BASE_DECLARE_FEATURE(kReadAnythingJourney);
BASE_DECLARE_FEATURE(kShareUrlJourney);
BASE_DECLARE_FEATURE(kSplitViewJourney);
BASE_DECLARE_FEATURE(kTabSearchJourney);
BASE_DECLARE_FEATURE(kFocusModeJourney);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kFocusModeMinCompletionDwell);
BASE_DECLARE_FEATURE(kPickUpJourney);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kPickUpDwellThreshold);
BASE_DECLARE_FEATURE(kSearchJourney);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kSearchJourneyPostLoadDelay);

// HaTS Survey feature flags.
BASE_DECLARE_FEATURE(kHappinessTrackingSurveysForDownloadJourney);
extern const char kHatsSurveyTriggerDownloadJourney[];

BASE_DECLARE_FEATURE(kHappinessTrackingSurveysForPinExtensionJourney);
extern const char kHatsSurveyTriggerPinExtensionJourney[];

BASE_DECLARE_FEATURE(kHappinessTrackingSurveysForPrintPreviewJourney);
extern const char kHatsSurveyTriggerPrintPreviewJourney[];

BASE_DECLARE_FEATURE(kHappinessTrackingSurveysForClearBrowsingHistory);
extern const char kHatsSurveyTriggerClearBrowsingHistory[];

BASE_DECLARE_FEATURE(kHappinessTrackingSurveysForCustomizeChromeJourney);
extern const char kHatsSurveyTriggerCustomizeChromeJourney[];

BASE_DECLARE_FEATURE(kHappinessTrackingSurveysForReadAnythingJourney);
extern const char kHatsSurveyTriggerReadAnythingJourney[];

BASE_DECLARE_FEATURE(kHappinessTrackingSurveysForShareUrlJourney);
extern const char kHatsSurveyTriggerShareUrlJourney[];

BASE_DECLARE_FEATURE(kHappinessTrackingSurveysForSplitViewJourney);
extern const char kHatsSurveyTriggerSplitViewJourney[];

BASE_DECLARE_FEATURE(kHappinessTrackingSurveysForTabSearchJourney);
extern const char kHatsSurveyTriggerTabSearchJourney[];

BASE_DECLARE_FEATURE(kHappinessTrackingSurveysForFocusModeJourney);
extern const char kHatsSurveyTriggerFocusModeJourney[];

BASE_DECLARE_FEATURE(kHappinessTrackingSurveysForPickUpJourney);
extern const char kHatsSurveyTriggerPickUpJourney[];

BASE_DECLARE_FEATURE(kHappinessTrackingSurveysForEditPdfJourney);
extern const char kHatsSurveyTriggerEditPdfJourney[];

BASE_DECLARE_FEATURE(kHappinessTrackingSurveysForSearchJourney);
extern const char kHatsSurveyTriggerSearchJourney[];

#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace metrics

#endif  // CHROME_BROWSER_METRICS_CRITICAL_USER_JOURNEYS_FEATURES_H_
