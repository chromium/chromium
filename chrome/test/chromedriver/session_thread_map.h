// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_TEST_CHROMEDRIVER_SESSION_THREAD_MAP_H_
#define CHROME_TEST_CHROMEDRIVER_SESSION_THREAD_MAP_H_

#include <map>
#include <memory>
#include <string>

#include "base/memory/scoped_refptr.h"
#include "base/threading/thread.h"
#include "chrome/test/chromedriver/session_abort_controller.h"

// Info related to session threads, one instance per session. This object should
// only be accessed on the main thread.
class SessionThreadInfo {
 public:
  SessionThreadInfo(const std::string& name, bool w3c_mode);

  SessionThreadInfo(const SessionThreadInfo&) = delete;
  SessionThreadInfo& operator=(const SessionThreadInfo&) = delete;

  ~SessionThreadInfo();

  base::Thread* thread() { return &thread_; }
  bool w3cMode() const { return w3c_mode_; }
  // The session thread shares this controller. The controller is thread-safe.
  scoped_refptr<SessionAbortController> abort_controller() const {
    return abort_controller_;
  }

 private:
  base::Thread thread_;
  bool w3c_mode_;
  scoped_refptr<SessionAbortController> abort_controller_;
};

using SessionThreadMap =
    std::map<std::string, std::unique_ptr<SessionThreadInfo>>;

#endif  // CHROME_TEST_CHROMEDRIVER_SESSION_THREAD_MAP_H_
