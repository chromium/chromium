// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ACCESSIBILITY_SCREEN_AI_RESOURCE_MONITOR_H_
#define COMPONENTS_ACCESSIBILITY_SCREEN_AI_RESOURCE_MONITOR_H_

#include <memory>

#include "base/byte_size.h"
#include "base/process/process_handle.h"
#include "components/performance_manager/public/resource_attribution/process_context.h"
#include "components/performance_manager/public/resource_attribution/queries.h"

namespace screen_ai {

// Measures the memory use of a utility process.
class ResourceMonitor : public resource_attribution::QueryResultObserver {
 public:
  // Returns a monitor of the utility process with `pid`, or null if there is
  // no such process or if it cannot be measured.
  static std::unique_ptr<ResourceMonitor> CreateForProcess(base::ProcessId pid);

  ~ResourceMonitor() override;

  ResourceMonitor(const ResourceMonitor&) = delete;
  ResourceMonitor& operator=(const ResourceMonitor&) = delete;

  // QueryResultObserver:
  void OnResourceUsageUpdated(
      const resource_attribution::QueryResultMap& results) override;

  base::ByteSize get_max_resident_memory() const {
    return max_resident_memory_;
  }

  const resource_attribution::ProcessContext& GetProcessContextForTesting()
      const {
    return process_context_;
  }

 private:
  explicit ResourceMonitor(
      const resource_attribution::ProcessContext& process_context);

  // The process that this object measures.
  const resource_attribution::ProcessContext process_context_;

  resource_attribution::ScopedResourceUsageQuery scoped_query_;
  resource_attribution::ScopedQueryObservation query_observation_{this};

  base::ByteSize max_resident_memory_;
};

}  // namespace screen_ai

#endif  // COMPONENTS_ACCESSIBILITY_SCREEN_AI_RESOURCE_MONITOR_H_
