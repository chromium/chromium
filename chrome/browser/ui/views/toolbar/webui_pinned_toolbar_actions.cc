// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/webui_pinned_toolbar_actions.h"

#include <algorithm>
#include <optional>
#include <vector>

#include "base/check_is_test.h"
#include "base/containers/flat_set.h"
#include "base/memory/raw_ref.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/actions/chrome_action_properties.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/side_panel/side_panel_action_callback.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_ids.h"
#include "chrome/browser/ui/views/contextual_tasks/contextual_tasks_pinned_action_toolbar_button.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/toolbar/download_button.h"
#include "chrome/browser/ui/views/toolbar/pinned_action_toolbar_button.h"
#include "chrome/browser/ui/views/toolbar/pinned_action_toolbar_button_menu_model.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/webui/webui_toolbar/utils/toolbar_button_utils.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_ui.h"
#include "chrome/grit/generated_resources.h"
#include "components/contextual_tasks/public/features.h"
#include "ui/actions/actions.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/models/menu_model.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/menu/menu_runner.h"

namespace {

toolbar_ui_api::mojom::DownloadProgressRingStatus ToMojoProgressRingStatus(
    ActionItemProgressRingStatus status) {
  switch (status) {
    case ActionItemProgressRingStatus::kIdle:
      NOTREACHED();
    case ActionItemProgressRingStatus::kDormant:
      return toolbar_ui_api::mojom::DownloadProgressRingStatus::kDormant;
    case ActionItemProgressRingStatus::kScanning:
      return toolbar_ui_api::mojom::DownloadProgressRingStatus::kScanning;
    case ActionItemProgressRingStatus::kDownloading:
      return toolbar_ui_api::mojom::DownloadProgressRingStatus::kDownloading;
  }
  NOTREACHED();
}

}  // namespace

struct WebUIPinnedToolbarActions::PendingAnchorRequest {
  PendingAnchorRequest(actions::ActionId id,
                       base::OnceCallback<void(BubbleAnchorResult)> cb,
                       ui::ElementTracker::Subscription sub);
  ~PendingAnchorRequest();
  const actions::ActionId action_id;
  base::OnceCallback<void(BubbleAnchorResult)> callback;
  const ui::ElementTracker::Subscription subscription;
};

WebUIPinnedToolbarActions::PendingAnchorRequest::PendingAnchorRequest(
    actions::ActionId id,
    base::OnceCallback<void(BubbleAnchorResult)> cb,
    ui::ElementTracker::Subscription sub)
    : action_id(id), callback(std::move(cb)), subscription(std::move(sub)) {}

WebUIPinnedToolbarActions::PendingAnchorRequest::~PendingAnchorRequest() =
    default;

// WebUI implementation of DownloadButton. The downloads button itself lives in
// the renderer, so state changes are forwarded to it via OnActionsChanged().
class WebUIPinnedToolbarActions::WebUIDownloadButton : public DownloadButton {
 public:
  explicit WebUIDownloadButton(WebUIPinnedToolbarActions& owner)
      : owner_(owner) {}
  WebUIDownloadButton(const WebUIDownloadButton&) = delete;
  WebUIDownloadButton& operator=(const WebUIDownloadButton&) = delete;
  ~WebUIDownloadButton() override = default;

  // Returns the progress ring state to send to the renderer, or null if no
  // ring should be drawn.
  toolbar_ui_api::mojom::DownloadProgressRingStatePtr GetProgressRingState()
      const {
    if (ring_status_ == ActionItemProgressRingStatus::kIdle) {
      return nullptr;
    }
    std::optional<uint8_t> progress_percentage;
    if (ring_status_ == ActionItemProgressRingStatus::kDownloading) {
      progress_percentage = static_cast<uint8_t>(progress_percentage_);
    }
    return toolbar_ui_api::mojom::DownloadProgressRingState::New(
        ToMojoProgressRingStatus(ring_status_), progress_percentage);
  }

  // Returns the number to show in the badge sent to the renderer, or nullopt if
  // no badge should be drawn.
  std::optional<int32_t> GetBadgeNumber() const { return badge_number_; }

