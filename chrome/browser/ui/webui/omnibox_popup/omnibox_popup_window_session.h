// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_OMNIBOX_POPUP_OMNIBOX_POPUP_WINDOW_SESSION_H_
#define CHROME_BROWSER_UI_WEBUI_OMNIBOX_POPUP_OMNIBOX_POPUP_WINDOW_SESSION_H_

#include <memory>

#include "base/memory/raw_ref.h"
#include "chrome/browser/ui/webui/omnibox_popup/mojom/omnibox_popup.mojom-forward.h"
#include "chrome/browser/ui/webui/omnibox_popup/mojom/omnibox_popup_aim.mojom-forward.h"
#include "components/omnibox/browser/searchbox.mojom-forward.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "ui/webui/resources/cr_components/composebox/composebox.mojom-forward.h"

class ComposeboxHandler;
class ContextualSearchboxHandler;
class OmniboxPopupAimHandler;
class OmniboxPopupHandler;
class Profile;
class TopChromeWebUIController;
struct OmniboxPopupWindowContext;

namespace content {
class WebContents;
}  // namespace content

namespace contextual_search {
class ContextualSearchSessionHandle;
class InputStateModel;
}  // namespace contextual_search

// Owns what an omnibox popup WebUI holds for the browser window that embeds
// it: the page handlers, which are bound to that window's omnibox, and the
// contextual search session, which holds context from that window.
class OmniboxPopupWindowSession {
 public:
  // `owner` provides the embedder for the handlers. `owner`, `profile` and
  // `web_contents` must outlive this.
  OmniboxPopupWindowSession(TopChromeWebUIController& owner,
                            Profile& profile,
                            content::WebContents& web_contents);
  OmniboxPopupWindowSession(const OmniboxPopupWindowSession&) = delete;
  OmniboxPopupWindowSession& operator=(const OmniboxPopupWindowSession&) =
      delete;
  ~OmniboxPopupWindowSession();

  // Create the page's handlers from the browser ends of their pipes. The
  // handlers bind to the window that `OmniboxPopupWebContentsHelper` records.
  void CreateOmniboxHandler(
      mojo::PendingRemote<searchbox::mojom::Page> page,
      mojo::PendingReceiver<searchbox::mojom::PageHandler> handler);
  void CreatePopupHandler(
      mojo::PendingRemote<omnibox_popup::mojom::Page> page,
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler> handler);
  void CreatePopupAimHandler(
      mojo::PendingRemote<omnibox_popup_aim::mojom::Page> page,
      mojo::PendingReceiver<omnibox_popup_aim::mojom::PageHandler> handler);
  void CreateComposeboxHandler(
      mojo::PendingReceiver<composebox::mojom::PageHandler> handler,
      mojo::PendingRemote<searchbox::mojom::Page> searchbox_page,
      mojo::PendingReceiver<searchbox::mojom::PageHandler> searchbox_handler);

  // Creates the handlers of a classic or full popup page, or of an AIM popup
  // page, with both ends of their pipes, and gives the page's ends to `client`.
  // Tells the window's popup view that `popup_handler()` exists if
  // `notify_popup_handler_ready` (not for a caller that is still attaching the
  // popup to the window, since the view may move focus or show the popup).
  void CreateHandlersFor(omnibox_popup::mojom::WindowSessionClient& client,
                         bool notify_popup_handler_ready);
  void CreateHandlersFor(omnibox_popup_aim::mojom::WindowSessionClient& client);

  // Rebinds the handlers to the window described by `context`. They send its
  // results and selection to the page if it has any.
  void AttachToWindow(const OmniboxPopupWindowContext& context);
  // Makes the handlers drop the state of the window they are bound to, and
  // drops the contextual session.
  void DetachFromWindow();
  // Destroys the omnibox handler. For `WebuiOmniboxFullHandler`, which is
  // bound to one window and can't be rebound.
  void ResetOmniboxHandler();

  // Returns whether the handlers hold no work for the current window that a
  // move would lose: AI Mode context kept for this window's next show, or a
  // Drive picker waiting for the user.
  bool CanMoveToAnotherWindow() const;

  // Returns the model behind the compose box. Before `composebox_handler_`
  // binds, this creates the contextual session and an `InputStateModel` on
  // the active tab (the model that handler will use).
  contextual_search::InputStateModel* GetComposeboxInputStateModel();

  // Returns the active `ContextualSearchboxHandler`: `composebox_handler_` if
  // it exists, or else `omnibox_handler_`.
  ContextualSearchboxHandler* GetContextualSearchboxHandler();

  // Lazily creates the contextual search session that `omnibox_handler_` and
  // `composebox_handler_` share.
  contextual_search::ContextualSearchSessionHandle*
  GetOrCreateContextualSessionHandle();
  void ClearContextualSessionHandle();
  bool has_contextual_session_handle_for_testing() const {
    return !!contextual_session_handle_;
  }

  ContextualSearchboxHandler* omnibox_handler() {
    return omnibox_handler_.get();
  }
  OmniboxPopupHandler* popup_handler() { return popup_handler_.get(); }
  const OmniboxPopupHandler* popup_handler() const {
    return popup_handler_.get();
  }
  OmniboxPopupAimHandler* popup_aim_handler() {
    return popup_aim_handler_.get();
  }
  ComposeboxHandler* composebox_handler() { return composebox_handler_.get(); }
  bool has_handlers() const {
    return omnibox_handler_ || popup_handler_ || popup_aim_handler_ ||
           composebox_handler_;
  }

 private:
  // Creates `popup_handler_` and sets its embedder without notifying the popup
  // view.
  void BindPopupHandler(
      mojo::PendingRemote<omnibox_popup::mojom::Page> page,
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler> handler);
  // Tells the window's popup view that `popup_handler_` exists.
  void NotifyPopupHandlerReady();

  // Creates `composebox_handler_` without notifying readiness listeners.
  void BindComposeboxHandler(
      mojo::PendingReceiver<composebox::mojom::PageHandler> handler,
      mojo::PendingRemote<searchbox::mojom::Page> searchbox_page,
      mojo::PendingReceiver<searchbox::mojom::PageHandler> searchbox_handler);
  // Tells `OmniboxPopupWebContentsHelper` listeners that `composebox_handler_`
  // is bound.
  void NotifyComposeboxHandlerReady();

  const raw_ref<TopChromeWebUIController> owner_;
  // The profile of the window showing the popup.
  const raw_ref<Profile> profile_;
  const raw_ref<content::WebContents> web_contents_;

  // Must outlive `omnibox_handler_` and `composebox_handler_`.
  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      contextual_session_handle_;
  std::unique_ptr<ContextualSearchboxHandler> omnibox_handler_;
  std::unique_ptr<OmniboxPopupHandler> popup_handler_;
  std::unique_ptr<OmniboxPopupAimHandler> popup_aim_handler_;
  std::unique_ptr<ComposeboxHandler> composebox_handler_;
};

#endif  // CHROME_BROWSER_UI_WEBUI_OMNIBOX_POPUP_OMNIBOX_POPUP_WINDOW_SESSION_H_
