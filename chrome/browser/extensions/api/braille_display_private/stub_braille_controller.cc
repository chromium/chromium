// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/braille_display_private/stub_braille_controller.h"

#include <memory>

#include "base/memory/singleton.h"

namespace extensions {
namespace api {
namespace braille_display_private {

StubBrailleController::StubBrailleController() = default;
StubBrailleController::~StubBrailleController() = default;

std::unique_ptr<DisplayState> StubBrailleController::GetDisplayState() {
  base::AutoLock lock(delegate_lock_);
  if (delegate_) {
    return delegate_->GetDisplayState();
  }
  return std::make_unique<DisplayState>();
}

void StubBrailleController::WriteDots(const std::vector<uint8_t>& cells,
                                      unsigned int cols,
                                      unsigned int rows) {
  base::AutoLock lock(delegate_lock_);
  if (delegate_) {
    delegate_->WriteDots(cells, cols, rows);
  }
}

void StubBrailleController::AddObserver(BrailleObserver* observer) {
  observers_.AddObserver(observer);
}

void StubBrailleController::RemoveObserver(BrailleObserver* observer) {
  observers_.RemoveObserver(observer);
}

void StubBrailleController::SetDelegate(BrailleController* delegate) {
  base::AutoLock lock(delegate_lock_);
  delegate_ = delegate;
}

void StubBrailleController::NotifyDisplayStateChanged(
    const DisplayState& display_state) {
  for (BrailleObserver& observer : observers_) {
    observer.OnBrailleDisplayStateChanged(display_state);
  }
}

void StubBrailleController::NotifyKeyEvent(const KeyEvent& event) {
  for (BrailleObserver& observer : observers_) {
    observer.OnBrailleKeyEvent(event);
  }
}

StubBrailleController* StubBrailleController::GetInstance() {
  return base::Singleton<
      StubBrailleController,
      base::LeakySingletonTraits<StubBrailleController>>::get();
}

// static
void BrailleController::SetInstanceForTesting(BrailleController* controller) {
  StubBrailleController::GetInstance()->SetDelegate(controller);
}

// static
void BrailleController::NotifyDisplayStateChangedForTesting(
    const DisplayState& display_state) {
  StubBrailleController::GetInstance()->NotifyDisplayStateChanged(
      display_state);
}

// static
void BrailleController::NotifyKeyEventForTesting(const KeyEvent& event) {
  StubBrailleController::GetInstance()->NotifyKeyEvent(event);
}

}  // namespace braille_display_private
}  // namespace api
}  // namespace extensions
