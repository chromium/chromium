// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/webui_toolbar_extensions_container_wrapper.h"

#include <optional>
#include <utility>
#include <variant>

#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/extensions/extensions_container.h"
#include "chrome/browser/ui/extensions/settings_api_bubble_helpers.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/toolbar_action_hover_card_types.h"
#include "chrome/browser/ui/toolbar/toolbar_action_view_model.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_extensions_container.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "content/public/browser/web_contents.h"
#include "extensions/common/extension_features.h"
#include "mojo/public/cpp/bindings/clone_traits.h"
#include "mojo/public/cpp/bindings/equals_traits.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/models/image_model.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/views/view.h"

WebUIToolbarExtensionsContainerWrapper::WebUIToolbarExtensionsContainerWrapper(
    WebUIToolbarControlDelegate* delegate)
    : delegate_(delegate) {}

WebUIToolbarExtensionsContainerWrapper::
    ~WebUIToolbarExtensionsContainerWrapper() {
  // Stop observing the container first. Cleaning up a pending pop out below
  // calls back into the container (e.g. `UndoPopOut()`), which must not reach
  // this partially destroyed object, or `delegate_`, whose members declared
  // after this one have already been destroyed.
  if (extensions_container_) {
    extensions_container_->SetObserver(nullptr);
  }
  pending_pop_out_subscription_ = {};
  pending_pop_out_action_id_.reset();
  base::OnceClosure pending_pop_out_callback =
      std::exchange(pending_pop_out_callback_, base::OnceClosure());

  // A pending `PopOutAction()` callback must always be run, so run it as if the
  // pop out was cancelled. Only `PopOutAction()` sets the popped out action.
  // Any other pending callback is for the pinned-by-default IPH, which owns
  // nothing and is just dropped, since the IPH shouldn't be shown in a closing
  // window.
  if (!pending_pop_out_callback || !extensions_container_ ||
      !extensions_container_->GetPoppedOutActionId()) {
    return;
  }
  // The callback comes from `ExtensionActionDelegateDesktop` and owns the
  // popup's `ExtensionViewHost`. Hide the popup first. That clears the
  // delegate's popup state, so the callback tells its caller (e.g.
  // `chrome.action.openPopup()`) that no popup was shown instead of showing
  // one, and destroying the host doesn't call back into the container.
  extensions_container_->HideActivePopup();
  std::move(pending_pop_out_callback).Run();
}

void WebUIToolbarExtensionsContainerWrapper::Init(
    content::WebContents* web_contents) {
  BrowserWindowInterface* browser = delegate_->GetBrowser();

  extensions_container_ = std::make_unique<WebUIToolbarExtensionsContainer>(
      *browser, delegate_->GetView()->GetWidget(), web_contents->GetWeakPtr(),
      &delegate_->GetIconTable(),
      /*push_icon_table_updates=*/false);

  extensions_container_->SetObserver(this);

  // Register `extensions_container_` as the `ExtensionsContainer` for
  // `browser`.
  scoped_extensions_container_user_data_ =
      std::make_unique<ui::ScopedUnownedUserData<ExtensionsContainer>>(
          browser->GetUnownedUserDataHost(), *extensions_container_);

  active_tab_subscription_ =
      browser->RegisterActiveTabDidChange(base::BindRepeating(
          &WebUIToolbarExtensionsContainerWrapper::OnActiveTabChanged,
          base::Unretained(this)));
  OnActiveTabChanged(browser);
}

void WebUIToolbarExtensionsContainerWrapper::OnThemeChanged() {
  if (extensions_container_) {
    // Icons may need re-rendering.
    extensions_container_->NotifyOfAllActions();
  }
}

