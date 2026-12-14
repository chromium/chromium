// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/sharing/ui_bundled/sharing_coordinator.h"

#import <optional>

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/files/file_util.h"
#import "base/ios/block_types.h"
#import "base/metrics/histogram_macros.h"
#import "base/scoped_observation.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/thread_pool.h"
#import "base/threading/scoped_blocking_call.h"
#import "components/enterprise/connectors/core/cloud_content_scanning/files_request_handler_base.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/cloud_content_scanning_helper.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state_observer.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer_bridge.h"
#import "ios/chrome/browser/shared/public/commands/activity_service_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/qr_generation_commands.h"
#import "ios/chrome/browser/shared/public/commands/share_download_overlay_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/ui/util/url_with_title.h"
#import "ios/chrome/browser/sharing/model/share_file_download_tab_helper.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/activity_service_coordinator.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/activity_service_presentation.h"
#import "ios/chrome/browser/sharing/ui_bundled/qr_generator/qr_generator_coordinator.h"
#import "ios/chrome/browser/sharing/ui_bundled/share_download_overlay_coordinator.h"
#import "ios/chrome/browser/sharing/ui_bundled/share_file_download_metrics.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_coordinator_delegate.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_params.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_utils.h"
#import "ios/web/public/download/crw_web_view_download.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_observer_bridge.h"
#import "url/gurl.h"

// Exposes methods to allow calling the from helper free functions.
@interface SharingCoordinator (ForHelperFunction)

// Starts the download if `destinationDirectory` is not nil. If not, show the
// share menu without file options.
- (void)startDownloadForWebState:(web::WebState*)webState
            destinationDirectory:(NSString*)destinationDirectory;

// The download is successful and should proceed.
- (void)downloadShouldProceed:(BOOL)shouldProceed;

@end

namespace {

// The path in the temp directory containing documents that are to be opened in
// other applications.
static NSString* const kDocumentsTemporaryPath = @"OpenIn";

// Returns the temporary path where documents are stored.
NSString* GetTemporaryDocumentDirectory() {
  return [NSTemporaryDirectory()
      stringByAppendingPathComponent:kDocumentsTemporaryPath];
}

// Ensures the destination directory is created. Returns `nil` if the directory
// was not created successfully.
NSString* CreateUniqueDestinationDirectory() {
  NSString* temporary_directory_path = GetTemporaryDocumentDirectory();
  NSString* destination_directory_path = [temporary_directory_path
      stringByAppendingPathComponent:[[NSUUID UUID] UUIDString]];
  base::File::Error error;
  if (!CreateDirectoryAndGetError(
          base::apple::NSStringToFilePath(destination_directory_path),
          &error)) {
    DLOG(ERROR) << "Error creating destination dir: " << error;
    return nil;
  }
  return destination_directory_path;
}

// Remove a directory created using CreateUniqueDestinationDirectory().
void RemoveUniqueDestinationDirectory(NSString* destination_directory_path) {
  if (destination_directory_path.length == 0) {
    return;
  }
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::WILL_BLOCK);
  std::ignore = base::DeletePathRecursively(
      base::apple::NSStringToFilePath(destination_directory_path));
}

// Starts download for `weak_web_state` if `directory_created` using
// `coordinator`.
void StartDownloadForWebState(__weak SharingCoordinator* coordinator,
                              base::WeakPtr<web::WebState> weak_web_state,
                              NSString* destination_directory) {
  if (web::WebState* web_state = weak_web_state.get()) {
    [coordinator startDownloadForWebState:web_state
                     destinationDirectory:destination_directory];
  }
}

void DownloadShouldProceed(__weak SharingCoordinator* coordinator,
                           BOOL should_proceed) {
  [coordinator downloadShouldProceed:should_proceed];
}

// Returns true if `level` represents a backgrounded or disconnected scene.
// `SceneActivationLevelForegroundInactive` is excluded because presenting the
// share sheet or system overlays enters that state and must not cancel or
// dismiss sharing.
bool IsSceneBackgrounded(SceneActivationLevel level) {
  return level < SceneActivationLevelForegroundInactive;
}

// Returns true if `params` shares the active tab's page or downloaded file,
// rather than a standalone image or explicit URL list.
bool IsSharingCurrentPageOrFile(SharingParams* params) {
  if (params.image) {
    return false;
  }
  if (params.filePath) {
    return true;
  }
  for (URLWithTitle* url_with_title in params.URLs) {
    if (!url_with_title.URL.is_empty()) {
      return false;
    }
  }
  return true;
}

}  // namespace

