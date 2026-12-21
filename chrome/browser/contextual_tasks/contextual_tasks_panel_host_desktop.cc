// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_panel_host_desktop.h"

#include <algorithm>
#include <optional>
#include <string>

#include "base/feature_list.h"
#include "base/values.h"
#include "chrome/browser/contextual_tasks/active_task_context_provider.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_host.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_scrim_view.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_view.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/top_container_view.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "chrome/browser/ui/views/side_panel/side_panel.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "components/contextual_tasks/public/features.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/page_transition_types.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/view.h"
#include "url/gurl.h"

namespace {
// Configuration for the desired width of the side panel.
inline constexpr int kSidePanelPreferredDefaultWidth = 440;

// Returns the configured `SidePanelType` for Contextual Tasks.
SidePanelType GetContextualTasksSidePanelType() {
  return base::FeatureList::IsEnabled(
             contextual_tasks::kContextualTasksSidePanelContentHeight)
             ? SidePanelType::kContent
             : SidePanelType::kToolbar;
}

// Estimates the side panel content width from the persisted per-entry width
// preference (which includes horizontal borders), defaulting to the preferred
// width when unset and clamping to the current browser window width.
int EstimateSidePanelContentWidth(BrowserWindowInterface* browser_window,
                                  const BrowserView* browser_view,
                                  int border_width) {
  int content_width = kSidePanelPreferredDefaultWidth;
  if (Profile* profile = browser_window->GetProfile()) {
    if (const PrefService* prefs = profile->GetPrefs()) {
      const base::DictValue& width_dict =
          prefs->GetDict(prefs::kSidePanelIdToWidth);
      const std::string panel_id =
          SidePanelEntryIdToString(SidePanelEntry::Id::kContextualTasks);
      if (std::optional<int> saved_panel_width = width_dict.FindInt(panel_id)) {
        content_width = std::max(SidePanelEntry::kSidePanelDefaultContentWidth,
                                 *saved_panel_width - border_width);
      }
    }
  }
  if (browser_view->width() > 0) {
    content_width = std::min(
        content_width, std::max(SidePanelEntry::kSidePanelDefaultContentWidth,
                                browser_view->width() - border_width));
  }
  return content_width;
}

// Estimates the side panel content height before the panel view is laid out,
// excluding the bottom border inset (half the horizontal border) and the top
// toolbar when the side panel rearchitecture is enabled.
int EstimateSidePanelContentHeight(BrowserView* browser_view,
                                   const SidePanel* side_panel,
                                   int border_width) {
  const SidePanelType expected_type = GetContextualTasksSidePanelType();
  int panel_content_height = 0;
  if (side_panel && side_panel->GetVisible() && side_panel->height() > 0 &&
      side_panel->GetCurrentEntryType() == expected_type) {
    panel_content_height = side_panel->height() - border_width / 2;
  } else if (browser_view->height() > 0) {
    int top_offset = 0;
    if (const views::View* top_container = browser_view->top_container();
        top_container && top_container->parent() == browser_view &&
        top_container->GetVisible()) {
      top_offset = std::max(0, expected_type == SidePanelType::kContent
                                   ? top_container->bounds().bottom()
                                   : top_container->y());
    }
    panel_content_height =
        browser_view->height() - top_offset - border_width / 2;
  }

  const int toolbar_height =
      contextual_tasks::IsContextualTasksSidePanelRearchitectureEnabled()
          ? contextual_tasks::ContextualTasksWebView::kToolbarHeight
          : 0;
  return panel_content_height - toolbar_height;
}
}  // namespace

