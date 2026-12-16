// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_controller_impl.h"

#import "base/memory/ptr_util.h"
#import "ios/chrome/browser/broadcaster/ui_bundled/chrome_broadcaster.h"
#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_controller_observer.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_system_notification_observer.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/fullscreen/toolbars_size.h"

// static
std::unique_ptr<FullscreenController> FullscreenController::Create(
    Browser* browser) {
  return base::WrapUnique(new FullscreenControllerImpl(browser));
}

FullscreenControllerImpl::FullscreenControllerImpl(Browser* browser)
    : FullscreenController(browser),
      broadcaster_([[ChromeBroadcaster alloc] init]),
      model_(std::make_unique<FullscreenModel>()),
      mediator_(this, model_.get()),
      web_state_list_observer_(this, model_.get(), &mediator_),
      notification_observer_([[FullscreenSystemNotificationObserver alloc]
          initWithController:this
                    mediator:&mediator_]) {
  CHECK(broadcaster_);
}

FullscreenControllerImpl::~FullscreenControllerImpl() {
  mediator_.Disconnect();
  web_state_list_observer_.Disconnect();
  [notification_observer_ disconnect];
}

ChromeBroadcaster* FullscreenControllerImpl::broadcaster() {
  return broadcaster_;
}

void FullscreenControllerImpl::AddObserver(
    FullscreenControllerObserver* observer) {
  mediator_.AddObserver(observer);
}

void FullscreenControllerImpl::RemoveObserver(
    FullscreenControllerObserver* observer) {
  mediator_.RemoveObserver(observer);
}

bool FullscreenControllerImpl::IsEnabled() const {
  return model_->enabled();
}

void FullscreenControllerImpl::IncrementDisabledCounter() {
  model_->IncrementDisabledCounter();
}

void FullscreenControllerImpl::DecrementDisabledCounter() {
  model_->DecrementDisabledCounter();
}

bool FullscreenControllerImpl::ResizesScrollView() const {
  return model_->ResizesScrollView();
}

void FullscreenControllerImpl::BrowserTraitCollectionChangedBegin() {
  mediator_.SetIsBrowserTraitCollectionUpdating(true);
}

void FullscreenControllerImpl::BrowserTraitCollectionChangedEnd() {
  mediator_.SetIsBrowserTraitCollectionUpdating(false);
}

CGFloat FullscreenControllerImpl::GetProgress() const {
  return model_->progress();
}

UIEdgeInsets FullscreenControllerImpl::GetMinViewportInsets() const {
  return model_->min_toolbar_insets();
}

UIEdgeInsets FullscreenControllerImpl::GetMaxViewportInsets() const {
  return model_->max_toolbar_insets();
}

UIEdgeInsets FullscreenControllerImpl::GetCurrentViewportInsets() const {
  return model_->current_toolbar_insets();
}

bool FullscreenControllerImpl::IsScrolledToBottomForTesting() const {
  return model_->is_scrolled_to_bottom();
}

void FullscreenControllerImpl::EnterFullscreen() {
  mediator_.EnterFullscreen();
}

// Needs to be cleanup.
void FullscreenControllerImpl::ExitFullscreen() {
  mediator_.ExitFullscreen(FullscreenModeTransitionTrigger::kForcedByCode);
}

void FullscreenControllerImpl::ExitFullscreen(
    FullscreenModeTransitionTrigger fullscreen_exit_trigger) {
  mediator_.ExitFullscreen(fullscreen_exit_trigger);
}

void FullscreenControllerImpl::ExitFullscreenWithoutAnimation() {
  mediator_.ExitFullscreenWithoutAnimation();
}

bool FullscreenControllerImpl::IsForceFullscreenMode() const {
  return model_->IsForceFullscreenMode();
}

void FullscreenControllerImpl::EnterForceFullscreenMode(
    bool insets_update_enabled,
    FullscreenModeTransitionTrigger trigger) {
  mediator_.ForceEnterFullscreen(insets_update_enabled, trigger);
}

void FullscreenControllerImpl::ExitForceFullscreenMode(
    FullscreenModeTransitionTrigger trigger) {
  if (!IsForceFullscreenMode()) {
    return;
  }
  mediator_.ForceExitFullscreen(trigger);
}

void FullscreenControllerImpl::ResizeHorizontalViewport() {
  // TODO(crbug.com/40143738) this hack temporarily force change webview's
  // width insets to trigger a width recomputation of its content. It will cause
  // two relayouts.
  mediator_.ResizeHorizontalInsets();
}

void FullscreenControllerImpl::SetToolbarsSize(ToolbarsSize* toolbars_size) {
  toolbars_size_ = toolbars_size;
  model_->SetToolbarsSize(toolbars_size);
}

ToolbarsSize* FullscreenControllerImpl::GetToolbarsSize() const {
  return toolbars_size_;
}