@interface SharingCoordinator () <ActivityServicePresentation,
                                  CRWWebStateObserver,
                                  CRWWebViewDownloadDelegate,
                                  QRGenerationCommands,
                                  SceneStateObserver,
                                  ShareDownloadOverlayCommands,
                                  WebStateListObserving>

@property(nonatomic, strong)
    ActivityServiceCoordinator* activityServiceCoordinator;

// Coordinator that manage the overlay view displayed while downloading the
// file.
@property(nonatomic, strong) ShareDownloadOverlayCoordinator* overlay;

@property(nonatomic, strong) QRGeneratorCoordinator* qrGeneratorCoordinator;

@property(nonatomic, strong) SharingParams* params;

// Path where the downloaded file is saved.
@property(nonatomic, strong) NSURL* fileNSURL;

// String where the downloaded file is saved.
@property(nonatomic, copy) NSString* filePath;

// CRWWebViewDownload instance that handle download interactions.
@property(nonatomic, strong) id<CRWWebViewDownload> download;

// YES if the file download was canceled.
@property(nonatomic, assign) BOOL isDownloadCanceled;

// YES if the file download is in the process of cancelling.
@property(nonatomic, assign) BOOL isCancelling;

// YES if this coordinator should be restarted.
@property(nonatomic, assign) BOOL shouldRestartCoordinator;

// Command dispatcher.
@property(nonatomic, strong) CommandDispatcher* dispatcher;

@end

@implementation SharingCoordinator {
  scoped_refptr<base::SequencedTaskRunner> _taskRunner;
  // The bridge to observe the WebStateList.
  std::unique_ptr<WebStateListObserverBridge> _webStateListObserverBridge;
  // Bridge and scoped observation for the originating `WebState`.
  // `_webStateObserverBridge` must be declared before `_webStateObservation`
  // so it outlives the scoped observation, which holds a raw pointer to it.
  std::unique_ptr<web::WebStateObserverBridge> _webStateObserverBridge;
  std::unique_ptr<base::ScopedObservation<web::WebState, web::WebStateObserver>>
      _webStateObservation;
  // Scene state observed for backgrounding transitions.
  __weak SceneState* _observedSceneState;
  // Whether the coordinator has been stopped.
  BOOL _stopped;
  // The source item for the presentation.
  id<UIPopoverPresentationControllerSourceItem> _sourceItem;
  // The source view for the presentation.
  UIView* _sourceView;
  // The source rect in the _sourceView for the presentation.
  CGRect _sourceRect;
  // Enterprise content scanning resources.
  std::unique_ptr<enterprise_connectors::FileDownloadScanningResources>
      _scanningResources;
  // The webstate that initiates the sharing action.
  base::WeakPtr<web::WebState> _originatingWebState;
  // The GURL of the download.
  GURL _downloadGURL;
  // The path to the directory where the download is saved.
  NSString* _destinationDirectory;
}

- (instancetype)
    initWithBaseViewController:(UIViewController*)viewController
                       browser:(Browser*)browser
                        params:(SharingParams*)params
                    sourceItem:(id<UIPopoverPresentationControllerSourceItem>)
                                   sourceItem {
  DCHECK(params);
  if ((self = [super initWithBaseViewController:viewController
                                        browser:browser])) {
    _params = params;
    _sourceItem = sourceItem;
    _taskRunner = base::ThreadPool::CreateSequencedTaskRunner(
        {base::TaskPriority::USER_VISIBLE, base::MayBlock()});
  }
  return self;
}

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                                    params:(SharingParams*)params
                                sourceView:(UIView*)sourceView
                                sourceRect:(CGRect)sourceRect {
  DCHECK(params);
  if ((self = [super initWithBaseViewController:viewController
                                        browser:browser])) {
    _params = params;
    _sourceView = sourceView;
    _sourceRect = sourceRect;
    _taskRunner = base::ThreadPool::CreateSequencedTaskRunner(
        {base::TaskPriority::USER_VISIBLE, base::MayBlock()});
  }
  return self;
}

// The behaviour is predictable: the coordinator will be stopped, either right
// now or delayed (in -cancelDownload method). If we are already in the process
// of cancelling a download, do not call this again.
- (void)cancelIfNecessaryAndCreateNewCoordinatorFromView:(UIView*)shareButton {
  // Download has been cancelled or currently not download (so no overlay).
  if (self.isDownloadCanceled || !self.overlay) {
    // Stop the coordinator now.
    [self stopAndStartNewCoordinatorFromView:shareButton];
  } else if (!self.isCancelling) {
    // Delay stopping the coordinator after the download has been cancelled.
    self.shouldRestartCoordinator = YES;
    [self cancelDownloadFromView:shareButton];
  }
}

