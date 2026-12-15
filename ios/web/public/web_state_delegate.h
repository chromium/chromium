// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_PUBLIC_WEB_STATE_DELEGATE_H_
#define IOS_WEB_PUBLIC_WEB_STATE_DELEGATE_H_

#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#include <set>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "build/blink_buildflags.h"
#import "ios/web/public/navigation/form_warning_type.h"
#import "ios/web/public/permissions/permissions.h"
#import "ios/web/public/web_state.h"

@protocol CRWResponderInputView;
@class UIViewController;

namespace url {
class Origin;
}  // namespace url

namespace web {

struct ContextMenuParams;
class JavaScriptDialogPresenter;

// Objects implement this interface to get notified about changes in the
// WebState and to provide necessary functionality.
class WebStateDelegate {
 public:
  WebStateDelegate();

  // Called when `source` wants to open a new window. `url` is the URL of
  // the new window; `opener_url` is the URL of the page which requested a
  // window to be open; `initiated_by_user` is true if action was caused by the
  // user. `source` will not open a window if this method returns nil. This
  // method can not return `source`.
  virtual WebState* CreateNewWebState(WebState* source,
                                      const GURL& url,
                                      const GURL& opener_url,
                                      bool initiated_by_user);

  // Called when the page calls wants to close self by calling window.close()
  // JavaScript API.
  virtual void CloseWebState(WebState* source);

  // Returns the WebState the URL is opened in, or nullptr if the URL wasn't
  // opened immediately.
  virtual WebState* OpenURLFromWebState(WebState* source,
                                        const WebState::OpenURLParams& params);

  // Requests the repost form confirmation dialog. Clients must call `callback`
  // with true to allow repost and with false to cancel the repost. If this
  // method is not implemented then WebState will repost the form.
  virtual void ShowRepostFormWarningDialog(
      WebState* source,
      FormWarningType warning_type,
      base::OnceCallback<void(bool)> callback);

  // Called when a copy operation is initiated. The delegate must call
  // `callback` with `true` to allow the copy or `false` to prevent it.
  // By default, copy is allowed.
  virtual void ShouldAllowCopy(WebState* source,
                               base::OnceCallback<void(bool)> callback);

  // Called when a paste operation is initiated. The delegate must call
  // `callback` with `true` to allow the paste or `false` to prevent it.
  // By default, paste is allowed.
  virtual void ShouldAllowPaste(WebState* source,
                                base::OnceCallback<void(bool)> callback);

  // Called when a cut operation is initiated. The delegate must call
  // `callback` with `true` to allow the cut or `false` to prevent it.
  // By default, cut is allowed.
  virtual void ShouldAllowCut(WebState* source,
                              base::OnceCallback<void(bool)> callback);

  // Called after the user or a script pasted content into the page.
  virtual void DidFinishClipboardRead(WebState* source);

  // Returns a pointer to a service to manage dialogs. May return nullptr in
  // which case dialogs aren't shown.
  // TODO(crbug.com/40473860): Find better place for this method.
  virtual JavaScriptDialogPresenter* GetJavaScriptDialogPresenter(
      WebState* source);

  // Called when web resource requests the user's permission to access
  // `web::Permission`. `origin` is the top-level document origin that WebKit
  // attributes the request to, including for requests from iframes (see
  // `UIDelegate::UIClient::decidePolicyForUserMediaPermissionRequest` in
  // WebKit). It may differ from the origin of the last committed URL of
  // `source` (e.g. while a popup's initial navigation is still pending).
  //
  // The delegate should use the `handler` function to answer to the request to
  // grant, deny media permissions or show the default prompt that asks for
  // permissions.
  virtual void HandlePermissionsDecisionRequest(
      WebState* source,
      NSArray<NSNumber*>* permissions,
      const url::Origin& origin,
      WebStatePermissionDecisionHandler handler);

  // Called when a web resource from `origin` requests the user's permission to
  // access geolocation.
  //
  // This delegate method is only invoked on iOS 27 and later, where WebKit
  // provides native geolocation permission delegation via WKUIDelegate.
  //
  // The delegate should use the `handler` function to answer the request to
  // grant, deny geolocation permission, or show the default prompt.
  virtual void RequestGeolocationPermission(
      WebState* source,
      const GURL& origin,
      WebStatePermissionDecisionHandler handler);

