// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/overlay_controller.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "build/build_config.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/ttc/core/hotl/hotl_confirmation_args.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/fullscreen/browser_window_fullscreen_controller.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "chrome/browser/ui/views/ttc/pointer_mark.h"
#include "chrome/browser/ui/views/ttc/ttc_confirmation_view.h"
#include "chrome/browser/ui/views/ttc/ttc_view.h"
#include "chrome/browser/ui/views/ttc/ttc_view_delegate.h"
#include "chrome/browser/ui/views/ttc/ttc_voice_plate.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/accelerator_manager.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/ui/fullscreen_util_mac.h"
#endif  // BUILDFLAG(IS_MAC)

namespace ttc {

namespace {

// Whether fullscreen hides the top container the plate is anchored to. Matches
// ToastController::ShouldRenderToastOverWebContents().
bool ShouldRenderOverWebContents(const BrowserWindowInterface* browser) {
  bool render_over_web_contents =
      BrowserWindowFullscreenController::From(browser)
          ->ShouldHideUIForFullscreen();
#if BUILDFLAG(IS_MAC)
  // Mac uses immersive mode for all fullscreen, so ShouldHideUIForFullscreen()
  // is false in tab fullscreen even though the toolbar is hidden.
  render_over_web_contents |= fullscreen_utils::IsInContentFullscreen(browser);
#endif  // BUILDFLAG(IS_MAC)
  return render_over_web_contents;
}

views::View* GetAnchorView(BrowserWindowInterface* browser) {
  if (!browser) {
    return nullptr;
  }
  auto* browser_elements = BrowserElementsViews::From(browser);
  return browser_elements ? browser_elements->GetView(kTopContainerElementId)
                          : nullptr;
}

views::View* GetConfirmedContentsView(ProfileBrowserCollection* browsers,
                                      BrowserWindowInterface* anchored_browser,
                                      tabs::TabInterface* tab) {
  if (!browsers || !anchored_browser ||
      browsers->GetLastActiveBrowser() != anchored_browser || !tab ||
      anchored_browser->GetActiveTabInterface() != tab) {
    return nullptr;
  }
  auto* browser_elements = BrowserElementsViews::From(anchored_browser);
  return browser_elements
             ? browser_elements->RetrieveView(kActiveContentsWebViewRetrievalId)
             : nullptr;
}

}  // namespace

// Keeps a hotkey registered with the voice plate of an OverlayController.
class OverlayController::HotkeyRegistration
    : public voice::HotkeyRegistrationDelegate::ScopedRegistration {
 public:
  HotkeyRegistration(OverlayController& overlay_controller,
                     const ui::Accelerator& accelerator,
                     ui::AcceleratorTarget& target)
      : overlay_controller_(overlay_controller),
        accelerator_(accelerator),
        target_(target) {
    overlay_controller_->hotkey_registrations_.push_back(this);
    RegisterWith(overlay_controller_->GetVoicePlateFocusManager());
  }
  HotkeyRegistration(const HotkeyRegistration&) = delete;
  HotkeyRegistration& operator=(const HotkeyRegistration&) = delete;
  ~HotkeyRegistration() override {
    UnregisterFrom(overlay_controller_->GetVoicePlateFocusManager());
    std::erase(overlay_controller_->hotkey_registrations_, this);
  }

  // Both do nothing if `focus_manager` is null.
  void RegisterWith(views::FocusManager* focus_manager) {
    if (focus_manager) {
      focus_manager->RegisterAccelerator(
          accelerator_,
          ui::AcceleratorManager::HandlerPriority::kNormalPriority,
          &(*target_));
    }
  }
  void UnregisterFrom(views::FocusManager* focus_manager) {
    if (focus_manager) {
      focus_manager->UnregisterAccelerator(accelerator_, &(*target_));
    }
  }

 private:
  const raw_ref<OverlayController> overlay_controller_;
  const ui::Accelerator accelerator_;
  const raw_ref<ui::AcceleratorTarget> target_;
};

OverlayController::OverlayController(Profile& profile,
                                     TtcViewDelegate& delegate)
    : delegate_(delegate) {
  ProfileBrowserCollection* browsers =
      ProfileBrowserCollection::GetForProfile(&profile);
  if (!browsers) {
    return;
  }

  browser_collection_observation_.Observe(browsers);
  MoveToWindow(browsers->FindTabbedBrowser());
}

OverlayController::~OverlayController() {
  CHECK(hotkey_registrations_.empty());
}

std::unique_ptr<voice::HotkeyRegistrationDelegate::ScopedRegistration>
OverlayController::Register(const ui::Accelerator& accelerator,
                            ui::AcceleratorTarget& target) {
  return std::make_unique<HotkeyRegistration>(*this, accelerator, target);
}

void OverlayController::ApplyUiState(UiState ui_state) {
  ui_state_ = ui_state;
  for (const std::unique_ptr<TtcView>& view : views_) {
    view->ApplyUiState(ui_state);
  }
}

void OverlayController::ShowPointerMarks(content::WebContents& contents,
                                         base::span<const gfx::Point> points) {
  // A mark hides its window once it has faded out.
  std::erase_if(pointer_marks_, [](const std::unique_ptr<views::Widget>& mark) {
    return !mark->IsVisible();
  });
  // The overlay shows nothing while it has no window to be in, e.g. during
  // shutdown.
  if (!anchored_browser_) {
    return;
  }
  const gfx::Point origin = contents.GetContainerBounds().origin();
  for (const gfx::Point& point : points) {
    pointer_marks_.push_back(ShowPointerMark(
        contents.GetNativeView(), origin + point.OffsetFromOrigin()));
  }
}

bool OverlayController::ShowConfirmation(const HotlConfirmationArgs& args) {
  HideConfirmation();

  tabs::TabInterface* tab = args.tab.Get();
  views::View* contents_view = GetConfirmedContentsView(
      browser_collection_observation_.GetSource(), anchored_browser_, tab);
  if (!contents_view) {
    return false;
  }

  auto confirmation = std::make_unique<TtcConfirmationView>(
      *contents_view, *delegate_, args.target_bounds);
  if (!confirmation->Show()) {
    return false;
  }

  confirmation_ = std::move(confirmation);
  auto cancel = base::BindRepeating(&OverlayController::CancelConfirmation,
                                    base::Unretained(this));
  tab_will_deactivate_subscription_ = tab->RegisterWillDeactivate(
      base::IgnoreArgs<tabs::TabInterface*>(cancel));
  tab_will_detach_subscription_ = tab->RegisterWillDetach(
      base::IgnoreArgs<tabs::TabInterface*, tabs::TabInterface::DetachReason>(
          cancel));
  tab_will_discard_subscription_ = tab->RegisterWillDiscardContents(
      base::IgnoreArgs<tabs::TabInterface*, content::WebContents*,
                       content::WebContents*>(std::move(cancel)));
  Observe(tab->GetContents());
  return true;
}

void OverlayController::HideConfirmation() {
  tab_will_deactivate_subscription_ = {};
  tab_will_detach_subscription_ = {};
  tab_will_discard_subscription_ = {};
  Observe(nullptr);
  confirmation_.reset();
}

void OverlayController::OnBrowserActivated(BrowserWindowInterface* browser) {
  if (browser != anchored_browser_) {
    CancelConfirmation();
  }
  // TTC follows the user's tabbed window, which supplies page context and
  // tools, so app and popup windows don't take the views.
  if (browser->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    return;
  }
  MoveToWindow(browser);
}

void OverlayController::OnBrowserClosed(BrowserWindowInterface* browser) {
  if (browser != anchored_browser_) {
    return;
  }
  CancelConfirmation();

  // A normal exit marks every window delete-scheduled before any of them
  // closes, so FindTabbedBrowser() skips them. Other shutdown paths, such as
  // ChromeOS session end, may not, so also skip the move once shutdown has
  // started; otherwise each closing window would get new views.
  const bool shutting_down = browser_shutdown::HasShutdownStarted();
  if (!shutting_down) {
    MoveToWindow(
        browser_collection_observation_.GetSource()->FindTabbedBrowser());
    if (anchored_browser_ != browser) {
      return;
    }
  }

  fullscreen_subscription_ = {};
  anchored_browser_ = nullptr;
  UnregisterHotkeysFromVoicePlate();
  voice_plate_ = nullptr;
  views_.clear();
  pointer_marks_.clear();

  // No tabbed window is left to show the views in or to supply page context,
  // so end the session rather than keep listening with no UI.
  if (!shutting_down) {
    delegate_->EndSessionAsync();
  }
}

void OverlayController::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (navigation_handle->IsInPrimaryMainFrame() &&
      navigation_handle->HasCommitted()) {
    CancelConfirmation();
  }
}