// Stop this coordinator and start a new one.
- (void)stopAndStartNewCoordinatorFromView:(UIView*)shareButton {
  id<ActivityServiceCommands> activityServiceHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), ActivityServiceCommands);
  [activityServiceHandler stopAndStartSharingCoordinatorFromView:shareButton];
}

#pragma mark - ChromeCoordinator

- (void)start {
  SceneState* sceneState = self.sceneState;
  if (sceneState && IsSceneBackgrounded(sceneState.activationLevel)) {
    [self requestStop];
    return;
  }

  WebStateList* webStateList = self.browser->GetWebStateList();
  web::WebState* activeWebState = webStateList->GetActiveWebState();
  const BOOL sharingCurrentPageOrFile = IsSharingCurrentPageOrFile(self.params);
  if (sharingCurrentPageOrFile && !HasCommittedVisibleURL(activeWebState)) {
    [self requestStop];
    return;
  }

  _observedSceneState = sceneState;
  [_observedSceneState addObserver:self];

  _webStateListObserverBridge =
      std::make_unique<WebStateListObserverBridge>(self);
  webStateList->AddObserver(_webStateListObserverBridge.get());

  if (sharingCurrentPageOrFile) {
    CHECK(activeWebState);
    _originatingWebState = activeWebState->GetWeakPtr();
    _webStateObserverBridge =
        std::make_unique<web::WebStateObserverBridge>(self);
    _webStateObservation = std::make_unique<
        base::ScopedObservation<web::WebState, web::WebStateObserver>>(
        _webStateObserverBridge.get());
    _webStateObservation->Observe(activeWebState);

    if (ShareFileDownloadTabHelper::ShouldDownload(activeWebState)) {
      // Creating the directory can block the main thread, so perform it on a
      // background sequence, then on current sequence complete the workflow.
      __weak SharingCoordinator* weakSelf = self;
      _taskRunner->PostTaskAndReplyWithResult(
          FROM_HERE, base::BindOnce(&CreateUniqueDestinationDirectory),
          base::BindOnce(&StartDownloadForWebState, weakSelf,
                         _originatingWebState));
      return;
    }
  }

  [self startActivityService];
}

- (void)stop {
  if (_stopped) {
    return;
  }
  _stopped = YES;
  self.shouldRestartCoordinator = NO;

  [self.download cancelDownload:nil];
  [self stopDisplayDownloadOverlay];
  if (_webStateListObserverBridge) {
    if (self.browser) {
      self.browser->GetWebStateList()->RemoveObserver(
          _webStateListObserverBridge.get());
    }
    _webStateListObserverBridge.reset();
  }
  [self activityServiceDidEndPresenting];
  [self hideQRCode];
  [self cleanUpAnalysisResources];
  _originatingWebState = nullptr;
  _sourceItem = nil;
  _sourceView = nil;
  _sourceRect = CGRectZero;
}

#pragma mark - ActivityServicePresentation

- (void)activityServiceDidEndPresenting {
  [_observedSceneState removeObserver:self];
  _observedSceneState = nil;
  _webStateObservation.reset();
  _webStateObserverBridge.reset();

  [self.activityServiceCoordinator stop];
  self.activityServiceCoordinator = nil;
  if (_destinationDirectory) {
    _taskRunner->PostTask(FROM_HERE,
                          base::BindOnce(&RemoveUniqueDestinationDirectory,
                                         _destinationDirectory));
    _destinationDirectory = nil;
  }
}

#pragma mark - CRWWebStateObserver

- (void)webState:(web::WebState*)webState
    didFinishNavigation:(web::NavigationContext*)navigationContext {
  if (navigationContext->HasCommitted()) {
    [self requestStop];
  }
}

- (void)webStateDestroyed:(web::WebState*)webState {
  _webStateObservation.reset();
  _webStateObserverBridge.reset();
  [self requestStop];
}

#pragma mark - SceneStateObserver

- (void)sceneState:(SceneState*)sceneState
    transitionedToActivationLevel:(SceneActivationLevel)level {
  if (IsSceneBackgrounded(level)) {
    [self requestStop];
  }
}

#pragma mark - WebStateListObserving

- (void)didChangeWebStateList:(WebStateList*)webStateList
                       change:(const WebStateListChange&)change
                       status:(const WebStateListStatus&)status {
  if (status.active_web_state_change() &&
      IsSharingCurrentPageOrFile(self.params)) {
    if (!_originatingWebState ||
        _originatingWebState.get() != status.new_active_web_state) {
      [self requestStop];
    }
  }
}

