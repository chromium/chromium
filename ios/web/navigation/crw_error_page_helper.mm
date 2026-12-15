// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/navigation/crw_error_page_helper.h"

#import <ostream>

#import "base/apple/bundle_locations.h"
#import "base/check.h"
#import "base/json/string_escape.h"
#import "base/strings/sys_string_conversions.h"
#import "net/base/url_util.h"
#import "url/gurl.h"

namespace {

const char kOriginalUrlKey[] = "url";

// Returns `text` as a quoted JSON string literal suitable for embedding in
// JavaScript.
NSString* QuoteJavaScriptString(NSString* text) {
  return base::SysUTF8ToNSString(
      base::GetQuotedJSONString(base::SysNSStringToUTF8(text)));
}

// Resturns the path for the error page to be loaded.
NSString* LoadedErrorPageFilePath() {
  NSString* path =
      [base::apple::FrameworkBundle() pathForResource:@"error_page_loaded"
                                               ofType:@"html"];
  DCHECK(path) << "Loaded error page should exist";
  return path;
}

// Returns the path for the error page to be injected.
NSString* InjectedErrorPageFilePath() {
  NSString* path =
      [base::apple::FrameworkBundle() pathForResource:@"error_page_injected"
                                               ofType:@"html"];
  DCHECK(path) << "Injected error page should exist";
  return path;
}

}  // namespace

@interface CRWErrorPageHelper ()
@property(nonatomic, strong) NSError* error;
// The error page HTML to be injected into existing page.
@property(nonatomic, copy) NSString* automaticReloadJavaScript;
@end

@implementation CRWErrorPageHelper

@synthesize failedNavigationURL = _failedNavigationURL;
@synthesize errorPageFileURL = _errorPageFileURL;
@synthesize errorPageFileURLWithoutDontLoad = _errorPageFileURLWithoutDontLoad;

- (instancetype)initWithError:(NSError*)error {
  if ((self = [super init])) {
    _error = [error copy];
  }
  return self;
}

#pragma mark - Properties

- (NSURL*)failedNavigationURL {
  if (!_failedNavigationURL) {
    _failedNavigationURL = self.error.userInfo[NSURLErrorFailingURLErrorKey];
  }
  return _failedNavigationURL;
}

- (NSURL*)errorPageFileURLWithDontLoad:(BOOL)dontLoad {
  NSURLQueryItem* itemURL = [NSURLQueryItem
      queryItemWithName:base::SysUTF8ToNSString(kOriginalUrlKey)
                  value:self.failedNavigationURL.absoluteString];
  NSURLComponents* components =
      [[NSURLComponents alloc] initWithString:@"file:///"];
  components.path = LoadedErrorPageFilePath();
  if (dontLoad) {
    NSURLQueryItem* itemDontLoad = [NSURLQueryItem queryItemWithName:@"dontLoad"
                                                               value:@"true"];
    components.queryItems = @[ itemURL, itemDontLoad ];
  } else {
    components.queryItems = @[ itemURL ];
  }
  // `NSURLComponents` leaves `+` unencoded in query items, whereas both
  // `net::GetValueForKeyInQuery()` and JS `URLSearchParams` decode `+` as a
  // space (`application/x-www-form-urlencoded`). Percent-encode `+` as `%2B`
  // so URLs containing `+` (e.g. search queries) round-trip intact.
  components.percentEncodedQuery = [components.percentEncodedQuery
      stringByReplacingOccurrencesOfString:@"+"
                                withString:@"%2B"];
  DCHECK(components.URL) << "file URL should be valid";
  return components.URL;
}

- (NSURL*)errorPageFileURL {
  if (!_errorPageFileURL) {
    _errorPageFileURL = [self errorPageFileURLWithDontLoad:YES];
  }
  return _errorPageFileURL;
}

- (NSURL*)errorPageFileURLWithoutDontLoad {
  if (!_errorPageFileURLWithoutDontLoad) {
    _errorPageFileURLWithoutDontLoad = [self errorPageFileURLWithDontLoad:NO];
  }
  return _errorPageFileURLWithoutDontLoad;
}

- (NSString*)automaticReloadJavaScript {
  if (!_automaticReloadJavaScript) {
    NSString* path = InjectedErrorPageFilePath();
    NSString* HTMLTemplate =
        [NSString stringWithContentsOfFile:path
                                  encoding:NSUTF8StringEncoding
                                     error:nil];
    NSString* failedNavigationURLString =
        QuoteJavaScriptString(self.failedNavigationURL.absoluteString);
    _automaticReloadJavaScript =
        [NSString stringWithFormat:HTMLTemplate, failedNavigationURLString];
  }
  return _automaticReloadJavaScript;
}

#pragma mark - Public

+ (GURL)failedNavigationURLFromErrorPageFileURL:(const GURL&)URL {
  if (!URL.is_valid()) {
    return GURL();
  }

  if (URL.SchemeIsFile() &&
      URL.GetPath() == base::SysNSStringToUTF8(LoadedErrorPageFilePath())) {
    std::string value;
    if (net::GetValueForKeyInQuery(URL, kOriginalUrlKey, &value)) {
      return GURL(value);
    }
  }

  return GURL();
}

+ (BOOL)isErrorPageFileURL:(const GURL&)URL {
  return [self failedNavigationURLFromErrorPageFileURL:URL].is_valid();
}

- (NSString*)scriptForInjectingHTML:(NSString*)HTML
                 addAutomaticReload:(BOOL)addAutomaticReload {
  NSString* HTMLToInject = HTML;
  if (addAutomaticReload) {
    HTMLToInject =
        [HTMLToInject stringByAppendingString:self.automaticReloadJavaScript];
  }

  // Serialize as JSON to be able to inject HTML characters.
  NSString* JSON = [[NSString alloc]
      initWithData:[NSJSONSerialization dataWithJSONObject:@[ HTMLToInject ]
                                                   options:0
                                                     error:nil]
          encoding:NSUTF8StringEncoding];
  NSString* escapedHTML =
      [JSON substringWithRange:NSMakeRange(1, JSON.length - 2)];

  return
      [NSString stringWithFormat:
                    @"document.open(); document.write(%@); document.close();",
                    escapedHTML];
}

- (BOOL)isErrorPageFileURLForFailedNavigationURL:(NSURL*)URL {
  // Check that `URL` is a file URL of error page.
  if (!URL.fileURL || ![URL.path isEqualToString:self.errorPageFileURL.path]) {
    return NO;
  }
  // Check that `URL` has the same failed URL as `self`.
  NSURLComponents* URLComponents = [NSURLComponents componentsWithURL:URL
                                              resolvingAgainstBaseURL:NO];
  NSURL* failedNavigationURL = nil;
  for (NSURLQueryItem* item in URLComponents.queryItems) {
    if ([item.name isEqualToString:base::SysUTF8ToNSString(kOriginalUrlKey)]) {
      failedNavigationURL = [NSURL URLWithString:item.value];
      break;
    }
  }
  return [failedNavigationURL isEqual:self.failedNavigationURL];
}

@end
