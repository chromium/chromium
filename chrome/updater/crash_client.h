// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_UPDATER_CRASH_CLIENT_H_
#define CHROME_UPDATER_CRASH_CLIENT_H_

#include "base/no_destructor.h"
#include "base/sequence_checker.h"

namespace updater {

enum class UpdaterScope;

// This class manages interaction with the crash reporter.
class CrashClient {
 public:
  CrashClient(const CrashClient&) = delete;
  CrashClient& operator=(const CrashClient&) = delete;

  static CrashClient* GetInstance();

  // Initializes collection and upload of crash reports.
  [[nodiscard]] bool InitializeCrashReporting(UpdaterScope updater_scope);

 private:
  friend class base::NoDestructor<CrashClient>;

  CrashClient();
  ~CrashClient();

  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace updater

#endif  // CHROME_UPDATER_CRASH_CLIENT_H_
