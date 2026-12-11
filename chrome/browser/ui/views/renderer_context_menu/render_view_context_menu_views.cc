// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/renderer_context_menu/render_view_context_menu_views.h"

#include <optional>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_multi_source_observation.h"
#include "base/scoped_observation.h"
#include "base/task/current_thread.h"
#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/side_panel/side_panel_coordinator.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "components/lens/buildflags.h"
#include "components/permissions/permission_prompt_observer.h"
#include "components/permissions/permission_request_manager.h"
#include "components/prefs/pref_service.h"
#include "components/renderer_context_menu/views/toolkit_delegate_views.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/permission_controller_delegate.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/blink/public/common/context_menu_data/context_menu_data.h"
#include "ui/aura/client/screen_position_client.h"
#include "ui/aura/window.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/command.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/menu_source_type.mojom-forward.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/views/controls/menu/menu_host.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/submenu_view.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

using content::WebContents;

class RenderViewContextMenuViews::SubmenuViewObserver
    : public views::ViewObserver,
      public views::WidgetObserver,
      public permissions::PermissionRequestManager::Observer,
      public permissions::PermissionPromptObserver::Observer,
      public content::WebContentsObserver {
 public:
  // `parent` must be non-null and outlive this observer.
  SubmenuViewObserver(RenderViewContextMenuViews* parent,
                      views::SubmenuView* submenu_view,
                      WebContents* web_contents)
      : parent_(CHECK_DEREF(parent)), root_submenu_view_(submenu_view) {
    ObserveSubmenuTree(submenu_view, /*check_intersection=*/false);
    if (auto* widget = root_submenu_view_->host()) {
      root_widget_ = widget;
    }
    if (web_contents) {
      WebContents* outermost = web_contents->GetOutermostWebContents();
      Observe(outermost);
      if (auto* permission_request_manager =
              permissions::PermissionRequestManager::FromWebContents(
                  outermost)) {
        permission_request_manager_observation_.Observe(
            permission_request_manager);
      }
      permissions::PermissionPromptObserver::CreateForWebContents(outermost);
      if (auto* prompt_observer =
              permissions::PermissionPromptObserver::FromWebContents(
                  outermost)) {
        permission_prompt_observation_.Observe(prompt_observer);
      }
    }
  }

  SubmenuViewObserver(const SubmenuViewObserver&) = delete;
  SubmenuViewObserver& operator=(const SubmenuViewObserver&) = delete;

  ~SubmenuViewObserver() override = default;

  // ViewObserver:
  void OnChildViewAdded(views::View* observed_view,
                        views::View* child) override {
    if (auto* item = views::AsViewClass<views::MenuItemView>(child);
        item && item->HasSubmenu()) {
      ObserveSubmenuTree(item->GetSubmenu(), /*check_intersection=*/true);
    }
  }

  void OnViewIsDeleting(views::View* observed_view) override {
    submenu_view_observations_.RemoveObservation(observed_view);
    std::erase(submenu_views_, observed_view);
    if (observed_view == root_submenu_view_) {
      // The root submenu view is being deleted, make sure the parent no longer
      // observes it.
      root_submenu_view_ = nullptr;
      parent_->OnSubmenuClosed();
      return;
    }
  }

  void OnViewBoundsChanged(views::View* observed_view) override {
    auto* submenu = views::AsViewClass<views::SubmenuView>(observed_view);
    CHECK(submenu);
    // Check to make sure the host exists. The SubmenuView can drop the
    // reference to the host.
    if (auto* host = submenu->host()) {
      const gfx::Rect bounds = host->GetWindowBoundsInScreen();
      if (submenu == root_submenu_view_) {
        parent_->OnSubmenuViewBoundsChanged(bounds);
      } else if (submenu->IsShowing() &&
                 parent_->IntersectsPermissionPrompt(bounds)) {
        parent_->PostCancel();
      }
    }
  }

  void OnViewAddedToWidget(views::View* observed_view) override {
    auto* submenu = views::AsViewClass<views::SubmenuView>(observed_view);
    CHECK(submenu);
    auto* widget = submenu->host();
    if (!widget) {
      return;
    }
    if (submenu == root_submenu_view_) {
      root_widget_ = widget;
    }
    if (!submenu_widget_observations_.IsObservingSource(widget)) {
      submenu_widget_observations_.AddObservation(widget);
    }
    if (parent_->IntersectsPermissionPrompt(
            widget->GetWindowBoundsInScreen())) {
      parent_->PostCancel();
    }
  }

  // WidgetObserver:
  void OnWidgetBoundsChanged(views::Widget* widget,
                             const gfx::Rect& new_bounds_in_screen) override {
    // The SubmenuView can drop its reference to the host widget before the
    // asynchronous widget destruction starts.
    if (root_submenu_view_ && root_submenu_view_->host() == widget) {
      parent_->OnSubmenuViewBoundsChanged(new_bounds_in_screen);
      return;
    }
    for (views::SubmenuView* submenu : submenu_views_) {
      if (submenu->host() == widget) {
        if (submenu->IsShowing() &&
            parent_->IntersectsPermissionPrompt(new_bounds_in_screen)) {
          parent_->PostCancel();
        }
        return;
      }
    }
  }

  void OnWidgetVisibilityChanged(views::Widget* widget, bool visible) override {
    if (!visible) {
      return;
    }
    for (views::SubmenuView* submenu : submenu_views_) {
      if (submenu->host() == widget) {
        if (parent_->IntersectsPermissionPrompt(
                widget->GetWindowBoundsInScreen())) {
          parent_->PostCancel();
        }
        return;
      }
    }
  }

  void OnWidgetDestroying(views::Widget* widget) override {
    submenu_widget_observations_.RemoveObservation(widget);
    if (widget == root_widget_) {
      // The root widget is being closed, make sure the parent no longer
      // observes it. Note that the SubmenuView may already have dropped the
      // reference to the host widget before this is called.
      root_widget_ = nullptr;
      parent_->OnSubmenuClosed();
      return;
    }
  }

  // permissions::PermissionRequestManager::Observer:
  void OnTabActiveChanged(bool is_active) override {
    if (!is_active) {
      // NOTE: Cancel() may synchronously destroy `this`.
      parent_->Cancel();
    }
  }

  void OnPromptAdded() override { CheckOpenMenusAgainstPermissionPrompt(); }

  void OnPermissionRequestManagerDestructed() override {
    permission_request_manager_observation_.Reset();
  }

  // permissions::PermissionPromptObserver::Observer:
  void OnPermissionPromptChanged(bool is_showing,
                                 const gfx::Size& prompt_size) override {
    if (is_showing) {
      CheckOpenMenusAgainstPermissionPrompt();
    }
  }

  // content::WebContentsObserver:
  void WebContentsDestroyed() override {
    permission_prompt_observation_.Reset();
    permission_request_manager_observation_.Reset();
  }

 private:
  void CheckOpenMenusAgainstPermissionPrompt() {
    for (views::SubmenuView* submenu : submenu_views_) {
      if (submenu->IsShowing() &&
          parent_->IntersectsPermissionPrompt(
              submenu->host()->GetWindowBoundsInScreen())) {
        // NOTE: Cancel() may synchronously destroy `this`.
        parent_->Cancel();
        return;
      }
    }
  }

  void ObserveSubmenuTree(views::SubmenuView* submenu,
                          bool check_intersection) {
    if (!submenu || submenu_view_observations_.IsObservingSource(submenu)) {
      return;
    }
    submenu_views_.push_back(submenu);
    submenu_view_observations_.AddObservation(submenu);
    if (auto* widget = submenu->host()) {
      if (!submenu_widget_observations_.IsObservingSource(widget)) {
        submenu_widget_observations_.AddObservation(widget);
      }
      if (check_intersection && submenu->IsShowing() &&
          parent_->IntersectsPermissionPrompt(
              widget->GetWindowBoundsInScreen())) {
        parent_->PostCancel();
      }
    }
    for (views::MenuItemView* item : submenu->GetMenuItems()) {
      if (item->HasSubmenu()) {
        ObserveSubmenuTree(item->GetSubmenu(), check_intersection);
      }
    }
  }

  const raw_ref<RenderViewContextMenuViews> parent_;
  raw_ptr<views::SubmenuView> root_submenu_view_;
  raw_ptr<views::Widget> root_widget_ = nullptr;
  std::vector<raw_ptr<views::SubmenuView>> submenu_views_;
  base::ScopedMultiSourceObservation<views::View, views::ViewObserver>
      submenu_view_observations_{this};
  base::ScopedMultiSourceObservation<views::Widget, views::WidgetObserver>
      submenu_widget_observations_{this};
  base::ScopedObservation<permissions::PermissionRequestManager,
                          permissions::PermissionRequestManager::Observer>
      permission_request_manager_observation_{this};
  base::ScopedObservation<permissions::PermissionPromptObserver,
                          permissions::PermissionPromptObserver::Observer>
      permission_prompt_observation_{this};
};

