// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/shared/metrics/composebox_metrics_recorder.h"

#import <set>

#import "base/check.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/user_metrics.h"
#import "base/notreached.h"
#import "components/contextual_search/contextual_search_metrics_recorder.h"
#import "components/omnibox/browser/searchbox_utils.h"
#import "ios/chrome/browser/composebox/public/composebox_entrypoint.h"
#import "ios/chrome/browser/ntp/public/new_tab_page_feature.h"

using contextual_search::ContextualSearchMetricsRecorder;

namespace {

/// Returns a string mapping to the attachmentType.
std::string GetStringForAttachmentType(
    FuseboxAttachmentButtonType attachmentType) {
  switch (attachmentType) {
    case FuseboxAttachmentButtonType::kCurrentTab:
      return "CurrentTab";
    case FuseboxAttachmentButtonType::kTabPicker:
      return "TabPicker";
    case FuseboxAttachmentButtonType::kCamera:
      return "Camera";
    case FuseboxAttachmentButtonType::kGallery:
      return "Gallery";
    case FuseboxAttachmentButtonType::kFiles:
      return "Files";
    case FuseboxAttachmentButtonType::kClipboard:
      return "Clipboard";
    default:
      return "";
  }
}

/// Returns a string mapping to the drag and drop type.
std::string GetStringForDragAndDropType(ComposeboxDragAndDropType type) {
  switch (type) {
    case ComposeboxDragAndDropType::kText:
      return ".Text";
    case ComposeboxDragAndDropType::kImage:
      return ".Image";
    case ComposeboxDragAndDropType::kTab:
      return ".Tab";
    case ComposeboxDragAndDropType::kPDF:
      return ".PDF";
    case ComposeboxDragAndDropType::kRawFile:
      return ".RawFile";
    case ComposeboxDragAndDropType::kUnknown:
      return ".Unknown";
  }
  NOTREACHED();
}

/// Returns a string mapping to the input item type.
std::string GetStringForInputItemType(ComposeboxMetricsAttachmentType type) {
  switch (type) {
    case ComposeboxMetricsAttachmentType::kTab:
      return "Tab";
    case ComposeboxMetricsAttachmentType::kImage:
      return "Image";
    case ComposeboxMetricsAttachmentType::kRawFile:
      return "File";
  }
}

/// Converts FuseboxAttachmentButtonType to ContextualSearchAttachmentButtonType
contextual_search::ContextualSearchAttachmentButtonType
ContextualSearchAttachmentButtonTypeFromFuseboxButtonType(
    FuseboxAttachmentButtonType buttonType) {
  switch (buttonType) {
    case FuseboxAttachmentButtonType::kCurrentTab:
      return contextual_search::ContextualSearchAttachmentButtonType::
          kCurrentTab;
    case FuseboxAttachmentButtonType::kTabPicker:
      return contextual_search::ContextualSearchAttachmentButtonType::
          kTabPicker;
    case FuseboxAttachmentButtonType::kCamera:
      return contextual_search::ContextualSearchAttachmentButtonType::kCamera;
    case FuseboxAttachmentButtonType::kGallery:
      return contextual_search::ContextualSearchAttachmentButtonType::kGallery;
    case FuseboxAttachmentButtonType::kFiles:
      return contextual_search::ContextualSearchAttachmentButtonType::kFiles;
    case FuseboxAttachmentButtonType::kDriveFiles:
      return contextual_search::ContextualSearchAttachmentButtonType::kDrive;
    case FuseboxAttachmentButtonType::kClipboard:
      return contextual_search::ContextualSearchAttachmentButtonType::
          kClipboard;
    case FuseboxAttachmentButtonType::kSuggestedTab:
      return contextual_search::ContextualSearchAttachmentButtonType::
          kSuggestedTab;
    case FuseboxAttachmentButtonType::kRecentTab:
      return contextual_search::ContextualSearchAttachmentButtonType::
          kRecentTab;
    case FuseboxAttachmentButtonType::kContextualAskShortcut:
    case FuseboxAttachmentButtonType::kContextualSuggestion:
      NOTREACHED();
  }
}

/// Converts ComposeboxMetricsAttachmentType to lens::MimeType.
lens::MimeType MimeTypeFromMetricsAttachmentType(
    ComposeboxMetricsAttachmentType type) {
  switch (type) {
    case ComposeboxMetricsAttachmentType::kTab:
      return lens::MimeType::kAnnotatedPageContent;
    case ComposeboxMetricsAttachmentType::kImage:
      return lens::MimeType::kImage;
    case ComposeboxMetricsAttachmentType::kRawFile:
      return lens::MimeType::kPdf;
  }
}

/// Converts ComposeboxMode to omnibox::ToolMode.
omnibox::ToolMode ToolModeFromComposeboxMode(ComposeboxMode tool) {
  switch (tool) {
    case ComposeboxMode::kCanvas:
      return omnibox::ToolMode::TOOL_MODE_CANVAS;
    case ComposeboxMode::kDeepSearch:
      return omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH;
    case ComposeboxMode::kPTM:
      return omnibox::ToolMode::TOOL_MODE_GEMINI_PRO;
    case ComposeboxMode::kImageGeneration:
      return omnibox::ToolMode::TOOL_MODE_IMAGE_GEN;
    case ComposeboxMode::kAIM:
      return omnibox::ToolMode::TOOL_MODE_AIM;
    case ComposeboxMode::kRegularSearch:
      return omnibox::ToolMode::TOOL_MODE_UNSPECIFIED;
  }
}

/// Returns the string suffix associated with the entrypoint.
std::string GetStringForEntrypoint(ComposeboxEntrypoint entrypoint) {
  switch (entrypoint) {
    case ComposeboxEntrypoint::kNTPAIMButton:
      return ".NTPAIMButton";
    case ComposeboxEntrypoint::kNTPAttachImageButton:
      CHECK(AreAimMerchandisingQuickActionsEnabled());
      return ".NTPAttachImageButton";
    case ComposeboxEntrypoint::kNTPImageGenerationButton:
      CHECK(IsImageGenerationQuickActionEnabled());
      return ".NTPImageGenerationButton";
    case ComposeboxEntrypoint::kNTPFakebox:
      return ".NTPFakebox";
    case ComposeboxEntrypoint::kNTPPlusButton:
      return ".NTPPlusButton";
    case ComposeboxEntrypoint::kCobrowse:
      return ".Cobrowse";
    case ComposeboxEntrypoint::kVoiceSearch:
      return ".VoiceSearch";
    case ComposeboxEntrypoint::kOther:
      return ".Other";
  }
}

std::string GetStringForPickerAttachmentType(
    MobileFuseboxPickerAttachmentType type) {
  switch (type) {
    case MobileFuseboxPickerAttachmentType::kDrive:
      return "Drive";
    case MobileFuseboxPickerAttachmentType::kGallery:
      return "Gallery";
    case MobileFuseboxPickerAttachmentType::kCamera:
      return "Camera";
    case MobileFuseboxPickerAttachmentType::kFile:
      return "File";
    case MobileFuseboxPickerAttachmentType::kTabs:
      return "Tabs";
  }
}

}  // namespace

