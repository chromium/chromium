// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_window_session.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/omnibox/chrome_omnibox_client.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_view.h"
#include "chrome/browser/ui/webui/cr_components/composebox/composebox_handler.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_handler.h"
#include "chrome/browser/ui/webui/metrics_reporter/metrics_reporter_service.h"
#include "chrome/browser/ui/webui/omnibox_popup/mojom/omnibox_popup.mojom.h"
#include "chrome/browser/ui/webui/omnibox_popup/mojom/omnibox_popup_aim.mojom.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_aim_handler.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_handler.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_web_contents_helper.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_window_context.h"
#include "chrome/browser/ui/webui/searchbox/omnibox_composebox_handler.h"
#include "chrome/browser/ui/webui/searchbox/webui_omnibox_full_handler.h"
#include "chrome/browser/ui/webui/searchbox/webui_omnibox_handler.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller.h"
#include "components/contextual_search/contextual_search_metrics_recorder.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_search/input_state_model.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/omnibox/common/composebox_features.h"

OmniboxPopupWindowSession::OmniboxPopupWindowSession(
    TopChromeWebUIController& owner,
    Profile& profile,
    content::WebContents& web_contents)
    : owner_(owner), profile_(profile), web_contents_(web_contents) {}

OmniboxPopupWindowSession::~OmniboxPopupWindowSession() = default;

void OmniboxPopupWindowSession::CreateOmniboxHandler(
    mojo::PendingRemote<searchbox::mojom::Page> page,
    mojo::PendingReceiver<searchbox::mojom::PageHandler> handler) {
  auto* omnibox_controller =
      OmniboxPopupWebContentsHelper::GetOrCreateForWebContents(&*web_contents_)
          ->get_omnibox_controller();
  CHECK(omnibox_controller);

  MetricsReporterService* metrics_reporter_service =
      MetricsReporterService::GetFromWebContents(&*web_contents_);
  if (omnibox::ShouldUseWebUIOmniboxFullHandler()) {
    ChromeOmniboxClient* client =
        static_cast<ChromeOmniboxClient*>(omnibox_controller->client());
    CHECK(client);
    omnibox_handler_ = std::make_unique<WebuiOmniboxFullHandler>(
        std::move(handler), std::move(page), &*profile_, &*web_contents_,
        std::make_unique<ChromeOmniboxClient>(
            client->GetLocationBar(), client->browser(), client->profile()),
        base::BindRepeating(
            &OmniboxPopupWindowSession::GetOrCreateContextualSessionHandle,
            base::Unretained(this)));
  } else {
    omnibox_handler_ = std::make_unique<WebuiOmniboxHandler>(
        std::move(handler), std::move(page),
        metrics_reporter_service->metrics_reporter(), omnibox_controller,
        &*profile_, &*web_contents_,
        base::BindRepeating(
            &OmniboxPopupWindowSession::GetOrCreateContextualSessionHandle,
            base::Unretained(this)));
  }
}

void OmniboxPopupWindowSession::CreatePopupHandler(
    mojo::PendingRemote<omnibox_popup::mojom::Page> page,
    mojo::PendingReceiver<omnibox_popup::mojom::PageHandler> handler) {
  BindPopupHandler(std::move(page), std::move(handler));
  NotifyPopupHandlerReady();
}

void OmniboxPopupWindowSession::CreatePopupAimHandler(
    mojo::PendingRemote<omnibox_popup_aim::mojom::Page> page,
    mojo::PendingReceiver<omnibox_popup_aim::mojom::PageHandler> handler) {
  popup_aim_handler_ = std::make_unique<OmniboxPopupAimHandler>(
      std::move(handler), std::move(page), &*web_contents_);
  popup_aim_handler_->set_embedder(owner_->embedder());
}

void OmniboxPopupWindowSession::CreateComposeboxHandler(
    mojo::PendingReceiver<composebox::mojom::PageHandler> handler,
    mojo::PendingRemote<searchbox::mojom::Page> searchbox_page,
    mojo::PendingReceiver<searchbox::mojom::PageHandler> searchbox_handler) {
  BindComposeboxHandler(std::move(handler), std::move(searchbox_page),
                        std::move(searchbox_handler));
  NotifyComposeboxHandlerReady();
}

