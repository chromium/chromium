// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// IWYU pragma: private, include "third_party/jni_zero/jni_zero.h"

#ifndef JNI_ZERO_LOGGING_H_
#define JNI_ZERO_LOGGING_H_

#if defined(JNI_ZERO_BUILD_WITH_CHROMIUM)
#include "base/immediate_crash.h"
#endif

#include "third_party/jni_zero/compiler_specific.h"

#if defined(NDEBUG) && !defined(DCHECK_ALWAYS_ON)
#define JNI_ZERO_DCHECK_IS_ON() false
#else
#define JNI_ZERO_DCHECK_IS_ON() true
#endif

// Simplified version of Google's logging. Adapted from perfetto's
// implementation.
namespace jni_zero {

enum LogLev { kLogInfo = 0, kLogError, kLogFatal };

struct LogMessageCallbackArgs {
  LogLev level;
  int line;
  const char* filename;
  const char* message;
};

using LogMessageCallback = void (*)(LogMessageCallbackArgs);

// This is not thread safe and must be called before using tracing from other
// threads. If the callback returns on kLogFatal, JNI_ZERO_CHECK still crashes
// whereas JNI_ZERO_FLOG returns.
void SetLogMessageCallback(LogMessageCallback callback);

void LogMessage(LogLev, const char* fname, int line, const char* fmt, ...)
    __attribute__((__format__(__printf__, 4, 5)));

// Logs a fatal JNI_ZERO_CHECK(expr) failure and terminates, even if a custom
// LogMessageCallback returns. Marked noreturn and cold so failed checks do not
// force callers to preserve registers or keep redundant dominated checks.
[[noreturn, gnu::cold]] void CheckFailed(const char* fname,
                                         int line,
                                         const char* expr);

#if defined(JNI_ZERO_BUILD_WITH_CHROMIUM)
#define JNI_ZERO_IMMEDIATE_CRASH() base::ImmediateCrash()
#else
#define JNI_ZERO_IMMEDIATE_CRASH() \
  do {                             \
    __builtin_trap();              \
    __builtin_unreachable();       \
  } while (0)
#endif
#define JNI_ZERO_XLOG(level, fmt, ...)            \
  JNI_ZERO_UNSAFE_BUFFERS(::jni_zero::LogMessage( \
      level, __FILE_NAME__, __LINE__, fmt, ##__VA_ARGS__))
#define JNI_ZERO_ILOG(fmt, ...) \
  JNI_ZERO_XLOG(::jni_zero::kLogInfo, fmt, ##__VA_ARGS__)
#define JNI_ZERO_ELOG(fmt, ...) \
  JNI_ZERO_XLOG(::jni_zero::kLogError, fmt, ##__VA_ARGS__)
#define JNI_ZERO_FLOG(fmt, ...) \
  JNI_ZERO_XLOG(::jni_zero::kLogFatal, fmt, ##__VA_ARGS__)

#define JNI_ZERO_CHECK(x)                                   \
  do {                                                      \
    if (__builtin_expect(!(x), 0)) {                        \
      ::jni_zero::CheckFailed(__FILE_NAME__, __LINE__, #x); \
    }                                                       \
  } while (0)
#if JNI_ZERO_DCHECK_IS_ON()
#define JNI_ZERO_DCHECK(x) JNI_ZERO_CHECK(x)
#else
#define JNI_ZERO_DCHECK(x) \
  do {                     \
  } while (false && (x))
#endif
}  // namespace jni_zero

#endif  // JNI_ZERO_LOGGING_H_
