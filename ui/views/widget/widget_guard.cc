// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/widget/widget_guard.h"

#include <optional>

#include "base/not_fatal_until.h"
#include "base/notreached.h"
#include "ui/views/widget/widget.h"

namespace views {

WidgetGuard::WidgetGuard(Widget& widget,
                         std::optional<base::NotFatalUntil> not_fatal_until)
    : not_fatal_until_(not_fatal_until) {
  observation_.Observe(&widget);
}

WidgetGuard::~WidgetGuard() = default;

void WidgetGuard::OnWidgetDestroyed(Widget* widget) {
  if (not_fatal_until_) {
    NOTREACHED(not_fatal_until_.value())
        << "Widget " << widget->GetName()
        << " is being destroyed during the scope of a guard.";
    observation_.Reset();
  } else {
    NOTREACHED() << "Widget " << widget->GetName()
                 << " is being destroyed during the scope of a guard.";
  }
}

}  // namespace views
