// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdio>
#include <string>
#include <vector>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/jni_zero.h"

namespace jni_zero {
namespace {

struct CapturedLog {
  LogLev level;
  int line;
  std::string filename;
  std::string message;
};

TEST(JniZeroLoggingTest, LogsUseBasename) {
  // Assumes no prior callback is installed and no other thread logs here, since
  // SetLogMessageCallback() is unsynchronized and does not return the old one.
  static std::vector<CapturedLog>* active_logs = nullptr;
  std::vector<CapturedLog> logs;
  active_logs = &logs;
  SetLogMessageCallback([](LogMessageCallbackArgs args) {
    active_logs->push_back(
        {args.level, args.line, args.filename, args.message});
  });

  int info_line = __LINE__ + 1;
  JNI_ZERO_ILOG("hello %d", 7);
  int error_line = __LINE__ + 1;
  JNI_ZERO_ELOG("oops");
  JNI_ZERO_CHECK(true);

  SetLogMessageCallback(nullptr);
  active_logs = nullptr;

  ASSERT_EQ(2u, logs.size());
  EXPECT_EQ(kLogInfo, logs[0].level);
  EXPECT_EQ(info_line, logs[0].line);
  EXPECT_EQ("logging_unittest.cc", logs[0].filename);
  EXPECT_EQ("hello 7", logs[0].message);

  EXPECT_EQ(kLogError, logs[1].level);
  EXPECT_EQ(error_line, logs[1].line);
  EXPECT_EQ("logging_unittest.cc", logs[1].filename);
  EXPECT_EQ("oops", logs[1].message);
}

TEST(JniZeroLoggingDeathTest, CheckFailureLogsBasenameAndCrashesWithCallback) {
  EXPECT_DEATH_IF_SUPPORTED(
      {
        SetLogMessageCallback([](LogMessageCallbackArgs args) {
          // SAFETY: LogMessage() passes NUL-terminated args.filename and
          // args.message; fprintf avoids heap allocation after fork() (though
          // it still acquires stderr's FILE lock).
          JNI_ZERO_UNSAFE_BUFFERS(std::fprintf(
              stderr, "fatal=%d file=%s msg=%s\n",
              args.level == kLogFatal ? 1 : 0, args.filename, args.message));
        });
        JNI_ZERO_CHECK(1 == 2);
      },
      "fatal=1 file=logging_unittest\\.cc msg=JNI_ZERO_CHECK\\(1 == 2\\)");
}

}  // namespace
}  // namespace jni_zero
