// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/memory/enterprise_memory_limit_evaluator.h"

#include "base/byte_size.h"
#include "base/functional/bind.h"
#include "base/task/sequenced_task_runner.h"
#include "build/build_config.h"
#include "components/performance_manager/public/decorators/process_metrics_decorator.h"
#include "components/performance_manager/public/graph/process_node.h"
#include "components/performance_manager/public/performance_manager.h"

namespace memory {

EnterpriseMemoryLimitEvaluator::EnterpriseMemoryLimitEvaluator(
    std::unique_ptr<memory_pressure::MemoryPressureVoter> voter)
    : voter_(std::move(voter)), weak_ptr_factory_(this) {}

EnterpriseMemoryLimitEvaluator::~EnterpriseMemoryLimitEvaluator() {
  CHECK(!observer_, base::NotFatalUntil::M161);
}

void EnterpriseMemoryLimitEvaluator::Start() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!observer_, base::NotFatalUntil::M161);
  auto observer =
      std::make_unique<EnterpriseMemoryLimitEvaluator::GraphObserver>(
          base::BindRepeating(
              &EnterpriseMemoryLimitEvaluator::OnTotalMemoryKbSample,
              weak_ptr_factory_.GetWeakPtr()),
          base::SequencedTaskRunner::GetCurrentDefault());
  observer_ = observer.get();
  performance_manager::PerformanceManager::GetGraph()->PassToGraph(
      std::move(observer));
}

std::unique_ptr<EnterpriseMemoryLimitEvaluator::GraphObserver>
EnterpriseMemoryLimitEvaluator::StartForTesting() {
  CHECK(!observer_, base::NotFatalUntil::M161);
  auto observer =
      std::make_unique<EnterpriseMemoryLimitEvaluator::GraphObserver>(
          base::BindRepeating(
              &EnterpriseMemoryLimitEvaluator::OnTotalMemoryKbSample,
              weak_ptr_factory_.GetWeakPtr()),
          base::SequencedTaskRunner::GetCurrentDefault());
  observer_ = observer.get();
  return observer;
}

void EnterpriseMemoryLimitEvaluator::Stop() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(observer_, base::NotFatalUntil::M161);
  // Start by invalidating all the WeakPtrs that have been served, this will
  // invalidate the callback owned by the observer.
  weak_ptr_factory_.InvalidateWeakPtrs();

  // This will destroy the observer since TakeFromGraph returns a unique_ptr.
  performance_manager::PerformanceManager::GetGraph()->TakeFromGraph(
      observer_.ExtractAsDangling());

  if (current_vote_ != base::MEMORY_PRESSURE_LEVEL_NONE) {
    current_vote_ = base::MEMORY_PRESSURE_LEVEL_NONE;
    voter_->SetVote(current_vote_, /*notify_listeners=*/true);
  }
}

void EnterpriseMemoryLimitEvaluator::StopForTesting() {
  observer_ = nullptr;
}

void EnterpriseMemoryLimitEvaluator::OnTotalMemoryKbSample(
    uint64_t total_memory_kb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::MemoryPressureLevel old_vote = current_vote_;
  // Limit is in mb, must convert to kb.
  bool is_critical = total_memory_kb > (memory_limit_mb_ * 1024);
  current_vote_ = is_critical ? base::MEMORY_PRESSURE_LEVEL_CRITICAL
                              : base::MEMORY_PRESSURE_LEVEL_NONE;
  bool notify = is_critical || current_vote_ != old_vote;
  voter_->SetVote(current_vote_, /* notify_listeners = */ notify);
}

void EnterpriseMemoryLimitEvaluator::SetMemoryLimitMb(
    uint64_t memory_limit_mb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  memory_limit_mb_ = memory_limit_mb;
}

bool EnterpriseMemoryLimitEvaluator::IsRunning() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return observer_ != nullptr;
}

EnterpriseMemoryLimitEvaluator::GraphObserver::GraphObserver(
    base::RepeatingCallback<void(uint64_t)> on_sample_callback,
    scoped_refptr<base::SequencedTaskRunner> task_runner)
    : on_sample_callback_(std::move(on_sample_callback)),
      task_runner_(task_runner) {}

EnterpriseMemoryLimitEvaluator::GraphObserver::~GraphObserver() = default;

void EnterpriseMemoryLimitEvaluator::GraphObserver::OnPassedToGraph(
    performance_manager::Graph* graph) {
  graph->AddSystemNodeObserver(this);
  metrics_interest_token_ = performance_manager::ProcessMetricsDecorator::
      RegisterInterestForProcessMetrics(graph);
}

void EnterpriseMemoryLimitEvaluator::GraphObserver::OnTakenFromGraph(
    performance_manager::Graph* graph) {
  graph->RemoveSystemNodeObserver(this);
  metrics_interest_token_.reset();
}

void EnterpriseMemoryLimitEvaluator::GraphObserver::
    OnProcessMemoryMetricsAvailable(
        const performance_manager::SystemNode* system_node) {
  base::ByteSize total_memory;
  for (const performance_manager::ProcessNode* process_node :
       system_node->GetGraph()->GetAllProcessNodes()) {
#if BUILDFLAG(IS_LINUX)
    // On Linux, summing VmRSS (`GetResidentSet()`) counts shared pages (binary
    // text, shared libraries, .pak files, and shared memory) once per process,
    // inflating multi-process totals. Reading PSS from
    // `/proc/<pid>/smaps_rollup` walks page tables under `mmap_lock` and fails
    // with EACCES from the browser process for non-dumpable sandboxed children.
    // Use Private Memory Footprint (`RssAnon + VmSwap` from
    // `/proc/<pid>/status`), which is O(1), readable for sandboxed processes,
    // and matches Task Manager's memory footprint.
    total_memory += process_node->GetPrivateFootprint();
#else
    // Keep resident set on Windows and macOS to avoid shifting limits for
    // existing deployments.
    total_memory += process_node->GetResidentSet();
#endif
  }
  task_runner_->PostTask(
      FROM_HERE, base::BindOnce(on_sample_callback_, total_memory.InKiB()));
}

void EnterpriseMemoryLimitEvaluator::GraphObserver::
    OnProcessMemoryMetricsAvailableForTesting(uint64_t total_memory_kb) {
  on_sample_callback_.Run(total_memory_kb);
}

}  // namespace memory
