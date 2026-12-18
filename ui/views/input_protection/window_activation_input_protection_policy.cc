// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/input_protection/window_activation_input_protection_policy.h"

#include "base/check.h"
#include "ui/events/event.h"
#include "ui/views/input_event_activation_protector.h"
#include "ui/views/widget/widget.h"

namespace views {

WindowActivationInputProtectionPolicy::WindowActivationInputProtectionPolicy(
    Widget* widget,
    ActivationTrigger trigger)
    : trigger_(trigger) {
  CHECK(widget);
  Widget* parent = widget->GetPrimaryWindowWidget();
  switch (trigger_) {
    case ActivationTrigger::kAfterParentInvisible:
      if (!parent || parent == widget) {
        return;
      }
      widget_observation_.Observe(widget);
      parent_observation_.Observe(parent);
      needs_activation_protection_ = !parent->IsVisible();
      return;
    case ActivationTrigger::kOnAnyActivation:
      if (widget->IsClosed() || !parent) {
        return;
      }
      widget_observation_.Observe(widget);
      if (parent != widget) {
        parent_observation_.Observe(parent);
      }
      return;
  }
}

WindowActivationInputProtectionPolicy::
    ~WindowActivationInputProtectionPolicy() = default;

bool WindowActivationInputProtectionPolicy::IsPossiblyUnintendedInteraction(
    const ui::Event& event,
    const View* target_view,
    const InputEventActivationProtector& protector) {
  if (widget_protected_time_stamp_.is_null()) {
    return false;
  }

  return event.time_stamp() <
         widget_protected_time_stamp_ + protector.cooldown_interval();
}

void WindowActivationInputProtectionPolicy::OnProtectionStopped() {
  widget_protected_time_stamp_ = base::TimeTicks();
}

void WindowActivationInputProtectionPolicy::OnProtectionReset() {
  if (!widget_protected_time_stamp_.is_null()) {
    widget_protected_time_stamp_ = base::TimeTicks::Now();
  }
}

void WindowActivationInputProtectionPolicy::OnWidgetActivationChanged(
    Widget* widget,
    bool active) {
  if (!active) {
    return;
  }
  Widget* target_widget = widget_observation_.GetSource();
  if (!target_widget) {
    return;
  }
  switch (trigger_) {
    case ActivationTrigger::kAfterParentInvisible:
      if (widget != target_widget || !needs_activation_protection_) {
        return;
      }
      widget_protected_time_stamp_ = base::TimeTicks::Now();
      needs_activation_protection_ = false;
      return;
    case ActivationTrigger::kOnAnyActivation:
      if (target_widget->IsClosed()) {
        return;
      }
      if (widget == target_widget ||
          widget == parent_observation_.GetSource()) {
        widget_protected_time_stamp_ = base::TimeTicks::Now();
      }
      return;
  }
}

void WindowActivationInputProtectionPolicy::OnWidgetVisibilityChanged(
    Widget* widget,
    bool visible) {
  if (trigger_ != ActivationTrigger::kAfterParentInvisible) {
    return;
  }
  if (widget != parent_observation_.GetSource() || visible) {
    return;
  }

  needs_activation_protection_ = true;
}

void WindowActivationInputProtectionPolicy::OnWidgetDestroying(Widget* widget) {
  if (widget_observation_.IsObservingSource(widget)) {
    widget_observation_.Reset();
    parent_observation_.Reset();
  } else if (parent_observation_.IsObservingSource(widget)) {
    parent_observation_.Reset();
  }
}

}  // namespace views
