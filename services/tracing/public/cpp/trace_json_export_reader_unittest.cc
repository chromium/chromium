// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/tracing/public/cpp/trace_json_export_reader.h"

#include <string>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/string_view_util.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "services/tracing/public/mojom/perfetto_service.mojom.h"
#include "services/tracing/public/mojom/trace_json_exporter.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace tracing {

namespace {

class FakeTracingSessionHost : public mojom::TracingSessionHost {
 public:
  void ChangeTraceConfig(const perfetto::TraceConfig& config) override {}
  void DisableTracing() override {}
  void ReadBuffers(mojo::ScopedDataPipeProducerHandle stream,
                   ReadBuffersCallback callback) override {
    stream.reset();
    std::move(callback).Run();
  }
  void RequestBufferUsage(RequestBufferUsageCallback callback) override {}
  void Flush(base::TimeDelta timeout, FlushCallback callback) override {}
  void DisableTracingAndEmitJson(
      const std::string& agent_label_filter,
      mojo::ScopedDataPipeProducerHandle stream,
      DisableTracingAndEmitJsonCallback callback) override {}
};

// Configurable fake `mojom::TraceJsonExporter` for testing both normal
// interleavings and compromised/misbehaving exporter behavior.
class FakeTraceJsonExporter : public mojom::TraceJsonExporter {
 public:
  using ExportHandler =
      base::OnceCallback<void(mojo::ScopedDataPipeConsumerHandle proto_stream,
                              mojo::ScopedDataPipeProducerHandle json_stream,
                              ExportJsonCallback callback)>;

  explicit FakeTraceJsonExporter(ExportHandler handler)
      : handler_(std::move(handler)) {}

  void Bind(mojo::PendingReceiver<mojom::TraceJsonExporter> receiver) {
    receiver_.Bind(std::move(receiver));
  }

  void ResetReceiver() { receiver_.reset(); }

  void SetDisconnectHandler(base::OnceClosure handler) {
    receiver_.set_disconnect_handler(std::move(handler));
  }

  void ExportJson(const std::string& agent_label_filter,
                  mojo::ScopedDataPipeConsumerHandle proto_stream,
                  mojo::ScopedDataPipeProducerHandle json_stream,
                  ExportJsonCallback callback) override {
    std::move(handler_).Run(std::move(proto_stream), std::move(json_stream),
                            std::move(callback));
  }

 private:
  ExportHandler handler_;
  mojo::Receiver<mojom::TraceJsonExporter> receiver_{this};
};

}  // namespace

TEST(TraceJsonExportReaderTest, ReturnsNullWhenNoBinderRegistered) {
  base::test::TaskEnvironment task_environment;
  FakeTracingSessionHost session_host;
  TraceJsonExportReader::SetExporterBinder(base::NullCallback());

  auto reader = TraceJsonExportReader::Start(
      &session_host, "", base::DoNothing(), base::DoNothing());
  EXPECT_EQ(reader, nullptr);
}

TEST(TraceJsonExportReaderTest, SucceedsWhenStreamEofPrecedesExportReply) {
  base::test::TaskEnvironment task_environment;
  FakeTracingSessionHost session_host;
  mojom::TraceJsonExporter::ExportJsonCallback held_callback;

  FakeTraceJsonExporter exporter(base::BindOnce(
      [](mojom::TraceJsonExporter::ExportJsonCallback* held_cb,
         mojo::ScopedDataPipeConsumerHandle proto_stream,
         mojo::ScopedDataPipeProducerHandle json_stream,
         mojom::TraceJsonExporter::ExportJsonCallback callback) {
        size_t written = 0;
        ASSERT_EQ(
            json_stream->WriteData(base::byte_span_from_cstring("{\"ok\":1}"),
                                   MOJO_WRITE_DATA_FLAG_NONE, written),
            MOJO_RESULT_OK);
        // Close `json_stream` before replying to `ExportJson()`.
        json_stream.reset();
        *held_cb = std::move(callback);
      },
      &held_callback));

  std::string received;
  base::test::TestFuture<bool> done;
  auto reader = TraceJsonExportReader::StartForTesting(
      &session_host, "",
      base::BindRepeating(&FakeTraceJsonExporter::Bind,
                          base::Unretained(&exporter)),
      base::BindRepeating(
          [](std::string* out, base::span<const uint8_t> data) {
            out->append(base::as_string_view(data));
          },
          &received),
      done.GetCallback());
  ASSERT_TRUE(reader);

  ASSERT_TRUE(base::test::RunUntil(
      [&] { return received == "{\"ok\":1}" && held_callback; }));
  EXPECT_FALSE(done.IsReady());

  std::move(held_callback).Run(/*success=*/true);
  EXPECT_TRUE(done.Get());
  EXPECT_EQ(received, "{\"ok\":1}");
}