@implementation ComposeboxMetricsRecorder {
  // Set of attachment button types used in the current session.
  std::set<int> _usedAttachmentButtonTypes;
  // The entrypoint associated with this metrics recorder.
  ComposeboxEntrypoint _entrypoint;
}

- (instancetype)initWithEntrypoint:(ComposeboxEntrypoint)entrypoint {
  self = [super init];
  if (self) {
    _entrypoint = entrypoint;
  }
  return self;
}

#pragma mark - Public

- (void)recordAiModeActivationSource:(AiModeActivationSource)source {
  base::UmaHistogramEnumeration("Omnibox.MobileFusebox.AiModeActivationSource",
                                source);
}

- (void)recordAiModeActivation {
  switch (_entrypoint) {
    case ComposeboxEntrypoint::kNTPAIMButton:
      [self recordAiModeActivationSource:AiModeActivationSource::kNTPButton];
      break;
    case ComposeboxEntrypoint::kNTPImageGenerationButton:
      [self recordAiModeActivationSource:AiModeActivationSource::
                                             kNTPCreateImageButton];
      break;
    case ComposeboxEntrypoint::kNTPAttachImageButton:
      [self recordAiModeActivationSource:AiModeActivationSource::
                                             kNTPGalleryButton];
      break;
    case ComposeboxEntrypoint::kNTPFakebox:
    case ComposeboxEntrypoint::kNTPPlusButton:
    case ComposeboxEntrypoint::kCobrowse:
    case ComposeboxEntrypoint::kVoiceSearch:
    case ComposeboxEntrypoint::kOther:
      // These entrypoints do not immediately activate AI Mode on start.
      break;
  }
}

