// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/sharing/ui_bundled/activity_services/activities/copy_activity.h"

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/data/share_image_data.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/data/share_to_data.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "url/gurl.h"

namespace {

NSString* const kCopyActivityType = @"com.google.chrome.copyActivity";

}  // namespace

@interface CopyActivity ()

@property(nonatomic, copy) NSArray<ShareToData*>* dataItems;

@end

@implementation CopyActivity {
  // Image data to copy when the activity is initialized for an image share.
  ShareImageData* _imageData;
  // Service used to write copied items to the pasteboard.
  raw_ptr<PasteboardService> _pasteboardService;
}

#pragma mark - Public

- (instancetype)initWithDataItems:(NSArray<ShareToData*>*)dataItems
                pasteboardService:(PasteboardService*)pasteboardService {
  DCHECK(dataItems);
  DCHECK(dataItems.count);
  CHECK(pasteboardService);
  self = [super init];
  if (self) {
    _dataItems = [dataItems copy];
    _pasteboardService = pasteboardService;
  }
  return self;
}

- (instancetype)initWithImageData:(ShareImageData*)imageData
                pasteboardService:(PasteboardService*)pasteboardService {
  CHECK(imageData);
  CHECK(pasteboardService);
  self = [super init];
  if (self) {
    _imageData = imageData;
    _pasteboardService = pasteboardService;
  }
  return self;
}

#pragma mark - UIActivity

- (NSString*)activityType {
  return kCopyActivityType;
}

- (NSString*)activityTitle {
  return l10n_util::GetNSString(IDS_IOS_SHARE_MENU_COPY);
}

- (UIImage*)activityImage {
  return SymbolWithPointSize(SymbolCopyAction, kSymbolActionPointSize);
}

- (BOOL)canPerformWithActivityItems:(NSArray*)activityItems {
  if (!_pasteboardService) {
    return NO;
  }
  if (_imageData) {
    return _imageData.image != nil;
  }
  return self.dataItems.count > 0;
}

- (void)prepareWithActivityItems:(NSArray*)activityItems {
}

+ (UIActivityCategory)activityCategory {
  return UIActivityCategoryAction;
}

- (void)performActivity {
  if (!_pasteboardService) {
    [self activityDidFinish:NO];
    return;
  }
  if (_imageData) {
    [self copyImage];
    return;
  }
  [self copyDataItems];
}

#pragma mark - ChromeActivity

- (void)disconnect {
  _pasteboardService = nullptr;
}

#pragma mark - Private

// Copies `_imageData.image` to the pasteboard.
- (void)copyImage {
  UIImage* image = _imageData.image;
  if (!image) {
    [self activityDidFinish:NO];
    return;
  }
  __weak __typeof(self) weakSelf = self;
  _pasteboardService->StoreImage(image, base::BindOnce(^{
                                   [weakSelf activityDidFinish:YES];
                                 }));
}

// Copies `self.dataItems` URLs (and `additionalText` when single) to the
// pasteboard.
- (void)copyDataItems {
  __weak __typeof(self) weakSelf = self;
  NSArray<ShareToData*>* dataItems = self.dataItems;
  if (dataItems.count == 1) {
    ShareToData* firstItem = dataItems.firstObject;
    if (NSString* additionalText = firstItem.additionalText) {
      _pasteboardService->StoreTextAndURL(additionalText, firstItem.shareURL,
                                          base::BindOnce(^{
                                            [weakSelf activityDidFinish:YES];
                                          }));
      return;
    }
  }
  std::vector<GURL> urls;
  for (ShareToData* shareToData in dataItems) {
    urls.push_back(shareToData.shareURL);
  }
  _pasteboardService->StoreURLs(urls, base::BindOnce(^{
                                  [weakSelf activityDidFinish:YES];
                                }));
}

@end
