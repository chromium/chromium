// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_registry.h"

#include <utility>

#include "base/feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey.h"
#include "chrome/browser/metrics/critical_user_journeys/features.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "printing/buildflags/buildflags.h"
#include "ui/base/interaction/interaction_sequence.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/browsing_data/browsing_data_important_sites_util.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webui/settings/settings_element_ids.h"
#include "pdf/buildflags.h"
#include "printing/buildflags/buildflags.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace metrics {

#if !BUILDFLAG(IS_ANDROID)
namespace {

// Minimum dwell before an explicit dismissal counts as intentional abandonment
// (filtering out accidental opens or quick closes) and qualifies for HaTS.
constexpr base::TimeDelta kDefaultExitBranchMinDwell = base::Seconds(2);

}  // namespace
#endif  // !BUILDFLAG(IS_ANDROID)

CriticalUserJourneyRegistry::CriticalUserJourneyRegistry() = default;
CriticalUserJourneyRegistry::~CriticalUserJourneyRegistry() = default;

void CriticalUserJourneyRegistry::AddJourneys() {
#if !BUILDFLAG(IS_ANDROID)
  HatsParams download_hats_params;
  download_hats_params.trigger = metrics::kHatsSurveyTriggerDownloadJourney;

  HatsParams pin_extension_hats_params;
  pin_extension_hats_params.trigger =
      metrics::kHatsSurveyTriggerPinExtensionJourney;

  HatsParams clear_browsing_history_hats_params;
  clear_browsing_history_hats_params.trigger =
      metrics::kHatsSurveyTriggerClearBrowsingHistory;

  HatsParams customize_chrome_hats_params;
  customize_chrome_hats_params.trigger =
      metrics::kHatsSurveyTriggerCustomizeChromeJourney;

  HatsParams read_anything_hats_params;
  read_anything_hats_params.trigger =
      metrics::kHatsSurveyTriggerReadAnythingJourney;

  HatsParams share_url_hats_params;
  share_url_hats_params.trigger = metrics::kHatsSurveyTriggerShareUrlJourney;

  HatsParams split_view_hats_params;
  split_view_hats_params.trigger = metrics::kHatsSurveyTriggerSplitViewJourney;

  HatsParams tab_search_hats_params;
  tab_search_hats_params.trigger =
      metrics::kHatsSurveyTriggerTabSearchJourney;

  HatsParams focus_mode_hats_params;
  focus_mode_hats_params.trigger = metrics::kHatsSurveyTriggerFocusModeJourney;

  HatsParams pick_up_hats_params;
  pick_up_hats_params.trigger = metrics::kHatsSurveyTriggerPickUpJourney;

  HatsParams search_hats_params;
  search_hats_params.trigger = metrics::kHatsSurveyTriggerSearchJourney;

  // ---------------------------------------------------------------------------
  // Existing Browser Journeys
  // ---------------------------------------------------------------------------

  AddJourney(
      CriticalUserJourney::Builder(&kViewDownloadedFileJourney)
          .AddStep(kDownloadEndedCustomEventId,
                   ui::InteractionSequence::StepType::kCustomEvent,
                   ViewDownloadedFileJourneySteps::kFinishDownload)
          .AddAnyOf(
              {Branch(kToolbarDownloadBubbleElementId,
                      ui::InteractionSequence::StepType::kShown,
                      ViewDownloadedFileJourneySteps::kDownloadBubbleAppears),
               Branch(
                   kToolbarDownloadButtonElementId,
                   ui::InteractionSequence::StepType::kActivated,
                   ViewDownloadedFileJourneySteps::kUserClickedDownloadBubble)})
          .AddStep(kDownloadBubbleOpenButtonId,
                   ui::InteractionSequence::StepType::kActivated,
                   ViewDownloadedFileJourneySteps::kClickDownloadedFile)
          .LaunchHatsSurveyOnCompletion(download_hats_params)
          .Build());

  AddJourney(
      CriticalUserJourney::Builder(&kViewDownloadedFileFromAppMenuJourney)
          .AddStep(AppMenuModel::kDownloadsMenuItem,
                   ui::InteractionSequence::StepType::kActivated,
                   ViewDownloadedFileFromAppMenuJourneySteps::
                       kDownloadsMenuItemClicked)
          .AddAnyOf({
              Branch(kDownloadedFileOpenedCustomEventId,
                     ViewDownloadedFileFromAppMenuJourneySteps::
                         kDownloadedFileClicked),
              Branch(kDownloadsPageClosedNoOpenEventId,
                     ViewDownloadedFileFromAppMenuJourneySteps::
                         kCloseDownloadsPageWithoutOpen)
                  .SetExitBranch(kDefaultExitBranchMinDwell),
          })
          .LaunchHatsSurveyOnCompletion(download_hats_params)
          .Build());

  AddJourney(
      metrics::CriticalUserJourney::Builder(&kPinExtensionJourney)
          .AddStep(kExtensionsMenuBubbleElementId,
                   ui::InteractionSequence::StepType::kShown,
                   PinExtensionJourneySteps::kExtensionsMenuShown)
          .AddAnyOf(
              {Branch(kExtensionsMenuPinExtensionsEventId,
                      PinExtensionJourneySteps::kPinExtensionsViaMenuItem),
               Branch(kExtensionsSidePanelPinExtensionsEventId,
                      PinExtensionJourneySteps::
                          kPinExtensionsViaSidePanelPinButton),
               Branch(kExtensionsMenuDismissedEventId,
                      PinExtensionJourneySteps::kDismissExtensionsMenu)
                   .SetExitBranch(kDefaultExitBranchMinDwell)})
          .LaunchHatsSurveyOnCompletion(pin_extension_hats_params)
          .Build());

  AddJourney(
      CriticalUserJourney::Builder(&kClearBrowsingHistoryJourney)
          .AddStep(browsing_data_important_sites_util::
                       kShowClearBrowsingDataDialogEventId,
                   ui::InteractionSequence::StepType::kCustomEvent,
                   ClearBrowsingHistoryJourneySteps::
                       kShowClearBrowsingDataSettingsDialog)
          .AddAnyOf({Branch(browsing_data_important_sites_util::
                                kClearBrowsingDataHistoryEventId,
                            ClearBrowsingHistoryJourneySteps::
                                kClearBrowsingDataHistoryEvent),
                     Branch(browsing_data_important_sites_util::
                                kDismissClearBrowsingDataDialogEventId,
                            ClearBrowsingHistoryJourneySteps::
                                kDismissClearBrowsingDataDialog)
                         .SetExitBranch(kDefaultExitBranchMinDwell)})
          .LaunchHatsSurveyOnCompletion(clear_browsing_history_hats_params)
          .Build());

  // Customize Chrome
  AddJourney(
      CriticalUserJourney::Builder(&kCustomizeChromeJourney)
          .AddStep(kCustomizeChromeSidePanelWebViewElementId,
                   ui::InteractionSequence::StepType::kShown,
                   CustomizeChromeJourneySteps::kSidePanelShown)
          .AddAnyOf({Branch(kBrowserThemeChangedEventId,
                            CustomizeChromeJourneySteps::kThemeOrColorSelected),
                     Branch(kCustomizeChromeCustomizationAppliedEventId,
                            CustomizeChromeJourneySteps::kCustomizationApplied),
                     Branch(kCustomizeChromeClosedEventId,
                            CustomizeChromeJourneySteps::
                                kSidePanelClosedWithoutCustomization)
                         .SetExitBranch(kDefaultExitBranchMinDwell)})
          .LaunchHatsSurveyOnCompletion(customize_chrome_hats_params)
          .Build());

  // Reading Mode (Read Anything)
  AddJourney(
      CriticalUserJourney::Builder(&kReadAnythingJourney)
          .AddAnyOf(
              {Branch(kToolbarSidePanelButtonElementId,
                      ui::InteractionSequence::StepType::kActivated,
                      ReadAnythingJourneySteps::kOpenReadAnything),
               Branch(kReadAnythingPageActionElementId,
                      ui::InteractionSequence::StepType::kActivated,
                      ReadAnythingJourneySteps::kOpenReadAnything),
               Branch(kSidePanelComboboxElementId,
                      ui::InteractionSequence::StepType::kActivated,
                      ReadAnythingJourneySteps::kOpenReadAnything)})
          .AddStep(kReadAnythingViewModeElementId,
                   ui::InteractionSequence::StepType::kShown,
                   ReadAnythingJourneySteps::kReadAnythingViewShown,
                   ui::InteractionSequence::ContextMode::kAny)
          .LaunchHatsSurveyOnCompletion(read_anything_hats_params)
          .Build());

#if BUILDFLAG(ENABLE_PRINT_PREVIEW)
  // Print Preview
  HatsParams print_preview_hats_params;
  print_preview_hats_params.trigger =
      metrics::kHatsSurveyTriggerPrintPreviewJourney;
  AddJourney(CriticalUserJourney::Builder(&kPrintPreviewJourney)
                 .AddStep(kPrintPreviewOpenedEventId,
                          ui::InteractionSequence::StepType::kCustomEvent,
                          PrintPreviewJourneySteps::kOpened)
                 .AddAnyOf({
                     Branch(kPrintPreviewPrintInitiatedEventId,
                            PrintPreviewJourneySteps::kPrintInitiated),
                     Branch(kPrintPreviewCancelledEventId,
                            PrintPreviewJourneySteps::kCancelled)
                         .SetExitBranch(kDefaultExitBranchMinDwell),
                     Branch(kPrintPreviewFailedEventId,
                            PrintPreviewJourneySteps::kPreviewFailed)
                         .SetExitBranch(),
                     Branch(kPrintPreviewInitiatorClosedEventId,
                            PrintPreviewJourneySteps::kInitiatorClosed)
                         .SetExitBranch(),
                 })
                 .LaunchHatsSurveyOnCompletion(print_preview_hats_params)
                 .Build());
#endif  // BUILDFLAG(ENABLE_PRINT_PREVIEW)

  // Split View
  AddJourney(
      CriticalUserJourney::Builder(&kSplitViewJourney)
          .AddAnyOf({Branch(kSplitViewEnteredViaTabContextMenuCustomEventId,
                            SplitViewJourneySteps::kEnteredViaTabContextMenu)
                         .SetHatsEntryPoint("tab context menu"),
                     Branch(kSplitViewEnteredViaToolbarCustomEventId,
                            SplitViewJourneySteps::kEnteredViaToolbar)
                         .SetHatsEntryPoint("toolbar button"),
                     Branch(kSplitViewEnteredViaDragLinkCustomEventId,
                            SplitViewJourneySteps::kEnteredViaDragLink)
                         .SetHatsEntryPoint("drag link"),
                     Branch(kSplitViewEnteredViaLinkContextMenuCustomEventId,
                            SplitViewJourneySteps::kEnteredViaLinkContextMenu)
                         .SetHatsEntryPoint("link context menu"),
                     Branch(kSplitViewEnteredViaOtherCustomEventId,
                            SplitViewJourneySteps::kEnteredViaOther)
                         .SetHatsEntryPoint("other")})
          .SetStepTimeout(base::Minutes(30))
          .AddAnyOf({Branch(kSplitViewSustainedComparisonCustomEventId,
                            SplitViewJourneySteps::kSustainedComparison,
                            ui::InteractionSequence::ContextMode::kAny),
                     Branch(kSplitViewExitedOnNtpCustomEventId,
                            SplitViewJourneySteps::kExitedOnNtp,
                            ui::InteractionSequence::ContextMode::kAny)
                         .SetExitBranch(),
                     Branch(kSplitViewExitedEarlyCustomEventId,
                            SplitViewJourneySteps::kExitedEarly,
                            ui::InteractionSequence::ContextMode::kAny)
                         .SetExitBranch()})
          .LaunchHatsSurveyOnCompletion(split_view_hats_params)
          .Build());

#if BUILDFLAG(ENABLE_PDF)
  // Edit PDF
  HatsParams edit_pdf_hats_params;
  edit_pdf_hats_params.trigger = metrics::kHatsSurveyTriggerEditPdfJourney;
  AddJourney(
      CriticalUserJourney::Builder(&kEditPdfJourney)
          .AddAnyOf({Branch(kEditPdfEnteredDrawModeEventId,
                            EditPdfJourneySteps::kEnteredDrawMode)
                         .SetHatsEntryPoint("draw button"),
                     Branch(kEditPdfEnteredTextModeEventId,
                            EditPdfJourneySteps::kEnteredTextMode)
                         .SetHatsEntryPoint("text button")})
          .SetStepTimeout(base::Minutes(30))
          .AddAnyOf(
              {Branch(kEditPdfSavedEventId, EditPdfJourneySteps::kSaved,
                      ui::InteractionSequence::ContextMode::kAny),
               Branch(kEditPdfPrintedEventId, EditPdfJourneySteps::kPrinted,
                      ui::InteractionSequence::ContextMode::kAny),
               Branch(kEditPdfExitedDirtyEventId,
                      EditPdfJourneySteps::kExitedDirty,
                      ui::InteractionSequence::ContextMode::kAny)
                   .SetExitBranch(),
               Branch(kEditPdfExitedCleanEventId,
                      EditPdfJourneySteps::kExitedClean,
                      ui::InteractionSequence::ContextMode::kAny)
                   .SetExitBranch(kDefaultExitBranchMinDwell)})
          .LaunchHatsSurveyOnCompletion(edit_pdf_hats_params)
          .Build());
#endif  // BUILDFLAG(ENABLE_PDF)

  // Tab Search
  // TODO(b/574458689): Wire Tab Search CUJ events in OrganizerPanelController
  // before Organizer Panel ramps up (kTabSearchBubbleElementId aliases
  // kOrganizerPanelElementId).
  AddJourney(CriticalUserJourney::Builder(&kTabSearchJourney)
                 .AddStep(kTabSearchBubbleElementId,
                          ui::InteractionSequence::StepType::kShown,
                          TabSearchJourneySteps::kTabSearchBubbleShown)
                 .AddAnyOf({
                     Branch(kTabSearchActionTakenEventId,
                            TabSearchJourneySteps::kTabSearchActionTaken),
                     Branch(kTabSearchClosedNoActionEventId,
                            TabSearchJourneySteps::kDismissTabSearchNoAction)
                         .SetExitBranch(kDefaultExitBranchMinDwell),
                 })
                 .LaunchHatsSurveyOnCompletion(tab_search_hats_params)
                 .Build());

  // ChroMenu Search
  if (base::FeatureList::IsEnabled(features::kAppMenuGlowUp) &&
      base::FeatureList::IsEnabled(features::kChroMenuSearch)) {
    AddJourney(CriticalUserJourney::Builder(&kChroMenuSearchJourney)
                   .AddStep(kAppMenuSearchFieldElementId,
                            ui::InteractionSequence::StepType::kShown,
                            ChroMenuSearchJourneySteps::kAppMenuOpened)
                   .AddStep(kAppMenuSearchQueryEnteredEventId,
                            ui::InteractionSequence::StepType::kCustomEvent,
                            ChroMenuSearchJourneySteps::kSearchQueryEntered)
                   .AddStep(kAppMenuSearchResultClickedEventId,
                            ui::InteractionSequence::StepType::kCustomEvent,
                            ChroMenuSearchJourneySteps::kSearchResultClicked)
                   .Build());
  }

  // Share URL
  AddJourney(
      CriticalUserJourney::Builder(&kShareUrlJourney)
          .AddAnyOf(
              {Branch(kOmniboxUrlCopiedEventId,
                      ShareUrlJourneySteps::kOmniboxUrlCopied)
                   .SetHatsEntryPoint("omnibox"),
               Branch(kUrlCopiedEventId, ShareUrlJourneySteps::kUrlCopied)
                   .SetHatsEntryPoint("copy link"),
               Branch(kSendTabToSelfSentEventId,
                      ShareUrlJourneySteps::kSendTabToSelfSent)
                   .SetHatsEntryPoint("send to your devices"),
               Branch(kQrCodeSharedEventId, ShareUrlJourneySteps::kQrCodeShared)
                   .SetHatsEntryPoint("qr code")})
          .LaunchHatsSurveyOnCompletion(share_url_hats_params)
          .Build());

  // Focus Mode (Tab Group & Non-Group Selection Focus)
  AddJourney(
      CriticalUserJourney::Builder(&kFocusModeJourney)
          .AddAnyOf(
              {Branch(kFocusModeEnteredGroupViaTabContextMenuEventId,
                      FocusModeJourneySteps::kEnteredGroupViaTabContextMenu)
                   .SetHatsEntryPoint("group tab context menu"),
               Branch(kFocusModeEnteredGroupViaEditorBubbleEventId,
                      FocusModeJourneySteps::kEnteredGroupViaEditorBubble)
                   .SetHatsEntryPoint("group editor bubble"),
               Branch(kFocusModeEnteredGroupViaSavedGroupMenuEventId,
                      FocusModeJourneySteps::kEnteredGroupViaSavedGroupMenu)
                   .SetHatsEntryPoint("group saved group menu"),
               Branch(kFocusModeEnteredSingleTabEventId,
                      FocusModeJourneySteps::kEnteredSingleTab)
                   .SetHatsEntryPoint("non group single tab context menu"),
               Branch(kFocusModeEnteredMultiTabEventId,
                      FocusModeJourneySteps::kEnteredMultiTab)
                   .SetHatsEntryPoint("non group multi tab context menu")})
          .SetStepTimeout(base::Hours(24))
          .AddAnyOf({Branch(kFocusModeCompletedEventId,
                            FocusModeJourneySteps::kCompleted),
                     Branch(kFocusModeExitedInvoluntarilyEventId,
                            FocusModeJourneySteps::kExitedInvoluntarily)
                         .SetExitBranch(kDefaultExitBranchMinDwell),
                     Branch(kFocusModeExitedEarlyEventId,
                            FocusModeJourneySteps::kExitedEarly)
                         .SetExitBranch(kDefaultExitBranchMinDwell)})
          .LaunchHatsSurveyOnCompletion(focus_mode_hats_params)
          .Build());

  // Pick Up Where I Left Off
  AddJourney(
      CriticalUserJourney::Builder(&kPickUpJourney)
          .AddAnyOf({Branch(kPickUpEnteredViaBookmarkEventId,
                            PickUpJourneySteps::kEnteredViaBookmark)
                         .SetHatsEntryPoint("bookmark"),
                     Branch(kPickUpEnteredViaHistoryEventId,
                            PickUpJourneySteps::kEnteredViaHistory)
                         .SetHatsEntryPoint("history"),
                     Branch(kPickUpEnteredViaNtpShortcutEventId,
                            PickUpJourneySteps::kEnteredViaNtpShortcut)
                         .SetHatsEntryPoint("new tab shortcut"),
                     Branch(kPickUpEnteredViaOmniboxHistoryEventId,
                            PickUpJourneySteps::kEnteredViaOmniboxHistory)
                         .SetHatsEntryPoint("omnibox history"),
                     Branch(kPickUpEnteredViaReopenClosedTabEventId,
                            PickUpJourneySteps::kEnteredViaReopenClosedTab)
                         .SetHatsEntryPoint("reopen closed tab"),
                     Branch(kPickUpEnteredViaRecentTabsEventId,
                            PickUpJourneySteps::kEnteredViaRecentTabs)
                         .SetHatsEntryPoint("recent tabs"),
                     Branch(kPickUpEnteredViaTabSearchEventId,
                            PickUpJourneySteps::kEnteredViaTabSearch)
                         .SetHatsEntryPoint("tab search"),
                     Branch(kPickUpEnteredViaSavedTabGroupEventId,
                            PickUpJourneySteps::kEnteredViaSavedTabGroup)
                         .SetHatsEntryPoint("saved tab group")})
          .AddAnyOf(
              {Branch(kPickUpCompletedEventId, PickUpJourneySteps::kCompleted),
               Branch(kPickUpExitedQuickBounceEventId,
                      PickUpJourneySteps::kExitedQuickBounce)
                   .SetExitBranch()})
          .LaunchHatsSurveyOnCompletion(pick_up_hats_params)
          .Build());

  // Search
  AddJourney(
      CriticalUserJourney::Builder(&kSearchJourney)
          .AddAnyOf({Branch(kSearchInitiatedFromOmniboxEventId,
                            SearchJourneySteps::kInitiatedFromOmnibox)
                         .SetHatsEntryPoint("omnibox"),
                     Branch(kSearchInitiatedFromNtpSearchboxEventId,
                            SearchJourneySteps::kInitiatedFromNtpSearchbox)
                         .SetHatsEntryPoint("new tab searchbox")})
          .AddStep(kSearchResultsLoadedEventId,
                   ui::InteractionSequence::StepType::kCustomEvent,
                   SearchJourneySteps::kResultsLoaded,
                   ui::InteractionSequence::ContextMode::kAny)
          .LaunchHatsSurveyOnCompletion(search_hats_params)
          .Build());

  // ---------------------------------------------------------------------------
  // Settings Glow Up Journeys
  // ---------------------------------------------------------------------------
  if (base::FeatureList::IsEnabled(kSettingsGlowupJourneys)) {
    // Navigational IA Findability
    AddJourney(CriticalUserJourney::Builder(&kSettingsNavIAJourney)
                   .AddStep(settings::kSettingsPageLoadedEventId,
                            ui::InteractionSequence::StepType::kCustomEvent,
                            SettingsNavIAJourneySteps::kSettingsPageLoaded)
                   .AddStep(settings::kSettingsNavCategoryClickedEventId,
                            ui::InteractionSequence::StepType::kCustomEvent,
                            SettingsNavIAJourneySteps::kNavCategoryClicked)
                   .AddStep(settings::kSettingStateChangedEventId,
                            ui::InteractionSequence::StepType::kCustomEvent,
                            SettingsNavIAJourneySteps::kSettingStateChanged)
                   .Build());

    // Supercharged Search & Inline Controls
    AddJourney(
        CriticalUserJourney::Builder(&kSettingsSuperchargedSearchJourney)
            .AddStep(settings::kSettingsSearchBoxShownEventId,
                     ui::InteractionSequence::StepType::kCustomEvent,
                     SettingsSuperchargedSearchJourneySteps::kSearchBoxShown)
            .AddStep(
                settings::kSettingsSearchQueryEnteredEventId,
                ui::InteractionSequence::StepType::kCustomEvent,
                SettingsSuperchargedSearchJourneySteps::kSearchQueryEntered)
            .AddStep(
                settings::kSettingsSearchResultClickedEventId,
                ui::InteractionSequence::StepType::kCustomEvent,
                SettingsSuperchargedSearchJourneySteps::kSearchResultClicked)
            .Build());

    // Dedicated Search Engine & Shortcuts
    AddJourney(
        CriticalUserJourney::Builder(&kSettingsSearchEngineJourney)
            .AddStep(settings::kSearchEngineNavClickedEventId,
                     ui::InteractionSequence::StepType::kCustomEvent,
                     SettingsSearchEngineJourneySteps::kSearchEngineNavClicked)
            .AddAnyOf({Branch(settings::kDefaultSearchEngineChangedEventId,
                              SettingsSearchEngineJourneySteps::
                                  kDefaultSearchEngineChanged),
                       Branch(settings::kSearchShortcutsToggledEventId,
                              SettingsSearchEngineJourneySteps::
                                  kSearchShortcutsToggled)})
            .Build());

    // Sites Dashboard & Site Permissions
    AddJourney(
        CriticalUserJourney::Builder(&kSettingsSitesDashboardJourney)
            .AddStep(settings::kSitesNavClickedEventId,
                     ui::InteractionSequence::StepType::kCustomEvent,
                     SettingsSitesDashboardJourneySteps::kSitesNavClicked)
            .AddStep(
                settings::kSitePermissionCategoryClickedEventId,
                ui::InteractionSequence::StepType::kCustomEvent,
                SettingsSitesDashboardJourneySteps::kPermissionCategoryClicked)
            .AddStep(settings::kSitePermissionChangedEventId,
                     ui::InteractionSequence::StepType::kCustomEvent,
                     SettingsSitesDashboardJourneySteps::kSitePermissionChanged)
            .Build());

    // Clear Browsing Data Baseline
    AddJourney(
        CriticalUserJourney::Builder(&kSettingsClearBrowsingDataJourney)
            .AddStep(settings::kClearBrowsingDataClickedEventId,
                     ui::InteractionSequence::StepType::kCustomEvent,
                     SettingsClearBrowsingDataJourneySteps::
                         kClearBrowsingDataClicked)
            .AddStep(
                settings::kClearBrowsingDataDialogOkClickedEventId,
                ui::InteractionSequence::StepType::kCustomEvent,
                SettingsClearBrowsingDataJourneySteps::kConfirmButtonClicked)
            .Build());

    // Appearance & GM3 Themes
    AddJourney(
        CriticalUserJourney::Builder(&kSettingsAppearanceThemesJourney)
            .AddStep(
                settings::kAppearanceNavClickedEventId,
                ui::InteractionSequence::StepType::kCustomEvent,
                SettingsAppearanceThemesJourneySteps::kAppearanceNavClicked)
            .AddStep(settings::kAppearanceColorTileSelectedEventId,
                     ui::InteractionSequence::StepType::kCustomEvent,
                     SettingsAppearanceThemesJourneySteps::kColorTileSelected)
            .AddStep(settings::kAppearanceThemeChangedEventId,
                     ui::InteractionSequence::StepType::kCustomEvent,
                     SettingsAppearanceThemesJourneySteps::kThemeChanged)
            .Build());
  }

#endif  // !BUILDFLAG(IS_ANDROID)
}

void CriticalUserJourneyRegistry::AddJourney(
    std::unique_ptr<CriticalUserJourney> journey) {
  journeys_.push_back(std::move(journey));
}

}  // namespace metrics
