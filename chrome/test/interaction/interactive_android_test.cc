// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/interaction/interactive_android_test.h"

#include "chrome/test/interaction/interaction_test_util_android.h"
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
