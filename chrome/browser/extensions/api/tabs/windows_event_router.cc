// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/tabs/windows_event_router.h"

#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/extensions/api/tabs/windows_util.h"
#include "chrome/browser/extensions/extension_service.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/extensions/window_controller.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/extensions/api/tabs.h"
#include "chrome/common/extensions/api/windows.h"
#include "chrome/common/extensions/extension_constants.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/extension_util.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/constants.h"
#include "extensions/common/event_args.h"
#include "extensions/common/mojom/context_type.mojom.h"
#include "extensions/common/mojom/event_dispatcher.mojom.h"

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/browser_process_platform_part.h"
#elif defined(TOOLKIT_VIEWS)
#include "base/location.h"
#include "base/task/sequenced_task_runner.h"
#include "ui/base/base_window.h"
#include "ui/views/widget/widget.h"  // nogncheck
#endif

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

using content::BrowserContext;

namespace extensions {

namespace windows = extensions::api::windows;

namespace {

constexpr char kWindowTypesKey[] = "windowTypes";

bool ControllerVisibleToListener(WindowController* window_controller,
                                 const Extension* extension,
                                 const base::DictValue* listener_filter) {
  if (!window_controller) {
    return false;
  }

  // If there is no filter the visibility is based on the extension.
  const base::ListValue* filter_value = nullptr;
  if (listener_filter) {
    filter_value = listener_filter->FindList(kWindowTypesKey);
  }

  bool allow_dev_tools_windows = !!filter_value;
  if (!window_controller->IsVisibleToTabsAPIForExtension(
          extension, allow_dev_tools_windows)) {
    return false;
  }

  return !filter_value ||
         window_controller->MatchesFilter(
             WindowController::GetFilterFromWindowTypesValues(filter_value));
}

bool WillDispatchWindowEvent(
    WindowController* window_controller,
    BrowserContext* browser_context,
    mojom::ContextType target_context,
    const Extension* extension,
    const base::DictValue* listener_filter,
    std::optional<base::ListValue>& event_args_out,
    mojom::EventFilteringInfoPtr& event_filtering_info_out,
    bool* dispatch_separate_event_out) {
  bool has_filter =
      listener_filter && listener_filter->contains(kWindowTypesKey);
  bool allow_dev_tools_windows = has_filter;
  if (!window_controller->IsVisibleToTabsAPIForExtension(
          extension, allow_dev_tools_windows)) {
    return false;
  }

  if (dispatch_separate_event_out) {
    *dispatch_separate_event_out = false;
  }
  event_filtering_info_out = mojom::EventFilteringInfo::New();
  // Only set the window type if the listener has set a filter.
  // Otherwise we set the window visibility relative to the extension.
  if (has_filter) {
    event_filtering_info_out->window_type =
        window_controller->GetWindowTypeText();
  } else {
    event_filtering_info_out->window_exposed_by_default = true;
  }
  return true;
}

bool WillDispatchWindowFocusedEvent(
    WindowController* window_controller,
    BrowserContext* browser_context,
    mojom::ContextType target_context,
    const Extension* extension,
    const base::DictValue* listener_filter,
    std::optional<base::ListValue>& event_args_out,
    mojom::EventFilteringInfoPtr& event_filtering_info_out,
    bool* dispatch_separate_event_out) {
  int window_id = extension_misc::kUnknownWindowId;
  Profile* new_active_context = nullptr;
  bool has_filter =
      listener_filter && listener_filter->contains(kWindowTypesKey);

  // We might not have a window controller if the focus moves away
  // from chromium's windows.
  if (window_controller) {
    window_id = window_controller->GetWindowId();
    new_active_context = window_controller->profile();
  }

  if (dispatch_separate_event_out) {
    *dispatch_separate_event_out = false;
  }
  event_filtering_info_out = mojom::EventFilteringInfo::New();
  // Only set the window type if the listener has set a filter,
  // otherwise set the visibility to true (if the window is not
  // supposed to be visible by the extension, we will clear out the
  // window id later).
  if (has_filter) {
    event_filtering_info_out->window_type =
        window_controller ? window_controller->GetWindowTypeText()
                          : api::tabs::ToString(api::tabs::WindowType::kNormal);
  } else {
    event_filtering_info_out->window_exposed_by_default = true;
  }

  // When switching between windows in the default and incognito profiles,
  // dispatch WINDOW_ID_NONE to extensions whose profile lost focus that
  // can't see the new focused window across the incognito boundary.
  // See crbug.com/40409084.
  bool cant_cross_incognito =
      new_active_context && new_active_context != browser_context &&
      !util::CanCrossIncognito(extension, browser_context);
  // If the window is not visible by the listener, we also need to
  // clear out the window id from the event.
  bool visible_to_listener = ControllerVisibleToListener(
      window_controller, extension, listener_filter);

  event_args_out.emplace();
  if (cant_cross_incognito || !visible_to_listener) {
    event_args_out->Append(extension_misc::kUnknownWindowId);
  } else {
    event_args_out->Append(window_id);
  }
  return true;
}

bool ShouldDispatchWindowEvent(Profile* profile,
                               WindowController* window_controller) {
  return profile->IsSameOrParent(window_controller->profile()) &&
         window_controller->IsVisibleToTabsAPIForExtension(
             /*extension=*/nullptr, /*include_dev_tools_windows=*/true);
}

}  // namespace

WindowsEventRouter::WindowsEventRouter(Profile* profile)
    : profile_(profile),
#if BUILDFLAG(ENABLE_PLATFORM_APPS)
      app_window_helper_(
          profile_,
          base::BindRepeating(&WindowsEventRouter::OnActiveWindowChanged,
                              base::Unretained(this))),
#endif
      focused_window_id_(extension_misc::kUnknownWindowId) {
  CHECK(!profile->IsOffTheRecord(), base::NotFatalUntil::M161);

  observed_controller_list_.Observe(WindowControllerList::GetInstance());
  // Needed for when no suitable window can be passed to an extension as the
  // currently focused window. On Mac (even in a toolkit-views build) always
  // rely on the notification sent by AppControllerMac after AppKit sends
  // NSWindowDidBecomeKeyNotification and there is no [NSApp keyWindow]. This
  // allows windows not created by toolkit-views to be tracked. On other
  // toolkit-views platforms, OnActiveWindowChanged() subscribes to tree
  // activation changes on the currently focused widget instead.
#if BUILDFLAG(IS_MAC)
  observed_key_window_notifier_.Observe(
      &g_browser_process->platform_part()->key_window_notifier());
#elif defined(TOOLKIT_VIEWS)
  // See comment above.
#elif BUILDFLAG(IS_ANDROID)
  // TODO(https://crbug.com/424857039): Add focus support.
#else
#error Unsupported
#endif
}

WindowsEventRouter::~WindowsEventRouter() = default;

void WindowsEventRouter::OnWindowControllerAdded(
    WindowController* window_controller) {
  if (!HasEventListener(windows::OnCreated::kEventName) ||
      !ShouldDispatchWindowEvent(profile_, window_controller)) {
    return;
  }

  auto args = base::MakeRefCounted<EventArgs>();
  // Since we don't populate tab info here, the context type doesn't matter.
  constexpr WindowController::PopulateTabBehavior populate_behavior =
      WindowController::kDontPopulateTabs;
  constexpr mojom::ContextType context_type = mojom::ContextType::kUnspecified;
  args->data.Append(window_controller->CreateWindowValueForExtension(
      nullptr, populate_behavior, context_type));
  DispatchEvent(events::WINDOWS_ON_CREATED, windows::OnCreated::kEventName,
                window_controller, std::move(args));
}

void WindowsEventRouter::OnWindowControllerRemoved(
    WindowController* window_controller) {
#if defined(TOOLKIT_VIEWS) && !BUILDFLAG(IS_MAC)
  // Widget suppresses tree-activation notifications once closing starts, so
  // schedule a focus-loss check if the focused window itself is removed.
  if (profile_->IsSameOrParent(window_controller->profile()) &&
      focused_window_id_ == window_controller->GetWindowId()) {
    focused_widget_tree_active_subscription_ = {};
    focused_widget_.reset();
    ScheduleClearFocusedWindow();
  }
#endif

  if (!HasEventListener(windows::OnRemoved::kEventName) ||
      !ShouldDispatchWindowEvent(profile_, window_controller)) {
    return;
  }

  int window_id = window_controller->GetWindowId();
  auto args = base::MakeRefCounted<EventArgs>();
  args->data.Append(window_id);
  DispatchEvent(events::WINDOWS_ON_REMOVED, windows::OnRemoved::kEventName,
                window_controller, std::move(args));
}

void WindowsEventRouter::OnWindowBoundsChanged(
    WindowController* window_controller) {
  if (!HasEventListener(windows::OnBoundsChanged::kEventName) ||
      !ShouldDispatchWindowEvent(profile_, window_controller)) {
    return;
  }

  auto args = base::MakeRefCounted<EventArgs>();
  // Since we don't populate tab info here, the context type doesn't matter.
  constexpr WindowController::PopulateTabBehavior populate_behavior =
      WindowController::kDontPopulateTabs;
  constexpr mojom::ContextType context_type = mojom::ContextType::kUnspecified;
  args->data.Append(window_controller->CreateWindowValueForExtension(
      nullptr, populate_behavior, context_type));
  DispatchEvent(events::WINDOWS_ON_BOUNDS_CHANGED,
                windows::OnBoundsChanged::kEventName, window_controller,
                std::move(args));
}

void WindowsEventRouter::OnWindowFocusChanged(
    WindowController* window_controller,
    bool has_focus) {
  if (!has_focus) {
    // Ignore focus loss unless `window_controller` is the currently focused
    // window in this profile. `WindowControllerList` is global across profiles
    // and deactivation can arrive after another window has already activated.
    if (!window_controller ||
        !profile_->IsSameOrParent(window_controller->profile()) ||
        focused_window_id_ != window_controller->GetWindowId()) {
      return;
    }
    OnActiveWindowChanged(nullptr);
    return;
  }
  OnActiveWindowChanged(window_controller);
}

#if defined(TOOLKIT_VIEWS) && !BUILDFLAG(IS_MAC)
void WindowsEventRouter::OnFocusedWidgetTreeActiveChanged() {
  if (focused_widget_ && focused_widget_->IsTreeActive()) {
    clear_focused_window_callback_.Cancel();
    return;
  }

  ScheduleClearFocusedWindow();
}

void WindowsEventRouter::ScheduleClearFocusedWindow() {
  if (!clear_focused_window_callback_.IsCancelled()) {
    return;
  }

  // Defer clearing `focused_window_id_` to the next task so synchronous focus
  // handoffs to another Chrome window or a child widget (see
  // crbug.com/592773288) can cancel it instead of emitting a transient
  // WINDOW_ID_NONE.
  clear_focused_window_callback_.Reset(
      base::BindOnce(&WindowsEventRouter::ClearFocusedWindowIfInactive,
                     base::Unretained(this)));
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, clear_focused_window_callback_.callback());
}

