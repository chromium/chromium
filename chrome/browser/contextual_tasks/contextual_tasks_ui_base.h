// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_UI_BASE_H_
#define CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_UI_BASE_H_

#include <memory>
#include <optional>
#include <string>

#include "base/values.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_internals.mojom.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_toolbar.mojom.h"
#include "components/user_education/webui/help_bubble_handler.h"  // nogncheck
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote_set.h"
#include "ui/webui/mojo_web_ui_controller.h"
#include "ui/webui/resources/cr_components/help_bubble/help_bubble.mojom.h"  // nogncheck

#if !BUILDFLAG(IS_ANDROID)
#include "base/callback_list.h"
#include "base/scoped_observation.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#endif

class BrowserWindowInterface;
class ContextualTasksInternalsPageHandler;
class GURL;

namespace content {
class WebContents;
class WebUI;
class WebUIDataSource;
}  // namespace content

class Profile;

namespace contextual_tasks {

class ContextualTasksPanelController;
class ContextualTasksPermissionController;
class ContextualTasksUiService;

// Base WebUI controller class for Contextual Tasks.
//
// Following the Contextual Tasks rearchitecture, the side panel is split into
// a top toolbar (rendered via WebUI) and a bottom WebView (hosting the page
// content).
//
// This class serves as the base controller for the toolbar WebUI. It is
// responsible for:
// 1. Setting up the WebUIDataSource for `chrome://contextual-tasks` and
//    `chrome://contextual-tasks/internals`.
// 2. Managing Mojo IPC bindings (ContextualTasksToolbarUIService) to allow
//    the WebUI to communicate with the browser process.
//
// Derived classes:
// - `ContextualTasksUIPostRearchitecture`: The new WebUI controller used
//   after the rearchitecture.
// - `ContextualTasksUI`: The legacy WebUI controller, which will be deprecated
//   and removed post-rearchitecture.
class ContextualTasksUIBase
    : public ui::MojoWebUIController,
      public contextual_tasks_toolbar::mojom::PageHandlerFactory,
      public contextual_tasks_toolbar::mojom::PageHandler,
      public contextual_tasks_toolbar::mojom::ContextualTasksToolbarUIService,
      public contextual_tasks_internals::mojom::
          ContextualTasksInternalsPageHandlerFactory,
      public help_bubble::mojom::HelpBubbleHandlerFactory
#if !BUILDFLAG(IS_ANDROID)
    ,
      public PinnedToolbarActionsModel::Observer
#endif
{
 public:
  explicit ContextualTasksUIBase(content::WebUI* web_ui);
  ContextualTasksUIBase(const ContextualTasksUIBase&) = delete;
  ContextualTasksUIBase& operator=(const ContextualTasksUIBase&) = delete;
  ~ContextualTasksUIBase() override;

  Profile* GetProfile();
  content::WebContents* GetWebUIWebContents();
  virtual BrowserWindowInterface* GetBrowser();
  virtual contextual_tasks::ContextualTasksPanelController*
  GetPanelController();
  contextual_tasks::ContextualTasksUiService* GetUiService();

  static content::WebUIDataSource* RegisterWebUIDataSource(Profile* profile);
  static base::DictValue GetContextualTasksLoadTimeData(Profile* profile);

  // Returns the load time data that controls the dogfood feedback buttons in
  // the top toolbar and the tab picker.
  static base::DictValue GetDogfoodFeedbackLoadTimeData();

  // contextual_tasks_toolbar::mojom::PageHandlerFactory:
  void CreatePageHandler(
      mojo::PendingRemote<contextual_tasks_toolbar::mojom::Page> page,
      mojo::PendingReceiver<contextual_tasks_toolbar::mojom::PageHandler>
          page_handler) override;

  // contextual_tasks_toolbar::mojom::PageHandler:
  void PinSidePanel() override;
  void UnpinSidePanel() override;
  void OpenMyActivityUi() override;
  void OpenOverflowMenuHelpUi() override;
  void OpenManageAccountUi() override;
  void OpenLogOutFlow() override;
  void OpenFeedbackUi() override;
  void OpenDogfoodFeedback() override;
  void MoveTaskUiToNewTab() override;
  void ShowThreadHistory() override;
  void OnTabClickedFromSourcesMenu(int32_t tab_id, const GURL& url) override;
  void OnFileClickedFromSourcesMenu(const GURL& url) override;
  void OnImageClickedFromSourcesMenu(const GURL& url) override;
  void CloseSidePanel() override;
  void ShowPageInfoBubble(bool is_pointer_interaction) override;
  void OnLogoPointerDown() override;
  void CreateNewThread() override;
  void MaybeTriggerPinningPromo() override;

#if !BUILDFLAG(IS_ANDROID)
  // PinnedToolbarActionsModel::Observer:
  void OnActionsChanged() override;
#endif

  void BindInterface(
      mojo::PendingReceiver<contextual_tasks_toolbar::mojom::PageHandlerFactory>
          pending_receiver);

  // Instantiates and binds the Mojo receiver for
  // ContextualTasksToolbarUIService.
  void BindInterface(
      mojo::PendingReceiver<
          contextual_tasks_toolbar::mojom::ContextualTasksToolbarUIService>
          pending_receiver);

  void BindInterface(
      mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandlerFactory>
          pending_receiver);

  // Instantiates the implementor of the
  // `contextual_tasks_internals::mojom::ContextualTasksInternalsPageHandlerFactory`
  // mojo interface passing the pending receiver that will be internally bound.
  void BindInterface(
      mojo::PendingReceiver<contextual_tasks_internals::mojom::
                                ContextualTasksInternalsPageHandlerFactory>
          pending_receiver);

  // contextual_tasks_internals::mojom::
  // ContextualTasksInternalsPageHandlerFactory:
  void CreatePageHandler(
      mojo::PendingRemote<
          contextual_tasks_internals::mojom::ContextualTasksInternalsPage> page,
      mojo::PendingReceiver<contextual_tasks_internals::mojom::
                                ContextualTasksInternalsPageHandler> receiver)
      override;

  // help_bubble::mojom::HelpBubbleHandlerFactory:
  void CreateHelpBubbleHandler(
      mojo::PendingRemote<help_bubble::mojom::HelpBubbleClient> client,
      mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandler> handler)
      override;

  // contextual_tasks_toolbar::mojom::ContextualTasksToolbarUIService:
  void GetInitialState(GetInitialStateCallback callback) override;
  void OnChipMousePressed(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier) override;
  void OnChipClicked(toolbar_ui_api::mojom::LhsChipIdentifier identifier,
                     bool is_mouse_interaction,
                     uint32_t state_token) override;
  void OnChipPointerEntered(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier) override;
  void OnChipPointerExited(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier) override;
  void OnChipExpandAnimationEnded(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier) override;
  void OnChipCollapseAnimationEnded(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier) override;
  contextual_tasks_toolbar::mojom::Page* GetToolbarPageRemote() {
    return toolbar_page_.is_bound() ? toolbar_page_.get() : nullptr;
  }

  // Returns the Contextual Tasks toolbar WebUI controller hosted by
  // `web_contents`, or null if `web_contents` does not host one.
  static ContextualTasksUIBase* FromWebContents(
      content::WebContents* web_contents);

  // Called by `ContextualTasksPermissionController` when its permission
  // dashboard state changes. Forwards the new state to subscribed WebUI
  // clients, and does nothing if `controller` belongs to a task that is not
  // currently on screen.
  void NotifyPermissionDashboardStateChanged(
      ContextualTasksPermissionController* controller);

  // Notifies the toolbar page that the AI page status has changed.
  void NotifyAiPageStatusChanged(bool is_ai_page);

  // Updates the profile avatar URL displayed in the top toolbar using the
  // active side panel WebContents URL (or `url` when specified).
  void UpdateProfileIndicator();
  void UpdateProfileIndicator(const GURL& url);

  // Whether the active side panel contents is currently displaying an AI page.
  //
  // Lifecycle:
  // - Set to false proactively in `DidStartNavigation` and
  //   `DidRedirectNavigation` whenever navigating to a non-AI destination, so
  //   the toolbar UI updates immediately without waiting for commit.
  // - Set to true when an AI navigation successfully commits in
  //   `DidFinishNavigation`, or when `SetWebContents` is called with a contents
  //   already committed on an AI URL.
  // - Reverted to the last committed state if an uncommitted navigation aborts,
  //   or reset to false on navigation errors or when `SetWebContents` receives
  //   null/non-AI contents.
  // - Calling `SetIsAiPage` forwards the state to subscribed WebUI clients
  //   (`toolbar_page_`), updating toolbar buttons and the overflow menu (e.g.
  //   showing or hiding the Thread History item).
  bool IsAiPage() const { return is_ai_page_; }
  virtual void SetIsAiPage(bool is_ai_page);

  bool IsContextualTasksEligibleOnInit() const {
    return is_contextual_tasks_eligible_on_init_;
  }
  virtual bool CanExpandToFullTab() const;
  virtual void UpdateExpandButtonEnabled(bool enabled);

  // The title of the active conversation thread, or nullopt if no thread is
  // active (e.g. on AI zero-state landing pages or non-AI URLs).
  //
  // Lifecycle:
  // - Updated from Search Web `UpdateThreadTitle` messages when available,
  //   falling back to the URL `q` query parameter upon committed AI thread
  //   navigations or same-document SPA transitions.
  // - Synced titles (from `UpdateThreadTitle`) are preserved across follow-up
  //   AI navigations within the same thread that omit query parameters; when
  //   falling back to URL `q` without a synced title, resolves to
  //   `std::nullopt` if `q` is absent.
  // - Reset to `std::nullopt` when navigating to AI zero-state
  //   (`OnPageChanged()`), non-AI pages, error pages, or when
  //   `SetWebContents()` receives null/non-AI contents.
  // - Calling `SetThreadTitle` forwards the title to subscribed WebUI clients
  //   (`toolbar_page_`) to update the header title displayed in the toolbar.
  virtual const std::optional<std::string>& GetThreadTitle();
  virtual void SetThreadTitle(std::optional<std::string> title);

  void NotifySidePanelStateChanged();

 protected:
  // Returns whether the pinning promo can be triggered for `url` and
  // `panel_controller` (returns false if null). The pinning IPH should only be
  // triggered when:
  // 1. Results have fully loaded (finished streaming) for a contextual query
  //    about a webpage/tab or PDF (excluding initial visual-selection-only
  //    Lens Overlay queries, unless the user manually adds a webpage or PDF
  //    later in the session).
  // 2. The side panel is open & the ephemeral button is showing.
  // 3. The user hasn't yet pinned the side panel.
  static bool CanTriggerPinningPromoForAiPage(
      const GURL& url,
      ContextualTasksPanelController* panel_controller);

  // Helper to dynamically resolve the active tab's permission controller.
  virtual ContextualTasksPermissionController* GetActiveController();

 private:
  // Opens `url` in a new foreground tab from the panel's own UI, so the new tab
  // doesn't inherit the side panel's task.
  void OpenUrlInNewTabFromPanelUi(const GURL& url);

  // Refreshes the profile indicator when the Google accounts in the cookie
  // jar, their extended account info (full name and avatar image), or the
  // Chrome primary account change. This is a separate class because
  // `ContextualTasksUI` already inherits `signin::IdentityManager::Observer`.
  class CookieJarObserver;

#if !BUILDFLAG(IS_ANDROID)
  // Re-evaluates whether the user may pin or unpin the side panel (e.g. after
  // the Contextual Tasks or AIM eligibility changes while the side panel is
  // open) and pushes the result to the toolbar WebUI so the pin/unpin menu item
  // can be shown or hidden.
  void OnCanPinOrUnpinMaybeChanged();

  // Increments `layout_constants_version_` and notifies the toolbar WebUI to
  // reload `layout_constants_v<N>.css` when TouchUI mode changes.
  void OnTouchUiChanged();
#endif

  mojo::Receiver<contextual_tasks_toolbar::mojom::PageHandlerFactory>
      toolbar_page_factory_receiver_{this};
  mojo::Receiver<contextual_tasks_toolbar::mojom::PageHandler>
      toolbar_page_handler_receiver_{this};
  mojo::Remote<contextual_tasks_toolbar::mojom::Page> toolbar_page_;
  mojo::Receiver<
      contextual_tasks_toolbar::mojom::ContextualTasksToolbarUIService>
      receiver_{this};
  mojo::RemoteSet<
      contextual_tasks_toolbar::mojom::ContextualTasksToolbarUIObserver>
      toolbar_ui_observers_;
  toolbar_ui_api::mojom::PermissionDashboardStatePtr
      last_pushed_permission_dashboard_state_;
  bool is_ai_page_ = false;
  bool is_contextual_tasks_eligible_on_init_ = false;
  std::optional<std::string> thread_title_;

#if !BUILDFLAG(IS_ANDROID)
  base::ScopedObservation<PinnedToolbarActionsModel,
                          PinnedToolbarActionsModel::Observer>
      pinned_toolbar_actions_model_observation_{this};

  // Last pin/unpin eligibility pushed to the WebUI, so we only notify on
  // change.
  bool can_pin_or_unpin_ = false;
  // Subscriptions to the two signals that feed
  // `EntryPointEligibilityManager::CanPinOrUnpin()`.
  base::CallbackListSubscription eligibility_subscription_;
  base::CallbackListSubscription aim_eligibility_subscription_;

  uint32_t layout_constants_version_ = 0;
  base::CallbackListSubscription touch_ui_subscription_;
#endif

  std::unique_ptr<CookieJarObserver> cookie_jar_observer_;

  std::unique_ptr<user_education::HelpBubbleHandler> help_bubble_handler_;
  mojo::Receiver<help_bubble::mojom::HelpBubbleHandlerFactory>
      help_bubble_factory_receiver_{this};

  mojo::Receiver<contextual_tasks_internals::mojom::
                     ContextualTasksInternalsPageHandlerFactory>
      contextual_tasks_internals_page_handler_receiver_{this};
  std::unique_ptr<ContextualTasksInternalsPageHandler>
      contextual_tasks_internals_page_handler_;
};

}  // namespace contextual_tasks

#endif  // CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_UI_BASE_H_
