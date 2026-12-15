// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_WIDGET_WIDGET_GUARD_H_
#define UI_VIEWS_WIDGET_WIDGET_GUARD_H_

#include <optional>

#include "base/memory/stack_allocated.h"
#include "base/scoped_observation.h"
#include "ui/views/views_export.h"
#include "ui/views/widget/widget_observer.h"

namespace base {
enum class NotFatalUntil;
}

namespace views {

class Widget;

// Ensures that the given `Widget` is not destroyed during the lifetime of the
// guard. Use this to enforce invariants where synchronous destruction during an
// operation is an error and should crash immediately rather than risk
// use-after-free.
//
// Like `ViewGuard` and `WebContentsGuard`, `WidgetGuard` triggers `NOTREACHED`
// immediately when `OnWidgetDestroyed` fires while the guard is in scope.
//
// Specify `not_fatal_until` to dump instead of crashing until that milestone.
class VIEWS_EXPORT [[maybe_unused, nodiscard]] WidgetGuard
    : public WidgetObserver {
  STACK_ALLOCATED();

 public:
  explicit WidgetGuard(
      Widget& widget,
      std::optional<base::NotFatalUntil> not_fatal_until = std::nullopt);

  WidgetGuard(const WidgetGuard&) = delete;
  WidgetGuard& operator=(const WidgetGuard&) = delete;

  ~WidgetGuard() override;

 private:
  // WidgetObserver:
  void OnWidgetDestroyed(Widget* widget) override;

  const std::optional<base::NotFatalUntil> not_fatal_until_;
  base::ScopedObservation<Widget, WidgetObserver> observation_{this};
};

}  // namespace views

#endif  // UI_VIEWS_WIDGET_WIDGET_GUARD_H_