  // Clears the progress ring without notifying the renderer. Called when the
  // downloads button stops being displayed so that a stale ring isn't drawn if
  // it's displayed again, matching the Views toolbar, where a re-created
  // button starts without a ring.
  void ResetProgressRing() {
    ring_status_ = ActionItemProgressRingStatus::kIdle;
    progress_percentage_ = 0;
  }

  // Clears the badge without notifying the renderer. Called when the downloads
  // button stops being displayed so that a stale badge isn't drawn if it's
  // displayed again, matching the Views toolbar, where a re-created button
  // starts without a badge.
  void ResetBadge() { badge_number_ = std::nullopt; }

  // DownloadButton:
  bool IsShowing() const override { return owner_->IsDownloadButtonShowing(); }

  SkColor GetColor(ui::ColorId color_id) const override {
    return owner_->delegate_->GetView()->GetColorProvider()->GetColor(color_id);
  }

  void AnnounceAccessibleAlert(const std::u16string& text) override {
    owner_->delegate_->GetView()->GetViewAccessibility().AnnounceText(text);
  }

  void UpdateProgressRing(ActionItemProgressRingStatus status,
                          int progress_percentage) override {
    // The percentage only matters for determinate rings. Ignore it otherwise
    // to avoid needlessly updating the renderer.
    if (status != ActionItemProgressRingStatus::kDownloading) {
      progress_percentage = 0;
    }
    if (status == ring_status_ && progress_percentage == progress_percentage_) {
      return;
    }
    ring_status_ = status;
    progress_percentage_ = progress_percentage;
    owner_->OnActionsChanged();
  }

  void UpdateBadge(bool is_active,
                   int progress_download_count,
                   SkColor text_color,
                   SkColor background_color) override {
    // Only display the badge if there are multiple in-progress downloads and
    // the button is active, matching DownloadsImageBadge::UpdateImage().
    std::optional<int32_t> badge_number;
    if (is_active && progress_download_count >= 2) {
      badge_number = progress_download_count;
    }
    if (badge_number == badge_number_) {
      return;
    }
    badge_number_ = badge_number;
    owner_->OnActionsChanged();
  }

  gfx::Rect GetBoundsInScreen() const override {
    ui::TrackedElement* element =
        BrowserElements::From(owner_->delegate_->GetBrowser())
            ->GetElement(webui_toolbar::ActionIdToElementIdentifier(
                kActionShowDownloads));
    return element ? element->GetScreenBounds() : gfx::Rect();
  }

  void SetElementIdentifier(ui::ElementIdentifier element_id) override {
    CHECK_EQ(element_id,
             webui_toolbar::ActionIdToElementIdentifier(kActionShowDownloads));
  }

  ActionItemProgressRingStatus GetProgressRingStatusForTesting() override {
    return ring_status_;
  }

  views::ImageView* GetImageBadgeForTesting() override { return nullptr; }

 private:
  const raw_ref<WebUIPinnedToolbarActions> owner_;
  ActionItemProgressRingStatus ring_status_ =
      ActionItemProgressRingStatus::kIdle;
  int progress_percentage_ = 0;
  std::optional<int32_t> badge_number_;
};

WebUIPinnedToolbarActions::WebUIPinnedToolbarActions(
    WebUIToolbarControlDelegate* delegate)
    : delegate_(delegate),
      model_(PinnedToolbarActionsModel::Get(
          delegate_->GetBrowser()->GetProfile())),
      download_button_(std::make_unique<WebUIDownloadButton>(*this)) {}

WebUIPinnedToolbarActions::~WebUIPinnedToolbarActions() = default;

void WebUIPinnedToolbarActions::Init() {
  model_observation_.Observe(model_);
  model_->MaybeMigrateExistingPinnedStates();
  OnActionsChanged();
}

void WebUIPinnedToolbarActions::OnThemeChanged() {
  OnActionsChanged();
}

void WebUIPinnedToolbarActions::OnControlsAppearInactiveChanged() {
  OnActionsChanged();
}

