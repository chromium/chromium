// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/wm/core/capture_controller.h"

#include <algorithm>
#include <optional>

#include "base/check_op.h"
#include "base/memory/raw_ptr.h"
#include "base/observer_list.h"
#include "ui/aura/client/capture_client_observer.h"
#include "ui/aura/client/capture_delegate.h"
#include "ui/aura/env.h"
#include "ui/aura/window.h"
#include "ui/aura/window_event_dispatcher.h"
#include "ui/aura/window_tree_host.h"

namespace wm {

// static
CaptureController* CaptureController::instance_ = nullptr;

////////////////////////////////////////////////////////////////////////////////
// CaptureController, public:

CaptureController::CaptureController()
    : capture_window_(nullptr), capture_delegate_(nullptr) {
  CHECK(!instance_, base::NotFatalUntil::M163);
  instance_ = this;
}

CaptureController::~CaptureController() {
  CHECK_EQ(instance_, this, base::NotFatalUntil::M163);
  instance_ = nullptr;
}

void CaptureController::Attach(aura::Window* root) {
  CHECK_EQ(0u, delegates_.count(root), base::NotFatalUntil::M163);
  delegates_[root] = root->GetHost()->dispatcher();
  aura::client::SetCaptureClient(root, this);
}

void CaptureController::Detach(aura::Window* root) {
  closing_roots_.erase(root);
  if (auto it = delegates_.find(root); it != delegates_.end()) {
    CHECK_NE(capture_delegate_.get(), it->second.get());
    delegates_.erase(it);
  }
  aura::client::SetCaptureClient(root, nullptr);
}

void CaptureController::PrepareForRootShutdown(aura::Window* root) {
  auto it = delegates_.find(root);
  if (it == delegates_.end()) {
    return;
  }
  closing_roots_.insert(root);
  if (capture_delegate_ == it->second ||
      (capture_window_ && capture_window_->GetRootWindow() == root)) {
    SetCapture(nullptr);
  }
}

void CaptureController::PrepareForShutdown() {
  CHECK(!destroying_, base::NotFatalUntil::M163);
  destroying_ = true;
  SetCapture(nullptr);
}

bool CaptureController::HasObserverForTesting(
    const aura::client::CaptureClientObserver* observer) const {
  return observers_.HasObserver(observer);
}

////////////////////////////////////////////////////////////////////////////////
// CaptureController, aura::client::CaptureClient implementation:

void CaptureController::SetCapture(aura::Window* new_capture_window) {
  if (new_capture_window && destroying_) {
    return;
  }

  if (capture_window_.get() == new_capture_window) {
    if (!new_capture_window && capture_delegate_) {
      aura::client::CaptureDelegate* old_delegate = capture_delegate_;
      capture_delegate_ = nullptr;
      ReleaseNativeCaptureIfRegistered(old_delegate);
    }
    return;
  }

  // Make sure window has a root window.
  CHECK(!new_capture_window || new_capture_window->GetRootWindow(),
        base::NotFatalUntil::M163);
  CHECK(!capture_window_ || capture_window_->GetRootWindow(),
        base::NotFatalUntil::M163);

  if (new_capture_window &&
      !CanRootTakeCapture(new_capture_window->GetRootWindow())) {
    return;
  }

  if (new_capture_window) {
    if (std::optional<aura::Window*> target =
            CancelActiveTouches(new_capture_window)) {
      new_capture_window = *target;
    } else {
      return;
    }
  }

  // Latch current capture state and delegates after touch cancellation, which
  // can re-entrantly change capture, destroy the old window, or detach a root.
  aura::Window* old_capture_window = capture_window_.get();
  base::WeakPtr<aura::Window> old_capture_window_weak = capture_window_;
  aura::client::CaptureDelegate* old_capture_delegate = capture_delegate_;

  // Copy the map in case it's modified out from under us.
  std::map<aura::Window*,
           raw_ptr<aura::client::CaptureDelegate, DanglingUntriaged>>
      delegates = delegates_;

  capture_window_ =
      new_capture_window ? new_capture_window->GetWeakPtrAsWindow() : nullptr;
  aura::Window* capture_root_window =
      capture_window_ ? capture_window_->GetRootWindow() : nullptr;
  capture_delegate_ = delegates_.find(capture_root_window) == delegates_.end()
                          ? nullptr
                          : delegates_[capture_root_window].get();

  // With more than one delegate (e.g. multiple displays), an earlier
  // UpdateCapture() call could cancel an existing capture and destroy
  // |old_capture_window|, causing a later UpdateCapture() call to access
  // a dangling pointer, so detect and handle it.
  for (const auto& it : delegates) {
    // A root can be detached while delegates are being notified; skip any that
    // are no longer registered.
    if (auto live_it = delegates_.find(it.first);
        live_it == delegates_.end() || live_it->second != it.second) {
      continue;
    }
    it.second->UpdateCapture(old_capture_window, new_capture_window);
    if (old_capture_window && !old_capture_window_weak) {
      old_capture_window = nullptr;
    }
  }

  if (capture_delegate_ != old_capture_delegate) {
    if (old_capture_delegate) {
      ReleaseNativeCaptureIfRegistered(old_capture_delegate);
    }
    if (capture_delegate_) {
      capture_delegate_->SetNativeCapture();
    }
  }

  observers_.Notify(&aura::client::CaptureClientObserver::OnCaptureChanged,
                    old_capture_window, capture_window_.get());
}

void CaptureController::ReleaseCapture(aura::Window* window) {
  if (capture_window_.get() != window) {
    return;
  }
  SetCapture(nullptr);
}

aura::Window* CaptureController::GetCaptureWindow() {
  return capture_window_.get();
}

aura::Window* CaptureController::GetGlobalCaptureWindow() {
  return capture_window_.get();
}

void CaptureController::AddObserver(
    aura::client::CaptureClientObserver* observer) {
  observers_.AddObserver(observer);
}

void CaptureController::RemoveObserver(
    aura::client::CaptureClientObserver* observer) {
  observers_.RemoveObserver(observer);
}

bool CaptureController::CanRootTakeCapture(aura::Window* root) const {
  return root && delegates_.contains(root) && !closing_roots_.contains(root);
}

std::optional<aura::Window*> CaptureController::CancelActiveTouches(
    aura::Window* new_capture_window) {
  base::WeakPtr<aura::Window> weak_window =
      new_capture_window->GetWeakPtrAsWindow();
  // Cancel touches not targeted to `new_capture_window`; this may re-entrantly
  // start shutdown, delete `new_capture_window`, or detach/close its root.
  aura::Env::GetInstance()->gesture_recognizer()->CancelActiveTouchesExcept(
      new_capture_window);
  if (destroying_) {
    return std::nullopt;
  }
  if (!weak_window) {
    new_capture_window = nullptr;
  } else if (!CanRootTakeCapture(new_capture_window->GetRootWindow())) {
    return std::nullopt;
  }
  if (capture_window_.get() == new_capture_window) {
    if (!new_capture_window && capture_delegate_) {
      SetCapture(nullptr);
    }
    return std::nullopt;
  }
  return new_capture_window;
}

void CaptureController::ReleaseNativeCaptureIfRegistered(
    aura::client::CaptureDelegate* delegate) {
  if (std::ranges::any_of(delegates_, [delegate](const auto& entry) {
        return entry.second == delegate;
      })) {
    delegate->ReleaseNativeCapture();
  }
}

////////////////////////////////////////////////////////////////////////////////
// ScopedCaptureClient:

ScopedCaptureClient::ScopedCaptureClient(aura::Window* root)
    : root_window_(root) {
  root->AddObserver(this);
  CaptureController::Get()->Attach(root);
}

ScopedCaptureClient::~ScopedCaptureClient() {
  Shutdown();
}

void ScopedCaptureClient::OnWindowDestroyed(aura::Window* window) {
  CHECK_EQ(window, root_window_, base::NotFatalUntil::M163);
  Shutdown();
}

void ScopedCaptureClient::Shutdown() {
  if (!root_window_)
    return;

  root_window_->RemoveObserver(this);
  CaptureController::Get()->Detach(root_window_);
  root_window_ = nullptr;
}

///////////////////////////////////////////////////////////////////////////////
// CaptureController::TestApi

void ScopedCaptureClient::TestApi::SetDelegate(
    aura::client::CaptureDelegate* delegate) {
  CaptureController::Get()->delegates_[client_->root_window_] = delegate;
}

}  // namespace wm
