// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_WEBUI_TOOLBAR_WEBUI_TOOLBAR_EXTENSIONS_CONTAINER_H_
#define CHROME_BROWSER_UI_WEBUI_WEBUI_TOOLBAR_WEBUI_TOOLBAR_EXTENSIONS_CONTAINER_H_

#include <map>
#include <string_view>

#include "base/gtest_prod_util.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list_types.h"
#include "base/scoped_observation.h"
#include "base/timer/timer.h"
#include "chrome/browser/ui/extensions/extensions_toolbar_view_model.h"
#include "chrome/browser/ui/toolbar/toolbar_action_hover_card_types.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"
#include "chrome/browser/ui/views/extensions/extensions_container_views.h"
#include "chrome/browser/ui/views/toolbar/toolbar_action_hover_card_controller.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_extensions_container_observer.h"
#include "components/browser_apis/ui_controllers/toolbar/extensions_bar.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/views/input_event_activation_protector.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/widget/widget_observer.h"
#include "url/origin.h"

class BrowserWindowInterface;
class ExtensionsMenuCoordinator;
class WebUIToolbarWebViewBrowserTest;
class WebUIToolbarWebViewInteractiveUiTest;

namespace webui_toolbar {
class IconTable;
}

// Key used to identify the request access button within the extensions
// container and its observers (see
// WebUIToolbarExtensionsContainer::GetActionKey()). Also used in the secondary
// identifier of the button's TrackedElement, so must match
// REQUEST_ACCESS_BUTTON_KEY in extension_action_id.ts.
inline constexpr char kExtensionsRequestAccessButtonActionId[] =
    "ExtensionsRequestAccessButton";

