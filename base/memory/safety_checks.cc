// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/memory/safety_checks.h"

#include "base/trace_event/trace_event.h"

#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
#include "base/allocator/partition_alloc_support.h"
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)

namespace base {

void SetDoubleFreeOrCorruptionDetectedFn(void (*fn)(uintptr_t)) {
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  base::allocator::SetDoubleFreeOrCorruptionDetectedFn(fn);
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
}

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
void ScopedSchedulerLoopQuarantineTaskScope::PurgeTrace::Begin(
    allocator::SchedulerLoopQuarantineBranchUsage usage) {
  if (usage.count == 0) {
    return;
  }
  // Lets debug traces attribute the quarantine's cost to tasks: the slice
  // spans the purge, and its arguments give the size of that purge.
  TRACE_EVENT_BEGIN(TRACE_DISABLED_BY_DEFAULT("partition_alloc"),
                    "SchedulerLoopQuarantine::OnTaskFinish",
                    "quarantined_count", usage.count, "quarantined_bytes",
                    usage.size_in_bytes);
  began_ = true;
}

void ScopedSchedulerLoopQuarantineTaskScope::PurgeTrace::End() {
  TRACE_EVENT_END(TRACE_DISABLED_BY_DEFAULT("partition_alloc"));
}
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

}  // namespace base
