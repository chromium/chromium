// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/metrics/critical_user_journeys/features.h"

#include "base/feature.h"
#include "base/feature_list.h"
#include "build/build_config.h"

namespace metrics {

BASE_FEATURE(kCriticalUserJourneyService,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

#if !BUILDFLAG(IS_ANDROID)

// These can be toggled by default as needed.
BASE_FEATURE(kChroMenuSearchJourney, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kClearBrowsingHistoryJourney, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kViewDownloadedFileJourney, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kViewDownloadedFileFromAppMenuJourney,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kPinExtensionJourney, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kPrintPreviewJourney, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kSettingsGlowupJourneys, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kSettingsAppearanceThemesJourney,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kSettingsClearBrowsingDataJourney,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kSettingsNavIAJourney, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kSettingsSearchEngineJourney, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kSettingsSitesDashboardJourney, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kSettingsSuperchargedSearchJourney,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCustomizeChromeJourney, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kEditPdfJourney, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kReadAnythingJourney, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kShareUrlJourney, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kSplitViewJourney, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kTabSearchJourney, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kFocusModeJourney, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(base::TimeDelta,
                   kFocusModeMinCompletionDwell,
                   &kFocusModeJourney,
                   base::Seconds(30));
BASE_FEATURE(kPickUpJourney, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(base::TimeDelta,
                   kPickUpDwellThreshold,
                   &kPickUpJourney,
                   base::Seconds(15));
BASE_FEATURE(kSearchJourney, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(base::TimeDelta,
                   kSearchJourneyPostLoadDelay,
                   &kSearchJourney,
                   base::Seconds(5));

// HaTS.
BASE_FEATURE(kHappinessTrackingSurveysForDownloadJourney,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kHappinessTrackingSurveysForPinExtensionJourney,
             base::FEATURE_ENABLED_BY_DEFAULT);

const char kHatsSurveyTriggerDownloadJourney[] = "download-journey";
const char kHatsSurveyTriggerPinExtensionJourney[] = "pin-extension-journey";

BASE_FEATURE(kHappinessTrackingSurveysForClearBrowsingHistory,
             base::FEATURE_ENABLED_BY_DEFAULT);

const char kHatsSurveyTriggerClearBrowsingHistory[] =
    "clear-browsing-history-journey";

BASE_FEATURE(kHappinessTrackingSurveysForCustomizeChromeJourney,
             base::FEATURE_DISABLED_BY_DEFAULT);
const char kHatsSurveyTriggerCustomizeChromeJourney[] =
    "customize-chrome-journey";

BASE_FEATURE(kHappinessTrackingSurveysForReadAnythingJourney,
             base::FEATURE_DISABLED_BY_DEFAULT);
const char kHatsSurveyTriggerReadAnythingJourney[] = "read-anything-journey";

BASE_FEATURE(kHappinessTrackingSurveysForShareUrlJourney,
             base::FEATURE_DISABLED_BY_DEFAULT);
const char kHatsSurveyTriggerShareUrlJourney[] = "share-url-journey";

BASE_FEATURE(kHappinessTrackingSurveysForPrintPreviewJourney,
             base::FEATURE_DISABLED_BY_DEFAULT);
const char kHatsSurveyTriggerPrintPreviewJourney[] = "print-preview-journey";

BASE_FEATURE(kHappinessTrackingSurveysForSplitViewJourney,
             base::FEATURE_DISABLED_BY_DEFAULT);
const char kHatsSurveyTriggerSplitViewJourney[] = "split-view-journey";

BASE_FEATURE(kHappinessTrackingSurveysForTabSearchJourney,
             base::FEATURE_DISABLED_BY_DEFAULT);
const char kHatsSurveyTriggerTabSearchJourney[] = "tab-search-journey";

BASE_FEATURE(kHappinessTrackingSurveysForFocusModeJourney,
             base::FEATURE_DISABLED_BY_DEFAULT);
const char kHatsSurveyTriggerFocusModeJourney[] = "focus-mode-journey";

BASE_FEATURE(kHappinessTrackingSurveysForPickUpJourney,
             base::FEATURE_DISABLED_BY_DEFAULT);
const char kHatsSurveyTriggerPickUpJourney[] = "pick-up-journey";

BASE_FEATURE(kHappinessTrackingSurveysForEditPdfJourney,
             base::FEATURE_DISABLED_BY_DEFAULT);
const char kHatsSurveyTriggerEditPdfJourney[] = "edit-pdf-journey";

BASE_FEATURE(kHappinessTrackingSurveysForSearchJourney,
             base::FEATURE_DISABLED_BY_DEFAULT);
const char kHatsSurveyTriggerSearchJourney[] = "search-journey";

#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace metrics
