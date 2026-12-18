// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/coordinator/composebox_input_plate_mediator.h"

#import <PDFKit/PDFKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import <memory>
#import <optional>
#import <queue>
#import <set>
#import <unordered_map>
#import <unordered_set>
#import <utility>

#import "base/apple/foundation_util.h"
#import "base/auto_reset.h"
#import "base/debug/dump_without_crashing.h"
#import "base/files/file_path.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/ios/block_types.h"
#import "base/memory/ptr_util.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/ref_counted_memory.h"
#import "base/sequence_checker.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/task/bind_post_task.h"
#import "base/task/thread_pool.h"
#import "base/time/time.h"
#import "base/timer/timer.h"
#import "base/unguessable_token.h"
#import "components/contextual_search/contextual_search_context_controller.h"
#import "components/contextual_search/contextual_search_metrics_recorder.h"
#import "components/contextual_search/contextual_search_service.h"
#import "components/contextual_search/contextual_search_session_handle.h"
#import "components/contextual_search/input_state_model.h"
#import "components/contextual_search/input_state_model_routing.h"
#import "components/contextual_search/internal/ios/composebox_context_upload_observer_bridge.h"
#import "components/contextual_search/internal/ios/composebox_query_controller_ios.h"
#import "components/contextual_tasks/public/query_contextualizer.h"
#import "components/lens/contextual_input.h"
#import "components/lens/lens_bitmap_processing.h"
#import "components/lens/lens_overlay_mime_type.h"
#import "components/lens/lens_url_utils.h"
#import "components/omnibox/browser/aim_eligibility_service.h"
#import "components/omnibox/browser/lens_suggest_inputs_utils.h"
#import "components/omnibox/common/omnibox_features.h"
#import "components/omnibox/composebox/composebox_query.mojom.h"
#import "components/omnibox/composebox/contextual_search_mojom_traits.h"
#import "components/prefs/pref_service.h"
#import "components/search/search.h"
#import "components/search_engines/template_url_service.h"
#import "components/search_engines/util.h"
#import "components/signin/public/base/consent_level.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_browser_agent.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_context.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_util.h"
#import "ios/chrome/browser/cobrowse/model/ios_contextual_tasks_service_factory.h"
#import "ios/chrome/browser/cobrowse/shared/metrics/assistant_aim_metrics_constants.h"
#import "ios/chrome/browser/cobrowse/shared/metrics/assistant_aim_metrics_recorder.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_constants.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_drag_and_drop_helper.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_input_plate_mediator+testing.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_query_contextualizer_delegate_bridge.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_url_loader.h"
#import "ios/chrome/browser/composebox/debugger/composebox_debugger_logger.h"
#import "ios/chrome/browser/composebox/public/composebox_attachment_option.h"
#import "ios/chrome/browser/composebox/public/composebox_attachment_selection.h"
#import "ios/chrome/browser/composebox/public/composebox_constants.h"
#import "ios/chrome/browser/composebox/public/composebox_focus_params.h"
#import "ios/chrome/browser/composebox/public/composebox_input_plate_controls.h"
#import "ios/chrome/browser/composebox/public/features.h"
#import "ios/chrome/browser/composebox/shared/coordinator/composebox_attachment_diff.h"
#import "ios/chrome/browser/composebox/shared/coordinator/composebox_picker_drive_result.h"
#import "ios/chrome/browser/composebox/shared/coordinator/composebox_picker_image_result.h"
#import "ios/chrome/browser/composebox/shared/metrics/composebox_metrics_recorder.h"
#import "ios/chrome/browser/composebox/shared/metrics/voice_search_manual_handoff_tracker.h"
#import "ios/chrome/browser/composebox/ui/composebox_input_item.h"
#import "ios/chrome/browser/composebox/ui/composebox_input_item_collection.h"
#import "ios/chrome/browser/composebox/ui/composebox_model_item.h"
#import "ios/chrome/browser/composebox/ui/composebox_ui_input_state.h"
#import "ios/chrome/browser/favicon/model/favicon_loader.h"
#import "ios/chrome/browser/intelligence/persist_tab_context/model/persist_tab_context_browser_agent.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/default_page_context_wrapper_factory.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_config.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_factory.h"
#import "ios/chrome/browser/lens/ui_bundled/lens_availability.h"
#import "ios/chrome/browser/lens/ui_bundled/lens_entrypoint.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_tab_helper.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_util.h"
#import "ios/chrome/browser/ntp/shared/metrics/home_metrics.h"
#import "ios/chrome/browser/search_engines/model/search_engine_observer_bridge.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/url/url_util.h"
#import "ios/chrome/browser/shared/model/utils/mime_type_util.h"
#import "ios/chrome/browser/shared/model/utils/web_state_deferred_executor.h"
#import "ios/chrome/browser/shared/model/web_state_list/all_web_state_observation_forwarder.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer_bridge.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/features/system_flags.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/snapshots/model/snapshot_tab_helper.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_utils.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/browser/url_loading/model/url_loading_util.h"
#import "ios/chrome/browser/voice/model/voice_search_metrics_constants.h"
#import "ios/chrome/browser/voice/model/voice_search_navigations_tab_helper.h"
#import "ios/chrome/browser/voice/model/voice_search_url_rewriter.h"
#import "ios/chrome/common/NSString+Chromium.h"
#import "ios/chrome/common/ui/favicon/favicon_attributes.h"
#import "ios/chrome/common/ui/util/image_util.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_delegate_bridge.h"
#import "ios/web/public/web_state_observer_bridge.h"
#import "mojo/public/cpp/base/big_buffer.h"
#import "net/base/apple/url_conversions.h"
#import "net/base/url_util.h"
#import "third_party/lens_server_proto/aim_communication.pb.h"
#import "third_party/omnibox_proto/chrome_aim_entry_point.pb.h"
#import "third_party/omnibox_proto/model_config.pb.h"
#import "third_party/omnibox_proto/model_mode.pb.h"
#import "third_party/omnibox_proto/searchbox_config.pb.h"
#import "third_party/omnibox_proto/tool_config.pb.h"
#import "third_party/omnibox_proto/tool_mode.pb.h"
#import "ui/base/mojom/window_open_disposition.mojom-shared.h"
#import "ui/base/page_transition_types.h"
#import "ui/gfx/favicon_size.h"
#import "url/gurl.h"

namespace {

using HandoffDestination = VoiceSearchManualHandoffTracker::Destination;

// Returns the Voice Search manual handoff destination of a search fulfilled in
// AI Mode if `fulfills_in_aim`, or on the Search results page otherwise.
constexpr HandoffDestination SearchDestination(bool fulfills_in_aim) {
  return fulfills_in_aim ? HandoffDestination::kAIMode
                         : HandoffDestination::kSearchResultsPage;
}

// The timeout for Page Context execution.
constexpr base::TimeDelta kPageContextTimeout = base::Seconds(10);

// How long a send waits for the lazy extraction and upload of an auto-added
// tab before dropping the tab and sending without it.
constexpr base::TimeDelta kLazyTabUploadTimeout = base::Seconds(10);

// Reads data from a file URL. Runs on a background thread.
NSData* ReadDataFromURL(GURL url) {
  NSURL* ns_url = net::NSURLWithGURL(url);
  BOOL accessing = [ns_url startAccessingSecurityScopedResource];

  NSData* data = nil;
  @try {
    // Always attempt to read the data. This will work for non-scoped URLs,
    // and for scoped URLs if `accessing` is true. It will fail if `accessing`
    // is false for a scoped URL, which is the correct behavior.
    data = [NSData dataWithContentsOfURL:ns_url];
  } @finally {
    // Only stop accessing if we were successfully granted access.
    if (accessing) {
      [ns_url stopAccessingSecurityScopedResource];
    }
  }
  return data;
}

// Creates an initial ContextualInputData object using the information from the
// passed in `annotated_page_content` and `web_state`.
std::unique_ptr<lens::ContextualInputData>
CreateInputDataFromAnnotatedPageContent(
    std::unique_ptr<optimization_guide::proto::AnnotatedPageContent>
        annotated_page_content,
    web::WebState* web_state) {
  if (!annotated_page_content || !web_state) {
    return nullptr;
  }

  std::string serialized_context;
  annotated_page_content->SerializeToString(&serialized_context);

  std::vector<uint8_t> vector_data(serialized_context.begin(),
                                   serialized_context.end());

  auto input_data = std::make_unique<lens::ContextualInputData>();
  input_data->primary_content_type = lens::MimeType::kAnnotatedPageContent;
  input_data->context_input = std::vector<lens::ContextualInput>();
  input_data->context_input->push_back(lens::ContextualInput(
      std::move(vector_data), lens::MimeType::kAnnotatedPageContent));

  input_data->page_url = web_state->GetVisibleURL();
  input_data->page_title = base::UTF16ToUTF8(web_state->GetTitle());
  if (web_state->GetUniqueIdentifier().valid()) {
    input_data->tab_session_id = web_state->GetUniqueIdentifier().ToSessionID();
  }
  return input_data;
}

// Helper to map ComposeboxInputItemCollection to lens::MimeType
std::vector<lens::MimeType> MimeTypesFromCollection(
    ComposeboxInputItemCollection* items) {
  std::vector<lens::MimeType> types;
  if (!items || items.empty) {
    return types;
  }

  if (items.imagesCount > 0) {
    types.push_back(lens::MimeType::kImage);
  }
  if (items.tabsCount > 0) {
    types.push_back(lens::MimeType::kAnnotatedPageContent);
  }
  if (items.filesCount > 0) {
    types.push_back(lens::MimeType::kPdf);
  }

  return types;
}

// Returns the default image encoding options.
// TODO(crbug.com/40280872): Plumb encoding options from a central config.
lens::ImageEncodingOptions GetDefaultImageEncodingOptions() {
  lens::ImageEncodingOptions image_options;
  image_options.max_width = 1024;
  image_options.max_height = 1024;
  image_options.compression_quality = 80;
  return image_options;
}

}  // namespace

@interface ComposeboxInputPlateMediator () <
    ComposeboxInputItemCollectionDelegate,
    ComposeboxQueryContextualizerDelegate,
    CRWWebStateObserver,
    SearchEngineObserving,
    WebStateDeferredExecutorDelegate,
    WebStateListObserving>

@end

@implementation ComposeboxInputPlateMediator {
  // The ordered list of items for display.
  ComposeboxInputItemCollection* _items;
  // Whether we are awaiting attachment signals to be ready in order to show
  // suggestions. This is used during the initial focus flow to skip the
  // zero-suggest requests, to avoid flashing the suggestions.
  BOOL _awaitingAttachmentSignals;
  // Whether `-applyFocusParams:` is currently running. Used to skip suggestion
  // reloads until initial attachments have been added to `_items`.
  BOOL _isApplyingFocusParams;
  // The C++ session handle for this feature.
  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      _contextualSearchSession;
  // The observer bridge for context upload status.
  std::unique_ptr<ComposeboxContextUploadObserverBridge>
      _composeboxObserverBridge;
  // The latest computed UI input state snapshot.
  ComposeboxUIInputState* _uiInputState;
  // The web state list.
  raw_ptr<WebStateList> _webStateList;
  // The observer bridge for the WebStateList.
  std::unique_ptr<WebStateListObserverBridge> _webStateListObserver;
  // The observer bridge and forwarder for all WebStates in `_webStateList`.
  std::unique_ptr<web::WebStateObserverBridge> _webStateObserverBridge;
  std::unique_ptr<AllWebStateObservationForwarder>
      _allWebStateObservationForwarder;
  // The favicon loader.
  raw_ptr<FaviconLoader> _faviconLoader;
  // A browser agent for retrieving APC from the cache.
  raw_ptr<PersistTabContextBrowserAgent> _persistTabContextAgent;
  // A template URL service.
  raw_ptr<TemplateURLService> _templateURLService;
  // Observer for the TemplateURLService.
  std::unique_ptr<SearchEngineObserverBridge> _searchEngineObserver;
  // Service to check for AI mode eligibility.
  raw_ptr<AimEligibilityService> _aimEligibilityService;
  // The preference service.
  raw_ptr<PrefService> _prefService;
  // The profile.
  raw_ptr<ProfileIOS> _profile;
  // Browser agent to manage the cobrowse context.
  raw_ptr<CobrowseBrowserAgent> _cobrowseBrowserAgent;

  // Cached current tab favicon.
  UIImage* _currentTabFavicon;

  // Owns the in-flight page context extractions, keyed by the identifier of
  // the item whose tab is being extracted. A wrapper doesn't retain itself
  // while extracting, so erasing its entry cancels its extraction.
  std::unordered_map<base::UnguessableToken,
                     PageContextWrapper*,
                     base::UnguessableTokenHash>
      _pageContextWrappers;
  // Factory used to create `PageContextWrapper` instances.
  raw_ptr<PageContextWrapperFactory> _pageContextWrapperFactory;
  std::unordered_map<base::UnguessableToken,
                     web::WebStateID,
                     base::UnguessableTokenHash>
      _latestTabSelectionMapping;

  // Tracks WebStates that were explicitly removed by the user so they are not
  // automatically re-attached in Co-browse mode.
  std::set<web::WebStateID> _userRemovedWebStateIDs;

  // Holds a pending send callback while attachments are being extracted or
  // uploaded.
  base::OnceClosure _pendingSendCallback;

  // Identifiers of the auto-added tabs whose extraction and upload were started
  // by a send (see `-promoteAutoAddedItems`).
  std::set<base::UnguessableToken> _lazilyUploadingItemIdentifiers;

  // Drops the tabs in `_lazilyUploadingItemIdentifiers` that are still not
  // uploaded `kLazyTabUploadTimeout` after a send started waiting for them.
  base::OneShotTimer _lazyTabUploadTimer;

  // Delegate for the query contextualizer.
  std::unique_ptr<QueryContextualizerDelegateBridge>
      _queryContextualizerDelegate;
  // Orchestrator to contextualize tabs before search.
  std::unique_ptr<contextual_tasks::QueryContextualizer> _queryContextualizer;

  // Utilitary to delay execution until the web state is loaded.
  WebStateDeferredExecutor* _webStateDeferredExecutor;

  // Check that the different methods are called from the correct sequence, as
  // this class defers work via PostTask APIs.
  SEQUENCE_CHECKER(_sequenceChecker);

  // Whether the textfield is multiline or not.
  BOOL _isMultiline;
  // Whether the browser is in incognito mode.
  BOOL _isIncognito;
  // Whether the mediator is currently updating the compact mode.
  BOOL _isUpdatingCompactMode;
  // Caches whether user input is in progress.
  BOOL _userInputInProgress;
  // Caches whether the current input is a search query.
  BOOL _isSearchQuery;
  // Whether it is in compact mode.
  BOOL _compact;
  // Whether the omnibox has text inputted.
  BOOL _hasText;
  // Whether a successful navigation has started.
  BOOL _inNavigation;
  // Whether session end metrics have already been recorded.
  BOOL _sessionEndMetricsRecorded;
  // Records the outcome of a Voice Plate Stop-to-Edit or manual idle-timeout
  // handoff into this Composebox.
  VoiceSearchManualHandoffTracker _manualHandoffTracker;
  // Whether the omnibox is focused.
  BOOL _omniboxFocused;
  // Used to count the number of images added in the session.
  int _imageUploadCount;

  // The state reflecting the availbale modes and models.
  ComposeboxInputStateManager* _stateManager;
  // Handler for browser coordinator commands.
  __weak id<BrowserCoordinatorCommands> _browserCoordinatorHandler;
  // Handler for scene commands.
  __weak id<SceneCommands> _sceneHandler;
  // The entrypoint from which the composebox was invoked.
  ComposeboxEntrypoint _entrypoint;
  // The previously observed mode of the composebox.
  ComposeboxMode _previousMode;
}

