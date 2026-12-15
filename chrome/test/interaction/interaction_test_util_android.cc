// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/interaction/interaction_test_util_android.h"

#include <memory>

#include "base/logging.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/element_tracker_android.h"
#include "ui/base/interaction/interaction_test_util.h"
#include "ui/base/interaction/tracked_element_android.h"

namespace {

class InteractionTestUtilSimulatorAndroid
    : public ui::test::InteractionTestUtil::Simulator {
 public:
  InteractionTestUtilSimulatorAndroid() = default;
  ~InteractionTestUtilSimulatorAndroid() override = default;

  // ui::test::InteractionTestUtil::Simulator:
  ui::test::ActionResult PressButton(ui::TrackedElement* element,
                                     InputType input_type) override {
    return PerformClick(element, input_type);
  }
  ui::test::ActionResult SelectMenuItem(ui::TrackedElement* element,
                                        InputType input_type) override {
    return PerformClick(element, input_type);
  }
  ui::test::ActionResult DoDefaultAction(ui::TrackedElement* element,
                                         InputType input_type) override {
    return PerformClick(element, input_type);
  }

 private:
  ui::test::ActionResult PerformClick(ui::TrackedElement* element,
                                      InputType input_type) {
    if (!element || !element->IsA<ui::TrackedElementAndroid>()) {
      return ui::test::ActionResult::kNotAttempted;
    }

    // On Android, currently, we do not (yet) differentiate between different
    // input types. Rather than failing, for now just print a warning and use
    // default click (which is touch).
    if (input_type == InputType::kKeyboard || input_type == InputType::kMouse) {
      LOG(WARNING)
          << "Requested input type " << input_type
          << " but that is not yet supported; using default action instead.";
    }

    return ui::ElementTrackerAndroid::GetInstance()->ClickElementForTesting(
               element->AsA<ui::TrackedElementAndroid>())
               ? ui::test::ActionResult::kSucceeded
               : ui::test::ActionResult::kFailed;
  }
};

}  // namespace

// static
void InteractionTestUtilAndroid::PopulateSimulators(
    ui::test::InteractionTestUtil& test_util) {
  test_util.AddSimulator(
      std::make_unique<InteractionTestUtilSimulatorAndroid>());
}