void OmniboxPopupWindowSession::CreateHandlersFor(
    omnibox_popup::mojom::WindowSessionClient& client,
    bool notify_popup_handler_ready) {
  mojo::PendingRemote<searchbox::mojom::PageHandler> searchbox_handler;
  mojo::PendingReceiver<searchbox::mojom::Page> searchbox_page;
  CreateOmniboxHandler(searchbox_page.InitWithNewPipeAndPassRemote(),
                       searchbox_handler.InitWithNewPipeAndPassReceiver());
  if (!omnibox::ShouldUseWebUIOmniboxFullHandler()) {
    // The window has results if its popup is opening, e.g. when it takes the
    // popup from another window to show it.
    static_cast<WebuiOmniboxHandler*>(omnibox_handler_.get())
        ->SendAutocompleteStateToNewPage();
  }
  mojo::PendingRemote<omnibox_popup::mojom::PageHandler> popup_handler;
  mojo::PendingReceiver<omnibox_popup::mojom::Page> popup_page;
  BindPopupHandler(popup_page.InitWithNewPipeAndPassRemote(),
                   popup_handler.InitWithNewPipeAndPassReceiver());
  client.BindWindowSession(std::move(searchbox_handler),
                           std::move(searchbox_page), std::move(popup_handler),
                           std::move(popup_page));
  if (notify_popup_handler_ready) {
    // After the page's ends of the pipes are on their way to it.
    NotifyPopupHandlerReady();
  }
}

void OmniboxPopupWindowSession::CreateHandlersFor(
    omnibox_popup_aim::mojom::WindowSessionClient& client) {
  // Before the AIM handler: it sends the page a show if the popup is open,
  // which reads the composebox handler's input state.
  mojo::PendingRemote<composebox::mojom::PageHandler> composebox_handler;
  mojo::PendingRemote<searchbox::mojom::PageHandler> searchbox_handler;
  mojo::PendingReceiver<searchbox::mojom::Page> searchbox_page;
  BindComposeboxHandler(composebox_handler.InitWithNewPipeAndPassReceiver(),
                        searchbox_page.InitWithNewPipeAndPassRemote(),
                        searchbox_handler.InitWithNewPipeAndPassReceiver());
  mojo::PendingRemote<omnibox_popup_aim::mojom::PageHandler> aim_handler;
  mojo::PendingReceiver<omnibox_popup_aim::mojom::Page> aim_page;
  CreatePopupAimHandler(aim_page.InitWithNewPipeAndPassRemote(),
                        aim_handler.InitWithNewPipeAndPassReceiver());
  client.BindWindowSession(std::move(aim_handler), std::move(aim_page),
                           std::move(composebox_handler),
                           std::move(searchbox_handler),
                           std::move(searchbox_page));
  // After the page's ends of the pipes are on their way to it.
  NotifyComposeboxHandlerReady();
}

void OmniboxPopupWindowSession::AttachToWindow(
    const OmniboxPopupWindowContext& context) {
  OmniboxController* omnibox_controller = context.omnibox_controller;
  if (omnibox_handler_) {
    // The full WebUI popup's handler is bound to one window.
    CHECK(!omnibox::ShouldUseWebUIOmniboxFullHandler());
    static_cast<WebuiOmniboxHandler*>(omnibox_handler_.get())
        ->AttachToOmniboxController(omnibox_controller);
  }
  if (popup_handler_) {
    popup_handler_->AttachToOmniboxController(omnibox_controller);
  }
  if (composebox_handler_) {
    static_cast<OmniboxComposeboxHandler*>(composebox_handler_.get())
        ->AttachToOmniboxController(omnibox_controller);
    composebox_handler_->set_delegate(context.searchbox_delegate);
  }
}

void OmniboxPopupWindowSession::DetachFromWindow() {
  if (omnibox_handler_) {
    // The full WebUI popup's handler is bound to one window.
    CHECK(!omnibox::ShouldUseWebUIOmniboxFullHandler());
    static_cast<WebuiOmniboxHandler*>(omnibox_handler_.get())
        ->DetachFromOmniboxController();
  }
  if (popup_handler_) {
    popup_handler_->DetachFromOmniboxController();
  }
  if (composebox_handler_) {
    static_cast<OmniboxComposeboxHandler*>(composebox_handler_.get())
        ->DetachFromOmniboxController();
    composebox_handler_->set_delegate(nullptr);
  }
  if (popup_aim_handler_) {
    popup_aim_handler_->clear_cached_draft_text();
  }
  // Attachments and tab context in the session come from the old window.
  ClearContextualSessionHandle();
}

void OmniboxPopupWindowSession::ResetOmniboxHandler() {
  omnibox_handler_.reset();
}

bool OmniboxPopupWindowSession::CanMoveToAnotherWindow() const {
  if (popup_aim_handler_ && popup_aim_handler_->preserve_context_on_close()) {
    return false;
  }
  if (omnibox_handler_ && omnibox_handler_->IsDriveUploadPending()) {
    return false;
  }
  return !composebox_handler_ || !composebox_handler_->IsDriveUploadPending();
}

