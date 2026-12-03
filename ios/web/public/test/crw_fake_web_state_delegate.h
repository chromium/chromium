// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_PUBLIC_TEST_CRW_FAKE_WEB_STATE_DELEGATE_H_
#define IOS_WEB_PUBLIC_TEST_CRW_FAKE_WEB_STATE_DELEGATE_H_

#import "ios/web/public/web_state_delegate_bridge.h"
#import "url/origin.h"

// Stub implementation for CRWWebStateDelegate protocol.
@interface CRWFakeWebStateDelegate : NSObject <CRWWebStateDelegate>

// web::WebState::OpenURLParams in `webState:openURLWithParams:` call.
@property(nonatomic, readonly)
    const web::WebState::OpenURLParams* openURLParams;
// web::WebState received in delegate method calls.
@property(nonatomic, readonly) web::WebState* webState;
// Whether `webState:createNewWebStateForURL:openerURL:initiatedByUser:` has
// been called or not.
@property(nonatomic, readonly) BOOL webStateCreationRequested;
// Whether `closeWebState:` has been called or not.
@property(nonatomic, readonly) BOOL webStateClosingRequested;
// Whether `webState:runRepostFormDialogWithCompletionHandler:` has been called
// or not.
@property(nonatomic, readonly) BOOL repostFormWarningRequested;
// Whether `webState:shouldAllowCopyWithDecisionHandler:` has been called or
// not.
@property(nonatomic, readonly) BOOL copyAllowedRequested;
// Whether `webState:shouldAllowPasteWithDecisionHandler:` has been called or
// not.
@property(nonatomic, readonly) BOOL pasteAllowedRequested;
// Whether `webState:shouldAllowCutWithDecisionHandler:` has been called or not.
@property(nonatomic, readonly) BOOL cutAllowedRequested;
// Whether `webState:webStateDidFinishClipboardRead:` has been called or not.
@property(nonatomic, readonly) BOOL didFinishClipboardReadRequested;
// Whether `javaScriptDialogPresenterForWebState:` has been called or not.
@property(nonatomic, readonly) BOOL javaScriptDialogPresenterRequested;
// Whether `webState:handlePermissions:forOrigin:decisionHandler:` has been
// called or not.
@property(nonatomic, readonly) BOOL permissionsRequestHandled;
// Last origin requested via
// `webState:handlePermissions:forOrigin:decisionHandler:`.
@property(nonatomic, readonly)
    const url::Origin& lastRequestedPermissionsOrigin;
// Whether `webState:requestGeolocation:decisionHandler:` has been called or
// not.
@property(nonatomic, readonly) BOOL geolocationRequestHandled;
// Last origin requested via `webState:requestGeolocation:decisionHandler:`.
@property(nonatomic, readonly) const GURL& lastRequestedGeolocationOrigin;
// Whether `webState:didRequestHTTPAuthForProtectionSpace:...` has been called
// or not.
@property(nonatomic, readonly) BOOL httpAuthenticationRequested;
// Whether `webState:didRequestClientCertAuthForProtectionSpace:...` has been
// called or not.
@property(nonatomic, readonly) BOOL clientCertAuthenticationRequested;
// Whether `webState:didRequestProxyAuthForProtectionSpace:...` has been called
// or not.
@property(nonatomic, readonly) BOOL proxyAuthenticationRequested;
// Specifies the return value of `isAppLaunchingAllowedForWebState:`.
@property(nonatomic) BOOL isAppLaunchingAllowedForWebStateReturnValue;

@end

#endif  // IOS_WEB_PUBLIC_TEST_CRW_FAKE_WEB_STATE_DELEGATE_H_
