// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/share_extension/extended_share_view_controller.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import "base/apple/bundle_locations.h"
#import "base/apple/foundation_util.h"
#import "base/ios/block_types.h"
#import "base/strings/sys_string_conversions.h"
#import "base/time/time.h"
#import "ios/chrome/common/app_group/app_group_command.h"
#import "ios/chrome/common/app_group/app_group_constants.h"
#import "ios/chrome/common/app_group/app_group_utils.h"
#import "ios/chrome/common/crash_report/crash_helper.h"
#import "ios/chrome/common/extension_open_url.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/share_extension/share_extension_account_info.h"
#import "ios/chrome/share_extension/share_extension_delegate.h"
#import "ios/chrome/share_extension/share_extension_image_loader.h"
#import "ios/chrome/share_extension/share_extension_sheet.h"
#import "ios/chrome/share_extension/ui_util.h"

// Type for completion handler to fetch the components of the share items.
// `idResponse` type depends on the element beeing fetched.
using ItemBlock = void (^)(id idResponse, NSError* error);

namespace {

// Character limit for the text search.
const NSUInteger kSearchCharacterLimit = 1000;

// Timeout of the request checking whether a shared URL points to an image.
// Headers usually arrive in under a second, so this leaves room for slow
// networks while bounding the wait, and a timeout shares the URL as a link.
constexpr base::TimeDelta kHeaderCheckTimeout = base::Seconds(10);

}  // namespace

@interface ExtendedShareViewController () <
    NSURLSessionDataDelegate,
    ShareExtensionDelegate,
    UIAdaptivePresentationControllerDelegate>

// The sheet to display when an item is shared.
@property(nonatomic, strong) ShareExtensionSheet* shareSheet;

// Whether a image was loaded already.
@property(nonatomic, assign) BOOL imageLoaded;

// Whether a URL was loaded already.
@property(nonatomic, assign) BOOL URLLoaded;

// The item type that can be created by the `ExtendedShareViewController`.
@property(nonatomic, assign) app_group::ShareExtensionItemType itemType;

// The item to share.
@property(nonatomic, strong) NSExtensionItem* shareItem;

// URL sharing content (URL, title and preview)
@property(nonatomic, strong) NSURL* shareURL;
@property(nonatomic, copy) NSString* shareTitle;
@property(nonatomic, strong) UIImage* preview;

// The image to share.
@property(nonatomic, strong) UIImage* shareImage;
@property(nonatomic, strong) NSData* shareImageData;

// The text to share.
@property(nonatomic, copy) NSString* shareText;

// Whether a text reach the character limit.
@property(nonatomic, assign) BOOL characterLimitReached;

// Creates a file in `app_group::ShareExtensionItemsFolder()` containing a
// serialized NSDictionary.
// If `cancel` is true, `actionType` is ignored.
// TODO(crbug.com/40278725): Remove this function once the MIM experience is
// fully launched.
- (void)queueActionItemURL:(NSURL*)URL
                     title:(NSString*)title
                    action:(app_group::ShareExtensionItemType)actionType
                    cancel:(BOOL)cancel
                completion:(ProceduralBlock)completion;

// Creates a file in `app_group::ShareExtensionItemsFolder()` containing a
// serialized NSDictionary with gaia id info.
// If `cancel` is true, `actionType` is ignored.
- (void)queueActionItemURL:(NSURL*)URL
                     title:(NSString*)title
                    gaiaID:(NSString*)gaiaID
                    action:(app_group::ShareExtensionItemType)actionType
                    cancel:(BOOL)cancel
                completion:(ProceduralBlock)completion;

// Loads all the shared elements from the extension context and update the UI.
- (void)loadElementsFromContext;
- (void)displayShareSheet;
- (void)displayErrorView;

@end

@implementation ExtendedShareViewController {
  UINavigationController* _navigationController;
  // Loads shared images within bounded memory and time.
  ShareExtensionImageLoader* _imageLoader;
  // The item whose URL is checked by the pending HEAD request.
  NSExtensionItem* _headerCheckItem;
}

+ (void)initialize {
  if (self == [ExtendedShareViewController self]) {
    crash_helper::common::StartCrashpad();
  }
}

#pragma mark - UIViewController

- (void)viewDidLoad {
  [super viewDidLoad];
  self.view.backgroundColor = [UIColor clearColor];
  self.shareSheet = [[ShareExtensionSheet alloc] init];
  self.shareSheet.delegate = self;
  _navigationController = [[UINavigationController alloc]
      initWithRootViewController:self.shareSheet];
  _navigationController.modalPresentationStyle = UIModalPresentationFormSheet;
  _navigationController.presentationController.delegate = self;
  if (@available(iOS 26, *)) {
    [self addChildViewController:_navigationController];
  }
  _imageLoader = [[ShareExtensionImageLoader alloc] init];
  [self loadAvailableAccounts];
  [self loadElementsFromContext];
}

#pragma mark - ShareExtensionDelegate

