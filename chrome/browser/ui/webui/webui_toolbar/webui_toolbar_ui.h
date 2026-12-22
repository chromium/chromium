// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_WEBUI_TOOLBAR_WEBUI_TOOLBAR_UI_H_
#define CHROME_BROWSER_UI_WEBUI_WEBUI_TOOLBAR_WEBUI_TOOLBAR_UI_H_

#include <memory>
#include <optional>
#include <string_view>

#include "base/containers/span.h"
#include "base/gtest_prod_util.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_config.h"
#include "chrome/browser/ui/webui/webui_toolbar/browser_controls_service.h"
#include "chrome/browser/ui/webui/webui_toolbar/toolbar_ui_service.h"
#include "components/browser_apis/browser_controls/browser_controls_api.mojom-forward.h"
#include "components/browser_apis/browser_controls/browser_controls_api_data_model.mojom.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api.mojom.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "content/public/browser/webui_config.h"
#include "content/public/common/url_constants.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/webui/mojo_web_ui_controller.h"
#include "ui/webui/resources/cr_components/help_bubble/help_bubble.mojom.h"
#include "ui/webui/resources/js/tracked_element/tracked_element.mojom.h"

class CommandUpdater;

namespace user_education {
class HelpBubbleHandler;
}  // namespace user_education

class OmniboxController;
class Profile;
class WebUIToolbarUnboundSeedUserData;

// The webui controller for the webui toolbar. This class has a two part
// initialization. The controller is not ready to use until after
// Init() is called.
namespace content {
class NavigationHandle;
class WebUIDataSource;
}  // namespace content