////////////////////////////////////////////////////////////////////////////////
// RenderViewContextMenuViews, public:

RenderViewContextMenuViews::RenderViewContextMenuViews(
    content::RenderFrameHost& render_frame_host,
    const content::ContextMenuParams& params,
    bool is_paste_enabled,
    bool is_paste_and_match_style_enabled)
    : RenderViewContextMenu(render_frame_host,
                            params,
                            is_paste_enabled,
                            is_paste_and_match_style_enabled),
      bidi_submenu_model_(this),
      web_contents_(source_web_contents_ ? source_web_contents_->GetWeakPtr()
                                         : nullptr) {
  set_toolkit_delegate(std::make_unique<ToolkitDelegateViews>());
}

RenderViewContextMenuViews::~RenderViewContextMenuViews() = default;

// static
std::unique_ptr<RenderViewContextMenuViews> RenderViewContextMenuViews::Create(
    content::RenderFrameHost& render_frame_host,
    const content::ContextMenuParams& params,
    bool is_paste_enabled,
    bool is_paste_and_match_style_enabled) {
  // Protected ctor.
  return base::WrapUnique(new RenderViewContextMenuViews(
      render_frame_host, params, is_paste_enabled,
      is_paste_and_match_style_enabled));
}

void RenderViewContextMenuViews::RunMenuAt(views::Widget* parent,
                                           const gfx::Point& point,
                                           ui::mojom::MenuSourceType type) {
  static_cast<ToolkitDelegateViews*>(toolkit_delegate())
      ->RunMenuAt(parent, point, type);
}

