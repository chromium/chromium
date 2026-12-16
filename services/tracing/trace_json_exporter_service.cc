// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/tracing/trace_json_exporter_service.h"

#include <memory>
#include <string>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "mojo/public/cpp/system/data_pipe_drainer.h"
#include "mojo/public/cpp/system/wait.h"
#include "third_party/perfetto/include/perfetto/base/status.h"
#include "third_party/perfetto/include/perfetto/ext/trace_processor/export_json.h"
#include "third_party/perfetto/include/perfetto/trace_processor/basic_types.h"
#include "third_party/perfetto/include/perfetto/trace_processor/trace_blob.h"
#include "third_party/perfetto/include/perfetto/trace_processor/trace_blob_view.h"
#include "third_party/perfetto/include/perfetto/trace_processor/trace_processor_storage.h"

namespace tracing {

namespace {

class JsonPipeOutputWriter
    : public perfetto::trace_processor::json::OutputWriter {
 public:
  explicit JsonPipeOutputWriter(mojo::ScopedDataPipeProducerHandle stream)
      : stream_(std::move(stream)) {
    buffer_.reserve(kBufferReserveCapacity);
  }

  ~JsonPipeOutputWriter() override = default;

  perfetto::base::Status AppendString(const std::string& string) override {
    if (!stream_.is_valid()) {
      return perfetto::base::Status("JSON output stream is closed");
    }
    buffer_ += string;
    if (buffer_.size() > kBufferLimitInBytes) {
      return WriteBuffer();
    }
    return perfetto::base::OkStatus();
  }

  bool Flush() {
    if (!stream_.is_valid()) {
      return false;
    }
    bool ok = buffer_.empty() || WriteBuffer().ok();
    stream_.reset();
    return ok;
  }

 private:
  static constexpr size_t kBufferLimitInBytes = 100 * 1024;
  // Since we write each string before checking the limit, we'll always go
  // slightly over and hence we reserve some extra space to avoid most
  // reallocs.
  static constexpr size_t kBufferReserveCapacity = kBufferLimitInBytes * 5 / 4;

  perfetto::base::Status WriteBuffer() {
    base::span<const uint8_t> bytes = base::as_byte_span(buffer_);
    while (!bytes.empty()) {
      size_t actually_written_bytes = 0;
      MojoResult result = stream_->WriteData(bytes, MOJO_WRITE_DATA_FLAG_NONE,
                                             actually_written_bytes);
      if (result == MOJO_RESULT_OK) {
        bytes = bytes.subspan(actually_written_bytes);
        continue;
      }
      if (result == MOJO_RESULT_SHOULD_WAIT) {
        result = mojo::Wait(stream_.get(), MOJO_HANDLE_SIGNAL_WRITABLE);
      }
      if (result != MOJO_RESULT_OK) {
        stream_.reset();
        buffer_.clear();
        return perfetto::base::Status("JSON output stream disconnected");
      }
    }
    buffer_.clear();
    return perfetto::base::OkStatus();
  }

  mojo::ScopedDataPipeProducerHandle stream_;
  std::string buffer_;
};

}  // namespace

class TraceJsonExporterService::Worker : public mojo::DataPipeDrainer::Client {
 public:
  static scoped_refptr<base::SequencedTaskRunner> CreateTaskRunner() {
    return base::ThreadPool::CreateSequencedTaskRunner(
        {base::WithBaseSyncPrimitives(), base::TaskPriority::USER_VISIBLE});
  }

  Worker(std::string agent_label_filter,
         mojo::ScopedDataPipeConsumerHandle proto_stream,
         mojo::ScopedDataPipeProducerHandle json_stream,
         base::OnceCallback<void(bool)> done_callback)
      : agent_label_filter_(std::move(agent_label_filter)),
        json_stream_(std::move(json_stream)),
        done_callback_(std::move(done_callback)),
        trace_processor_(
            perfetto::trace_processor::TraceProcessorStorage::CreateInstance(
                perfetto::trace_processor::Config())),
        drainer_(
            std::make_unique<mojo::DataPipeDrainer>(this,
                                                    std::move(proto_stream))) {}

  Worker(const Worker&) = delete;
  Worker& operator=(const Worker&) = delete;

  ~Worker() override = default;

  // mojo::DataPipeDrainer::Client implementation:
  void OnDataAvailable(base::span<const uint8_t> data) override {
    if (data.empty()) {
      return;
    }
    auto status =
        trace_processor_->Parse(perfetto::trace_processor::TraceBlobView(
            perfetto::trace_processor::TraceBlob::CopyFrom(data.data(),
                                                           data.size())));
    if (!status.ok()) {
      LOG(WARNING) << "TraceProcessor failed to parse trace chunk: "
                   << status.message();
      Finish(/*success=*/false);
    }
  }

  void OnDataComplete() override { Finish(RunExport()); }

 private:
  bool RunExport() {
    auto eof_status = trace_processor_->NotifyEndOfFile();
    if (!eof_status.ok()) {
      LOG(WARNING) << "TraceProcessor NotifyEndOfFile failed: "
                   << eof_status.message();
      return false;
    }

    perfetto::trace_processor::json::LabelFilterPredicate label_filter;
    if (!agent_label_filter_.empty()) {
      label_filter = [this](const char* label) {
        return label != nullptr && agent_label_filter_ == label;
      };
    }

    JsonPipeOutputWriter output_writer(std::move(json_stream_));
    auto export_status = perfetto::trace_processor::json::ExportJson(
        trace_processor_.get(), &output_writer, nullptr, nullptr, label_filter);
    if (!export_status.ok()) {
      LOG(WARNING) << "TraceProcessor ExportJson failed: "
                   << export_status.message();
      return false;
    }

    return output_writer.Flush();
  }

  void Finish(bool success) {
    drainer_.reset();
    trace_processor_.reset();
    json_stream_.reset();
    std::move(done_callback_).Run(success);
  }

  std::string agent_label_filter_;
  mojo::ScopedDataPipeProducerHandle json_stream_;
  base::OnceCallback<void(bool)> done_callback_;
  std::unique_ptr<perfetto::trace_processor::TraceProcessorStorage>
      trace_processor_;
  std::unique_ptr<mojo::DataPipeDrainer> drainer_;
};

TraceJsonExporterService::TraceJsonExporterService(
    mojo::PendingReceiver<mojom::TraceJsonExporter> receiver)
    : receiver_(this, std::move(receiver)) {}

TraceJsonExporterService::~TraceJsonExporterService() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void TraceJsonExporterService::ExportJson(
    const std::string& agent_label_filter,
    mojo::ScopedDataPipeConsumerHandle proto_stream,
    mojo::ScopedDataPipeProducerHandle json_stream,
    ExportJsonCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (worker_) {
    receiver_.ReportBadMessage("ExportJson already in progress");
    return;
  }

  worker_ = base::SequenceBound<Worker>(
      Worker::CreateTaskRunner(), agent_label_filter, std::move(proto_stream),
      std::move(json_stream),
      base::BindPostTaskToCurrentDefault(
          base::BindOnce(&TraceJsonExporterService::OnExportComplete,
                         weak_factory_.GetWeakPtr(), std::move(callback))));
}

void TraceJsonExporterService::OnExportComplete(ExportJsonCallback callback,
                                                bool success) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  worker_.Reset();
  std::move(callback).Run(success);
}

}  // namespace tracing
