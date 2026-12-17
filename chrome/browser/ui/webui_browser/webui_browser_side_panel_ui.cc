// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui_browser/webui_browser_side_panel_ui.h"

#include <optional>

#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_waiter.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/side_panel/side_panel_web_ui_view.h"
#include "chrome/browser/ui/webui_browser/webui_browser_window.h"
#include "content/public/browser/web_contents.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"

namespace {

content::WebContents* GetContainingWebContents(views::View* view) {
  auto* web_view = view->GetViewByID(SidePanelWebUIView::kSidePanelWebViewId);
  CHECK(web_view);
  return views::AsViewClass<views::WebView>(web_view)->web_contents();
}

}  // namespace

WebUIBrowserSidePanelUI::WebUIBrowserSidePanelUI(
    BrowserWindowInterface* browser)
    : SidePanelUIBase(browser) {}

WebUIBrowserSidePanelUI::~WebUIBrowserSidePanelUI() = default;

void WebUIBrowserSidePanelUI::Close(SidePanelEntryHideReason reason,
                                    bool supress_animations) {
  if (!IsSidePanelShowing()) {
    return;
  }

  pending_hide_reason_ = reason;
  if (SidePanelEntry* entry = GetEntryForUniqueKey(*current_key())) {
    entry->OnEntryWillHide(reason);
  }
  // Asynchronously close the side panel in webshell.
  // WebUI then notifies the browser when the side panel is actually closed
  // via OnSidePanelClosed().
  GetWebUIBrowserWindow()->CloseSidePanel();
}

void WebUIBrowserSidePanelUI::Toggle(SidePanelEntryKey key,
                                     SidePanelOpenTrigger open_trigger) {}

content::WebContents* WebUIBrowserSidePanelUI::GetWebContentsForTest(
    SidePanelEntryId id) {
  return nullptr;
}

void WebUIBrowserSidePanelUI::ShowFrom(
    SidePanelEntryKey entry_key,
    gfx::Rect starting_bounds_in_browser_coordinates) {
  // Show animation from starting_bounds_in_browser_coordinates is not supported
  // for webui side panel, instead trigger to show normally.
  SidePanelUI::Show(entry_key);
}

void WebUIBrowserSidePanelUI::OverrideContentsWidth(int width) {
  // TODO(crbug.com/580036068): Implement.
}

void WebUIBrowserSidePanelUI::ResetContentsWidthOverride() {
  // TODO(crbug.com/580036068): Implement.
}

void WebUIBrowserSidePanelUI::DisableAnimationsForTesting() {}

void WebUIBrowserSidePanelUI::SetNoDelaysForTesting(
    bool no_delays_for_testing) {}

content::WebContents* WebUIBrowserSidePanelUI::GetWebContentsForId(
    SidePanelEntryId entry_id) const {
  // Current assumes one and only one side panel is showing.
  // TODO(webium): find web contents for entry_id.
  return GetContainingWebContents(current_side_panel_view_.get());
}

void WebUIBrowserSidePanelUI::Show(
    UniqueKey input,
    std::optional<SidePanelOpenTrigger> open_trigger,
    const DisplayOptions& options) {
  // Side panel is not supported for non-normal browsers.
  if (browser()->GetType() != BrowserWindowInterface::Type::TYPE_NORMAL) {
    return;
  }

  SidePanelEntry* entry = GetEntryForUniqueKey(input);
  if (IsSidePanelShowing() && *current_key() == input) {
    waiter()->ResetLoadingEntryIfNecessary();

    // TODO(webium): Implement the following:
    // If the side panel is in the process of closing, show it instead.
    // if (browser_view_->contents_height_side_panel()->state() ==
    // SidePanel::State::kClosing) {
    // browser_view_->contents_height_side_panel()->Open(/*animated=*/true);
    // NotifyPinnedContainerOfActiveStateChange(entry->key(), true);
    // }
    return;
  }

  waiter()->WaitForEntry(
      entry, base::BindOnce(&WebUIBrowserSidePanelUI::PopulateSidePanel,
                            base::Unretained(this), options, input,
                            /*open_trigger=*/std::nullopt));
}

void WebUIBrowserSidePanelUI::PopulateSidePanel(
    const DisplayOptions& options,
    const UniqueKey& unique_key,
    std::optional<SidePanelOpenTrigger> open_trigger,
    SidePanelEntry* entry,
    std::optional<std::unique_ptr<views::View>> content_view) {
  // TODO(crbug.com/594733383): Honor `options.focus_on_show` once a caller
  // requiring non-focusing side panel opens is enabled on WebUI browser.
  pending_hide_reason_.reset();
  if (IsSidePanelShowing()) {
    SidePanelEntry* previous_entry = GetEntryForUniqueKey(*current_key());
    if (previous_entry) {
      previous_entry->OnEntryWillHide(SidePanelEntryHideReason::kReplaced);

      // TODO(webium): Call previous_entry->OnEntryHidden() below when the entry
      // is swapped.

      if (current_side_panel_view_) {
        current_side_panel_view_->ClearProperty(
            views::kDetachedViewFocusManagerKey);
      }
      previous_entry->CacheView(std::move(current_side_panel_view_));
      current_side_panel_view_.reset();
    }
  }

  current_side_panel_view_ =
      content_view ? std::move(content_view.value()) : entry->GetContent();
  // This view is never attached to a widget, so override the focus manager
  // to use the top level widget's focus manager. This makes sure that
  // View::GetFocusManager() does not crash (called during key event dispatch).
  current_side_panel_view_->SetProperty(
      views::kDetachedViewFocusManagerKey,
      GetWebUIBrowserWindow()->widget()->GetFocusManager());
  SetCurrentKey(unique_key);
  GetWebUIBrowserWindow()->ShowSidePanel(entry->key());

  if (auto* contextual_registry = GetActiveContextualRegistry()) {
    contextual_registry->ResetActiveEntry();
  }

  entry->OnEntryShown();

  // TODO(webium): notify previous Entry::OnEntryHidden() if applicable.

  // TODO(webium): lens side panel will be closed on opening other side panels.
  // It observes the side panel opening using
  // SidePanelCoordinator::RegisterSidePanelShown().
}

