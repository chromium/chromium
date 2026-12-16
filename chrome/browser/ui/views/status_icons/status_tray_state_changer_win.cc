// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/status_icons/status_tray_state_changer_win.h"

#include <objbase.h>

#include <utility>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/logging.h"
#include "base/strings/stringprintf.h"

namespace {

////////////////////////////////////////////////////////////////////////////////
// Status Tray API

// The following references the undocumented Windows Explorer COM class for
// manipulating the status tray area. This code should be used with care as it
// can change with versions (even minor versions) of Windows.
const CLSID CLSID_TrayNotify = {
    0x25DEAD04,
    0x1EAC,
    0x4911,
    {0x9E, 0x3A, 0xAD, 0x0A, 0x4A, 0xB5, 0x60, 0xFD}};

}  // namespace

StatusTrayStateChangerWin::StatusTrayStateChangerWin(UINT icon_id, HWND window)
    : icon_id_(icon_id), window_(window) {
  wchar_t module_name[MAX_PATH];
  ::GetModuleFileName(NULL, module_name, MAX_PATH);

  file_name_ = module_name;
}

void StatusTrayStateChangerWin::EnsureTrayIconVisible() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);

  if (!CreateTrayNotify()) {
    return;
  }

  std::unique_ptr<NOTIFYITEM> notify_item = RegisterCallback();
  if (!notify_item) {
    return;
  }

  // If the user has already hidden us explicitly, try to honor their choice by
  // not changing anything.
  if (notify_item->preference == PREFERENCE_SHOW_NEVER) {
    return;
  }

  // If we are already on the taskbar, return since nothing needs to be done.
  if (notify_item->preference == PREFERENCE_SHOW_ALWAYS) {
    return;
  }

  notify_item->preference = PREFERENCE_SHOW_ALWAYS;

  SendNotifyItemUpdate(std::move(notify_item));
}

HRESULT StatusTrayStateChangerWin::Notify(ULONG event,
                                          NOTIFYITEM* notify_item) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  if (!is_registering_) {
    return S_OK;
  }
  CHECK(notify_item, base::NotFatalUntil::M162);
  if (notify_item->hwnd != window_ || notify_item->id != icon_id_ ||
      !notify_item->exe_name ||
      std::wstring(notify_item->exe_name) != file_name_) {
    return S_OK;
  }

  notify_item_ = std::make_unique<NOTIFYITEM>(*notify_item);
  return S_OK;
}

StatusTrayStateChangerWin::~StatusTrayStateChangerWin() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
}

bool StatusTrayStateChangerWin::CreateTrayNotify() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);

  tray_notify_.Reset();  // Reset so this method can be called more than once.

  HRESULT hr =
      ::CoCreateInstance(CLSID_TrayNotify, nullptr, CLSCTX_LOCAL_SERVER,
                         IID_PPV_ARGS(&tray_notify_));
  if (FAILED(hr)) {
    VLOG(1) << "Unable to create COM object for ITrayNotify: hr="
            << base::StringPrintf("0x%08lx", static_cast<unsigned long>(hr));
    return false;
  }
  return true;
}

std::unique_ptr<NOTIFYITEM> StatusTrayStateChangerWin::RegisterCallback() {
  // `notify_item_` is used to store the result of the callback from
  // Explorer.exe, which happens synchronously during RegisterCallback.
  CHECK(!notify_item_, base::NotFatalUntil::M162);
  CHECK(tray_notify_);

  // The following two calls cause Windows Explorer to call us back with all the
  // existing tray icons and their preference. It would also presumably notify
  // us if changes were made in realtime while we registered as a callback, but
  // we just want to modify our own entry so we immediately unregister.
  ULONG callback_id = 0;
  HRESULT hr = S_OK;
  {
    base::AutoReset<bool> registering(&is_registering_, true);
    hr = tray_notify_->RegisterCallback(this, &callback_id);
  }
  if (FAILED(hr)) {
    VLOG(1) << "Unable to successfully run RegisterCallback: hr="
            << base::StringPrintf("0x%08lx", static_cast<unsigned long>(hr));
    notify_item_.reset();
    return nullptr;
  }

  hr = tray_notify_->UnregisterCallback(callback_id);
  if (FAILED(hr)) {
    VLOG(1) << "Unable to successfully run UnregisterCallback: hr="
            << base::StringPrintf("0x%08lx", static_cast<unsigned long>(hr));
  }

  return std::move(notify_item_);
}

void StatusTrayStateChangerWin::SendNotifyItemUpdate(
    std::unique_ptr<NOTIFYITEM> notify_item) {
  if (!tray_notify_ || !notify_item) {
    return;
  }
  HRESULT hr = tray_notify_->SetPreference(notify_item.get());
  if (FAILED(hr)) {
    VLOG(1) << "Unable to successfully run SetPreference: hr="
            << base::StringPrintf("0x%08lx", static_cast<unsigned long>(hr));
  }
}
