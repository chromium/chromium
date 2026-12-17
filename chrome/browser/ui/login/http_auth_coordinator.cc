// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/login/http_auth_coordinator.h"

#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/enterprise/net/enterprise_proxy_error_service_factory.h"
#include "chrome/browser/preloading/prefetch/no_state_prefetch/chrome_no_state_prefetch_contents_delegate.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/login/login_handler.h"
#include "chrome/browser/ui/login/login_tab_helper.h"
#include "components/enterprise/net/content/enterprise_proxy_tab_helper.h"
#include "components/enterprise/net/core/enterprise_proxy_error_service.h"
#include "components/no_state_prefetch/browser/no_state_prefetch_contents.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/common/content_features.h"
#include "extensions/buildflags/buildflags.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "content/public/browser/guest_page_holder.h"
#include "extensions/browser/api/web_request/web_request_api.h"
#include "extensions/browser/guest_view/web_view/web_view_guest.h"
#endif

#if !BUILDFLAG(IS_ANDROID)
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#endif

HttpAuthCoordinator::HttpAuthCoordinator() = default;
HttpAuthCoordinator::~HttpAuthCoordinator() = default;

std::unique_ptr<content::LoginDelegate>
HttpAuthCoordinator::CreateLoginDelegate(
    content::WebContents* web_contents,
    content::BrowserContext* browser_context,
    const net::AuthChallengeInfo& auth_info,
    const content::GlobalRequestID& request_id,
    bool is_request_for_primary_main_frame_navigation,
    bool is_request_for_navigation,
    const GURL& url,
    scoped_refptr<net::HttpResponseHeaders> response_headers,
    bool first_auth_attempt,
    bool do_not_prompt_for_login,
    content::GuestPageHolder* guest,
    content::LoginDelegate::LoginAuthRequiredCallback auth_required_callback) {
  auto flow_owned = std::make_unique<Flow>(
      this, web_contents, auth_info, request_id,
      is_request_for_primary_main_frame_navigation, is_request_for_navigation,
      url, response_headers, first_auth_attempt, do_not_prompt_for_login,
      std::move(auth_required_callback));
  Flow* flow = flow_owned.get();
  flows_[flow] = std::move(flow_owned);

  // The enterprise proxy error service and extensions don't show login UI, so
  // they may also answer requests with `do_not_prompt_for_login`. ShowDialog()
  // never shows UI for such requests.
  if (flow->ForwardToEnterpriseProxy(browser_context)) {
    return std::make_unique<LoginDelegateWrapper>(flow);
  }

  if (!flow->ForwardToExtension(guest, browser_context)) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&Flow::ShowDialog, flow->GetWeakPtr()));
  }

  return std::make_unique<LoginDelegateWrapper>(flow);
}

void HttpAuthCoordinator::CreateLoginTabHelper(
    content::WebContents* web_contents) {
  LoginTabHelper::CreateForWebContents(web_contents);
}

std::unique_ptr<content::LoginDelegate>
HttpAuthCoordinator::CreateLoginDelegateFromLoginHandler(
    content::WebContents* web_contents,
    const net::AuthChallengeInfo& auth_info,
    const content::GlobalRequestID& request_id,
    const GURL& url,
    scoped_refptr<net::HttpResponseHeaders> response_headers,
    content::LoginDelegate::LoginAuthRequiredCallback auth_required_callback) {
  std::unique_ptr<LoginHandler> login_handler = LoginHandler::Create(
      auth_info, web_contents, std::move(auth_required_callback));
  login_handler->ShowLoginPrompt(url);
  return login_handler;
}

