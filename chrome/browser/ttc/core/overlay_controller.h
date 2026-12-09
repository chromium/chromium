// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_OVERLAY_CONTROLLER_H_
#define CHROME_BROWSER_TTC_CORE_OVERLAY_CONTROLLER_H_

#include <memory>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/process/kill.h"
#include "base/scoped_observation.h"
#include "chrome/browser/ttc/core/states.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/voice/hotkeys/hotkey_registration_delegate.h"
#include "content/public/browser/web_contents_observer.h"

class BrowserWindowInterface;
class Profile;

namespace content {
class NavigationHandle;
class WebContents;
}  // namespace content

namespace gfx {
class Point;
}  // namespace gfx

namespace ui {
class Accelerator;
class AcceleratorTarget;
}  // namespace ui

namespace views {
class FocusManager;
class View;
class Widget;
}  // namespace views

namespace ttc {

struct HotlConfirmationArgs;
class TtcConfirmationView;
class TtcView;
class TtcViewDelegate;
class TtcVoicePlate;

// Owns the TTC views shown on top of the browser window and keeps them in the
// tabbed browser window the user is currently working in.
class OverlayController : public BrowserCollectionObserver,
                          public voice::HotkeyRegistrationDelegate,
                          public content::WebContentsObserver {
 public:
  OverlayController(Profile& profile, TtcViewDelegate& delegate);
  ~OverlayController() override;
  OverlayController(const OverlayController&) = delete;
  OverlayController& operator=(const OverlayController&) = delete;

  void ApplyUiState(UiState ui_state);

  // Briefly marks `points` on the page, so that the user sees where they are
  // taken to be pointing. They are in DIPs relative to the top left of
  // `contents`. The marks add to those of earlier calls that are still showing.
  void ShowPointerMarks(content::WebContents& contents,
                        base::span<const gfx::Point> points);

  // Shows a confirmation prompt pinned to `args.tab` if that tab is active
  // in `anchored_browser_` and `args.target_bounds` is visible. Otherwise
  // returns false without answering via `delegate_`.
  bool ShowConfirmation(const HotlConfirmationArgs& args);
  void HideConfirmation();

  // BrowserCollectionObserver:
  void OnBrowserActivated(BrowserWindowInterface* browser) override;
  void OnBrowserClosed(BrowserWindowInterface* browser) override;

  // voice::HotkeyRegistrationDelegate:
  // Registers `accelerator` with the voice plate, so that it also works while
  // the voice plate has focus, e.g. after a click on its mute button. The
  // voice plate has its own FocusManager, so hotkeys registered with the
  // browser window don't reach it. Stays registered as the voice plate moves
  // between windows.
  std::unique_ptr<ScopedRegistration> Register(
      const ui::Accelerator& accelerator,
      ui::AcceleratorTarget& target) override;

  // content::WebContentsObserver:
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;
  void WebContentsDestroyed() override;
  const std::vector<std::unique_ptr<views::Widget>>& pointer_marks_for_testing()
      const {
    return pointer_marks_;
  }

 private:
  class HotkeyRegistration;

  void MoveToWindow(BrowserWindowInterface* browser);
  void CreateViews(views::View* anchor_view);
  void OnFullscreenStateChanged();
  void CancelConfirmation();

  // Returns the voice plate's FocusManager, or null if there's none.
  views::FocusManager* GetVoicePlateFocusManager();
  // Called after creating and before destroying the voice plate.
  void RegisterHotkeysWithVoicePlate();
  void UnregisterHotkeysFromVoicePlate();

  // Safe because the delegate is guaranteed to outlive this object.
  const raw_ref<TtcViewDelegate> delegate_;

  // The latest UiState applied, which views get when they're created.
  UiState ui_state_ = UiState::kInitializing;

  // The window the views are currently anchored in. Null iff `views_` is empty.
  raw_ptr<BrowserWindowInterface> anchored_browser_ = nullptr;

  // Empty if there was no suitable window to show the overlay in.
  std::vector<std::unique_ptr<TtcView>> views_;

  // Owned by `views_`; null iff `views_` is empty.
  raw_ptr<TtcVoicePlate> voice_plate_ = nullptr;

  // Ephemeral per-prompt confirmation UI, kept outside `views_` so it is never
  // moved across tabs or windows.
  std::unique_ptr<TtcConfirmationView> confirmation_;
  base::CallbackListSubscription tab_will_deactivate_subscription_;
  base::CallbackListSubscription tab_will_detach_subscription_;
  base::CallbackListSubscription tab_will_discard_subscription_;

  // The marks that ShowPointerMarks() made. Its next call drops those that
  // have faded out, and a move of the views to another window drops them all.
  std::vector<std::unique_ptr<views::Widget>> pointer_marks_;

  // Fullscreen changes of `anchored_browser_`.
  base::CallbackListSubscription fullscreen_subscription_;

  // The registrations created by Register() that are still alive. They must
  // not outlive `this`.
  std::vector<raw_ptr<HotkeyRegistration>> hotkey_registrations_;

  base::ScopedObservation<ProfileBrowserCollection, BrowserCollectionObserver>
      browser_collection_observation_{this};
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_OVERLAY_CONTROLLER_H_
