// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_UPDATER_CRASH_REPORTER_H_
#define CHROME_UPDATER_CRASH_REPORTER_H_

#include <string>

namespace updater {

enum class UpdaterScope;

// How `StartCrashReporter()` starts the crash handler.
enum class CrashHandlerStart {
  // Returns once the handler has started.
  kWait,
  // Windows only. Returns without waiting for the handler to start; crashes in
  // the meantime wait for it, and a later startup failure is only logged.
  kAsync,
};

// Starts a new instance of this executable running as the crash reporter
// process. `start` must be `CrashHandlerStart::kWait` on platforms other than
// Windows.
void StartCrashReporter(UpdaterScope updater_scope,
                        const std::string& version,
                        CrashHandlerStart start);

// Runs the crash reporter message loop within the current process. On return,
// the current process should exit.
int CrashReporterMain();

}  // namespace updater

#endif  // CHROME_UPDATER_CRASH_REPORTER_H_