void WindowsEventRouter::ClearFocusedWindowIfInactive() {
  // OnActiveWindowChanged() cancels this callback before updating
  // `focused_window_id_`, and OnFocusedWidgetTreeActiveChanged() cancels it
  // when tree activation returns; re-check defensively in case the widget
  // recovered before notifying.
  if (focused_widget_ && focused_widget_->IsTreeActive()) {
    return;
  }
  OnActiveWindowChanged(nullptr);
}
#endif

#if BUILDFLAG(IS_MAC)
void WindowsEventRouter::OnNoKeyWindow() {
  OnActiveWindowChanged(nullptr);
}
#endif

void WindowsEventRouter::OnActiveWindowChanged(
    WindowController* window_controller) {
  int window_id = extension_misc::kUnknownWindowId;
  if (window_controller &&
      profile_->IsSameOrParent(window_controller->profile())) {
    window_id = window_controller->GetWindowId();
  }

#if defined(TOOLKIT_VIEWS) && !BUILDFLAG(IS_MAC)
  clear_focused_window_callback_.Cancel();
#endif

  if (focused_window_id_ == window_id) {
    return;
  }

  focused_window_id_ = window_id;

#if defined(TOOLKIT_VIEWS) && !BUILDFLAG(IS_MAC)
  focused_widget_tree_active_subscription_ = {};
  focused_widget_.reset();
  if (window_id != extension_misc::kUnknownWindowId) {
    if (ui::BaseWindow* base_window = window_controller->window()) {
      if (views::Widget* widget = views::Widget::GetWidgetForNativeWindow(
              base_window->GetNativeWindow())) {
        focused_widget_ = widget->GetWeakPtr();
        focused_widget_tree_active_subscription_ =
            widget->RegisterTreeActiveChangedCallback(base::BindRepeating(
                &WindowsEventRouter::OnFocusedWidgetTreeActiveChanged,
                base::Unretained(this)));
      }
    }
  }
#endif

  if (!HasEventListener(windows::OnFocusChanged::kEventName)) {
    return;
  }

  std::unique_ptr<Event> event =
      std::make_unique<Event>(events::WINDOWS_ON_FOCUS_CHANGED,
                              windows::OnFocusChanged::kEventName, nullptr);
  event->will_dispatch_callback =
      base::BindRepeating(&WillDispatchWindowFocusedEvent, window_controller);
  EventRouter::Get(profile_)->BroadcastEvent(std::move(event));
}

void WindowsEventRouter::DispatchEvent(events::HistogramValue histogram_value,
                                       const std::string& event_name,
                                       WindowController* window_controller,
                                       scoped_refptr<const EventArgs> args) {
  auto event =
      std::make_unique<Event>(histogram_value, event_name, std::move(args),
                              window_controller->profile());
  event->will_dispatch_callback =
      base::BindRepeating(&WillDispatchWindowEvent, window_controller);
  EventRouter::Get(profile_)->BroadcastEvent(std::move(event));
}

bool WindowsEventRouter::HasEventListener(const std::string& event_name) {
  return EventRouter::Get(profile_)->HasEventListener(event_name);
}

}  // namespace extensions
