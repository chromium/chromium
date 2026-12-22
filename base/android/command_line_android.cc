// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "base/android/command_line_android.h"

#include "base/android/jni_string.h"
#include "base/command_line.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "base/command_line_jni/CommandLine_jni.h"

using base::CommandLine;

namespace {

void AppendToCommandLine(std::vector<std::string>& vec, bool includes_program) {
  if (!includes_program) {
    vec.insert(vec.begin(), std::string());
  }
  CommandLine extra_command_line(vec);
  CommandLine::ForCurrentProcess()->AppendArguments(extra_command_line,
                                                    includes_program);
}

}  // namespace

static bool JNI_CommandLine_HasSwitch(const std::string& switch_string) {
  return CommandLine::ForCurrentProcess()->HasSwitch(switch_string);
}

static std::string JNI_CommandLine_GetSwitchValue(
    const std::string& switch_string) {
  return CommandLine::ForCurrentProcess()->GetSwitchValueNative(switch_string);
}

static CommandLine::SwitchMap JNI_CommandLine_GetSwitches() {
  return CommandLine::ForCurrentProcess()->GetSwitches();
}

static void JNI_CommandLine_AppendSwitchWithValue(
    const std::string& switch_string,
    const std::string& value_string) {
  CommandLine::ForCurrentProcess()->AppendSwitchASCII(switch_string,
                                                      value_string);
}

static void JNI_CommandLine_AppendSwitchesAndArguments(
    std::vector<std::string>&& vec) {
  AppendToCommandLine(vec, false);
}

static void JNI_CommandLine_RemoveSwitch(const std::string& switch_string) {
  CommandLine::ForCurrentProcess()->RemoveSwitch(switch_string);
}

static void JNI_CommandLine_Init(std::vector<std::string>&& init_command_line) {
  base::android::CommandLineInit(init_command_line);
}

namespace base::android {
void CommandLineInit(std::vector<std::string>& command_line) {
  // TODO(port): Make an overload of Init() that takes StringVector rather than
  // have to round-trip via AppendArguments.
  CommandLine::Init(0, nullptr);
  AppendToCommandLine(command_line, true);
}

bool WasFlagsLoadedFromFile(JNIEnv* env) {
  return CommandLineJni::wasFlagsLoadedFromFile(env);
}
}  // namespace base::android

DEFINE_JNI(CommandLine)