namespace contextual_tasks {

ContextualTasksPanelHostDesktop::ContextualTasksPanelHostDesktop(
    BrowserWindowInterface* browser_window)
    : browser_window_(browser_window) {
  CreateAndRegisterEntry();
}

ContextualTasksPanelHostDesktop::~ContextualTasksPanelHostDesktop() {
  if (web_view_) {
    if (web_view_->toolbar_web_view()) {
      web_view_->toolbar_web_view()->SetWebContents(nullptr);
    }
    if (web_view_->scrim_view()) {
      web_view_->scrim_view()->SetWebContents(nullptr);
    }
  }
  if (toolbar_web_contents_) {
    webui::SetBrowserWindowInterface(toolbar_web_contents_.get(), nullptr);
    toolbar_web_contents_.reset();
  }
  if (scrim_web_contents_) {
    webui::SetBrowserWindowInterface(scrim_web_contents_.get(), nullptr);
    scrim_web_contents_.reset();
  }

  SidePanelRegistry* global_registry = SidePanelRegistry::From(browser_window_);
  if (global_registry) {
    auto* contextual_tasks_entry = global_registry->GetEntryForKey(
        SidePanelEntry::Key(SidePanelEntry::Id::kContextualTasks));
    if (contextual_tasks_entry) {
      contextual_tasks_entry->RemoveObserver(this);
    }
  }
}

void ContextualTasksPanelHostDesktop::AddObserver(
    ContextualTasksPanelHost::Observer* observer) {
  observers_.AddObserver(observer);
}

void ContextualTasksPanelHostDesktop::RemoveObserver(
    ContextualTasksPanelHost::Observer* observer) {
  observers_.RemoveObserver(observer);
}

void ContextualTasksPanelHostDesktop::Show(
    ContextualTasksPanelHost::AnimationStyle animation) {
  // Block opening the side panel while the window is locked.
  if (IsInLockedChromeOsFullscreen(browser_window_)) {
    return;
  }

  // Only show the side panel if it's closed.
  auto* side_panel_ui = SidePanelUI::From(browser_window_);
  if (!side_panel_ui || IsPanelOpenForContextualTask()) {
    if (web_view_) {
      web_view_->RequestContentViewFocus();
    }
    return;
  }

  switch (animation) {
    case ContextualTasksPanelHost::AnimationStyle::kStandard:
      side_panel_ui->Show(
          SidePanelEntry::Key(SidePanelEntry::Id::kContextualTasks));
      break;
    case ContextualTasksPanelHost::AnimationStyle::kTransitionFromTab:
      ShowFromTab();
      break;
    case ContextualTasksPanelHost::AnimationStyle::kNoAnimation:
      side_panel_ui->Show(
          SidePanelEntry::Key(SidePanelEntry::Id::kContextualTasks),
          /*open_trigger=*/std::nullopt,
          /*suppress_animations=*/true);
      break;
  }

  if (web_view_) {
    web_view_->RequestContentViewFocus();
  }
}

void ContextualTasksPanelHostDesktop::Close(
    ContextualTasksPanelHost::AnimationStyle animation) {
  auto* side_panel_ui = SidePanelUI::From(browser_window_);
  if (!side_panel_ui) {
    return;
  }

  // `kTransitionFromTab` is only supported for showing the panel.
  CHECK_NE(animation,
           ContextualTasksPanelHost::AnimationStyle::kTransitionFromTab);

  side_panel_ui->Close(
      SidePanelEntryHideReason::kSidePanelClosed,
      /*suppress_animations=*/animation ==
          ContextualTasksPanelHost::AnimationStyle::kNoAnimation);
}

bool ContextualTasksPanelHostDesktop::IsPanelInitialized() {
  return web_view_ != nullptr;
}

bool ContextualTasksPanelHostDesktop::IsPanelOpenForContextualTask() const {
  auto* side_panel_ui = SidePanelUI::From(browser_window_);
  return side_panel_ui &&
         side_panel_ui->IsSidePanelEntryShowing(
             SidePanelEntry::Key(SidePanelEntry::Id::kContextualTasks));
}

bool ContextualTasksPanelHostDesktop::IsPanelSuppressed() const {
  // Report the panel as suppressed while locked so callers keep it closed.
  if (IsInLockedChromeOsFullscreen(browser_window_)) {
    return true;
  }

  auto* side_panel_ui = SidePanelUI::From(browser_window_);
  if (!side_panel_ui || suppressed_for_testing_) {
    return true;
  }
  // If the glic side panel is open, do not override it with the contextual
  // tasks side panel when active tab is changed.
  return side_panel_ui->IsSidePanelEntryShowing(
      SidePanelEntry::Key(SidePanelEntry::Id::kGlic));
}

void ContextualTasksPanelHostDesktop::SetPanelSuppressedForTesting(  // IN-TEST
    bool suppressed) {
  suppressed_for_testing_ = suppressed;
}

content::WebContents* ContextualTasksPanelHostDesktop::GetWebContents() {
  if (!IsPanelInitialized()) {
    return nullptr;
  }
  return web_view_->web_contents();
}

content::WebContents* ContextualTasksPanelHostDesktop::GetToolbarWebContents() {
  if (IsContextualTasksSidePanelRearchitectureEnabled()) {
    if (web_view_ && web_view_->toolbar_web_view()) {
      return web_view_->toolbar_web_view()->GetWebContents();
    }
    return toolbar_web_contents_.get();
  }
  return GetWebContents();
}

void ContextualTasksPanelHostDesktop::SetWebContents(
    content::WebContents* web_contents) {
  if (IsPanelInitialized()) {
    web_view_->SetWebContents(web_contents);
  }
}

void ContextualTasksPanelHostDesktop::SetErrorPageVisible(bool visible) {
  is_error_page_visible_ = visible && GetIsProtectedPageErrorEnabled();
  if (web_view_) {
    web_view_->SetErrorPageVisible(is_error_page_visible_);
  }
}

bool ContextualTasksPanelHostDesktop::IsErrorPageVisible() const {
  if (web_view_) {
    return web_view_->IsErrorPageVisible();
  }
  return is_error_page_visible_;
}

void ContextualTasksPanelHostDesktop::AnnounceAlert(
    const std::u16string& text) {
  if (web_view_) {
    web_view_->AnnounceAlert(text);
  }
}

gfx::Size ContextualTasksPanelHostDesktop::GetContentViewportSize() const {
  if (web_view_ && web_view_->GetWidget() && web_view_->IsDrawn() &&
      web_view_->content_web_view()) {
    const gfx::Size content_size = web_view_->content_web_view()->size();
    if (!content_size.IsEmpty()) {
      return content_size;
    }
  }

  BrowserView* browser_view =
      browser_window_ ? BrowserView::GetBrowserViewForBrowser(browser_window_)
                      : nullptr;
  if (!browser_view) {
    return gfx::Size();
  }

  const SidePanel* side_panel = browser_view->side_panel();
  const int border_width =
      side_panel
          ? std::max(0, side_panel->GetMinimumSize().width() -
                            SidePanelEntry::kSidePanelDefaultContentWidth)
          : 0;
  const int content_width = EstimateSidePanelContentWidth(
      browser_window_, browser_view, border_width);
  const int content_height =
      EstimateSidePanelContentHeight(browser_view, side_panel, border_width);
  if (content_width <= 0 || content_height <= 0) {
    return gfx::Size();
  }
  return gfx::Size(content_width, content_height);
}

void ContextualTasksPanelHostDesktop::OnEntryShown(SidePanelEntry* entry) {
  NotifySurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
}

void ContextualTasksPanelHostDesktop::OnEntryHideCancelled(
    SidePanelEntry* entry) {
  NotifySurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
}

void ContextualTasksPanelHostDesktop::OnEntryHidden(
    SidePanelEntry* entry,
    SidePanelEntryHideReason reason) {
  NotifySurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
}

std::unique_ptr<views::View>
ContextualTasksPanelHostDesktop::CreateSidePanelView(
    SidePanelEntryScope& scope) {
  EnsureWebUiWebContentsCreated();
  std::unique_ptr<ContextualTasksWebView> web_view =
      std::make_unique<ContextualTasksWebView>(browser_window_,
                                               toolbar_web_contents_.get(),
                                               scrim_web_contents_.get());
  web_view->SetPaintToLayer();
  web_view->layer()->SetFillsBoundsOpaquely(false);
  web_view_ = web_view->GetWeakPtr();
  web_view->SetErrorPageVisible(is_error_page_visible_);

  NotifySurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kSystemAction);