- (void)webStateListDestroyed:(WebStateList*)webStateList {
  if (_webStateListObserverBridge) {
    webStateList->RemoveObserver(_webStateListObserverBridge.get());
    _webStateListObserverBridge.reset();
  }
  [self requestStop];
}

#pragma mark - QRGenerationCommands

- (void)showQRCode:(GenerateQRCodeCommand*)command {
  if (_stopped) {
    return;
  }
  self.qrGeneratorCoordinator = [[QRGeneratorCoordinator alloc]
      initWithBaseViewController:self.baseViewController
                         browser:self.browser
                           title:command.title
                             URL:command.URL
                         handler:self];
  [self.qrGeneratorCoordinator start];
}

- (void)hideQRCode {
  [self.qrGeneratorCoordinator stop];
  self.qrGeneratorCoordinator = nil;
}

#pragma mark - Private Methods

// Requests that the delegate stop and release this coordinator.
- (void)requestStop {
  if (_stopped) {
    return;
  }
  [self.delegate sharingCoordinatorShouldStop:self];
}

- (void)startDownloadForWebState:(web::WebState*)webState
            destinationDirectory:(NSString*)destinationDirectory {
  if (_stopped) {
    if (destinationDirectory) {
      _taskRunner->PostTask(FROM_HERE,
                            base::BindOnce(&RemoveUniqueDestinationDirectory,
                                           destinationDirectory));
    }
    return;
  }
  if (destinationDirectory) {
    _destinationDirectory = destinationDirectory;
    [self startDisplayDownloadOverlayOnWebView:webState];
    [self startDownloadFromWebState:webState];
  } else {
    [self startActivityService];
  }
}

// Starts the share menu feature.
- (void)startActivityService {
  if (_stopped) {
    return;
  }
  SharingParams* params = self.params;
  if (IsSharingCurrentPageOrFile(params)) {
    web::WebState* activeWebState =
        self.browser->GetWebStateList()->GetActiveWebState();
    if (!_originatingWebState || _originatingWebState.get() != activeWebState) {
      [self requestStop];
      return;
    }
  }

  if (_sourceItem) {
    self.activityServiceCoordinator = [[ActivityServiceCoordinator alloc]
        initWithBaseViewController:self.baseViewController
                           browser:self.browser
                            params:params
                        sourceItem:_sourceItem];
  } else {
    self.activityServiceCoordinator = [[ActivityServiceCoordinator alloc]
        initWithBaseViewController:self.baseViewController
                           browser:self.browser
                            params:params
                        sourceView:_sourceView
                        sourceRect:_sourceRect];
  }

  self.activityServiceCoordinator.presentationProvider = self;
  self.activityServiceCoordinator.scopedHandler = self;

  [self.activityServiceCoordinator start];
}

// Returns YES if the file located at `URL` can be read.
- (BOOL)hasValidFileAtURL:(NSURL*)URL {
  if (!URL) {
    return false;
  }

  return [[NSFileManager defaultManager] isReadableFileAtPath:URL.path];
}

// Starts downloading the file currently displayed at path `self.filePath`.
- (void)startDownloadFromWebState:(web::WebState*)webState {
  self.isDownloadCanceled = NO;
  ShareFileDownloadTabHelper* helper =
      ShareFileDownloadTabHelper::FromWebState(webState);
  CHECK(_destinationDirectory);
  self.filePath = [_destinationDirectory
      stringByAppendingPathComponent:base::SysUTF16ToNSString(
                                         helper->GetFileNameSuggestion())];
  self.fileNSURL = [NSURL fileURLWithPath:self.filePath];
  _downloadGURL = webState->GetLastCommittedURL();

  __weak SharingCoordinator* weakSelf = self;
  webState->DownloadCurrentPage(self.filePath, self,
                                ^(id<CRWWebViewDownload> download) {
                                  weakSelf.download = download;
                                });
}

// Shows an overlayed spinner on the top view to indicate that a file download
// is in progress.
- (void)startDisplayDownloadOverlayOnWebView:(web::WebState*)currentWebState {
  self.dispatcher = self.browser->GetCommandDispatcher();
  [self.dispatcher
      startDispatchingToTarget:self
                   forProtocol:@protocol(ShareDownloadOverlayCommands)];
  self.overlay = [[ShareDownloadOverlayCoordinator alloc]
      initWithBaseViewController:self.baseViewController
                         browser:self.browser
                         webView:currentWebState->GetView()];
  [self.overlay start];
}

