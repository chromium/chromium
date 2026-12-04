// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/coordinator/composebox_navigation_mediator.h"

#import "base/memory/raw_ptr.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/url_loading/model/java_script_url_target.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "url/gurl.h"
#import "url/url_constants.h"

@implementation ComposeboxNavigationMediator {
  // The URL loading browser agent.
  raw_ptr<UrlLoadingBrowserAgent> _urlLoadingBrowserAgent;
  // Command handler used to dismiss the composebox after loading a URL.
  __weak id<BrowserCoordinatorCommands> _browserCoordinatorHandler;
  // The target page when the composebox was started. `javascript:` URLs only
  // run if the active tab is still on this page, so that a navigation behind
  // the composebox can't make them run on another page.
  JavaScriptURLTarget _javaScriptURLTarget;
}

- (instancetype)initWithUrlLoadingBrowserAgent:
                    (UrlLoadingBrowserAgent*)urlLoadingBrowserAgent
                     browserCoordinatorHandler:(id<BrowserCoordinatorCommands>)
                                                   browserCoordinatorHandler {
  self = [super init];
  if (self) {
    _urlLoadingBrowserAgent = urlLoadingBrowserAgent;
    _browserCoordinatorHandler = browserCoordinatorHandler;
    if (_urlLoadingBrowserAgent) {
      _javaScriptURLTarget =
          _urlLoadingBrowserAgent->CaptureJavaScriptURLTarget();
    }
  }
  return self;
}

- (void)disconnect {
  _urlLoadingBrowserAgent = nullptr;
  _browserCoordinatorHandler = nil;
  _javaScriptURLTarget = JavaScriptURLTarget();
}

#pragma mark - ComposeboxURLLoader

- (void)prepareLoadWithClientToAimMessage:
    (const lens::ClientToAimMessage&)message {
  // NO-OP
}

- (void)loadURLParams:(const UrlLoadParams&)URLLoadParams {
  if (_urlLoadingBrowserAgent) {
    if (URLLoadParams.web_params.url.SchemeIs(url::kJavaScriptScheme)) {
      _urlLoadingBrowserAgent->LoadJavaScriptURL(URLLoadParams.web_params.url,
                                                 _javaScriptURLTarget);
    } else {
      _urlLoadingBrowserAgent->Load(URLLoadParams);
    }
  }
  [_browserCoordinatorHandler hideComposebox];
}

@end