- (void)setMetricsRecorder:(ComposeboxMetricsRecorder*)metricsRecorder {
  _metricsRecorder = metricsRecorder;
  _stateManager.metricsRecorder = metricsRecorder;
}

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
                         entrypoint:(ComposeboxEntrypoint)entrypoint {
  self = [super init];
  if (self) {
    _entrypoint = entrypoint;
    _pageContextWrapperFactory =
        &DefaultPageContextWrapperFactory::GetInstance();
    _browserCoordinatorHandler = browserCoordinatorHandler;
    _sceneHandler = sceneHandler;
    _prefService = prefService;
    _profile = profile;
    _cobrowseBrowserAgent = cobrowseBrowserAgent;
    _contextualSearchSession = std::move(contextualSearchSession);
    if (_contextualSearchSession) {
      if (!_contextualSearchSession->has_submitted_context()) {
        _contextualSearchSession->NotifySessionStarted();
      }
      if (_entrypoint == ComposeboxEntrypoint::kCobrowse) {
        if (contextual_search::
                ContextualSearchMetricsRecorder* metricsRecorder =
                    _contextualSearchSession->GetMetricsRecorder()) {
          metricsRecorder->UpdateContextualSearchSource(
              contextual_search::ContextualSearchSource::kContextualTasks);
        }
      }
      CHECK(_contextualSearchSession->GetController());
      _composeboxObserverBridge =
          std::make_unique<ComposeboxContextUploadObserverBridge>(
              self, _contextualSearchSession->GetController());
      [[NSNotificationCenter defaultCenter]
          addObserver:self
             selector:@selector(appDidEnterBackground:)
                 name:UIApplicationDidEnterBackgroundNotification
               object:nil];
      [[NSNotificationCenter defaultCenter]
          addObserver:self
             selector:@selector(appWillEnterForeground:)
                 name:UIApplicationWillEnterForegroundNotification
               object:nil];
    }
    _webStateList = webStateList;
    if (_entrypoint == ComposeboxEntrypoint::kCobrowse && _webStateList) {
      _webStateListObserver =
          std::make_unique<WebStateListObserverBridge>(self);
      _webStateList->AddObserver(_webStateListObserver.get());
      _webStateObserverBridge =
          std::make_unique<web::WebStateObserverBridge>(self);
      _allWebStateObservationForwarder =
          std::make_unique<AllWebStateObservationForwarder>(
              _webStateList.get(), _webStateObserverBridge.get());
    }
    _faviconLoader = faviconLoader;
    _webStateDeferredExecutor = [[WebStateDeferredExecutor alloc] init];
    _webStateDeferredExecutor.delegate = self;
    _persistTabContextAgent = persistTabContextAgent;
    _isIncognito = isIncognito;
    _templateURLService = templateURLService;
    _searchEngineObserver =
        std::make_unique<SearchEngineObserverBridge>(self, _templateURLService);
    _aimEligibilityService = aimEligibilityService;
    _items = [[ComposeboxInputItemCollection alloc] init];
    _items.delegate = self;

    signin::IdentityManager* identityManager =
        _profile ? IdentityManagerFactory::GetForProfile(_profile) : nullptr;
    _stateManager = [[ComposeboxInputStateManager alloc]
         initWithWebStateList:_webStateList
                  prefService:_prefService
        aimEligibilityService:_aimEligibilityService
              identityManager:identityManager
           templateURLService:_templateURLService
                sessionHandle:_contextualSearchSession.get()
                   entrypoint:_entrypoint
                  isIncognito:_isIncognito];
    _stateManager.delegate = self;
    _stateManager.items = _items;
    _uiInputState = [self computeUIInputState];
    _previousMode = _uiInputState.activeTool;

    contextual_tasks::ContextualTasksService* tasksService =
        IOSContextualTasksServiceFactory::GetForProfile(_profile);
    if (tasksService) {
      _queryContextualizerDelegate =
          std::make_unique<QueryContextualizerDelegateBridge>(self);
      _queryContextualizer =
          std::make_unique<contextual_tasks::QueryContextualizer>(
              tasksService, _queryContextualizerDelegate.get());
    }

    if (_entrypoint == ComposeboxEntrypoint::kCobrowse) {
      CHECK([_stateManager isEligibleToAIM])
          << "The Cobrowse entry point requires AIM eligibility. Accessing it "
             "without valid eligibility represents an illegal state.";
    }
  }
  return self;
}

- (void)disconnect {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  [self recordSessionEndMetrics];
  if (IsVoiceSearchEvolutionPhase1Enabled()) {
    _manualHandoffTracker.RecordAbandoned();
  }
  _uiInputState = nil;
  _faviconLoader = nullptr;
  _webStateDeferredExecutor = nil;
  _persistTabContextAgent = nullptr;
  _searchEngineObserver.reset();
  _templateURLService = nullptr;
  [_stateManager disconnect];
  _stateManager = nil;
  _aimEligibilityService = nullptr;
  _cobrowseBrowserAgent = nullptr;
  _lazyTabUploadTimer.Stop();
  _lazilyUploadingItemIdentifiers.clear();
  // Reset the pending send callback before `_queryContextualizer`, since
  // `_pendingSendCallback` may hold an unretained pointer to it.
  _pendingSendCallback.Reset();
  _queryContextualizer.reset();
  _queryContextualizerDelegate.reset();
  _composeboxObserverBridge.reset();
  if (_contextualSearchSession) {
    if (!_inNavigation) {
      _contextualSearchSession->NotifySessionAbandoned();
    }
    _contextualSearchSession.reset();
  }
  _inNavigation = NO;
  _allWebStateObservationForwarder.reset();
  _webStateObserverBridge.reset();
  if (_webStateList && _webStateListObserver) {
    _webStateList->RemoveObserver(_webStateListObserver.get());
    _webStateListObserver.reset();
  }
  _webStateList = nullptr;
  _items = nil;
  _latestTabSelectionMapping.clear();
  _userRemovedWebStateIDs.clear();
  _pageContextWrappers.clear();
  _URLLoader = nil;
  _consumer = nil;
  _prefService = nullptr;
  _profile = nullptr;
  [[NSNotificationCenter defaultCenter] removeObserver:self];
}

#pragma mark - Public

- (void)notifyVoiceSearchTranscriptForEditingInserted:(NSString*)transcript {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  if (!IsVoiceSearchEvolutionPhase1Enabled()) {
    return;
  }
  std::set<base::UnguessableToken> attachmentIDs;
  for (ComposeboxInputItem* item in _items.containedItems) {
    attachmentIDs.insert(item.identifier);
  }
  _manualHandoffTracker.StartHandoff(base::SysNSStringToUTF16(transcript),
                                     std::move(attachmentIDs),
                                     _stateManager.activeToolMode);
}

- (void)notifyVoiceSearchStarting {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  if (!IsVoiceSearchEvolutionPhase1Enabled()) {
    return;
  }
  // Restarting Voice Search discards the transcript handed off to Composebox.
  _manualHandoffTracker.RecordAbandoned();
}

- (void)setConsumer:(id<ComposeboxInputPlateConsumer>)consumer {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  _consumer = consumer;

  if (!_webStateList || !consumer) {
    return;
  }

  if ([self canAttachActiveTab]) {
    [self extractFaviconForCurrentTab];
  }

  [self updateUIInputState];
}

- (BOOL)canAddMoreAttachments {
  return [_stateManager canAddMoreAttachments];
}

- (NSUInteger)remainingAttachmentCapacity {
  return [_stateManager remainingAttachmentCapacity];
}

- (NSUInteger)remainingNumberOfImagesAllowed {
  return [_stateManager remainingNumberOfImagesAllowed];
}

- (NSArray<NSString*>*)attachedImageAssetIDs {
  NSMutableArray<NSString*>* assetIDs = [[NSMutableArray alloc] init];
  for (ComposeboxInputItem* item in _items.containedItems) {
    if (item.type == ComposeboxInputItemType::kComposeboxInputItemTypeImage &&
        item.assetID.length > 0) {
      [assetIDs addObject:item.assetID];
    }
  }
  return [assetIDs copy];
}

- (void)removeImageWithAssetID:(NSString*)assetID {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  if (!assetID.length) {
    return;
  }
  for (ComposeboxInputItem* item in [_items.containedItems copy]) {
    if (item.type == ComposeboxInputItemType::kComposeboxInputItemTypeImage &&
        [item.assetID isEqualToString:assetID]) {
      [self removeItem:item];
      break;
    }
  }
}

- (ComposeboxAttachmentSelection*)currentAttachmentSelection {
  std::set<web::WebStateID> tabIDs;
  NSMutableArray<ComposeboxPickerImageResult*>* images =
      [[NSMutableArray alloc] init];
  NSMutableArray<NSURL*>* files = [[NSMutableArray alloc] init];
  NSMutableArray<ComposeboxPickerDriveResult*>* driveItems =
      [[NSMutableArray alloc] init];

  for (ComposeboxInputItem* item in _items.containedItems) {
    switch (item.type) {
      case ComposeboxInputItemType::kComposeboxInputItemTypeTab: {
        auto it = _latestTabSelectionMapping.find(item.identifier);
        // Only preselect the tab if its current URL still matches the attached
        // item. If the tab navigated to a new URL, it should not appear as
        // already selected in the tab picker.
        if (it != _latestTabSelectionMapping.end() &&
            [self isItem:item equivalentToCurrentURLOfWebStateID:it->second]) {
          tabIDs.insert(it->second);
        }
        break;
      }
      case ComposeboxInputItemType::kComposeboxInputItemTypeImage: {
        if (item.imageProvider) {
          ComposeboxPickerImageResult* result =
              [[ComposeboxPickerImageResult alloc]
                  initWithImageProvider:item.imageProvider
                                assetID:item.assetID
                                 source:item.source];
          [images addObject:result];
        }
        break;
      }
      case ComposeboxInputItemType::kComposeboxInputItemTypePDF:
      case ComposeboxInputItemType::kComposeboxInputItemTypeRawFile: {
        if (item.fileURL) {
          [files addObject:item.fileURL];
        }
        break;
      }
      case ComposeboxInputItemType::kComposeboxInputItemTypeDrive: {
        ComposeboxPickerDriveResult* result =
            [[ComposeboxPickerDriveResult alloc] init];
        result.identifier = item.driveIdentifier;
        result.fileName = item.title;
        result.mimeType = item.driveMimeType;
        result.icon = item.leadingIconImage;
        [driveItems addObject:result];
        break;
      }
    }
  }

  return [[ComposeboxAttachmentSelection alloc]
      initWithTabSelection:ComposeboxTabSelection{.selected_ids =
                                                      std::move(tabIDs)}
                    images:images
                     files:files
                driveItems:driveItems];
}

- (void)updateAttachments:(ComposeboxAttachmentSelection*)attachments {
  if (!attachments) {
    return;
  }

  if (attachments.images) {
    NSMutableSet<NSString*>* newAssetIDs = [[NSMutableSet alloc] init];
    for (ComposeboxPickerImageResult* item in attachments.images) {
      if (item.assetID.length > 0) {
        [newAssetIDs addObject:item.assetID];
      }
    }

    for (ComposeboxInputItem* item in [_items.containedItems copy]) {
      if (item.type == ComposeboxInputItemType::kComposeboxInputItemTypeImage &&
          item.assetID.length > 0 &&
          ![newAssetIDs containsObject:item.assetID]) {
        [self removeItem:item];
      }
    }

    for (ComposeboxPickerImageResult* item in attachments.images) {
      [self processImageItemProvider:item.imageProvider
                             assetID:item.assetID
                              source:item.source
                          completion:nil];
    }
  }

  for (NSURL* url in attachments.files) {
    BOOL accessing = [url startAccessingSecurityScopedResource];
    auto stopAccessScopedResourcesIfNeeded = ^{
      if (accessing) {
        [url stopAccessingSecurityScopedResource];
      }
    };

    UTType* contentType = nil;
    if (![url getResourceValue:&contentType
                        forKey:NSURLContentTypeKey
                         error:nil]) {
      [self.delegate showSnackbarForItemUploadDidFail];
      stopAccessScopedResourcesIfNeeded();
      continue;
    }

    if ([contentType conformsToType:UTTypeImage]) {
      NSItemProvider* provider =
          [[NSItemProvider alloc] initWithContentsOfURL:url];
      [self processImageItemProvider:provider
                             assetID:url.absoluteString
                              source:ComposeboxInputItemSource::kFilePicker
                          completion:stopAccessScopedResourcesIfNeeded];
      continue;
    }

    BOOL isPDF = [contentType conformsToType:UTTypePDF];
    [self processFileURL:net::GURLWithNSURL(url)
                   isPDF:isPDF
              completion:stopAccessScopedResourcesIfNeeded];
  }
  for (ComposeboxPickerDriveResult* driveItem in attachments.driveItems) {
    [self processDriveFileWithIdentifier:driveItem.identifier
                                    name:driveItem.fileName
                                mimeType:driveItem.mimeType
                                    icon:driveItem.icon];
  }

  // TODO(crbug.com/512774045): update attachment is called in both embedded an
  // focus flow. Verify metrics recording in both flows.
  [self attachTabSelection:attachments.tabSelection];
}

- (void)removeSharedTabWithInputItemIdentifier:
    (const base::UnguessableToken&)inputItemIdentifier {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  ComposeboxInputItem* item = [_items itemForIdentifier:inputItemIdentifier];
  if (item) {
    [self removeItem:item];
  }
}

- (ComposeboxUIInputState*)currentUIInputState {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  return _uiInputState;
}

// Computes a fresh UI input state snapshot from `_stateManager`.
- (ComposeboxUIInputState*)computeUIInputState {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  return [_stateManager
      computeUIInputStateWithFavicon:_currentTabFavicon
                 attachedWebStateIDs:[self
                                         attachedWebStateIDsInCurrentContext]];
}

- (void)applyFocusParams:(ComposeboxFocusParams*)params {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  if (!params) {
    return;
  }

  base::AutoReset<BOOL> applyingFocusParams(&_isApplyingFocusParams, YES);

  if ([params hasInitialAttachments]) {
    _awaitingAttachmentSignals = YES;
  }

  [self setToolMode:params.toolMode];

  if (params.modelMode != omnibox::ModelMode::MODEL_MODE_UNSPECIFIED) {
    [self setModel:params.modelMode explicitUserAction:YES];
  }

  if (params.attachmentList) {
    [self updateAttachments:params.attachmentList];
  }

  if (params.attachedTabItems.count > 0) {
    [self restoreTransferredTabItems:params.attachedTabItems];
  }

  [self updateAwaitingAttachmentSignalsState];
}

- (void)setToolMode:(omnibox::ToolMode)toolMode {
  [_stateManager setActiveToolMode:toolMode];
}

- (void)toggleToolMode:(omnibox::ToolMode)toolMode
      activationSource:(AiModeActivationSource)activationSource {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  // Tapping the active tool again deselects it.
  BOOL deselectsActiveTool = _stateManager.activeToolMode == toolMode;
  [_stateManager toggleToolMode:toolMode activationSource:activationSource];
  // With dynamic AIM fulfillment, reloads the suggestions now that the
  // deselected tool is cleared, so they stop showing that tool's suggestions
  // (e.g. Create Images suggestions).
  if (deselectsActiveTool && [self isDynamicAIMFulfillmentEnabled]) {
    [self reloadSuggestions];
  }
}

- (void)setModel:(omnibox::ModelMode)model
    explicitUserAction:(BOOL)explicitUserAction {
  [_stateManager setActiveModel:model explicitUserAction:explicitUserAction];
}

