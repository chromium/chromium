// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/sharing/ui_bundled/sharing_params.h"

#import "ios/chrome/browser/shared/ui/util/url_with_title.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "url/gurl.h"

namespace {

// URL to share when user selects "Share Chrome".
constexpr char kChromeAppStoreUrl[] =
    "https://apps.apple.com/app/id535886823?pt=9008&ct=iosChromeShare&mt=8";

}  // namespace

@implementation SharingParams

+ (instancetype)paramsForSharingChrome {
  NSString* title =
      l10n_util::GetNSString(IDS_IOS_OVERFLOW_MENU_SHARE_CHROME_TITLE);
  NSString* additionalText =
      l10n_util::GetNSString(IDS_IOS_OVERFLOW_MENU_SHARE_CHROME_DESC);
  return [[self alloc] initWithURL:GURL(kChromeAppStoreUrl)
                             title:title
                    additionalText:additionalText
                          scenario:SharingScenario::ShareChrome];
}

+ (instancetype)paramsForHighlightWithURL:(const GURL&)URL
                                    title:(NSString*)title
                             selectedText:(NSString*)selectedText {
  return [[self alloc] initWithURL:URL
                             title:title
                    additionalText:selectedText
                          scenario:SharingScenario::SharedHighlight];
}

- (instancetype)initWithScenario:(SharingScenario)scenario {
  if ((self = [super init])) {
    _scenario = scenario;
  }
  return self;
}

- (instancetype)initWithImage:(UIImage*)image
                        title:(NSString*)title
                     scenario:(SharingScenario)scenario {
  DCHECK(image);
  DCHECK(title);
  if ((self = [self initWithScenario:scenario])) {
    _image = image;
    _imageTitle = title;
  }
  return self;
}

- (instancetype)initWithURL:(const GURL&)URL
                      title:(NSString*)title
                   scenario:(SharingScenario)scenario {
  self = [self initWithURLs:@[ [[URLWithTitle alloc] initWithURL:URL
                                                           title:title] ]
                   scenario:scenario];
  return self;
}

- (instancetype)initWithURLs:(NSArray<URLWithTitle*>*)URLs
                    scenario:(SharingScenario)scenario {
  DCHECK(URLs.count);
  if ((self = [self initWithScenario:scenario])) {
    _URLs = [URLs copy];
  }
  return self;
}

#pragma mark - Private

// Initializes an instance configured to share a `URL`, along with its `title`
// and `additionalText`, for the metrics `scenario`.
- (instancetype)initWithURL:(const GURL&)URL
                      title:(NSString*)title
             additionalText:(NSString*)additionalText
                   scenario:(SharingScenario)scenario {
  DCHECK(additionalText);

  if ((self = [self initWithURL:URL title:title scenario:scenario])) {
    _additionalText = [additionalText copy];
  }
  return self;
}

@end