- (void)didTapCloseShareExtensionSheet:
    (ShareExtensionSheet*)shareExtensionSheet {
  self.shareSheet.dismissedFromSheetAction = YES;
  __weak ExtendedShareViewController* weakSelf = self;
  [self
      queueActionItemURL:nil
                   title:nil
                  action:app_group::READING_LIST_ITEM  // Ignored
                  cancel:YES
              completion:^{
                [weakSelf
                    dismissAndReturnItem:nil
                                   error:
                                       [NSError
                                           errorWithDomain:NSCocoaErrorDomain
                                                      code:NSUserCancelledError
                                                  userInfo:nil]];
              }];
}

- (void)didTapOpenInChromeShareExtensionSheet:
            (ShareExtensionSheet*)shareExtensionSheet
                                       gaiaID:(NSString*)gaiaID {
  self.shareSheet.dismissedFromSheetAction = YES;
  __weak ExtendedShareViewController* weakSelf = self;
  AppGroupCommand* command = [[AppGroupCommand alloc]
      initWithSourceApp:app_group::kOpenCommandSourceShareExtension
         URLOpenerBlock:^(NSURL* openURL) {
           ExtensionOpenURL(openURL, weakSelf, nil);
         }];
  [command prepareToOpenURL:_shareURL];

  [self executeInAppWithCommand:command gaiaID:gaiaID];

  [self queueActionItemURL:_shareURL
                     title:_shareTitle
                    action:app_group::OPEN_IN_CHROME_ITEM
                    cancel:NO
                completion:^{
                  [weakSelf dismissAndShowShareItem];
                }];
}

- (void)didTapMoreOptionsShareExtensionSheet:
            (ShareExtensionSheet*)shareExtensionSheet
                                      gaiaID:(NSString*)gaiaID {
  UIAlertController* moreActionsAlertController = [UIAlertController
      alertControllerWithTitle:nil
                       message:nil
                preferredStyle:UIAlertControllerStyleActionSheet];
  NSString* cancelTitle = NSLocalizedString(
      @"IDS_IOS_CANCEL_BUTTON_SHARE_EXTENSION",
      @"The label of the cancel alert button in share extension.");
  UIAlertAction* cancelAlertAction =
      [UIAlertAction actionWithTitle:cancelTitle
                               style:UIAlertActionStyleCancel
                             handler:nil];

  [moreActionsAlertController
      addAction:[self addToBookmarksAlertActionWithGaiaID:gaiaID]];
  [moreActionsAlertController
      addAction:[self addToReadingListAlertActionWithGaiaID:gaiaID]];
  [moreActionsAlertController
      addAction:[self openInIncognitoAlertActionWithGaiaID:gaiaID]];
  [moreActionsAlertController addAction:cancelAlertAction];

  moreActionsAlertController.popoverPresentationController.sourceView =
      self.shareSheet.secondaryActionButton;
  moreActionsAlertController.popoverPresentationController.sourceRect =
      self.shareSheet.secondaryActionButton.bounds;

  [self.shareSheet presentViewController:moreActionsAlertController
                                animated:YES
                              completion:nil];
}

- (void)didTapSearchInChromeShareExtensionSheet:
            (ShareExtensionSheet*)shareExtensionSheet
                                         gaiaID:(NSString*)gaiaID {
  self.shareSheet.dismissedFromSheetAction = YES;
  CHECK(!self.shareURL);
  __weak ExtendedShareViewController* weakSelf = self;
  AppGroupCommand* command = [[AppGroupCommand alloc]
      initWithSourceApp:app_group::kOpenCommandSourceShareExtension
         URLOpenerBlock:^(NSURL* openURL) {
           ExtensionOpenURL(openURL, weakSelf, nil);
         }];
  if (self.shareText) {
    [command prepareToSearchText:self.shareText];
    [self executeInAppWithCommand:command gaiaID:gaiaID];
    [self queueActionItemURL:_shareURL
                       title:_shareText
                      action:app_group::TEXT_SEARCH_ITEM
                      cancel:NO
                  completion:^{
                    [weakSelf dismissAndReturnItem:weakSelf.shareItem
                                             error:nil];
                  }];
    return;
  }

  if (self.shareImageData) {
    [command prepareToSearchImageData:self.shareImageData
                           completion:^{
                             [weakSelf handleImageSharingForCommand:command
                                                          incognito:NO
                                                             gaiaID:gaiaID];
                           }];

    return;
  }
}

