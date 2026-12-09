// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/widget/desktop_aura/desktop_native_cursor_manager_win.h"

#include <windows.h>

#include <winuser.h>

#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/numerics/safe_conversions.h"
#include "base/win/windows_types.h"
#include "ui/base/ui_base_features.h"
#include "ui/wm/core/native_cursor_manager_delegate.h"

namespace views {

namespace {

constexpr int kDefaultCursorSize = 32;
// Upper bound for `CursorBaseSize` read from the registry. The Windows Settings
// slider (1..15) maps to 32..480 px; 1024 leaves generous headroom while
// rejecting corrupted or pointer-like DWORD values (> INT_MAX).
constexpr DWORD kMaxCursorSize = 1024;

// DesktopNativeCursorManager(Win) operates as a singleton through
// aura::client::SetCursorShapeClient(). These global variables points to the
// current instance.
HWINEVENTHOOK g_cursor_event_hook = nullptr;
HWINEVENTHOOK g_desktop_switch_event_hook = nullptr;
DesktopNativeCursorManagerWin* g_instance = nullptr;
wm::NativeCursorManagerDelegate* g_delegate = nullptr;

bool IsSystemCursorVisible() {
  CURSORINFO cursor_info;
  cursor_info.cbSize = sizeof(cursor_info);

  if (!GetCursorInfo(&cursor_info)) {
    // Chromium does not have permission to access the cursor info when it is
    // not on the active desktop, which includes lock (win+L), sleep, remote
    // connection, sign in as other user, etc.. In these cases, we assume the
    // cursor is visible.
    PLOG(INFO) << "Unable to get cursor info. Error = " << GetLastError();
    return true;
  }

  // Taking both CURSOR_SHOWING and CURSOR_SUPPRESSED as visible. This is to
  // avoid a bug that Chromium keeps considering the cursor is invisible when
  // Windows fails to send EVENT_OBJECT_SHOW event under cases like unlocking
  // the screen.
  // See crbug.com/391914239#comment46 for more details.
  return cursor_info.flags != 0;
}

void CALLBACK CursorEventProc(HWINEVENTHOOK hook,
                              DWORD event,
                              HWND hwnd,
                              LONG id_object,
                              LONG id_child,
                              DWORD id_event_thread,
                              DWORD time) {
  g_instance->OnSystemCursorVisibilityChanged(IsSystemCursorVisible());
}

}  // namespace

DesktopNativeCursorManagerWin::DesktopNativeCursorManagerWin() = default;

DesktopNativeCursorManagerWin::~DesktopNativeCursorManagerWin() {
  if (g_cursor_event_hook) {
    UnhookWinEvent(g_cursor_event_hook);
    g_cursor_event_hook = nullptr;
  }
  if (g_desktop_switch_event_hook) {
    UnhookWinEvent(g_desktop_switch_event_hook);
    g_desktop_switch_event_hook = nullptr;
  }
  g_instance = nullptr;
  g_delegate = nullptr;
}

void DesktopNativeCursorManagerWin::SetSystemCursorSize() {
  DWORD cursor_base_size = 0;
  if (hkcu_cursor_regkey_.Valid() &&
      hkcu_cursor_regkey_.ReadValueDW(L"CursorBaseSize", &cursor_base_size) ==
          ERROR_SUCCESS) {
    if (cursor_base_size > 0 && cursor_base_size <= kMaxCursorSize) {
      int size = base::checked_cast<int>(cursor_base_size);
      system_cursor_size_ = gfx::Size(size, size);
    } else {
      LOG(WARNING) << "Ignoring out-of-range CursorBaseSize from registry: "
                   << cursor_base_size;
    }
  }

  // Report cursor size.
  CHECK(g_delegate, base::NotFatalUntil::M163);
  g_delegate->CommitSystemCursorSize(system_cursor_size_);
}

void DesktopNativeCursorManagerWin::RegisterCursorRegkeyObserver() {
  if (!hkcu_cursor_regkey_.Valid()) {
    return;
  }

  hkcu_cursor_regkey_.StartWatching(base::BindOnce(
      [](DesktopNativeCursorManagerWin* manager) {
        manager->SetSystemCursorSize();
        // RegKey::StartWatching only provides one notification.
        // Reregistration is required to get future notifications.
        manager->RegisterCursorRegkeyObserver();
      },
      // It's safe to use |base::Unretained(this)| here, because |this| owns
      // the |hkcu_cursor_regkey_|, and the callback will be cancelled if
      // |hkcu_cursor_regkey_| is destroyed.
      base::Unretained(this)));
}

void DesktopNativeCursorManagerWin::InitSystemCursorObservers(
    wm::NativeCursorManagerDelegate* delegate) {
  // Register cursor size observer if enabled.
  if (features::IsSystemCursorSizeSupported()) {
    CHECK(!g_delegate, base::NotFatalUntil::M163);
    g_delegate = delegate;
    // Validity of this key is checked at time-of-use.
    (void)hkcu_cursor_regkey_.Open(HKEY_CURRENT_USER, L"Control Panel\\Cursors",
                                   KEY_READ | KEY_NOTIFY);
    system_cursor_size_ = gfx::Size(kDefaultCursorSize, kDefaultCursorSize);
    RegisterCursorRegkeyObserver();
    SetSystemCursorSize();
  }

  // Register cursor visibility observer if enabled.
  if (features::ShouldUseCursorEventHook()) {
    g_delegate = delegate;
    CHECK(!g_instance, base::NotFatalUntil::M163);
    g_instance = this;
    // Register for cursor show/hide events. WINEVENT_SKIPOWNPROCESS is set to
    // skip the events generated by Chromium itself.
    CHECK(!g_cursor_event_hook, base::NotFatalUntil::M163);
    g_cursor_event_hook = SetWinEventHook(
        EVENT_OBJECT_SHOW, EVENT_OBJECT_HIDE, nullptr, CursorEventProc, 0, 0,
        WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    // Also listen to desktop switch events to handle cases where the cursor
    // visibility changes due to desktop switching without a cursor show/hide
    // event.
    // See crbug.com/391914239#comment46 for more details.
    CHECK(!g_desktop_switch_event_hook, base::NotFatalUntil::M163);
    g_desktop_switch_event_hook = SetWinEventHook(
        EVENT_SYSTEM_DESKTOPSWITCH, EVENT_SYSTEM_DESKTOPSWITCH, nullptr,
        CursorEventProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    // Report the initial cursor visibility.
    OnSystemCursorVisibilityChanged(IsSystemCursorVisible());
  }
}

void DesktopNativeCursorManagerWin::OnSystemCursorVisibilityChanged(
    bool visible) {
  if (system_cursor_visible_ == visible) {
    return;
  }

  system_cursor_visible_ = visible;
  CHECK(g_delegate, base::NotFatalUntil::M163);
  g_delegate->CommitSystemCursorVisibility(visible);
}

}  // namespace views