- (void)recordAttachmentButtonShown:(FuseboxAttachmentButtonType)buttonType {
  base::UmaHistogramEnumeration("Omnibox.MobileFusebox.AttachmentButtonShown",
                                buttonType);
  ContextualSearchMetricsRecorder* recorder =
      self.contextualSearchMetricsRecorder;
  if (recorder) {
    recorder->RecordAttachmentButtonShown(
        ContextualSearchAttachmentButtonTypeFromFuseboxButtonType(buttonType));
  }
}

- (void)recordAttachmentButtonUsed:(FuseboxAttachmentButtonType)buttonType {
  base::UmaHistogramEnumeration("Omnibox.MobileFusebox.AttachmentButtonUsed",
                                buttonType);
  _usedAttachmentButtonTypes.insert(static_cast<int>(buttonType));
  ContextualSearchMetricsRecorder* recorder =
      self.contextualSearchMetricsRecorder;
  if (recorder) {
    recorder->RecordAttachmentButtonUsed(
        ContextualSearchAttachmentButtonTypeFromFuseboxButtonType(buttonType));
  }
}

- (void)recordDragAndDropAttempt:(ComposeboxDragAndDropType)type {
  std::string histogramName = "Omnibox.MobileFusebox.DragAndDrop";
  histogramName += GetStringForDragAndDropType(type);
  base::UmaHistogramEnumeration(histogramName, type);
}

- (void)recordAttachmentButtonsUsageInSession {
  for (int i = 0; i <= static_cast<int>(FuseboxAttachmentButtonType::kMaxValue);
       ++i) {
    FuseboxAttachmentButtonType buttonType =
        static_cast<FuseboxAttachmentButtonType>(i);
    BOOL used =
        _usedAttachmentButtonTypes.contains(static_cast<int>(buttonType));
    [self recordAttachmentButtonUsedInSession:buttonType used:used];
  }
}

- (void)recordAttachmentsMenuShown:(BOOL)shown {
  base::UmaHistogramBoolean("Omnibox.MobileFusebox.AttachmentsPopupToggled",
                            shown);
  ContextualSearchMetricsRecorder* recorder =
      self.contextualSearchMetricsRecorder;
  if (recorder) {
    recorder->RecordAttachmentsMenuToggled(shown);
  }
}

- (void)recordTabPickerTabsAttached:(NSUInteger)count {
  base::UmaHistogramCounts100("Omnibox.MobileFusebox.TabPickerTabsAttached",
                              count);
  ContextualSearchMetricsRecorder* recorder =
      self.contextualSearchMetricsRecorder;
  if (recorder) {
    recorder->RecordFilePickedCount(
        contextual_search::ContextualSearchAttachmentButtonType::kTabPicker,
        count);
  }
}