- (void)didTapSearchInIncognitoShareExtensionSheet:
            (ShareExtensionSheet*)shareExtensionSheet
                                            gaiaID:(NSString*)gaiaID {
  self.shareSheet.dismissedFromSheetAction = YES;
  CHECK(!self.shareURL);
  __weak ExtendedShareViewController* weakSelf = self;
  AppGroupCommand* command = [[AppGroupCommand alloc]
      initWithSourceApp:app_group::kOpenCommandSourceShareExtension
         URLOpenerBlock:^(NSURL* openURL) {
           ExtensionOpenURL(openURL, weakSelf, nil);
         }];
  if (self.shareText) {
    [command prepareToIncognitoSearchText:self.shareText];
    [self executeInAppWithCommand:command gaiaID:gaiaID];
    [self queueActionItemURL:_shareURL
                       title:_shareText
                      action:app_group::INCOGNITO_TEXT_SEARCH_ITEM
                      cancel:NO
                  completion:^{
                    [weakSelf dismissAndReturnItem:weakSelf.shareItem
                                             error:nil];
                  }];
    return;
  }

  if (self.shareImageData) {
    [command prepareToIncognitoSearchImageData:self.shareImageData
                                    completion:^{
                                      [weakSelf
                                          handleImageSharingForCommand:command
                                                             incognito:YES
                                                                gaiaID:gaiaID];
                                    }];
    return;
  }
}

- (void)shareExtensionSheetDidDisappear:
    (ShareExtensionSheet*)shareExtensionSheet {
  [self
      handleSheetDismissalForItem:nil
                            error:[NSError errorWithDomain:NSCocoaErrorDomain
                                                      code:NSUserCancelledError
                                                  userInfo:nil]];
}

#pragma mark - NSURLSessionDataDelegate

- (void)URLSession:(NSURLSession*)session
              dataTask:(NSURLSessionDataTask*)dataTask
    didReceiveResponse:(NSURLResponse*)response
     completionHandler:(void (^)(NSURLSessionResponseDisposition disposition))
                           completionHandler {
  // The headers are enough to tell whether the URL points to an image.
  completionHandler(NSURLSessionResponseCancel);
  int64_t contentLength = response.expectedContentLength;
  BOOL isShareableImage =
      [response.MIMEType.lowercaseString hasPrefix:@"image/"] &&
      (contentLength == NSURLResponseUnknownLength ||
       contentLength <= kShareExtensionMaxImageBytes);
  NSURL* URL = dataTask.originalRequest.URL;
  __weak ExtendedShareViewController* weakSelf = self;
  // Session delegate methods are called on a background queue.
  dispatch_async(dispatch_get_main_queue(), ^{
    [weakSelf handleHeaderCheckForURL:URL isShareableImage:isShareableImage];
  });
}

- (void)URLSession:(NSURLSession*)session
                    task:(NSURLSessionTask*)task
    didCompleteWithError:(NSError*)error {
  // `-URLSession:dataTask:didReceiveResponse:completionHandler:` cancels the
  // request once it has the headers, and has already handled them. Only other
  // errors, such as timeouts, are left to handle.
  if (!error || error.code == NSURLErrorCancelled) {
    return;
  }
  NSURL* URL = task.originalRequest.URL;
  __weak ExtendedShareViewController* weakSelf = self;
  // Session delegate methods are called on a background queue.
  dispatch_async(dispatch_get_main_queue(), ^{
    [weakSelf handleHeaderCheckForURL:URL isShareableImage:NO];
  });
}

#pragma mark - UIAdaptivePresentationControllerDelegate

- (void)presentationControllerDidDismiss:
    (UIPresentationController*)presentationController {
  [self
      handleSheetDismissalForItem:nil
                            error:[NSError errorWithDomain:NSCocoaErrorDomain
                                                      code:NSUserCancelledError
                                                  userInfo:nil]];
}

#pragma mark - Private methods

- (void)executeInAppWithCommand:(AppGroupCommand*)command
                         gaiaID:(NSString*)gaiaID {
  [command executeInAppWithGaiaID:gaiaID];
}

- (void)loadAvailableAccounts {
  NSUserDefaults* sharedDefaults = app_group::GetGroupUserDefaults();
  NSString* primaryAccount =
      [sharedDefaults stringForKey:app_group::kPrimaryAccount];
  NSDictionary* accounts = base::apple::ObjCCast<NSDictionary>(
      [sharedDefaults dictionaryForKey:app_group::kAccountsOnDevice]);

  NSURL* avatarsFolderPath = app_group::WidgetsAvatarFolder();

  NSMutableArray* loadedAccounts = [[NSMutableArray alloc] init];

  for (NSString* gaiaID in accounts) {
    NSURL* avatarDirectory = [avatarsFolderPath
        URLByAppendingPathComponent:[NSString stringWithFormat:@"\%@%@", gaiaID,
                                                               @".png"]];
    UIImage* avatar = [UIImage imageWithContentsOfFile:[avatarDirectory path]];

    ShareExtensionAccountInfo* account =
        [[ShareExtensionAccountInfo alloc] init];
    account.gaiaIDString = gaiaID;
    account.avatar = avatar;
    account.fullName = accounts[gaiaID][app_group::kFullName];
    account.email = accounts[gaiaID][app_group::kEmail];
    [loadedAccounts addObject:account];

    if (gaiaID.length && [gaiaID isEqualToString:primaryAccount]) {
      self.shareSheet.selectedAccountInfo = account;
    }
  }

  if (!self.shareSheet.selectedAccountInfo) {
    ShareExtensionAccountInfo* accountInfo =
        [[ShareExtensionAccountInfo alloc] init];
    accountInfo.gaiaIDString = app_group::kNoAccount;
    self.shareSheet.selectedAccountInfo = accountInfo;
    [loadedAccounts addObject:accountInfo];
  }
  [self.shareSheet setAccounts:loadedAccounts];
}

