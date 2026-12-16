// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_TRACING_PUBLIC_CPP_TRACE_JSON_EXPORT_READER_H_
#define SERVICES_TRACING_PUBLIC_CPP_TRACE_JSON_EXPORT_READER_H_

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string>

#include "base/component_export.h"
#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/data_pipe_drainer.h"
#include "services/tracing/public/mojom/perfetto_service.mojom-forward.h"
#include "services/tracing/public/mojom/trace_json_exporter.mojom.h"

namespace tracing {

// Bridges a stopped `mojom::TracingSessionHost::ReadBuffers()` stream through
// a dedicated, strictly sandboxed `mojom::TraceJsonExporter` service,
// delivering the resulting legacy JSON chunks via `on_data` and a single final
// status via `on_complete`.
//
// Treats the sandboxed `TraceJsonExporter` as untrusted:
// - Aborts immediately if `ExportJson()` reports failure or disconnects.
// - Enforces a total JSON output byte cap to prevent unbounded Browser memory
//   consumption.
// - Enforces export and post-reply pipe-drain timeouts so a compromised
//   exporter cannot permanently wedge tracing by withholding the reply or
//   keeping `json_stream` open.
//
// Destroying this object cancels any in-flight export and closes the
// `mojom::TraceJsonExporter` remote, allowing its utility process to exit
// immediately.
class COMPONENT_EXPORT(TRACING_CPP) TraceJsonExportReader
    : private mojo::DataPipeDrainer::Client {
 public:
  // Default safeguards against a compromised or hung exporter process.
  static constexpr size_t kDefaultMaxOutputBytes = 512 * 1024 * 1024;  // 512 MB
  static constexpr base::TimeDelta kDefaultExportTimeout = base::Minutes(5);
  static constexpr base::TimeDelta kDefaultPostExportDrainTimeout =
      base::Seconds(10);

  struct Limits {
    size_t max_output_bytes = kDefaultMaxOutputBytes;
    base::TimeDelta export_timeout = kDefaultExportTimeout;
    base::TimeDelta post_export_drain_timeout = kDefaultPostExportDrainTimeout;
  };

  // Thread-safe callback used to bind a new dedicated, strictly sandboxed
  // `mojom::TraceJsonExporter` instance on demand.
  using ExporterBinder = base::RepeatingCallback<void(
      mojo::PendingReceiver<mojom::TraceJsonExporter>)>;

  using OnDataCallback =
      base::RepeatingCallback<void(base::span<const uint8_t>)>;
  using OnCompleteCallback = base::OnceCallback<void(bool success)>;

  // Registers (or clears, if null) the process-global binder used by `Start()`
  // to launch a dedicated `mojom::TraceJsonExporter` utility process. Safe to
  // call from any thread/sequence.
  static void SetExporterBinder(ExporterBinder binder);

  // Starts reading `session_host` and exporting to legacy JSON using the
  // process-global `TraceJsonExporter` binder. Returns nullptr if no binder is
  // registered or data pipe creation fails.
  static std::unique_ptr<TraceJsonExportReader> Start(
      mojom::TracingSessionHost* session_host,
      const std::string& agent_label_filter,
      OnDataCallback on_data,
      OnCompleteCallback on_complete);

  // Same as above, with an explicit `exporter_binder` (if non-null) and custom
  // safety `limits`.
  static std::unique_ptr<TraceJsonExportReader> StartForTesting(
      mojom::TracingSessionHost* session_host,
      const std::string& agent_label_filter,
      ExporterBinder exporter_binder,
      OnDataCallback on_data,
      OnCompleteCallback on_complete,
      std::optional<Limits> limits = std::nullopt);

  TraceJsonExportReader(const TraceJsonExportReader&) = delete;
  TraceJsonExportReader& operator=(const TraceJsonExportReader&) = delete;
  ~TraceJsonExportReader() override;

 private:
  static std::unique_ptr<TraceJsonExportReader> StartImpl(
      mojom::TracingSessionHost* session_host,
      const std::string& agent_label_filter,
      ExporterBinder exporter_binder,
      OnDataCallback on_data,
      OnCompleteCallback on_complete,
      Limits limits);

  TraceJsonExportReader(mojo::Remote<mojom::TraceJsonExporter> json_exporter,
                        mojo::ScopedDataPipeConsumerHandle json_consumer,
                        OnDataCallback on_data,
                        OnCompleteCallback on_complete,
                        Limits limits);

  // mojo::DataPipeDrainer::Client implementation:
  void OnDataAvailable(base::span<const uint8_t> data) override;
  void OnDataComplete() override;

  void OnExportComplete(bool success);
  void OnTimeout();
  void Finish(bool success);

  OnDataCallback on_data_;
  OnCompleteCallback on_complete_;
  const Limits limits_;

  size_t total_bytes_received_ = 0;
  bool data_complete_ = false;
  bool export_complete_ = false;

  mojo::Remote<mojom::TraceJsonExporter> json_exporter_;
  std::unique_ptr<mojo::DataPipeDrainer> drainer_;
  base::OneShotTimer timeout_timer_;

  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace tracing

#endif  // SERVICES_TRACING_PUBLIC_CPP_TRACE_JSON_EXPORT_READER_H_