void WebUIPinnedToolbarActions::OnActionsChanged() {
  const auto& old_states = delegate_->GetState().pinned_toolbar_actions_state;
  std::vector<toolbar_ui_api::mojom::PinnedToolbarActionStatePtr> states;
  base::flat_set<actions::ActionId> processed_actions;

  action_subscriptions_.clear();

  auto& icon_table = delegate_->GetIconTable();

  auto add_state = [&](actions::ActionId id, bool pinned) {
    // Don't add two copies of one button, e.g. if pinned and popped-out.
    if (processed_actions.contains(id)) {
      return;
    }
    actions::ActionItem* item = GetActionItemFor(id);
    if (!item) {
      return;
    }
    // Need to monitor the action for changes, e.g. to enabled status.
    action_subscriptions_.push_back(item->AddActionChangedCallback(
        base::BindRepeating(&WebUIPinnedToolbarActions::OnActionsChanged,
                            base::Unretained(this))));

    if (!ShouldDisplayAction(item)) {
      return;
    }
    auto mojo_id = webui_toolbar::ActionItemToPinnedToolbarAction(item);
    CHECK(mojo_id) << "Unsupported pinned action type " << id;
    auto state = toolbar_ui_api::mojom::PinnedToolbarActionState::New();
    state->action = *mojo_id;
    state->is_context_menu_visible = menu_runner_ &&
                                     menu_runner_->IsRunning() &&
                                     active_context_menu_action_ == id;
    state->is_showing_bubble = item->GetIsShowingBubble();
    state->is_active = IsActionHighlighted(id);
    state->enabled = item->GetEnabled();
    state->reorderable = pinned && CanReorderPinnedActions();
    state->activated = item->GetProperty(kActionItemUnderlineIndicatorKey);
    switch (item->GetProperty(kActionItemEngagedIndicatorStyleKey)) {
      case ActionItemEngagedIndicatorStyle::kUnderline:
        state->engaged_indicator_style = toolbar_ui_api::mojom::
            PinnedToolbarActionEngagedIndicatorStyle::kUnderline;
        break;
      case ActionItemEngagedIndicatorStyle::kCircleHighlight:
        state->engaged_indicator_style = toolbar_ui_api::mojom::
            PinnedToolbarActionEngagedIndicatorStyle::kCircleHighlight;
        break;
    }
    state->tooltip = item->GetTooltipText();
    // Like native PinnedActionToolbarButton, fall back to the tooltip when the
    // action has no accessible name, and announce the pinned state to screen
    // readers by wrapping the name of pinned (not popped-out) actions.
    const std::u16string accessible_name(item->GetAccessibleName().empty()
                                             ? item->GetTooltipText()
                                             : item->GetAccessibleName());
    state->accessibility_text =
        pinned && !accessible_name.empty()
            ? l10n_util::GetStringFUTF16(
                  IDS_PINNED_ACTION_BUTTON_ACCESSIBLE_TITLE, accessible_name)
            : accessible_name;
    if (auto element_id = webui_toolbar::ActionIdToElementIdentifier(id)) {
      state->element_id = element_id.GetName();
    }
    if (id == kActionShowDownloads) {
      state->progress_ring = download_button_->GetProgressRingState();
      state->badge_number = download_button_->GetBadgeNumber();
    }
    // Like native PinnedActionToolbarButton::GetIconSize(), shrink the icon by
    // the action's icon size delta.
    state->icon_size_delta =
        item->GetProperty(chrome::kActionItemIconSizeDeltaKey);
    CHECK_LE(state->icon_size_delta, 0);

    ui::ImageModel image_model;
    if (actions::IsActionClass<actions::StatefulImageActionItem>(item)) {
      image_model = static_cast<actions::StatefulImageActionItem*>(item)
                        ->GetStatefulImage();
    } else {
      image_model = item->GetImage();
    }
    // Like native PinnedActionToolbarButton, color vector icons with the
    // toolbar button icon color rather than the action's own color, including
    // the inactive color while the window is inactive on Mac.
    if (image_model.IsVectorIcon()) {
      const ui::VectorIconModel vector_icon = image_model.GetVectorIcon();
      image_model = ui::ImageModel::FromVectorIcon(
          *vector_icon.vector_icon(),
          delegate_->GetState().controls_appear_inactive
              ? kColorToolbarButtonIconInactive
              : kColorToolbarButtonIcon,
          vector_icon.icon_size(), vector_icon.badge_icon());
    }
    toolbar_ui_api::IconHandle previous_icon;
    // Opportunistically try to reuse the icon handle at the same index as
    // `state` will be at. The reuse won't succeed if the pinned actions are
    // changed, and that's acceptable as this is just an opportunistic
    // optimization.
    if (states.size() < old_states.size()) {
      previous_icon = old_states[states.size()]->icon;
    }
    state->icon = icon_table.RegisterImageModelTryReuse(std::move(image_model),
                                                        previous_icon);

    states.push_back(std::move(state));
    processed_actions.insert(id);
  };

  for (actions::ActionId id : model_->PinnedActionIds()) {
    add_state(id, /*pinned=*/true);
  }

  if (!states.empty()) {
    auto state = toolbar_ui_api::mojom::PinnedToolbarActionState::New();
    state->action = toolbar_ui_api::mojom::PinnedToolbarAction::kDivider;
    state->is_active = false;
    state->enabled = true;
    states.push_back(std::move(state));
  }

  for (actions::ActionId id : active_actions_) {
    add_state(id, /*pinned=*/false);
  }

  if (!processed_actions.contains(kActionShowDownloads)) {
    download_button_->ResetProgressRing();
    download_button_->ResetBadge();
  }

  int old_width = GetWidth();
  delegate_->OnPinnedToolbarActionsStateChanged(std::move(states));
  if (old_width != GetWidth()) {
    delegate_->OnPreferredSizeChanged();
  }
}

