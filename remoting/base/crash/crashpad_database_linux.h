// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_BASE_CRASH_CRASHPAD_DATABASE_LINUX_H_
#define REMOTING_BASE_CRASH_CRASHPAD_DATABASE_LINUX_H_

#include <stddef.h>
#include <sys/types.h>

#include <optional>

namespace remoting::internal {

// Test-only helper exposing `/proc/self/task` link-count conversion.
std::optional<size_t> ThreadCountFromProcTaskLinkCountForTesting(
    nlink_t link_count);

}  // namespace remoting::internal

#endif  // REMOTING_BASE_CRASH_CRASHPAD_DATABASE_LINUX_H_
