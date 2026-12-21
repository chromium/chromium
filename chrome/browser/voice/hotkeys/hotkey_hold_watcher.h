// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_VOICE_HOTKEYS_HOTKEY_HOLD_WATCHER_H_
#define CHROME_BROWSER_VOICE_HOTKEYS_HOTKEY_HOLD_WATCHER_H_

#include <memory>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/voice/hotkeys/hotkey.h"
#include "ui/events/event_observer.h"
#include "ui/views/widget/widget_observer.h"

class BrowserWindowInterface;

namespace views {
class EventMonitor;
class Widget;
}  // namespace views

namespace voice {

// Temporary, observe-only watcher created when a voice feature is triggered by
// a press-and-hold capable hotkey, which may be a chord or a single key.
// Releasing the hotkey's key (or any of a chord's modifiers) within
// `hold_threshold` of the press reports `Result::kShortPress`. Once held for at
// least `hold_threshold`, releasing it reports `Result::kReleased`.
//
// Losing track of the hold (blur, widget destruction, or a press of a key
// that isn't part of the hotkey) reports `Result::kShortPress` before
// `hold_threshold`, and `Result::kAborted` after it.
class HotkeyHoldWatcher : public ui::EventObserver,
                          public views::WidgetObserver {
 public:
  enum class Result {
    // The hotkey was released, or the watch was aborted, before
    // `hold_threshold`.
    kShortPress,
    // The hotkey was held for at least `hold_threshold`, then released.
    kReleased,
    // The hotkey was held for at least `hold_threshold`, then the watch was
    // aborted, e.g. because the browser window became inactive or another key
    // was pressed.
    kAborted,
  };
  using CompletionCallback = base::OnceCallback<void(Result)>;

  // `on_hold_threshold_reached`, if set, runs once the hotkey has been held for
  // `hold_threshold`. Both callbacks run at most once, and may destroy `this`.
  // `hotkey` must not be empty.
  HotkeyHoldWatcher(BrowserWindowInterface& browser,
                    views::Widget& browser_widget,
                    const Hotkey& hotkey,
                    base::TimeDelta hold_threshold,
                    base::OnceClosure on_hold_threshold_reached,
                    CompletionCallback completion_callback);
  HotkeyHoldWatcher(const HotkeyHoldWatcher&) = delete;
  HotkeyHoldWatcher& operator=(const HotkeyHoldWatcher&) = delete;
  ~HotkeyHoldWatcher() override;

  bool is_press_and_hold_mode() const { return is_press_and_hold_mode_; }
  base::TimeDelta hold_threshold_for_testing() const {
    return hold_threshold_timer_.GetCurrentDelay();
  }
  void TriggerHoldThresholdForTesting() { hold_threshold_timer_.FireNow(); }

  // ui::EventObserver:
  void OnEvent(const ui::Event& event) override;

 private:
  // views::WidgetObserver:
  void OnWidgetDestroying(views::Widget* widget) override;

  void OnHoldThresholdReached();
  void OnBrowserDidBecomeInactive(BrowserWindowInterface* browser);
  void AbortAndDestroyThis();
  void FinishAndDestroyThis(Result result);

  const Hotkey hotkey_;
  base::OnceClosure on_hold_threshold_reached_;
  CompletionCallback completion_callback_;
  bool is_press_and_hold_mode_ = false;
  base::OneShotTimer hold_threshold_timer_;

  base::ScopedObservation<views::Widget, views::WidgetObserver>
      widget_observation_{this};
  base::CallbackListSubscription browser_inactive_subscription_;

  std::unique_ptr<views::EventMonitor> event_monitor_;
};

}  // namespace voice

#endif  // CHROME_BROWSER_VOICE_HOTKEYS_HOTKEY_HOLD_WATCHER_H_