const std::vector<actions::ActionId>&
WebUIPinnedToolbarActions::PinnedActionIds() const {
  return model_->PinnedActionIds();
}

actions::ActionItem* WebUIPinnedToolbarActions::GetActionItemFor(
    actions::ActionId id) {
  return actions::ActionManager::Get().FindAction(
      id, BrowserActions::From(delegate_->GetBrowser())->root_action_item());
}

bool WebUIPinnedToolbarActions::IsOverflowed(actions::ActionId id) {
  NOTIMPLEMENTED();
  return false;
}

views::View* WebUIPinnedToolbarActions::GetContainerView() {
  NOTIMPLEMENTED();
  return nullptr;
}

bool WebUIPinnedToolbarActions::ShouldAnyButtonsOverflow(
    gfx::Size available_size) const {
  NOTIMPLEMENTED();
  return false;
}

void WebUIPinnedToolbarActions::UpdateActionState(actions::ActionId id,
                                                  bool is_active) {
  bool need_update = false;
  auto it = std::ranges::find(highlighted_actions_, id);
  if (is_active) {
    if (it == highlighted_actions_.end()) {
      highlighted_actions_.push_back(id);
      need_update = true;
    }
  } else {
    if (it != highlighted_actions_.end()) {
      highlighted_actions_.erase(it);
      need_update = true;
    }
  }
  ShowActionEphemerally(id, is_active, need_update);
}

void WebUIPinnedToolbarActions::ShowActionEphemerallyInToolbar(
    actions::ActionId id,
    bool show) {
  ShowActionEphemerally(id, show, false);
}

void WebUIPinnedToolbarActions::ShowActionEphemerally(actions::ActionId id,
                                                      bool show,
                                                      bool need_update) {
  auto it = std::ranges::find(active_actions_, id);
  if (show) {
    if (it == active_actions_.end()) {
      active_actions_.push_back(id);
      need_update = true;
    }
  } else {
    if (it != active_actions_.end()) {
      active_actions_.erase(it);
      need_update = true;
    }
  }
  if (need_update) {
    OnActionsChanged();
  }
}

bool WebUIPinnedToolbarActions::IsActionPinned(actions::ActionId id) {
  return model_->Contains(id);
}

bool WebUIPinnedToolbarActions::IsActionPoppedOut(actions::ActionId id) {
  // An action is popped out if it is active but not pinned to the toolbar.
  return std::ranges::contains(active_actions_, id) && !IsActionPinned(id);
}

bool WebUIPinnedToolbarActions::IsActionPinnedOrPoppedOut(
    actions::ActionId id) {
  return IsActionPinned(id) || IsActionPoppedOut(id);
}