- (std::set<web::WebStateID>)allAttachedWebStateIDs {
  std::set<web::WebStateID> webStateIDs =
      [self attachedWebStateIDsInCurrentContext];
  for (ComposeboxInputItem* item in _items.containedItems) {
    web::WebStateID webStateID = _latestTabSelectionMapping[item.identifier];

    if (!webStateID.valid()) {
      continue;
    }

    WebStateSearchCriteria searchCriteria{
        .identifier = webStateID,
        .pinned_state = WebStateSearchCriteria::PinnedState::kAny,
    };

    // Include web state IDs of tabs added to composebox context from other
    // browser windows (not present in `_webStateList`).
    if (!_webStateList ||
        GetWebStateIndex(_webStateList.get(), searchCriteria) ==
            WebStateList::kInvalidIndex) {
      webStateIDs.insert(webStateID);
    }
  }
  return webStateIDs;
}

- (std::set<web::WebStateID>)attachedWebStateIDsInCurrentContext {
  std::set<web::WebStateID> webStateIDs;
  for (ComposeboxInputItem* item in _items.containedItems) {
    web::WebStateID webStateID = _latestTabSelectionMapping[item.identifier];
    if ([self isItem:item equivalentToCurrentURLOfWebStateID:webStateID]) {
      webStateIDs.insert(webStateID);
    }
  }
  return webStateIDs;
}

- (NSUInteger)maxTabAttachmentCount {
  return [_stateManager maxTabAttachmentCount];
}

- (void)attachTabSelection:(const ComposeboxTabSelection&)selection {
  [self attachSelectedTabsWithWebStateIDs:selection.selected_ids
                        cachedWebStateIDs:selection.cached_ids
                     fromExternalWebState:nullptr
                                   source:ComposeboxInputItemSource::kTabPicker
                                autoAdded:NO];
}

#pragma mark - ComposeboxInputPlateMutator

// Removes an item from the collection.
- (void)removeItem:(ComposeboxInputItem*)item {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  if (item.type == ComposeboxInputItemType::kComposeboxInputItemTypeTab) {
    if (item.isAutoAdded) {
      [self.assistantMetricsRecorder recordAutoAddedTabRemoved];
    }
    web::WebStateID webStateID = _latestTabSelectionMapping[item.identifier];
    if ([self isItem:item equivalentToCurrentURLOfWebStateID:webStateID]) {
      _userRemovedWebStateIDs.insert(webStateID);
    }
  }
  [self removeItemFromSession:item];
  [self removeItemFromUI:item];
}

- (void)sendText:(NSString*)text {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  [self sendText:text additionalParams:{}];
}

- (void)sendText:(NSString*)text
    additionalParams:(std::map<std::string, std::string>)additionalParams {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  [self sendText:text
      additionalParams:std::move(additionalParams)
       fromVoiceSearch:NO];
}

- (void)sendVoiceSearchQuery:(NSString*)query {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  [self sendText:query additionalParams:{} fromVoiceSearch:YES];
}

- (VoiceSearchEntryPoint)voiceSearchEntryPoint {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  return [self isRegularSearchWithoutContext]
             ? VoiceSearchEntryPoint::kComposebox
             : VoiceSearchEntryPoint::kComposeboxWithContext;
}

// Returns whether a query would be a regular search, without an attachment,
// AI Mode or another tool.
- (BOOL)isRegularSearchWithoutContext {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  return _uiInputState.activeTool == ComposeboxMode::kRegularSearch &&
         (!_items || _items.empty);
}

// Sends `text` with `additionalParams`. `fromVoiceSearch` indicates whether
// `text` was recognized by Voice Search.
- (void)sendText:(NSString*)text
    additionalParams:(std::map<std::string, std::string>)additionalParams
     fromVoiceSearch:(BOOL)fromVoiceSearch {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  // If the session is null, or if this is a regular search with no attachments,
  // the contextual session is bypassed and a standard search URL is generated.
  if (!_contextualSearchSession || [self isRegularSearchWithoutContext]) {
    if (_templateURLService) {
      [self recordFulfillmentDestinationIsAIM:NO];
      GURL URL = GetDefaultSearchURLForSearchTerms(_templateURLService,
                                                   [text cr_UTF16String]);
      [self didCreateSearchURL:URL fromVoiceSearch:fromVoiceSearch];
    }
    return;
  }

  // Once the user submits a contextual query, promote any auto-added tab (and
  // start its deferred extraction and upload) before checking for pending
  // attachments, and so active-tab or focus updates during the wait do not
  // remove it via `-removeAutoAddedItems`.
  [self promoteAutoAddedItems];

  using SearchUrlType =
      contextual_search::ContextualSearchContextController::SearchUrlType;
  SearchUrlType searchURLType;
  if ([self isDynamicAIMFulfillmentEnabled]) {
    // The query goes where `InputStateModel` routed it (AI Mode or the Search
    // results page), unless the suggestion's params ask for AI Mode.
    contextual_search::FulfillmentDecision decision =
        contextual_search::ResolveSubmitFulfillment(
            [_stateManager fulfillmentDecision], std::move(additionalParams));
    additionalParams = std::move(decision.url_params);
    searchURLType = decision.will_fulfill_in_aim ? SearchUrlType::kAim
                                                 : SearchUrlType::kSrp;
  } else {
    auto advancedToolsParams = [_stateManager additionalQueryParams];
    additionalParams.insert(advancedToolsParams.begin(),
                            advancedToolsParams.end());
    searchURLType = _uiInputState.activeTool == ComposeboxMode::kRegularSearch
                        ? SearchUrlType::kStandard
                        : SearchUrlType::kAim;
  }

  std::unique_ptr<ComposeboxQueryController::CreateSearchUrlRequestInfo>
      search_url_request_info = std::make_unique<
          ComposeboxQueryController::CreateSearchUrlRequestInfo>();
  search_url_request_info->search_url_type = searchURLType;
  search_url_request_info->query_text = base::SysNSStringToUTF8(text);
  search_url_request_info->query_start_time = base::Time::Now();
  search_url_request_info->aim_entry_point =
      [self shouldInvokeAssistantForAIMQuery]
          ? omnibox::IOS_CHROME_COBROWSE_OMNIBOX_TAB_SEARCH
          : omnibox::IOS_CHROME_FUSEBOX_ENTRY_POINT;
  search_url_request_info->additional_params = additionalParams;

  __weak __typeof(self) weakSelf = self;
  BOOL isAIM = searchURLType == SearchUrlType::kAim;
  auto callback =
      base::BindPostTaskToCurrentDefault(base::BindOnce(^(GURL URL) {
        [weakSelf recordFulfillmentDestinationIsAIM:isAIM];
        [weakSelf didCreateSearchURL:URL fromVoiceSearch:fromVoiceSearch];
      }));

  auto createSearchUrlCallback = base::BindOnce(
      &contextual_search::ContextualSearchSessionHandle::CreateSearchUrl,
      _contextualSearchSession->AsWeakPtr(), std::move(search_url_request_info),
      std::move(callback));

  base::OnceClosure sendTextClosure;
  if (_queryContextualizer) {
    contextual_tasks::QueryContextualizer::ContextualizeParams params;
    params.task_id = std::nullopt;
    params.query_text = base::SysNSStringToUTF8(text);
    params.on_ineligible_callback = base::DoNothing();
    params.on_processed_callback = base::DoNothing();
    params.complete_callback = base::BindOnce(
        [](base::OnceClosure closure,
           base::WeakPtr<contextual_search::ContextualSearchSessionHandle>
               ignored_handle) { std::move(closure).Run(); },
        std::move(createSearchUrlCallback));
    params.enable_smart_tab_selection = false;
    sendTextClosure = base::BindOnce(
        &contextual_tasks::QueryContextualizer::Contextualize,
        base::Unretained(_queryContextualizer.get()), std::move(params));
  } else {
    sendTextClosure = std::move(createSearchUrlCallback);
  }

  [self runOrWaitForPendingAttachments:std::move(sendTextClosure)];
}

- (void)processTab:(web::WebState*)webState
        webStateID:(web::WebStateID)webStateID {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  CHECK(webState);
  std::set<web::WebStateID> tabs = [self allAttachedWebStateIDs];
  tabs.insert(webStateID);
  [self
      attachSelectedTabsWithWebStateIDs:tabs
                      cachedWebStateIDs:tabs
                   fromExternalWebState:(_webStateList->GetIndexOfWebState(
                                             webState) ==
                                         WebStateList::kInvalidIndex)
                                            ? webState
                                            : nullptr
                                 source:ComposeboxInputItemSource::kDragAndDrop
                              autoAdded:NO];
}

- (void)processText:(NSString*)text {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  [self.delegate refineWithText:text];
}

- (void)processFileURL:(GURL)fileURL isPDF:(BOOL)isPDF {
  [self processFileURL:fileURL isPDF:isPDF completion:nil];
}

- (void)processFileURL:(GURL)fileURL
                 isPDF:(BOOL)isPDF
            completion:(void (^)(void))completion {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  NSString* assetID = base::SysUTF8ToNSString(fileURL.spec());
  if ([_items assetAlreadyLoaded:assetID]) {
    if (completion) {
      completion();
    }
    return;
  }

  // Check file size.
  NSURL* nsURL = net::NSURLWithGURL(fileURL);
  NSError* error = nil;
  NSNumber* fileSize =
      [[nsURL resourceValuesForKeys:@[ NSURLFileSizeKey ]
                              error:&error] objectForKey:NSURLFileSizeKey];
  BOOL failedToGetFileSize = error != nil || fileSize == nil;
  if (failedToGetFileSize ||
      [fileSize unsignedLongLongValue] > kMaxFileAttachmentSize) {
    [self.delegate showSnackbarForItemUploadDidFail];
    if (completion) {
      completion();
    }
    return;
  }

  ComposeboxInputItemType itemType =
      isPDF ? ComposeboxInputItemType::kComposeboxInputItemTypePDF
            : ComposeboxInputItemType::kComposeboxInputItemTypeRawFile;

  ComposeboxInputItem* item = [[ComposeboxInputItem alloc]
      initWithComposeboxInputItemType:itemType
                              assetID:assetID
                               source:ComposeboxInputItemSource::kFilePicker];
  item.title = base::SysUTF8ToNSString(fileURL.ExtractFileName());
  [self addItem:item];
  item.fileURL = nsURL;
  base::UnguessableToken identifier = item.identifier;

  // Read the data in the background then call `onDataReadForItem`.
  __weak __typeof(self) weakSelf = self;
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&ReadDataFromURL, fileURL),
      base::BindOnce(^(NSData* data) {
        [weakSelf onDataReadForItemWithIdentifier:identifier
                                          fromURL:fileURL
                                         withData:data];
        if (completion) {
          completion();
        }
      }));
}

- (void)processFileItemProvider:(NSItemProvider*)itemProvider
                          isPDF:(BOOL)isPDF {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  if (!_items) {
    return;
  }

  __weak __typeof(self) weakSelf = self;
  LoadComposeboxDroppedFile(
      itemProvider, isPDF,
      base::BindOnce(^(ComposeboxDroppedFileResult result) {
        [weakSelf didReadDroppedFile:std::move(result) isPDF:isPDF];
      }));
}

- (void)processImageItemProvider:(NSItemProvider*)itemProvider
                         assetID:(NSString*)assetID
                          source:(ComposeboxInputItemSource)source {
  [self processImageItemProvider:itemProvider
                         assetID:assetID
                          source:source
                      completion:nil];
}

- (void)processImageItemProvider:(NSItemProvider*)itemProvider
                         assetID:(NSString*)assetID
                          source:(ComposeboxInputItemSource)source
                      completion:(void (^)(void))completion {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);

  BOOL unableToLoadUIImage =
      ![itemProvider canLoadObjectOfClass:[UIImage class]];

  BOOL assetAlreadyLoaded = NO;
  if (assetID.length > 0) {
    assetAlreadyLoaded = [_items assetAlreadyLoaded:assetID];
  } else if (itemProvider) {
    for (ComposeboxInputItem* item in _items.containedItems) {
      if (item.imageProvider == itemProvider) {
        assetAlreadyLoaded = YES;
        break;
      }
    }
  }

  if (unableToLoadUIImage || assetAlreadyLoaded) {
    if (completion) {
      completion();
    }
    return;
  }

  ComposeboxInputItem* item = [[ComposeboxInputItem alloc]
      initWithComposeboxInputItemType:ComposeboxInputItemType::
                                          kComposeboxInputItemTypeImage
                              assetID:assetID
                               source:source];
  item.title = itemProvider.suggestedName;
  item.uploadIndex = _imageUploadCount++;
  [self addItem:item];
  item.imageProvider = itemProvider;
  __block base::UnguessableToken identifier = item.identifier;

  __block int requiredNumberOfLoads = 2;
  __weak __typeof(self) weakSelf = self;
  // Load the preview image.
  [itemProvider
      loadPreviewImageWithOptions:nil
                completionHandler:^(UIImage* previewImage, NSError* error) {
                  dispatch_async(dispatch_get_main_queue(), ^{
                    [weakSelf didLoadPreviewImage:previewImage
                            forItemWithIdentifier:identifier];
                    requiredNumberOfLoads--;
                    if (requiredNumberOfLoads == 0 && completion) {
                      completion();
                    }
                  });
                }];

  // Concurrently load the full image.
  [itemProvider
      loadDataRepresentationForTypeIdentifier:UTTypeImage.identifier
                            completionHandler:^(NSData* data, NSError* error) {
                              dispatch_async(dispatch_get_main_queue(), ^{
                                [weakSelf didLoadFullImage:data
                                     forItemWithIdentifier:identifier];
                                requiredNumberOfLoads--;
                                if (requiredNumberOfLoads == 0 && completion) {
                                  completion();
                                }
                              });
                            }];
}

- (void)setOmniboxFocused:(bool)focused {
  if (_omniboxFocused == focused) {
    return;
  }
  _omniboxFocused = focused;
  [self requestUIRefresh];

  if (_omniboxFocused && _entrypoint == ComposeboxEntrypoint::kCobrowse) {
    [self updateAutoAttachedCurrentTabIfNeeded];
  }
}

- (void)recordPlusMenuOpenedWithVisibleInternalButtons:
            (const std::vector<FuseboxAttachmentButtonType>&)
                visibleInternalButtons
                                          uiInputState:
                                              (ComposeboxUIInputState*)state {
  ComposeboxMetricsRecorder* metricsRecorder = self.metricsRecorder;
  [metricsRecorder recordAttachmentsMenuShown:YES];
  [metricsRecorder
      recordAttachmentsMenuOpenedWithVisibleButtons:visibleInternalButtons];

  for (const auto& tool : state.allowedTools) {
    [metricsRecorder recordToolModeShown:tool];
  }

  for (ComposeboxModelItem* modelItem in state.modelItems) {
    [metricsRecorder recordModelModeShown:modelItem.modelMode];
  }
}

- (void)requestUIRefresh {
  [self commitUIUpdates];
}

#pragma mark - ComposeboxContextUploadObserver

- (void)onContextUploadStatusChanged:(const base::UnguessableToken&)contextToken
                            mimeType:(lens::MimeType)mimeType
                 contextUploadStatus:
                     (contextual_search::ContextUploadStatus)contextUploadStatus
                           errorType:
                               (const std::optional<
                                   contextual_search::ContextUploadErrorType>&)
                                   errorType {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  ComposeboxInputItem* item = [_items itemForServerToken:contextToken];

  if (!item) {
    return;
  }

  switch (contextUploadStatus) {
    case contextual_search::ContextUploadStatus::kUploadSuccessful:
      [self setState:ComposeboxInputItemState::kLoaded onItem:item];
      break;
    case contextual_search::ContextUploadStatus::kUploadFailed:
    case contextual_search::ContextUploadStatus::kValidationFailed:
    case contextual_search::ContextUploadStatus::kUploadExpired:
      [self handleFailedAttachment:item.identifier];
      return;
    case contextual_search::ContextUploadStatus::kProcessingSuggestSignalsReady:
      // Signals are ready, we are no longer waiting.
      _awaitingAttachmentSignals = NO;
      // The signals can be ready as soon as the upload starts, before the
      // context change is notified, so notifies it first for the reloaded
      // suggestions to see the attachment.
      [self notifyContextChanged];
      [self reloadSuggestions];
      break;
    case contextual_search::ContextUploadStatus::kNotUploaded:
    case contextual_search::ContextUploadStatus::kProcessing:
    case contextual_search::ContextUploadStatus::kUploadStarted:
    case contextual_search::ContextUploadStatus::kUploadReplaced:
      // No-op, as the state is already `Uploading`.
      return;
  }

  [self.consumer updateState:item.state forItemWithIdentifier:item.identifier];
}

