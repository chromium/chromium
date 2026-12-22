// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TOOLBAR_WEBUI_PINNED_TOOLBAR_ACTIONS_H_
#define CHROME_BROWSER_UI_VIEWS_TOOLBAR_WEBUI_PINNED_TOOLBAR_ACTIONS_H_

#include <list>
#include <map>
#include <vector>

#include "base/gtest_prod_util.h"
#include "base/scoped_observation.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/views/toolbar/pinned_toolbar_actions.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "ui/base/interaction/element_tracker.h"

class PinnedActionToolbarButtonMenuModel;
class WebUIToolbarControlDelegate;

namespace ui {
class MenuModel;
}  // namespace ui

namespace views {
class MenuRunner;
}

// The C++ side of a WebUI implementation of pinned toolbar actions.
class WebUIPinnedToolbarActions : public PinnedToolbarActions,
                                  public PinnedToolbarActionsModel::Observer {
 public:
  explicit WebUIPinnedToolbarActions(WebUIToolbarControlDelegate* delegate);
  WebUIPinnedToolbarActions(const WebUIPinnedToolbarActions&) = delete;
  WebUIPinnedToolbarActions& operator=(const WebUIPinnedToolbarActions&) =
      delete;
  ~WebUIPinnedToolbarActions() override;

  // ToolbarController::PinnedActionsDelegate:
  const std::vector<actions::ActionId>& PinnedActionIds() const override;
  actions::ActionItem* GetActionItemFor(actions::ActionId id) override;
  bool IsOverflowed(actions::ActionId id) override;
  views::View* GetContainerView() override;
  bool ShouldAnyButtonsOverflow(gfx::Size available_size) const override;

  // PinnedToolbarActions:
  void UpdateActionState(actions::ActionId id, bool is_active) override;
  void ShowActionEphemerallyInToolbar(actions::ActionId id, bool show) override;
  bool IsActionPinned(actions::ActionId id) override;
  bool IsActionPoppedOut(actions::ActionId id) override;
  bool IsActionPinnedOrPoppedOut(actions::ActionId id) override;
  bool IsActionHighlighted(actions::ActionId id) override;
  void PostOrQueueActionAfterAnimation(base::OnceClosure action) override;
  DownloadButton* GetDownloadButton() override;
  views::BubbleAnchor GetBubbleAnchor(actions::ActionId action_id) override;
  void GetBubbleAnchorAsync(
      actions::ActionId action_id,
      base::OnceCallback<void(BubbleAnchorResult)> callback) override;
  PinnedActionToolbarButton* GetChromeLabsButton() override;
  void UpdatePinnedStateAndAnnounce(actions::ActionId id, bool pin) override;
  void MovePinnedAction(actions::ActionId action_id, int target_index) override;
  void MovePinnedActionBy(actions::ActionId action_id, int delta) override;

  void Init();
  void OnThemeChanged();
  // Called when the toolbar state's `controls_appear_inactive` changes, so the
  // icons can be recolored.
  void OnControlsAppearInactiveChanged();

  // Handle a context menu request from WebUI.
  void HandleContextMenu(toolbar_ui_api::mojom::ContextMenuType menu_type,
                         const gfx::Rect& screen_rect,
                         ui::mojom::MenuSourceType source_type);

  // Invoke an action that is currently displaying.
  void Invoke(toolbar_ui_api::mojom::PinnedToolbarAction action_id);

  // Calculate width.
  int GetWidth() const;

 private:
  friend class PinnedActionTestAccessor;
  FRIEND_TEST_ALL_PREFIXES(WebUIToolbarWebViewPixelBrowserTest,
                           CheckPinnedToolbarActionColor);
  FRIEND_TEST_ALL_PREFIXES(WebUIPinnedToolbarActionsBrowserTest,
                           RightClickPinnedAction);
  FRIEND_TEST_ALL_PREFIXES(WebUIPinnedToolbarActionsInteractiveTest,
                           RightClickPinnedAction);
  FRIEND_TEST_ALL_PREFIXES(WebUIPinnedToolbarActionsBrowserTest,
                           LongPressPinnedAction);
  FRIEND_TEST_ALL_PREFIXES(WebUIPinnedToolbarActionsBrowserTest,
                           PostOrQueueActionAfterAnimation_SingleButton);

  // PinnedToolbarActionsModel::Observer:
  void OnActionsChanged() override;

  bool ShouldDisplayAction(actions::ActionItem* item);
  std::vector<actions::ActionId> GetVisiblePinnedActionIds();

  // Pinned actions can only be reordered from regular profiles, matching the
  // Views toolbar.
  bool CanReorderPinnedActions() const;

  void OnElementShown(actions::ActionId action_id, ui::TrackedElement* element);
  void RetryPostOrQueueAction(base::OnceClosure action,
                              BubbleAnchorResult result);

  // Returns whether the downloads button is currently displayed.
  bool IsDownloadButtonShowing();

  // Show `id` action ephemerally if `show`, otherwise hide. `need_update`
  // indicates if we need to call `OnActionsChanged()` afterwards.
  void ShowActionEphemerally(actions::ActionId id, bool show, bool need_update);

  struct PendingAnchorRequest;
  class WebUIDownloadButton;

  // Parent toolbar.
  const raw_ptr<WebUIToolbarControlDelegate> delegate_;
  // The model whose state we use to populate this view.
  raw_ptr<PinnedToolbarActionsModel> model_;
  // Allow this class to observe |model_|.
  base::ScopedObservation<PinnedToolbarActionsModel,
                          PinnedToolbarActionsModel::Observer>
      model_observation_{this};
  // List of highlighted actions.
  std::vector<actions::ActionId> highlighted_actions_;
  // List of active actions. If unpinned, these actions also display ephemerally
  // in the toolbar as popped out buttons.
  std::vector<actions::ActionId> active_actions_;
  // Allow this class to observe actions for currently displaying buttons.
  std::vector<base::CallbackListSubscription> action_subscriptions_;
  std::unique_ptr<PinnedActionToolbarButtonMenuModel> menu_model_;
  std::unique_ptr<ui::MenuModel> ephemeral_menu_model_;
  std::unique_ptr<views::MenuRunner> menu_runner_;
  // The action ID associated with the most recently opened context menu.
  // Note: This is unset initially, and is not cleared when the menu closes.
  // It should only be evaluated when `menu_runner_->IsRunning()` is true.
  std::optional<actions::ActionId> active_context_menu_action_;
  // Pending requests for bubble anchors.
  std::list<std::unique_ptr<PendingAnchorRequest>> pending_anchor_requests_;
  // Implements DownloadButton for the downloads button, when it's displayed.
  const std::unique_ptr<WebUIDownloadButton> download_button_;
  // Allows only WebUIPinnedToolbarActionsBrowserTest to exercise
  // GetBubbleAnchor()'s fallback for when a pinned action's element can't be
  // found, which otherwise CHECKs in tests. This should NOT be used by other
  // tests!
  bool allow_missing_anchor_for_testing_ = false;
};

#endif  // CHROME_BROWSER_UI_VIEWS_TOOLBAR_WEBUI_PINNED_TOOLBAR_ACTIONS_H_
