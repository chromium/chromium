// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_INPUT_PLATE_MEDIATOR_H_
#define IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_INPUT_PLATE_MEDIATOR_H_

#import <UIKit/UIKit.h>

#include <memory>
#include <set>
#include <vector>

#import "components/contextual_search/internal/ios/composebox_context_upload_observer_bridge.h"
#import "components/contextual_tasks/public/query_contextualizer.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_input_state_manager.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_omnibox_client_delegate.h"
#import "ios/chrome/browser/composebox/public/composebox_entrypoint.h"
#import "ios/chrome/browser/composebox/ui/composebox_input_plate_consumer.h"
#import "ios/chrome/browser/composebox/ui/composebox_input_plate_mutator.h"
#import "ios/chrome/browser/omnibox/ui/text_field_view_containing.h"
#import "ios/public/provider/chrome/browser/voice_search/voice_search_controller.h"
#import "ios/web/public/web_state_id.h"
#import "third_party/omnibox_proto/model_mode.pb.h"
#import "third_party/omnibox_proto/tool_mode.pb.h"

@class AssistantAIMMetricsRecorder;
@protocol BrowserCoordinatorCommands;
@class ComposeboxAttachmentSelection;
@class ComposeboxFocusParams;
@class CobrowseContext;
class CobrowseBrowserAgent;
@protocol ComposeboxDebuggerLogger;
@class ComposeboxMetricsRecorder;
@protocol ComposeboxURLLoader;
@protocol SceneCommands;
enum class FuseboxAttachmentButtonType;
class AimEligibilityService;
struct ComposeboxTabSelection;
class FaviconLoader;
class PersistTabContextBrowserAgent;
class PrefService;
class ProfileIOS;
class TemplateURLService;
enum class VoiceSearchEntryPoint;
class WebStateList;

namespace base {
class UnguessableToken;
}  // namespace base

namespace contextual_search {
class ContextualSearchSessionHandle;
}  // namespace contextual_search

@protocol ComposeboxInputPlateMediatorDelegate
// Reloads the composebox autocomplete suggestions.
- (void)reloadAutocompleteSuggestionsRestarting:(BOOL)restart;
// Refines the query with the given `text`.
- (void)refineWithText:(NSString*)text;
// Informs the delegate that adding an attachment failed due to limit.
- (void)showAttachmentLimitError;
// Informs the delegate that item upload has failed.
- (void)showSnackbarForItemUploadDidFail;
// Informs the delegate that input state was updated.
- (void)inputStateManagerDidUpdateUIState;
@end

// Mediator for the composebox composebox.
@interface ComposeboxInputPlateMediator
    : NSObject <ComposeboxContextUploadObserver,
                ComposeboxInputPlateMutator,
                ComposeboxInputStateManagerDelegate,
                ComposeboxOmniboxClientDelegate,
                TextFieldViewContainingHeightDelegate,
                VoiceSearchDelegate>

// The composebox input plate consumer.
@property(nonatomic, weak) id<ComposeboxInputPlateConsumer> consumer;
// The current real-time attachment selection.
@property(nonatomic, readonly)
    ComposeboxAttachmentSelection* currentAttachmentSelection;
// The current computed UI input state.
@property(nonatomic, readonly) ComposeboxUIInputState* currentUIInputState;
// The composebox URL loader.
@property(nonatomic, weak) id<ComposeboxURLLoader> URLLoader;
// The delegate for this mediator.
@property(nonatomic, weak) id<ComposeboxInputPlateMediatorDelegate> delegate;
// The metrics recorder of the composebox.
@property(nonatomic, strong) ComposeboxMetricsRecorder* metricsRecorder;
// The metrics recorder for the Assistant AIM bottom sheet session.
@property(nonatomic, strong)
    AssistantAIMMetricsRecorder* assistantMetricsRecorder;
// Delegate for logging events.
@property(nonatomic, weak) id<ComposeboxDebuggerLogger> debugLogger;
// The Voice Search entry point for the composebox microphone, which depends on
// whether a query would be sent with an attachment, AI Mode or another tool.
@property(nonatomic, readonly) VoiceSearchEntryPoint voiceSearchEntryPoint;