bool WebUIPinnedToolbarActions::IsActionHighlighted(actions::ActionId id) {
  return std::ranges::contains(highlighted_actions_, id);
}

void WebUIPinnedToolbarActions::PostOrQueueActionAfterAnimation(
    base::OnceClosure action) {
  // Wait for all buttons to finish their "sliding in" animation.
  for (const auto& state : delegate_->GetState().pinned_toolbar_actions_state) {
    if (!state->element_id || state->element_id->empty()) {
      continue;
    }
    std::optional<actions::ActionId> action_id =
        webui_toolbar::PinnedToolbarActionToActionId(state->action);
    if (!action_id) {
      continue;
    }
    ui::ElementIdentifier element_id =
        webui_toolbar::ActionIdToElementIdentifier(*action_id);
    if (!element_id) {
      continue;
    }
    ui::TrackedElement* element =
        BrowserElements::From(delegate_->GetBrowser())->GetElement(element_id);
    if (!element) {
      // Element has not registered yet with TrackedElementManager, meaning
      // it's still animating. Wait for it to finish animating.
      auto subscription =
          ui::ElementTracker::GetElementTracker()->AddElementShownCallback(
              element_id,
              BrowserElements::From(delegate_->GetBrowser())->GetContext(),
              base::BindRepeating(&WebUIPinnedToolbarActions::OnElementShown,
                                  base::Unretained(this), *action_id));

      base::OnceCallback<void(BubbleAnchorResult)> adapted_callback =
          base::BindOnce(&WebUIPinnedToolbarActions::RetryPostOrQueueAction,
                         base::Unretained(this), std::move(action));

      pending_anchor_requests_.push_back(std::make_unique<PendingAnchorRequest>(
          *action_id, std::move(adapted_callback), std::move(subscription)));
      return;
    }
  }

  // All buttons are done animating, so invoke callback.
  std::move(action).Run();
}

void WebUIPinnedToolbarActions::RetryPostOrQueueAction(
    base::OnceClosure action,
    BubbleAnchorResult result) {
  // If something went wrong, invoke `action` rather than risk getting into an
  // infinite loop.
  if (!result.has_value()) {
    std::move(action).Run();
    return;
  }
  PostOrQueueActionAfterAnimation(std::move(action));
}

DownloadButton* WebUIPinnedToolbarActions::GetDownloadButton() {
  return IsDownloadButtonShowing() ? download_button_.get() : nullptr;
}

bool WebUIPinnedToolbarActions::IsDownloadButtonShowing() {
  return IsActionPinnedOrPoppedOut(kActionShowDownloads) &&
         ShouldDisplayAction(GetActionItemFor(kActionShowDownloads));
}

views::BubbleAnchor WebUIPinnedToolbarActions::GetBubbleAnchor(
    actions::ActionId action_id) {
  if (IsActionPinnedOrPoppedOut(action_id)) {
    ui::TrackedElement* element =
        BrowserElements::From(delegate_->GetBrowser())
            ->GetElement(webui_toolbar::ActionIdToElementIdentifier(action_id));
    if (element) {
      return views::BubbleAnchor(element);
    }
    // In production, we can, exceptionally rarely, end up here when a bubble
    // attempts to anchor to a just-shown pinned toolbar button whose
    // TrackedElementManager registration IPC hasn't yet reached the browser
    // process. In these rare cases, fall back to anchoring to the location
    // bar.
    if (!allow_missing_anchor_for_testing_) {
      // If you hit this assertion in a test simulating a user clicking on a
      // pinned toolbar action, you need to make the test wait for the pinned
      // toolbar action's ui::TrackedElement* to become non-null before clicking
      // on it, which mimics how a user would behave (i.e. they wouldn't click
      // on something before it's visible).
      CHECK_IS_NOT_TEST();
    }
    // Fall back to anchoring to the location bar.
    return ToolbarButtonProvider::From(delegate_->GetBrowser())
        ->GetBubbleAnchor(std::nullopt);
  }
  return views::BubbleAnchor();
}

