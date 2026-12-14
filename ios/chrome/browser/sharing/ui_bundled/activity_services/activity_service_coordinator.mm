// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/sharing/ui_bundled/activity_services/activity_service_coordinator.h"

#import <LinkPresentation/LinkPresentation.h>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/memory/weak_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "components/bookmarks/browser/bookmark_model.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_model_factory.h"
#import "ios/chrome/browser/default_browser/promo/non_modal/model/non_modal_default_browser_promo_scheduler_scene_agent.h"
#import "ios/chrome/browser/reading_list/model/reading_list_browser_agent.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service_factory.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/bookmarks_commands.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/find_in_page_commands.h"
#import "ios/chrome/browser/shared/public/commands/help_commands.h"
#import "ios/chrome/browser/shared/public/commands/qr_generation_commands.h"
#import "ios/chrome/browser/shared/public/commands/send_tab_to_self_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/activity_service_mediator.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/activity_service_presentation.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/canonical_url_retriever.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/data/chrome_activity_file_source.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/data/chrome_activity_image_source.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/data/chrome_activity_item_source.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/data/chrome_activity_text_source.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/data/chrome_activity_url_source.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/data/share_file_data.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/data/share_image_data.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/data/share_to_data.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/data/share_to_data_builder.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_params.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_utils.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/sync/model/send_tab_to_self_sync_service_factory.h"
#import "ios/chrome/browser/web/model/web_navigation_browser_agent.h"
#import "ios/web/public/web_state.h"
#import "net/base/apple/url_conversions.h"
#import "url/gurl.h"

namespace {

// MIME type of PDF.
const char kMimeTypePDF[] = "application/pdf";

// Point size to use when getting custom symbol for app icon.
constexpr CGFloat kAppIconPointSize = 80;

// Completion block invoked with the validated `WebState` and `ShareToData`
// after canonical URL retrieval succeeds.
using ShareDataCompletion = void (^)(web::WebState* webState,
                                     ShareToData* data);

}  // namespace

@interface ActivityServiceCoordinator ()

@property(nonatomic, strong) ActivityServiceMediator* mediator;

@property(nonatomic, strong) UIActivityViewController* viewController;

// Parameters determining the activity flow and values.
@property(nonatomic, strong) SharingParams* params;

// Whether the coordinator is linked to an incognito browser.
@property(nonatomic, assign) BOOL incognito;

@end

@implementation ActivityServiceCoordinator {
  // The source item for the presentation.
  id<UIPopoverPresentationControllerSourceItem> _sourceItem;
  // The source view for the presentation.
  UIView* _sourceView;
  // The source rect in the _sourceView for the presentation.
  CGRect _sourceRect;
  // Whether the coordinator has been stopped.
  BOOL _stopped;
}

- (instancetype)
    initWithBaseViewController:(UIViewController*)baseViewController
                       browser:(Browser*)browser
                        params:(SharingParams*)params
                    sourceItem:(id<UIPopoverPresentationControllerSourceItem>)
                                   sourceItem {
  DCHECK(params);
  if ((self = [super initWithBaseViewController:baseViewController
                                        browser:browser])) {
    _params = params;
    _sourceItem = sourceItem;
  }
  return self;
}

- (instancetype)initWithBaseViewController:(UIViewController*)baseViewController
                                   browser:(Browser*)browser
                                    params:(SharingParams*)params
                                sourceView:(UIView*)sourceView
                                sourceRect:(CGRect)sourceRect {
  DCHECK(params);
  if ((self = [super initWithBaseViewController:baseViewController
                                        browser:browser])) {
    _params = params;
    _sourceView = sourceView;
    _sourceRect = sourceRect;
  }
  return self;
}

#pragma mark - Public methods

