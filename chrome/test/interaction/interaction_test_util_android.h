// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_TEST_INTERACTION_INTERACTION_TEST_UTIL_ANDROID_H_
#define CHROME_TEST_INTERACTION_INTERACTION_TEST_UTIL_ANDROID_H_

namespace ui::test {
class InteractionTestUtil;
}

// Provides simulators for testing Android tracked elements.
class InteractionTestUtilAndroid {
 public:
  // Static class only.
  InteractionTestUtilAndroid() = delete;

  // Populates the appropriate simulators for an Android browser.
  static void PopulateSimulators(ui::test::InteractionTestUtil& test_util);
};

#endif  // CHROME_TEST_INTERACTION_INTERACTION_TEST_UTIL_ANDROID_H_