bool WebUIToolbarExtensionsContainerWrapper::UpdateExtensionsButtonState() {
  ExtensionsToolbarViewModel::ExtensionsToolbarButtonState new_state =
      ExtensionsToolbarViewModel::ExtensionsToolbarButtonState::kDefault;

  if (base::FeatureList::IsEnabled(
          extensions_features::kExtensionsMenuAccessControl)) {
    // Ask ExtensionsToolbarViewModel::GetButtonState() for actual state.
    content::WebContents* web_contents =
        delegate_->GetBrowser()->GetTabStripModel()->GetActiveWebContents();
    if (web_contents && extensions_container_) {
      new_state = extensions_container_->GetToolbarViewModel()->GetButtonState(
          *web_contents);
    }
  }

  bool has_flat_edge = false;
  auto it = cached_actions_.find(kExtensionsRequestAccessButtonActionId);
  if (it != cached_actions_.end() && it->second->is_visible) {
    has_flat_edge = true;
  }

  const bool edge_changed = (has_flat_edge != extensions_button_has_flat_edge_);
  extensions_button_has_flat_edge_ = has_flat_edge;

  if (new_state != extensions_button_state_ || edge_changed) {
    extensions_button_state_ = new_state;
    return true;
  }
  return false;
}

extensions_bar::mojom::ExtensionActionInfoPtr
WebUIToolbarExtensionsContainerWrapper::GetExtensionsButton() {
  extensions_bar::mojom::ExtensionActionInfoPtr button =
      extensions_bar::mojom::ExtensionActionInfo::New();

  button->id =
      extensions_bar::mojom::ExtensionActionId::NewExtensionsMenuButton(
          std::monostate());
  button->is_visible = true;
  // The extensions button is never hidden due to overflow.
  button->force_visible = true;

  // Fill in the rest of the fields based on `extensions_button_state_`.
  button->icon = extensions_button_icon_ =
      delegate_->GetIconTable().RegisterImageModelTryReuse(
          ui::ImageModel::FromVectorIcon(
              ExtensionsToolbarViewModel::GetToolbarButtonIcon(
                  extensions_button_state_),
              kColorToolbarButtonIcon),
          extensions_button_icon_);
  button->accessible_name =
      ExtensionsToolbarViewModel::GetToolbarButtonAccessibleText(
          extensions_button_state_);
  button->tooltip = ExtensionsToolbarViewModel::GetToolbarButtonTooltipText(
      extensions_button_state_);
  button->flat_edge = extensions_button_has_flat_edge_
                          ? extensions_bar::mojom::FlatEdge::kStart
                          : extensions_bar::mojom::FlatEdge::kNone;

  return button;
}

void WebUIToolbarExtensionsContainerWrapper::OnActiveTabChanged(
    BrowserWindowInterface* browser_interface) {
  if (browser_interface && browser_interface->GetTabStripModel()) {
    content::WebContents* active_contents =
        browser_interface->GetTabStripModel()->GetActiveWebContents();
    if (active_contents) {
      // No need to check whether the active tab is an extension-controlled NTP
      // here; the helper inspects the tab's visible navigation entry and
      // returns early unless it is an extension URL matching the overridden
      // NTP. This mirrors ExtensionsToolbarDesktop::OnActiveWebContentsChanged.
      extensions::MaybeShowExtensionControlledNewTabPage(browser_interface,
                                                         active_contents);
    }
  }
}

void WebUIToolbarExtensionsContainerWrapper::OnActionsAddedOrUpdated(
    std::vector<toolbar_ui_api::mojom::IconUpdatePtr> icons,
    std::vector<extensions_bar::mojom::ExtensionActionInfoPtr> actions) {
  bool changed = false;

  std::vector<std::string> new_ids;
  for (const auto& action : actions) {
    if (action->is_visible) {
      new_ids.push_back(
          WebUIToolbarExtensionsContainer::GetActionKey(*action->id));
    }
  }
  if (new_ids != last_sent_extension_ids_) {
    changed = true;
  }

  for (auto& action : actions) {
    std::string key =
        WebUIToolbarExtensionsContainer::GetActionKey(*action->id);
    auto it = cached_actions_.find(key);
    if (it == cached_actions_.end() || !mojo::Equals(it->second, action)) {
      cached_actions_[std::move(key)] = std::move(action);
      changed = true;
    }
  }

  const bool button_changed = UpdateExtensionsButtonState();
  if (changed || button_changed) {
    SendExtensionsState();
  }
}

void WebUIToolbarExtensionsContainerWrapper::OnActionRemoved(
    std::vector<toolbar_ui_api::mojom::IconUpdatePtr> icons,
    const std::string& id) {
  const bool action_removed = cached_actions_.erase(id) > 0;
  const bool button_changed = UpdateExtensionsButtonState();
  if (action_removed || button_changed) {
    SendExtensionsState();
  }
}

