// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_TRACING_PERFETTO_PERFETTO_SERVICE_H_
#define SERVICES_TRACING_PERFETTO_PERFETTO_SERVICE_H_

#include <map>
#include <memory>
#include <set>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/tracing/perfetto_task_runner.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/unique_receiver_set.h"
#include "services/tracing/perfetto/consumer_host.h"
#include "services/tracing/public/mojom/perfetto_service.mojom.h"

namespace perfetto {
class TracingService;
}  // namespace perfetto

namespace tracing {

// This class serves two purposes: It wraps the use of the system-wide
// perfetto::TracingService instance, and serves as the main Mojo interface for
// connecting per-process ProducerClient with corresponding service-side
// ProducerHost.
class PerfettoService : public mojom::PerfettoService {
 public:
  explicit PerfettoService(scoped_refptr<base::SequencedTaskRunner>
                               task_runner_for_testing = nullptr);

  PerfettoService(const PerfettoService&) = delete;
  PerfettoService& operator=(const PerfettoService&) = delete;

  ~PerfettoService() override;

  static PerfettoService* GetInstance();
  static bool ParsePidFromProducerName(const std::string& producer_name,
                                       base::ProcessId* pid);

  void BindReceiver(mojo::PendingReceiver<mojom::PerfettoService> receiver,
                    uint32_t pid);

  // mojom::PerfettoService implementation.
  void ConnectToProducerHost(
      mojo::PendingRemote<mojom::ProducerClient> producer_client,
      mojo::PendingReceiver<mojom::ProducerHost> producer_host_receiver,
      base::UnsafeSharedMemoryRegion shared_memory,
      uint64_t shared_memory_buffer_page_size_bytes) override;

  perfetto::TracingService* GetService() const;
  bool GetSessionPrivacyFilteringEnabled(const std::string& session_name) const;

  // Called when a ConsumerHost::TracingSession is created/destroyed (i.e. when
  // a consumer starts/finishes tracing.
  void RegisterTracingSession(ConsumerHost::TracingSession* consumer_host);
  void UnregisterTracingSession(ConsumerHost::TracingSession* consumer_host);

  // Called by TracingService to notify the perfetto service of the PIDs of
  // actively running services (whenever a service starts or stops).
  void AddActiveServicePid(base::ProcessId pid);
  void RemoveActiveServicePid(base::ProcessId pid);
  void RemoveActiveServicePidIfNoActiveConnections(base::ProcessId pid);
  void SetActiveServicePidsInitialized();

  std::set<base::ProcessId> active_service_pids() const {
    base::AutoLock lock(active_service_pids_lock_);
    return active_service_pids_;
  }

  bool active_service_pids_initialized() const {
    return active_service_pids_initialized_;
  }

  // Maximum time WaitForPendingProducers() waits for initial producers to
  // finish registering data sources before answering QueryServiceState().
  static constexpr base::TimeDelta kProducerRegistrationTimeout =
      base::Seconds(5);

  // Runs |callback| once all initial active service PIDs have completed their
  // initial data source registrations (or disconnected, or timed out). Runs
  // synchronously if no producer registrations are pending.
  void WaitForPendingProducers(base::OnceClosure callback);

  void DisconnectAllProducersForTesting() {
    producer_receivers_.Clear();
    receivers_.Clear();
  }

 private:
  void BindOnSequence(mojo::PendingReceiver<mojom::PerfettoService> receiver);
  void CreateServiceOnSequence();
  void OnProducerHostDisconnect();
  void OnServiceDisconnect();
  void OnDisconnectFromProcess(base::ProcessId pid);
  void OnProducerInitialDataSourcesRegistered(base::ProcessId pid);
  void MaybeNotifyProducersReady();
  void OnProducerRegistrationTimeout();

  base::tracing::PerfettoTaskRunner perfetto_task_runner_;
  std::unique_ptr<perfetto::TracingService> service_;
  mojo::ReceiverSet<mojom::PerfettoService, uint32_t> receivers_;
  mojo::UniqueReceiverSet<mojom::ProducerHost, uint32_t> producer_receivers_;
  std::set<raw_ptr<ConsumerHost::TracingSession>>
      tracing_sessions_;  // Not owned.
  // Protects access to |active_service_pids_|. We need this lock because
  // CustomEventRecorder calls active_service_pids() from a possibly different
  // thread on incremental state reset.
  mutable base::Lock active_service_pids_lock_;
  std::set<base::ProcessId> active_service_pids_
      GUARDED_BY(active_service_pids_lock_);
  std::map<base::ProcessId, int> num_active_connections_;
  bool active_service_pids_initialized_ = false;
  // PIDs present when SetActiveServicePidsInitialized() was called whose
  // ProducerHost has not yet completed its initial data source registrations.
  std::set<base::ProcessId> pending_producer_registration_pids_
      GUARDED_BY_CONTEXT(sequence_checker_);
  std::vector<base::OnceClosure> pending_producers_ready_callbacks_
      GUARDED_BY_CONTEXT(sequence_checker_);
  base::OneShotTimer producer_registration_timer_
      GUARDED_BY_CONTEXT(sequence_checker_);

  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace tracing

#endif  // SERVICES_TRACING_PERFETTO_PERFETTO_SERVICE_H_