- (void)handleImageSharingForCommand:(AppGroupCommand*)command
                           incognito:(BOOL)incognito
                              gaiaID:(NSString*)gaiaID {
  __weak ExtendedShareViewController* weakSelf = self;
  app_group::ShareExtensionItemType action =
      (incognito) ? app_group::INCOGNITO_IMAGE_SEARCH_ITEM
                  : app_group::IMAGE_SEARCH_ITEM;
  [self executeInAppWithCommand:command gaiaID:gaiaID];
  [self queueActionItemURL:_shareURL
                     title:_shareTitle
                    action:action
                    cancel:NO
                completion:^{
                  [weakSelf dismissAndShowShareItem];
                }];
}

- (void)displayShareSheet {
  if (_shareURL) {
    self.shareSheet.sharedURL = _shareURL;
    self.shareSheet.sharedTitle = _shareTitle;
  } else if (_shareImage) {
    self.shareSheet.sharedImage = _shareImage;
  } else if (_shareText) {
    self.shareSheet.sharedText = _shareText;
    self.shareSheet.displayMaxLimit = _characterLimitReached;
  }

  __weak ExtendedShareViewController* weakSelf = self;
  if (@available(iOS 26, *)) {
    dispatch_async(dispatch_get_main_queue(), ^{
      [weakSelf moveShareSheet];
    });
    return;
  }

  UINavigationController* navigationController = _navigationController;

  dispatch_async(dispatch_get_main_queue(), ^{
    [weakSelf presentViewController:navigationController
                           animated:YES
                         completion:nil];
  });
}

- (void)moveShareSheet {
  [self addChildViewController:_navigationController];
  _navigationController.view.translatesAutoresizingMaskIntoConstraints = NO;
  [self.view addSubview:_navigationController.view];
  AddSameConstraints(self.view, _navigationController.view);
  [_navigationController didMoveToParentViewController:self];
}

- (void)displayErrorView {
  __weak ExtendedShareViewController* weakSelf = self;
  dispatch_async(dispatch_get_main_queue(), ^{
    [weakSelf displayErrorViewMainThread];
  });
}

- (void)displayErrorViewMainThread {
  NSString* errorMessage =
      NSLocalizedString(@"IDS_IOS_ERROR_MESSAGE_SHARE_EXTENSION",
                        @"The error message to display to the user.");
  NSString* okButton =
      NSLocalizedString(@"IDS_IOS_OK_BUTTON_SHARE_EXTENSION",
                        @"The label of the OK button in share extension.");
  NSString* applicationName = [[base::apple::FrameworkBundle() infoDictionary]
      valueForKey:@"CFBundleDisplayName"];
  errorMessage =
      [errorMessage stringByReplacingOccurrencesOfString:@"APPLICATION_NAME"
                                              withString:applicationName];
  UIAlertController* alert =
      [UIAlertController alertControllerWithTitle:errorMessage
                                          message:[_shareURL absoluteString]
                                   preferredStyle:UIAlertControllerStyleAlert];
  __weak ExtendedShareViewController* weakSelf = self;
  UIAlertAction* defaultAction = [UIAlertAction
      actionWithTitle:okButton
                style:UIAlertActionStyleDefault
              handler:^(UIAlertAction* action) {
                NSError* unsupportedURLError =
                    [NSError errorWithDomain:NSURLErrorDomain
                                        code:NSURLErrorUnsupportedURL
                                    userInfo:nil];
                [weakSelf handleSheetDismissalForItem:nil
                                                error:unsupportedURLError];
              }];
  [alert addAction:defaultAction];
  [self presentViewController:alert animated:YES completion:nil];
}

- (void)handleURL:(id)idURL
          forItem:(NSExtensionItem*)item
        withError:(NSError*)error {
  NSURL* URL = base::apple::ObjCCast<NSURL>(idURL);
  if (!URL) {
    [self displayErrorView];
    return;
  }

  if ([URL isFileURL]) {
    UTType* imageType = [UTType typeWithIdentifier:UTTypeImage.identifier];
    NSError* attributesError = nil;
    NSDictionary* values =
        [URL resourceValuesForKeys:@[ NSURLTypeIdentifierKey ]
                             error:&attributesError];
    if (!attributesError) {
      NSString* fileIdentifier = values[NSURLTypeIdentifierKey];
      if (fileIdentifier) {
        UTType* fileUTType = [UTType typeWithIdentifier:fileIdentifier];
        if ([fileUTType conformsToType:imageType]) {
          [self handleSharedImage:URL forItem:item withError:error];
          return;
        }
      }
    }
  }

  [self initiateHeaderCheckForURL:URL forItem:item withError:error];
}