#pragma mark - NSNotification

- (void)appDidEnterBackground:(NSNotification*)notification {
  if (_contextualSearchSession) {
    _contextualSearchSession->SetIsBackgrounded(true);
  }
}

- (void)appWillEnterForeground:(NSNotification*)notification {
  if (_contextualSearchSession) {
    _contextualSearchSession->SetIsBackgrounded(false);
  }
}

#pragma mark - Private

// Removes `item`'s uploaded file token from `_contextualSearchSession`, if
// any, and clears `item.serverToken`. Must be called before
// `-removeItemFromUI:`, as removing `item` from `_items` can synchronously
// dispatch a pending query.
- (void)removeItemFromSession:(ComposeboxInputItem*)item {
  if (!item || item.serverToken.is_empty()) {
    return;
  }
  if (_contextualSearchSession) {
    _contextualSearchSession->DeleteFile(item.serverToken);
  }
  item.serverToken = base::UnguessableToken();
}

// Internal helper to remove an item from the UI collection and tracking maps
// without marking it as explicitly user-removed.
- (void)removeItemFromUI:(ComposeboxInputItem*)item {
  // `item` can be nil if an asynchronous operation finishes after the item has
  // already been deleted by the user or closed. Early return to prevent null
  // pointer dereferencing or double deletion.
  if (!item) {
    return;
  }

  // Cancels the page context extraction of the item's tab, if in flight.
  _pageContextWrappers.erase(item.identifier);
  _latestTabSelectionMapping.erase(item.identifier);

  [self.debugLogger
      logEvent:[ComposeboxDebuggerEvent
                   queryAttachmentEvent:composebox_debugger::event::
                                            QueryAttachment::kRemoved
                               withType:[self attachmentEventTypeForItem:item]
                                  title:[self
                                            attachmentEventTitleForItem:item]]];

  // Callers must update `_contextualSearchSession` (via
  // `-removeItemFromSession:` or `OnTabClosedOrNavigated()`) and clear
  // `item.serverToken` before removing `item`, as
  // `-composeboxInputItemCollectionDidUpdateItems:` can synchronously send a
  // pending query.
  CHECK(!_contextualSearchSession || item.serverToken.is_empty());

  [_items removeItem:item];

  // Notifies the context change first, so the reloaded suggestions see the
  // input state without the item (e.g. Create Images without an image).
  [self notifyContextChanged];

  if (_contextualSearchSession) {
    [self reloadSuggestions];
  }
}

// Returns whether `item`'s URL is equivalent to the current visible URL of the
// WebState matching `webStateID` in `_webStateList` (for example, ignoring URL
// fragments).
- (BOOL)isItem:(ComposeboxInputItem*)item
    equivalentToCurrentURLOfWebStateID:(web::WebStateID)webStateID {
  if (!item || !webStateID.valid() || !_webStateList) {
    return NO;
  }
  WebStateSearchCriteria searchCriteria{
      .identifier = webStateID,
      .pinned_state = WebStateSearchCriteria::PinnedState::kAny,
  };
  int index = GetWebStateIndex(_webStateList.get(), searchCriteria);
  if (index == WebStateList::kInvalidIndex) {
    return NO;
  }
  web::WebState* webState = _webStateList->GetWebStateAt(index);
  if (!webState) {
    return NO;
  }
  const GURL& currentURL = webState->GetVisibleURL();
  if (item.tabURL.is_empty() && currentURL.is_empty()) {
    return YES;
  }
  if (_contextualSearchSession) {
    return _contextualSearchSession->AreUrlsEquivalent(
        item.tabURL, base::SysNSStringToUTF8(item.title), currentURL,
        base::UTF16ToUTF8(webState->GetTitle()));
  }
  return item.tabURL.GetWithoutRef() == currentURL.GetWithoutRef();
}

// Removes input items matching the deselected WebState IDs.
- (void)removeDeselectedIDs:(std::set<web::WebStateID>)deselectedIDs {
  for (const web::WebStateID& webStateID : deselectedIDs) {
    if (webStateID.valid()) {
      _userRemovedWebStateIDs.insert(webStateID);
    }
  }
  NSArray<ComposeboxInputItem*>* items = [_items.containedItems copy];
  for (ComposeboxInputItem* item in items) {
    web::WebStateID webStateID = _latestTabSelectionMapping[item.identifier];
    if (!deselectedIDs.contains(webStateID)) {
      continue;
    }
    if (![self isItem:item equivalentToCurrentURLOfWebStateID:webStateID]) {
      continue;
    }
    [self removeItem:item];
  }
}

// Notifies `_contextualSearchSession` and removes all UI items associated with
// a detached `detachedWebState`.
- (void)handleDetachedWebState:(web::WebState*)detachedWebState {
  if (!detachedWebState) {
    return;
  }
  web::WebStateID detachedID = detachedWebState->GetUniqueIdentifier();
  _userRemovedWebStateIDs.erase(detachedID);
  // Pass `std::nullopt` for `current_url` so the session treats this as a tab
  // closure rather than a same-URL navigation.
  if (_contextualSearchSession && detachedID.valid()) {
    _contextualSearchSession->OnTabClosedOrNavigated(
        detachedID.ToSessionID(), /*current_url=*/std::nullopt,
        /*current_title=*/std::nullopt);
  }
  for (ComposeboxInputItem* item in [_items.containedItems copy]) {
    if (_latestTabSelectionMapping[item.identifier] == detachedID) {
      item.serverToken = base::UnguessableToken();
      [self removeItemFromUI:item];
    }
  }
}

// Notifies `_contextualSearchSession` and removes stale items associated with
// `webState` after a committed cross-document navigation.
- (void)handleNavigatedWebState:(web::WebState*)webState {
  if (!webState) {
    return;
  }
  web::WebStateID webStateID = webState->GetUniqueIdentifier();
  _userRemovedWebStateIDs.erase(webStateID);
  // Pass `webState->GetVisibleURL()` (non-`std::nullopt`) so the session treats
  // this as a navigation, expiring prior non-equivalent URLs while retaining
  // equivalent ones.
  if (_contextualSearchSession && webStateID.valid()) {
    _contextualSearchSession->OnTabClosedOrNavigated(
        webStateID.ToSessionID(), webState->GetVisibleURL(),
        base::UTF16ToUTF8(webState->GetTitle()));
  }
  // Keep items whose URL is equivalent to `webState`'s new URL, matching
  // `OnTabClosedOrNavigated()` retaining them in the session and preventing
  // `-updateAutoAttachedCurrentTab` from adding a duplicate.
  // TODO(crbug.com/574434041): Drive UI item removal from
  // `OnTabClosedOrNavigated()` / `TabContextState` instead of mirroring its
  // URL-equivalence check in the mediator.
  for (ComposeboxInputItem* item in [_items.containedItems copy]) {
    if (_latestTabSelectionMapping[item.identifier] == webStateID &&
        ![self isItem:item equivalentToCurrentURLOfWebStateID:webStateID]) {
      item.serverToken = base::UnguessableToken();
      [self removeItemFromUI:item];
    }
  }
}

// Creates an input item for the given `webState` and adds it to the items list.
// Returns the identifier of the created item.
- (base::UnguessableToken)createInputItemForWebState:(web::WebState*)webState
                                              source:(ComposeboxInputItemSource)
                                                         source {
  ComposeboxInputItem* item = [[ComposeboxInputItem alloc]
      initWithComposeboxInputItemType:ComposeboxInputItemType::
                                          kComposeboxInputItemTypeTab
                               source:source];
  item.title = base::SysUTF16ToNSString(webState->GetTitle());
  item.tabURL = webState->GetVisibleURL();
  item.webStateID = webState->GetUniqueIdentifier();
  base::UnguessableToken identifier = item.identifier;
  _latestTabSelectionMapping[identifier] = webState->GetUniqueIdentifier();

  [self addItem:item];

  if (_faviconLoader) {
    __weak __typeof(self) weakSelf = self;

    /// Based on the favicon loader API, this callback could be called twice.
    auto faviconLoadedBlock = ^(FaviconAttributes* attributes, bool cached) {
      if (attributes.faviconImage) {
        [weakSelf didLoadFaviconIcon:attributes.faviconImage
               forItemWithIdentifier:identifier];
      }
    };

    _faviconLoader->FaviconForPageUrl(
        webState->GetVisibleURL(), gfx::kFaviconSize, gfx::kFaviconSize,
        /*fallback_to_google_server=*/true, faviconLoadedBlock);
  }

  return identifier;
}

// Retrieves and attaches web state content (specifically the APC) to an item.
// The content can be fetched from the cache or computed on the fly. An optional
// snapshot of the page can be included.
- (void)attachWebStateContent:(web::WebState*)webState
                   identifier:(base::UnguessableToken)identifier
                 hasCachedAPC:(BOOL)hasCachedAPC {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  __weak __typeof(self) weakSelf = self;
  base::WeakPtr<web::WebState> weakWebState = webState->GetWeakPtr();

  if (hasCachedAPC && _persistTabContextAgent) {
    _persistTabContextAgent->GetSingleContextAsync(
        base::NumberToString(weakWebState->GetUniqueIdentifier().identifier()),
        base::BindOnce(^(std::optional<std::unique_ptr<
                             optimization_guide::proto::PageContext>> context) {
          [weakSelf didFetchCachedPageContext:std::move(context)
                                     webState:weakWebState.get()
                                   identifier:identifier];
        }));
    return;
  }

  PageContextWrapperConfig config =
      PageContextWrapperConfigBuilder().SetDefaultRichExtraction(true).Build();

  PageContextWrapper* pageContextWrapper = [self
      newPageContextWrapperForWebState:webState
                                config:config
                    completionCallback:
                        base::BindOnce(
                            [](__typeof(self) strongSelf,
                               base::WeakPtr<web::WebState> weakWebState,
                               base::UnguessableToken identifier,
                               PageContextWrapperCallbackResponse response) {
                              [strongSelf
                                  didExtractPageContext:std::move(response)
                                               webState:weakWebState.get()
                                             identifier:identifier];
                            },
                            weakSelf, weakWebState, identifier)];

  pageContextWrapper.shouldGetAnnotatedPageContent = YES;
  pageContextWrapper.shouldGetSnapshot = YES;
  // Store the wrapper before starting it, as its extraction can complete
  // synchronously.
  _pageContextWrappers[identifier] = pageContextWrapper;
  // The Page Context execution can take more than the default 1 second on slow
  // devices or bots.
  [pageContextWrapper
      populatePageContextFieldsAsyncWithTimeout:kPageContextTimeout];
}

// Creates a `PageContextWrapper` for `webState` using
// `_pageContextWrapperFactory`. Named with the `new` prefix
// (`NS_RETURNS_RETAINED`) so ARC returns a +1 owned reference without placing
// the wrapper in the caller's autorelease pool.
- (PageContextWrapper*)
    newPageContextWrapperForWebState:(web::WebState*)webState
                              config:(PageContextWrapperConfig)config
                  completionCallback:(base::OnceCallback<void(
                                          PageContextWrapperCallbackResponse)>)
                                         completionCallback {
  // `PageContextWrapperFactory::Create` returns an autoreleased Objective-C
  // pointer. Drain the pool so `_pageContextWrappers` is the sole owner of the
  // wrapper and erasing its entry immediately cancels extraction.
  @autoreleasepool {
    return _pageContextWrapperFactory->Create(webState, config,
                                              std::move(completionCallback));
  }
}

// Handles the result of fetching cached page context for `webState`.
- (void)
    didFetchCachedPageContext:
        (std::optional<std::unique_ptr<optimization_guide::proto::PageContext>>)
            context
                     webState:(web::WebState*)webState
                   identifier:(base::UnguessableToken)identifier {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  if (!context.has_value()) {
    [self attachWebState:webState identifier:identifier isCached:NO];
    return;
  }

  if (webState) {
    [self.debugLogger
        logEvent:
            [ComposeboxDebuggerEvent
                 apcEvent:composebox_debugger::event::APC::kRetrievedFromCache
                withTitle:base::SysUTF16ToNSString(webState->GetTitle())
                    tabID:webState->GetUniqueIdentifier().identifier()]];
  }
  [self handlePageContextResponse:std::move(context.value())
                         webState:webState
                       identifier:identifier];
}

// Handles the result of extracting page context on the fly for `webState`.
- (void)didExtractPageContext:(PageContextWrapperCallbackResponse)response
                     webState:(web::WebState*)webState
                   identifier:(base::UnguessableToken)identifier {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  if (!response.has_value()) {
    [self.debugLogger
        logEvent:
            [ComposeboxDebuggerEvent
                 apcEvent:composebox_debugger::event::APC::kExtractionFailed
                withTitle:webState
                              ? base::SysUTF16ToNSString(webState->GetTitle())
                              : @""
                    tabID:webState
                              ? webState->GetUniqueIdentifier().identifier()
                              : 0]];
    [self handleFailedAttachment:identifier];
    return;
  }

  if (webState) {
    [self.debugLogger
        logEvent:[ComposeboxDebuggerEvent
                      apcEvent:composebox_debugger::event::APC::
                                   kExtractionCompletedSuccessfully
                     withTitle:base::SysUTF16ToNSString(webState->GetTitle())
                         tabID:webState->GetUniqueIdentifier().identifier()]];
  }
  [self handlePageContextResponse:std::move(response.value())
                         webState:webState
                       identifier:identifier];
}

// Transforms the page context into input data and uploads the data after a
// page snapshot is generated.
- (void)handlePageContextResponse:
            (std::unique_ptr<optimization_guide::proto::PageContext>)
                page_context
                         webState:(web::WebState*)webState
                       identifier:(base::UnguessableToken)identifier {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  _pageContextWrappers.erase(identifier);

  if (!webState || !page_context) {
    [self handleFailedAttachment:identifier];
    return;
  }

  __block std::unique_ptr<lens::ContextualInputData> input_data =
      CreateInputDataFromAnnotatedPageContent(
          base::WrapUnique(page_context->release_annotated_page_content()),
          webState);

  SnapshotTabHelper* snapshotTabHelper =
      SnapshotTabHelper::FromWebState(webState);
  if (snapshotTabHelper) {
    __weak __typeof(self) weakSelf = self;
    snapshotTabHelper->RetrieveColorSnapshot(^(UIImage* image) {
      [weakSelf didRetrieveColorSnapshot:image
                               inputData:std::move(input_data)
                              identifier:identifier];
    });
  } else {
    [self didRetrieveColorSnapshot:nil
                         inputData:std::move(input_data)
                        identifier:identifier];
  }
}

// Uploads the tab context for the given identifier.
- (void)uploadTabForIdentifier:(base::UnguessableToken)identifier
                     inputData:
                         (std::unique_ptr<lens::ContextualInputData>)inputData {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  if (!_contextualSearchSession) {
    [self handleFailedAttachment:identifier];
    return;
  }

  auto it = _latestTabSelectionMapping.find(identifier);
  ComposeboxInputItem* item = [_items itemForIdentifier:identifier];
  if (it == _latestTabSelectionMapping.end() || !it->second.valid() || !item) {
    [self handleFailedAttachment:identifier];
    return;
  }

  auto serverToken = _contextualSearchSession->CreateContextToken();
  item.serverToken = serverToken;

  if (_contextualSearchSession) {
    _contextualSearchSession->StartTabContextUploadFlow(
        serverToken, std::move(inputData), GetDefaultImageEncodingOptions());
  }

  [self notifyContextChanged];
}

