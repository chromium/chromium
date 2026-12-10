// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_OMNIBOX_POPUP_OMNIBOX_POPUP_UI_H_
#define CHROME_BROWSER_UI_WEBUI_OMNIBOX_POPUP_OMNIBOX_POPUP_UI_H_

#include <memory>
#include <utility>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/ui/webui/omnibox_popup/mojom/omnibox_popup.mojom.h"
#include "chrome/browser/ui/webui/omnibox_popup/mojom/omnibox_popup_aim.mojom.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_window_session.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_config.h"
#include "chrome/common/webui_url_constants.h"
#include "components/omnibox/browser/searchbox.mojom.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/url_constants.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "ui/webui/mojo_web_ui_controller.h"
#include "ui/webui/resources/cr_components/composebox/composebox.mojom.h"
#include "ui/webui/resources/cr_components/help_bubble/help_bubble.mojom.h"
#include "ui/webui/resources/cr_components/search/plural_string_provider.mojom.h"

class Profile;

namespace ui {
class TrackedElement;
}  // namespace ui

namespace user_education {
class HelpBubbleHandler;
}  // namespace user_education

class ComposeboxHandler;
class ContextualSearchboxHandler;
class OmniboxController;
class OmniboxPopupAimHandler;
class OmniboxPopupHandler;
class OmniboxPopupUI;
struct OmniboxPopupWindowContext;

namespace contextual_search {
class ContextualSearchSessionHandle;
class InputStateModel;
}  // namespace contextual_search

class OmniboxPopupUIConfig
    : public DefaultTopChromeWebUIConfig<OmniboxPopupUI> {
 public:
  OmniboxPopupUIConfig()
      : DefaultTopChromeWebUIConfig(content::kChromeUIScheme,
                                    chrome::kChromeUIOmniboxPopupHost) {}

  // content::WebUIConfig:
  bool IsWebUIEnabled(content::BrowserContext* browser_context) override;
  bool ShouldCrashOnJavascriptErrorInDevelopmentBuild() const override;
};

