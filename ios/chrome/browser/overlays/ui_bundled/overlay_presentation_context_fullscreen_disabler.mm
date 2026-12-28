// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/overlays/ui_bundled/overlay_presentation_context_fullscreen_disabler.h"

#import "base/check.h"
#import "base/notreached.h"
#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/scoped_fullscreen_disabler.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"

namespace {

// Returns the fullscreen transition trigger for overlays presented at
// `modality`.
FullscreenModeTransitionTrigger FullscreenTriggerForModality(
    OverlayModality modality) {
  switch (modality) {
    case OverlayModality::kWebContentArea:
      return FullscreenModeTransitionTrigger::kDisabledByOverlay;
    case OverlayModality::kInfobarBanner:
    case OverlayModality::kInfobarModal:
      return FullscreenModeTransitionTrigger::kDisabledByInfobar;
    case OverlayModality::kTesting:
      return FullscreenModeTransitionTrigger::kForcedByCode;
    case OverlayModality::kWatermark:
      // Watermarks never disable fullscreen (guarded in the constructor).
      NOTREACHED();
  }
  NOTREACHED();
}

}  // namespace

#pragma mark - OverlayContainerFullscreenDisabler

OverlayContainerFullscreenDisabler::OverlayContainerFullscreenDisabler(
    Browser* browser,
    OverlayModality modality)
    : fullscreen_disabler_(browser, modality) {}

OverlayContainerFullscreenDisabler::~OverlayContainerFullscreenDisabler() =
    default;

#pragma mark - OverlayContainerFullscreenDisabler::FullscreenDisabler

OverlayContainerFullscreenDisabler::FullscreenDisabler::FullscreenDisabler(
    Browser* browser,
    OverlayModality modality)
    : browser_(browser) {
  // Watermarks are passive, non-interactive, and persistent, so showing them
  // should not disable fullscreen.
  if (modality == OverlayModality::kWatermark) {
    return;
  }
  OverlayPresenter* overlay_presenter =
      OverlayPresenter::FromBrowser(browser, modality);
  DCHECK(overlay_presenter);
  scoped_observation_.Observe(overlay_presenter);
}

OverlayContainerFullscreenDisabler::FullscreenDisabler::~FullscreenDisabler() =
    default;

void OverlayContainerFullscreenDisabler::FullscreenDisabler::WillShowOverlay(
    OverlayPresenter* presenter,
    OverlayRequest* request,
    bool initial_presentation) {
  id<FullscreenCommands> handler =
      HandlerForProtocol(browser_->GetCommandDispatcher(), FullscreenCommands);
  disabler_ = std::make_unique<ScopedFullscreenDisabler>(
      handler, FullscreenTriggerForModality(presenter->GetModality()));
}

void OverlayContainerFullscreenDisabler::FullscreenDisabler::DidHideOverlay(
    OverlayPresenter* presenter,
    OverlayRequest* request) {
  disabler_ = nullptr;
}

void OverlayContainerFullscreenDisabler::FullscreenDisabler::
    OverlayPresenterDestroyed(OverlayPresenter* presenter) {
  DCHECK(scoped_observation_.IsObservingSource(presenter));
  scoped_observation_.Reset();
  disabler_ = nullptr;
}
