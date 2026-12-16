// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/shared/metrics/composebox_metrics_recorder.h"

#import "base/test/metrics/histogram_tester.h"
#import "components/contextual_search/contextual_search_metrics_recorder.h"
#import "components/omnibox/browser/searchbox_utils.h"
#import "ios/chrome/browser/composebox/public/composebox_entrypoint.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

using searchbox::FocusResultedInNavigationType;

class ComposeboxMetricsRecorderTest : public PlatformTest {
 protected:
  ComposeboxMetricsRecorderTest() {
    recorder_ = [[ComposeboxMetricsRecorder alloc]
        initWithEntrypoint:ComposeboxEntrypoint::kOther];
    cxx_recorder_ =
        std::make_unique<contextual_search::ContextualSearchMetricsRecorder>(
            contextual_search::ContextualSearchSource::kUnknown);
    recorder_.contextualSearchMetricsRecorder = cxx_recorder_.get();
  }

  ComposeboxMetricsRecorder* recorder_;
  std::unique_ptr<contextual_search::ContextualSearchMetricsRecorder>
      cxx_recorder_;
  base::HistogramTester histogram_tester_;
};

TEST_F(ComposeboxMetricsRecorderTest, AiModeActivationSource) {
  [recorder_ recordAiModeActivationSource:AiModeActivationSource::kToolMenu];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AiModeActivationSource",
      static_cast<int>(AiModeActivationSource::kToolMenu), 1);
}

// Tests that New Tab Page AI entrypoints record their corresponding
// `AiModeActivationSource` values.
TEST_F(ComposeboxMetricsRecorderTest, AiModeActivationForNtpEntrypoints) {
  ComposeboxMetricsRecorder* aim_recorder = [[ComposeboxMetricsRecorder alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kNTPAIMButton];
  [aim_recorder recordAiModeActivation];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AiModeActivationSource",
      AiModeActivationSource::kNTPButton, 1);

  ComposeboxMetricsRecorder* image_gen_recorder =
      [[ComposeboxMetricsRecorder alloc]
          initWithEntrypoint:ComposeboxEntrypoint::kNTPImageGenerationButton];
  [image_gen_recorder recordAiModeActivation];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AiModeActivationSource",
      AiModeActivationSource::kNTPCreateImageButton, 1);

  ComposeboxMetricsRecorder* attach_image_recorder =
      [[ComposeboxMetricsRecorder alloc]
          initWithEntrypoint:ComposeboxEntrypoint::kNTPAttachImageButton];
  [attach_image_recorder recordAiModeActivation];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AiModeActivationSource",
      AiModeActivationSource::kNTPGalleryButton, 1);

  histogram_tester_.ExpectTotalCount(
      "Omnibox.MobileFusebox.AiModeActivationSource", 3);
}

// Tests that non-AI Mode composebox entrypoints do not record an
// `AiModeActivationSource` on start.
TEST_F(ComposeboxMetricsRecorderTest, AiModeActivationForNonAimEntrypoints) {
  constexpr ComposeboxEntrypoint kNonAimEntrypoints[] = {
      ComposeboxEntrypoint::kNTPFakebox, ComposeboxEntrypoint::kNTPPlusButton,
      ComposeboxEntrypoint::kCobrowse, ComposeboxEntrypoint::kVoiceSearch,
      ComposeboxEntrypoint::kOther};
  for (ComposeboxEntrypoint entrypoint : kNonAimEntrypoints) {
    ComposeboxMetricsRecorder* entrypoint_recorder =
        [[ComposeboxMetricsRecorder alloc] initWithEntrypoint:entrypoint];
    [entrypoint_recorder recordAiModeActivation];
  }
  histogram_tester_.ExpectTotalCount(
      "Omnibox.MobileFusebox.AiModeActivationSource", 0);
}

TEST_F(ComposeboxMetricsRecorderTest, AttachmentButtonShown) {
  [recorder_ recordAttachmentButtonShown:FuseboxAttachmentButtonType::kCamera];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AttachmentButtonShown",
      static_cast<int>(FuseboxAttachmentButtonType::kCamera), 1);
  histogram_tester_.ExpectBucketCount(
      "ContextualSearch.AttachmentButtonShown.Unknown",
      static_cast<int>(
          contextual_search::ContextualSearchAttachmentButtonType::kCamera),
      1);
}

TEST_F(ComposeboxMetricsRecorderTest, AttachmentButtonUsed) {
  [recorder_ recordAttachmentButtonUsed:FuseboxAttachmentButtonType::kGallery];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AttachmentButtonUsed",
      static_cast<int>(FuseboxAttachmentButtonType::kGallery), 1);
  histogram_tester_.ExpectBucketCount(
      "ContextualSearch.AttachmentButtonUsed.Unknown",
      static_cast<int>(
          contextual_search::ContextualSearchAttachmentButtonType::kGallery),
      1);
}

