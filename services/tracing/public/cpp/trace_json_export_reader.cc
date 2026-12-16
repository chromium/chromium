// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/tracing/public/cpp/trace_json_export_reader.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/no_destructor.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "services/tracing/public/mojom/perfetto_service.mojom.h"

namespace tracing {

namespace {

struct GlobalExporterBinder {
  base::Lock lock;
  TraceJsonExportReader::ExporterBinder binder GUARDED_BY(lock);
};

GlobalExporterBinder& GetGlobalExporterBinder() {
  static base::NoDestructor<GlobalExporterBinder> instance;
  return *instance;
}

bool BindTraceJsonExporter(
    mojo::PendingReceiver<mojom::TraceJsonExporter> receiver) {
  TraceJsonExportReader::ExporterBinder binder;
  {
    auto& global = GetGlobalExporterBinder();
    base::AutoLock lock(global.lock);
    binder = global.binder;
  }
  if (!binder) {
    return false;
  }
  binder.Run(std::move(receiver));
  return true;
}

}  // namespace

// static
void TraceJsonExportReader::SetExporterBinder(ExporterBinder binder) {
  auto& global = GetGlobalExporterBinder();
  base::AutoLock lock(global.lock);
  global.binder = std::move(binder);
}

// static
std::unique_ptr<TraceJsonExportReader> TraceJsonExportReader::Start(
    mojom::TracingSessionHost* session_host,
    const std::string& agent_label_filter,
    OnDataCallback on_data,
    OnCompleteCallback on_complete) {
  return StartImpl(session_host, agent_label_filter, ExporterBinder(),
                   std::move(on_data), std::move(on_complete), Limits());
}

// static
std::unique_ptr<TraceJsonExportReader> TraceJsonExportReader::StartForTesting(
    mojom::TracingSessionHost* session_host,
    const std::string& agent_label_filter,
    ExporterBinder exporter_binder,
    OnDataCallback on_data,
    OnCompleteCallback on_complete,
    std::optional<Limits> limits) {
  return StartImpl(session_host, agent_label_filter, std::move(exporter_binder),
                   std::move(on_data), std::move(on_complete),
                   limits.value_or(Limits()));
}

// static
std::unique_ptr<TraceJsonExportReader> TraceJsonExportReader::StartImpl(
    mojom::TracingSessionHost* session_host,
    const std::string& agent_label_filter,
    ExporterBinder exporter_binder,
    OnDataCallback on_data,
    OnCompleteCallback on_complete,
    Limits limits) {
  CHECK(session_host);

  mojo::ScopedDataPipeProducerHandle proto_producer;
  mojo::ScopedDataPipeConsumerHandle proto_consumer;
  if (mojo::CreateDataPipe(nullptr, proto_producer, proto_consumer) !=
      MOJO_RESULT_OK) {
    return nullptr;
  }

  mojo::ScopedDataPipeProducerHandle json_producer;
  mojo::ScopedDataPipeConsumerHandle json_consumer;
  if (mojo::CreateDataPipe(nullptr, json_producer, json_consumer) !=
      MOJO_RESULT_OK) {
    return nullptr;
  }

  mojo::Remote<mojom::TraceJsonExporter> json_exporter;
  auto receiver = json_exporter.BindNewPipeAndPassReceiver();
  if (exporter_binder) {
    exporter_binder.Run(std::move(receiver));
  } else if (!BindTraceJsonExporter(std::move(receiver))) {
    LOG(ERROR) << "No TraceJsonExporter binder registered";
    return nullptr;
  }

  auto reader = base::WrapUnique(new TraceJsonExportReader(
      std::move(json_exporter), std::move(json_consumer), std::move(on_data),
      std::move(on_complete), limits));

  session_host->ReadBuffers(std::move(proto_producer), base::DoNothing());
  reader->json_exporter_->ExportJson(
      agent_label_filter, std::move(proto_consumer), std::move(json_producer),
      base::BindOnce(&TraceJsonExportReader::OnExportComplete,
                     base::Unretained(reader.get())));
  return reader;
}

TraceJsonExportReader::TraceJsonExportReader(
    mojo::Remote<mojom::TraceJsonExporter> json_exporter,
    mojo::ScopedDataPipeConsumerHandle json_consumer,
    OnDataCallback on_data,
    OnCompleteCallback on_complete,
    Limits limits)
    : on_data_(std::move(on_data)),
      on_complete_(std::move(on_complete)),
      limits_(limits),
      json_exporter_(std::move(json_exporter)),
      drainer_(std::make_unique<mojo::DataPipeDrainer>(
          static_cast<mojo::DataPipeDrainer::Client*>(this),
          std::move(json_consumer))) {
  json_exporter_.set_disconnect_handler(
      base::BindOnce(&TraceJsonExportReader::Finish, base::Unretained(this),
                     /*success=*/false));
  if (!limits_.export_timeout.is_zero()) {
    timeout_timer_.Start(FROM_HERE, limits_.export_timeout, this,
                         &TraceJsonExportReader::OnTimeout);
  }
}

TraceJsonExportReader::~TraceJsonExportReader() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void TraceJsonExportReader::OnDataAvailable(base::span<const uint8_t> data) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (data.size() > limits_.max_output_bytes - total_bytes_received_) {
    LOG(WARNING) << "TraceJsonExporter exceeded maximum JSON output size ("
                 << limits_.max_output_bytes << " bytes); aborting export";
    Finish(/*success=*/false);
    return;
  }
  total_bytes_received_ += data.size();
  if (on_data_) {
    on_data_.Run(data);
  }
}

void TraceJsonExportReader::OnDataComplete() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  drainer_.reset();
  data_complete_ = true;
  if (export_complete_) {
    Finish(/*success=*/true);
  }
}

void TraceJsonExportReader::OnExportComplete(bool success) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!success) {
    // Abort immediately so we stop draining untrusted/partial bytes from a
    // failed or compromised exporter.
    Finish(/*success=*/false);
    return;
  }

  export_complete_ = true;
  // Release the exporter remote immediately once ExportJson() replies so the
  // utility process can exit while any remaining buffered pipe bytes drain.
  json_exporter_.reset();
  if (data_complete_) {
    Finish(/*success=*/true);
    return;
  }

  // Bound how long we wait for `json_stream` EOF after the exporter replied, so
  // a compromised exporter holding the producer handle open cannot wedge
  // tracing indefinitely.
  if (!limits_.post_export_drain_timeout.is_zero()) {
    timeout_timer_.Start(FROM_HERE, limits_.post_export_drain_timeout, this,
                         &TraceJsonExportReader::OnTimeout);
  } else {
    timeout_timer_.Stop();
  }
}

void TraceJsonExportReader::OnTimeout() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  LOG(WARNING) << "TraceJsonExporter timed out ("
               << (export_complete_ ? "waiting for stream EOF"
                                    : "waiting for ExportJson reply")
               << "); aborting export";
  Finish(/*success=*/false);
}

void TraceJsonExportReader::Finish(bool success) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  timeout_timer_.Stop();
  json_exporter_.reset();
  drainer_.reset();
  if (on_complete_) {
    // Move callback to the stack because invoking it may destroy `this`.
    auto callback = std::move(on_complete_);
    std::move(callback).Run(success);
  }
}

}  // namespace tracing