// Invoked when a file context has been successfully uploaded to the server
// and added to the session.
- (void)onFileContextAdded:(base::UnguessableToken)serverToken
             forIdentifier:(base::UnguessableToken)identifier {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  ComposeboxInputItem* item = [_items itemForIdentifier:identifier];
  if (item) {
    item.serverToken = serverToken;
  }
}

// Fetches and caches the favicon for the currently active tab.
- (void)extractFaviconForCurrentTab {
  if (!_faviconLoader) {
    return;
  }
  web::WebState* webState = _webStateList->GetActiveWebState();
  if (!webState) {
    return;
  }

  __weak __typeof(self) weakSelf = self;

  auto faviconLoadedBlock = ^(FaviconAttributes* attributes, bool cached) {
    if (attributes.faviconImage) {
      [weakSelf setCachedCurrentTabFavicon:attributes.faviconImage];
    }
  };

  _faviconLoader->FaviconForPageUrl(
      webState->GetVisibleURL(), gfx::kFaviconSize, gfx::kFaviconSize,
      /*fallback_to_google_server=*/true, faviconLoadedBlock);
}

// Updates the cached favicon image and refreshes the UI input state.
- (void)setCachedCurrentTabFavicon:(UIImage*)image {
  _currentTabFavicon = image;
  [self updateUIInputState];
}

// Attaches the active WebState's tab content to the input plate upon explicit
// user request (e.g., from the plus menu).
- (void)attachCurrentTabContent {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  if (![self canAttachActiveTab]) {
    [self.delegate showSnackbarForItemUploadDidFail];
    return;
  }

  web::WebState* webState =
      _webStateList ? _webStateList->GetActiveWebState() : nullptr;
  if (!webState) {
    return;
  }

  _userRemovedWebStateIDs.erase(webState->GetUniqueIdentifier());

  if (![_stateManager canAddMoreAttachments]) {
    [self.delegate showAttachmentLimitError];
    return;
  }

  [self.metricsRecorder
      recordAttachmentButtonUsed:FuseboxAttachmentButtonType::kCurrentTab];

  std::set<web::WebStateID> webStateIDs =
      [self attachedWebStateIDsInCurrentContext];
  webStateIDs.insert(webState->GetUniqueIdentifier());
  [self attachSelectedTabsWithWebStateIDs:webStateIDs
                        cachedWebStateIDs:{}
                     fromExternalWebState:nullptr
                                   source:ComposeboxInputItemSource::kCurrentTab
                                autoAdded:NO];
}

// Synchronizes the automatically attached active tab in Co-browse mode.
- (void)updateAutoAttachedCurrentTab {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  // Only the currently active tab should be automatically tracked. Remove
  // any previously auto-attached item so that active tab navigations cleanly
  // replace the dynamic slot without polluting the input plate with stale
  // tabs or erasing user-attached tabs.
  [self removeAutoAddedItems];

  if (![self canAttachActiveTab]) {
    return;
  }

  web::WebState* webState =
      _webStateList ? _webStateList->GetActiveWebState() : nullptr;
  if (!webState) {
    return;
  }

  if (_userRemovedWebStateIDs.contains(webState->GetUniqueIdentifier())) {
    return;
  }

  if (![_stateManager canAddMoreAttachments]) {
    return;
  }

  [self.metricsRecorder
      recordAttachmentButtonUsed:FuseboxAttachmentButtonType::kCurrentTab];

  std::set<web::WebStateID> webStateIDs =
      [self attachedWebStateIDsInCurrentContext];
  webStateIDs.insert(webState->GetUniqueIdentifier());
  [self attachSelectedTabsWithWebStateIDs:webStateIDs
                        cachedWebStateIDs:{}
                     fromExternalWebState:nullptr
                                   source:ComposeboxInputItemSource::kCurrentTab
                                autoAdded:YES];
}

// Removes all automatically added tab items and cleans up their tracking from
// `_latestTabSelectionMapping`.
- (void)removeAutoAddedItems {
  NSArray<ComposeboxInputItem*>* items = [_items.containedItems copy];
  for (ComposeboxInputItem* item in items) {
    if (item.isAutoAdded) {
      [self removeItemFromSession:item];
      [self removeItemFromUI:item];
    }
  }
}

// Updates the automatically attached tab for the active WebState if the current
// entrypoint is Co-browse and the omnibox is focused.
- (void)updateAutoAttachedCurrentTabIfNeeded {
  if (_entrypoint != ComposeboxEntrypoint::kCobrowse) {
    return;
  }
  if (!_omniboxFocused) {
    [self removeAutoAddedItems];
    return;
  }
  [self updateAutoAttachedCurrentTab];
}

// Returns the WebState in `_webStateList` associated with
// `inputItemIdentifier`, or `nullptr` if not found.
- (web::WebState*)webStateForInputItemIdentifier:
    (base::UnguessableToken)inputItemIdentifier {
  if (!_webStateList) {
    return nullptr;
  }
  auto it = _latestTabSelectionMapping.find(inputItemIdentifier);
  if (it == _latestTabSelectionMapping.end() || !it->second.valid()) {
    return nullptr;
  }
  WebStateSearchCriteria searchCriteria{
      .identifier = it->second,
      .pinned_state = WebStateSearchCriteria::PinnedState::kAny,
  };
  int tabIndex = GetWebStateIndex(_webStateList.get(), searchCriteria);
  if (tabIndex == WebStateList::kInvalidIndex) {
    return nullptr;
  }
  return _webStateList->GetWebStateAt(tabIndex);
}

// Promotes all currently auto-added items to user attachments once the user
// interacts with them by sending a query, starting extraction and upload for
// any auto-added tab that was lazily deferred.
- (void)promoteAutoAddedItems {
  // Iterate over a copy, as `attachWebState:` or `handleFailedAttachment:` may
  // synchronously remove the item if the attachment fails.
  for (ComposeboxInputItem* item in [_items.containedItems copy]) {
    if (!item.isAutoAdded) {
      continue;
    }
    item.isAutoAdded = NO;
    // For auto-added tabs whose upload was deferred, proceed with extraction
    // and upload.
    if (item.state == ComposeboxInputItemState::kDeferred) {
      web::WebState* webState =
          [self webStateForInputItemIdentifier:item.identifier];
      if (webState) {
        [self setState:ComposeboxInputItemState::kLoading onItem:item];
        [self.consumer updateState:item.state
             forItemWithIdentifier:item.identifier];
        _lazilyUploadingItemIdentifiers.insert(item.identifier);
        [self attachWebState:webState identifier:item.identifier isCached:NO];
      } else {
        [self handleFailedAttachment:item.identifier];
      }
    }
  }
}

// Runs `callback` immediately if no attachment is awaiting extraction or
// upload, or holds it in `_pendingSendCallback` until all attachments
// settle. While held, the send is shown as pending, and auto-added tabs that
// are lazily uploaded are dropped if they don't upload within
// `kLazyTabUploadTimeout`.
- (void)runOrWaitForPendingAttachments:(base::OnceClosure)callback {
  _pendingSendCallback = std::move(callback);
  [self maybeRunPendingSendCallback];
  if (!_pendingSendCallback) {
    return;
  }
  // TODO(crbug.com/582333512): Keep the typed text while the send is pending.
  [self.consumer setSendPending:YES];
  if (!_lazilyUploadingItemIdentifiers.empty()) {
    __weak __typeof(self) weakSelf = self;
    _lazyTabUploadTimer.Start(FROM_HERE, kLazyTabUploadTimeout,
                              base::BindOnce(
                                  [](__typeof(self) strongSelf) {
                                    [strongSelf lazyTabUploadDidTimeOut];
                                  },
                                  weakSelf));
  }
}

// Runs `_pendingSendCallback` if one is waiting and all attachments are ready
// for send.
- (void)maybeRunPendingSendCallback {
  if (!_pendingSendCallback) {
    return;
  }
  for (ComposeboxInputItem* item in _items.containedItems) {
    if (!item.readyForSend) {
      return;
    }
  }
  _lazyTabUploadTimer.Stop();
  _lazilyUploadingItemIdentifiers.clear();
  [self.consumer setSendPending:NO];
  std::move(_pendingSendCallback).Run();
}

// Drops the auto-added tabs whose lazy extraction and upload did not complete
// within `kLazyTabUploadTimeout`, so that the pending send proceeds without
// them.
- (void)lazyTabUploadDidTimeOut {
  std::set<base::UnguessableToken> identifiers;
  std::swap(identifiers, _lazilyUploadingItemIdentifiers);
  for (const base::UnguessableToken& identifier : identifiers) {
    ComposeboxInputItem* item = [_items itemForIdentifier:identifier];
    if (item && !item.readyForSend) {
      // TODO(crbug.com/582333512): Show a clearer message than the generic
      // attachment upload error.
      [self handleFailedAttachment:identifier];
    }
  }
}

// Whether the current instance is associated with cobrowse.
- (BOOL)isCobrowse {
  return _entrypoint == ComposeboxEntrypoint::kCobrowse;
}

// Removes all non tabs attached items.
- (void)clearNonTabItems {
  for (ComposeboxInputItem* item in [_items.containedItems copy]) {
    if (item.type != ComposeboxInputItemType::kComposeboxInputItemTypeTab) {
      [self removeItem:item];
    }
  }
  _imageUploadCount = 0;
}

// Sends a Cobrowse text followup.
- (void)sendAIMFollowup:(NSString*)text {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  CHECK(_entrypoint == ComposeboxEntrypoint::kCobrowse);

  if (!_contextualSearchSession) {
    return;
  }

  [self promoteAutoAddedItems];

  __weak __typeof(self) weakSelf = self;
  [self runOrWaitForPendingAttachments:base::BindOnce(^{
          [weakSelf executeAIMFollowup:text];
        })];
}

// Builds and dispatches the ClientToAimRequest for a Cobrowse followup query.
- (void)executeAIMFollowup:(NSString*)text {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  if (!_contextualSearchSession) {
    return;
  }

  std::optional<contextual_search::InputState> inputState =
      _stateManager.inputState;
  if (!inputState.has_value()) {
    return;
  }

  std::unique_ptr<contextual_search::ContextualSearchContextController::
                      CreateClientToAimRequestInfo>
      request_info = std::make_unique<
          contextual_search::ContextualSearchContextController::
              CreateClientToAimRequestInfo>();
  request_info->query_text = base::SysNSStringToUTF8(text);
  request_info->query_start_time = base::Time::Now();
  request_info->file_tokens =
      _contextualSearchSession->GetUploadedContextTokens();
  NSUInteger attachmentCount = request_info->file_tokens.size();

  request_info->active_tool = inputState->active_tool;
  request_info->active_model = inputState->active_model;

  lens::ClientToAimMessage message =
      _contextualSearchSession->CreateClientToAimRequest(
          std::move(request_info));

  [self.URLLoader prepareLoadWithClientToAimMessage:message];
  [self.assistantMetricsRecorder
      recordFollowupSubmittedWithAttachmentCount:attachmentCount];
  [self clearNonTabItems];
}

// Informs the model of a context change (e.g.; attachment added or deleted).
- (void)notifyContextChanged {
  [_stateManager onContextChanged];
  [self maybeRunPendingSendCallback];
}

// Updates the awaiting attachment signals state.
- (void)updateAwaitingAttachmentSignalsState {
  if (!_awaitingAttachmentSignals) {
    return;
  }

  // Check if there are any items still actively loading or uploading.
  BOOL hasPendingItems = NO;
  for (ComposeboxInputItem* item in _items.containedItems) {
    BOOL isLoadingOrUploading =
        item.state == ComposeboxInputItemState::kLoading ||
        item.state == ComposeboxInputItemState::kUploading;
    if (isLoadingOrUploading) {
      hasPendingItems = YES;
      break;
    }
  }

  // If no items are pending, we are no longer awaiting signals.
  if (!hasPendingItems) {
    _awaitingAttachmentSignals = NO;
  }
}

// Adds an item to the collection.
- (void)addItem:(ComposeboxInputItem*)item {
  [self.debugLogger
      logEvent:[ComposeboxDebuggerEvent
                   queryAttachmentEvent:composebox_debugger::event::
                                            QueryAttachment::kAdded
                               withType:[self attachmentEventTypeForItem:item]
                                  title:[self
                                            attachmentEventTitleForItem:item]]];
  _awaitingAttachmentSignals = YES;
  [_items addItem:item];
}

// Sets the state for a given item.
- (void)setState:(ComposeboxInputItemState)state
          onItem:(ComposeboxInputItem*)item {
  item.state = state;

  std::optional<composebox_debugger::event::QueryAttachment> eventType;
  switch (state) {
    case ComposeboxInputItemState::kDeferred:
    case ComposeboxInputItemState::kLoading:
      break;
    case ComposeboxInputItemState::kUploading:
      eventType = composebox_debugger::event::QueryAttachment::kAdded;
      break;
    case ComposeboxInputItemState::kLoaded:
      eventType = composebox_debugger::event::QueryAttachment::
          kUploadCompletedSuccessfully;
      break;
    case ComposeboxInputItemState::kError:
      eventType = composebox_debugger::event::QueryAttachment::kUploadFailed;
      break;
  }

  if (eventType.has_value()) {
    [self.debugLogger
        logEvent:
            [ComposeboxDebuggerEvent
                queryAttachmentEvent:*eventType
                            withType:[self attachmentEventTypeForItem:item]
                               title:[self attachmentEventTitleForItem:item]]];
  }
  [self updateAwaitingAttachmentSignalsState];
  [self maybeRunPendingSendCallback];
}

// Returns the attachment event title for a given item.
- (NSString*)attachmentEventTitleForItem:(ComposeboxInputItem*)item {
  // `item` can be nil if an asynchronous upload or extraction finishes after
  // the item was already deleted. Return an empty string to prevent
  // dereferencing the null `item.identifier` C++ reference.
  if (!item) {
    return @"";
  }
  return base::SysUTF8ToNSString(item.identifier.ToString());
}

// Returns the attachment type for a given item.
- (composebox_debugger::AttachmentType)attachmentEventTypeForItem:
    (ComposeboxInputItem*)item {
  if (!item) {
    return composebox_debugger::AttachmentType::kUnknown;
  }
  switch (item.type) {
    case ComposeboxInputItemType::kComposeboxInputItemTypeImage:
      return composebox_debugger::AttachmentType::kImage;
    case ComposeboxInputItemType::kComposeboxInputItemTypeRawFile:
    case ComposeboxInputItemType::kComposeboxInputItemTypePDF:
    case ComposeboxInputItemType::kComposeboxInputItemTypeDrive:
      return composebox_debugger::AttachmentType::kFile;
    case ComposeboxInputItemType::kComposeboxInputItemTypeTab:
      return composebox_debugger::AttachmentType::kTab;
  }
}

// Restores pre-uploaded tab items transferred from a previous composebox
// session into `_items` and `_latestTabSelectionMapping`.
- (void)restoreTransferredTabItems:(NSArray<ComposeboxInputItem*>*)items {
  if (!_webStateList || items.count == 0) {
    return;
  }

  for (ComposeboxInputItem* item in items) {
    if (item.type != ComposeboxInputItemType::kComposeboxInputItemTypeTab ||
        !item.webStateID.valid()) {
      continue;
    }

    WebStateSearchCriteria searchCriteria{
        .identifier = item.webStateID,
        .pinned_state = WebStateSearchCriteria::PinnedState::kAny,
    };
    if (GetWebStateIndex(_webStateList.get(), searchCriteria) ==
        WebStateList::kInvalidIndex) {
      continue;
    }

    ComposeboxInputItem* restoredItem = [item copy];
    restoredItem.isAutoAdded = NO;
    restoredItem.state = ComposeboxInputItemState::kLoaded;
    _latestTabSelectionMapping[restoredItem.identifier] =
        restoredItem.webStateID;
    [_items addItem:restoredItem];
  }

  [self notifyContextChanged];
  [self commitUIUpdates];
}