HttpAuthCoordinator::Flow::Flow(
    HttpAuthCoordinator* coordinator,
    content::WebContents* web_contents,
    const net::AuthChallengeInfo& auth_info,
    const content::GlobalRequestID& request_id,
    bool is_request_for_primary_main_frame_navigation,
    bool is_request_for_navigation,
    const GURL& url,
    scoped_refptr<net::HttpResponseHeaders> response_headers,
    bool first_auth_attempt,
    bool do_not_prompt_for_login,
    content::LoginDelegate::LoginAuthRequiredCallback auth_required_callback)
    : coordinator_(coordinator),
      auth_info_(auth_info),
      request_id_(request_id),
      is_request_for_primary_main_frame_navigation_(
          is_request_for_primary_main_frame_navigation),
      is_request_for_navigation_(is_request_for_navigation),
      url_(url),
      response_headers_(response_headers),
      first_auth_attempt_(first_auth_attempt),
      do_not_prompt_for_login_(do_not_prompt_for_login),
      callback_(std::move(auth_required_callback)) {
  if (web_contents) {
    web_contents_ = web_contents->GetWeakPtr();
  }
}

HttpAuthCoordinator::Flow::~Flow() = default;

void HttpAuthCoordinator::Flow::WrapperDestroyed() {
  callback_.Reset();
  login_handler_.reset();

  // For now, we tie the lifetime of Flow to that of the wrapper.
  coordinator_->FlowFinished(this);
}

bool HttpAuthCoordinator::Flow::ForwardToEnterpriseProxy(
    content::BrowserContext* browser_context) {
  if (!auth_info_.is_proxy || !browser_context) {
    return false;
  }

  Profile* profile = Profile::FromBrowserContext(browser_context);
  auto* error_service =
      EnterpriseProxyErrorServiceFactory::GetForProfile(profile);
  if (!error_service) {
    return false;
  }

  // For primary main frame navigations, retrieve the active NavigationID from
  // the tab's EnterpriseProxyTabHelper to correlate this 407 challenge with the
  // impending error page commit.
  //
  // For subresources, iframes, or background requests, the disguised error is
  // still intercepted and auth is aborted but without login dialog/top-level
  // error page. (`navigation_id` defaults to 0)
  int64_t navigation_id = 0;
  if (is_request_for_primary_main_frame_navigation_ && web_contents_) {
    if (auto* tab_helper = enterprise_net::EnterpriseProxyTabHelper::From(
            tabs::TabInterface::MaybeGetFromContents(web_contents_.get()))) {
      navigation_id = tab_helper->active_navigation_id();
    }
  }

  auto interception = error_service->EvaluateProxyAuthChallenge(
      auth_info_, url_, response_headers_, navigation_id, first_auth_attempt_);
  if (!interception) {
    return false;
  }

  error_service->ResolveProxyAuthChallenge(
      *std::move(interception),
      base::BindOnce(&Flow::OnCredentials, GetWeakPtr()));
  return true;
}

bool HttpAuthCoordinator::Flow::ForwardToExtension(
    content::GuestPageHolder* guest,
    content::BrowserContext* browser_context) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // If the WebRequest API wants to take a shot at intercepting this, we can
  // return immediately. |continuation| will eventually be invoked if the
  // request isn't cancelled.
  auto* api =
      extensions::BrowserContextKeyedAPIFactory<extensions::WebRequestAPI>::Get(
          browser_context);
  auto continuation = base::BindOnce(&Flow::OnExtensionResponse, GetWeakPtr());

  extensions::WebViewGuest* web_view_guest = nullptr;
  if (base::FeatureList::IsEnabled(features::kGuestViewMPArch)) {
    if (guest) {
      web_view_guest = extensions::WebViewGuest::FromRenderFrameHost(
          guest->GetGuestMainFrame());
    }
  } else {
    web_view_guest =
        extensions::WebViewGuest::FromWebContents(web_contents_.get());
  }

  if (api->MaybeProxyAuthRequest(browser_context, auth_info_, response_headers_,
                                 request_id_, is_request_for_navigation_,
                                 std::move(continuation), web_view_guest)) {
    return true;
  }
#else
  // Suppress -Wunused-private-field warning.
  (void)is_request_for_navigation_;
#endif
  return false;
}

