// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/interaction/interactive_android_test.h"

#include "base/check_op.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/test/interaction/interaction_test_util_android.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/interactive_test_internal.h"
#include "ui/base/interaction/safe_castable.h"

namespace {

class InteractiveAndroidTestPrivate
    : public ui::test::internal::InteractiveTestPrivateFrameworkBase {
 public:
  DECLARE_SAFE_CAST_TARGET()

  explicit InteractiveAndroidTestPrivate(
      ui::test::internal::InteractiveTestPrivate& test_impl)
      : ui::test::internal::InteractiveTestPrivateFrameworkBase(test_impl) {
    InteractionTestUtilAndroid::PopulateSimulators(test_impl.test_util());
  }
  ~InteractiveAndroidTestPrivate() override = default;
};

DEFINE_SAFE_CAST_TARGET(InteractiveAndroidTestPrivate)

}  // namespace

InteractiveAndroidTestApi::InteractiveAndroidTestApi() {
  private_test_impl()
      .MaybeRegisterFrameworkImpl<InteractiveAndroidTestPrivate>();
}

InteractiveAndroidTestApi::~InteractiveAndroidTestApi() = default;

namespace internal {

ui::ElementContext GetDefaultAndroidContext() {
  auto* const element_tracker = ui::ElementTracker::GetElementTracker();

  // Attempt to get the existing browser view element. There should be no more
  // than one at test start. Then return its context.
  auto els = element_tracker->GetAllMatchingElementsInAnyContext(
      kBrowserViewElementId);
  CHECK_LE(els.size(), 1U);
  if (!els.empty()) {
    return els[0]->context();
  }

  // If that doesn't work, wait until the element is registered and visible,
  // then return its context.
  ui::ElementContext context;
  base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
  auto sub = element_tracker->AddElementShownInAnyContextCallback(
      kBrowserViewElementId,
      base::BindLambdaForTesting([&](ui::TrackedElement* found) {
        context = found->context();
        run_loop.Quit();
      }));
  run_loop.Run();
  CHECK(context);
  return context;
}

}  // namespace internal
