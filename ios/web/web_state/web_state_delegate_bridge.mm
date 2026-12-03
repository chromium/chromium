// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/public/web_state_delegate_bridge.h"

#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "ios/web/public/ui/context_menu_params.h"

namespace web {

WebStateDelegateBridge::WebStateDelegateBridge(id<CRWWebStateDelegate> delegate)
    : delegate_(delegate) {}

WebStateDelegateBridge::~WebStateDelegateBridge() {}

WebState* WebStateDelegateBridge::CreateNewWebState(WebState* source,
                                                    const GURL& url,
                                                    const GURL& opener_url,
                                                    bool initiated_by_user) {
  SEL selector = @selector(webState:
            createNewWebStateForURL:openerURL:initiatedByUser:);
  if ([delegate_ respondsToSelector:selector]) {
    return [delegate_ webState:source
        createNewWebStateForURL:url
                      openerURL:opener_url
                initiatedByUser:initiated_by_user];
  }
  return nullptr;
}

void WebStateDelegateBridge::CloseWebState(WebState* source) {
  if ([delegate_ respondsToSelector:@selector(closeWebState:)]) {
    [delegate_ closeWebState:source];
  }
}

WebState* WebStateDelegateBridge::OpenURLFromWebState(
    WebState* source,
    const WebState::OpenURLParams& params) {
  if ([delegate_ respondsToSelector:@selector(webState:openURLWithParams:)]) {
    return [delegate_ webState:source openURLWithParams:params];
  }
  return nullptr;
}

void WebStateDelegateBridge::ShowRepostFormWarningDialog(
    WebState* source,
    FormWarningType warning_type,
    base::OnceCallback<void(bool)> callback) {
  SEL selector = @selector(webState:runRepostFormDialogWithCompletionHandler:);
  if ([delegate_ respondsToSelector:selector]) {
    [delegate_ webState:source
        runRepostFormDialogWithCompletionHandler:base::CallbackToBlock(
                                                     std::move(callback))];
  } else {
    bool default_response =
        warning_type == FormWarningType::kRepost ? true : false;
    std::move(callback).Run(default_response);
  }
}

void WebStateDelegateBridge::ShouldAllowCopy(
    WebState* source,
    base::OnceCallback<void(bool)> callback) {
  SEL selector = @selector(webState:shouldAllowCopyWithDecisionHandler:);
  if ([delegate_ respondsToSelector:selector]) {
    [delegate_ webState:source
        shouldAllowCopyWithDecisionHandler:base::CallbackToBlock(
                                               std::move(callback))];
  } else {
    std::move(callback).Run(true);
  }
}

void WebStateDelegateBridge::ShouldAllowPaste(
    WebState* source,
    base::OnceCallback<void(bool)> callback) {
  SEL selector = @selector(webState:shouldAllowPasteWithDecisionHandler:);
  if ([delegate_ respondsToSelector:selector]) {
    [delegate_ webState:source
        shouldAllowPasteWithDecisionHandler:base::CallbackToBlock(
                                                std::move(callback))];
  } else {
    std::move(callback).Run(true);
  }
}

void WebStateDelegateBridge::ShouldAllowCut(
    WebState* source,
    base::OnceCallback<void(bool)> callback) {
  SEL selector = @selector(webState:shouldAllowCutWithDecisionHandler:);
  if ([delegate_ respondsToSelector:selector]) {
    [delegate_ webState:source
        shouldAllowCutWithDecisionHandler:base::CallbackToBlock(
                                              std::move(callback))];
  } else {
    std::move(callback).Run(true);
  }
}

void WebStateDelegateBridge::DidFinishClipboardRead(WebState* source) {
  if ([delegate_
          respondsToSelector:@selector(webStateDidFinishClipboardRead:)]) {
    [delegate_ webStateDidFinishClipboardRead:source];
  }
}

JavaScriptDialogPresenter* WebStateDelegateBridge::GetJavaScriptDialogPresenter(
    WebState* source) {
  SEL selector = @selector(javaScriptDialogPresenterForWebState:);
  if ([delegate_ respondsToSelector:selector]) {
    return [delegate_ javaScriptDialogPresenterForWebState:source];
  }
  return nullptr;
}

void WebStateDelegateBridge::HandlePermissionsDecisionRequest(
    WebState* source,
    NSArray<NSNumber*>* permissions,
    const url::Origin& origin,
    WebStatePermissionDecisionHandler handler) {
  if ([delegate_ respondsToSelector:@selector(webState:handlePermissions:
                                              forOrigin:decisionHandler:)]) {
    [delegate_ webState:source
        handlePermissions:permissions
                forOrigin:origin
          decisionHandler:handler];
  } else {
    handler(PermissionDecisionShowDefaultPrompt);
  }
}

void WebStateDelegateBridge::RequestGeolocationPermission(
    WebState* source,
    const GURL& origin,
    WebStatePermissionDecisionHandler handler) {
  if ([delegate_ respondsToSelector:
                     @selector(webState:requestGeolocation:decisionHandler:)]) {
    [delegate_ webState:source
        requestGeolocation:origin
           decisionHandler:handler];
  } else {
    handler(PermissionDecisionShowDefaultPrompt);
  }
}

void WebStateDelegateBridge::OnAuthRequired(
    WebState* source,
    NSURLProtectionSpace* protection_space,
    NSURLCredential* proposed_credential,
    HTTPAuthCallback callback) {
  if ([delegate_
          respondsToSelector:@selector
          (webState:
              didRequestHTTPAuthForProtectionSpace:proposedCredential
                                                  :completionHandler:)]) {
    __block HTTPAuthCallback local_callback = std::move(callback);
    [delegate_ webState:source
        didRequestHTTPAuthForProtectionSpace:protection_space
                          proposedCredential:proposed_credential
                           completionHandler:^(NSString* username,
                                               NSString* password) {
                             std::move(local_callback).Run(username, password);
                           }];
  } else {
    std::move(callback).Run(nil, nil);
  }
}

void WebStateDelegateBridge::OnAuthRequired(
    WebState* source,
    NSURLProtectionSpace* protection_space,
    ClientCertAuthCallback callback) {
  if ([delegate_
          respondsToSelector:@selector
          (webState:
              didRequestClientCertAuthForProtectionSpace:completionHandler:)]) {
    [delegate_ webState:source
        didRequestClientCertAuthForProtectionSpace:protection_space
                                 completionHandler:base::CallbackToBlock(
                                                       std::move(callback))];
  } else {
    std::move(callback).Run(nil);
  }
}

void WebStateDelegateBridge::OnProxyAuthChallenge(
    WebState* source,
    NSURLProtectionSpace* protection_space,
    NSURLCredential* proposed_credential,
    NSURLResponse* failure_response,
    ProxyAuthCallback callback) {
  if ([delegate_
          respondsToSelector:
              @selector(
                  webState:didRequestProxyAuthForProtectionSpace:
                  proposedCredential:failureResponse:completionHandler:)]) {
    [delegate_ webState:source
        didRequestProxyAuthForProtectionSpace:protection_space
                           proposedCredential:proposed_credential
                              failureResponse:failure_response
                            completionHandler:base::CallbackToBlock(
                                                  std::move(callback))];
  } else {
    // Fall back to the base implementation, which forwards the challenge to
    // `OnAuthRequired` so that delegates that do not implement the proxy
    // specific method still get a chance to handle the challenge.
    WebStateDelegate::OnProxyAuthChallenge(
        source, protection_space, proposed_credential, failure_response,
        std::move(callback));
  }
}

UIView* WebStateDelegateBridge::GetWebViewContainer(WebState* source) {
  if ([delegate_ respondsToSelector:@selector(webViewContainerForWebState:)]) {
    return [delegate_ webViewContainerForWebState:source];
  }
  return nil;
}

void WebStateDelegateBridge::ContextMenuConfiguration(
    WebState* source,
    const ContextMenuParams& params,
    void (^completion_handler)(UIContextMenuConfiguration*)) {
  if ([delegate_ respondsToSelector:@selector
                 (webState:
                     contextMenuConfigurationForParams:completionHandler:)]) {
    [delegate_ webState:source
        contextMenuConfigurationForParams:params
                        completionHandler:completion_handler];
  } else {
    completion_handler(nil);
  }
}

void WebStateDelegateBridge::ContextMenuWillCommitWithAnimator(
    WebState* source,
    id<UIContextMenuInteractionCommitAnimating> animator) {
  if ([delegate_ respondsToSelector:@selector(webState:
                                        contextMenuWillCommitWithAnimator:)]) {
    [delegate_ webState:source contextMenuWillCommitWithAnimator:animator];
  }
}

id<CRWResponderInputView> WebStateDelegateBridge::GetResponderInputView(
    WebState* source) {
  if ([delegate_ respondsToSelector:@selector(webStateInputViewProvider:)]) {
    return [delegate_ webStateInputViewProvider:source];
  }
  return nil;
}

void WebStateDelegateBridge::OnNewWebViewCreated(WebState* source) {
  if ([delegate_ respondsToSelector:@selector(webStateDidCreateWebView:)]) {
    [delegate_ webStateDidCreateWebView:source];
  }
}

}  // namespace web