TEST(TraceJsonExportReaderTest, SucceedsWhenExportReplyPrecedesStreamEof) {
  base::test::TaskEnvironment task_environment;
  FakeTracingSessionHost session_host;
  mojo::ScopedDataPipeProducerHandle held_json_stream;

  FakeTraceJsonExporter exporter(base::BindOnce(
      [](mojo::ScopedDataPipeProducerHandle* held_stream,
         mojo::ScopedDataPipeConsumerHandle proto_stream,
         mojo::ScopedDataPipeProducerHandle json_stream,
         mojom::TraceJsonExporter::ExportJsonCallback callback) {
        size_t written = 0;
        ASSERT_EQ(
            json_stream->WriteData(base::byte_span_from_cstring("{\"ok\":2}"),
                                   MOJO_WRITE_DATA_FLAG_NONE, written),
            MOJO_RESULT_OK);
        // Reply before closing `json_stream`.
        *held_stream = std::move(json_stream);
        std::move(callback).Run(/*success=*/true);
      },
      &held_json_stream));

  std::string received;
  base::test::TestFuture<bool> done;
  base::test::TestFuture<void> exporter_disconnected;
  auto reader = TraceJsonExportReader::StartForTesting(
      &session_host, "",
      base::BindRepeating(
          [](FakeTraceJsonExporter* exporter,
             base::test::TestFuture<void>* on_disconnect,
             mojo::PendingReceiver<mojom::TraceJsonExporter> receiver) {
            exporter->Bind(std::move(receiver));
            exporter->SetDisconnectHandler(on_disconnect->GetCallback());
          },
          base::Unretained(&exporter),
          base::Unretained(&exporter_disconnected)),
      base::BindRepeating(
          [](std::string* out, base::span<const uint8_t> data) {
            out->append(base::as_string_view(data));
          },
          &received),
      done.GetCallback());
  ASSERT_TRUE(reader);

  // Reader releases `json_exporter_` as soon as `ExportJson(true)` arrives,
  // while continuing to wait for `json_stream` EOF.
  ASSERT_TRUE(exporter_disconnected.Wait());
  EXPECT_FALSE(done.IsReady());

  held_json_stream.reset();
  EXPECT_TRUE(done.Get());
  EXPECT_EQ(received, "{\"ok\":2}");
}

TEST(TraceJsonExportReaderTest, AbortsOnExporterDisconnect) {
  base::test::TaskEnvironment task_environment;
  FakeTracingSessionHost session_host;
  mojo::ScopedDataPipeProducerHandle held_json_stream;

  FakeTraceJsonExporter* exporter_ptr = nullptr;
  FakeTraceJsonExporter exporter(base::BindOnce(
      [](FakeTraceJsonExporter** exporter_out,
         mojo::ScopedDataPipeProducerHandle* held_stream,
         mojo::ScopedDataPipeConsumerHandle proto_stream,
         mojo::ScopedDataPipeProducerHandle json_stream,
         mojom::TraceJsonExporter::ExportJsonCallback callback) {
        *held_stream = std::move(json_stream);
        // Simulate utility process crash by dropping the receiver without
        // replying.
        (*exporter_out)->ResetReceiver();
      },
      &exporter_ptr, &held_json_stream));
  exporter_ptr = &exporter;

  base::test::TestFuture<bool> done;
  auto reader = TraceJsonExportReader::StartForTesting(
      &session_host, "",
      base::BindRepeating(&FakeTraceJsonExporter::Bind,
                          base::Unretained(&exporter)),
      base::DoNothing(), done.GetCallback());
  ASSERT_TRUE(reader);

  EXPECT_FALSE(done.Get());
}

TEST(TraceJsonExportReaderTest,
     AbortsImmediatelyOnExportFailureBeforeStreamEof) {
  base::test::TaskEnvironment task_environment;
  FakeTracingSessionHost session_host;
  mojo::ScopedDataPipeProducerHandle held_json_stream;

  FakeTraceJsonExporter exporter(base::BindOnce(
      [](mojo::ScopedDataPipeProducerHandle* held_stream,
         mojo::ScopedDataPipeConsumerHandle proto_stream,
         mojo::ScopedDataPipeProducerHandle json_stream,
         mojom::TraceJsonExporter::ExportJsonCallback callback) {
        // Report failure while intentionally keeping `json_stream` open.
        *held_stream = std::move(json_stream);
        std::move(callback).Run(/*success=*/false);
      },
      &held_json_stream));

  base::test::TestFuture<bool> done;
  auto reader = TraceJsonExportReader::StartForTesting(
      &session_host, "",
      base::BindRepeating(&FakeTraceJsonExporter::Bind,
                          base::Unretained(&exporter)),
      base::DoNothing(), done.GetCallback());
  ASSERT_TRUE(reader);

  EXPECT_FALSE(done.Get());
}