  return web_view;
}

void ContextualTasksPanelHostDesktop::NotifySurfaceStateChanged(
    ContextualTasksPanelHost::SurfaceState state,
    ContextualTasksPanelHost::StateChangeReason reason) {
  observers_.Notify(&ContextualTasksPanelHost::Observer::OnSurfaceStateChanged,
                    state, reason);
}

void ContextualTasksPanelHostDesktop::CreateAndRegisterEntry() {
  auto* global_registry = SidePanelRegistry::From(browser_window_);
  CHECK(global_registry);

  if (global_registry->GetEntryForKey(
          SidePanelEntry::Key(SidePanelEntry::Id::kContextualTasks))) {
    return;
  }

  auto entry = std::make_unique<SidePanelEntry>(
      GetContextualTasksSidePanelType(),
      SidePanelEntry::Key(SidePanelEntry::Id::kContextualTasks),
      base::BindRepeating(
          [](base::WeakPtr<ContextualTasksPanelHostDesktop> host,
             SidePanelEntryScope& scope) -> std::unique_ptr<views::View> {
            return host ? host->CreateSidePanelView(scope) : nullptr;
          },
          weak_factory_.GetWeakPtr()),
      base::BindRepeating([]() { return kSidePanelPreferredDefaultWidth; }));
  entry->set_should_show_ephemerally_in_toolbar(false);
  entry->set_should_show_header(false);
  global_registry->Register(std::move(entry));

  // Observe the side panel entry.
  auto* registered_entry = global_registry->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kContextualTasks));
  registered_entry->AddObserver(this);
}