void WebUIPinnedToolbarActions::GetBubbleAnchorAsync(
    actions::ActionId action_id,
    base::OnceCallback<void(BubbleAnchorResult)> callback) {
  auto element_id = webui_toolbar::ActionIdToElementIdentifier(action_id);
  if (!element_id || !IsActionPinnedOrPoppedOut(action_id)) {
    std::move(callback).Run(
        base::unexpected(GetAnchorFailureReason::kAnchorNotFound));
    return;
  }

  ui::TrackedElement* element =
      BrowserElements::From(delegate_->GetBrowser())->GetElement(element_id);
  if (element) {
    std::move(callback).Run(views::BubbleAnchor(element));
    return;
  }

  auto subscription =
      ui::ElementTracker::GetElementTracker()->AddElementShownCallback(
          element_id,
          BrowserElements::From(delegate_->GetBrowser())->GetContext(),
          base::BindRepeating(&WebUIPinnedToolbarActions::OnElementShown,
                              base::Unretained(this), action_id));

  pending_anchor_requests_.push_back(std::make_unique<PendingAnchorRequest>(
      action_id, std::move(callback), std::move(subscription)));
}

void WebUIPinnedToolbarActions::OnElementShown(actions::ActionId action_id,
                                               ui::TrackedElement* element) {
  std::vector<base::OnceCallback<void(BubbleAnchorResult)>> callbacks_to_run;
  auto it = pending_anchor_requests_.begin();
  while (it != pending_anchor_requests_.end()) {
    if ((*it)->action_id == action_id) {
      callbacks_to_run.push_back(std::move((*it)->callback));
      it = pending_anchor_requests_.erase(it);
    } else {
      ++it;
    }
  }

  for (auto& callback : callbacks_to_run) {
    std::move(callback).Run(views::BubbleAnchor(element));
  }
}

PinnedActionToolbarButton* WebUIPinnedToolbarActions::GetChromeLabsButton() {
  return nullptr;
}

void WebUIPinnedToolbarActions::UpdatePinnedStateAndAnnounce(
    actions::ActionId id,
    bool pin) {
  if (pin == IsActionPinned(id) ||
      !GetActionItemFor(id)->GetProperty(actions::kActionItemPinnableKey)) {
    return;
  }
  delegate_->GetView()->GetViewAccessibility().AnnounceAlert(
      l10n_util::GetStringUTF16(pin ? IDS_TOOLBAR_BUTTON_PINNED
                                    : IDS_TOOLBAR_BUTTON_UNPINNED));
  model_->UpdatePinnedState(id, pin);
}

bool WebUIPinnedToolbarActions::ShouldDisplayAction(actions::ActionItem* item) {
  if (!item || !item->GetVisible()) {
    return false;
  }
  auto action_id = item->GetActionId();
  CHECK(action_id);
  if (static_cast<actions::ActionPinnableState>(
          item->GetProperty(actions::kActionItemPinnableKey)) ==
          actions::ActionPinnableState::kNotPinnable &&
      IsActionPinned(*action_id)) {
    return false;
  }
  return true;
}

std::vector<actions::ActionId>
WebUIPinnedToolbarActions::GetVisiblePinnedActionIds() {
  std::vector<actions::ActionId> visible_pinned_actions;
  for (actions::ActionId id : model_->PinnedActionIds()) {
    actions::ActionItem* item = GetActionItemFor(id);
    if (ShouldDisplayAction(item)) {
      visible_pinned_actions.push_back(id);
    }
  }
  return visible_pinned_actions;
}

bool WebUIPinnedToolbarActions::CanReorderPinnedActions() const {
  return delegate_->GetBrowser()->GetProfile()->IsRegularProfile();
}

void WebUIPinnedToolbarActions::MovePinnedAction(actions::ActionId action_id,
                                                 int target_index) {
  // The renderer is not trusted to respect `reorderable`, so check again here.
  if (!CanReorderPinnedActions()) {
    return;
  }
  // `target_index` passed from WebUI is the index within the visible pinned
  // actions. Map it to the index in `model_->PinnedActionIds()`.
  std::vector<actions::ActionId> visible_pinned_actions =
      GetVisiblePinnedActionIds();
  if (target_index >= 0 &&
      target_index < static_cast<int>(visible_pinned_actions.size())) {
    actions::ActionId target_action_id = visible_pinned_actions[target_index];
    const auto& pinned_action_ids = model_->PinnedActionIds();
    auto iter = std::ranges::find(pinned_action_ids, target_action_id);
    if (iter != pinned_action_ids.end()) {
      int visible_target_index = std::distance(pinned_action_ids.begin(), iter);
      model_->MovePinnedAction(action_id, visible_target_index);
    }
  }
}