TEST(TraceJsonExportReaderTest, EnforcesMaxOutputBytes) {
  base::test::TaskEnvironment task_environment;
  FakeTracingSessionHost session_host;
  mojo::ScopedDataPipeProducerHandle held_json_stream;

  FakeTraceJsonExporter exporter(base::BindOnce(
      [](mojo::ScopedDataPipeProducerHandle* held_stream,
         mojo::ScopedDataPipeConsumerHandle proto_stream,
         mojo::ScopedDataPipeProducerHandle json_stream,
         mojom::TraceJsonExporter::ExportJsonCallback callback) {
        std::string payload(256, 'A');
        size_t written = 0;
        ASSERT_EQ(json_stream->WriteData(base::as_byte_span(payload),
                                         MOJO_WRITE_DATA_FLAG_NONE, written),
                  MOJO_RESULT_OK);
        *held_stream = std::move(json_stream);
        std::move(callback).Run(/*success=*/true);
      },
      &held_json_stream));

  size_t forwarded_bytes = 0;
  base::test::TestFuture<bool> done;
  TraceJsonExportReader::Limits limits;
  limits.max_output_bytes = 64;
  auto reader = TraceJsonExportReader::StartForTesting(
      &session_host, "",
      base::BindRepeating(&FakeTraceJsonExporter::Bind,
                          base::Unretained(&exporter)),
      base::BindRepeating(
          [](size_t* forwarded, base::span<const uint8_t> data) {
            *forwarded += data.size();
          },
          &forwarded_bytes),
      done.GetCallback(), limits);
  ASSERT_TRUE(reader);

  EXPECT_FALSE(done.Get());
  EXPECT_EQ(forwarded_bytes, 0u);
}

TEST(TraceJsonExportReaderTest, EnforcesPostExportDrainTimeout) {
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  FakeTracingSessionHost session_host;
  mojo::ScopedDataPipeProducerHandle held_json_stream;

  FakeTraceJsonExporter exporter(base::BindOnce(
      [](mojo::ScopedDataPipeProducerHandle* held_stream,
         mojo::ScopedDataPipeConsumerHandle proto_stream,
         mojo::ScopedDataPipeProducerHandle json_stream,
         mojom::TraceJsonExporter::ExportJsonCallback callback) {
        // Reply success=true, then refuse to close `json_stream`.
        *held_stream = std::move(json_stream);
        std::move(callback).Run(/*success=*/true);
      },
      &held_json_stream));

  base::test::TestFuture<bool> done;
  TraceJsonExportReader::Limits limits;
  limits.export_timeout = base::Seconds(30);
  limits.post_export_drain_timeout = base::Seconds(2);
  auto reader = TraceJsonExportReader::StartForTesting(
      &session_host, "",
      base::BindRepeating(&FakeTraceJsonExporter::Bind,
                          base::Unretained(&exporter)),
      base::DoNothing(), done.GetCallback(), limits);
  ASSERT_TRUE(reader);

  task_environment.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(done.IsReady());
  task_environment.FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(done.IsReady());
  EXPECT_FALSE(done.Get());
}

TEST(TraceJsonExportReaderTest, EnforcesExportTimeout) {
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  FakeTracingSessionHost session_host;
  mojo::ScopedDataPipeProducerHandle held_json_stream;
  mojom::TraceJsonExporter::ExportJsonCallback held_callback;

  FakeTraceJsonExporter exporter(base::BindOnce(
      [](mojo::ScopedDataPipeProducerHandle* held_stream,
         mojom::TraceJsonExporter::ExportJsonCallback* held_cb,
         mojo::ScopedDataPipeConsumerHandle proto_stream,
         mojo::ScopedDataPipeProducerHandle json_stream,
         mojom::TraceJsonExporter::ExportJsonCallback callback) {
        // Hang indefinitely without replying or closing `json_stream`.
        *held_stream = std::move(json_stream);
        *held_cb = std::move(callback);
      },
      &held_json_stream, &held_callback));

  base::test::TestFuture<bool> done;
  TraceJsonExportReader::Limits limits;
  limits.export_timeout = base::Seconds(5);
  auto reader = TraceJsonExportReader::StartForTesting(
      &session_host, "",
      base::BindRepeating(&FakeTraceJsonExporter::Bind,
                          base::Unretained(&exporter)),
      base::DoNothing(), done.GetCallback(), limits);
  ASSERT_TRUE(reader);

  task_environment.FastForwardBy(base::Seconds(4));
  EXPECT_FALSE(done.IsReady());
  task_environment.FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(done.IsReady());
  EXPECT_FALSE(done.Get());
}

}  // namespace tracing