contextual_search::InputStateModel*
OmniboxPopupWindowSession::GetComposeboxInputStateModel() {
  if (composebox_handler_) {
    return composebox_handler_->input_state_model();
  }
  auto* session_handle = GetOrCreateContextualSessionHandle();
  if (!session_handle) {
    return nullptr;
  }
  auto* input_state_model =
      ContextualSearchboxHandler::GetOrCreateInputStateModelForSession(
          &*web_contents_, *session_handle)
          .get();
  if (input_state_model &&
      omnibox::IsDynamicAimFulfillmentEnabledForOmnibox()) {
    input_state_model->EnableDynamicAimFulfillment();
  }
  return input_state_model;
}

ContextualSearchboxHandler*
OmniboxPopupWindowSession::GetContextualSearchboxHandler() {
  if (composebox_handler_) {
    return composebox_handler_.get();
  }
  return omnibox_handler_.get();
}

contextual_search::ContextualSearchSessionHandle*
OmniboxPopupWindowSession::GetOrCreateContextualSessionHandle() {
  if (!contextual_session_handle_) {
    auto* contextual_search_service =
        ContextualSearchServiceFactory::GetForProfile(&*profile_);
    if (contextual_search_service) {
      contextual_session_handle_ = contextual_search_service->CreateSession(
          omnibox::CreateQueryControllerConfigParams(),
          contextual_search::ContextualSearchSource::kOmnibox,
          lens::LensOverlayInvocationSource::kOmniboxContextualQuery);
      contextual_session_handle_->CheckSearchContentSharingSettings(
          profile_->GetPrefs());
    }
  }
  return contextual_session_handle_.get();
}

void OmniboxPopupWindowSession::ClearContextualSessionHandle() {
  contextual_session_handle_.reset();
}

void OmniboxPopupWindowSession::BindPopupHandler(
    mojo::PendingRemote<omnibox_popup::mojom::Page> page,
    mojo::PendingReceiver<omnibox_popup::mojom::PageHandler> handler) {
  auto* omnibox_controller =
      OmniboxPopupWebContentsHelper::GetOrCreateForWebContents(&*web_contents_)
          ->get_omnibox_controller();
  CHECK(omnibox_controller);

  popup_handler_ = std::make_unique<OmniboxPopupHandler>(
      std::move(handler), std::move(page), &*web_contents_, omnibox_controller);
  popup_handler_->set_embedder(owner_->embedder());
}

void OmniboxPopupWindowSession::NotifyPopupHandlerReady() {
  CHECK(popup_handler_);
  auto* omnibox_controller =
      OmniboxPopupWebContentsHelper::GetOrCreateForWebContents(&*web_contents_)
          ->get_omnibox_controller();
  CHECK(omnibox_controller);
  if (omnibox_controller->edit_model()) {
    if (auto* popup_view = omnibox_controller->edit_model()->popup_view()) {
      // Notify the popup view after `popup_handler_` is assigned so
      // `GetPopupHandler()` is valid during synchronous `OnPopupHandlerReady()`
      // callbacks.
      popup_view->OnPopupHandlerReady();
    }
  }
}

void OmniboxPopupWindowSession::BindComposeboxHandler(
    mojo::PendingReceiver<composebox::mojom::PageHandler> handler,
    mojo::PendingRemote<searchbox::mojom::Page> searchbox_page,
    mojo::PendingReceiver<searchbox::mojom::PageHandler> searchbox_handler) {
  composebox_handler_ = std::make_unique<OmniboxComposeboxHandler>(
      std::move(handler), std::move(searchbox_handler),
      std::move(searchbox_page), &*profile_, &*web_contents_,
      base::BindRepeating(
          &OmniboxPopupWindowSession::GetOrCreateContextualSessionHandle,
          base::Unretained(this)),
      base::BindRepeating(
          &OmniboxPopupWindowSession::ClearContextualSessionHandle,
          base::Unretained(this)));
  if (omnibox::IsDynamicAimFulfillmentEnabledForOmnibox()) {
    composebox_handler_->EnableDynamicAimFulfillment();
  }

  // The composebox page handler receives the embedded permission prompt
  // calls, so it is the one that tells the window's delegate about them.
  composebox_handler_->set_delegate(
      OmniboxPopupWebContentsHelper::GetOrCreateForWebContents(&*web_contents_)
          ->searchbox_delegate());
}

void OmniboxPopupWindowSession::NotifyComposeboxHandlerReady() {
  CHECK(composebox_handler_);
  OmniboxPopupWebContentsHelper::GetOrCreateForWebContents(&*web_contents_)
      ->NotifyComposeboxHandlerReady();
}
