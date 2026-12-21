// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/dictation/hotkey_manager.h"

#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/notreached.h"
#include "chrome/browser/dictation/dictation_keyed_service.h"
#include "chrome/browser/dictation/features.h"
#include "chrome/browser/dictation/logging.h"
#include "chrome/browser/dictation/metrics.h"
#include "chrome/browser/dictation/scoped_global_hotkey.h"
#include "chrome/browser/dictation/session_controller.h"
#include "chrome/browser/dictation/stream_provider.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/voice/features.h"
#include "chrome/browser/voice/hotkeys/hotkey.h"
#include "chrome/browser/voice/hotkeys/hotkey_pref_util.h"
#include "chrome/browser/voice/hotkeys/modifier_key_press_observer.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "ui/base/accelerators/global_accelerator_listener/global_accelerator_listener.h"
#include "ui/views/widget/widget.h"

namespace dictation {

namespace {

ui::GlobalAcceleratorListener* g_global_listener_for_testing = nullptr;

ui::GlobalAcceleratorListener* GetGlobalListener() {
  return g_global_listener_for_testing
             ? g_global_listener_for_testing
             : ui::GlobalAcceleratorListener::GetInstance();
}

// Returns the trigger to end the stream with when a hold ends with `result`.
// Only called once the hold threshold was reached.
DictationStreamEndTrigger GetHoldEndTrigger(
    voice::HotkeyHoldWatcher::Result result) {
  switch (result) {
    case voice::HotkeyHoldWatcher::Result::kReleased:
      return DictationStreamEndTrigger::kHotkeyHoldReleased;
    case voice::HotkeyHoldWatcher::Result::kAborted:
      return DictationStreamEndTrigger::kHotkeyHoldAbort;
    case voice::HotkeyHoldWatcher::Result::kShortPress:
      // Handled by OnHotkeyHoldEnded() before the stream is ended.
      NOTREACHED();
  }
}

}  // namespace

ui::Accelerator GetDictationHotkeyFromPrefs(Profile* profile) {
  CHECK(profile);
  return voice::ParseAcceleratorHotkey(
      profile->GetPrefs()->GetString(prefs::kVoiceTypingHotkey));
}

ui::Accelerator GetDictationPressAndHoldHotkeyFromPrefs(Profile* profile) {
  return GetDictationPressAndHoldHotkey(profile).accelerator();
}

voice::Hotkey GetDictationPressAndHoldHotkey(Profile* profile) {
  CHECK(profile);
  if (!base::FeatureList::IsEnabled(kDictationPressAndHold)) {
    return voice::Hotkey();
  }
  return voice::ParseHotkey(
      profile->GetPrefs()->GetString(prefs::kVoiceTypingPressAndHoldHotkey));
}

bool IsListeningState(SessionState state) {
  return state == SessionState::kStreamInitializing ||
         state == SessionState::kTranscribing;
}

HotkeyManager::HotkeyManager(
    Profile* profile,
    std::unique_ptr<voice::HotkeyRegistrationDelegate> registration_delegate,
    bool is_listening)
    : profile_(profile),
      registration_delegate_(std::move(registration_delegate)),
      listening_(is_listening) {
  CHECK(profile_);
  CHECK(registration_delegate_);

  pref_registrar_.Init(profile_->GetPrefs());
  pref_registrar_.Add(
      prefs::kVoiceTypingHotkey,
      base::BindRepeating(&HotkeyManager::OnToggleHotkeyPrefChanged,
                          base::Unretained(this)));
  pref_registrar_.Add(
      prefs::kVoiceTypingPressAndHoldHotkey,
      base::BindRepeating(&HotkeyManager::OnPressAndHoldHotkeyPrefChanged,
                          base::Unretained(this)));

  UpdateHotkeyRegistrations();
  UpdateGlobalRegistration();
}

HotkeyManager::~HotkeyManager() = default;

// static
base::AutoReset<ui::GlobalAcceleratorListener*>
HotkeyManager::SetGlobalAcceleratorListenerForTesting(
    ui::GlobalAcceleratorListener* listener) {
  return base::AutoReset<ui::GlobalAcceleratorListener*>(
      &g_global_listener_for_testing, listener);
}

void HotkeyManager::OnSessionStateChanged(SessionState state) {
  listening_ = IsListeningState(state);
  if (!listening_) {
    ResetHoldWatcher();
  } else {
    UpdateGlobalRegistration();
  }
}

void HotkeyManager::StartHoldWatcher() {
  const voice::Hotkey hold_hotkey = GetDictationPressAndHoldHotkey(profile_);
  CHECK(!hold_hotkey.IsEmpty());

  BrowserWindowInterface* const browser =
      GlobalBrowserCollection::GetInstance()->GetLastActiveBrowser();
  if (!browser || browser->GetProfile() != profile_) {
    return;
  }
  tabs::TabInterface* const tab = browser->GetActiveTabInterface();
  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser);
  views::Widget* const widget =
      browser_view ? browser_view->GetWidget() : nullptr;
  if (!tab || !widget || !widget->GetNativeWindow()) {
    return;
  }