// Initiates an asynchronous HEAD request to retrieve the URL's HTTP headers
// determining its resource type.
- (void)initiateHeaderCheckForURL:(NSURL*)URL
                          forItem:(NSExtensionItem*)item
                        withError:(NSError*)error {
  if (![[URL scheme] isEqualToString:@"http"] &&
      ![[URL scheme] isEqualToString:@"https"]) {
    [self displayErrorView];
    return;
  }
  NSURLSessionConfiguration* config =
      [NSURLSessionConfiguration ephemeralSessionConfiguration];
  // Ephemeral, so that nothing from the shared site, such as cookies, is
  // stored.
  config.timeoutIntervalForRequest = kHeaderCheckTimeout.InSecondsF();
  config.timeoutIntervalForResource = kHeaderCheckTimeout.InSecondsF();
  // The session retains its delegate, `self`, until the request completes and
  // `finishTasksAndInvalidate` takes effect.
  NSURLSession* session = [NSURLSession sessionWithConfiguration:config
                                                        delegate:self
                                                   delegateQueue:nil];
  NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:URL];
  [request setHTTPMethod:@"HEAD"];
  _headerCheckItem = item;
  [[session dataTaskWithRequest:request] resume];
  [session finishTasksAndInvalidate];
}

// Called on the main thread with the result of the HEAD request for `URL`.
// Shares `URL` as an image if it points to an image that isn't too large, and
// as a link otherwise.
- (void)handleHeaderCheckForURL:(NSURL*)URL
               isShareableImage:(BOOL)isShareableImage {
  NSExtensionItem* item = _headerCheckItem;
  _headerCheckItem = nil;
  if (isShareableImage) {
    [self handleSharedImage:URL forItem:item withError:nil];
    return;
  }
  [self handleURL:URL forItem:item];
}

- (void)handleURL:(NSURL*)URL forItem:(NSExtensionItem*)item {
  self.shareItem = item;
  self.shareURL = URL;
  self.shareTitle = [[item attributedTitle] string];
  if ([self.shareTitle length] == 0) {
    self.shareTitle = [[item attributedContentText] string];
  }
  if ([self.shareTitle length] == 0) {
    self.shareTitle = [URL host];
  }
  if ([[self.shareURL scheme] isEqualToString:@"http"] ||
      [[self.shareURL scheme] isEqualToString:@"https"]) {
    self.URLLoaded = YES;
    if (self.imageLoaded) {
      [self displayShareSheet];
    }
  } else {
    [self displayErrorView];
  }
}

- (void)handlePreview:(id)idPreview
              forItem:(NSExtensionItem*)item
            withError:(NSError*)error {
  self.preview = base::apple::ObjCCast<UIImage>(idPreview);
  if (self.preview) {
    self.shareSheet.sharedURLPreview = self.preview;
  }
  self.imageLoaded = YES;
  if (self.URLLoaded) {
    [self displayShareSheet];
  }
}

- (void)handleSharedImage:(id)idImage
                  forItem:(NSExtensionItem*)item
                withError:(NSError*)error {
  __weak ExtendedShareViewController* weakSelf = self;
  if (UIImage* image = base::apple::ObjCCast<UIImage>(idImage)) {
    [_imageLoader prepareImage:image
                    completion:^(UIImage* preparedImage, NSData* JPEGData) {
                      [weakSelf didPrepareImage:preparedImage
                                       JPEGData:JPEGData
                                        forItem:item];
                    }];
    return;
  }

  NSURL* imageURL = base::apple::ObjCCast<NSURL>(idImage);
  if (!imageURL) {
    [self displayErrorView];
    return;
  }
  [_imageLoader loadImageAtURL:imageURL
                    completion:^(UIImage* image, NSData* JPEGData) {
                      [weakSelf didLoadImage:image
                                    JPEGData:JPEGData
                                     fromURL:imageURL
                                     forItem:item];
                    }];
}

// Called on the main thread when the image at `imageURL` is loaded, with nil
// `image` and `JPEGData` if it couldn't be loaded.
- (void)didLoadImage:(UIImage*)image
            JPEGData:(NSData*)JPEGData
             fromURL:(NSURL*)imageURL
             forItem:(NSExtensionItem*)item {
  if (image) {
    [self didPrepareImage:image JPEGData:JPEGData forItem:item];
    return;
  }
  if ([imageURL isFileURL]) {
    // A local file can't be shared as a link, and its path must not be shown
    // in the error, so `shareURL` isn't set.
    [self displayErrorView];
    return;
  }
  // A remote image that can't be shared as an image is shared as a link.
  [self handleURL:imageURL forItem:item];
}

// Called on the main thread with the shared image ready to be displayed, or
// with nil `image` and `JPEGData` if it couldn't be prepared.
- (void)didPrepareImage:(UIImage*)image
               JPEGData:(NSData*)JPEGData
                forItem:(NSExtensionItem*)item {
  if (!image) {
    [self displayErrorView];
    return;
  }
  self.shareItem = item;
  self.shareImage = image;
  self.shareImageData = JPEGData;
  [self displayShareSheet];
}

