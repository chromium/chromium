// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PERFORMANCE_MANAGER_SCENARIOS_PERFORMANCE_SCENARIO_TRACING_OBSERVER_H_
#define COMPONENTS_PERFORMANCE_MANAGER_SCENARIOS_PERFORMANCE_SCENARIO_TRACING_OBSERVER_H_

#include "base/sequence_checker.h"
#include "components/performance_manager/graph/tracing_observer.h"
#include "components/performance_manager/public/graph/graph.h"

namespace performance_manager {

// Re-emits active scenario trace state on Perfetto session start so
// mid-scenario traces stay accurate.
class PerformanceScenarioTracingObserver final : public GraphOwned,
                                                 public TracingObserver {
 public:
  PerformanceScenarioTracingObserver();
  ~PerformanceScenarioTracingObserver() override;

  PerformanceScenarioTracingObserver(
      const PerformanceScenarioTracingObserver&) = delete;
  PerformanceScenarioTracingObserver& operator=(
      const PerformanceScenarioTracingObserver&) = delete;

  // GraphOwned:
  void OnPassedToGraph(Graph* graph) override;
  void OnTakenFromGraph(Graph* graph) override;

  // TracingObserver:
  void OnTraceSessionStart() override;

 private:
  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace performance_manager

#endif  // COMPONENTS_PERFORMANCE_MANAGER_SCENARIOS_PERFORMANCE_SCENARIO_TRACING_OBSERVER_H_