- (instancetype)
    initWithContextualSearchSession:
        (std::unique_ptr<contextual_search::ContextualSearchSessionHandle>)
            contextualSearchSession
                       webStateList:(WebStateList*)webStateList
                      faviconLoader:(FaviconLoader*)faviconLoader
             persistTabContextAgent:
                 (PersistTabContextBrowserAgent*)persistTabContextAgent
                        isIncognito:(BOOL)isIncognito
                 templateURLService:(TemplateURLService*)templateURLService
              aimEligibilityService:
                  (AimEligibilityService*)aimEligibilityService
                        prefService:(PrefService*)prefService
                            profile:(ProfileIOS*)profile
               cobrowseBrowserAgent:(CobrowseBrowserAgent*)cobrowseBrowserAgent
          browserCoordinatorHandler:
              (id<BrowserCoordinatorCommands>)browserCoordinatorHandler
                       sceneHandler:(id<SceneCommands>)sceneHandler
                         entrypoint:(ComposeboxEntrypoint)entrypoint;

- (void)disconnect;

// Returns whether more attachments can be added.
- (BOOL)canAddMoreAttachments;

// Returns the maximum number of attachments allowed based on the current
// composebox mode and current number of attachments.
- (NSUInteger)remainingAttachmentCapacity;

// Returns the maximum number of images allowed based on the current
// composebox mode and current number of attachments.
- (NSUInteger)remainingNumberOfImagesAllowed;

// Returns the asset IDs of all currently attached image items.
- (NSArray<NSString*>*)attachedImageAssetIDs;

// Removes the image item associated with the given `assetID`.
- (void)removeImageWithAssetID:(NSString*)assetID;

// Sends `query`, recognized by Voice Search, like text entered in the
// composebox. The resulting navigation, if any, is marked as a Voice Search
// result.
- (void)sendVoiceSearchQuery:(NSString*)query;

// Notifies the mediator that a Voice Search `transcript` was inserted into the
// omnibox for the user to edit.
- (void)notifyVoiceSearchTranscriptForEditingInserted:(NSString*)transcript;

// Notifies the mediator that a Voice Search session is starting over this
// Composebox.
- (void)notifyVoiceSearchStarting;

// Records that the plus menu opened with the given visible attachment buttons,
// and maps dynamically injected Tools and Models to metrics.
- (void)recordPlusMenuOpenedWithVisibleInternalButtons:
            (const std::vector<FuseboxAttachmentButtonType>&)
                visibleInternalButtons
                                          uiInputState:
                                              (ComposeboxUIInputState*)state;

// Unpacks and attaches all items within the selection wrapper.
- (void)updateAttachments:(ComposeboxAttachmentSelection*)attachments;

// Removes the shared tab with the given `inputItemIdentifier`.
- (void)removeSharedTabWithInputItemIdentifier:
    (const base::UnguessableToken&)inputItemIdentifier;

// Applies the focus parameters to initialize the session state.
- (void)applyFocusParams:(ComposeboxFocusParams*)params;

// Sets the active tool mode to `toolMode`.
- (void)setToolMode:(omnibox::ToolMode)toolMode;

// Selects `toolMode` in the input state manager, or toggles back to the
// entrypoint's default mode if `toolMode` is already active, recording
// associated selection metrics.
- (void)toggleToolMode:(omnibox::ToolMode)toolMode
      activationSource:(AiModeActivationSource)activationSource;

// Sets the `model` to use in queries, specifying whether the choice was caused
// by an `explicitUserAction` (e.g. picked from the menu).
- (void)setModel:(omnibox::ModelMode)model
    explicitUserAction:(BOOL)explicitUserAction;

// Processes the picked Google Drive file metadata and triggers contextual
// session upload.
- (void)processDriveFileWithIdentifier:(NSString*)identifier
                                  name:(NSString*)name
                              mimeType:(NSString*)mimeType
                                  icon:(UIImage*)icon;

// Returns the associated IDs for all currently attached tabs.
- (std::set<web::WebStateID>)allAttachedWebStateIDs;

// Returns the associated IDs for currently attached tabs from the current web
// state context. Tabs attached from different web states (not visible in the
// tab picker) will be excluded.
- (std::set<web::WebStateID>)attachedWebStateIDsInCurrentContext;

// Returns the maximum number of tab attachments allowed.
- (NSUInteger)maxTabAttachmentCount;

// Attaches the tabs from the given `selection`.
- (void)attachTabSelection:(const ComposeboxTabSelection&)selection;

@end

#endif  // IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_INPUT_PLATE_MEDIATOR_H_
