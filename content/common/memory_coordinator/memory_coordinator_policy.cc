// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/common/memory_coordinator/memory_coordinator_policy.h"

#include <optional>

#include "base/memory_coordinator/memory_limit.h"
#include "base/memory_coordinator/traits.h"
#include "content/common/memory_coordinator/memory_coordinator_policy_manager.h"
#include "content/public/common/child_process_id.h"

namespace content {

MemoryCoordinatorPolicy::MemoryCoordinatorPolicy(
    MemoryCoordinatorPolicyManager& manager)
    : manager_(manager) {}

bool MemoryCoordinatorPolicy::HasProcess(
    ChildProcessId child_process_id) const {
  return manager_->HasProcess(child_process_id);
}

void MemoryCoordinatorPolicy::UpdateConsumers(
    ConsumerFilterRef filter,
    std::optional<base::MemoryLimit> memory_limit,
    bool release_memory) {
  manager_->UpdateConsumers(this, filter, memory_limit, release_memory);
}

void MemoryCoordinatorPolicy::ReclaimMemory(
    ChildProcessId child_process_id,
    base::MemoryConsumerTraits::MemoryType memory_type,
    base::MemoryLimit memory_limit) {
  manager_->ReclaimMemory(this, child_process_id, memory_type, memory_limit);
}

MemoryCoordinatorPolicyRegistration::MemoryCoordinatorPolicyRegistration(
    MemoryCoordinatorPolicyManager& manager,
    MemoryCoordinatorPolicy& policy)
    : manager_(manager), policy_(policy) {
  manager_->AddPolicy(&policy_.get());
}

MemoryCoordinatorPolicyRegistration::~MemoryCoordinatorPolicyRegistration() {
  manager_->RemovePolicy(&policy_.get());
}

}  // namespace content