void WebUIToolbarExtensionsContainerWrapper::OnActionPoppedOut(
    const std::string& action_id,
    base::OnceClosure callback) {
  // If the toolbar isn't drawn (e.g. in fullscreen on platforms without
  // immersive mode), the WebUI won't report its tracked elements as shown, so
  // don't wait for them.
  if (!extensions_container_ || !delegate_->GetView()->IsDrawn()) {
    std::move(callback).Run();
    return;
  }

  // The container cancels any pending pop out request before starting another,
  // so there should be at most one at a time.
  CHECK(!pending_pop_out_action_id_);
  CHECK(!pending_pop_out_callback_);

  // Wait for the popped out action's button to be registered. The button waits
  // for any animations it's running to complete before registering with the
  // TrackedElementManager, so its location shouldn't shift after `callback` is
  // run (and potentially upset any pop-up anchoring that
  // ExtensionActionDelegateDesktop::ShowPopup() or any other caller might want
  // to display).
  //
  // Also wait for the extensions menu button, which is always shown when there
  // are any extensions. When the first extension is added, both buttons are
  // animated in, and since the renderer reports each element's visibility
  // separately, the popped out action's button may be reported before the
  // menu button has finished animating, which could still affect the popped
  // out button's location.
  //
  // If the action is the pinned-by-default IPH anchor (which only happens for
  // IPH requests, since PopOutAction() clears the IPH anchor first), also wait
  // for kExtensionsPinnedByDefaultElementId, which the IPH is anchored to. That
  // element is registered without waiting for animations, so waiting on it
  // alone doesn't guarantee the button is in its final location.
  std::optional<ui::ElementIdentifier> missing_element_id;
  if (!extensions_container_->GetExtensionAnchor(action_id)) {
    missing_element_id =
        WebUIToolbarExtensionsContainer::GetElementId(action_id);
  } else if (!extensions_container_->GetExtensionAnchor(kExtensionsButtonId)) {
    missing_element_id =
        WebUIToolbarExtensionsContainer::GetElementId(kExtensionsButtonId);
  } else if (auto it = cached_actions_.find(action_id);
             it != cached_actions_.end() &&
             it->second->is_pinned_by_default_iph_anchor &&
             !extensions_container_->GetExtensionElement(
                 kExtensionsPinnedByDefaultElementId, action_id)) {
    missing_element_id = kExtensionsPinnedByDefaultElementId;
  }

  if (!missing_element_id) {
    std::move(callback).Run();
    return;
  }

  pending_pop_out_action_id_ = action_id;
  pending_pop_out_callback_ = std::move(callback);
  pending_pop_out_subscription_ =
      ui::ElementTracker::GetElementTracker()->AddElementShownCallback(
          *missing_element_id,
          BrowserElements::From(delegate_->GetBrowser())->GetContext(),
          base::BindRepeating(
              &WebUIToolbarExtensionsContainerWrapper::OnElementShown,
              base::Unretained(this)));
}

void WebUIToolbarExtensionsContainerWrapper::OnPopOutCancelled() {
  pending_pop_out_subscription_ = {};
  pending_pop_out_action_id_.reset();
  if (pending_pop_out_callback_) {
    std::exchange(pending_pop_out_callback_, base::OnceClosure()).Run();
  }
}

void WebUIToolbarExtensionsContainerWrapper::OnElementShown(
    ui::TrackedElement* element) {
  // Re-dispatch the pending pop out request, which will either run it or wait
  // for another element to be shown. Since all extension buttons share an
  // ElementIdentifier, the shown element may belong to another action, in which
  // case OnActionPoppedOut() will resume waiting.
  CHECK(pending_pop_out_action_id_);
  CHECK(pending_pop_out_callback_);
  pending_pop_out_subscription_ = {};
  OnActionPoppedOut(
      std::exchange(pending_pop_out_action_id_, std::nullopt).value(),
      std::exchange(pending_pop_out_callback_, base::OnceClosure()));
}