////////////////////////////////////////////////////////////////////////////////
// RenderViewContextMenuViews, protected:

bool RenderViewContextMenuViews::GetAcceleratorForCommandId(
    int command_id,
    ui::Accelerator* accel) const {
  // There are no formally defined accelerators we can query so we assume
  // that Ctrl+C, Ctrl+V, Ctrl+X, Ctrl-A, etc do what they normally do.
  switch (command_id) {
    case IDC_BACK:
      *accel = ui::Accelerator(ui::VKEY_LEFT, ui::EF_ALT_DOWN);
      return true;

    case IDC_CONTENT_CONTEXT_UNDO:
      *accel = ui::Accelerator(ui::VKEY_Z, ui::EF_CONTROL_DOWN);
      return true;

    case IDC_CONTENT_CONTEXT_REDO:
      // TODO(jcampan): should it be Ctrl-Y?
      *accel =
          ui::Accelerator(ui::VKEY_Z, ui::EF_SHIFT_DOWN | ui::EF_CONTROL_DOWN);
      return true;

    case IDC_CONTENT_CONTEXT_CUT:
      *accel = ui::Accelerator(ui::VKEY_X, ui::EF_CONTROL_DOWN);
      return true;

    case IDC_CONTENT_CONTEXT_COPY:
      *accel = ui::Accelerator(ui::VKEY_C, ui::EF_CONTROL_DOWN);
      return true;

    case IDC_CONTENT_CONTEXT_PASTE:
      *accel = ui::Accelerator(ui::VKEY_V, ui::EF_CONTROL_DOWN);
      return true;

    case IDC_CONTENT_CONTEXT_PASTE_AND_MATCH_STYLE:
      *accel =
          ui::Accelerator(ui::VKEY_V, ui::EF_SHIFT_DOWN | ui::EF_CONTROL_DOWN);
      return true;

    case IDC_CONTENT_CONTEXT_SELECTALL:
      *accel = ui::Accelerator(ui::VKEY_A, ui::EF_CONTROL_DOWN);
      return true;

    case IDC_CONTENT_CONTEXT_ROTATECCW:
      *accel = ui::Accelerator(ui::VKEY_OEM_4, ui::EF_CONTROL_DOWN);
      return true;

    case IDC_CONTENT_CONTEXT_ROTATECW:
      *accel = ui::Accelerator(ui::VKEY_OEM_6, ui::EF_CONTROL_DOWN);
      return true;

    case IDC_FORWARD:
      *accel = ui::Accelerator(ui::VKEY_RIGHT, ui::EF_ALT_DOWN);
      return true;

    case IDC_PRINT:
      *accel = ui::Accelerator(ui::VKEY_P, ui::EF_CONTROL_DOWN);
      return true;

    case IDC_RELOAD:
      *accel = ui::Accelerator(ui::VKEY_R, ui::EF_CONTROL_DOWN);
      return true;

    case IDC_CONTENT_CONTEXT_SAVEPLUGINAS:
    case IDC_SAVE_PAGE:
      *accel = ui::Accelerator(ui::VKEY_S, ui::EF_CONTROL_DOWN);
      return true;

    case IDC_CONTENT_CONTEXT_EXIT_FULLSCREEN: {
      // Esc only works in HTML5 (site-triggered) fullscreen.
      if (IsHTML5Fullscreen()) {
        // Per UX design feedback, do not show an accelerator when press and
        // hold is required to exit fullscreen.
        if (IsPressAndHoldEscRequiredToExitFullscreen()) {
          return false;
        }

        *accel = ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE);
        return true;
      }

#if BUILDFLAG(IS_CHROMEOS)
      // Chromebooks typically do not have an F11 key, so do not show an
      // accelerator here.
      return false;
#else
      // User-triggered fullscreen. Show the shortcut for toggling fullscreen
      // (i.e., F11).
      ui::AcceleratorProvider* accelerator_provider =
          GetBrowserAcceleratorProvider();
      if (!accelerator_provider) {
        return false;
      }

      return accelerator_provider->GetAcceleratorForCommandId(IDC_FULLSCREEN,
                                                              accel);
#endif
    }

    case IDC_VIEW_SOURCE:
      *accel = ui::Accelerator(ui::VKEY_U, ui::EF_CONTROL_DOWN);
      return true;

    case IDC_CONTENT_CONTEXT_OPEN_IN_READING_MODE: {
      ui::AcceleratorProvider* accelerator_provider =
          GetBrowserAcceleratorProvider();
      if (!accelerator_provider) {
        return false;
      }
      // Reading mode uses different command IDs for different ways of opening
      // it, so adjust to use the command ID for the keyboard shortcut to grab
      // the proper accelerator.
      return accelerator_provider->GetAcceleratorForCommandId(
          IDC_SHOW_READING_MODE_KEYBOARD, accel);
    }

    case IDC_CONTENT_CONTEXT_DICTATION: {
      if (!GetProfile()->GetPrefs()->GetBoolean(
              prefs::kPrefDictationOnboardingCompleted)) {
        return false;
      }

      const std::string& pref_shortcut =
          GetProfile()->GetPrefs()->GetString(prefs::kVoiceTypingHotkey);
      if (pref_shortcut.empty()) {
        return false;
      }
      *accel = ui::Command::StringToAccelerator(pref_shortcut);
      return !accel->IsEmpty();
    }

    case IDC_CONTENT_CONTEXT_EMOJI:
#if BUILDFLAG(IS_WIN)
      *accel = ui::Accelerator(ui::VKEY_OEM_PERIOD, ui::EF_COMMAND_DOWN);
      return true;
#elif BUILDFLAG(IS_MAC)
      *accel = ui::Accelerator(ui::VKEY_SPACE,
                               ui::EF_COMMAND_DOWN | ui::EF_CONTROL_DOWN);
      return true;
#elif BUILDFLAG(IS_CHROMEOS)
      *accel = ui::Accelerator(ui::VKEY_SPACE,
                               ui::EF_SHIFT_DOWN | ui::EF_COMMAND_DOWN);
      return true;
#else
      return false;
#endif

    default:
      return false;
  }
}

