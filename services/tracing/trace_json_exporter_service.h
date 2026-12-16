// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_TRACING_TRACE_JSON_EXPORTER_SERVICE_H_
#define SERVICES_TRACING_TRACE_JSON_EXPORTER_SERVICE_H_

#include <string>

#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/threading/sequence_bound.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "services/tracing/public/mojom/trace_json_exporter.mojom.h"

namespace tracing {

// Sandboxed service implementation of `mojom::TraceJsonExporter`.
// Runs Perfetto's `TraceProcessorStorage` and legacy JSON export on a worker
// sequence to convert a protobuf trace stream into a legacy JSON stream.
class TraceJsonExporterService : public mojom::TraceJsonExporter {
 public:
  explicit TraceJsonExporterService(
      mojo::PendingReceiver<mojom::TraceJsonExporter> receiver);

  TraceJsonExporterService(const TraceJsonExporterService&) = delete;
  TraceJsonExporterService& operator=(const TraceJsonExporterService&) = delete;

  ~TraceJsonExporterService() override;

  // mojom::TraceJsonExporter implementation:
  void ExportJson(const std::string& agent_label_filter,
                  mojo::ScopedDataPipeConsumerHandle proto_stream,
                  mojo::ScopedDataPipeProducerHandle json_stream,
                  ExportJsonCallback callback) override;

 private:
  class Worker;

  void OnExportComplete(ExportJsonCallback callback, bool success);

  mojo::Receiver<mojom::TraceJsonExporter> receiver_;
  base::SequenceBound<Worker> worker_;

  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<TraceJsonExporterService> weak_factory_{this};
};

}  // namespace tracing

#endif  // SERVICES_TRACING_TRACE_JSON_EXPORTER_SERVICE_H_