- (void)start {
  _stopped = NO;

  CommandDispatcher* dispatcher = self.browser->GetCommandDispatcher();
  id<BrowserCoordinatorCommands> browserHandler =
      HandlerForProtocol(dispatcher, BrowserCoordinatorCommands);
  id<FindInPageCommands> findInPageHandler =
      HandlerForProtocol(dispatcher, FindInPageCommands);
  id<SendTabToSelfCommands> sendTabToSelfHandler =
      HandlerForProtocol(dispatcher, SendTabToSelfCommands);

  ProfileIOS* profile = self.profile;
  self.incognito = profile->IsOffTheRecord();
  bookmarks::BookmarkModel* bookmarkModel =
      ios::BookmarkModelFactory::GetForProfile(profile);
  id<BookmarksCommands> bookmarksHandler =
      HandlerForProtocol(dispatcher, BookmarksCommands);
  id<HelpCommands> helpHandler = HandlerForProtocol(dispatcher, HelpCommands);
  WebNavigationBrowserAgent* agent =
      WebNavigationBrowserAgent::FromBrowser(self.browser);
  ReadingListBrowserAgent* readingListBrowserAgent =
      ReadingListBrowserAgent::FromBrowser(self.browser);
  signin::IdentityManager* identityManager =
      IdentityManagerFactory::GetForProfile(profile);
  NSString* userGivenName = nil;
  if (identityManager) {
    AccountInfo accountInfo = identityManager->FindExtendedAccountInfo(
        identityManager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin));
    std::optional<std::string_view> givenName = accountInfo.GetGivenName();
    if (givenName && !givenName->empty()) {
      userGivenName = base::SysUTF8ToNSString(*givenName);
    } else {
      std::optional<std::string_view> fullName = accountInfo.GetFullName();
      if (fullName && !fullName->empty()) {
        userGivenName = base::SysUTF8ToNSString(*fullName);
      }
    }
  }

  self.mediator = [[ActivityServiceMediator alloc]
        initWithBrowserHandler:browserHandler
             findInPageHandler:findInPageHandler
          sendTabToSelfHandler:sendTabToSelfHandler
              bookmarksHandler:bookmarksHandler
                   helpHandler:helpHandler
           qrGenerationHandler:self.scopedHandler
                   prefService:profile->GetPrefs()
                 bookmarkModel:bookmarkModel
            baseViewController:self.baseViewController
               navigationAgent:agent
       readingListBrowserAgent:readingListBrowserAgent
      sendTabToSelfSyncService:SendTabToSelfSyncServiceFactory::GetForProfile(
                                   profile)
             pasteboardService:PasteboardServiceFactory::GetForProfile(profile)
                 userGivenName:userGivenName];

  SceneState* sceneState = self.browser->GetSceneState();
  self.mediator.promoScheduler = [NonModalDefaultBrowserPromoSchedulerSceneAgent
      agentFromScene:sceneState];

  [self.mediator shareStartedWithScenario:self.params.scenario];

  // Image item
  if (self.params.image) {
    [self shareImage];
    return;
  }

  if (self.params.filePath &&
      [[NSFileManager defaultManager]
          isReadableFileAtPath:self.params.filePath.path]) {
    [self shareFile];
    return;
  }

  if (self.params.URLs.count > 0) {
    // If at least one valid URL is found, share the URLs in `_params`.
    for (URLWithTitle* urlWithTitle in self.params.URLs) {
      if (!urlWithTitle.URL.is_empty()) {
        [self shareURLs];
        return;
      }
    }
  }

  // Default to sharing the current page
  [self shareCurrentPage];
}

- (void)stop {
  if (_stopped) {
    return;
  }
  _stopped = YES;

  [self.viewController.presentingViewController
      dismissViewControllerAnimated:YES
                         completion:nil];
  self.viewController = nil;

  [self.mediator disconnect];
  self.mediator = nil;
}

#pragma mark - Private Methods

// Sets up the activity ViewController with the given `items` and `activities`.
- (void)shareItems:(NSArray<id<ChromeActivityItemSource>>*)items
        activities:(NSArray*)activities
         extraItem:(id)extraItem {
  if (_stopped) {
    return;
  }

  NSArray* itemsToShare = items;
  if (extraItem) {
    NSMutableArray* itemsWithExtra = [items mutableCopy];
    [itemsWithExtra addObject:extraItem];
    itemsToShare = itemsWithExtra;
  }
  self.viewController =
      [[UIActivityViewController alloc] initWithActivityItems:itemsToShare
                                        applicationActivities:activities];

  [self.viewController setModalPresentationStyle:UIModalPresentationPopover];

  NSSet* excludedActivityTypes =
      [self.mediator excludedActivityTypesForItems:items];
  [self.viewController
      setExcludedActivityTypes:[excludedActivityTypes allObjects]];

  if (_sourceItem) {
    self.viewController.popoverPresentationController.sourceItem = _sourceItem;
  } else {
    self.viewController.popoverPresentationController.sourceView = _sourceView;
    self.viewController.popoverPresentationController.sourceRect = _sourceRect;
  }

  // Set completion callback.
  __weak __typeof(self) weakSelf = self;
  [self.viewController setCompletionWithItemsHandler:^(
                           NSString* activityType, BOOL completed,
                           NSArray* returnedItems, NSError* activityError) {
    [weakSelf shareDidFinishWithActivityType:activityType completed:completed];
  }];

  [self.baseViewController presentViewController:self.viewController
                                        animated:YES
                                      completion:nil];
}

