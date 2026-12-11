// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_MEMORY_COORDINATOR_BROWSER_MEMORY_COORDINATOR_IMPL_H_
#define CONTENT_BROWSER_MEMORY_COORDINATOR_BROWSER_MEMORY_COORDINATOR_IMPL_H_

#include <cstddef>
#include <memory>
#include <optional>

#include "base/memory_coordinator/memory_consumer_registry.h"
#include "build/build_config.h"
#include "content/browser/memory_coordinator/zero_limit_policy.h"
#include "content/common/content_export.h"
#include "content/common/memory_coordinator/memory_consumer_registry.h"
#include "content/common/memory_coordinator/memory_coordinator_policy_manager.h"
#include "content/common/memory_coordinator/memory_pressure_policy.h"
#include "content/common/memory_coordinator/mojom/memory_coordinator.mojom-forward.h"
#include "content/public/browser/browser_memory_coordinator.h"
#include "content/public/common/buildflags.h"
#include "content/public/common/child_process_id.h"
#include "content/public/common/memory_coordinator/memory_coordinator_policy.h"
#include "content/public/common/process_type.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/scoped_observation.h"
#include "content/common/memory_coordinator/background_policy.h"
#include "content/common/process_priority_tracker.h"
#endif

namespace content {

class ChildMemoryConsumerRegistryHost;

// BrowserMemoryCoordinatorImpl is a singleton that owns the
// MemoryConsumerRegistry, the ChildMemoryConsumerRegistryHost
// instances, and the MemoryCoordinatorPolicyManager.
class CONTENT_EXPORT BrowserMemoryCoordinatorImpl
    : public BrowserMemoryCoordinator
#if BUILDFLAG(IS_ANDROID)
    ,
      public ProcessPriorityTracker::ProcessPriorityObserver
#endif
{
 public:
  static BrowserMemoryCoordinatorImpl& Get();

  BrowserMemoryCoordinatorImpl();

  BrowserMemoryCoordinatorImpl(const BrowserMemoryCoordinatorImpl&) = delete;
  BrowserMemoryCoordinatorImpl& operator=(const BrowserMemoryCoordinatorImpl&) =
      delete;

  ~BrowserMemoryCoordinatorImpl() override;

  // Applies feature-gated configuration to the registry and instantiates the
  // policies. Must be called once, after the FeatureList is initialized. This
  // is separate from the constructor because the coordinator may be created
  // before the FeatureList in the browser process. No policy exists before this
  // call, so that no consumer is notified before the registry applies the
  // "disabled" overrides.
  void InitializePolicies();

  // BrowserMemoryCoordinator:
  MemoryCoordinatorPolicyManager& policy_manager() override;

  MemoryConsumerRegistry& registry() { return registry_.Get(); }

#if BUILDFLAG(ENABLE_MEMORY_COORDINATOR_INTERNALS)
  // Adds/removes a diagnostic observer. When the first observer is added,
  // diagnostic reporting is enabled in all child processes.
  void AddDiagnosticObserver(
      MemoryCoordinatorPolicyManager::DiagnosticObserver* observer);
  void RemoveDiagnosticObserver(
      MemoryCoordinatorPolicyManager::DiagnosticObserver* observer);
#endif

  // Connects a MemoryConsumerRegistry in a child process with the browser.
  // Returns false for a duplicate `child_process_id`, leaving the existing
  // host intact and closing `receiver`. The caller must handle rejection.
  [[nodiscard]] bool Bind(
      ProcessType process_type,
      ChildProcessId child_process_id,
      mojo::PendingReceiver<mojom::ChildMemoryConsumerRegistryHost> receiver);

 private:
#if BUILDFLAG(IS_ANDROID)
  // ProcessPriorityTracker::ProcessPriorityObserver:
  void OnPriorityChanged(base::Process::Priority process_priority) override;
#endif

  void OnHostDisconnected(ChildProcessId child_process_id);

  MemoryCoordinatorPolicyManager policy_manager_;
  base::ScopedMemoryConsumerRegistry<MemoryConsumerRegistry> registry_{
      PROCESS_TYPE_BROWSER, ChildProcessId(), policy_manager_};
  absl::flat_hash_map<ChildProcessId,
                      std::unique_ptr<ChildMemoryConsumerRegistryHost>>
      hosts_;

  // The policies are created by InitializePolicies().
  std::optional<MemoryPressurePolicy> memory_pressure_policy_;
  std::optional<MemoryCoordinatorPolicyRegistration>
      memory_pressure_policy_registration_;

  std::optional<ZeroLimitPolicy> zero_limit_policy_;

#if BUILDFLAG(IS_ANDROID)
  // On other platforms, the browser process is never considered backgrounded.
  std::optional<BackgroundPolicy> background_policy_;

  // Declared after `background_policy_` so that observation stops before the
  // policy is destroyed.
  base::ScopedObservation<ProcessPriorityTracker,
                          ProcessPriorityTracker::ProcessPriorityObserver>
      process_priority_observation_{this};
#endif

#if BUILDFLAG(ENABLE_MEMORY_COORDINATOR_INTERNALS)
  size_t diagnostic_observer_count_ = 0u;
#endif
};

}  // namespace content

#endif  // CONTENT_BROWSER_MEMORY_COORDINATOR_BROWSER_MEMORY_COORDINATOR_IMPL_H_
