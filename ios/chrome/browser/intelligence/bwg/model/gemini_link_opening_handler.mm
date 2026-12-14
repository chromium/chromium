// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/model/gemini_link_opening_handler.h"

#import <UIKit/UIKit.h>

#import "base/check.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "components/policy/core/browser/url_list/policy_blocklist_service.h"
#import "components/policy/core/browser/url_list/url_blocklist_manager.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/search_engines/model/search_engines_util.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "net/base/apple/url_conversions.h"
#import "url/gurl.h"
#import "url/url_constants.h"

@implementation GeminiLinkOpeningHandler {
  // The URL loading agent for opening URLs.
  raw_ptr<UrlLoadingBrowserAgent> _URLLoadingAgent;
  // The enterprise URL blocklist service checked before Universal Link handoff.
  raw_ptr<PolicyBlocklistService> _policyBlocklistService;
  // The template URL service used to keep default search engine links in
  // Chrome.
  raw_ptr<TemplateURLService> _templateURLService;
}

- (instancetype)initWithURLLoader:(UrlLoadingBrowserAgent*)URLLoadingAgent
           policyBlocklistService:
               (PolicyBlocklistService*)policyBlocklistService
               templateURLService:(TemplateURLService*)templateURLService {
  self = [super init];
  if (self) {
    _URLLoadingAgent = URLLoadingAgent;
    _policyBlocklistService = policyBlocklistService;
    _templateURLService = templateURLService;
  }
  return self;
}

#pragma mark - Public

- (void)disconnect {
  _URLLoadingAgent = nullptr;
  _policyBlocklistService = nullptr;
  _templateURLService = nullptr;
  _geminiHandler = nil;
  _sceneHandler = nil;
}

#pragma mark - BWGLinkOpeningDelegate

- (void)openURLInNewTab:(NSString*)URL {
  CHECK([NSThread isMainThread]);
  GURL gurl = GURL(base::SysNSStringToUTF8(URL));
  if (!gurl.is_valid() || !_URLLoadingAgent) {
    // `_URLLoadingAgent` may be null if omitted at init or after `-disconnect`.
    return;
  }

  if ([self shouldAttemptUniversalLinkForURL:gurl]) {
    NSURL* targetURL = net::NSURLWithGURL(gurl);
    if (targetURL) {
      // Capture `gurl` directly instead of round-tripping `targetURL` back to
      // `GURL` on fallback, since `net::NSURLWithGURL()` percent-encodes
      // characters like `[` and `]`.
      __weak __typeof(self) weakSelf = self;
      [[UIApplication sharedApplication]
                    openURL:targetURL
                    options:@{
                      UIApplicationOpenURLOptionUniversalLinksOnly : @YES
                    }
          completionHandler:^(BOOL success) {
            [weakSelf didAttemptUniversalLinkForURL:gurl opened:success];
          }];
      return;
    }
  }

  [self loadURLInNewTab:gurl closePresentedViews:NO];
}

- (void)closePresentedViewsAndOpenURLInNewTab:(NSString*)URL {
  GURL gurl = GURL(base::SysNSStringToUTF8(URL));
  if (!gurl.is_valid()) {
    return;
  }
  [self loadURLInNewTab:gurl closePresentedViews:YES];
}

- (void)openImmersiveLearningCardURLInWebModal:(NSURL*)URL {
  GURL gurl = net::GURLWithNSURL(URL);
  if (!gurl.is_valid()) {
    return;
  }

  if (ShouldOpenGeminiQuizzesInNewTab()) {
    [self loadURLInNewTab:gurl closePresentedViews:NO];
    return;
  }

  if (!_geminiHandler) {
    // `_geminiHandler` is nil after `-disconnect` is called.
    return;
  }

  RecordURLOpened();
  RecordGeminiImmersiveLearningCardWebModalOpened();
  [_geminiHandler showGeminiWebModalForURL:gurl];
}

#pragma mark - Private

// Returns YES if `URL` is eligible for native app handoff via iOS Universal
// Links. Non-HTTPS schemes, URLs blocked by enterprise `URLBlocklist`, and
// default search engine URLs stay in Chrome.
- (BOOL)shouldAttemptUniversalLinkForURL:(const GURL&)URL {
  if (!URL.SchemeIs(url::kHttpsScheme)) {
    return NO;
  }

  // Fail closed when `_policyBlocklistService` is unavailable so enterprise
  // URL blocking is never bypassed.
  if (!_policyBlocklistService ||
      _policyBlocklistService->GetURLBlocklistState(URL) ==
          policy::URLBlocklist::URLBlocklistState::URL_IN_BLOCKLIST) {
    return NO;
  }

  if (search_engines::IsDefaultSearchEngineSearchOrRootURL(_templateURLService,
                                                           URL)) {
    return NO;
  }

  return YES;
}

// Handles completion of a Universal Link handoff attempt for `URL`, falling
// back to loading `URL` in a new Chrome tab when unhandled.
- (void)didAttemptUniversalLinkForURL:(const GURL&)URL opened:(BOOL)opened {
  CHECK([NSThread isMainThread]);
  if (!_URLLoadingAgent) {
    // `_URLLoadingAgent` may be null if omitted at init or after `-disconnect`.
    return;
  }

  if (opened) {
    RecordURLOpened();
    return;
  }

  [self loadURLInNewTab:URL closePresentedViews:NO];
}

// Loads `URL` in a new tab, optionally closing presented views first, and
// minimizes Gemini if invoked.
- (void)loadURLInNewTab:(const GURL&)URL
    closePresentedViews:(BOOL)closePresentedViews {
  if (!URL.is_valid()) {
    return;
  }

  if (closePresentedViews) {
    if (!_sceneHandler) {
      // `_sceneHandler` is nil after `-disconnect` is called.
      return;
    }
    OpenNewTabCommand* command =
        [OpenNewTabCommand commandWithURLFromChrome:URL];
    [_sceneHandler closePresentedViewsAndOpenURL:command];
  } else {
    if (!_URLLoadingAgent) {
      // `_URLLoadingAgent` may be null if omitted at init or after
      // `-disconnect`.
      return;
    }
    UrlLoadParams params = UrlLoadParams::InNewTab(URL);
    params.append_to = OpenPosition::kCurrentTab;
    _URLLoadingAgent->Load(params);
  }

  RecordURLOpened();

  [_geminiHandler minimizeGeminiIfInvoked];
}

@end