  base::TimeDelta hold_threshold = kDictationPressAndHoldThreshold.Get();
  if (hold_hotkey.IsModifierOnly()) {
    hold_threshold = voice::kModifierKeyHoldThreshold.Get();
  } else if (IsPressAndHoldHotkeyAlsoToggleHotkey()) {
    hold_threshold = kDictationSharedHotkeyPressAndHoldThreshold.Get();
  }

  // `base::Unretained(this)` is safe because `this` owns `hold_watcher_` and
  // the tab subscriptions.
  watched_tab_deactivate_subscription_ =
      tab->RegisterWillDeactivate(base::BindRepeating(
          &HotkeyManager::OnWatchedTabWillDeactivate, base::Unretained(this)));
  watched_tab_detach_subscription_ =
      tab->RegisterWillDetach(base::BindRepeating(
          &HotkeyManager::OnWatchedTabWillDetach, base::Unretained(this)));
  hold_watcher_ = std::make_unique<voice::HotkeyHoldWatcher>(
      *browser, *widget, hold_hotkey, hold_threshold,
      base::BindOnce(&HotkeyManager::OnHoldThresholdReached,
                     base::Unretained(this)),
      base::BindOnce(&HotkeyManager::OnHotkeyHoldEnded,
                     base::Unretained(this)));
}

void HotkeyManager::OnHoldThresholdReached() {
  if (!service().PressAndHoldHotkeyHandler() || !listening_) {
    ResetHoldWatcher();
  }
}

void HotkeyManager::OnModifierOnlyHoldHotkeyPressed() {
  if (is_hold_watcher_active()) {
    return;
  }
  // A modifier-only hotkey is push-to-talk only. While Dictation is already
  // listening (e.g. started with the toggle hotkey), its press does nothing.
  if (listening_) {
    return;
  }
  // `modifier_key_observer_` observes all windows in the browser process, so
  // ignore presses while a non-browser window (e.g. Task Manager or undocked
  // DevTools) or another profile's window is active.
  BrowserWindowInterface* const browser =
      GlobalBrowserCollection::GetInstance()->GetLastActiveBrowser();
  if (!browser || !browser->IsActive() || browser->GetProfile() != profile_) {
    return;
  }
  // The press may be the start of another shortcut, e.g. Ctrl+C, so it isn't
  // acted on: Dictation starts once `OnHoldThresholdReached()` runs, and a
  // press of another key first cancels the hold.
  StartHoldWatcher();
}

void HotkeyManager::OnHotkeyHoldEnded(voice::HotkeyHoldWatcher::Result result) {
  ResetHoldWatcher();

  if (result == voice::HotkeyHoldWatcher::Result::kShortPress) {
    // A press that ended before the hold threshold (released, or interrupted
    // e.g. by another key) only toggles Dictation if the press-and-hold hotkey
    // is also the toggle hotkey. Otherwise it does nothing. A single key is
    // never the toggle hotkey, so its taps always do nothing.
    if (IsPressAndHoldHotkeyAlsoToggleHotkey()) {
      service().PressAndHoldHotkeyHandler();
    }
    return;
  }

  if (SessionController* const controller = service().session_controller();
      controller && controller->attached_stream_provider()) {
    controller->EndDictationStream(GetHoldEndTrigger(result));
  }
}

void HotkeyManager::OnWatchedTabWillDeactivate(tabs::TabInterface* tab) {
  AbortHoldWatcher();
}

void HotkeyManager::OnWatchedTabWillDetach(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  AbortHoldWatcher();
}

void HotkeyManager::AbortHoldWatcher() {
  if (!hold_watcher_) {
    return;
  }
  if (!hold_watcher_->is_press_and_hold_mode()) {
    // Switched or detached before the hold threshold: cancel without starting
    // Dictation on the new tab.
    ResetHoldWatcher();
    return;
  }
  OnHotkeyHoldEnded(voice::HotkeyHoldWatcher::Result::kAborted);
}

void HotkeyManager::ResetHoldWatcher() {
  hold_watcher_.reset();
  watched_tab_deactivate_subscription_ = {};
  watched_tab_detach_subscription_ = {};
  UpdateGlobalRegistration();
}

DictationKeyedService& HotkeyManager::service() {
  DictationKeyedService* const service = DictationKeyedService::Get(profile_);
  CHECK(service);
  return *service;
}

bool HotkeyManager::IsPressAndHoldHotkeyAlsoToggleHotkey() const {
  const ui::Accelerator hold_accelerator =
      GetDictationPressAndHoldHotkeyFromPrefs(profile_);
  return !hold_accelerator.IsEmpty() &&
         hold_accelerator == GetDictationHotkeyFromPrefs(profile_);
}