class WebUIToolbarUI : public TopChromeWebUIController,
                       public content::WebContentsObserver,
                       public help_bubble::mojom::HelpBubbleHandlerFactory {
 public:
  // Provides dependencies to this controller during init.
  class DependencyProvider {
   public:
    virtual ~DependencyProvider() = default;
    virtual base::WeakPtr<DependencyProvider> GetWeakPtr() = 0;
    // Cannot be null.
    virtual browser_controls_api::BrowserControlsService::
        BrowserControlsServiceDelegate*
        GetBrowserControlsDelegate() = 0;
    // Cannot be null.
    virtual toolbar_ui_api::ToolbarUIService::ToolbarUIServiceDelegate*
    GetToolbarUIServiceDelegate() = 0;
    // Cannot be null.
    virtual std::unique_ptr<toolbar_ui_api::ToolbarStateFetcher>
    GetToolbarStateFetcher() = 0;
    // Cannot be null.
    virtual std::unique_ptr<toolbar_ui_api::IconTableFetcher>
    GetIconTableFetcher() = 0;
    // Cannot be null.
    virtual CommandUpdater* GetCommandUpdater() = 0;
    // Cannot be null (except in tests).
    virtual OmniboxController* GetOmniboxController() = 0;
  };

  explicit WebUIToolbarUI(content::WebUI* web_ui);
  WebUIToolbarUI(const WebUIToolbarUI&) = delete;
  WebUIToolbarUI& operator=(const WebUIToolbarUI&) = delete;
  ~WebUIToolbarUI() override;

  // Returns the cached absolute navigation start ticks of the active document.
  // Used on-demand by the telemetry pipeline via the delegate.
  base::TimeTicks navigation_start_ticks() const {
    return navigation_start_ticks_;
  }

  static constexpr std::string_view GetWebUIName() { return "WebUIToolbar"; }

  struct ProfileButtonEligibility {
    bool is_profile_eligible_for_glic = false;
    bool can_show_avatar_for_profile = false;
    bool operator==(const ProfileButtonEligibility&) const = default;
  };

  // Computes the per-frame Glic and avatar button eligibility for `profile`.
  // It can change while the browser runs, and a prewarmed toolbar reads it
  // when it navigates, which can be long before a window adopts it.
  static ProfileButtonEligibility GetProfileButtonEligibility(Profile* profile);

  // Delivers any fields that differ from the unbound spare's seeded values
  // (including `colorsCss` only when `colors_changed` is true) to the
  // `WebUIToolbarUI` controller of `web_contents`, if any, and removes
  // `WebUIToolbarUnboundSeedUserData` from `web_contents`. A page that got the
  // unbound initial state always gets a bind message, even an empty one, since
  // it keeps its content unpainted until then.
  static void OnUserProfileBound(content::WebContents& web_contents,
                                 Profile& profile,
                                 bool colors_changed);

  void BindInterface(
      mojo::PendingReceiver<browser_controls_api::mojom::BrowserControlsService>
          receiver);

  virtual void BindInterface(
      mojo::PendingReceiver<toolbar_ui_api::mojom::ToolbarUIService> receiver);

  // Implements support for help bubbles (IPH, tutorials, etc.) in settings
  // pages.
  void BindInterface(
      mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandlerFactory>
          receiver);

  virtual void OnToolbarStateChanged(
      const toolbar_ui_api::mojom::ToolbarState& state);
  void OnFocusRequested(toolbar_ui_api::mojom::FocusRequestTarget target);
  void ShowSplitTabsActionMenu();

  // Blocks until every ToolbarUIObserver message sent so far has been
  // dispatched by the WebUI. No-op before the service is bound.
  void FlushToolbarUIObserversForTesting();

  // The |depdency_provider| is expected to outlive this class.
  void Init(DependencyProvider* dependency_provider);

  // Drops references to `dependency_provider` and detaches this WebUI's
  // `ToolbarUIService` and `BrowserControlsService` (and their unbound channel
  // ends) so they cannot call back into the view during teardown. This is
  // one-way: subsequent `Init()` and `BindInterface()` calls for those services
  // are ignored, and `is_initialized()` intentionally remains true if `Init()`
  // already ran.
  void DependenciesDestroying();

  // TopChromeWebUIController:
  // The controller uses `requesting_origin` to:
  // 1. Decide which resources to expose, e.g. only expose "chrome://theme"
  //    resources to trusted "chrome://" origins.
  // 2. Generate correct CORS headers. Since resources added here often belong
  //    to a different origin than the page loading them, they need a CORS
  //    header that explicitly allow `current_origin`.
  void PopulateLocalResourceLoaderConfig(
      blink::mojom::LocalResourceLoaderConfig* config,
      const url::Origin& requesting_origin) override;

  void WebUIRenderFrameCreated(
      content::RenderFrameHost* render_frame_host) override;

  // content::WebContentsObserver:
  void RenderFrameDeleted(content::RenderFrameHost* render_frame_host) override;
  void RenderFrameHostStateChanged(
      content::RenderFrameHost* render_frame_host,
      content::RenderFrameHost::LifecycleState old_state,
      content::RenderFrameHost::LifecycleState new_state) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;

  // help_bubble::mojom::HelpBubbleHandlerFactory:
  void CreateHelpBubbleHandler(
      mojo::PendingRemote<help_bubble::mojom::HelpBubbleClient> client,
      mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandler> handler)
      override;

  void FinishCreateHelpBubbleHandler(
      mojo::PendingRemote<help_bubble::mojom::HelpBubbleClient> client,
      mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandler> handler,
      base::WeakPtr<ui::TrackedElementHandler> tracked_element_handler);

  content::WebUIController::DisplayDisposition GetDisplayDisposition()
      const override;

  // Returns the list of known element identifiers. These elements are HTML
  // elements tracked by ui/webui/tracked_element. Used for anchoring secondary
  // UIs.
  static base::span<const ui::ElementIdentifier> GetKnownElementIdentifiers();

  OmniboxController* omnibox_controller_for_testing() const {
    return omnibox_controller_;
  }

  base::DictValue BuildInitialStateForTesting();
  // Does what OnUserProfileBound() does for this controller.
  void OnUserProfileBoundForTesting(Profile& profile, bool colors_changed);

  bool is_initialized() const { return is_initialized_; }

 private:
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarUITest,
                           BindInterfaceBrowserControlsService);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarUITest, BindInterfaceToolbarUIService);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarUITest, CreateBrowserControlsService);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarUITest, CreateToolbarUIService);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarUITest,
                           CreateBrowserControlsService_NullCommandUpdater);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarUITest,
                           CreateToolbarUIService_NullCommandUpdater);

  void InitBrowserControlsService(DependencyProvider& dependency_provider);
  void InitToolbarUIService(DependencyProvider& dependency_provider);
  void DetachServices();
  base::DictValue BuildInitialState();
  // Applies the bound `profile` diff to this controller.
  void ApplyBoundUserProfile(Profile& profile, bool colors_changed);
  base::DictValue BuildBoundProfileState(
      Profile& profile,
      const WebUIToolbarUnboundSeedUserData& seed_data,
      bool colors_changed);
  void OverwriteInitialStateWebUIProperty();
  void SendBoundProfileState(const base::DictValue& bound_state);

  class BoundProfileStateHandler;

  // Returns the profile of the window of the toolbar. See
  // webui::GetUserProfile(). Must only be called once the user profile is
  // bound.
  Profile* GetUserProfile() const;

  bool is_initialized_ = false;
  bool services_detached_ = false;
  bool has_committed_navigation_ = false;
  bool sent_unbound_initial_state_ = false;
  std::optional<base::DictValue> pending_bound_profile_state_;
  // Owned by `web_ui()`, which destroys this controller first.
  raw_ptr<BoundProfileStateHandler> bound_profile_state_handler_ = nullptr;
  raw_ptr<OmniboxController> omnibox_controller_ = nullptr;

  std::unique_ptr<browser_controls_api::BrowserControlsService>
      browser_controls_service_;
  std::unique_ptr<toolbar_ui_api::ToolbarUIService> toolbar_ui_service_;
  // Caches the absolute navigation start ticks of the toolbar document.
  // Set once when the primary main frame navigation commits.
  base::TimeTicks navigation_start_ticks_;

  /////////////////////////////////////////////////////////////////////////////
  // There's a subtle edge case for WebUI toolbar, because it's hosted at the
  // top level. Ownership of the controller transfers from navigation to the
  // view. Before that happens, it is possible for the browser window to get
  // destroyed. At which point, it is possible for certain deps to become
  // destroyed. This makes state management tricky.
  //
  // To simplify state management, we use mojo pipes to allow the browser
  // and WebUI to connect. We allocate a complete mojo pipe at the
  // construction of the object. Either end (browser and webui) may connect
  // to their respective ends of the pipe at any time. This way, we do not
  // need to make any sort of assumption about the state at either end.
  //
  // We will need to hold onto the both ends of the pipe at the start.
  mojo::PendingRemote<toolbar_ui_api::mojom::ToolbarUIService>
      toolbar_channel_client_end_;
  mojo::PendingReceiver<toolbar_ui_api::mojom::ToolbarUIService>
      toolbar_channel_service_end_;

  mojo::PendingRemote<browser_controls_api::mojom::BrowserControlsService>
      browser_controls_channel_client_end_;
  mojo::PendingReceiver<browser_controls_api::mojom::BrowserControlsService>
      browser_controls_channel_service_end_;

  std::unique_ptr<user_education::HelpBubbleHandler> help_bubble_handler_;
  mojo::Receiver<help_bubble::mojom::HelpBubbleHandlerFactory>
      help_bubble_service_{this};

  base::WeakPtrFactory<WebUIToolbarUI> weak_ptr_factory_{this};

  /////////////////////////////////////////////////////////////////////////////

  WEB_UI_CONTROLLER_TYPE_DECL();
};