void OverlayController::PrimaryMainFrameRenderProcessGone(
    base::TerminationStatus status) {
  CancelConfirmation();
}

void OverlayController::WebContentsDestroyed() {
  CancelConfirmation();
}

void OverlayController::MoveToWindow(BrowserWindowInterface* browser) {
  views::View* anchor_view = GetAnchorView(browser);
  if (!anchor_view) {
    return;
  }

  if (browser == anchored_browser_) {
    return;
  }

  fullscreen_subscription_ = {};
  anchored_browser_ = browser;

  // Re-parenting the existing views turned out to be somewhat fraught, at least
  // on Linux, so we recreate the views on each window move.
  UnregisterHotkeysFromVoicePlate();
  voice_plate_ = nullptr;
  views_.clear();
  pointer_marks_.clear();
  CreateViews(anchor_view);

  fullscreen_subscription_ =
      ExclusiveAccessManager::From(browser)
          ->fullscreen_controller()
          ->RegisterOnFullscreenStateChanged(
              base::BindRepeating(&OverlayController::OnFullscreenStateChanged,
                                  base::Unretained(this)));
}

void OverlayController::CreateViews(views::View* anchor_view) {
  CHECK(views_.empty());
  // The views are recreated on every window move, so they can't keep state of
  // their own.
  auto voice_plate = std::make_unique<TtcVoicePlate>(anchor_view, *delegate_);
  voice_plate->SetRenderOverWebContents(
      ShouldRenderOverWebContents(anchored_browser_));
  voice_plate_ = voice_plate.get();
  views_.push_back(std::move(voice_plate));
  RegisterHotkeysWithVoicePlate();

  for (const std::unique_ptr<TtcView>& view : views_) {
    view->ApplyUiState(ui_state_);
    view->Show();
  }
}

void OverlayController::OnFullscreenStateChanged() {
  voice_plate_->SetRenderOverWebContents(
      ShouldRenderOverWebContents(anchored_browser_));
}

void OverlayController::CancelConfirmation() {
  if (!confirmation_) {
    return;
  }
  std::unique_ptr<TtcConfirmationView> confirmation = std::move(confirmation_);
  HideConfirmation();
  confirmation->Close();
}

views::FocusManager* OverlayController::GetVoicePlateFocusManager() {
  views::Widget* const widget =
      voice_plate_ ? voice_plate_->GetWidget() : nullptr;
  return widget ? widget->GetFocusManager() : nullptr;
}

void OverlayController::RegisterHotkeysWithVoicePlate() {
  for (HotkeyRegistration* registration : hotkey_registrations_) {
    registration->RegisterWith(GetVoicePlateFocusManager());
  }
}

void OverlayController::UnregisterHotkeysFromVoicePlate() {
  for (HotkeyRegistration* registration : hotkey_registrations_) {
    registration->UnregisterFrom(GetVoicePlateFocusManager());
  }
}
}  // namespace ttc
