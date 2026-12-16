// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_COMPOSEBOX_SHARED_METRICS_COMPOSEBOX_METRICS_RECORDER_H_
#define IOS_CHROME_BROWSER_COMPOSEBOX_SHARED_METRICS_COMPOSEBOX_METRICS_RECORDER_H_

#import <Foundation/Foundation.h>

#import <vector>

#import "ios/chrome/browser/composebox/public/composebox_entrypoint.h"
#import "ios/chrome/browser/composebox/public/composebox_mode.h"
#import "ios/chrome/browser/composebox/shared/metrics/composebox_metrics_constants.h"
#import "third_party/omnibox_proto/model_mode.pb.h"
#import "third_party/omnibox_proto/tool_mode.pb.h"

namespace contextual_search {
class ContextualSearchMetricsRecorder;
}

enum class ComposeboxEntrypoint;

// A metrics recorder object for the composebox.
@interface ComposeboxMetricsRecorder : NSObject

// Initializes the recorder with the associated entrypoint.
- (instancetype)initWithEntrypoint:(ComposeboxEntrypoint)entrypoint
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// The C++ metrics recorder to delegate to.
@property(nonatomic, assign) contextual_search::ContextualSearchMetricsRecorder*
    contextualSearchMetricsRecorder;
// Records the AI mode activation source.
- (void)recordAiModeActivationSource:(AiModeActivationSource)source;

// Records the AI mode activation source implied by the recorder's entrypoint,
// if any.
- (void)recordAiModeActivation;

// Records the type of attachment button shown.
- (void)recordAttachmentButtonShown:(FuseboxAttachmentButtonType)buttonType;

// Records the type of attachment button used.
- (void)recordAttachmentButtonUsed:(FuseboxAttachmentButtonType)buttonType;

// Records the drag and drop type used to attach content to the Composebox
// context.
- (void)recordDragAndDropAttempt:(ComposeboxDragAndDropType)type;

// Records the attachment buttons usage in the composebox session.
- (void)recordAttachmentButtonsUsageInSession;

// Records that the attachments popup was toggled.
- (void)recordAttachmentsMenuShown:(BOOL)shown;

// Records the number of tabs attached from the tab picker.
- (void)recordTabPickerTabsAttached:(NSUInteger)count;

// Records the autocomplete request type when the composebox is abandoned.
- (void)recordAutocompleteRequestTypeAtAbandon:
    (AutocompleteRequestType)requestType;

// Records the autocomplete request type when a navigation occurs.
- (void)recordAutocompleteRequestTypeAtNavigation:
    (AutocompleteRequestType)requestType;

// Records whether a composebox focus resulted in navigation and whether there
// was attachments.
- (void)recordComposeboxFocusResultedInNavigation:(BOOL)navigation
                                  withAttachments:(BOOL)hasAttachments
                                      requestType:
                                          (AutocompleteRequestType)requestType;

// Records the number of attachments of a given type at submission.
- (void)recordAttachCountAtSubmission:(NSUInteger)count
                              forType:(ComposeboxMetricsAttachmentType)type;

// Records the number of images attached.
- (void)recordImagesAttached:(NSUInteger)count;

// Records the number of files attached.
- (void)recordFilesAttached:(NSUInteger)count;

- (void)recordDriveFilesAttached:(NSUInteger)count;

- (void)recordVoiceSearchButtonUsed;
- (void)recordLensSearchButtonUsed;
- (void)recordQRScannerButtonUsed;

// Records that the attachments menu was opened with the given visible buttons.
- (void)recordAttachmentsMenuOpenedWithVisibleButtons:
    (std::vector<FuseboxAttachmentButtonType>)visibleButtons;

// Records whether the user edited the text before entering AI Mode.
- (void)recordTextEditedBeforeAiMode:(BOOL)edited;

// Records that the given tool mode option was displayed.
- (void)recordToolModeShown:(ComposeboxMode)tool;

// Records that the given `model` was displayed.
- (void)recordModelModeShown:(omnibox::ModelMode)model;

// Records the tool explicitly selected in the menu or input plate.
- (void)recordToolSelected:(omnibox::ToolMode)tool;

// Records the model explicitly selected in the menu.
- (void)recordModelSelected:(omnibox::ModelMode)model;

// Records the outcome of a picker session.
- (void)recordPickerOutcome:(MobileFuseboxPickerOutcome)outcome
          forAttachmentType:(MobileFuseboxPickerAttachmentType)attachmentType;

@end

#endif  // IOS_CHROME_BROWSER_COMPOSEBOX_SHARED_METRICS_COMPOSEBOX_METRICS_RECORDER_H_