void WebUIPinnedToolbarActions::MovePinnedActionBy(actions::ActionId action_id,
                                                   int delta) {
  if (!CanReorderPinnedActions()) {
    return;
  }
  // The renderer's view of which actions are pinned can lag behind the
  // browser, e.g. if the action was unpinned while a keyboard reorder request
  // was in flight. Popped-out (active but unpinned) actions can't be
  // reordered, so ignore the request.
  if (!IsActionPinned(action_id)) {
    return;
  }
  const auto& pinned_actions = GetVisiblePinnedActionIds();
  auto iter = std::ranges::find(pinned_actions, action_id);
  if (iter == pinned_actions.end()) {
    return;
  }
  int current_index = std::distance(pinned_actions.begin(), iter);
  int target_index = current_index + delta;
  if (target_index >= 0 &&
      target_index < static_cast<int>(pinned_actions.size())) {
    MovePinnedAction(action_id, target_index);
  }
}

void WebUIPinnedToolbarActions::Invoke(
    toolbar_ui_api::mojom::PinnedToolbarAction action_id) {
  std::optional<actions::ActionId> id =
      webui_toolbar::PinnedToolbarActionToActionId(action_id);
  if (!id) {
    return;
  }
  actions::ActionItem* action = GetActionItemFor(*id);
  // `InvokeAction()` is a no-op for a disabled action, so it must not be
  // recorded as an activation. The WebUI may not have received the disabled
  // state yet when the user clicks.
  if (!action || !action->GetEnabled()) {
    return;
  }
  // Matches `EphemeralButtonActionViewInterface` in the Views toolbar: an
  // unpinned Contextual Tasks button is the ephemeral button, whose presses
  // are recorded by the action itself, so it does not count as a pinned
  // toolbar button activation.
  const bool is_unpinned_contextual_tasks_button =
      *id == kActionSidePanelShowContextualTasks &&
      contextual_tasks::IsContextualTasksEphemeralPinButtonRefactorEnabled() &&
      !IsActionPinned(*id);
  if (!is_unpinned_contextual_tasks_button) {
    RecordPinnedToolbarButtonActivation(*id);
  }
  action->InvokeAction(
      actions::ActionInvocationContext::Builder()
          .SetProperty(kSidePanelOpenTriggerKey,
                       SidePanelOpenTrigger::kPinnedEntryToolbarButton)
          .Build());
}