void RenderViewContextMenuViews::ExecuteCommand(int command_id,
                                                int event_flags) {
  switch (command_id) {
    case IDC_WRITING_DIRECTION_DEFAULT:
    case IDC_WRITING_DIRECTION_RTL:
    case IDC_WRITING_DIRECTION_LTR: {
      // Note: we get the local render frame host so that the writing mode
      // settings changes apply to the correct frame. See crbug.com/40149229
      // for a description of what happens if we use the outermost frame.
      content::RenderFrameHost* rfh = GetRenderFrameHost();
      // It's possible that the frame drops out from under us or loses focus
      // while the context menu is open. In this case, we'll not perform the
      // action, but still record metrics.
      if (rfh && CanSendEditCommandToSourceFrame()) {
        base::i18n::TextDirection direction =
            base::i18n::TextDirection::UNKNOWN_DIRECTION;
        if (command_id == IDC_WRITING_DIRECTION_RTL) {
          direction = base::i18n::RIGHT_TO_LEFT;
        } else if (command_id == IDC_WRITING_DIRECTION_LTR) {
          direction = base::i18n::LEFT_TO_RIGHT;
        }
        rfh->GetRenderWidgetHost()->UpdateTextDirection(direction);
        rfh->GetRenderWidgetHost()->NotifyTextDirection();
      }
      RenderViewContextMenu::RecordUsedItem(command_id);
      break;
    }

    default:
      RenderViewContextMenu::ExecuteCommand(command_id, event_flags);
      break;
  }
}