- (void)handleText:(id)idText
           forItem:(NSExtensionItem*)item
         withError:(NSError*)error {
  NSString* shareText = [[item attributedContentText] string];
  if ([shareText length] > kSearchCharacterLimit) {
    self.shareText =
        [shareText substringWithRange:NSMakeRange(0, kSearchCharacterLimit)];
    self.characterLimitReached = YES;
  } else {
    self.shareText = shareText;
    self.characterLimitReached = NO;
  }
  self.shareText = [[item attributedContentText] string];
  self.shareItem = item;

  if (self.shareText) {
    [self displayShareSheet];
  } else {
    [self displayErrorView];
  }
}

- (void)loadElementsFromContext {
  NSString* typeURL = UTTypeURL.identifier;
  NSString* typeImage = UTTypeImage.identifier;
  NSString* typeText = UTTypeText.identifier;
  // TODO(crbug.com/40278725): Reorganize sharing extension handler.
  for (NSExtensionItem* item in self.extensionContext.inputItems) {
    for (NSItemProvider* itemProvider in item.attachments) {
      if ([itemProvider hasItemConformingToTypeIdentifier:typeURL]) {
        [self handleURLItem:item itemProvider:itemProvider];
        return;
      }
    }
  }

  for (NSExtensionItem* item in self.extensionContext.inputItems) {
    for (NSItemProvider* itemProvider in item.attachments) {
      if ([itemProvider hasItemConformingToTypeIdentifier:typeImage]) {
        [self handleImageItem:item itemProvider:itemProvider];
        return;
      }
    }
  }

  for (NSExtensionItem* item in self.extensionContext.inputItems) {
    for (NSItemProvider* itemProvider in item.attachments) {
      if ([itemProvider hasItemConformingToTypeIdentifier:typeText]) {
        [self handleTextItem:item itemProvider:itemProvider];
        return;
      }
    }
  }

  // Display the error view when no match have been found.
  [self displayErrorView];
}

- (void)dismissAndReturnItem:(NSExtensionItem*)item error:(NSError*)error {
  if (@available(iOS 26, *)) {
    [self handleSheetDismissalForItem:item error:error];
    return;
  }

  __weak ExtendedShareViewController* weakSelf = self;
  [self.shareSheet.presentingViewController
      dismissViewControllerAnimated:YES
                         completion:^{
                           [weakSelf handleSheetDismissalForItem:item
                                                           error:error];
                         }];
}

- (void)queueActionItemURL:(NSURL*)URL
                     title:(NSString*)title
                    action:(app_group::ShareExtensionItemType)actionType
                    cancel:(BOOL)cancel
                completion:(ProceduralBlock)completion {
  NSURL* readingListURL = app_group::ExternalCommandsItemsFolder();
  if (![[NSFileManager defaultManager]
          fileExistsAtPath:[readingListURL path]]) {
    [[NSFileManager defaultManager] createDirectoryAtPath:[readingListURL path]
                              withIntermediateDirectories:YES
                                               attributes:nil
                                                    error:nil];
  }
  NSDate* date = [NSDate date];
  NSDateFormatter* dateFormatter = [[NSDateFormatter alloc] init];
  // This format sorts files by alphabetical order.
  [dateFormatter setDateFormat:@"yyyy-MM-dd-HH-mm-ss.SSSSSS"];
  NSTimeZone* timeZone = [NSTimeZone timeZoneWithName:@"UTC"];
  [dateFormatter setTimeZone:timeZone];
  NSString* dateString = [dateFormatter stringFromDate:date];
  NSURL* fileURL = [readingListURL URLByAppendingPathComponent:dateString
                                                   isDirectory:NO];

  NSMutableDictionary* dict = [[NSMutableDictionary alloc] init];
  if (URL) {
    [dict setObject:URL forKey:app_group::kShareItemURL];
  }
  if (title) {
    [dict setObject:title forKey:app_group::kShareItemTitle];
  }
  [dict setObject:date forKey:app_group::kShareItemDate];
  [dict setObject:app_group::kShareItemSourceShareExtension
           forKey:app_group::kShareItemSource];

  if (!cancel) {
    NSNumber* entryType = [NSNumber numberWithInteger:actionType];
    [dict setObject:entryType forKey:app_group::kShareItemType];
  }

  [dict setValue:[NSNumber numberWithBool:cancel]
          forKey:app_group::kShareItemCancel];
  NSError* error = nil;
  NSData* data = [NSKeyedArchiver archivedDataWithRootObject:dict
                                       requiringSecureCoding:NO
                                                       error:&error];

  if (!data || error) {
    DLOG(WARNING) << "Error serializing data for title: "
                  << base::SysNSStringToUTF8(title)
                  << base::SysNSStringToUTF8([error description]);
    return;
  }

  [[NSFileManager defaultManager] createFileAtPath:[fileURL path]
                                          contents:data
                                        attributes:nil];
  if (completion) {
    completion();
  }
}