- (void)recordAutocompleteRequestTypeAtAbandon:
    (AutocompleteRequestType)requestType {
  base::UmaHistogramEnumeration(
      "Omnibox.MobileFusebox.AutocompleteRequestTypeAtAbandon", requestType);
}

- (void)recordAutocompleteRequestTypeAtNavigation:
    (AutocompleteRequestType)requestType {
  base::UmaHistogramEnumeration(
      "Omnibox.MobileFusebox.AutocompleteRequestTypeAtNavigation", requestType);
}

- (void)recordComposeboxFocusResultedInNavigation:(BOOL)navigation
                                  withAttachments:(BOOL)hasAttachments
                                      requestType:
                                          (AutocompleteRequestType)requestType {
  searchbox::FocusResultedInNavigationType type;
  if (navigation) {
    type = hasAttachments
               ? searchbox::FocusResultedInNavigationType::kNavigationWithAttachments
               : searchbox::FocusResultedInNavigationType::kNavigationNoAttachments;
  } else {
    type = hasAttachments
               ? searchbox::FocusResultedInNavigationType::
                     kNoNavigationWithAttachments
               : searchbox::FocusResultedInNavigationType::
                     kNoNavigationNoAttachments;
  }
  base::UmaHistogramEnumeration("Omnibox.FocusResultedInNavigation", type);

  std::string suffix;
  switch (requestType) {
    case AutocompleteRequestType::kSearch:
      suffix = ".Search";
      break;
    case AutocompleteRequestType::kAIMode:
      suffix = ".AIMode";
      break;
    case AutocompleteRequestType::kImageGeneration:
      suffix = ".ImageGeneration";
      break;
    case AutocompleteRequestType::kCanvas:
      suffix = ".Canvas";
      break;
    case AutocompleteRequestType::kDeepSearch:
      suffix = ".DeepSearch";
      break;
    default:
      break;
  }

  if (!suffix.empty()) {
    base::UmaHistogramEnumeration("Omnibox.FocusResultedInNavigation" + suffix,
                                  type);
  }

  std::string entrypointSuffix = GetStringForEntrypoint(_entrypoint);
  if (!entrypointSuffix.empty()) {
    base::UmaHistogramEnumeration(
        "Omnibox.FocusResultedInNavigation" + entrypointSuffix, type);
    if (!suffix.empty()) {
      base::UmaHistogramEnumeration(
          "Omnibox.FocusResultedInNavigation" + entrypointSuffix + suffix,
          type);
    }
  }
}

- (void)recordAttachCountAtSubmission:(NSUInteger)count
                              forType:(ComposeboxMetricsAttachmentType)type {
  std::string histogramName =
      "Omnibox.MobileFusebox.AttachmentCountAtSubmission.";
  histogramName += GetStringForInputItemType(type);
  base::UmaHistogramCounts100(histogramName, count);
  ContextualSearchMetricsRecorder* recorder =
      self.contextualSearchMetricsRecorder;
  if (recorder) {
    recorder->RecordAttachmentCountAtSubmission(
        MimeTypeFromMetricsAttachmentType(type), count);
  }
}

- (void)recordImagesAttached:(NSUInteger)count {
  base::UmaHistogramCounts100("Omnibox.MobileFusebox.ImagesAttached", count);
  ContextualSearchMetricsRecorder* recorder =
      self.contextualSearchMetricsRecorder;
  if (recorder) {
    recorder->RecordFilePickedCount(
        contextual_search::ContextualSearchAttachmentButtonType::kGallery,
        count);
  }
}

- (void)recordFilesAttached:(NSUInteger)count {
  base::UmaHistogramCounts100("Omnibox.MobileFusebox.FilesAttached", count);
  ContextualSearchMetricsRecorder* recorder =
      self.contextualSearchMetricsRecorder;
  if (recorder) {
    recorder->RecordFilePickedCount(
        contextual_search::ContextualSearchAttachmentButtonType::kFiles, count);
  }
}