  // Called when a request receives an authentication challenge specified by
  // `protection_space`, and is unable to respond using cached credentials.
  // Also called for proxy authentication challenges (HTTP 407) when
  // `OnProxyAuthChallenge` is not implemented, so that embedders that still
  // rely on `OnAuthRequired` to handle proxy auth challenges keep working.
  // Clients must call `callback` even if they want to cancel authentication
  // (in which case `username` or `password` should be nil).
  using HTTPAuthCallback =
      base::OnceCallback<void(NSString* username, NSString* password)>;
  virtual void OnAuthRequired(WebState* source,
                              NSURLProtectionSpace* protection_space,
                              NSURLCredential* proposed_credential,
                              HTTPAuthCallback callback);

  // Called when a request receives an authentication challenge specified by
  // `protection_space`, and is unable to respond using cached credentials.
  // Clients must call `callback` even if they want to cancel authentication
  // (in which case `identity` should be nil).
  using ClientCertAuthCallback =
      base::OnceCallback<void(SecIdentityRef identity)>;
  virtual void OnAuthRequired(WebState* source,
                              NSURLProtectionSpace* protection_space,
                              ClientCertAuthCallback callback);

  // Called when a request receives a proxy authentication challenge (HTTP 407)
  // specified by `protection_space`, and is unable to respond using cached
  // credentials. `failure_response` is the response that caused the challenge
  // to be issued, or nil if no response was received. Clients must call
  // `callback` with `username` and `password` on success, with `error` to
  // cancel the challenge and fail the navigation with `error`, or with nil
  // parameters to reject the protection space, which lets iOS handle the
  // challenge, e.g. by prompting for credentials. An `NSURLErrorCancelled`
  // error only cancels the challenge, without being used as the navigation
  // error. Credentials given to `callback` aren't persisted, so this is called
  // for every proxy challenge, typically once per new proxy connection. By
  // default, forwards the challenge to `OnAuthRequired` to maintain
  // backwards compatibility for embedders that rely on `OnAuthRequired` for
  // handling proxy auth challenges. Available in iOS 18.1 and later.
  using ProxyAuthCallback = base::OnceCallback<
      void(NSString* username, NSString* password, NSError* error)>;
  virtual void OnProxyAuthChallenge(WebState* source,
                                    NSURLProtectionSpace* protection_space,
                                    NSURLCredential* proposed_credential,
                                    NSURLResponse* failure_response,
                                    ProxyAuthCallback callback)
      API_AVAILABLE(ios(18.1));

  // Returns the UIView used to contain the WebView for sizing purposes. Can be
  // nil.
  virtual UIView* GetWebViewContainer(WebState* source);

  // Called when the context menu is triggered and now it is required to
  // provide a UIContextMenuConfiguration to `completion_handler` to generate
  // the context menu.
  virtual void ContextMenuConfiguration(
      WebState* source,
      const ContextMenuParams& params,
      void (^completion_handler)(UIContextMenuConfiguration*));

  // Returns a custom context menu configuration.
  virtual UIContextMenuConfiguration* GetCustomContextMenuConfiguration();

  // Called when the context menu configuration is loaded.
  virtual void ContextMenuConfigurationLoaded(
      UIContextMenuConfiguration* configuration,
      UIContextMenuConfiguration* update) {}

  // Called when the context menu will commit with animator.
  virtual void ContextMenuWillCommitWithAnimator(
      WebState* source,
      id<UIContextMenuInteractionCommitAnimating> animator);

  // UIResponder Form Input APIs, consult Apple's UIResponder documentation for
  // more info.
  virtual id<CRWResponderInputView> GetResponderInputView(WebState* source);

  // Provides an opportunity to the delegate to react to the creation of the web
  // view.
  virtual void OnNewWebViewCreated(WebState* source);

 protected:
  virtual ~WebStateDelegate();

 private:
  friend class FakeWebState;
  friend class WebStateImpl;
#if BUILDFLAG(USE_BLINK)
  friend class ContentWebState;
#endif

  // Called when `this` becomes the WebStateDelegate for `source`.
  void Attach(WebState* source);

  // Called when `this` is no longer the WebStateDelegate for `source`.
  void Detach(WebState* source);

  // The WebStates for which `this` is currently a delegate.
  std::set<raw_ptr<WebState>> attached_states_;
};

}  // namespace web

#endif  // IOS_WEB_PUBLIC_WEB_STATE_DELEGATE_H_