// Helper for `-attachTabSelection:`. Attaches the selected tabs.
// `cachedWebStateIDs` contains the IDs of the tabs that have their content
// cached. When a tab attachment is initiated for tabs with a different web
// state than the current window (such as a UI drag-and-drop action across
// windows), an `externalWebState` is provided to make tabs from another
// eligible browser window visible. Otherwise, `externalWebState` should be
// `nullptr`.
- (void)attachSelectedTabsWithWebStateIDs:
            (std::set<web::WebStateID>)selectedWebStateIDs
                        cachedWebStateIDs:
                            (std::set<web::WebStateID>)cachedWebStateIDs
                     fromExternalWebState:(web::WebState*)externalWebState
                                   source:(ComposeboxInputItemSource)source
                                autoAdded:(BOOL)autoAdded {
  // Remove tabs from context that were deselected in the tab picker.
  std::set<web::WebStateID> alreadyProcessedIDsFromCurrentWebState =
      [self attachedWebStateIDsInCurrentContext];
  composebox::TabDiff currentContextDiff = composebox::ComputeTabDiff(
      alreadyProcessedIDsFromCurrentWebState, selectedWebStateIDs);
  [self removeDeselectedIDs:currentContextDiff.removed];

  // Prevent duplicate tabs from external web states from being added to
  // context.
  std::set<web::WebStateID> alreadyProcessedIDs = [self allAttachedWebStateIDs];
  composebox::TabDiff allDiff =
      composebox::ComputeTabDiff(alreadyProcessedIDs, selectedWebStateIDs);

  if (!autoAdded) {
    for (const web::WebStateID& webStateID : selectedWebStateIDs) {
      _userRemovedWebStateIDs.erase(webStateID);
    }
  }

  if (allDiff.added.empty()) {
    return;
  }

  for (const web::WebStateID& candidateID : allDiff.added) {
    web::WebState* candidateWebState;

    if (!externalWebState) {
      WebStateSearchCriteria tabSearchCriteria = WebStateSearchCriteria{
          .identifier = candidateID,
          .pinned_state = WebStateSearchCriteria::PinnedState::kAny,
      };
      int tabIndex = GetWebStateIndex(_webStateList.get(), tabSearchCriteria);
      candidateWebState = _webStateList->GetWebStateAt(tabIndex);
    } else {
      candidateWebState = externalWebState;
    }

    base::UnguessableToken identifier =
        [self createInputItemForWebState:candidateWebState source:source];
    ComposeboxInputItem* item = [_items itemForIdentifier:identifier];
    if (item) {
      item.isAutoAdded = autoAdded;
    }
    if (autoAdded) {
      // Auto-added tabs are only extracted and uploaded once the user sends a
      // query with them (see `-promoteAutoAddedItems`), so the content of a
      // tab the user doesn't use is never uploaded.
      if (item) {
        [self setState:ComposeboxInputItemState::kDeferred onItem:item];
        [self.consumer updateState:item.state
             forItemWithIdentifier:item.identifier];
      }
    } else {
      [self attachWebState:candidateWebState
                identifier:identifier
                  isCached:cachedWebStateIDs.contains(candidateID)];
    }
  }
}

// Helper for
// `-attachSelectedTabsWithWebStateIDs:cachedWebStateIDs:fromExternalWebState:`.
// Attaches tabs to composebox context.
- (void)attachWebState:(web::WebState*)webState
            identifier:(base::UnguessableToken)identifier
              isCached:(BOOL)isCached {
  // When attaching a tab, we must also send its snapshot. The
  // snapshotTabHelper is only created if the webstate is realized. If the
  // tab's APC is not cached, we must also load the webstate so its APC can be
  // extracted on the fly.
  __weak __typeof(self) weakSelf = self;

  if (isCached) {
    [_webStateDeferredExecutor
        ensureWebStateIsRealized:webState
                  withCompletion:^(web::WebState* innerWebState) {
                    [weakSelf attachWebStateContent:innerWebState
                                         identifier:identifier
                                       hasCachedAPC:YES];
                  }];
  } else {
    [_webStateDeferredExecutor
        ensureWebStateIsLoaded:webState
                withCompletion:^(web::WebState* innerWebState, BOOL success) {
                  if (!success) {
                    [weakSelf handleFailedAttachment:identifier];
                    return;
                  }
                  [weakSelf attachWebStateContent:innerWebState
                                       identifier:identifier
                                     hasCachedAPC:NO];
                }];
  }
}

// Returns YES if the currently active web state is attached to the composebox.
- (BOOL)isActiveTabAttached {
  if (!_webStateList) {
    return NO;
  }

  web::WebState* webState = _webStateList->GetActiveWebState();

  if (!webState) {
    return NO;
  }
  return [self attachedWebStateIDsInCurrentContext].contains(
      webState->GetUniqueIdentifier());
}

// Returns YES if an AIM query should invoke the Assistant directly
// instead of routing through the standard search navigation flow.
- (BOOL)shouldInvokeAssistantForAIMQuery {
  return _uiInputState.activeTool == ComposeboxMode::kAIM && !_isIncognito &&
         IsAimCobrowseAddTabEligible(_aimEligibilityService, _prefService) &&
         [self isActiveTabAttached];
}

// Loads the aim query once the URL is generated by the Contextual search
// session. `fromVoiceSearch` indicates whether the query was recognized by
// Voice Search.
- (void)didCreateSearchURL:(GURL)URL fromVoiceSearch:(BOOL)fromVoiceSearch {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  [self recordNavigationInitiated];
  if (fromVoiceSearch) {
    URL = AppendVoiceSearchQueryParam(URL);
  }

  // If the active tab is attached to the composebox, an AIM query should
  // invoke the Assistant directly using the query URL instead of routing
  // through the standard search navigation flow.
  if ([self shouldInvokeAssistantForAIMQuery]) {
    [self recordSessionEndMetrics];
    CobrowseContext* context = [[CobrowseContext alloc] initWithURL:URL];
    context.entrypoint = AssistantAimEntrypoint::kAskAboutCurrentPage;
    context.attachedTabItems = _items.containedTabItems;
    _composeboxObserverBridge.reset();
    [context setContextualSearchSession:std::move(_contextualSearchSession)];
    if (_cobrowseBrowserAgent) {
      _cobrowseBrowserAgent->SetCobrowseContext(context);
      _cobrowseBrowserAgent->SetSessionActive(true);
    }
    [_browserCoordinatorHandler hideComposebox];
    [_sceneHandler showAssistantWithNewSession];
    return;
  }

  UrlLoadParams params = CreateOmniboxUrlLoadParams(
      URL, /*post_content=*/nullptr,
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui::PAGE_TRANSITION_GENERATED,
      /*destination_url_entered_without_scheme=*/false, _isIncognito);

  if (fromVoiceSearch && _webStateList) {
    if (web::WebState* activeWebState = _webStateList->GetActiveWebState()) {
      VoiceSearchNavigationTabHelper::FromWebState(activeWebState)
          ->WillLoadVoiceSearchResult();
    }
  }
  [self.URLLoader loadURLParams:params];
}

// Returns the current AutocompleteRequestType based on the UI input state.
- (AutocompleteRequestType)currentAutocompleteRequestType {
  switch (_uiInputState.activeTool) {
    case ComposeboxMode::kRegularSearch:
      return AutocompleteRequestType::kSearch;
    case ComposeboxMode::kAIM:
    case ComposeboxMode::kPTM:
      return AutocompleteRequestType::kAIMode;
    case ComposeboxMode::kImageGeneration:
      return AutocompleteRequestType::kImageGeneration;
    case ComposeboxMode::kCanvas:
      return AutocompleteRequestType::kCanvas;
    case ComposeboxMode::kDeepSearch:
      return AutocompleteRequestType::kDeepSearch;
  }
}

- (BOOL)awaitingAttachmentSignals {
  return _awaitingAttachmentSignals;
}

- (BOOL)hasAttachments {
  return !_items.empty;
}

- (BOOL)willFulfillInAIM {
  return [_stateManager willFulfillInAIM];
}

// Centralized entrypoint to record navigation metrics exactly once.
- (void)recordNavigationInitiated {
  if (_inNavigation) {
    return;
  }
  _inNavigation = YES;

  // Only record `kOmnibox` when Composebox was opened from the Fakebox
  // (`kNTPFakebox`) or the omnibox (`kOther`). Other NTP entrypoints (such as
  // `kNTPAIMButton` and `kNTPPlusButton`) already record their own
  // `IOSHomeActionType` when tapped, so recording `kOmnibox` on submission
  // would double-count the NTP interaction.
  if (_entrypoint == ComposeboxEntrypoint::kNTPFakebox ||
      _entrypoint == ComposeboxEntrypoint::kOther) {
    if (web::WebState* webState =
            _webStateList ? _webStateList->GetActiveWebState() : nullptr) {
      if (IsVisibleURLNewTabPage(webState)) {
        NewTabPageTabHelper* NTPHelper =
            NewTabPageTabHelper::FromWebState(webState);
        RecordHomeAction(IOSHomeActionType::kOmnibox,
                         NTPHelper && NTPHelper->ShouldShowStartSurface());
      }
    }
  }

  [self.metricsRecorder recordAutocompleteRequestTypeAtNavigation:
                            [self currentAutocompleteRequestType]];
  [self.metricsRecorder
      recordAttachCountAtSubmission:_items.tabsCount
                            forType:ComposeboxMetricsAttachmentType::kTab];
  [self.metricsRecorder
      recordAttachCountAtSubmission:_items.imagesCount
                            forType:ComposeboxMetricsAttachmentType::kImage];
  // Raw file is used as the metric type is the same for raw files and PDFs.
  [self.metricsRecorder
      recordAttachCountAtSubmission:_items.filesCount
                            forType:ComposeboxMetricsAttachmentType::kRawFile];
  [_stateManager recordInputStateOnSubmission];
}

// Records whether the session resulted in navigation.
- (void)recordSessionEndMetrics {
  // Cobrowse submissions are AIM follow-ups that never navigate, so its session
  // would always be recorded as abandoned.
  if (_sessionEndMetricsRecorded ||
      _entrypoint == ComposeboxEntrypoint::kCobrowse) {
    return;
  }
  _sessionEndMetricsRecorded = YES;
  [self.metricsRecorder
      recordComposeboxFocusResultedInNavigation:_inNavigation
                                withAttachments:!_items.empty
                                    requestType:
                                        [self currentAutocompleteRequestType]];

  std::vector<lens::MimeType> types = MimeTypesFromCollection(_items);
  [_stateManager recordInputStateOnSessionEndWithNavigation:_inNavigation
                                                  mimeTypes:types];
}

// Reloads the displayed suggestions based on the attachments and active tool.
- (void)reloadSuggestions {
  // Skip suggestion reloads while `-applyFocusParams:` is still adding initial
  // attachments so `_awaitingAttachmentSignals` is not cleared prematurely
  // (crbug.com/590448568).
  if (_entrypoint == ComposeboxEntrypoint::kCobrowse ||
      _isApplyingFocusParams) {
    return;
  }

  [self updateAwaitingAttachmentSignalsState];

  BOOL shouldRestartAutocomplete = _items.count <= 1;
  [self.delegate
      reloadAutocompleteSuggestionsRestarting:shouldRestartAutocomplete];
}

// Handles the loaded preview `image` for the item with the given `identifier`.
- (void)didLoadPreviewImage:(UIImage*)previewImage
      forItemWithIdentifier:(base::UnguessableToken)identifier {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  ComposeboxInputItem* item = [_items itemForIdentifier:identifier];
  if (!item) {
    return;
  }
  // Only set the preview if a preview doesn't already exist. This prevents
  // overwriting the full-res image if it arrives first.
  if (previewImage && !item.previewImage) {
    item.previewImage = previewImage;
    [self.consumer updateState:item.state
         forItemWithIdentifier:item.identifier];
  }
}

// Handles the loaded favicon `image` for the item with the given `identifier`.
- (void)didLoadFaviconIcon:(UIImage*)faviconImage
     forItemWithIdentifier:(base::UnguessableToken)identifier {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  ComposeboxInputItem* item = [_items itemForIdentifier:identifier];
  if (!item) {
    return;
  }

  // Update the item's leading icon with the latest fetched favicon.
  if (faviconImage && faviconImage != item.leadingIconImage) {
    item.leadingIconImage = faviconImage;
    [self.consumer updateState:item.state
         forItemWithIdentifier:item.identifier];
    [self updateUIInputState];
  }
}

// Handles the loaded full `image` for the item with the given `identifier`.
- (void)didLoadFullImage:(NSData*)data
    forItemWithIdentifier:(base::UnguessableToken)identifier {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  ComposeboxInputItem* item = [_items itemForIdentifier:identifier];
  if (!item) {
    return;
  }

  if (!data) {
    [self setState:ComposeboxInputItemState::kError onItem:item];
    [self.consumer updateState:item.state
         forItemWithIdentifier:item.identifier];
    return;
  }

  __weak __typeof(self) weakSelf = self;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, base::BindOnce(^{
        [weakSelf didFinishSimulatedLoadForImage:data
                                  itemIdentifier:identifier];
      }),
      GetImageLoadDelay());
}

// Called after the simulated image load delay for the item with the given
// `identifier`. This simulates a network delay for development purposes.
- (void)didFinishSimulatedLoadForImage:(NSData*)data
                        itemIdentifier:(base::UnguessableToken)identifier {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  ComposeboxInputItem* item = [_items itemForIdentifier:identifier];
  if (!item) {
    return;
  }

  [self setState:ComposeboxInputItemState::kUploading onItem:item];
  [self.consumer updateState:item.state forItemWithIdentifier:item.identifier];

  if (!item.previewImage) {
    UIImage* image = [UIImage imageWithData:data];
    item.previewImage =
        ResizeImage(image, composeboxAttachments::kImageInputItemSize,
                    ProjectionMode::kAspectFill);
    [self updateConsumerItems];
    [self commitUIUpdates];
  }

  base::OnceClosure task;
  __weak __typeof(self) weakSelf = self;
  if (ShouldForceUploadFailure()) {
    // Determine a server token to use for the simulated failure.
    // Using the identifier as the server token for simulation.
    item.serverToken = identifier;
    task = base::BindOnce(^{
      [weakSelf
          onContextUploadStatusChanged:identifier
                              mimeType:lens::MimeType::kImage
                   contextUploadStatus:contextual_search::ContextUploadStatus::
                                           kUploadFailed
                             errorType:std::nullopt];
    });
  } else {
    task = base::BindOnce(^{
      [weakSelf handleImageUploadWithData:data
                        forItemIdentifier:identifier
                                  options:GetDefaultImageEncodingOptions()];
    });
  }

  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, std::move(task), GetUploadDelay());
}

// Handles the image data after it has been converted, and uploads it.
- (void)handleImageUploadWithData:(NSData*)data
                forItemIdentifier:(base::UnguessableToken)identifier
                          options:(const lens::ImageEncodingOptions&)options {
  if (!data) {
    [self handleFailedAttachment:identifier];
    return;
  }

  if (!_contextualSearchSession) {
    return;
  }

  mojo_base::BigBuffer buffer(base::apple::NSDataToSpan(data));

  auto serverToken = _contextualSearchSession->CreateContextToken();
  // Register the file context with the UI as soon as the token is created so
  // that it can listen to all file upload events.
  [self onFileContextAdded:serverToken forIdentifier:identifier];
  ComposeboxInputItem* item = [_items itemForIdentifier:identifier];
  std::string fileName = item ? base::SysNSStringToUTF8(item.title) : "";
  _contextualSearchSession->StartFileContextUploadFlow(
      serverToken, fileName, kPortableNetworkGraphicMimeType, std::move(buffer),
      options);
  [self notifyContextChanged];
}

