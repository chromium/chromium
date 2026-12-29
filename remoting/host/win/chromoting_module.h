// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_WIN_CHROMOTING_MODULE_H_
#define REMOTING_HOST_WIN_CHROMOTING_MODULE_H_

#include <optional>

#include "base/functional/callback_forward.h"
#include "base/memory/scoped_refptr.h"
#include "base/win/access_token.h"
#include "base/win/scoped_com_initializer.h"
#include "base/win/windows_types.h"

namespace remoting {

class AutoThreadTaskRunner;

// ChromotingModule runs a MessageLoop allowing Chromium code to post tasks to
// it. Unlike traditional COM servers, ChromotingModule shuts itself down
// immediately once the last COM object is released.
//
// If the main thread stops running tasks for too long, e.g. because the RDP
// ActiveX control hosted by this process is hung, the process crashes itself.
// This releases clients that are blocked on synchronous calls into this
// process, and keeps hung processes from lingering forever.
class ChromotingModule {
 public:
  ChromotingModule();

  ChromotingModule(const ChromotingModule&) = delete;
  ChromotingModule& operator=(const ChromotingModule&) = delete;

  ~ChromotingModule();

  // Returns the task runner used by the module. Returns nullptr if the task
  // runner hasn't been registered yet or if the server is shutting down.
  static scoped_refptr<AutoThreadTaskRunner> task_runner();

  // Registers COM classes and runs the main message loop until there are no
  // components using it.
  bool Run();

 private:
  // Used to initialize COM library.
  base::win::ScopedCOMInitializer com_initializer_;
};

// Lowers the current process token's integrity level to Medium IL if it is
// currently higher. Safe to call multiple times (idempotent once at or below
// Medium IL).
bool LowerRdpProcessIntegrityLevel();

// Callback that opens a token with TOKEN_QUERY plus `desired_access` (e.g., 0
// for query-only, or TOKEN_ADJUST_DEFAULT when lowering integrity level).
using ProcessTokenOpener =
    base::RepeatingCallback<std::optional<base::win::AccessToken>(
        ACCESS_MASK desired_access)>;

// Exposed for unit tests to exercise integrity-level lowering on the current
// process (typically inside a MULTIPROCESS_TEST_MAIN child) or against an
// isolated duplicated token without mutating the test process's own token.
bool LowerProcessIntegrityLevelForTesting(DWORD max_level);
bool LowerProcessIntegrityLevelForTesting(DWORD max_level,
                                          const ProcessTokenOpener& open_token);

}  // namespace remoting

#endif  // REMOTING_HOST_WIN_CHROMOTING_MODULE_H_