bool HotkeyManager::AcceleratorPressed(const ui::Accelerator& accelerator) {
  if (accelerator.IsRepeat() || is_hold_watcher_active()) {
    return true;
  }
  const ui::Accelerator hold_accelerator =
      GetDictationPressAndHoldHotkeyFromPrefs(profile_);
  if (!hold_accelerator.IsEmpty() && accelerator == hold_accelerator) {
    if (listening_) {
      // Already listening: toggle off (or switch to the new tab/window).
      service().PressAndHoldHotkeyHandler();
      if (listening_ && !hold_watcher_) {
        StartHoldWatcher();
        UpdateGlobalRegistration();
      }
      return true;
    }
    // Wait for `OnHoldThresholdReached()` (or, for a hotkey that is also the
    // toggle hotkey, `kShortPress` on release) before starting Dictation.
    // Construct `hold_watcher_` first so `UpdateGlobalRegistration()` defers
    // the OS-wide hotkey while watching.
    StartHoldWatcher();
    if (!hold_watcher_) {
      service().PressAndHoldHotkeyHandler();
    } else {
      UpdateGlobalRegistration();
    }
    return true;
  }
  CHECK(accelerator == GetDictationHotkeyFromPrefs(profile_));
  service().ToggleHotkeyHandler();
  return true;
}

bool HotkeyManager::CanHandleAccelerators() const {
  return true;
}

void HotkeyManager::OnToggleHotkeyPrefChanged() {
  UpdateHotkeyRegistrations();
  UpdateGlobalRegistration();
}

void HotkeyManager::OnPressAndHoldHotkeyPrefChanged() {
  UpdateHotkeyRegistrations();
}

void HotkeyManager::UpdateHotkeyRegistrations() {
  toggle_hotkey_registration_.reset();
  press_and_hold_hotkey_registration_.reset();
  modifier_key_observer_.reset();

  const ui::Accelerator toggle_accelerator =
      GetDictationHotkeyFromPrefs(profile_);
  if (!toggle_accelerator.IsEmpty()) {
    toggle_hotkey_registration_ =
        registration_delegate_->Register(toggle_accelerator, *this);
  }

  const voice::Hotkey hold_hotkey = GetDictationPressAndHoldHotkey(profile_);
  if (hold_hotkey.IsModifierOnly()) {
    // A modifier by itself can't be an accelerator: observe it instead.
    // `base::Unretained(this)` is safe because `this` owns
    // `modifier_key_observer_`.
    modifier_key_observer_ = std::make_unique<voice::ModifierKeyPressObserver>(
        hold_hotkey,
        base::BindRepeating(&HotkeyManager::OnModifierOnlyHoldHotkeyPressed,
                            base::Unretained(this)));
    return;
  }

  const ui::Accelerator& hold_accelerator = hold_hotkey.accelerator();
  // When both modes use the same hotkey, `toggle_hotkey_registration_` already
  // registers the accelerator on the FocusManager for `*this`.
  if (!hold_accelerator.IsEmpty() && hold_accelerator != toggle_accelerator) {
    press_and_hold_hotkey_registration_ =
        registration_delegate_->Register(hold_accelerator, *this);
  }
}

void HotkeyManager::UpdateGlobalRegistration() {
  const ui::Accelerator accelerator =
      (listening_ && !hold_watcher_) ? GetDictationHotkeyFromPrefs(profile_)
                                     : ui::Accelerator();
  if (accelerator.IsEmpty()) {
    global_hotkey_.reset();
    return;
  }
  if (global_hotkey_ && global_hotkey_->accelerator() == accelerator) {
    return;
  }

  // Unregister any previous accelerator before registering the new one.
  global_hotkey_.reset();
  // Unretained is safe: `this` owns `global_hotkey_`.
  global_hotkey_ = std::make_unique<ScopedGlobalHotkey>(
      GetGlobalListener(), accelerator,
      base::BindRepeating(&HotkeyManager::OnGlobalHotkeyPressed,
                          base::Unretained(this)));
  VT_LOG(profile_) << "Global hotkey registered: "
                   << global_hotkey_->is_registered();
}

void HotkeyManager::OnGlobalHotkeyPressed() {
  // The OS intercepts the global hotkey, so the local one never fires. If this
  // profile's window is focused, keep the in-Chrome toggle behavior.
  BrowserWindowInterface* const active_browser =
      GlobalBrowserCollection::GetInstance()->GetLastActiveBrowser();
  if (active_browser && active_browser->IsActive() &&
      active_browser->GetProfile() == profile_) {
    service().ToggleHotkeyHandler();
    return;
  }

  // The global hotkey is only registered while listening, which implies an
  // attached stream.
  SessionController* const controller = service().session_controller();
  CHECK(controller);
  CHECK(controller->attached_stream_provider());
  VT_LOG(profile_) << "Global hotkey: ending stream";
  controller->EndDictationStream(DictationStreamEndTrigger::kHotkeyToggle);
}

}  // namespace dictation
