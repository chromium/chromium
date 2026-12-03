// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_QUIC_QUIC_TASK_RUNNER_H_
#define NET_QUIC_QUIC_TASK_RUNNER_H_

#include "base/memory/scoped_refptr.h"
#include "net/base/net_export.h"
#include "net/base/request_priority.h"

namespace base {
class SingleThreadTaskRunner;
}  // namespace base

namespace net {

// Retrieves a task runner for QUIC operations based on `priority`.
// If `features::kNetTaskSchedulerQuic` is enabled, delegates to
// `GetTaskRunner(priority)`. Otherwise, falls back to
// `base::SingleThreadTaskRunner::GetCurrentDefault()`.
NET_EXPORT_PRIVATE const scoped_refptr<base::SingleThreadTaskRunner>&
GetQuicTaskRunner(RequestPriority priority);

}  // namespace net

#endif  // NET_QUIC_QUIC_TASK_RUNNER_H_
