// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/interaction/element_tracker_android.h"

#include "base/strings/stringprintf.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/test/interaction/interactive_android_test.h"
#include "content/public/test/browser_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/expect_call_in_scope.h"
#include "ui/base/interaction/interactive_test.h"

namespace ui {

class ElementTrackerAndroidBrowserTest : public InteractiveAndroidTest {
 public:
  ElementTrackerAndroidBrowserTest() = default;
  ~ElementTrackerAndroidBrowserTest() override = default;

  bool IsVisible(ui::ElementIdentifier id) {
    return ElementTracker::GetElementTracker()->IsElementVisible(
        id, private_test_impl().default_context());
  }

  auto CheckVisible(ui::ElementIdentifier id, bool expected) {
    auto step = expected ? WaitForShow(id) : WaitForHide(id);
    step.SetDescription(base::StringPrintf("CheckVisible(%s, %d)",
                                           id.GetName().c_str(), expected));
    return step;
  }
};

IN_PROC_BROWSER_TEST_F(ElementTrackerAndroidBrowserTest,
                       CanWaitForAndroidElement) {
  RunTestSequence(WaitForShow(kLocationBarElementId));
}

IN_PROC_BROWSER_TEST_F(ElementTrackerAndroidBrowserTest,
                       CanClickAndroidElement) {
  // This button may be non-visible or disabled; force it to interactable.
  auto force_visibility =
      ui::ElementTrackerAndroid::GetInstance()
          ->ForceElementVisibilityForTesting(kToolbarBackButtonElementId);

  UNCALLED_MOCK_CALLBACK(ui::ElementTracker::Callback, activated);
  auto subscription = ui::ElementTracker::GetElementTracker()
                          ->AddElementActivatedInAnyContextCallback(
                              kToolbarBackButtonElementId, activated.Get());
  EXPECT_CALL(activated, Run);
  RunTestSequence(PressButton(kToolbarBackButtonElementId));
}

IN_PROC_BROWSER_TEST_F(ElementTrackerAndroidBrowserTest,
                       ForceElementVisibilityForTesting) {
  // This is an element that should be visible in most/all configurations. Wait
  // for it to be visible in order to ensure that initial events have been sent.
  RunTestSequence(WaitForShow(kLocationBarElementId));

  // The initial values of visibility may be different on different platforms.
  const bool initial_back_visibility = IsVisible(kToolbarBackButtonElementId);
  const bool initial_menu_visibility =
      IsVisible(kToolbarAppMenuButtonElementId);

  {
    const auto scope1 =
        ElementTrackerAndroid::GetInstance()->ForceElementVisibilityForTesting(
            kToolbarBackButtonElementId);

    RunTestSequence(
        CheckVisible(kToolbarBackButtonElementId, true),
        CheckVisible(kToolbarAppMenuButtonElementId, initial_menu_visibility));

    {
      // Verify the same element can be requested twice.
      const auto scope2 =
          ElementTrackerAndroid::GetInstance()
              ->ForceElementVisibilityForTesting(kToolbarBackButtonElementId);

      RunTestSequence(CheckVisible(kToolbarBackButtonElementId, true),
                      CheckVisible(kToolbarAppMenuButtonElementId,
                                   initial_menu_visibility));

      {
        // Nest a different element.
        const auto scope3 = ElementTrackerAndroid::GetInstance()
                                ->ForceElementVisibilityForTesting(
                                    kToolbarAppMenuButtonElementId);

        RunTestSequence(CheckVisible(kToolbarBackButtonElementId, true),
                        CheckVisible(kToolbarAppMenuButtonElementId, true));
      }

      RunTestSequence(CheckVisible(kToolbarBackButtonElementId, true),
                      CheckVisible(kToolbarAppMenuButtonElementId,
                                   initial_menu_visibility));
    }

    RunTestSequence(
        CheckVisible(kToolbarBackButtonElementId, true),
        CheckVisible(kToolbarAppMenuButtonElementId, initial_menu_visibility));
  }

  RunTestSequence(
      CheckVisible(kToolbarBackButtonElementId, initial_back_visibility),
      CheckVisible(kToolbarAppMenuButtonElementId, initial_menu_visibility));
}

}  // namespace ui