// The Web UI controller for the chrome://omnibox-popup.top-chrome.
class OmniboxPopupUI : public TopChromeWebUIController,
                       public omnibox_popup::mojom::PageHandlerFactory,
                       public omnibox_popup_aim::mojom::PageHandlerFactory,
                       public composebox::mojom::PageHandlerFactory,
                       public searchbox::mojom::PageHandlerFactory,
                       public help_bubble::mojom::HelpBubbleHandlerFactory,
                       public content::WebContentsObserver {
 public:
  explicit OmniboxPopupUI(content::WebUI* web_ui);
  OmniboxPopupUI(const OmniboxPopupUI&) = delete;
  OmniboxPopupUI& operator=(const OmniboxPopupUI&) = delete;
  ~OmniboxPopupUI() override;

  // content::WebUIController:
  void PopulateLocalResourceLoaderConfig(
      blink::mojom::LocalResourceLoaderConfig* config,
      const url::Origin& requesting_origin) override;

  // content::WebContentsObserver:
  void OnColorProviderChanged() override;

  // Returns the loadTimeData values that depend on `profile`, the profile of
  // the window that shows the popup. See AddProfileLoadTimeData().
  static base::DictValue GetProfileLoadTimeData(Profile* profile);

  // Instantiates the implementor of the searchbox::mojom::PageHandlerFactory
  // mojo interface passing the pending receiver that will be internally bound.
  void BindInterface(content::RenderFrameHost* host,
                     mojo::PendingReceiver<searchbox::mojom::PageHandlerFactory>
                         pending_page_handler);
  ContextualSearchboxHandler* omnibox_handler() {
    return window_session_->omnibox_handler();
  }

  // omnibox_popup::mojom::PageHandlerFactory:
  void BindInterface(
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandlerFactory> receiver);
  void CreatePageHandler(
      mojo::PendingRemote<omnibox_popup::mojom::Page> page,
      mojo::PendingReceiver<omnibox_popup::mojom::PageHandler> receiver)
      override;
  void ConnectWindowSessionClient(
      mojo::PendingRemote<omnibox_popup::mojom::WindowSessionClient> client)
      override;

  OmniboxPopupHandler* popup_handler() {
    return window_session_->popup_handler();
  }
  const OmniboxPopupHandler* popup_handler() const {
    return std::as_const(*window_session_).popup_handler();
  }

  // omnibox_popup_aim::mojom::PageHandlerFactory:
  void BindInterface(
      mojo::PendingReceiver<omnibox_popup_aim::mojom::PageHandlerFactory>
          receiver);
  void CreatePageHandler(
      mojo::PendingRemote<omnibox_popup_aim::mojom::Page> page,
      mojo::PendingReceiver<omnibox_popup_aim::mojom::PageHandler> receiver)
      override;
  void ConnectWindowSessionClient(
      mojo::PendingRemote<omnibox_popup_aim::mojom::WindowSessionClient> client)
      override;
  OmniboxPopupAimHandler* popup_aim_handler() {
    return window_session_->popup_aim_handler();
  }

  // Binds the plural_string::mojom::PluralStringProvider used by the shared
  // searchbox and composebox components.
  void BindInterface(
      mojo::PendingReceiver<plural_string::mojom::PluralStringProvider>
          receiver);

  // composebox::mojom::PageHandlerFactory:
  void BindInterface(
      mojo::PendingReceiver<composebox::mojom::PageHandlerFactory> receiver);
  void CreatePageHandler(
      mojo::PendingReceiver<composebox::mojom::PageHandler>
          pending_page_handler,
      mojo::PendingRemote<searchbox::mojom::Page> pending_searchbox_page,
      mojo::PendingReceiver<searchbox::mojom::PageHandler>
          pending_searchbox_handler) override;
  ComposeboxHandler* composebox_handler() {
    return window_session_->composebox_handler();
  }

  // Enters AI Mode in the compose box, e.g. for the Omnibox AI Mode button.
  void EnterAimMode();

  // Returns the model behind the compose box. Before `composebox_handler()`
  // exists, this creates the popup's contextual session and an
  // `InputStateModel` on the active tab (the model that handler will use).
  contextual_search::InputStateModel* GetComposeboxInputStateModel();

  // Returns the active `ContextualSearchboxHandler`: `composebox_handler()` if
  // it exists, or else `omnibox_handler()`.
  ContextualSearchboxHandler* GetContextualSearchboxHandler();

  // searchbox::mojom::PageHandlerFactory:
  void CreatePageHandler(
      mojo::PendingRemote<searchbox::mojom::Page> page,
      mojo::PendingReceiver<searchbox::mojom::PageHandler> handler) override;

  // help_bubble::mojom::HelpBubbleHandlerFactory:
  void BindInterface(
      mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandlerFactory>
          receiver);
  void CreateHelpBubbleHandler(
      mojo::PendingRemote<help_bubble::mojom::HelpBubbleClient> client,
      mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandler> handler)
      override;

  static constexpr std::string_view GetWebUIName() { return "OmniboxPopup"; }

  // Lazily creates the contextual search session that `omnibox_handler()` and
  // `composebox_handler()` share.
  contextual_search::ContextualSearchSessionHandle*
  GetOrCreateContextualSessionHandle();

  void ClearContextualSessionHandle();

  bool HasContextualSessionHandleForTesting() const {
    return window_session_->has_contextual_session_handle_for_testing();
  }
  bool HasWindowSessionClientForTesting() const {
    return HasWindowSessionClient();
  }

  // Attaches the popup in `web_contents` to the window described by
  // `context`, on first load and when the popup moves to another browser
  // window of the same profile. Works before the page has committed, when
  // `web_contents` has no `OmniboxPopupUI` yet: the handlers the page creates
  // later read `context` from `OmniboxPopupWebContentsHelper`. If the page
  // has handlers, they are rebound to the window and send its results and
  // selection to the page if it has any. A page that connected a
  // `WindowSessionClient` gets new handlers for the window instead.
  static void AttachToWindow(content::WebContents* web_contents,
                             const OmniboxPopupWindowContext& context);
  // Detaches the popup in `web_contents` from its current window. Must run
  // while the old window still embeds the popup: the handlers stop observing
  // that window's omnibox and tabs, the AI Mode popup's own autocomplete stops,
  // and the contextual session, which holds context from the old window, is
  // dropped. If the page connected a `WindowSessionClient`, the handlers are
  // destroyed instead. Afterwards the WebUI keeps no pointer into the old
  // window, so it may close before `AttachToWindow()` runs. Without a
  // `WindowSessionClient`, not supported for the full WebUI omnibox popup with
  // `WebuiOmniboxFullHandler`.
  static void DetachFromWindow(content::WebContents* web_contents);

  // Returns whether the handlers hold no work for the current window that a
  // move would lose: AI Mode context kept for this window's next show, or a
  // Drive picker waiting for the user.
  bool CanMoveToAnotherWindow() const;

  // When the popup was last hidden, in any window, or null if it was never
  // shown. Moves with the page.
  base::TimeTicks last_hidden_time() const { return last_hidden_time_; }
  void set_last_hidden_time(base::TimeTicks time) { last_hidden_time_ = time; }

 private:
  // Called when the Lens icon anchor is shown in any WebUI; triggers the AskG
  // Lens icon IPH if `element` belongs to this popup.
  void OnLensIconShown(ui::TrackedElement* element);

  // Rebinds the page's handlers to the window described by `context`, or
  // creates new ones for it if the page has a `WindowSessionClient`. Called
  // by `AttachToWindow()`.
  void OnAttachedToWindow(const OmniboxPopupWindowContext& context);
  // Makes the page's handlers drop the state of the window they are bound to,
  // or destroys them if the page has a `WindowSessionClient`. Called by
  // `DetachFromWindow()`.
  void OnDetachedFromWindow();
  // For a popup hosted in a tab, rebinds the page's handlers when the tab
  // leaves its window (`omnibox_controller` is null) or lands in another one.
  // A page with a `WindowSessionClient` gets new handlers instead.
  void OnTabWindowChanged(OmniboxController* omnibox_controller);

  // Whether the page gets its handlers through a `WindowSessionClient`.
  bool HasWindowSessionClient() const;
  // Returns whether the page may create a handler itself. Reports a bad
  // message if not: a page with a `WindowSessionClient` gets its handlers
  // from the browser.
  bool CanCreatePageHandler();
  // Returns whether the page may connect a `WindowSessionClient` for an AIM
  // popup page if `for_aim_page`, or else for a classic or full popup page.
  // Reports a bad message if not: the popup must be shared across windows,
  // and the page must be of that kind and have no client or handlers yet.
  bool CanConnectWindowSessionClient(bool for_aim_page);
  // If a window embeds the popup, creates the page's handlers for it and gives
  // them to the page's `WindowSessionClient`. For a classic or full popup,
  // tells the window's popup view that the handler exists if
  // `notify_popup_handler_ready`.
  void CreateHandlersForWindowSessionClient(bool notify_popup_handler_ready);
  // Destroys the page's handlers, which closes their pipes to the page, and
  // the contextual session.
  void ResetWindowSession();
  // Drops the client that the page disconnected, and the page's handlers.
  void OnWindowSessionClientDisconnected();

  // The profile of the window showing the popup.
  raw_ptr<Profile> profile_;

  // The page's handlers and the contextual session they share. Replaced when
  // the popup leaves a window and the page has a `WindowSessionClient`.
  std::unique_ptr<OmniboxPopupWindowSession> window_session_;

  // At most one is bound: by a classic or full popup page, or by an AIM popup
  // page. Reset when the page disconnects it.
  mojo::Remote<omnibox_popup::mojom::WindowSessionClient> popup_session_client_;
  mojo::Remote<omnibox_popup_aim::mojom::WindowSessionClient>
      aim_session_client_;

  mojo::Receiver<omnibox_popup::mojom::PageHandlerFactory>
      popup_page_factory_receiver_{this};

  mojo::Receiver<omnibox_popup_aim::mojom::PageHandlerFactory>
      aim_page_factory_receiver_{this};

  mojo::Receiver<composebox::mojom::PageHandlerFactory>
      composebox_page_factory_receiver_{this};

  mojo::Receiver<searchbox::mojom::PageHandlerFactory>
      searchbox_page_factory_receiver_{this};

  std::unique_ptr<user_education::HelpBubbleHandler> help_bubble_handler_;
  mojo::Receiver<help_bubble::mojom::HelpBubbleHandlerFactory>
      help_bubble_handler_factory_receiver_{this};
  base::CallbackListSubscription lens_icon_shown_subscription_;
  base::CallbackListSubscription tab_window_changed_subscription_;

  base::TimeTicks last_hidden_time_;

  WEB_UI_CONTROLLER_TYPE_DECL();
};

#endif  // CHROME_BROWSER_UI_WEBUI_OMNIBOX_POPUP_OMNIBOX_POPUP_UI_H_