// A wrapper associating a `WebUIToolbarUI::DependencyProvider` with a
// `content::WebContents` using `WebContentsUserData`.
// This allows the `WebUIToolbarUI` controller to retrieve the provider during
// construction, before `Init()` is called, to perform early, synchronous
// initialization of the toolbar state.
class WebUIToolbarUIDependencyProviderUserData
    : public content::WebContentsUserData<
          WebUIToolbarUIDependencyProviderUserData> {
 public:
  ~WebUIToolbarUIDependencyProviderUserData() override;

  WebUIToolbarUI::DependencyProvider* provider() const {
    return provider_.get();
  }

 private:
  explicit WebUIToolbarUIDependencyProviderUserData(
      content::WebContents* contents,
      WebUIToolbarUI::DependencyProvider* provider);

  friend class content::WebContentsUserData<
      WebUIToolbarUIDependencyProviderUserData>;
  WEB_CONTENTS_USER_DATA_KEY_DECL();

  base::WeakPtr<WebUIToolbarUI::DependencyProvider> provider_;
};

// Stores the template profile's seeded toolbar values on an unbound spare
// `content::WebContents` while its user profile is deferred, so
// `WebUIToolbarUI` populates `initialState` from them and sends only fields
// that differ when the adopting window binds its user profile.
class WebUIToolbarUnboundSeedUserData
    : public content::WebContentsUserData<WebUIToolbarUnboundSeedUserData> {
 public:
  ~WebUIToolbarUnboundSeedUserData() override;

  const WebUIToolbarUI::ProfileButtonEligibility& button_eligibility() const {
    return button_eligibility_;
  }
  bool home_button_should_be_shown() const {
    return home_button_should_be_shown_;
  }

 private:
  WebUIToolbarUnboundSeedUserData(content::WebContents* contents,
                                  Profile& template_profile);

  friend class content::WebContentsUserData<WebUIToolbarUnboundSeedUserData>;
  WEB_CONTENTS_USER_DATA_KEY_DECL();

  WebUIToolbarUI::ProfileButtonEligibility button_eligibility_;
  bool home_button_should_be_shown_ = false;
};

class WebUIToolbarConfig : public DefaultTopChromeWebUIConfig<WebUIToolbarUI> {
 public:
  WebUIToolbarConfig();
  // DefaultTopChromeWebUIConfig overrides:
  bool IsWebUIEnabled(content::BrowserContext* browser_context) override;
  bool ShouldCrashOnJavascriptErrorInDevelopmentBuild() const override;
  bool IsInitialWebUI() const override;
};

#endif  // CHROME_BROWSER_UI_WEBUI_WEBUI_TOOLBAR_WEBUI_TOOLBAR_UI_H_
