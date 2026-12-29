// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/aura/test/mock_window_observer.h"

#include "base/check.h"
#include "ui/aura/window.h"

namespace aura::test {
namespace internal {

MockWindowObserverBase::MockWindowObserverBase() = default;
MockWindowObserverBase::~MockWindowObserverBase() = default;

}  // namespace internal

MockWindowObserver::MockWindowObserver() = default;

MockWindowObserver::MockWindowObserver(Window* window) {
  Observe(window);
}

MockWindowObserver::~MockWindowObserver() = default;

void MockWindowObserver::Observe(Window* window) {
  CHECK(window);
  observation_.Observe(window);
}

void MockWindowObserver::Reset() {
  observation_.Reset();
}

void MockWindowObserver::OnWindowDestroyed(Window* window) {
  observation_.Reset();
  internal::MockWindowObserverBase::OnWindowDestroyed(window);
}

}  // namespace aura::test