- (void)queueActionItemURL:(NSURL*)URL
                     title:(NSString*)title
                    gaiaID:(NSString*)gaiaID
                    action:(app_group::ShareExtensionItemType)actionType
                    cancel:(BOOL)cancel
                completion:(ProceduralBlock)completion {
  CHECK(gaiaID && [gaiaID length]);
  NSURL* readingListURL = app_group::ExternalCommandsItemsFolder();
  if (![[NSFileManager defaultManager]
          fileExistsAtPath:[readingListURL path]]) {
    [[NSFileManager defaultManager] createDirectoryAtPath:[readingListURL path]
                              withIntermediateDirectories:YES
                                               attributes:nil
                                                    error:nil];
  }
  NSDate* date = [NSDate date];
  NSDateFormatter* dateFormatter = [[NSDateFormatter alloc] init];
  // This format sorts files by alphabetical order.
  [dateFormatter setDateFormat:@"yyyy-MM-dd-HH-mm-ss.SSSSSS"];
  NSTimeZone* timeZone = [NSTimeZone timeZoneWithName:@"UTC"];
  [dateFormatter setTimeZone:timeZone];
  NSString* dateString = [dateFormatter stringFromDate:date];
  NSURL* fileURL = [readingListURL URLByAppendingPathComponent:dateString
                                                   isDirectory:NO];

  NSMutableDictionary* dict = [[NSMutableDictionary alloc] init];

  [dict setObject:gaiaID forKey:app_group::kShareItemGaiaID];
  if (URL) {
    [dict setObject:URL forKey:app_group::kShareItemURL];
  }
  if (title) {
    [dict setObject:title forKey:app_group::kShareItemTitle];
  }

  [dict setObject:date forKey:app_group::kShareItemDate];
  [dict setObject:app_group::kShareItemSourceShareExtension
           forKey:app_group::kShareItemSource];

  if (!cancel) {
    NSNumber* entryType = [NSNumber numberWithInteger:actionType];
    [dict setObject:entryType forKey:app_group::kShareItemType];
  }

  [dict setValue:[NSNumber numberWithBool:cancel]
          forKey:app_group::kShareItemCancel];
  NSError* error = nil;
  NSData* data = [NSKeyedArchiver archivedDataWithRootObject:dict
                                       requiringSecureCoding:NO
                                                       error:&error];

  if (!data || error) {
    DLOG(WARNING) << "Error serializing data for title: "
                  << base::SysNSStringToUTF8(title)
                  << base::SysNSStringToUTF8([error description]);
    return;
  }

  [[NSFileManager defaultManager] createFileAtPath:[fileURL path]
                                          contents:data
                                        attributes:nil];
  if (completion) {
    completion();
  }
}

- (void)handleURLItem:(NSExtensionItem*)item
         itemProvider:(NSItemProvider*)itemProvider {
  NSString* typeURL = UTTypeURL.identifier;
  __weak ExtendedShareViewController* weakSelf = self;
  ItemBlock URLCompletion = ^(id idURL, NSError* error) {
    // Crash reports showed that this block can be called on a background
    // thread. Move back the UI updating code to main thread.
    dispatch_async(dispatch_get_main_queue(), ^{
      [weakSelf handleURL:idURL forItem:item withError:error];
    });
  };
  [itemProvider loadItemForTypeIdentifier:typeURL
                                  options:nil
                        completionHandler:URLCompletion];
  ItemBlock imageCompletion = ^(id previewData, NSError* error) {
    // Crash reports showed that this block can be called on a background
    // thread. Move back the UI updating code to main thread.
    dispatch_async(dispatch_get_main_queue(), ^{
      [weakSelf handlePreview:previewData forItem:item withError:error];
    });
  };
  [itemProvider loadPreviewImageWithOptions:@{}
                          completionHandler:imageCompletion];
}

- (void)handleImageItem:(NSExtensionItem*)item
           itemProvider:(NSItemProvider*)itemProvider {
  // Image items don't load a URL preview, so sharing the image's URL as a
  // link, if the image can't be loaded, must not wait for one.
  self.imageLoaded = YES;
  NSString* typeImage = UTTypeImage.identifier;
  __weak ExtendedShareViewController* weakSelf = self;
  ItemBlock imageCompletion = ^(id idImage, NSError* error) {
    dispatch_async(dispatch_get_main_queue(), ^{
      [weakSelf handleSharedImage:idImage forItem:item withError:error];
    });
  };
  [itemProvider loadItemForTypeIdentifier:typeImage
                                  options:nil
                        completionHandler:imageCompletion];
}

- (void)handleTextItem:(NSExtensionItem*)item
          itemProvider:(NSItemProvider*)itemProvider {
  NSString* typeText = UTTypeText.identifier;
  __weak ExtendedShareViewController* weakSelf = self;
  ItemBlock textCompletion = ^(id idText, NSError* error) {
    dispatch_async(dispatch_get_main_queue(), ^{
      [weakSelf handleText:idText forItem:item withError:error];
    });
  };
  [itemProvider loadItemForTypeIdentifier:typeText
                                  options:nil
                        completionHandler:textCompletion];
}