void HttpAuthCoordinator::Flow::ShowDialog() {
  // If we're being asked to show a dialog, then the callback must still be
  // valid.
  CHECK(callback_);

  // Requests that must not prompt for login never show a dialog, nor create a
  // LoginTabHelper (which would prompt once the navigation commits). Only
  // non-UI sources may provide credentials for them, and none did.
  if (do_not_prompt_for_login_) {
    std::move(callback_).Run(std::nullopt);
    return;
  }

  // If the WebContents is no longer valid, then we cannot show a dialog.
  if (!web_contents_) {
    std::move(callback_).Run(std::nullopt);
    return;
  }

  // If the WebContents was for a prerender use case, then cancel authentication
  // and destroy the prerender.
  prerender::NoStatePrefetchContents* no_state_prefetch_contents =
      prerender::ChromeNoStatePrefetchContentsDelegate::FromWebContents(
          web_contents_.get());
  if (no_state_prefetch_contents) {
    no_state_prefetch_contents->Destroy(prerender::FINAL_STATUS_AUTH_NEEDED);
    std::move(callback_).Run(std::nullopt);
    return;
  }

  if (is_request_for_primary_main_frame_navigation_) {
    // For main frame resources, create a login tab helper. The login tab helper
    // will take care of flows (3b) and (5b), see class comment.
    coordinator_->CreateLoginTabHelper(web_contents_.get());
    if (did_cancel_from_extension_) {
      LoginTabHelper::FromWebContents(web_contents_.get())
          ->RegisterExtensionCancelledNavigation(request_id_);
    }

    // Cancel the current auth request. This will result in synchronous
    // destruction of `this`.
    std::move(callback_).Run(std::nullopt);
    return;
  }

  // If there is no WebContentsModalDialogManager, then a dialog cannot be
  // shown.
#if !BUILDFLAG(IS_ANDROID)
  web_modal::WebContentsModalDialogManager* manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(
          web_contents_.get());
  if (!manager) {
    std::move(callback_).Run(std::nullopt);
    return;
  }
#endif

  // For subresources, create a LoginHandler which will show a login prompt.
  auto wrapped_callback = base::BindOnce(&Flow::OnCredentials, GetWeakPtr());
  // Showing the login prompt synchronously blocks the WebContents, which
  // drops HTML fullscreen. Exiting fullscreen can spin a nested message loop
  // (see the comment in WebContentsImpl::ExitFullscreenMode(),
  // crbug.com/1506535, crbug.com/498752242) in which the auth challenge can
  // be cancelled, synchronously destroying `this`. Check liveness before
  // touching any member.
  base::WeakPtr<Flow> weak_this = GetWeakPtr();
  std::unique_ptr<content::LoginDelegate> login_handler =
      coordinator_->CreateLoginDelegateFromLoginHandler(
          web_contents_.get(), auth_info_, request_id_, url_, response_headers_,
          std::move(wrapped_callback));
  if (!weak_this) {
    // `this` was destroyed while the prompt was being shown. Dropping
    // `login_handler` closes the just-created prompt.
    return;
  }
  login_handler_ = std::move(login_handler);
}

base::WeakPtr<HttpAuthCoordinator::Flow>
HttpAuthCoordinator::Flow::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

void HttpAuthCoordinator::Flow::OnExtensionResponse(
    const std::optional<net::AuthCredentials>& credentials,
    bool should_cancel) {
  if (credentials) {
    std::move(callback_).Run(credentials);
    return;
  }
  if (should_cancel) {
    if (is_request_for_primary_main_frame_navigation_) {
      did_cancel_from_extension_ = true;
    }
    std::move(callback_).Run(std::nullopt);
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&Flow::ShowDialog, GetWeakPtr()));
}

void HttpAuthCoordinator::Flow::OnCredentials(
    const std::optional<net::AuthCredentials>& credentials) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](base::WeakPtr<Flow> flow,
                        const std::optional<net::AuthCredentials>& creds) {
                       if (flow && flow->callback_) {
                         std::move(flow->callback_).Run(creds);
                       }
                     },
                     GetWeakPtr(), credentials));
}

HttpAuthCoordinator::LoginDelegateWrapper::LoginDelegateWrapper(Flow* flow)
    : flow_(flow) {}

HttpAuthCoordinator::LoginDelegateWrapper::~LoginDelegateWrapper() {
  Flow* flow = flow_;
  flow_ = nullptr;
  flow->WrapperDestroyed();
}

void HttpAuthCoordinator::FlowFinished(Flow* flow) {
  flows_.erase(flow);
}
