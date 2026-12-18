// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_INPUT_PROTECTION_WINDOW_ACTIVATION_INPUT_PROTECTION_POLICY_H_
#define UI_VIEWS_INPUT_PROTECTION_WINDOW_ACTIVATION_INPUT_PROTECTION_POLICY_H_

#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "ui/views/input_protection/input_protection_policy.h"
#include "ui/views/views_export.h"
#include "ui/views/widget/widget_observer.h"

namespace views {

class Widget;
class View;
class InputEventActivationProtector;

// An implementation of `InputProtectionPolicy` that protects widgets against
// unintended interaction following window activation (configured via
// `ActivationTrigger`).
//
// Under `kOnAnyActivation`, intra-tree activations targeting the host or target
// widget also re-arm the cooldown; this defense-in-depth trade-off is
// intentional because `Widget::IsTreeActive()` currently bounces across
// open-widget focus handoffs (see crbug.com/592773288).
class VIEWS_EXPORT WindowActivationInputProtectionPolicy final
    : public InputProtectionPolicy,
      public WidgetObserver {
 public:
  // Controls which widget activation transitions arm the input protection
  // cooldown.
  enum class ActivationTrigger {
    // Arm when the target widget activates after its primary window widget was
    // previously invisible (e.g., a child dialog suddenly appearing and
    // stealing focus).
    kAfterParentInvisible,
    // Arm whenever either the target widget or its primary window widget
    // becomes active (ignoring unrelated sibling popups). Covers dialogs that
    // remain visible while their host window is deactivated and later
    // reactivated across Aura child widgets, macOS sheets, desktop widgets,
    // and unparented anchored bubbles.
    kOnAnyActivation,
  };

  // `widget` must be non-null and is observed by this policy (along with its
  // primary window widget, if distinct).
  explicit WindowActivationInputProtectionPolicy(
      Widget* widget,
      ActivationTrigger trigger = ActivationTrigger::kAfterParentInvisible);
  ~WindowActivationInputProtectionPolicy() override;

  // InputProtectionPolicy:
  bool IsPossiblyUnintendedInteraction(
      const ui::Event& event,
      const View* target_view,
      const InputEventActivationProtector& protector) override;
  void OnProtectionStopped() override;
  void OnProtectionReset() override;

  // WidgetObserver:
  void OnWidgetActivationChanged(Widget* widget, bool active) override;
  void OnWidgetVisibilityChanged(Widget* widget, bool visible) override;
  void OnWidgetDestroying(Widget* widget) override;

 private:
  const ActivationTrigger trigger_;

  // True if the widget requires input protection when it next becomes active
  // (used for `ActivationTrigger::kAfterParentInvisible`).
  bool needs_activation_protection_ = false;

  // The timestamp when the widget was last protected.
  base::TimeTicks widget_protected_time_stamp_;

  // Observation of the target widget.
  base::ScopedObservation<Widget, WidgetObserver> widget_observation_{this};

  // Observation of the primary window widget when it differs from the target
  // widget.
  base::ScopedObservation<Widget, WidgetObserver> parent_observation_{this};
};

}  // namespace views

#endif  // UI_VIEWS_INPUT_PROTECTION_WINDOW_ACTIVATION_INPUT_PROTECTION_POLICY_H_