- (void)handleSheetDismissalForItem:(NSExtensionItem*)item
                              error:(NSError*)error {
  NSArray* returnItem = item ? @[ item ] : @[];
  if (error) {
    [self.extensionContext cancelRequestWithError:error];
  } else {
    [self.extensionContext completeRequestReturningItems:returnItem
                                       completionHandler:nil];
  }
}

- (UIAlertAction*)addToBookmarksAlertActionWithGaiaID:(NSString*)gaiaID {
  __weak ExtendedShareViewController* weakSelf = self;
  NSString* addToBookmarksTitle = NSLocalizedString(
      @"IDS_IOS_ADD_BOOKMARKS_SHARE_EXTENSION",
      @"The Add to bookmarks button text in share extension.");
  return [UIAlertAction
      actionWithTitle:addToBookmarksTitle
                style:UIAlertActionStyleDefault
              handler:^(UIAlertAction* action) {
                [weakSelf handleAddingToBookmarkWithGaiaID:gaiaID];
              }];
}

- (UIAlertAction*)addToReadingListAlertActionWithGaiaID:(NSString*)gaiaID {
  __weak ExtendedShareViewController* weakSelf = self;
  NSString* addToReadingListTitle = NSLocalizedString(
      @"IDS_IOS_ADD_READING_LIST_SHARE_EXTENSION",
      @"The add to reading list button text in share extension.");
  return [UIAlertAction
      actionWithTitle:addToReadingListTitle
                style:UIAlertActionStyleDefault
              handler:^(UIAlertAction* action) {
                [weakSelf handleAddingToReadingListWithGaiaID:gaiaID];
              }];
}

- (UIAlertAction*)openInIncognitoAlertActionWithGaiaID:(NSString*)gaiaID {
  __weak ExtendedShareViewController* weakSelf = self;
  NSString* openInIncognitoTitle = NSLocalizedString(
      @"IDS_IOS_OPEN_IN_INCOGNITO_BUTTON_SHARE_EXTENSION",
      @"The add to reading list button text in share extension.");
  return [UIAlertAction
      actionWithTitle:openInIncognitoTitle
                style:UIAlertActionStyleDefault
              handler:^(UIAlertAction* action) {
                [weakSelf handleOpeningInIncognitoWithGaiaID:gaiaID];
              }];
}

- (void)handleAddingToBookmarkWithGaiaID:(NSString*)gaiaID {
  self.shareSheet.dismissedFromSheetAction = YES;
  __weak ExtendedShareViewController* weakSelf = self;
  if (gaiaID && gaiaID.length) {
    [self queueActionItemURL:_shareURL
                       title:_shareTitle
                      gaiaID:gaiaID
                      action:app_group::BOOKMARK_ITEM
                      cancel:NO
                  completion:^{
                    [weakSelf dismissAndReturnItem:weakSelf.shareItem
                                             error:nil];
                  }];
    return;
  }

  [self queueActionItemURL:_shareURL
                     title:_shareTitle
                    action:app_group::BOOKMARK_ITEM
                    cancel:NO
                completion:^{
                  [weakSelf dismissAndReturnItem:weakSelf.shareItem error:nil];
                }];
}

- (void)handleAddingToReadingListWithGaiaID:(NSString*)gaiaID {
  self.shareSheet.dismissedFromSheetAction = YES;
  __weak ExtendedShareViewController* weakSelf = self;
  if (gaiaID && gaiaID.length) {
    [self queueActionItemURL:_shareURL
                       title:_shareTitle
                      gaiaID:gaiaID
                      action:app_group::READING_LIST_ITEM
                      cancel:NO
                  completion:^{
                    [weakSelf dismissAndReturnItem:weakSelf.shareItem
                                             error:nil];
                  }];
    return;
  }

  [self queueActionItemURL:_shareURL
                     title:_shareTitle
                    action:app_group::READING_LIST_ITEM
                    cancel:NO
                completion:^{
                  [weakSelf dismissAndReturnItem:weakSelf.shareItem error:nil];
                }];
}

- (void)handleOpeningInIncognitoWithGaiaID:(NSString*)gaiaID {
  self.shareSheet.dismissedFromSheetAction = YES;
  __weak ExtendedShareViewController* weakSelf = self;
  AppGroupCommand* command = [[AppGroupCommand alloc]
      initWithSourceApp:app_group::kOpenCommandSourceShareExtension
         URLOpenerBlock:^(NSURL* openURL) {
           ExtensionOpenURL(openURL, weakSelf, nil);
         }];
  [command prepareToOpenURLInIncognito:_shareURL];
  [self executeInAppWithCommand:command gaiaID:gaiaID];

  [self queueActionItemURL:_shareURL
                     title:_shareTitle
                    action:app_group::OPEN_IN_CHROME_INCOGNITO_ITEM
                    cancel:NO
                completion:^{
                  [weakSelf dismissAndShowShareItem];
                }];
}

- (void)dismissAndShowShareItem {
  [self dismissAndReturnItem:_shareItem error:nil];
}
@end