TEST_F(ComposeboxMetricsRecorderTest, AttachmentButtonsUsageInSession) {
  // Use some buttons
  [recorder_ recordAttachmentButtonUsed:FuseboxAttachmentButtonType::kCamera];
  [recorder_ recordAttachmentButtonUsed:FuseboxAttachmentButtonType::kFiles];

  // Record session usage
  [recorder_ recordAttachmentButtonsUsageInSession];

  // We expect to have the camera and files attachments recorded as used.
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AttachmentButtonUsedInSession.Camera", true, 1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AttachmentButtonUsedInSession.Camera.Other", true,
      1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AttachmentButtonUsedInSession.Files", true, 1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AttachmentButtonUsedInSession.Files.Other", true,
      1);

  // We expect to have the Gallery button recorded as not used.
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AttachmentButtonUsedInSession.Gallery", false, 1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AttachmentButtonUsedInSession.Gallery.Other",
      false, 1);
}

TEST_F(ComposeboxMetricsRecorderTest, AttachmentsMenuShown) {
  [recorder_ recordAttachmentsMenuShown:YES];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AttachmentsPopupToggled", true, 1);
  histogram_tester_.ExpectBucketCount(
      "ContextualSearch.AttachmentsMenuToggled.Unknown", true, 1);
  [recorder_ recordAttachmentsMenuShown:NO];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AttachmentsPopupToggled", false, 1);
  histogram_tester_.ExpectBucketCount(
      "ContextualSearch.AttachmentsMenuToggled.Unknown", false, 1);
}

TEST_F(ComposeboxMetricsRecorderTest, TabPickerTabsAttached) {
  [recorder_ recordTabPickerTabsAttached:3];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.TabPickerTabsAttached", 3, 1);
  histogram_tester_.ExpectBucketCount(
      "ContextualSearch.File.PickedCount.TabPicker.Unknown", 3, 1);
}

TEST_F(ComposeboxMetricsRecorderTest, AutocompleteRequestTypeAtAbandon) {
  [recorder_
      recordAutocompleteRequestTypeAtAbandon:AutocompleteRequestType::kSearch];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AutocompleteRequestTypeAtAbandon",
      static_cast<int>(AutocompleteRequestType::kSearch), 1);
}

TEST_F(ComposeboxMetricsRecorderTest, AutocompleteRequestTypeAtNavigation) {
  [recorder_ recordAutocompleteRequestTypeAtNavigation:AutocompleteRequestType::
                                                           kAIMode];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AutocompleteRequestTypeAtNavigation",
      static_cast<int>(AutocompleteRequestType::kAIMode), 1);
}

TEST_F(ComposeboxMetricsRecorderTest, FocusResultedInNavigation) {
  [recorder_ recordComposeboxFocusResultedInNavigation:NO
                                       withAttachments:NO
                                           requestType:AutocompleteRequestType::
                                                           kSearch];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.FocusResultedInNavigation",
      static_cast<int>(
          FocusResultedInNavigationType::kNoNavigationNoAttachments),
      1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.FocusResultedInNavigation.Search",
      static_cast<int>(
          FocusResultedInNavigationType::kNoNavigationNoAttachments),
      1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.FocusResultedInNavigation.Other",
      static_cast<int>(
          FocusResultedInNavigationType::kNoNavigationNoAttachments),
      1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.FocusResultedInNavigation.Other.Search",
      static_cast<int>(
          FocusResultedInNavigationType::kNoNavigationNoAttachments),
      1);

  [recorder_ recordComposeboxFocusResultedInNavigation:YES
                                       withAttachments:NO
                                           requestType:AutocompleteRequestType::
                                                           kAIMode];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.FocusResultedInNavigation",
      static_cast<int>(FocusResultedInNavigationType::kNavigationNoAttachments),
      1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.FocusResultedInNavigation.AIMode",
      static_cast<int>(FocusResultedInNavigationType::kNavigationNoAttachments),
      1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.FocusResultedInNavigation.Other",
      static_cast<int>(FocusResultedInNavigationType::kNavigationNoAttachments),
      1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.FocusResultedInNavigation.Other.AIMode",
      static_cast<int>(FocusResultedInNavigationType::kNavigationNoAttachments),
      1);

  [recorder_ recordComposeboxFocusResultedInNavigation:NO
                                       withAttachments:YES
                                           requestType:AutocompleteRequestType::
                                                           kImageGeneration];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.FocusResultedInNavigation",
      static_cast<int>(
          FocusResultedInNavigationType::kNoNavigationWithAttachments),
      1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.FocusResultedInNavigation.ImageGeneration",
      static_cast<int>(
          FocusResultedInNavigationType::kNoNavigationWithAttachments),
      1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.FocusResultedInNavigation.Other",
      static_cast<int>(
          FocusResultedInNavigationType::kNoNavigationWithAttachments),
      1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.FocusResultedInNavigation.Other.ImageGeneration",
      static_cast<int>(
          FocusResultedInNavigationType::kNoNavigationWithAttachments),
      1);

  [recorder_ recordComposeboxFocusResultedInNavigation:YES
                                       withAttachments:YES
                                           requestType:AutocompleteRequestType::
                                                           kSearch];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.FocusResultedInNavigation",
      static_cast<int>(
          FocusResultedInNavigationType::kNavigationWithAttachments),
      1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.FocusResultedInNavigation.Other",
      static_cast<int>(
          FocusResultedInNavigationType::kNavigationWithAttachments),
      1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.FocusResultedInNavigation.Other.Search",
      static_cast<int>(
          FocusResultedInNavigationType::kNavigationWithAttachments),
      1);

  histogram_tester_.ExpectTotalCount("Omnibox.FocusResultedInNavigation", 4);
  histogram_tester_.ExpectTotalCount("Omnibox.FocusResultedInNavigation.Other",
                                     4);
}