void WebUIPinnedToolbarActions::HandleContextMenu(
    toolbar_ui_api::mojom::ContextMenuType menu_type,
    const gfx::Rect& screen_rect,
    ui::mojom::MenuSourceType source_type) {
  actions::ActionId action_id;
  switch (menu_type) {
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionNewIncognitoWindow:
      action_id = kActionNewIncognitoWindow;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionShowPasswordsBubbleOrPage:
      action_id = kActionShowPasswordsBubbleOrPage;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionShowPaymentsBubbleOrPage:
      action_id = kActionShowPaymentsBubbleOrPage;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionShowAddressesBubbleOrPage:
      action_id = kActionShowAddressesBubbleOrPage;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowBookmarks:
      action_id = kActionSidePanelShowBookmarks;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowReadingList:
      action_id = kActionSidePanelShowReadingList;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowHistoryCluster:
      action_id = kActionSidePanelShowHistoryCluster;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionShowDownloads:
      action_id = kActionShowDownloads;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionClearBrowsingData:
      action_id = kActionClearBrowsingData;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionPrint:
      action_id = kActionPrint;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowLensOverlayResults:
      action_id = kActionSidePanelShowLensOverlayResults;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionShowTranslate:
      action_id = kActionShowTranslate;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionQrCodeGenerator:
      action_id = kActionQrCodeGenerator;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionRouteMedia:
      action_id = kActionRouteMedia;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowReadAnything:
      action_id = kActionSidePanelShowReadAnything;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionCopyUrl:
      action_id = kActionCopyUrl;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionSendTabToSelf:
      action_id = kActionSendTabToSelf;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionTaskManager:
      action_id = kActionTaskManager;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionDevTools:
      action_id = kActionDevTools;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionTabSearch:
      action_id = kActionTabSearch;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowContextualTasks:
      action_id = kActionSidePanelShowContextualTasks;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionSidePanelShowLens:
      action_id = kActionSidePanelShowLens;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowAboutThisSite:
      action_id = kActionSidePanelShowAboutThisSite;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowCustomizeChrome:
      action_id = kActionSidePanelShowCustomizeChrome;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowShoppingInsights:
      action_id = kActionSidePanelShowShoppingInsights;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowMerchantTrust:
      action_id = kActionSidePanelShowMerchantTrust;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionShowAiOverlayDialog:
      action_id = kActionShowAiOverlayDialog;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionTtcToolbar:
      action_id = kActionTtcToolbar;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionGlicSmartSelection:
      action_id = kActionGlicSmartSelectionToolbar;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionShowChromeLabs:
      action_id = kActionShowChromeLabs;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::kPinnedActionSidePanelShowGlic:
      action_id = kActionSidePanelShowGlic;
      break;
    case toolbar_ui_api::mojom::ContextMenuType::
        kPinnedActionSidePanelShowTabsFromOtherDevices:
      action_id = kActionSidePanelShowTabsFromOtherDevices;
      break;
    default:
      NOTREACHED();
  }

  menu_runner_.reset();
  ephemeral_menu_model_.reset();
  menu_model_ = std::make_unique<PinnedActionToolbarButtonMenuModel>(
      delegate_->GetBrowser(), action_id);
  active_context_menu_action_ = action_id;

  // Matches `ContextualTasksPinnedActionToolbarButton::ShowDropDownMenu`: an
  // unpinned Contextual Tasks button is the ephemeral button, so its context
  // menu records the Contextual Tasks ephemeral button metrics.
  ui::MenuModel* active_menu_model = menu_model_.get();
  if (action_id == kActionSidePanelShowContextualTasks &&
      contextual_tasks::IsContextualTasksEphemeralPinButtonRefactorEnabled() &&
      !IsActionPinned(action_id)) {
    ephemeral_menu_model_ =
        ContextualTasksPinnedActionToolbarButton::CreateEphemeralMenuModel(
            *menu_model_);
    active_menu_model = ephemeral_menu_model_.get();
  }

  menu_runner_ = std::make_unique<views::MenuRunner>(
      active_menu_model, views::MenuRunner::HAS_MNEMONICS,
      base::BindRepeating(&WebUIPinnedToolbarActions::OnActionsChanged,
                          base::Unretained(this)));

  menu_runner_->RunMenuAt(delegate_->GetView()->GetWidget(), nullptr,
                          screen_rect, views::MenuAnchorPosition::kTopLeft,
                          source_type);

  OnActionsChanged();
}

int WebUIPinnedToolbarActions::GetWidth() const {
  const int gap = GetLayoutConstant(LayoutConstant::kToolbarIconDefaultMargin);
  int width = 0;
  for (const auto& it : delegate_->GetState().pinned_toolbar_actions_state) {
    if (it->action == toolbar_ui_api::mojom::PinnedToolbarAction::kDivider) {
      // Matches toolbar_divider.css
      width += GetLayoutConstant(LayoutConstant::kToolbarDividerWidth) +
               2 * GetLayoutConstant(LayoutConstant::kToolbarDividerSpacing) -
               2 * gap;
    } else {
      // Matches toolbar_button.css
      width += GetLayoutConstant(LayoutConstant::kToolbarButtonHeight);
    }
    // Matches gap from toolbar_action_container.css
    width += gap;
  }
  width -= !!width * gap;  // Remove last gap if there was a last gap.
  return width;
}
