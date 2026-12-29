// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_AURA_TEST_MOCK_WINDOW_OBSERVER_H_
#define UI_AURA_TEST_MOCK_WINDOW_OBSERVER_H_

#include <cstdint>

#include "base/scoped_observation.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/aura/window_observer.h"
#include "ui/compositor/property_change_reason.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/transform.h"

namespace aura {
class Window;
}  // namespace aura

namespace aura::test {
namespace internal {

// Intermediate base so MockWindowObserver can reset its ScopedObservation in
// OnWindowDestroyed() while still exposing OnWindowDestroyed() as a
// MOCK_METHOD.
class MockWindowObserverBase : public WindowObserver {
 public:
  MockWindowObserverBase();
  ~MockWindowObserverBase() override;

  // WindowObserver:
  MOCK_METHOD(void, OnWindowDestroyed, (Window*), (override));
};

}  // namespace internal

// A gmock WindowObserver for tests.
//
// Starts observing `window` on construction (or via `Observe()`) and
// automatically resets its observation when the window is destroyed, while
// still allowing expectations on both `OnWindowDestroying()` and
// `OnWindowDestroyed()`.
//
// Note: a mock action or callback must not delete this `MockWindowObserver`
// while it is running.
class MockWindowObserver : public internal::MockWindowObserverBase {
 public:
  MockWindowObserver();
  explicit MockWindowObserver(Window* window);
  MockWindowObserver(const MockWindowObserver&) = delete;
  MockWindowObserver& operator=(const MockWindowObserver&) = delete;
  ~MockWindowObserver() override;

  // Starts observing `window`. Must not already be observing a window.
  void Observe(Window* window);

  // Stops observing the current window, if any.
  void Reset();

  bool IsObserving() const { return observation_.IsObserving(); }

  // WindowObserver:
  MOCK_METHOD(void,
              OnWindowHierarchyChanging,
              (const HierarchyChangeParams&),
              (override));
  MOCK_METHOD(void,
              OnWindowHierarchyChanged,
              (const HierarchyChangeParams&),
              (override));
  MOCK_METHOD(void, OnWindowAdded, (Window*), (override));
  MOCK_METHOD(void, OnWillRemoveWindow, (Window*), (override));
  MOCK_METHOD(void, OnWindowRemoved, (Window*), (override));
  MOCK_METHOD(void, OnWindowParentChanged, (Window*, Window*), (override));
  MOCK_METHOD(void,
              OnWindowPropertyChanged,
              (Window*, const void*, intptr_t),
              (override));
  MOCK_METHOD(void, OnWindowVisibilityChanging, (Window*, bool), (override));
  MOCK_METHOD(void, OnWindowVisibilityChanged, (Window*, bool), (override));
  MOCK_METHOD(
      void,
      OnWindowBoundsChanged,
      (Window*, const gfx::Rect&, const gfx::Rect&, ui::PropertyChangeReason),
      (override));
  MOCK_METHOD(void,
              OnWindowTargetTransformChanging,
              (Window*, const gfx::Transform&),
              (override));
  MOCK_METHOD(void,
              OnWindowTransformed,
              (Window*, ui::PropertyChangeReason),
              (override));
  MOCK_METHOD(void,
              OnWindowOpacitySet,
              (Window*, ui::PropertyChangeReason),
              (override));
  MOCK_METHOD(void, OnWindowAlphaShapeSet, (Window*), (override));
  MOCK_METHOD(void,
              OnWindowTransparentChanged,
              (Window*, ui::PropertyChangeReason),
              (override));
  MOCK_METHOD(void, OnWindowStackingChanged, (Window*), (override));
  MOCK_METHOD(void, OnWindowDestroying, (Window*), (override));
  void OnWindowDestroyed(Window* window) final;
  MOCK_METHOD(void, OnWindowAddedToRootWindow, (Window*), (override));
  MOCK_METHOD(void,
              OnWindowRemovingFromRootWindow,
              (Window*, Window*),
              (override));
  MOCK_METHOD(void, OnWindowTitleChanged, (Window*), (override));
  MOCK_METHOD(void, OnWindowLayerRecreated, (Window*), (override));
  MOCK_METHOD(void, OnWindowOcclusionChanged, (Window*), (override));
  MOCK_METHOD(void, OnResizeLoopStarted, (Window*), (override));
  MOCK_METHOD(void, OnResizeLoopEnded, (Window*), (override));
  MOCK_METHOD(void, OnMoveLoopStarted, (Window*), (override));
  MOCK_METHOD(void, OnMoveLoopEnded, (Window*), (override));
  MOCK_METHOD(void,
              OnWindowOpaqueRegionsForOcclusionChanged,
              (Window*),
              (override));

 private:
  base::ScopedObservation<Window, WindowObserver> observation_{this};
};

// Most tests only care about the calls they set expectations on, so prefer this
// over a bare `MockWindowObserver`, which warns about every other call.
using NiceMockWindowObserver = testing::NiceMock<MockWindowObserver>;

}  // namespace aura::test

#endif  // UI_AURA_TEST_MOCK_WINDOW_OBSERVER_H_