bool RenderViewContextMenuViews::IsCommandIdChecked(int command_id) const {
  switch (command_id) {
    case IDC_WRITING_DIRECTION_DEFAULT:
      return (params_.writing_direction_default &
              blink::ContextMenuData::kCheckableMenuItemChecked) != 0;
    case IDC_WRITING_DIRECTION_RTL:
      return (params_.writing_direction_right_to_left &
              blink::ContextMenuData::kCheckableMenuItemChecked) != 0;
    case IDC_WRITING_DIRECTION_LTR:
      return (params_.writing_direction_left_to_right &
              blink::ContextMenuData::kCheckableMenuItemChecked) != 0;

    default:
      return RenderViewContextMenu::IsCommandIdChecked(command_id);
  }
}

bool RenderViewContextMenuViews::IsCommandIdEnabled(int command_id) const {
  switch (command_id) {
    case IDC_WRITING_DIRECTION_MENU:
      return true;
    case IDC_WRITING_DIRECTION_DEFAULT:  // Provided to match OS defaults.
      return params_.writing_direction_default &
             blink::ContextMenuData::kCheckableMenuItemEnabled;
    case IDC_WRITING_DIRECTION_RTL:
      return params_.writing_direction_right_to_left &
             blink::ContextMenuData::kCheckableMenuItemEnabled;
    case IDC_WRITING_DIRECTION_LTR:
      return params_.writing_direction_left_to_right &
             blink::ContextMenuData::kCheckableMenuItemEnabled;

    default:
      return RenderViewContextMenu::IsCommandIdEnabled(command_id);
  }
}

ui::AcceleratorProvider*
RenderViewContextMenuViews::GetBrowserAcceleratorProvider() const {
  BrowserWindowInterface* browser = GetBrowser();
  if (!browser) {
    return nullptr;
  }

  return BrowserView::GetBrowserViewForBrowser(browser);
}

void RenderViewContextMenuViews::AppendPlatformEditableItems() {
  bidi_submenu_model_.AddCheckItem(
      IDC_WRITING_DIRECTION_DEFAULT,
      l10n_util::GetStringUTF16(IDS_CONTENT_CONTEXT_WRITING_DIRECTION_DEFAULT));
  bidi_submenu_model_.AddCheckItem(
      IDC_WRITING_DIRECTION_LTR,
      l10n_util::GetStringUTF16(IDS_CONTENT_CONTEXT_WRITING_DIRECTION_LTR));
  bidi_submenu_model_.AddCheckItem(
      IDC_WRITING_DIRECTION_RTL,
      l10n_util::GetStringUTF16(IDS_CONTENT_CONTEXT_WRITING_DIRECTION_RTL));

  menu_model_.AddSubMenu(
      IDC_WRITING_DIRECTION_MENU,
      l10n_util::GetStringUTF16(IDS_CONTENT_CONTEXT_WRITING_DIRECTION_MENU),
      &bidi_submenu_model_);
}