void ContextualTasksPanelHostDesktop::ShowFromTab() {
  auto* side_panel_ui = SidePanelUI::From(browser_window_);
  if (!side_panel_ui) {
    return;
  }

  views::View* content = BrowserElementsViews::From(browser_window_)
                             ->RetrieveView(kActiveContentsWebViewRetrievalId);
  gfx::Rect content_bounds_in_browser_coordinates =
      content->ConvertRectToWidget(content->GetContentsBounds());
  side_panel_ui->ShowFrom(
      SidePanelEntry::Key(SidePanelEntry::Id::kContextualTasks),
      content_bounds_in_browser_coordinates);
}

void ContextualTasksPanelHostDesktop::EnsureWebUiWebContentsCreated() {
  if (!IsContextualTasksSidePanelRearchitectureEnabled() || !browser_window_ ||
      !browser_window_->GetProfile()) {
    return;
  }
  if (!toolbar_web_contents_) {
    content::WebContents::CreateParams toolbar_params(
        browser_window_->GetProfile());
    toolbar_web_contents_ = content::WebContents::Create(toolbar_params);
    webui::SetBrowserWindowInterface(toolbar_web_contents_.get(),
                                     browser_window_);
    ContextualTasksWebView::ConfigureWebContentsBackground(
        toolbar_web_contents_.get(), browser_window_->GetProfile());
    toolbar_web_contents_->GetController().LoadURL(
        GURL(chrome::kChromeUIContextualTasksToolbarURL), content::Referrer(),
        ui::PAGE_TRANSITION_AUTO_TOPLEVEL, std::string());
  }
  if (!scrim_web_contents_) {
    content::WebContents::CreateParams scrim_params(
        browser_window_->GetProfile());
    scrim_web_contents_ = content::WebContents::Create(scrim_params);
    webui::SetBrowserWindowInterface(scrim_web_contents_.get(),
                                     browser_window_);
    ContextualTasksWebView::ConfigureWebContentsBackground(
        scrim_web_contents_.get(), browser_window_->GetProfile());
    scrim_web_contents_->GetController().LoadURL(
        GURL(chrome::kChromeUIContextualTasksGhostLoaderURL),
        content::Referrer(), ui::PAGE_TRANSITION_AUTO_TOPLEVEL, std::string());
  }
}

}  // namespace contextual_tasks