- (void)recordDriveFilesAttached:(NSUInteger)count {
  base::UmaHistogramCounts100("Omnibox.MobileFusebox.NumDriveFilesAttached",
                              count);
  ContextualSearchMetricsRecorder* recorder =
      self.contextualSearchMetricsRecorder;
  if (recorder) {
    recorder->RecordFilePickedCount(
        contextual_search::ContextualSearchAttachmentButtonType::kDrive, count);
  }
}

- (void)recordVoiceSearchButtonUsed {
  base::RecordAction(
      base::UserMetricsAction("IOS.Omnibox.MobileFusebox.Action.VoiceSearch"));
}

- (void)recordLensSearchButtonUsed {
  base::RecordAction(
      base::UserMetricsAction("IOS.Omnibox.MobileFusebox.Action.LensSearch"));
}

- (void)recordQRScannerButtonUsed {
  base::RecordAction(
      base::UserMetricsAction("IOS.Omnibox.MobileFusebox.Action.QRScanner"));
}

- (void)recordAttachmentsMenuOpenedWithVisibleButtons:
    (std::vector<FuseboxAttachmentButtonType>)visibleButtons {
  for (FuseboxAttachmentButtonType buttonType : visibleButtons) {
    [self recordAttachmentButtonShown:buttonType];
  }
}

- (void)recordTextEditedBeforeAiMode:(BOOL)edited {
  base::UmaHistogramBoolean("Omnibox.MobileFusebox.TextEditedBeforeAiMode",
                            edited);
}

- (void)recordToolModeShown:(ComposeboxMode)tool {
  ContextualSearchMetricsRecorder* recorder =
      self.contextualSearchMetricsRecorder;
  if (recorder) {
    recorder->RecordToolModeShown(ToolModeFromComposeboxMode(tool));
  }
}

- (void)recordModelModeShown:(omnibox::ModelMode)model {
  ContextualSearchMetricsRecorder* recorder =
      self.contextualSearchMetricsRecorder;
  if (recorder) {
    recorder->RecordModelModeShown(model);
  }
}

- (void)recordToolSelected:(omnibox::ToolMode)tool {
  ContextualSearchMetricsRecorder* recorder =
      self.contextualSearchMetricsRecorder;
  if (recorder) {
    recorder->RecordToolSelected(tool);
  }
}

- (void)recordModelSelected:(omnibox::ModelMode)model {
  ContextualSearchMetricsRecorder* recorder =
      self.contextualSearchMetricsRecorder;
  if (recorder) {
    recorder->RecordModelSelected(model);
  }
}

- (void)recordPickerOutcome:(MobileFuseboxPickerOutcome)outcome
          forAttachmentType:(MobileFuseboxPickerAttachmentType)attachmentType {
  // Record unsliced total.
  base::UmaHistogramEnumeration("Omnibox.MobileFusebox.PickerOutcome", outcome);

  // Record sliced by attachment type.
  std::string attachmentStr = GetStringForPickerAttachmentType(attachmentType);
  if (!attachmentStr.empty()) {
    base::UmaHistogramEnumeration(
        "Omnibox.MobileFusebox.PickerOutcome." + attachmentStr, outcome);
  }
}

#pragma mark - Private

- (void)recordAttachmentButtonUsedInSession:
            (FuseboxAttachmentButtonType)buttonType
                                       used:(BOOL)used {
  std::string attachmentStr = GetStringForAttachmentType(buttonType);
  if (attachmentStr.empty()) {
    return;
  }

  std::string baseHistogram =
      "Omnibox.MobileFusebox.AttachmentButtonUsedInSession." + attachmentStr;
  base::UmaHistogramBoolean(baseHistogram, used);

  std::string entrypointStr = GetStringForEntrypoint(_entrypoint);
  if (!entrypointStr.empty()) {
    std::string slicedHistogram = baseHistogram + entrypointStr;
    base::UmaHistogramBoolean(slicedHistogram, used);
  }
}

@end