class WebUIToolbarExtensionsContainer
    : public ExtensionsContainer,
      public ExtensionsContainerViews,
      public ExtensionsToolbarViewModel::Delegate,
      public ExtensionsToolbarViewModel::Observer,
      public ToolbarActionHoverCardController::Delegate,
      public extensions_bar::mojom::PageHandler,
      public views::WidgetObserver {
 public:
  // `push_icon_table_updates` controls whether this instance is responsible for
  // pushing IconTable updates via Mojo.
  WebUIToolbarExtensionsContainer(
      BrowserWindowInterface& browser,
      views::Widget* widget,
      base::WeakPtr<content::WebContents> web_contents,
      webui_toolbar::IconTable* icon_table,
      bool push_icon_table_updates);
  ~WebUIToolbarExtensionsContainer() override;

  // Send extensions UI change notifications to `observer`. `Bind()` cannot be
  // called if an observer is set and an observer cannot be set if `Bind()` is
  // called.
  void SetObserver(WebUIToolbarExtensionsContainerObserver* observer);

  void MoveExtensionAction(const std::string& extension_id,
                           int32_t target_index);
  void MoveExtensionActionBy(const std::string& extension_id, int32_t delta);
  void UpdateHoverCard(
      const std::optional<ToolbarActionsModel::ActionId>& action_id,
      ToolbarActionHoverCardUpdateType update_type);
  std::vector<std::string> GetOrderedActionIds() const;

  ExtensionsToolbarViewModel* GetToolbarViewModel() {
    return &toolbar_view_model_;
  }

  // ExtensionsContainer:
  ToolbarActionViewModel* GetActionForId(const std::string& action_id) override;
  void HideActivePopup() override;
  void CloseExtensionsMenuIfOpen() override;
  bool ShowToolbarActionPopupForAPICall(const std::string& action_id,
                                        ShowPopupCallback callback) override;
  void ToggleExtensionsMenu() override;
  bool HasAnyExtensions() const override;
  void ShowPinnedByDefaultIPH(const std::string& extension_id) override;

  // ExtensionsContainerViews:
  std::optional<extensions::ExtensionId> GetPoppedOutActionId() const override;
  bool IsVisible() const override;
  bool IsActionVisibleOnToolbar(const std::string& action_id) const override;
  void UndoPopOut() override;
  void SetPopupOwner(ToolbarActionViewModel* popup_owner) override;
  void PopOutAction(const extensions::ExtensionId& action_id,
                    base::OnceClosure closure) override;
  void ShowWidgetForExtension(views::Widget* widget,
                              const std::string& extension_id) override;
  void ShowContextMenuAsFallback(
      const extensions::ExtensionId& action_id) override;
  void OnPopupShown(const extensions::ExtensionId& action_id,
                    bool by_user) override;
  void OnPopupClosed(const extensions::ExtensionId& action_id) override;
  views::FocusManager* GetFocusManagerForAccelerator() override;
  views::BubbleAnchor GetReferenceButtonForPopup(
      const extensions::ExtensionId& action_id) override;
  views::BubbleAnchor GetExtensionsButtonAnchor() override;
  views::BubbleBorder::Arrow GetPopupArrow() const override;

  void CollapseConfirmation() override;

  // ExtensionsToolbarViewModel::Delegate:
  std::unique_ptr<ExtensionActionViewModel> CreateActionViewModel(
      const ToolbarActionsModel::ActionId& action_id,
      ExtensionsContainer* extensions_container) override;
  bool CanShowToolbarActionPopupForAPICall(
      const ToolbarActionsModel::ActionId& action_id) override;

  // ExtensionsToolbarViewModel::Observer:
  void OnActionsInitialized() override;
  void OnActionAdded(const ToolbarActionsModel::ActionId& id) override;
  void OnActionRemoved(const ToolbarActionsModel::ActionId& id) override;
  void OnActionUpdated(const ToolbarActionsModel::ActionId& id) override;
  void OnPinnedActionsChanged() override;
  void OnActiveWebContentsChanged(bool is_same_document,
                                  content::WebContents* web_contents) override;
  void OnRequestAccessButtonParamsChanged(
      content::WebContents* web_contents) override;
  void OnToolbarControlStateUpdated() override;

  // ToolbarActionHoverCardController::Delegate:
  views::Widget* GetHoverCardParentWidget() override;
  content::WebContents* GetHoverCardWebContents() override;
  ToolbarActionViewModel* GetHoverCardActionViewModel(
      const ToolbarActionsModel::ActionId& action_id) override;
  views::BubbleAnchor GetHoverCardAnchor(
      const ToolbarActionsModel::ActionId& action_id) const override;
  bool IsHoverCardActionFocused(
      const ToolbarActionsModel::ActionId& action_id) const override;
  bool IsExtensionsContainerFocused() const override;

  void Bind(mojo::PendingRemote<extensions_bar::mojom::Page> page,
            mojo::PendingReceiver<extensions_bar::mojom::PageHandler> receiver);

  void NotifyOfAllActions();
  void NotifyOfOneAction(const ToolbarActionsModel::ActionId& action_id);

  // Returns a string uniquely identifying the button with `id`, for use as a
  // key in bookkeeping: the extension ID for extension actions, an empty string
  // for the extensions menu button, or kExtensionsRequestAccessButtonActionId
  // for the request access button. This loses information (e.g. the request
  // access button's sequence number), and an untrusted `id` could have an
  // extension ID that collides with another key, so don't use it to decide how
  // to handle requests from WebUI.
  static std::string GetActionKey(
      const extensions_bar::mojom::ExtensionActionId& id);

  // Returns the ElementIdentifier for the extension button with
  // `extension_id`, or kExtensionsMenuButtonElementId if `extension_id` is
  // empty.
  static ui::ElementIdentifier GetElementId(std::string_view extension_id);

  // Returns the secondary identifier of TrackedElements registered by the
  // extension button with `extension_id`.
  static std::string GetSecondaryElementId(std::string_view extension_id);

  // Returns the TrackedElement representing the anchor for the extension button
  // with `extension_id`, or the extensions menu button (puzzle piece) if
  // `extension_id` is empty. Returns nullptr if the element has not registered
  // yet (e.g. while animating in).
  ui::TrackedElement* GetExtensionAnchor(std::string_view extension_id) const;

  // Returns the TrackedElement registered with `element_id` by the extension
  // button with `extension_id`, or nullptr if there is none.
  ui::TrackedElement* GetExtensionElement(ui::ElementIdentifier element_id,
                                          std::string_view extension_id) const;

  // extensions_bar::mojom::PageHandler:
  void ExecuteUserAction(
      extensions_bar::mojom::ExtensionActionIdPtr id) override;
  void ShowContextMenu(ui::mojom::MenuSourceType source,
                       extensions_bar::mojom::ExtensionActionIdPtr id) override;
  void ToggleExtensionsMenuFromWebUI() override;

  // views::WidgetObserver:
  void OnWidgetDestroying(views::Widget* widget) override;

  // Returns the extension that's the pinned-by-default IPH anchor, if any. It's
  // set when ShowPinnedByDefaultIPH() accepts a request (which it doesn't do
  // while an action is popped out or there's already an IPH anchor), and
  // cleared when the IPH is closed, fails to show, or is cancelled.
  const std::optional<std::string>&
  pinned_by_default_iph_extension_id_for_testing() const {
    return pinned_by_default_iph_extension_id_;
  }

  // Accessors used by ExtensionsMenuTestUtil to drive this container the same
  // way it drives ExtensionsToolbarDesktop.
  ExtensionsMenuCoordinator* GetExtensionsMenuCoordinatorForTesting() {
    return extensions_menu_coordinator_.get();
  }
  ToolbarActionHoverCardController* action_hover_card_controller_for_testing() {
    return &action_hover_card_controller_;
  }
  ToolbarActionViewModel* popup_owner_for_testing() { return popup_owner_; }
  int GetNumberOfActionsForTesting() const { return actions_.size(); }

  // Returns the icon currently shown in the toolbar for the action with
  // `action_id`, rasterized with the widget's color provider. The action must
  // exist.
  gfx::ImageSkia GetActionIconForTesting(const std::string& action_id);

 private:
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarWebViewInteractiveUiTest,
                           ExtensionUserActionsPlumbing);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarWebViewBrowserTest, ExtensionAnchoring);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarWebViewBrowserTest,
                           ShowWidgetForExtension);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarWebViewBrowserTest,
                           ShowWidgetForExtension_NoAction);
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarWebViewBrowserTest, RequestAccessButton);
  class ActionInfo;
  class ContextMenu;

  // `AnchoredWidget` keeps track of `widget` anchoring to the extension button
  // for extension with ID `extension_id`. `subscription` is used to wait for
  // the button to become visible before actually showing and anchoring
  // `widget`.
  struct AnchoredWidget {
    AnchoredWidget(views::Widget* w, std::string id);
    ~AnchoredWidget();
    AnchoredWidget(AnchoredWidget&&);
    AnchoredWidget& operator=(AnchoredWidget&&);

    raw_ptr<views::Widget> widget;
    std::string extension_id;
    ui::ElementTracker::Subscription subscription;
  };

  views::Widget* GetWidget() const;
  ui::TrackedElement* GetExtensionsMenuButtonAnchor() const;

  void NotifyActionPoppedOut(const std::string& action_id,
                             base::OnceClosure closure);

  void CreateActions();
  void CreateActionForId(const ToolbarActionsModel::ActionId& action_id);

  // Shows the context menu for the extension action with `action_id`, if it
  // has one.
  void ShowContextMenuForAction(ui::mojom::MenuSourceType source,
                                const std::string& action_id);

  void OnContextMenuShownFromToolbar(const std::string& action_id);
  void OnContextMenuClosedFromToolbar();

  // Returns true if the action must be visible on the toolbar, even if there's
  // not enough room for it, e.g., because it's popped out, has an open context
  // menu, has a widget anchored to it, or is the pinned-by-default IPH anchor.
  // Doesn't consider whether the action is pinned.
  bool ShouldForceVisibility(const std::string& action_id) const;

  const raw_ref<BrowserWindowInterface> browser_;
  const raw_ptr<views::Widget> widget_;
  const base::WeakPtr<content::WebContents> web_contents_;
  const bool push_icon_table_updates_;
  const raw_ptr<webui_toolbar::IconTable> icon_table_;
  ExtensionsToolbarViewModel toolbar_view_model_;
  base::ScopedObservation<ExtensionsToolbarViewModel,
                          ExtensionsToolbarViewModel::Observer>
      toolbar_view_model_observation_{this};

  mojo::Receiver<extensions_bar::mojom::PageHandler> receiver_{this};
  mojo::Remote<extensions_bar::mojom::Page> page_;

  std::map<ToolbarActionsModel::ActionId, std::unique_ptr<ActionInfo>> actions_;
  std::optional<std::string> popped_out_action_;
  std::unique_ptr<ContextMenu> context_menu_;

  // The action that triggered the current popup, if any.
  raw_ptr<ToolbarActionViewModel> popup_owner_ = nullptr;

  // Coordinator to show and hide the ExtensionsMenuView.
  const std::unique_ptr<ExtensionsMenuCoordinator> extensions_menu_coordinator_;

  // Controller for showing the toolbar action hover card.
  ToolbarActionHoverCardController action_hover_card_controller_{this};

  // The extension action currently focused in the WebUI toolbar, if any.
  std::optional<ToolbarActionsModel::ActionId> focused_action_id_;

  raw_ptr<WebUIToolbarExtensionsContainerObserver> observer_ = nullptr;

  // This function is called when an AnchoredWidget::subscription notifies us
  // that an anchor is potentially ready for use with `widget`.
  void AnchorAndShowWidgetImmediately(views::Widget* widget,
                                      ui::TrackedElement* unused_anchor);

  std::vector<AnchoredWidget> anchored_widgets_;

  // Pinned-by-default IPH support. The flow is:
  //  1. ShowPinnedByDefaultIPH() marks the extension as the IPH anchor, which
  //     causes the WebUI button to register
  //     kExtensionsPinnedByDefaultElementId, then waits, via
  //     NotifyActionPoppedOut(), for that element to be registered and any
  //     animations to finish.
  //  2. ShowPinnedByDefaultIPHNow() requests the promo.
  //  3. When the promo closes (or fails to show) the anchor is cleared.
  //
  // IPH and PopOutAction() requests share the observer's single pending pop
  // out callback. PopOutAction() takes priority: it cancels any IPH, and
  // ShowPinnedByDefaultIPH() does nothing while an action is popped out. The
  // first IPH request also takes priority over later ones, which are ignored
  // until it's closed, fails to show, or is cancelled.
  void ShowPinnedByDefaultIPHNow(const std::string& extension_id);

  // If there's an IPH anchor, clears it and tells the observer to cancel the
  // IPH's pending NotifyActionPoppedOut() callback, if it hasn't been run yet.
  // Does nothing if there's no IPH anchor. Doesn't affect the promo itself, if
  // it's already been requested.
  void ClearPinnedByDefaultIphAnchor();

  // Same as ClearPinnedByDefaultIphAnchor(), but also aborts the promo if it's
  // already been requested, whether it's queued or showing.
  void CancelPinnedByDefaultIph();

  // The extension currently designated as the pinned-by-default IPH anchor.
  std::optional<std::string> pinned_by_default_iph_extension_id_;

  // Updates the request access button state, label, and visibility based on
  // `web_contents`.
  void UpdateRequestAccessButton(content::WebContents& web_contents);

  // Called when the request access button is pressed. Grants one-time site
  // access to `request_access_extension_ids_` and shows a confirmation message.
  // Does nothing if `sequence_number` isn't the current
  // `request_access_sequence_number_`, i.e., the button was pressed while it
  // was showing outdated state.
  void OnRequestAccessButtonPressed(uint32_t sequence_number);

  // Returns whether the request access button is showing a confirmation
  // message.
  bool IsRequestAccessButtonShowingConfirmation() const;

  // Hides the request access button confirmation message and clears the
  // confirmation origin and collapse timer.
  void ResetRequestAccessButtonConfirmation();

  // State of the request access button sent to WebUI.
  extensions_bar::mojom::ExtensionActionInfoPtr request_access_button_;

  // IDs of extensions included in the request access button.
  std::vector<extensions::ExtensionId> request_access_extension_ids_;

  // The origin for which the button is displaying access requests.
  url::Origin request_access_origin_;

  // Incremented whenever `request_access_extension_ids_` or
  // `request_access_origin_` changes. Sent to WebUI as part of the button's ID
  // and sent back when the button is pressed, so that presses based on stale
  // state are ignored.
  uint32_t request_access_sequence_number_ = 0;

  // The origin for which the button is displaying a confirmation message, if
  // any.
  std::optional<url::Origin> confirmation_origin_;

  // The active tab's WebContents, as of the last OnActiveWebContentsChanged().
  // Used to distinguish tab switches from navigations.
  base::WeakPtr<content::WebContents> active_web_contents_;

  // A timer used to collapse the confirmation message after a delay.
  base::OneShotTimer request_access_collapse_timer_;

  // Flag to not show confirmation message in tests.
  bool remove_confirmation_for_testing_ = false;

  // Rejects possibly-unintended presses of the request access button: presses
  // that arrive within the double-click interval of the button appearing or
  // changing. Mirrors the protection ExtensionsRequestAccessButton has in the
  // Views toolbar.
  views::InputEventActivationProtector request_access_input_protector_;

  base::WeakPtrFactory<WebUIToolbarExtensionsContainer> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_WEBUI_WEBUI_TOOLBAR_WEBUI_TOOLBAR_EXTENSIONS_CONTAINER_H_