TEST_F(ComposeboxMetricsRecorderTest, AttachmentsMenuOpenedWithVisibleButtons) {
  std::vector<FuseboxAttachmentButtonType> visibleButtons = {
      FuseboxAttachmentButtonType::kCamera,
      FuseboxAttachmentButtonType::kFiles};
  [recorder_ recordAttachmentsMenuOpenedWithVisibleButtons:visibleButtons];

  histogram_tester_.ExpectTotalCount(
      "Omnibox.MobileFusebox.AttachmentsPopupToggled", 0);
  histogram_tester_.ExpectTotalCount(
      "ContextualSearch.AttachmentsMenuToggled.Unknown", 0);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AttachmentButtonShown",
      static_cast<int>(FuseboxAttachmentButtonType::kCamera), 1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AttachmentButtonShown",
      static_cast<int>(FuseboxAttachmentButtonType::kFiles), 1);
}

TEST_F(ComposeboxMetricsRecorderTest, TextEditedBeforeAiMode) {
  [recorder_ recordTextEditedBeforeAiMode:YES];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.TextEditedBeforeAiMode", true, 1);
  [recorder_ recordTextEditedBeforeAiMode:NO];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.TextEditedBeforeAiMode", false, 1);
}

TEST_F(ComposeboxMetricsRecorderTest, ImagesAttached) {
  [recorder_ recordImagesAttached:1];
  histogram_tester_.ExpectBucketCount("Omnibox.MobileFusebox.ImagesAttached", 1,
                                      1);
  histogram_tester_.ExpectBucketCount(
      "ContextualSearch.File.PickedCount.Gallery.Unknown", 1, 1);
}

TEST_F(ComposeboxMetricsRecorderTest, FilesAttached) {
  [recorder_ recordFilesAttached:1];
  histogram_tester_.ExpectBucketCount("Omnibox.MobileFusebox.FilesAttached", 1,
                                      1);
  histogram_tester_.ExpectBucketCount(
      "ContextualSearch.File.PickedCount.Files.Unknown", 1, 1);
}

TEST_F(ComposeboxMetricsRecorderTest, AttachmentCountAtSubmission) {
  [recorder_
      recordAttachCountAtSubmission:2
                            forType:ComposeboxMetricsAttachmentType::kTab];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AttachmentCountAtSubmission.Tab", 2, 1);
  histogram_tester_.ExpectBucketCount(
      "ContextualSearch.Query.AttachmentCount.Tab.Unknown", 2, 1);

  [recorder_
      recordAttachCountAtSubmission:1
                            forType:ComposeboxMetricsAttachmentType::kImage];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AttachmentCountAtSubmission.Image", 1, 1);
  histogram_tester_.ExpectBucketCount(
      "ContextualSearch.Query.AttachmentCount.Image.Unknown", 1, 1);

  [recorder_
      recordAttachCountAtSubmission:3
                            forType:ComposeboxMetricsAttachmentType::kRawFile];
  [recorder_
      recordAttachCountAtSubmission:3
                            forType:ComposeboxMetricsAttachmentType::kRawFile];
  // PDF and raw file both write to the same `AttachmentCountAtSubmission.File`
  // bucket. 3 of each.
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AttachmentCountAtSubmission.File", 3, 2);
  histogram_tester_.ExpectBucketCount(
      "ContextualSearch.Query.AttachmentCount.Pdf.Unknown", 3, 2);
}