// Handles completion of the presented `UIActivityViewController`.
- (void)shareDidFinishWithActivityType:(NSString*)activityType
                             completed:(BOOL)completed {
  if (_stopped) {
    return;
  }

  // Delegate post-activity processing to the mediator.
  [self.mediator shareFinishedWithScenario:self.params.scenario
                              activityType:activityType
                                 completed:completed];

  // If it is completed by finishing a scenario or if the view has been closed
  // by the user without selecting a service.
  BOOL isActivityViewControllerDismissed =
      completed || (!activityType && !completed);
  if (isActivityViewControllerDismissed) {
    // Signal the presentation provider that our scenario is over.
    [self.presentationProvider activityServiceDidEndPresenting];
  }
}

// Retrieves the active tab's canonical URL and invokes `completion` with the
// validated `WebState` and `ShareToData`. Aborts presentation if the tab is
// missing, navigated, or has an uncommitted visible URL.
- (void)retrieveShareDataForActiveWebStateWithCompletion:
    (ShareDataCompletion)completion {
  CHECK(completion);
  web::WebState* currentWebState =
      self.browser->GetWebStateList()->GetActiveWebState();
  if (!HasCommittedVisibleURL(currentWebState)) {
    [self.presentationProvider activityServiceDidEndPresenting];
    return;
  }

  const GURL initialURL = currentWebState->GetVisibleURL();
  __weak __typeof(self) weakSelf = self;
  activity_services::RetrieveCanonicalUrl(
      currentWebState, base::BindOnce(
                           ^(base::WeakPtr<web::WebState> weakWebState,
                             const GURL& canonicalURL) {
                             [weakSelf
                                 didRetrieveCanonicalURL:canonicalURL
                                             forWebState:weakWebState.get()
                                              initialURL:initialURL
                                              completion:completion];
                           },
                           currentWebState->GetWeakPtr()));
}

// Validates `webState` after canonical URL lookup and invokes `completion` with
// its `ShareToData`, or aborts presentation if the tab changed or navigated.
- (void)didRetrieveCanonicalURL:(const GURL&)canonicalURL
                    forWebState:(web::WebState*)webState
                     initialURL:(const GURL&)initialURL
                     completion:(ShareDataCompletion)completion {
  CHECK(completion);
  if (_stopped) {
    return;
  }
  if (!webState ||
      webState != self.browser->GetWebStateList()->GetActiveWebState() ||
      !HasCommittedVisibleURL(webState) ||
      webState->GetVisibleURL() != initialURL) {
    [self.presentationProvider activityServiceDidEndPresenting];
    return;
  }
  ShareToData* data =
      activity_services::ShareToDataForWebState(webState, canonicalURL);
  completion(webState, data);
}

#pragma mark - Private Methods: Current Page

// Fetches the current tab's URL, configures activities and items, and shows
// an activity view.
- (void)shareCurrentPage {
  __weak __typeof(self) weakSelf = self;
  [self retrieveShareDataForActiveWebStateWithCompletion:^(
            web::WebState* webState, ShareToData* data) {
    [weakSelf sharePageWithWebState:webState data:data];
  }];
}

// Configures activities and items for `data` on `webState` and presents the
// share sheet.
- (void)sharePageWithWebState:(web::WebState*)webState data:(ShareToData*)data {
  NSArray<ChromeActivityURLSource*>* items =
      [self.mediator activityItemsForDataItems:@[ data ]];
  NSArray* activities =
      [self.mediator applicationActivitiesForDataItems:@[ data ]];
  [self shareItems:items
        activities:activities
         extraItem:webState->GetActivityItem()];
}

#pragma mark - Private Methods: Share Image

