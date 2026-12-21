// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/hold_to_speak_controller.h"

#include <utility>
#include <variant>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/prefs.h"
#include "chrome/browser/ttc/core/session_view_delegate.h"
#include "chrome/browser/ttc/core/states.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/voice/features.h"
#include "chrome/browser/voice/hotkeys/hotkey.h"
#include "chrome/browser/voice/hotkeys/hotkey_pref_util.h"
#include "chrome/browser/voice/hotkeys/modifier_key_press_observer.h"
#include "components/prefs/pref_service.h"
#include "ui/views/widget/widget.h"

namespace ttc {

HoldToSpeakController::HoldToSpeakController(
    SessionViewDelegate& delegate,
    std::unique_ptr<voice::HotkeyRegistrationDelegate>
        browser_registration_delegate,
    voice::HotkeyRegistrationDelegate& overlay_registration_delegate)
    : delegate_(delegate),
      browser_registration_delegate_(std::move(browser_registration_delegate)),
      overlay_registration_delegate_(overlay_registration_delegate) {
  CHECK(browser_registration_delegate_);
  pref_registrar_.Init(CHECK_DEREF(delegate_->GetProfile()).GetPrefs());
  // `base::Unretained(this)` is safe because `this` owns `pref_registrar_`.
  pref_registrar_.Add(
      prefs::kTtcHoldToSpeakShortcut,
      base::BindRepeating(&HoldToSpeakController::UpdateRegistration,
                          base::Unretained(this)));
  UpdateRegistration();
}

HoldToSpeakController::~HoldToSpeakController() = default;

bool HoldToSpeakController::AcceleratorPressed(
    const ui::Accelerator& accelerator) {
  // Ignore auto-repeats, and presses while a hold is already being watched.
  if (accelerator.IsRepeat() || hold_watcher_) {
    return true;
  }
  // Don't CHECK: an outdated registration may still be dispatched.
  const voice::Hotkey hotkey = GetHotkey();
  if (accelerator != hotkey.accelerator()) {
    return false;
  }
  StartHoldWatcher(hotkey);
  return true;
}

bool HoldToSpeakController::CanHandleAccelerators() const {
  return true;
}

voice::Hotkey HoldToSpeakController::GetHotkey() const {
  return voice::ParseHotkey(
      pref_registrar_.prefs()->GetString(prefs::kTtcHoldToSpeakShortcut));
}

void HoldToSpeakController::UpdateRegistration() {
  // Tear down existing registrations/observer before creating new ones.
  watch_state_ = std::monostate{};
  const voice::Hotkey hotkey = GetHotkey();
  if (hotkey.IsModifierOnly()) {
    // A modifier by itself can't be an accelerator: observe it instead, in all
    // windows including the voice plate. `base::Unretained(this)` is safe
    // because `this` owns `watch_state_`.
    watch_state_ = std::make_unique<voice::ModifierKeyPressObserver>(
        hotkey,
        base::BindRepeating(&HoldToSpeakController::OnModifierOnlyHotkeyPressed,
                            base::Unretained(this)));
    return;
  }
  if (!hotkey.IsEmpty()) {
    watch_state_ = AcceleratorWatchState{
        .browser = browser_registration_delegate_->Register(
            hotkey.accelerator(), *this),
        .overlay = overlay_registration_delegate_->Register(
            hotkey.accelerator(), *this),
    };
  }
}

void HoldToSpeakController::OnModifierOnlyHotkeyPressed() {
  if (hold_watcher_) {
    return;
  }
  // The press may be the start of another shortcut, e.g. Ctrl+C, but the
  // microphone is only turned on once the hold threshold is reached, and a
  // press of another key first cancels the hold.
  StartHoldWatcher(CHECK_DEREF(modifier_key_observer()).hotkey());
}

void HoldToSpeakController::StartHoldWatcher(const voice::Hotkey& hotkey) {
  CHECK(!hold_watcher_);
  CHECK(!hotkey.IsEmpty());
  // Only a live session's microphone can be turned on.
  if (delegate_->GetSessionLifecycle() != SessionLifecycle::kLive) {
    return;
  }

  BrowserWindowInterface* const browser =
      GlobalBrowserCollection::GetInstance()->GetLastActiveBrowser();
  if (!browser || browser->GetProfile() != delegate_->GetProfile()) {
    return;
  }
  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser);
  views::Widget* const widget =
      browser_view ? browser_view->GetWidget() : nullptr;
  if (!widget || !widget->GetNativeWindow()) {
    return;
  }

  const base::TimeDelta hold_threshold =
      hotkey.IsModifierOnly() ? voice::kModifierKeyHoldThreshold.Get()
                              : kTtcHoldToSpeakThreshold.Get();
  // `base::Unretained(this)` is safe because `this` owns `hold_watcher_`.
  hold_watcher_ = std::make_unique<voice::HotkeyHoldWatcher>(
      *browser, *widget, hotkey, hold_threshold,
      base::BindOnce(&HoldToSpeakController::OnHoldThresholdReached,
                     base::Unretained(this)),
      base::BindOnce(&HoldToSpeakController::OnHoldEnded,
                     base::Unretained(this)));
}

void HoldToSpeakController::OnHoldThresholdReached() {
  // No-op if the microphone is already on, or the session is no longer live.
  delegate_->SetMicMuted(false);
}

void HoldToSpeakController::OnHoldEnded(
    voice::HotkeyHoldWatcher::Result result) {
  hold_watcher_.reset();
  // A short press does nothing. Otherwise the hotkey was released, or the hold
  // was interrupted (e.g. the window lost focus) so its release can't be seen:
  // either way, turn the microphone off so it doesn't stay on after the hold.
  if (result != voice::HotkeyHoldWatcher::Result::kShortPress) {
    delegate_->SetMicMuted(true);
  }
}

}  // namespace ttc