TEST_F(ComposeboxMetricsRecorderTest, ToolSelected) {
  [recorder_ recordToolSelected:omnibox::ToolMode::TOOL_MODE_CANVAS];
  histogram_tester_.ExpectBucketCount(
      "ContextualSearch.Tools.Selected.Unknown",
      static_cast<int>(omnibox::ToolMode::TOOL_MODE_CANVAS), 1);
}

TEST_F(ComposeboxMetricsRecorderTest, ModelSelected) {
  [recorder_ recordModelSelected:omnibox::ModelMode::MODEL_MODE_GEMINI_PRO];
  histogram_tester_.ExpectBucketCount(
      "ContextualSearch.Models.Selected.Unknown",
      static_cast<int>(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO), 1);
}

// Tests recording picker outcomes for various attachment types.
TEST_F(ComposeboxMetricsRecorderTest, PickerOutcome) {
  [recorder_ recordPickerOutcome:MobileFuseboxPickerOutcome::kAttachmentAdded
               forAttachmentType:MobileFuseboxPickerAttachmentType::kCamera];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.PickerOutcome",
      static_cast<int>(MobileFuseboxPickerOutcome::kAttachmentAdded), 1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.PickerOutcome.Camera",
      static_cast<int>(MobileFuseboxPickerOutcome::kAttachmentAdded), 1);

  [recorder_ recordPickerOutcome:MobileFuseboxPickerOutcome::kManualUserExit
               forAttachmentType:MobileFuseboxPickerAttachmentType::kGallery];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.PickerOutcome",
      static_cast<int>(MobileFuseboxPickerOutcome::kManualUserExit), 1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.PickerOutcome.Gallery",
      static_cast<int>(MobileFuseboxPickerOutcome::kManualUserExit), 1);

  [recorder_ recordPickerOutcome:MobileFuseboxPickerOutcome::kPermissionDenied
               forAttachmentType:MobileFuseboxPickerAttachmentType::kFile];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.PickerOutcome",
      static_cast<int>(MobileFuseboxPickerOutcome::kPermissionDenied), 1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.PickerOutcome.File",
      static_cast<int>(MobileFuseboxPickerOutcome::kPermissionDenied), 1);

  [recorder_ recordPickerOutcome:MobileFuseboxPickerOutcome::kLocalError
               forAttachmentType:MobileFuseboxPickerAttachmentType::kDrive];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.PickerOutcome",
      static_cast<int>(MobileFuseboxPickerOutcome::kLocalError), 1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.PickerOutcome.Drive",
      static_cast<int>(MobileFuseboxPickerOutcome::kLocalError), 1);

  [recorder_ recordPickerOutcome:MobileFuseboxPickerOutcome::kAttachmentAdded
               forAttachmentType:MobileFuseboxPickerAttachmentType::kTabs];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.PickerOutcome",
      static_cast<int>(MobileFuseboxPickerOutcome::kAttachmentAdded), 2);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.PickerOutcome.Tabs",
      static_cast<int>(MobileFuseboxPickerOutcome::kAttachmentAdded), 1);
}

// Tests that `ComposeboxEntrypoint::kVoiceSearch` records the `.VoiceSearch`
// entrypoint suffix for navigation and attachment-button session histograms.
TEST_F(ComposeboxMetricsRecorderTest, VoiceSearchEntrypoint) {
  ComposeboxMetricsRecorder* voice_recorder = [[ComposeboxMetricsRecorder alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kVoiceSearch];
  [voice_recorder
      recordComposeboxFocusResultedInNavigation:YES
                                withAttachments:NO
                                    requestType:AutocompleteRequestType::
                                                    kSearch];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.FocusResultedInNavigation",
      static_cast<int>(FocusResultedInNavigationType::kNavigationNoAttachments),
      1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.FocusResultedInNavigation.VoiceSearch",
      static_cast<int>(FocusResultedInNavigationType::kNavigationNoAttachments),
      1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.FocusResultedInNavigation.VoiceSearch.Search",
      static_cast<int>(FocusResultedInNavigationType::kNavigationNoAttachments),
      1);

  [voice_recorder
      recordAttachmentButtonUsed:FuseboxAttachmentButtonType::kCamera];
  [voice_recorder recordAttachmentButtonsUsageInSession];
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AttachmentButtonUsedInSession.Camera.VoiceSearch",
      true, 1);
  histogram_tester_.ExpectBucketCount(
      "Omnibox.MobileFusebox.AttachmentButtonUsedInSession.Gallery.VoiceSearch",
      false, 1);
}