void RenderViewContextMenuViews::Show() {
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(switches::kKioskMode)) {
    return;
  }

  // Menus need a Widget to work. If we're not the active tab we won't
  // necessarily be in a widget.
  views::Widget* top_level_widget = GetTopLevelWidget();
  if (!top_level_widget) {
    return;
  }

  // Don't show empty menus.
  if (menu_model().GetItemCount() == 0) {
    return;
  }

  // Convert from target window coordinates to root window coordinates.
  gfx::Point screen_point(params().x, params().y);
  aura::Window* target_window = GetActiveNativeView();
  aura::Window* root_window = target_window->GetRootWindow();
  aura::client::ScreenPositionClient* screen_position_client =
      aura::client::GetScreenPositionClient(root_window);
  if (screen_position_client) {
    screen_position_client->ConvertPointToScreen(target_window, &screen_point);
  }
  if (IntersectsPermissionPrompt(gfx::Rect(screen_point, gfx::Size(1, 1)))) {
    if (web_contents_) {
      web_contents_->NotifyContextMenuClosed(params_.link_followed);
    }
    return;
  }
  // Enable recursive tasks on the message loop so we can get updates while
  // the context menu is being displayed.
  base::CurrentThread::ScopedAllowApplicationTasksInNativeNestedLoop allow;
  // Showing the menu can synchronously trigger touch/gesture cancellation or
  // focus changes that close the owning window and destroy the WebContents (and
  // therefore `this`). Bail out if `this` was destroyed during `RunMenuAt()`.
  base::WeakPtr<RenderViewContextMenuViews> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  RunMenuAt(top_level_widget, screen_point, params().source_type);
  if (!weak_this) {
    return;
  }

  auto* submenu_view = static_cast<ToolkitDelegateViews*>(toolkit_delegate())
                           ->menu_view()
                           ->GetSubmenu();
  if (submenu_view) {
    if (submenu_view->host()) {
      const gfx::Rect menu_bounds =
          submenu_view->host()->GetWindowBoundsInScreen();
      if (IntersectsPermissionPrompt(menu_bounds)) {
        Cancel();
        return;
      }
      for (auto& observer : observers_) {
        observer.OnContextMenuShown(params_, menu_bounds);
      }
    }

    WebContents* web_contents =
        WebContents::FromRenderFrameHost(GetRenderFrameHost());
    if (!web_contents) {
      web_contents = web_contents_.get();
    }
    submenu_view_observer_ =
        std::make_unique<SubmenuViewObserver>(this, submenu_view, web_contents);
  }
}

views::Widget* RenderViewContextMenuViews::GetTopLevelWidget() {
  return views::Widget::GetTopLevelWidgetForNativeView(GetActiveNativeView());
}

aura::Window* RenderViewContextMenuViews::GetActiveNativeView() {
  WebContents* web_contents =
      WebContents::FromRenderFrameHost(GetRenderFrameHost());
  if (!web_contents) {
    LOG(ERROR) << "RenderViewContextMenuViews::Show, couldn't find WebContents";
    return nullptr;
  }
  return web_contents->GetNativeView();
}

bool RenderViewContextMenuViews::IntersectsPermissionPrompt(
    const gfx::Rect& bounds_in_screen) const {
  WebContents* web_contents =
      WebContents::FromRenderFrameHost(GetRenderFrameHost());
  if (!web_contents) {
    web_contents = web_contents_.get();
  }
  if (!web_contents) {
    // Fail closed if the WebContents can no longer be resolved.
    return true;
  }
  WebContents* outermost_web_contents = web_contents->GetOutermostWebContents();
  content::PermissionControllerDelegate* delegate =
      outermost_web_contents->GetBrowserContext()
          ->GetPermissionControllerDelegate();
  if (!delegate) {
    return false;
  }
  std::optional<gfx::Rect> exclusion_area_bounds =
      delegate->GetExclusionAreaBoundsInScreen(outermost_web_contents);
  return exclusion_area_bounds &&
         exclusion_area_bounds->Intersects(bounds_in_screen);
}

void RenderViewContextMenuViews::PostCancel() {
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&RenderViewContextMenuViews::Cancel,
                                weak_ptr_factory_.GetWeakPtr()));
}

void RenderViewContextMenuViews::OnSubmenuViewBoundsChanged(
    const gfx::Rect& new_bounds_in_screen) {
  if (IntersectsPermissionPrompt(new_bounds_in_screen)) {
    PostCancel();
    return;
  }
  for (auto& observer : observers_) {
    observer.OnContextMenuViewBoundsChanged(new_bounds_in_screen);
  }
}

void RenderViewContextMenuViews::OnSubmenuClosed() {
  submenu_view_observer_.reset();
}
