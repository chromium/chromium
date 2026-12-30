// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_TABS_WINDOWS_EVENT_ROUTER_H_
#define CHROME_BROWSER_EXTENSIONS_API_TABS_WINDOWS_EVENT_ROUTER_H_

#include <memory>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/scoped_observation.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/window_controller_list.h"
#include "chrome/browser/extensions/window_controller_list_observer.h"
#include "extensions/browser/extension_event_histogram_value.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/event_args.h"

#if BUILDFLAG(ENABLE_PLATFORM_APPS)
#include "chrome/browser/extensions/api/tabs/app_window_helper.h"
#endif

#if defined(TOOLKIT_VIEWS) && !BUILDFLAG(IS_MAC)
#include "base/callback_list.h"
#include "base/cancelable_callback.h"
#include "base/memory/weak_ptr.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/mac/key_window_notifier.h"
#endif

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

class Profile;

#if defined(TOOLKIT_VIEWS) && !BUILDFLAG(IS_MAC)
namespace views {
class Widget;
}  // namespace views
#endif

namespace extensions {

// The WindowsEventRouter sends chrome.windows.* events to listeners
// inside extension process renderers. The router listens to *all* events,
// but will only route events within a profile to extension processes in the
// same profile.
class WindowsEventRouter :
#if BUILDFLAG(IS_MAC)
    public KeyWindowNotifier::Observer,
#endif
    public WindowControllerListObserver {
 public:
  explicit WindowsEventRouter(Profile* profile);

  WindowsEventRouter(const WindowsEventRouter&) = delete;
  WindowsEventRouter& operator=(const WindowsEventRouter&) = delete;

  ~WindowsEventRouter() override;

  // `window_controller` is NULL to indicate a focused window has lost focus.
  void OnActiveWindowChanged(WindowController* window_controller);

 private:
  // WindowControllerListObserver methods:
  void OnWindowControllerAdded(WindowController* window_controller) override;
  void OnWindowControllerRemoved(WindowController* window) override;
  void OnWindowBoundsChanged(WindowController* window_controller) override;
  void OnWindowFocusChanged(WindowController* window_controller,
                            bool has_focus) override;

#if defined(TOOLKIT_VIEWS) && !BUILDFLAG(IS_MAC)
  // Schedules or cancels `clear_focused_window_callback_` when the focused
  // widget's tree-activation state changes.
  void OnFocusedWidgetTreeActiveChanged();
  // Schedules a deferred check to clear `focused_window_id_` if none is
  // pending.
  void ScheduleClearFocusedWindow();
  // Clears `focused_window_id_` if `focused_widget_` is still inactive or gone.
  void ClearFocusedWindowIfInactive();
#endif

#if BUILDFLAG(IS_MAC)
  // KeyWindowNotifier::Observer:
  void OnNoKeyWindow() override;
#endif

  void DispatchEvent(events::HistogramValue histogram_value,
                     const std::string& event_name,
                     WindowController* window_controller,
                     scoped_refptr<const EventArgs> args);
  bool HasEventListener(const std::string& event_name);

  // The main profile that owns this event router.
  raw_ptr<Profile> profile_;

#if BUILDFLAG(ENABLE_PLATFORM_APPS)
  AppWindowHelper app_window_helper_;
#endif

  // The currently focused window. We keep this so as to avoid sending multiple
  // windows.onFocusChanged events with the same windowId.
  int focused_window_id_;

  // Observed WindowControllerList.
  base::ScopedObservation<WindowControllerList, WindowControllerListObserver>
      observed_controller_list_{this};

#if BUILDFLAG(IS_MAC)
  base::ScopedObservation<KeyWindowNotifier, KeyWindowNotifier::Observer>
      observed_key_window_notifier_{this};
#elif defined(TOOLKIT_VIEWS)
  // Tracks tree-activation changes on the widget backing `focused_window_id_`
  // so focus loss is observed even when keyboard focus is in a descendant
  // native view (e.g. web contents) rather than the widget's content window,
  // and moving focus between the two does not emit a spurious WINDOW_ID_NONE.
  base::WeakPtr<views::Widget> focused_widget_;
  base::CallbackListSubscription focused_widget_tree_active_subscription_;
  // Pending deferred clear posted when `focused_widget_` becomes tree-inactive
  // or is removed, cancelled by any subsequent activation.
  base::CancelableOnceClosure clear_focused_window_callback_;
#endif
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_TABS_WINDOWS_EVENT_ROUTER_H_
