// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_ACTUATION_HANDLER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_ACTUATION_HANDLER_H_

#import <Foundation/Foundation.h>

#import "components/sessions/core/session_id.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_actuation_delegate.h"

class AuthenticationService;
@class GeminiTaskApprovalHandler;
class PrefService;
class WebStateList;

namespace actor {
class ActorService;
class EnterprisePolicyChecker;
}  // namespace actor

// The handler for Gemini actuations, bridging to the Actor orchestration layer.
// A task starts from what the user approved in a `GeminiTaskApprovalHandler`.
//
// `GeminiActuationDelegate` completion blocks always run asynchronously, never
// while the call is on the stack.
@interface GeminiActuationHandler : NSObject <GeminiActuationDelegate>

// Initializes the handler with `actorService`, `policyChecker`, `prefService`,
// `webStateList`, `authenticationService`, `browserId`, and
// `taskApprovalHandler`, of which it becomes the delegate. Fails closed if
// `policyChecker` is null or destroyed. Crashes if `prefService` or
// `taskApprovalHandler` is null.
- (instancetype)
     initWithActorService:(actor::ActorService*)actorService
            policyChecker:(actor::EnterprisePolicyChecker*)policyChecker
              prefService:(PrefService*)prefService
             webStateList:(WebStateList*)webStateList
    authenticationService:(AuthenticationService*)authenticationService
                browserId:(SessionID)browserId
      taskApprovalHandler:(GeminiTaskApprovalHandler*)taskApprovalHandler
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// Stops the tasks created by this handler. Their pending requests are answered
// asynchronously with `kTaskWentAway`, or dropped if `ActorService` shuts down
// first.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_ACTUATION_HANDLER_H_