// Handles uploading the context after the snapshot is generated.
- (void)didRetrieveColorSnapshot:(UIImage*)image
                       inputData:
                           (std::unique_ptr<lens::ContextualInputData>)inputData
                      identifier:(base::UnguessableToken)identifier {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  [self didLoadPreviewImage:image forItemWithIdentifier:identifier];

  if (!image) {
    [self uploadTabForIdentifier:identifier inputData:std::move(inputData)];
    return;
  }

  __block std::unique_ptr<lens::ContextualInputData> blockInputData =
      std::move(inputData);
  __weak __typeof(self) weakSelf = self;
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&UIImagePNGRepresentation, image),
      base::BindOnce(^(NSData* data) {
        [weakSelf handleTabUploadWithPNGData:data
                                   inputData:std::move(blockInputData)
                                  identifier:identifier];
      }));
}

// Handles the tab data after it has been converted, and uploads it.
- (void)handleTabUploadWithPNGData:(NSData*)data
                         inputData:(std::unique_ptr<lens::ContextualInputData>)
                                       inputData
                        identifier:(base::UnguessableToken)identifier {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  if (data) {
    std::vector<uint8_t> image_vector_data([data length]);
    [data getBytes:image_vector_data.data() length:[data length]];
    inputData->viewport_screenshot_bytes = std::move(image_vector_data);
  }
  [self uploadTabForIdentifier:identifier inputData:std::move(inputData)];
}

// Handles the read `data` from the given `url` for the item with the given
// `identifier`. This is the callback for the asynchronous file read.
- (void)onDataReadForItemWithIdentifier:(base::UnguessableToken)identifier
                                fromURL:(GURL)url
                               withData:(NSData*)data {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  ComposeboxInputItem* item = [_items itemForIdentifier:identifier];
  if (!item) {
    return;
  }

  if (!data) {
    [self setState:ComposeboxInputItemState::kError onItem:item];
    [self.consumer updateState:item.state
         forItemWithIdentifier:item.identifier];
    return;
  }

  UTType* contentType = nil;
  BOOL isPDF =
      item.type == ComposeboxInputItemType::kComposeboxInputItemTypePDF;
  if (!isPDF && item.fileURL) {
    [item.fileURL getResourceValue:&contentType
                            forKey:NSURLContentTypeKey
                             error:nil];
  }
  [self startFileUploadForItem:item
                      withData:data
                      mimeType:ComposeboxMimeTypeForContentType(contentType,
                                                                isPDF)];
}

// Handles a dropped file read in memory by `LoadComposeboxDroppedFile`.
- (void)didReadDroppedFile:(ComposeboxDroppedFileResult)result
                     isPDF:(BOOL)isPDF {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  if (!_items) {
    return;
  }

  switch (result.status) {
    case ComposeboxDroppedFileStatus::kFailed:
    case ComposeboxDroppedFileStatus::kTooLarge:
      [self.delegate showSnackbarForItemUploadDidFail];
      return;
    case ComposeboxDroppedFileStatus::kSuccess:
      break;
  }

  ComposeboxInputItemType itemType =
      isPDF ? ComposeboxInputItemType::kComposeboxInputItemTypePDF
            : ComposeboxInputItemType::kComposeboxInputItemTypeRawFile;
  ComposeboxInputItem* item = [[ComposeboxInputItem alloc]
      initWithComposeboxInputItemType:itemType
                              assetID:[NSUUID UUID].UUIDString
                               source:ComposeboxInputItemSource::kDragAndDrop];
  item.title = result.file_name;
  [self addItem:item];
  [self startFileUploadForItem:item
                      withData:result.data
                      mimeType:std::move(result.mime_type)];
}

// Transitions `item` to `kUploading` and starts the contextual file upload.
- (void)startFileUploadForItem:(ComposeboxInputItem*)item
                      withData:(NSData*)data
                      mimeType:(std::string)mimeType {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  [self setState:ComposeboxInputItemState::kUploading onItem:item];
  [self.consumer updateState:item.state forItemWithIdentifier:item.identifier];

  if (!_contextualSearchSession) {
    return;
  }
  mojo_base::BigBuffer buffer(base::apple::NSDataToSpan(data));
  base::UnguessableToken serverToken =
      _contextualSearchSession->CreateContextToken();
  // Register the file context with the UI as soon as the token is created so
  // that it can listen to all file upload events.
  [self onFileContextAdded:serverToken forIdentifier:item.identifier];
  _contextualSearchSession->StartFileContextUploadFlow(
      serverToken, base::SysNSStringToUTF8(item.title), std::move(mimeType),
      std::move(buffer), GetDefaultImageEncodingOptions());
  [self notifyContextChanged];
}

- (void)processDriveFileWithIdentifier:(NSString*)identifier
                                  name:(NSString*)name
                              mimeType:(NSString*)mimeType
                                  icon:(UIImage*)icon {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  if ([_items assetAlreadyLoaded:identifier]) {
    return;
  }

  if (!_contextualSearchSession) {
    return;
  }

  ComposeboxInputItem* item = [[ComposeboxInputItem alloc]
      initWithComposeboxInputItemType:ComposeboxInputItemType::
                                          kComposeboxInputItemTypeDrive
                              assetID:identifier
                               source:ComposeboxInputItemSource::kDrivePicker];
  item.title = name;
  item.driveIdentifier = identifier;
  item.driveMimeType = mimeType;
  item.leadingIconImage = icon;

  [self addItem:item];

  [self setState:ComposeboxInputItemState::kUploading onItem:item];
  [self.consumer updateState:item.state forItemWithIdentifier:item.identifier];

  auto serverToken = _contextualSearchSession->CreateContextToken();
  [self onFileContextAdded:serverToken forIdentifier:item.identifier];

  contextual_search::ContextualSearchSessionHandle::DriveUploadParams params;
  params.drive_id = base::SysNSStringToUTF8(identifier);
  params.mime_type = base::SysNSStringToUTF8(mimeType);
  params.file_name = base::SysNSStringToUTF8(name);

  _contextualSearchSession->StartDriveContextUploadFlow(serverToken, params);
  [self notifyContextChanged];
}

- (BOOL)compactModeRequired {
  BOOL dseGoogle = [_stateManager isDSEGoogle];
  BOOL eligibleToAIM = [_stateManager isEligibleToAIM];
  BOOL allowsMultimodalActions = dseGoogle && eligibleToAIM;

  // If multimodal actions are disabled (e.g., when DSE is not Google), compact
  // mode is used to display the simpler input method, regardless the treatment.
  if (!allowsMultimodalActions) {
    return !_isMultiline;
  }

  BOOL forceExpansionOnFocus = self.isCobrowse && _omniboxFocused;
  if (forceExpansionOnFocus) {
    return NO;
  }

  // Cobrowse keeps the input plate expanded when files or images are attached.
  if (self.isCobrowse) {
    if (_items.hasFile || _items.hasImage) {
      return NO;
    }
  } else if ([self isDynamicAIMFulfillmentEnabled] && !_items.empty) {
    // With dynamic AIM fulfillment, regular search can have attachments, which
    // leaves the default tool active. Keep them visible, with the Send button.
    return NO;
  }

  // Selecting a tool keeps the input plate expanded so the tool stays visible.
  BOOL toolExplicitlySelected = !_uiInputState.defaultToolActive;
  BOOL requiresExpansion = _isMultiline || toolExplicitlySelected;
  return !requiresExpansion;
}

#pragma mark - ComposeboxOmniboxClientDelegate

- (web::WebState*)webState {
  return _webStateList->GetActiveWebState();
}

- (std::optional<contextual_search::InputState>)inputState {
  return _stateManager.inputState;
}

- (std::optional<lens::proto::LensOverlaySuggestInputs>)suggestInputs {
  if (!_contextualSearchSession) {
    return std::nullopt;
  }
  return _contextualSearchSession->GetSuggestInputs();
}

- (void)omniboxDidAcceptText:(const std::u16string&)text
              destinationURL:(const GURL&)destinationURL
               URLLoadParams:(const UrlLoadParams&)URLLoadParams
                isSearchType:(BOOL)isSearchType {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);

  if (![self isActiveTabAttached] &&
      _entrypoint != ComposeboxEntrypoint::kCobrowse) {
    // If we are initiating a new navigation while the active tab is not
    // attached to the composebox, hide the tab-specific assistant sheet.
    [_sceneHandler hideAssistant];
  }

  BOOL isAimFollowup = IsAimCobrowseEligible(_profile) &&
                       (_entrypoint == ComposeboxEntrypoint::kCobrowse);

  if (IsVoiceSearchEvolutionPhase1Enabled() &&
      _manualHandoffTracker.IsActive()) {
    if (std::optional<HandoffDestination> destination =
            [self manualHandoffDestinationForURL:destinationURL
                                    isSearchType:isSearchType
                                        isAimURL:IsAimURL(destinationURL)
                                   isAimFollowup:isAimFollowup]) {
      [self recordManualHandoffSubmissionWithText:text
                                      destination:*destination];
    }
  }

  if (isAimFollowup) {
    [self sendAIMFollowup:[NSString cr_fromString16:text]];
    return;
  }

  switch (_uiInputState.activeTool) {
    case ComposeboxMode::kRegularSearch:
      // With dynamic AIM fulfillment, regular search can have attachments.
      // Searches keep them, including attachments sent without text (which
      // arrive with no URL), while URL suggestions still navigate directly. AI
      // Mode suggestions keep their params so that they open AI Mode.
      if ([self isDynamicAIMFulfillmentEnabled] &&
          (isSearchType || destinationURL.is_empty()) && !_items.empty) {
        [self sendText:[NSString cr_fromString16:text]
            additionalParams:IsAimURL(destinationURL)
                                 ? lens::GetParametersMapWithoutQuery(
                                       destinationURL)
                                 : std::map<std::string, std::string>()];
        break;
      }
      if (isSearchType) {
        [self recordFulfillmentDestinationIsAIM:NO];
      }
      [self recordNavigationInitiated];
      [self.URLLoader loadURLParams:URLLoadParams];
      break;
    case ComposeboxMode::kAIM:
      if (IsAimURL(destinationURL)) {
        [self sendText:[NSString cr_fromString16:text]
            additionalParams:lens::GetParametersMapWithoutQuery(
                                 destinationURL)];
      } else {
        [self sendText:[NSString cr_fromString16:text]];
      }
      break;
    case ComposeboxMode::kImageGeneration:
    case ComposeboxMode::kCanvas:
    case ComposeboxMode::kDeepSearch:
    case ComposeboxMode::kPTM:
      [self sendText:[NSString cr_fromString16:text]];
      break;
  }
}

- (void)omniboxDidChangeText:(const std::u16string&)text
               isSearchQuery:(BOOL)isSearchQuery
         userInputInProgress:(BOOL)userInputInProgress {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  BOOL hasText = text.length() > 0;
  if (hasText == _hasText && _userInputInProgress == userInputInProgress &&
      _isSearchQuery == isSearchQuery) {
    return;
  }
  _hasText = hasText;
  _userInputInProgress = userInputInProgress;
  _isSearchQuery = isSearchQuery;

  [self commitUIUpdates];
}

- (ComposeboxMode)composeboxMode {
  return _uiInputState.activeTool;
}

#pragma mark - Private helpers

// Returns the Voice Search manual handoff destination for an omnibox accept, or
// `std::nullopt` if the accept does not perform a search or navigation (e.g.
// pressing Return with empty text in regular search).
- (std::optional<HandoffDestination>)
    manualHandoffDestinationForURL:(const GURL&)destinationURL
                      isSearchType:(BOOL)isSearchType
                          isAimURL:(BOOL)isAimURL
                     isAimFollowup:(BOOL)isAimFollowup {
  if (isAimFollowup) {
    return HandoffDestination::kAIMode;
  }
  switch (_uiInputState.activeTool) {
    case ComposeboxMode::kRegularSearch: {
      if ([self isDynamicAIMFulfillmentEnabled] &&
          (isSearchType || destinationURL.is_empty()) && !_items.empty) {
        return SearchDestination([self willFulfillInAIM] || isAimURL);
      }
      if (!destinationURL.is_valid()) {
        return std::nullopt;
      }
      if (!isSearchType) {
        return HandoffDestination::kURL;
      }
      return SearchDestination(isAimURL);
    }
    case ComposeboxMode::kAIM:
      return HandoffDestination::kAIMode;
    case ComposeboxMode::kImageGeneration:
    case ComposeboxMode::kCanvas:
    case ComposeboxMode::kDeepSearch:
    case ComposeboxMode::kPTM:
      return SearchDestination([self willFulfillInAIM]);
  }
  NOTREACHED();
}

// Records the outcome of an active Voice Search manual handoff for the
// submission of `text` to `destination`.
- (void)recordManualHandoffSubmissionWithText:(const std::u16string&)text
                                  destination:(HandoffDestination)destination {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  if (!_manualHandoffTracker.IsActive()) {
    return;
  }
  // Auto-added items (e.g. the current tab) aren't added by the user, so they
  // aren't counted as added context.
  std::vector<base::UnguessableToken> attachmentIDs;
  for (ComposeboxInputItem* item in _items.containedItems) {
    if (!item.isAutoAdded) {
      attachmentIDs.push_back(item.identifier);
    }
  }
  _manualHandoffTracker.RecordSubmission({
      .text = text,
      .attachment_ids = std::move(attachmentIDs),
      .tool_mode = _stateManager.activeToolMode,
      .destination = destination,
  });
}

// Whether dynamic AIM fulfillment is enabled for this composebox.
- (BOOL)isDynamicAIMFulfillmentEnabled {
  return [_stateManager isEligibleToAIM] &&
         IsDynamicAimFulfillmentEnabled(_entrypoint);
}

// Records whether a submitted query goes to AI Mode or the Search results
// page, with dynamic AIM fulfillment.
- (void)recordFulfillmentDestinationIsAIM:(BOOL)isAIM {
  if (![self isDynamicAIMFulfillmentEnabled] || !_contextualSearchSession) {
    return;
  }
  if (contextual_search::ContextualSearchMetricsRecorder* metricsRecorder =
          _contextualSearchSession->GetMetricsRecorder()) {
    using Destination =
        contextual_search::ContextualSearchDynamicAimFulfillmentDestination;
    metricsRecorder->RecordDynamicAimFulfillmentDestination(
        isAIM ? Destination::kAim : Destination::kSrp);
  }
}

// Whether the user can ask about the current Tab.
- (BOOL)canAskAboutCurrentTab {
  return _entrypoint != ComposeboxEntrypoint::kCobrowse &&
         IsAskAboutThisPageEnabled() && [self canAttachActiveTab];
}

// Whether the current tab is attachable.
- (BOOL)canAttachActiveTab {
  return [_stateManager canAttachActiveTabWithAttachedWebStateIDs:
                            [self attachedWebStateIDsInCurrentContext]];
}

- (void)handleFailedAttachment:(base::UnguessableToken)identifier {
  _pageContextWrappers.erase(identifier);
  _latestTabSelectionMapping.erase(identifier);
  ComposeboxInputItem* item = [_items itemForIdentifier:identifier];
  // `item` can be nil if the user deleted the shared tab or closed the sheet
  // while the asynchronous page context extraction was in flight. In that case,
  // the item has already been removed from `_items`, so return early to avoid
  // dereferencing `item.identifier` (a C++ reference) when logging or removing.
  if (!item) {
    return;
  }
  // Do not show an error snackbar for automatically attached tabs that fail
  // context extraction in the background, to avoid interrupting the user
  // without explicit user intent.
  if (!item.isAutoAdded) {
    [self.delegate showSnackbarForItemUploadDidFail];
  }
  [self.debugLogger
      logEvent:[ComposeboxDebuggerEvent
                   queryAttachmentEvent:composebox_debugger::event::
                                            QueryAttachment::kUploadFailed
                               withType:[self attachmentEventTypeForItem:item]
                                  title:[self
                                            attachmentEventTitleForItem:item]]];

  [self removeItemFromSession:item];
  [self removeItemFromUI:item];
}

