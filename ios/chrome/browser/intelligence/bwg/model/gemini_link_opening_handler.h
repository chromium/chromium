// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_LINK_OPENING_HANDLER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_LINK_OPENING_HANDLER_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/browser/intelligence/bwg/model/bwg_link_opening_delegate.h"

class PolicyBlocklistService;
class TemplateURLService;
class UrlLoadingBrowserAgent;

@protocol GeminiCommands;
@protocol SceneCommands;

// The handler for opening links for Gemini.
@interface GeminiLinkOpeningHandler : NSObject <BWGLinkOpeningDelegate>

// The handler used to dispatch `GeminiCommands`.
@property(nonatomic, weak) id<GeminiCommands> geminiHandler;

// The handler used to dispatch `SceneCommands`.
@property(nonatomic, weak) id<SceneCommands> sceneHandler;

// Initializes the handler with `URLLoadingAgent`, `policyBlocklistService`,
// and `templateURLService`. Any parameter may be null: a null `URLLoadingAgent`
// makes non-closing new-tab loads and Universal Link handoffs no-ops (while
// `-closePresentedViewsAndOpenURLInNewTab:` still opens via `sceneHandler`), a
// null `policyBlocklistService` fails closed and skips Universal Links, and a
// null `templateURLService` skips default search engine exclusion.
- (instancetype)initWithURLLoader:(UrlLoadingBrowserAgent*)URLLoadingAgent
           policyBlocklistService:
               (PolicyBlocklistService*)policyBlocklistService
               templateURLService:(TemplateURLService*)templateURLService
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// Disconnects the handler from browser services and command handlers. Must be
// called before the `Browser` is destroyed.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_LINK_OPENING_HANDLER_H_