// Configures activities and items for an image and its title, and shows
// an activity view.
- (void)shareImage {
  ShareImageData* data =
      [[ShareImageData alloc] initWithImage:self.params.image
                                      title:self.params.imageTitle];

  NSArray<ChromeActivityImageSource*>* items =
      [self.mediator activityItemsForImageData:data];
  NSArray* activities = [self.mediator applicationActivitiesForImageData:data];

  [self shareItems:items activities:activities extraItem:nil];
}

#pragma mark - Private Methods: Share File

// Configures activities and items, and shows an activity view.
- (void)shareFile {
  __weak __typeof(self) weakSelf = self;
  [self retrieveShareDataForActiveWebStateWithCompletion:^(
            web::WebState* webState, ShareToData* URLData) {
    [weakSelf shareFileWithWebState:webState URLData:URLData];
  }];
}

// Configures file sharing activities and items for `URLData` on `webState` and
// presents the share sheet.
- (void)shareFileWithWebState:(web::WebState*)webState
                      URLData:(ShareToData*)URLData {
  // As giving a PDF file to the UIActivityViewController will add the "Print"
  // activity from Apple, Chrome's print activity is disabled to avoid
  // duplicate.
  const BOOL isPDF = webState->GetContentsMimeType() == kMimeTypePDF;
  if (isPDF) {
    URLData.isPagePrintable = NO;
  }

  ShareFileData* fileData =
      [[ShareFileData alloc] initWithFilePath:self.params.filePath];
  NSArray<ChromeActivityFileSource*>* items =
      [self.mediator activityItemsForFileData:fileData];
  NSArray* activities =
      [self.mediator applicationActivitiesForDataItems:@[ URLData ]];
  [self shareItems:items
        activities:activities
         extraItem:webState->GetActivityItem()];
}

#pragma mark - Private Methods: Share URL

// Configures activities and items for a URL and its title, and shows
// an activity view. Also adds another activity item for additional text, if
// there is any.
- (void)shareURLs {
  NSMutableArray* dataItems = [[NSMutableArray alloc] init];
  SharingParams* params = self.params;

  send_tab_to_self::SendTabToSelfSyncService* sendTabToSelfService =
      SendTabToSelfSyncServiceFactory::GetForProfile(self.profile);

  // If only given a single URL, include additionalText in shared payload.
  if (params.URLs.count == 1) {
    URLWithTitle* url = params.URLs[0];
    LPLinkMetadata* metadata = [self linkMetadata:url];
    ShareToData* data = activity_services::ShareToDataForURL(
        url.URL, url.title, params.additionalText, metadata,
        sendTabToSelfService);
    [dataItems addObject:data];
  } else {
    for (URLWithTitle* urlWithTitle in params.URLs) {
      ShareToData* data = activity_services::ShareToDataForURLWithTitle(
          urlWithTitle, sendTabToSelfService);
      [dataItems addObject:data];
    }
  }

  NSArray<id<ChromeActivityItemSource>>* items =
      [self.mediator activityItemsForDataItems:dataItems];
  NSArray* activities =
      [self.mediator applicationActivitiesForDataItems:dataItems];

  [self shareItems:items activities:activities extraItem:nil];
}

// Returns some basic metadata for the Chrome App's app store link. If we do
// not supply this metadata, UIActivityViewController will only display a
// generic website icon and the hostname when given an app store link.
- (LPLinkMetadata*)linkMetadata:(URLWithTitle*)url {
  if (self.params.scenario != SharingScenario::ShareChrome) {
    // For non app store links, we will allow UIActivityViewController to choose
    // how to display.
    return nil;
  }

  LPLinkMetadata* metadata = [[LPLinkMetadata alloc] init];
  metadata.originalURL = net::NSURLWithGURL(url.URL);
  metadata.title = url.title;
  metadata.iconProvider = [self appIconProvider];
  return metadata;
}

- (NSItemProvider*)appIconProvider {
#if BUILDFLAG(IOS_USE_BRANDED_ASSETS)
  UIImage* image = MakeSymbolMulticolor(
      SymbolWithPointSize(SymbolMulticolorChromeball, kAppIconPointSize));
#else
  UIImage* image =
      SymbolTemplateWithPointSize(SymbolDefaultBrowser, kAppIconPointSize);
#endif  // BUILDFLAG(IOS_USE_BRANDED_ASSETS)
  return [[NSItemProvider alloc] initWithObject:image];
}

@end
