// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_METRICS_CRITICAL_USER_JOURNEYS_CRITICAL_USER_JOURNEY_REGISTRY_H_
#define CHROME_BROWSER_METRICS_CRITICAL_USER_JOURNEYS_CRITICAL_USER_JOURNEY_REGISTRY_H_

#include <map>
#include <memory>
#include <vector>

#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey.h"
#include "ui/base/interaction/element_identifier.h"

namespace metrics {

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(ChroMenuSearchJourneySteps)
enum class ChroMenuSearchJourneySteps {
  kAppMenuOpened = 1,
  kSearchQueryEntered = 2,
  kSearchResultClicked = 3,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:ChroMenuSearchJourneySteps)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(PinExtensionJourneySteps)
enum class PinExtensionJourneySteps {
  // kExtensionsMenuButtonClicked = 1,  // Obsolete.
  kPinExtensionsViaMenuItem = 2,
  kPinExtensionsViaSidePanelPinButton = 3,
  kDismissExtensionsMenu = 4,
  kExtensionsMenuShown = 5,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:PinExtensionJourneySteps)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(PrintPreviewJourneySteps)
enum class PrintPreviewJourneySteps {
  kOpened = 1,
  kPrintInitiated = 2,
  kCancelled = 3,
  kPreviewFailed = 4,
  kInitiatorClosed = 5,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:PrintPreviewJourneySteps)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(ClearBrowsingHistoryJourneySteps)
enum class ClearBrowsingHistoryJourneySteps {
  // kOpenClearBrowsingDataDialogViaAccelerator = 1,  // Obsolete.
  // kActivateAppMenuButton = 2,                      // Obsolete.
  kShowClearBrowsingDataSettingsDialog = 3,
  kClearBrowsingDataHistoryEvent = 4,
  kDismissClearBrowsingDataDialog = 5,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:ClearBrowsingHistoryJourneySteps)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(ViewDownloadedFileFromAppMenuJourneySteps)
enum class ViewDownloadedFileFromAppMenuJourneySteps {
  // kFinishDownload = 1,        // Obsolete.
  // kAppMenuButtonClicked = 2,  // Obsolete.
  kDownloadsMenuItemClicked = 3,
  kDownloadedFileClicked = 4,
  kCloseDownloadsPageWithoutOpen = 5,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:ViewDownloadedFileFromAppMenuJourneySteps)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(ViewDownloadedFileJourneySteps)
enum class ViewDownloadedFileJourneySteps {
  kFinishDownload = 1,
  kDownloadBubbleAppears = 2,
  kUserClickedDownloadBubble = 3,
  kClickDownloadedFile = 4,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:ViewDownloadedFileJourneySteps)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(CustomizeChromeJourneySteps)
enum class CustomizeChromeJourneySteps {
  kSidePanelShown = 1,
  kThemeOrColorSelected = 2,
  kSidePanelClosedWithoutCustomization = 3,
  kCustomizationApplied = 4,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:CustomizeChromeJourneySteps)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(EditPdfJourneySteps)
enum class EditPdfJourneySteps {
  kEnteredDrawMode = 1,
  kEnteredTextMode = 2,
  kSaved = 3,
  kPrinted = 4,
  kExitedDirty = 5,
  kExitedClean = 6,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:EditPdfJourneySteps)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(ReadAnythingJourneySteps)
enum class ReadAnythingJourneySteps {
  kOpenReadAnything = 1,
  kReadAnythingViewShown = 2,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:ReadAnythingJourneySteps)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(ShareUrlJourneySteps)
enum class ShareUrlJourneySteps {
  kOmniboxUrlCopied = 1,
  kUrlCopied = 2,
  kSendTabToSelfSent = 3,
  kQrCodeShared = 4,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:ShareUrlJourneySteps)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(SplitViewJourneySteps)
enum class SplitViewJourneySteps {
  kEnteredViaTabContextMenu = 1,
  kEnteredViaToolbar = 2,
  kEnteredViaDragLink = 3,
  kEnteredViaLinkContextMenu = 4,
  kEnteredViaOther = 5,
  kSustainedComparison = 6,
  kExitedOnNtp = 7,
  kExitedEarly = 8,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:SplitViewJourneySteps)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(TabSearchJourneySteps)
enum class TabSearchJourneySteps {
  // kOpenTabSearch = 1,  // Obsolete.
  kTabSearchBubbleShown = 2,
  kTabSearchActionTaken = 3,
  kDismissTabSearchNoAction = 4,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:TabSearchJourneySteps)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(FocusModeJourneySteps)
enum class FocusModeJourneySteps {
  kEnteredGroupViaTabContextMenu = 1,
  kEnteredGroupViaEditorBubble = 2,
  kEnteredGroupViaSavedGroupMenu = 3,
  kEnteredSingleTab = 4,
  kEnteredMultiTab = 5,
  kCompleted = 6,
  kExitedInvoluntarily = 7,
  kExitedEarly = 8,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:FocusModeJourneySteps)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(PickUpJourneySteps)
enum class PickUpJourneySteps {
  kEnteredViaBookmark = 1,
  kEnteredViaHistory = 2,
  kEnteredViaNtpShortcut = 3,
  kEnteredViaOmniboxHistory = 4,
  kEnteredViaReopenClosedTab = 5,
  kEnteredViaRecentTabs = 6,
  kEnteredViaTabSearch = 7,
  kEnteredViaSavedTabGroup = 8,
  kCompleted = 9,
  kExitedQuickBounce = 10,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:PickUpJourneySteps)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(SearchJourneySteps)
enum class SearchJourneySteps {
  kInitiatedFromOmnibox = 1,
  kInitiatedFromNtpSearchbox = 2,
  kResultsLoaded = 3,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:SearchJourneySteps)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(SettingsAppearanceThemesJourneySteps)
enum class SettingsAppearanceThemesJourneySteps {
  kAppearanceNavClicked = 1,
  kColorTileSelected = 2,
  kThemeChanged = 3,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:SettingsAppearanceThemesJourneySteps)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(SettingsClearBrowsingDataJourneySteps)
enum class SettingsClearBrowsingDataJourneySteps {
  kClearBrowsingDataClicked = 1,
  kConfirmButtonClicked = 2,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:SettingsClearBrowsingDataJourneySteps)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(SettingsNavIAJourneySteps)
enum class SettingsNavIAJourneySteps {
  kSettingsPageLoaded = 1,
  kNavCategoryClicked = 2,
  kSettingStateChanged = 3,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:SettingsNavIAJourneySteps)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(SettingsSearchEngineJourneySteps)
enum class SettingsSearchEngineJourneySteps {
  kSearchEngineNavClicked = 1,
  kDefaultSearchEngineChanged = 2,
  kSearchShortcutsToggled = 3,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:SettingsSearchEngineJourneySteps)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(SettingsSitesDashboardJourneySteps)
enum class SettingsSitesDashboardJourneySteps {
  kSitesNavClicked = 1,
  kPermissionCategoryClicked = 2,
  kSitePermissionChanged = 3,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:SettingsSitesDashboardJourneySteps)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(SettingsSuperchargedSearchJourneySteps)
enum class SettingsSuperchargedSearchJourneySteps {
  kSearchBoxShown = 1,
  kSearchQueryEntered = 2,
  kSearchResultClicked = 3,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/critical_user_journeys/enums.xml:SettingsSuperchargedSearchJourneySteps)

// Registry for all defined Critical User Journeys.
// Used to store and retrieve journey definitions by their starting element.
class CriticalUserJourneyRegistry {
 public:
  CriticalUserJourneyRegistry();
  ~CriticalUserJourneyRegistry();

  CriticalUserJourneyRegistry(const CriticalUserJourneyRegistry&) = delete;
  CriticalUserJourneyRegistry& operator=(const CriticalUserJourneyRegistry&) =
      delete;

  // Adds a journey to the registry.
  void AddJourney(std::unique_ptr<CriticalUserJourney> journey);

  // Returns all registered journeys.
  const std::vector<std::unique_ptr<CriticalUserJourney>>& journeys() const {
    return journeys_;
  }

 private:
  std::vector<std::unique_ptr<CriticalUserJourney>> journeys_;
};

// Registers platform-specific Critical User Journeys with `registry`.
// Implemented per platform in `critical_user_journey_registry_android.cc` and
// `critical_user_journey_registry_desktop.cc`.
void RegisterPlatformCriticalUserJourneys(
    CriticalUserJourneyRegistry& registry);

}  // namespace metrics

#endif  // CHROME_BROWSER_METRICS_CRITICAL_USER_JOURNEYS_CRITICAL_USER_JOURNEY_REGISTRY_H_