/// Updates the consumer items.
- (void)updateConsumerItems {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  [self.consumer setItems:_items.containedItems];
}

- (void)updateButtonsVisibility {
  using enum ComposeboxInputPlateControls;
  BOOL compactMode = [self compactModeRequired];
  BOOL isCobrowse = self.isCobrowse;
  BOOL hasAttachments = !_items.empty;
  BOOL hasContent = hasAttachments || _hasText;
  BOOL dseGoogle = [_stateManager isDSEGoogle];
  BOOL eligibleToAIM = [_stateManager isEligibleToAIM];
  BOOL lensAvailable = lens_availability::IsLensAvailable(dseGoogle);
  BOOL compactInCobrowse = compactMode && isCobrowse;
  BOOL allowsMultimodalActions =
      dseGoogle && eligibleToAIM && !compactInCobrowse;
  BOOL canSend = hasContent && !compactMode && allowsMultimodalActions;
  BOOL hasVisibleContent = compactMode ? _hasText : hasContent;
  // Note: Temporarily disable shortcuts for cobrowse.
  // See http://crbug.com/539904096 for more details.
  BOOL showShortcuts = !hasVisibleContent && !canSend && !isCobrowse;
  // Hide the plus button is different from !allowsMultimodalActions. When the
  // plus button is hidden, the user can still use multimodal actions from other
  // sources such as drag and drop.
  BOOL isRegularSearch =
      _uiInputState.activeTool == ComposeboxMode::kRegularSearch;
  BOOL isURLQuery = _userInputInProgress && _hasText && !_isSearchQuery;
  BOOL hidePlusButton =
      !isCobrowse && isRegularSearch && compactMode && isURLQuery;

  BOOL showLeadingImage =
      !isCobrowse &&
      (!compactMode || !allowsMultimodalActions || hidePlusButton);
  BOOL allowsAIMControl = _entrypoint != ComposeboxEntrypoint::kCobrowse;
  BOOL shouldPersistAIMButton = allowsAIMControl &&
                                IsComposeboxAIMNudgeEnabled() && !compactMode &&
                                allowsMultimodalActions;

  ComposeboxInputPlateControls leadingAction =
      (allowsMultimodalActions && !hidePlusButton) ? kPlus : kNone;

  ComposeboxInputPlateControls leadingImage =
      showLeadingImage ? kLeadingImage : kNone;

  ComposeboxInputPlateControls modeSwitchButton;
  switch (_uiInputState.activeTool) {
    case ComposeboxMode::kAIM:
      modeSwitchButton = allowsAIMControl ? kAIM : kNone;
      break;
    case ComposeboxMode::kImageGeneration:
      modeSwitchButton = kCreateImage;
      break;
    case ComposeboxMode::kRegularSearch:
      modeSwitchButton = shouldPersistAIMButton ? kAIM : kNone;
      break;
    case ComposeboxMode::kCanvas:
      modeSwitchButton = kCanvas;
      break;
    case ComposeboxMode::kDeepSearch:
      modeSwitchButton = kDeepSearch;
      break;
    case ComposeboxMode::kPTM:
      modeSwitchButton = kPTM;
      break;
  }

  ComposeboxInputPlateControls askAboutThisPage;

  if (!compactMode && [self canAskAboutCurrentTab] && allowsMultimodalActions &&
      !modeSwitchButton) {
    askAboutThisPage = kAskAboutThisPage;
  } else {
    askAboutThisPage = kNone;
  }

  ComposeboxInputPlateControls trailingAction = kNone;
  if (canSend) {
    trailingAction = kSend;
    if (IsVoiceSearchEvolutionPhase1Enabled() && !_hasText && !isCobrowse) {
      trailingAction |= kVoice;
    }
  } else if (showShortcuts) {
    trailingAction |= kVoice;
    trailingAction |= lensAvailable ? kLens : kQRScanner;
  }

  ComposeboxInputPlateControls visibleControls =
      (leadingImage | leadingAction | modeSwitchButton | askAboutThisPage |
       trailingAction);

  [self.consumer updateVisibleControls:visibleControls];
  BOOL shouldDisableSending = !isRegularSearch && !canSend;
  [self.consumer disableSending:shouldDisableSending];
}

/// Updates the consumer whether to show in compact mode.
- (void)updateCompactMode {
  BOOL compact = [self compactModeRequired];
  if (compact != _compact) {
    [self.debugLogger
        logEvent:[ComposeboxDebuggerEvent
                     composeboxGeneralEvent:
                         compact ? composebox_debugger::event::Composebox::
                                       kCompactModeEnabled
                                 : composebox_debugger::event::Composebox::
                                       kCompactModeDisabled]];
  }
  [self.consumer setCompact:compact];
  _compact = compact;
}

/// Recomputes `_uiInputState` and pushes updated controls and state to the
/// consumer. Does not notify `self.delegate` so favicon, item, and WebState
/// refreshes don't recreate `ComposeboxMenuCoordinator` while a menu is open.
- (void)updateUIInputState {
  _uiInputState = [self computeUIInputState];
  [self commitUIUpdates];
  [self.consumer setUIInputState:_uiInputState];
}

// Pushes the batched UI updates to the consumer.
- (void)commitUIUpdates {
  _isUpdatingCompactMode = YES;

  [self updateButtonsVisibility];
  [self updateCompactMode];

  _isUpdatingCompactMode = NO;
}

#pragma mark - ComposeboxInputStateManagerDelegate

- (void)inputStateManager:(ComposeboxInputStateManager*)manager
             didChangeMode:(ComposeboxMode)mode
    invalidatedAttachments:(NSArray<ComposeboxInputItem*>*)invalidatedItems {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);

  for (ComposeboxInputItem* item in invalidatedItems) {
    // Cancels the page context extraction of the item's tab, if in flight.
    _pageContextWrappers.erase(item.identifier);
    _latestTabSelectionMapping.erase(item.identifier);
    // Removes the invalidated item's server-side context before removing it
    // from `_items`.
    [self removeItemFromSession:item];
  }
  [_items removeItems:invalidatedItems];
  // Kept images still hold their upload indexes.
  if (mode == ComposeboxMode::kRegularSearch && _items.empty) {
    _imageUploadCount = 0;
  }

  if (invalidatedItems.count > 0) {
    [self notifyContextChanged];
    [self updateAwaitingAttachmentSignalsState];
  }

  BOOL transitionedToAIMode = mode != ComposeboxMode::kRegularSearch &&
                              _previousMode == ComposeboxMode::kRegularSearch;

  if (transitionedToAIMode) {
    [self.metricsRecorder
        recordTextEditedBeforeAiMode:(_userInputInProgress && _hasText)];
  }
  _previousMode = mode;
  _uiInputState = [self computeUIInputState];
  [self reloadSuggestions];
}

- (void)inputStateManagerDidUpdateUIState:
    (ComposeboxInputStateManager*)manager {
  _uiInputState = [self computeUIInputState];
  [self.delegate inputStateManagerDidUpdateUIState];
  [self commitUIUpdates];
  [self.consumer setUIInputState:_uiInputState];
}

#pragma mark - SearchEngineObserving

- (void)searchEngineChanged {
  lens_availability::CheckAndLogAvailabilityForLensEntryPoint(
      LensEntrypoint::Composebox, [_stateManager isDSEGoogle]);
  [self commitUIUpdates];
}

- (void)templateURLServiceShuttingDown:(TemplateURLService*)urlService {
  CHECK_EQ(urlService, _templateURLService);
  _templateURLService = nullptr;
}

#pragma mark - TextFieldViewContainingHeightDelegate

- (void)textFieldViewContaining:(UIView<TextFieldViewContaining>*)sender
                didChangeHeight:(CGFloat)height {
  // Prevent re-entrant calls if `_isMultiline` changes when updating compact
  // mode.
  if (_isUpdatingCompactMode) {
    return;
  }
  _isMultiline = sender.numberOfLines > 1;
  [self commitUIUpdates];
  [self.consumer updatePreferredContentSizeForNewTextFieldHeight];
}

#pragma mark - ComposeboxInputItemCollectionDelegate

- (void)composeboxInputItemCollectionDidUpdateItems:
    (ComposeboxInputItemCollection*)composeboxInputItemCollection {
  [self updateConsumerItems];
  ComposeboxUIInputState* previousState = _uiInputState;
  [_stateManager onItemsUpdated];
  // `_stateManager` may synchronously switch tool mode and replace
  // `_uiInputState` via `-inputStateManagerDidUpdateUIState:`. Refresh now
  // only if it didn't.
  if (_uiInputState == previousState) {
    [self updateUIInputState];
  }
  [self maybeRunPendingSendCallback];
}

#pragma mark - VoiceSearchDelegate

- (void)voiceSearchDidReceiveSearchQuery:(NSString*)query {
  [self sendVoiceSearchQuery:query];
}

#pragma mark - ComposeboxQueryContextualizerDelegate

- (GURL)tabURLForTabID:(contextual_tasks::QueryContextualizer::TabId)tabID {
  // No-op. Recontextualization is only needed for the contextual-tasks
  // composebox handler.
  return GURL();
}

- (SessionID)tabSessionIDForTabID:
    (contextual_tasks::QueryContextualizer::TabId)tabID {
  // No-op. Recontextualization is only needed for the contextual-tasks
  // composebox handler.
  return SessionID::InvalidValue();
}

- (void)
    getPageContextForTabID:(contextual_tasks::QueryContextualizer::TabId)tabID
                  callback:(base::OnceCallback<void(
                                std::unique_ptr<lens::ContextualInputData>)>)
                               callback {
  // No-op. Recontextualization is only needed for the contextual-tasks
  // composebox handler.
  if (callback) {
    std::move(callback).Run(nullptr);
  }
}

- (bool)isTabValid:(contextual_tasks::QueryContextualizer::TabId)tabID {
  // No-op. Recontextualization is only needed for the contextual-tasks
  // composebox handler.
  return false;
}

- (std::optional<lens::ImageEncodingOptions>)tabViewportEncodingOptions {
  // No-op. Recontextualization is only needed for the contextual-tasks
  // composebox handler.
  return std::nullopt;
}

- (contextual_search::ContextualSearchSessionHandle*)getOrCreateSessionHandle {
  return _contextualSearchSession.get();
}

#pragma mark - WebStateDeferredExecutorDelegate

- (void)webStateDeferredExecutor:(WebStateDeferredExecutor*)executor
                willLoadWebState:(web::WebState*)webState {
  ComposeboxDebuggerEvent* event = [ComposeboxDebuggerEvent
       tabEvent:composebox_debugger::event::Tabs::kWillLoadTab
      withTitle:base::SysUTF16ToNSString(webState->GetTitle())
          tabID:webState->GetUniqueIdentifier().identifier()];
  [self.debugLogger logEvent:event];
}

- (void)webStateDeferredExecutor:(WebStateDeferredExecutor*)executor
                 didLoadWebState:(web::WebState*)webState
                         success:(BOOL)success {
  composebox_debugger::event::Tabs tabEvent =
      success ? composebox_debugger::event::Tabs::kDidLoadTab
              : composebox_debugger::event::Tabs::kFailedToLoadTab;
  ComposeboxDebuggerEvent* event = [ComposeboxDebuggerEvent
       tabEvent:tabEvent
      withTitle:base::SysUTF16ToNSString(webState->GetTitle())
          tabID:webState->GetUniqueIdentifier().identifier()];
  [self.debugLogger logEvent:event];
}

- (void)webStateDeferredExecutor:(WebStateDeferredExecutor*)executor
        willForceRealizeWebState:(web::WebState*)webState {
  ComposeboxDebuggerEvent* event = [ComposeboxDebuggerEvent
       tabEvent:composebox_debugger::event::Tabs::kWillRealizeTab
      withTitle:base::SysUTF16ToNSString(webState->GetTitle())
          tabID:webState->GetUniqueIdentifier().identifier()];
  [self.debugLogger logEvent:event];
}

- (void)webStateDeferredExecutor:(WebStateDeferredExecutor*)executor
         didForceRealizeWebState:(web::WebState*)webState {
  ComposeboxDebuggerEvent* event = [ComposeboxDebuggerEvent
       tabEvent:composebox_debugger::event::Tabs::kDidRealizeTab
      withTitle:base::SysUTF16ToNSString(webState->GetTitle())
          tabID:webState->GetUniqueIdentifier().identifier()];
  [self.debugLogger logEvent:event];
}

#pragma mark - WebStateListObserving

// Refreshes the current-tab favicon, auto-attached tab item, and cached UI
// input state after the active WebState changes, navigates, or finishes
// loading.
- (void)handleActiveWebStateUpdatedResettingFavicon:(BOOL)resetFavicon {
  if (resetFavicon) {
    _currentTabFavicon = nil;
  }
  if (!_currentTabFavicon && [self canAttachActiveTab]) {
    [self extractFaviconForCurrentTab];
  }
  ComposeboxUIInputState* previousState = _uiInputState;
  [self updateAutoAttachedCurrentTabIfNeeded];
  // Auto-attaching or detaching the current tab may synchronously replace
  // `_uiInputState` via the item-collection update callback. Refresh now only
  // if it didn't.
  if (_uiInputState == previousState) {
    [self updateUIInputState];
  }
}

- (void)didChangeWebStateList:(WebStateList*)webStateList
                       change:(const WebStateListChange&)change
                       status:(const WebStateListStatus&)status {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  if (_entrypoint != ComposeboxEntrypoint::kCobrowse) {
    return;
  }

  if (status.active_web_state_change()) {
    [self handleActiveWebStateUpdatedResettingFavicon:YES];
  }

  switch (change.type()) {
    case WebStateListChange::Type::kDetach: {
      const WebStateListChangeDetach& detachChange =
          change.As<WebStateListChangeDetach>();
      [self handleDetachedWebState:detachChange.detached_web_state()];
      break;
    }
    default:
      break;
  }
}

- (void)webStateListDestroyed:(WebStateList*)webStateList {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  _allWebStateObservationForwarder.reset();
  _webStateObserverBridge.reset();
  if (_webStateList && _webStateListObserver) {
    _webStateList->RemoveObserver(_webStateListObserver.get());
    _webStateListObserver.reset();
  }
  _webStateList = nullptr;
}

#pragma mark - CRWWebStateObserver

- (void)webState:(web::WebState*)webState
    didFinishNavigation:(web::NavigationContext*)navigationContext {
  if (_entrypoint != ComposeboxEntrypoint::kCobrowse) {
    return;
  }
  BOOL committedCrossDocument =
      !navigationContext || (navigationContext->HasCommitted() &&
                             !navigationContext->IsSameDocument());
  if (committedCrossDocument) {
    [self handleNavigatedWebState:webState];
  }
  if (_webStateList && webState == _webStateList->GetActiveWebState()) {
    [self handleActiveWebStateUpdatedResettingFavicon:committedCrossDocument];
  }
}

- (void)webStateDidStopLoading:(web::WebState*)webState {
  if (_entrypoint != ComposeboxEntrypoint::kCobrowse) {
    return;
  }
  if (_webStateList && webState == _webStateList->GetActiveWebState()) {
    [self handleActiveWebStateUpdatedResettingFavicon:NO];
  }
}

- (void)webStateDestroyed:(web::WebState*)webState {
  _userRemovedWebStateIDs.erase(webState->GetUniqueIdentifier());
}

#pragma mark - Testing

- (void)setPageContextWrapperFactoryForTesting:
    (PageContextWrapperFactory*)factory {
  _pageContextWrapperFactory =
      factory ? factory : &DefaultPageContextWrapperFactory::GetInstance();
}

- (BOOL)isWebStateIDRemovedByUser:(web::WebStateID)webStateID {
  return _userRemovedWebStateIDs.contains(webStateID);
}

@end