void WebUIBrowserSidePanelUI::MaybeShowEntryOnTabStripModelChanged(
    SidePanelRegistry* old_contextual_registry,
    SidePanelRegistry* new_contextual_registry) {
  // Show an entry in the following fallback order: new contextual registry's
  // active entry > active global entry > none (close the side panel).
  std::optional<UniqueKey> unique_key =
      IsSidePanelShowing() ? GetNewActiveKeyOnTabChanged() : std::nullopt;
  if (!unique_key.has_value() && new_contextual_registry &&
      new_contextual_registry->GetActiveEntry().has_value()) {
    unique_key = UniqueKey{browser()->GetActiveTabInterface()->GetHandle(),
                           (*new_contextual_registry->GetActiveEntry())->key()};
  }

  if (unique_key.has_value()) {
    Show(*unique_key, SidePanelOpenTrigger::kTabChanged,
         DisplayOptions{.suppress_animations = true});
    return;
  }

  // Store the old side panel, if there is one.
  if (old_contextual_registry &&
      old_contextual_registry->GetActiveEntry().has_value() &&
      IsSidePanelShowing() &&
      (*old_contextual_registry->GetActiveEntry())->key() ==
          current_key()->key &&
      current_key()->tab_handle) {
    auto* active_entry = old_contextual_registry->GetActiveEntry().value();
    if (current_side_panel_view_) {
      current_side_panel_view_->ClearProperty(
          views::kDetachedViewFocusManagerKey);
    }
    active_entry->CacheView(std::move(current_side_panel_view_));
    current_side_panel_view_.reset();
  }

  Close(SidePanelEntryHideReason::kSidePanelClosed,
        /*suppress_animations=*/true);
}

void WebUIBrowserSidePanelUI::OnSidePanelClosed() {
  if (!IsSidePanelShowing()) {
    return;
  }

  SidePanelEntry* previous_entry = GetEntryForUniqueKey(*current_key());
  const SidePanelEntryHideReason hide_reason =
      pending_hide_reason_.value_or(SidePanelEntryHideReason::kSidePanelClosed);
  pending_hide_reason_.reset();
  SetCurrentKey(std::nullopt);
  if (previous_entry) {
    previous_entry->OnEntryHidden(hide_reason);
  }

  // Reset active entry values for all observed registries and clear cache for
  // everything except remaining active entries (i.e. if another tab has an
  // active contextual entry).
  if (auto* contextual_registry = GetActiveContextualRegistry()) {
    contextual_registry->ResetActiveEntry();
  }

  SidePanelRegistry::From(browser())->ResetActiveEntry();

  if (current_side_panel_view_) {
    current_side_panel_view_->ClearProperty(
        views::kDetachedViewFocusManagerKey);
    current_side_panel_view_.reset();
  }
  ClearCachedEntryViews();
}

void WebUIBrowserSidePanelUI::TearDownPreBrowserWindowDestruction() {
  pending_hide_reason_.reset();
  waiter()->ResetLoadingEntryIfNecessary();
  if (IsSidePanelShowing()) {
    SidePanelEntry* previous_entry = GetEntryForUniqueKey(*current_key());
    SetCurrentKey(std::nullopt);
    if (previous_entry) {
      previous_entry->OnEntryHidden(SidePanelEntryHideReason::kSidePanelClosed);
    }
  }
  if (current_side_panel_view_) {
    current_side_panel_view_->ClearProperty(
        views::kDetachedViewFocusManagerKey);
    current_side_panel_view_.reset();
  }
  ClearCachedEntryViews(/*include_active_entry=*/true);
}

void WebUIBrowserSidePanelUI::ClearCachedEntryViews(bool include_active_entry) {
  if (auto* window_registry = SidePanelRegistry::From(browser())) {
    window_registry->ClearCachedEntryViews(include_active_entry);
  }
  TabStripModel* model = browser()->GetTabStripModel();
  for (tabs::TabInterface* tab : *model) {
    if (auto* registry = SidePanelRegistry::From(tab)) {
      registry->ClearCachedEntryViews(include_active_entry);
    }
  }
}

WebUIBrowserWindow* WebUIBrowserSidePanelUI::GetWebUIBrowserWindow() {
  return WebUIBrowserWindow::FromBrowser(browser());
}
