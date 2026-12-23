// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_BASE_CRASH_CRASHPAD_DATABASE_WIN_H_
#define REMOTING_BASE_CRASH_CRASHPAD_DATABASE_WIN_H_

namespace remoting {

// Returns true if the current process token's user SID is LocalSystem.
bool IsCurrentProcessLocalSystem();

// Returns true if the current process token's user SID is LocalService.
bool IsCurrentProcessLocalService();

}  // namespace remoting

#endif  // REMOTING_BASE_CRASH_CRASHPAD_DATABASE_WIN_H_