void WebUIToolbarExtensionsContainerWrapper::SendExtensionsState() {
  std::vector<extensions_bar::mojom::ExtensionActionInfoPtr> state;
  std::vector<std::string> sent_ids;
  if (extensions_container_) {
    for (const auto& id : extensions_container_->GetOrderedActionIds()) {
      auto it = cached_actions_.find(id);
      if (it != cached_actions_.end()) {
        if (it->second->is_visible) {
          state.push_back(mojo::Clone(it->second));
          sent_ids.push_back(id);
        }
      }
    }
  }
  if (!cached_actions_.empty()) {
    state.push_back(GetExtensionsButton());
  }
  last_sent_extension_ids_ = std::move(sent_ids);

  const int old_preferred_width = GetWidth(WidthType::kPreferredWidth);
  const int old_min_width = GetWidth(WidthType::kMinWidth);
  delegate_->OnExtensionsStateChanged(std::move(state));
  if (old_preferred_width != GetWidth(WidthType::kPreferredWidth) ||
      old_min_width != GetWidth(WidthType::kMinWidth)) {
    delegate_->OnPreferredSizeChanged();
  }
}

int WebUIToolbarExtensionsContainerWrapper::GetWidth(
    WidthType width_type) const {
  const int gap = GetLayoutConstant(LayoutConstant::kToolbarIconDefaultMargin);
  const auto& extensions_state = delegate_->GetState().extensions_state;
  int width = 0;
  for (const auto& action : extensions_state) {
    // Javascript may hide all actions other than the extensions menu button
    // and forced visible actions.
    if (width_type == WidthType::kMinWidth &&
        !action->id->is_extensions_menu_button() && !action->force_visible) {
      continue;
    }
    // Matches toolbar_button.css, plus the trailing margin from
    // toolbar_action_container.css.
    width += GetLayoutConstant(LayoutConstant::kToolbarButtonHeight) + gap;
  }
  if (width) {
    // Matches toolbar_divider.css, plus the trailing margin from
    // toolbar_action_container.css. Since the divider is the last child, its
    // leading and trailing margins are both
    // `kToolbarDividerSpacing - kToolbarIconDefaultMargin`.
    width += GetLayoutConstant(LayoutConstant::kToolbarDividerWidth) +
             2 * GetLayoutConstant(LayoutConstant::kToolbarDividerSpacing) -
             2 * gap;
  }
  return width;
}

void WebUIToolbarExtensionsContainerWrapper::ExecuteUserAction(
    extensions_bar::mojom::ExtensionActionIdPtr id) {
  if (extensions_container_) {
    extensions_container_->ExecuteUserAction(std::move(id));
  }
}

void WebUIToolbarExtensionsContainerWrapper::ShowContextMenu(
    ui::mojom::MenuSourceType source,
    extensions_bar::mojom::ExtensionActionIdPtr id) {
  if (extensions_container_) {
    extensions_container_->ShowContextMenu(source, std::move(id));
  }
}

void WebUIToolbarExtensionsContainerWrapper::UpdateHoverCard(
    const std::optional<std::string>& extension_id,
    toolbar_ui_api::mojom::ExtensionHoverCardUpdateType update_type) {
  if (!extensions_container_) {
    return;
  }
  ToolbarActionHoverCardUpdateType mapped_type;
  switch (update_type) {
    case toolbar_ui_api::mojom::ExtensionHoverCardUpdateType::kHover:
      mapped_type = ToolbarActionHoverCardUpdateType::kHover;
      break;
    case toolbar_ui_api::mojom::ExtensionHoverCardUpdateType::kFocus:
      mapped_type = ToolbarActionHoverCardUpdateType::kFocus;
      break;
    case toolbar_ui_api::mojom::ExtensionHoverCardUpdateType::kEvent:
      mapped_type = ToolbarActionHoverCardUpdateType::kEvent;
      break;
  }
  extensions_container_->UpdateHoverCard(extension_id, mapped_type);
}

void WebUIToolbarExtensionsContainerWrapper::MoveExtension(
    const std::string& extension_id,
    int32_t target_index) {
  if (extensions_container_) {
    extensions_container_->MoveExtensionAction(extension_id, target_index);
  }
}

void WebUIToolbarExtensionsContainerWrapper::MoveExtensionBy(
    const std::string& extension_id,
    int32_t delta) {
  if (extensions_container_) {
    extensions_container_->MoveExtensionActionBy(extension_id, delta);
  }
}
