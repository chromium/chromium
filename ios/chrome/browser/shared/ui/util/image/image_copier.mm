// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/ui/util/image/image_copier.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/memory/weak_ptr.h"
#import "base/metrics/histogram_macros.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service.h"
#import "ios/chrome/browser/shared/ui/util/image/image_util.h"
#import "ios/chrome/browser/web/model/image_fetch/image_fetch_tab_helper.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/thread/web_task_traits.h"
#import "ios/web/public/thread/web_thread.h"
#import "net/base/apple/url_conversions.h"
#import "ui/base/l10n/l10n_util.h"

namespace {
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// Enum for the Mobile.ContextMenu.CopyImage UMA histogram to report
// the results of Copy Image.
enum class ContextMenuCopyImage {
  // Copy Image is called.
  kInvoked = 0,
  // Image data is fetched.
  kImageFetched = 1,
  // Image data is fetched, and Copy Image is not canceled by user.
  kTryCopyImage = 2,
  // Fetched image data is valid and copied to pasteboard.
  kImageCopied = 3,
  // Fetching image data takes too long, a waiting alert popped up.
  kAlertPopUp = 4,
  // Copy Image is canceled by user from the alert.
  kCanceled = 5,
  // The URL of the image is copied.
  kURLCopied = 6,
  kMaxValue = kURLCopied,
};
// Time Period between "Copy Image" is clicked and "Copying..." alert is
// launched.
const int kAlertDelayInMs = 300;
// A speical id indicates that last copy is finished or canceled and next
// copy has not started.
const int kNoActiveCopy = 0;
}  // namespace

@interface ImageCopier ()
// A counter which generates one ID for each call on
// CopyImageAtURL:referrer:webState.
@property(nonatomic, assign) int idGenerator;
// ID of current active copy. A copy is active after
// CopyImageAtURL:referrer:webState is called, and before user cancels the
// copy or the copy finishes.
@property(nonatomic, assign) int activeID;

@end

@implementation ImageCopier {
  // Alert controller to give feedback to the user.
  UIAlertController* _alertController;
  // Service used to write copied images or fallback URLs to the pasteboard.
  base::WeakPtr<PasteboardService> _pasteboardService;
}

- (instancetype)initWithPasteboardService:
    (PasteboardService*)pasteboardService {
  self = [super init];
  if (self) {
    CHECK(pasteboardService);
    _idGenerator = 1;
    _activeID = kNoActiveCopy;
    _pasteboardService = pasteboardService->AsWeakPtr();
  }
  return self;
}

- (void)stop {
  self.activeID = kNoActiveCopy;
  _pasteboardService.reset();
  [self stopAlert];
}

- (void)copyImageAtURL:(const GURL&)url
              referrer:(const web::Referrer&)referrer
              webState:(web::WebState*)webState
               frameID:(const std::string&)frameID
           frameOrigin:(const url::Origin&)frameOrigin
    baseViewController:(UIViewController*)baseViewController {
  if (!_pasteboardService) {
    return;
  }

  __weak ImageCopier* weakSelf = self;

  // `idGenerator` is initiated to 1 and incremented by 2, so it will always be
  // odd number and won't collides with `kNoActiveCopy` or nil.activeID, which
  // are 0s.
  self.idGenerator += 2;
  self.activeID = self.idGenerator;
  // This var is to be captured by blocks in ImageFetchTabHelper::GetImageData
  // and web::WebThread::PostDelayedTask. When a block is invoked, it uses the
  // captured `callbackID` to check if the copy from where it's started is still
  // alive or has been finished/canceled.
  int callbackID = self.idGenerator;

  ImageFetchTabHelper* tabHelper = ImageFetchTabHelper::FromWebState(webState);
  DCHECK(tabHelper);
  NSURL* fallbackURL = net::NSURLWithGURL(url);
  tabHelper->GetImageData(url, referrer, frameID, frameOrigin, ^(NSData* data) {
    [weakSelf didGetImageData:data
                  fallbackURL:fallbackURL
                   callbackID:callbackID];
  });

  // Dismiss current alert.
  [self stopAlert];
  _alertController = [UIAlertController
      alertControllerWithTitle:l10n_util::GetNSStringWithFixup(
                                   IDS_IOS_CONTENT_COPYIMAGE_ALERT_COPYING)
                       message:nil
                preferredStyle:UIAlertControllerStyleAlert];
  UIAlertAction* cancelAction = [UIAlertAction
      actionWithTitle:l10n_util::GetNSStringWithFixup(IDS_CANCEL)
                style:UIAlertActionStyleCancel
              handler:^(UIAlertAction* action) {
                // Cancels current copy and closes the alert.
                weakSelf.activeID = kNoActiveCopy;
                [weakSelf stopAlert];
                [weakSelf recordCopyImageUMA:ContextMenuCopyImage::kCanceled];
              }];
  [_alertController addAction:cancelAction];

  __weak UIAlertController* weakAlert = _alertController;
  // Delays launching alert by `kAlertDelayInMs`.
  web::GetUIThreadTaskRunner({})->PostDelayedTask(
      FROM_HERE, base::BindOnce(^{
        // Checks that the copy has not finished yet.
        if (callbackID == weakSelf.activeID) {
          // `baseViewController` is captured by this block.
          [baseViewController presentViewController:weakAlert
                                           animated:YES
                                         completion:nil];
          [weakSelf recordCopyImageUMA:ContextMenuCopyImage::kAlertPopUp];
        }
      }),
      base::Milliseconds(kAlertDelayInMs));

  [self recordCopyImageUMA:ContextMenuCopyImage::kInvoked];
}

#pragma mark - Private

// Copies fetched image `data` (or `fallbackURL` if invalid) to the pasteboard.
- (void)didGetImageData:(NSData*)data
            fallbackURL:(NSURL*)fallbackURL
             callbackID:(int)callbackID {
  // Check that the copy has not been canceled.
  if (callbackID == self.activeID) {
    [self stopAlert];
    self.activeID = kNoActiveCopy;

    if (_pasteboardService) {
      // Don't copy the URL alongside image data, otherwise some apps paste
      // text instead of the image (crbug.com/1270239).
      if (NSString* imageUTI = GetImageUTIFromData(data)) {
        _pasteboardService->StoreItem(@{imageUTI : data});
        [self recordCopyImageUMA:ContextMenuCopyImage::kImageCopied];
      } else if (fallbackURL) {
        _pasteboardService->StoreItem(@{UTTypeURL.identifier : fallbackURL});
        [self recordCopyImageUMA:ContextMenuCopyImage::kURLCopied];
      }
      [self recordCopyImageUMA:ContextMenuCopyImage::kTryCopyImage];
    }
  }
  [self recordCopyImageUMA:ContextMenuCopyImage::kImageFetched];
}

// Records in UMA the Copy Image with `UMAEnum`.
- (void)recordCopyImageUMA:(ContextMenuCopyImage)UMAEnum {
  UMA_HISTOGRAM_ENUMERATION("Mobile.ContextMenu.CopyImage", UMAEnum);
}

// Stops the alert controller.
- (void)stopAlert {
  [_alertController.presentingViewController dismissViewControllerAnimated:YES
                                                                completion:nil];
  _alertController = nil;
}

@end
