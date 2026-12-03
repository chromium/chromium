// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/fullscreen/browser_window_fullscreen_controller.h"

#include "base/types/to_address.h"
#include "build/build_config.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/immersive/immersive_mode_controller.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/views/frame/browser_frame_view.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/platform_util.h"
#include "chrome/browser/ui/chromeos/locked_state/locked_state_controller.h"
#include "chrome/common/chrome_features.h"
#endif

DEFINE_USER_DATA(BrowserWindowFullscreenController);

namespace {

const BrowserFrameView* GetBrowserFrameView(BrowserWindowInterface* browser) {
  auto* browser_elements = BrowserElementsViews::From(browser);
  if (!browser_elements || !browser_elements->GetContext()) {
    return nullptr;
  }

  // Attempt to fetch the visible frame first if it exists.
  const BrowserFrameView* browser_frame_view =
      browser_elements->GetViewAs<BrowserFrameView>(kBrowserFrameElementId,
                                                    /*require_visible=*/true);

  if (!browser_frame_view) {
    // If not visible, fallback to fetching it regardless of visibility, as the
    // fullscreen controller may need to check frame state before the browser
    // has been shown.
    browser_frame_view = browser_elements->GetViewAs<BrowserFrameView>(
        kBrowserFrameElementId, /*require_visible=*/false);
  }

  return browser_frame_view;
}

}  // namespace

BrowserWindowFullscreenController::BrowserWindowFullscreenController(
    BrowserWindowInterface& browser)
    : browser_(browser),
      scoped_data_holder_(browser.GetUnownedUserDataHost(), *this) {}

BrowserWindowFullscreenController::~BrowserWindowFullscreenController() =
    default;

// static
BrowserWindowFullscreenController* BrowserWindowFullscreenController::From(
    BrowserWindowInterface* browser) {
  return browser
             ? ui::ScopedUnownedUserData<BrowserWindowFullscreenController>::
                   Get(browser->GetUnownedUserDataHost())
             : nullptr;
}

// static
const BrowserWindowFullscreenController*
BrowserWindowFullscreenController::From(const BrowserWindowInterface* browser) {
  return browser
             ? ui::ScopedUnownedUserData<BrowserWindowFullscreenController>::
                   Get(browser->GetUnownedUserDataHost())
             : nullptr;
}

bool BrowserWindowFullscreenController::ShouldHideUIForFullscreen() const {
  if (should_hide_ui_for_fullscreen_for_testing_.has_value()) {
    return should_hide_ui_for_fullscreen_for_testing_.value();
  }

  // Immersive mode needs UI for the slide-down top panel.
  BrowserWindowInterface* browser = base::to_address(browser_);
  if (auto* immersive_mode_controller = ImmersiveModeController::From(browser);
      immersive_mode_controller && immersive_mode_controller->IsEnabled()) {
    // Do not hide UI for immersive mode.
    return false;
  }

  const BrowserFrameView* browser_frame_view = GetBrowserFrameView(browser);
  if (!browser_frame_view) {
    // Do not hide UI by default.
    return false;
  }

  CHECK(browser_frame_view->GetWidget());
  return browser_frame_view->GetWidget()->IsFullscreen() &&
         browser_frame_view->ShouldHideTopUIInFullscreen();
}

bool BrowserWindowFullscreenController::IsForceFullscreen() const {
  return force_fullscreen_;
}

void BrowserWindowFullscreenController::SetForceFullscreen(
    bool force_fullscreen) {
  force_fullscreen_ = force_fullscreen;
}

// static
bool BrowserWindowFullscreenController::IsLockedFullscreen(
    const BrowserWindowInterface* browser) {
  const auto* controller = From(browser);
  if (!controller) {
    return false;
  }
#if BUILDFLAG(IS_CHROMEOS)
  BrowserWindowInterface* browser_window =
      base::to_address(controller->browser_);
  if (features::IsUseUnifiedLockedStateControllerEnabled()) {
    // Can be null during BrowserWindowFeatures::Init(), which constructs
    // earlier features before LockedStateController, as well as in unit tests.
    auto* locked_state_controller =
        chromeos::LockedStateController::From(browser_window);
    return locked_state_controller && locked_state_controller->IsLocked();
  }
  return platform_util::IsBrowserLockedFullscreen(browser_window);
#else
  return false;
#endif
}
