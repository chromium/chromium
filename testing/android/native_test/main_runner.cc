// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <vector>

#include "base/android/jni_string.h"
#include "base/check.h"
#include "testing/android/native_test/native_test_util.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "testing/android/native_test/native_main_runner_jni/MainRunner_jni.h"

extern int main(int argc, char** argv);

namespace testing {
namespace android {

static int32_t JNI_MainRunner_RunMain(
    const std::vector<std::string>& command_line) {
  // Guards against process being reused.
  // In most cases, running main again will cause problems (static variables,
  // singletons, lazy instances won't be in the same state as a clean run).
  static bool alreadyRun = false;
  CHECK(!alreadyRun);
  alreadyRun = true;

  std::vector<char*> argv;
  int argc = ArgsToArgv(command_line, &argv);
  return main(argc, &argv[0]);
}

}  // namespace android
}  // namespace testing

DEFINE_JNI(MainRunner)