// Download is successful and should proceed.
- (void)downloadShouldProceed:(BOOL)shouldProceed {
  if (_stopped) {
    return;
  }
  // Remember to clean up the analysis resources before early return if download
  // is interrupted. Otherwise, leaving the resources to be alive because we
  // might need them to report warning bypass.
  if (self.isDownloadCanceled) {
    [self cleanUpAnalysisResources];
    return;
  }

  [self stopDisplayDownloadOverlay];
  if (shouldProceed) {
    // This will only report when scan result is WARNING and bypassed.
    if (_scanningResources) {
      _scanningResources->files_request_handler->ReportWarningBypass(
          /*user_justification=*/std::nullopt);
    }

    // Clean up analysis resources before starting the activity service, which
    // may synchronously request teardown and deallocate `self`.
    [self cleanUpAnalysisResources];
    UMA_HISTOGRAM_ENUMERATION(kOpenInDownloadHistogram,
                              OpenInDownloadResult::kSucceeded);
    [self startActivityService];
  } else {
    [self cleanUpAnalysisResources];
    UMA_HISTOGRAM_ENUMERATION(kOpenInDownloadHistogram,
                              OpenInDownloadResult::kCanceled);
    [self requestStop];
  }
}

// Removes `self.overlay` from the top view of the application.
- (void)stopDisplayDownloadOverlay {
  [self.overlay stop];
  self.overlay = nil;
  [self.dispatcher stopDispatchingToTarget:self];
}

// Called to process the finished download. The sharesheet will open normally
// for non-enterprise users. For enterprise users, the downloaded file will be
// scanned and receive a verdict and there will be 3 scenarios:
// 1. ALLOW: Sharesheet opens normally.
// 2. BLOCK: Sharesheet will be disabled for this download and a snackbar
//           message will inform the user that it is blocked by their
//           organization policy.
// 3. WARN: Warning dialog will show and let the user choose to proceed or
//          dismiss.
- (void)processCompleteDownload {
  if (!_originatingWebState) {
    return;
  }

  __weak SharingCoordinator* weakSelf = self;
  _scanningResources = enterprise_connectors::PrepareCloudContentScanning(
      _originatingWebState.get(), _downloadGURL,
      base::apple::NSStringToFilePath(self.filePath),
      enterprise_connectors::TriggerType::kShareSheet,
      base::BindOnce(&DownloadShouldProceed, weakSelf));

  if (_scanningResources) {
    _scanningResources->files_request_handler->UploadData();
  }
}

- (void)cleanUpAnalysisResources {
  _scanningResources.reset();
  _downloadGURL = GURL();
}

#pragma mark - CRWWebViewDownloadDelegate

- (void)downloadDidFinish {
  if (_stopped || self.isDownloadCanceled) {
    [self cleanUpAnalysisResources];
    return;
  }
  self.params.filePath = self.fileNSURL;
  [self processCompleteDownload];
}

- (void)downloadDidFailWithError:(NSError*)error {
  if (_stopped) {
    return;
  }

  [self cleanUpAnalysisResources];

  if (self.isDownloadCanceled) {
    return;
  }
  [self stopDisplayDownloadOverlay];
  UMA_HISTOGRAM_ENUMERATION(kOpenInDownloadHistogram,
                            OpenInDownloadResult::kFailed);
  [self startActivityService];
}

#pragma mark - ShareDownloadOverlayCommands

- (void)cancelDownload {
  [self cancelDownloadFromView:nil];
}

#pragma mark - Private

// Cancels the current download. If `shareButton` is not nil and
// `self.shouldRestartCoordinator` is true, restart the coordinator as if
// `shareButton` was tapped.
- (void)cancelDownloadFromView:(UIView*)shareButton {
  [self stopDisplayDownloadOverlay];
  self.isCancelling = YES;
  [self cleanUpAnalysisResources];
  UMA_HISTOGRAM_ENUMERATION(kOpenInDownloadHistogram,
                            OpenInDownloadResult::kCanceled);

  __weak SharingCoordinator* weakSelf = self;
  [self.download cancelDownload:^{
    [weakSelf downloadWasCancelledFromView:shareButton];
  }];
}

// Called when the download was cancelled to restart the coordinator if needed.
- (void)downloadWasCancelledFromView:(UIView*)shareButton {
  self.isDownloadCanceled = YES;
  self.isCancelling = NO;
  if (_stopped) {
    return;
  }
  if (self.shouldRestartCoordinator) {
    // Self will be destroyed after this call so it should not be used
    // anymore.
    [self stopAndStartNewCoordinatorFromView:shareButton];
  }
}

@end
