// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/tracing/tracing_service.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/barrier_closure.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/json/json_reader.h"
#include "base/memory/unsafe_shared_memory_region.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/test_future.h"
#include "base/test/test_simple_task_runner.h"
#include "base/threading/thread.h"
#include "base/threading/thread_restrictions.h"
#include "base/trace_event/trace_config.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "services/tracing/perfetto/test_utils.h"
#include "services/tracing/public/cpp/perfetto/perfetto_config.h"
#include "services/tracing/public/cpp/perfetto/perfetto_file_util.h"
#include "services/tracing/public/cpp/perfetto/perfetto_traced_process.h"
#include "services/tracing/public/cpp/perfetto/trace_packet_tokenizer.h"
#include "services/tracing/public/cpp/traced_process_impl.h"
#include "services/tracing/public/mojom/perfetto_service.mojom.h"
#include "services/tracing/public/mojom/traced_process.mojom.h"
#include "services/tracing/public/mojom/tracing_service.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/perfetto/include/perfetto/ext/tracing/core/trace_packet.h"
#include "third_party/perfetto/include/perfetto/tracing/core/data_source_config.h"
#include "third_party/perfetto/include/perfetto/tracing/data_source.h"
#include "third_party/perfetto/include/perfetto/tracing/tracing.h"
#include "third_party/perfetto/protos/perfetto/common/data_source_descriptor.gen.h"
#include "third_party/perfetto/protos/perfetto/common/trace_stats.pb.h"
#include "third_party/perfetto/protos/perfetto/common/tracing_service_state.gen.h"
#include "third_party/perfetto/protos/perfetto/trace/test_event.pbzero.h"
#include "third_party/perfetto/protos/perfetto/trace/trace.pb.h"
#include "third_party/perfetto/protos/perfetto/trace/trace_packet.pb.h"
#include "third_party/perfetto/protos/perfetto/trace/trace_packet.pbzero.h"

namespace tracing {

using ::testing::_;

class TracingServiceTest : public testing::Test {
 public:
  TracingServiceTest() : service_(&perfetto_service_) {}

  TracingServiceTest(const TracingServiceTest&) = delete;
  TracingServiceTest& operator=(const TracingServiceTest&) = delete;

  void SetUp() override {
    perfetto_service()->SetActiveServicePidsInitialized();
  }

 protected:
  PerfettoService* perfetto_service() { return &perfetto_service_; }
  mojom::TracingService* service() { return &service_; }

  void EnableClientApiConsumer() {
    // Tell PerfettoTracedProcess how to connect to the service. This enables
    // the consumer part of the client API.
    static mojom::TracingService* s_service;
    s_service = service();
    auto factory = []() -> mojom::TracingService& { return *s_service; };
    PerfettoTracedProcess::Get().SetConsumerConnectionFactory(
        factory, base::SequencedTaskRunner::GetCurrentDefault());
  }

  void EnableClientApiProducer() {
    // Connect the producer part of the client API. AddClient() will end up
    // calling TracedProcessImpl::ConnectToTracingService(), which will in turn
    // route the PerfettoService interface to the client API backend.
    mojo::PendingRemote<tracing::mojom::TracedProcess> traced_process_remote;
    traced_process_receiver_ =
        std::make_unique<mojo::Receiver<tracing::mojom::TracedProcess>>(
            tracing::TracedProcessImpl::GetInstance());
    traced_process_receiver_->Bind(
        traced_process_remote.InitWithNewPipeAndPassReceiver());
    auto client_info = mojom::ClientInfo::New(base::GetCurrentProcId(),
                                              std::move(traced_process_remote));
    service()->AddClient(std::move(client_info));
    perfetto_service()->SetActiveServicePidsInitialized();
  }

  static size_t CountTestPackets(const char* data, size_t length) {
    if (!length)
      return 0;
    size_t test_packet_count = 0;
    perfetto::protos::Trace trace;
    EXPECT_TRUE(trace.ParseFromArray(data, length));
    for (const auto& packet : trace.packet()) {
      if (packet.has_for_testing()) {
        EXPECT_EQ(kPerfettoTestString, packet.for_testing().str());
        test_packet_count++;
      }
    }
    return test_packet_count;
  }

  // Connects a mock producer with the given data source to the in-process
  // Perfetto service.
  std::unique_ptr<MockProducer> ConnectMockProducer(
      const std::string& data_source_name) {
    auto producer = std::make_unique<MockProducer>();
    base::RunLoop on_producer_connected;
    producer->Connect(perfetto_service(), "org.chromium-123");
    EXPECT_CALL(*producer, OnConnect())
        .WillOnce(
            base::test::RunOnceClosure(on_producer_connected.QuitClosure()));
    on_producer_connected.Run();
    producer->RegisterDataSource(data_source_name);
    return producer;
  }

  size_t ReadAndCountTestPackets(perfetto::TracingSession& session) {
    size_t test_packet_count = 0;
    base::RunLoop wait_for_data_loop;
    session.ReadTrace(
        [&wait_for_data_loop, &test_packet_count](
            perfetto::TracingSession::ReadTraceCallbackArgs args) {
          test_packet_count += CountTestPackets(args.data, args.size);
          if (!args.has_more)
            wait_for_data_loop.Quit();
        });
    wait_for_data_loop.Run();
    return test_packet_count;
  }

  void FastForwardBy(base::TimeDelta delta) {
    task_environment_.FastForwardBy(delta);
  }

 private:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::IO,
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  PerfettoService perfetto_service_;
  TracedProcessForTesting traced_process_{
      base::SingleThreadTaskRunner::GetCurrentDefault()};
  TracingService service_;

  std::unique_ptr<mojo::Receiver<tracing::mojom::TracedProcess>>
      traced_process_receiver_;
};

class TestTracingClient : public mojom::TracingSessionClient {
 public:
  void StartTracing(mojom::TracingService* service,
                    base::OnceClosure on_tracing_enabled) {
    on_tracing_enabled_callback_ = std::move(on_tracing_enabled);
    service->BindConsumerHost(consumer_host_.BindNewPipeAndPassReceiver());

    perfetto::TraceConfig perfetto_config =
        tracing::GetDefaultPerfettoConfig(base::trace_event::TraceConfig(""),
                                          /*privacy_filtering_enabled=*/false);

    consumer_host_->EnableTracing(
        tracing_session_host_.BindNewPipeAndPassReceiver(),
        receiver_.BindNewPipeAndPassRemote(), std::move(perfetto_config),
        base::File());
  }

  void StopTracing(base::OnceClosure on_tracing_stopped) {
    tracing_disabled_callback_ = std::move(on_tracing_stopped);
    tracing_session_host_->DisableTracing();
  }

  // tracing::mojom::TracingSessionClient implementation:
  void OnTracingEnabled() override {
    if (on_tracing_enabled_callback_) {
      std::move(on_tracing_enabled_callback_).Run();
    }
  }

  void OnTracingDisabled(bool success) override {
    if (tracing_disabled_callback_) {
      std::move(tracing_disabled_callback_).Run();
    }
  }

 private:
  base::OnceClosure on_tracing_enabled_callback_;
  base::OnceClosure tracing_disabled_callback_;

  mojo::Remote<mojom::ConsumerHost> consumer_host_;
  mojo::Remote<mojom::TracingSessionHost> tracing_session_host_;
  mojo::Receiver<mojom::TracingSessionClient> receiver_{this};
};

TEST_F(TracingServiceTest, TracingServiceInstantiate) {
  TestTracingClient tracing_client;

  base::RunLoop tracing_started;
  tracing_client.StartTracing(service(), tracing_started.QuitClosure());
  tracing_started.Run();

  base::RunLoop tracing_stopped;
  tracing_client.StopTracing(tracing_stopped.QuitClosure());
  tracing_stopped.Run();
}

TEST_F(TracingServiceTest, PerfettoClientConsumer) {
  // Set up API bindings.
  EnableClientApiConsumer();

  // Register a mock producer with an in-process Perfetto service.
  auto pid = 123;
  size_t kNumPackets = 10;
  MockProducer producer;
  base::RunLoop on_producer_connected;
  producer.Connect(perfetto_service(),
                   std::string("org.chromium-") + base::NumberToString(pid));
  EXPECT_CALL(producer, OnConnect())
      .WillOnce(
          base::test::RunOnceClosure(on_producer_connected.QuitClosure()));
  on_producer_connected.Run();
  producer.RegisterDataSource("com.example.mock_data_source");

  // Start a tracing session using the client API.
  auto session =
      perfetto::Tracing::NewTrace(perfetto::BackendType::kCustomBackend);
  perfetto::TraceConfig perfetto_config;
  perfetto_config.add_buffers()->set_size_kb(1024);
  auto* ds_cfg = perfetto_config.add_data_sources()->mutable_config();
  ds_cfg->set_name("com.example.mock_data_source");
  session->Setup(perfetto_config);

  base::RunLoop wait_for_start;
  std::unique_ptr<perfetto::TraceWriter> writer;
  EXPECT_CALL(producer, OnStartDataSource("com.example.mock_data_source", _))
      .WillOnce(
          [&](const std::string& name, perfetto::DataSourceInstanceID ds_id) {
            writer = producer.CreateTraceWriter(ds_id);
            wait_for_start.Quit();
          });

  session->Start();
  wait_for_start.Run();

  MockProducer::WritePackets(*writer, kNumPackets);

  // Stop the session and wait for it to stop. Note that we can't use the
  // blocking API here because the service runs on the current sequence.
  base::RunLoop wait_for_stop_loop;
  session->SetOnStopCallback(
      [&wait_for_stop_loop] { wait_for_stop_loop.Quit(); });
  session->Stop();
  wait_for_stop_loop.Run();

  // Verify tracing session statistics.
  base::RunLoop wait_for_stats_loop;
  perfetto::protos::TraceStats stats;
  auto stats_callback =
      [&wait_for_stats_loop,
       &stats](perfetto::TracingSession::GetTraceStatsCallbackArgs args) {
        EXPECT_TRUE(args.success);
        EXPECT_TRUE(stats.ParseFromArray(args.trace_stats_data.data(),
                                         args.trace_stats_data.size()));
        wait_for_stats_loop.Quit();
      };
  session->GetTraceStats(std::move(stats_callback));
  wait_for_stats_loop.Run();
  EXPECT_EQ(1024u * 1024u, stats.buffer_stats(0).buffer_size());
  EXPECT_GT(stats.buffer_stats(0).bytes_written(), 0u);
  EXPECT_EQ(0u, stats.buffer_stats(0).trace_writer_packet_loss());

  // Read and verify the data.
  EXPECT_EQ(kNumPackets, ReadAndCountTestPackets(*session));
}

TEST_F(TracingServiceTest, PerfettoClientConsumerFlush) {
  EnableClientApiConsumer();
  std::unique_ptr<MockProducer> producer =
      ConnectMockProducer("com.example.mock_data_source");

  auto session =
      perfetto::Tracing::NewTrace(perfetto::BackendType::kCustomBackend);
  perfetto::TraceConfig perfetto_config;
  perfetto_config.add_buffers()->set_size_kb(1024);
  perfetto_config.add_data_sources()->mutable_config()->set_name(
      "com.example.mock_data_source");
  session->Setup(perfetto_config);

  base::RunLoop wait_for_start;
  std::unique_ptr<perfetto::TraceWriter> writer;
  EXPECT_CALL(*producer, OnStartDataSource("com.example.mock_data_source", _))
      .WillOnce(
          [&](const std::string& name, perfetto::DataSourceInstanceID ds_id) {
            writer = producer->CreateTraceWriter(ds_id);
            wait_for_start.Quit();
          });
  session->Start();
  wait_for_start.Run();

  // A flush through the client API reaches the producer, which only writes
  // data when flushed.
  EXPECT_CALL(*producer, OnFlush()).WillOnce([&] {
    // Only emits data when flushed.
    MockProducer::WritePackets(*writer, 10);
    writer->Flush();
  });
  base::RunLoop wait_for_flush;
  bool flush_success = false;
  session->Flush([&](bool success) {
    flush_success = success;
    wait_for_flush.Quit();
  });
  wait_for_flush.Run();
  EXPECT_TRUE(flush_success);
  base::RunLoop wait_for_stop;
  session->SetOnStopCallback([&wait_for_stop] { wait_for_stop.Quit(); });
  session->Stop();
  wait_for_stop.Run();
  EXPECT_EQ(10u, ReadAndCountTestPackets(*session));
}

TEST_F(TracingServiceTest, PerfettoClientConsumerPeriodicFlush) {
  EnableClientApiConsumer();
  std::unique_ptr<MockProducer> producer =
      ConnectMockProducer("com.example.mock_data_source");

  // The flush period must survive the trip through the mojo TraceConfig for
  // the service to flush periodically.
  auto session =
      perfetto::Tracing::NewTrace(perfetto::BackendType::kCustomBackend);
  perfetto::TraceConfig perfetto_config;
  perfetto_config.add_buffers()->set_size_kb(1024);
  perfetto_config.set_flush_period_ms(10);
  perfetto_config.add_data_sources()->mutable_config()->set_name(
      "com.example.mock_data_source");
  session->Setup(perfetto_config);

  // Wait for two periodic flushes, without any explicit flush request.
  base::RunLoop wait_for_periodic_flushes;
  base::RepeatingClosure barrier =
      base::BarrierClosure(2, wait_for_periodic_flushes.QuitClosure());
  EXPECT_CALL(*producer, OnFlush())
      .WillOnce(base::test::RunClosure(barrier))
      .WillOnce(base::test::RunClosure(barrier))
      .WillRepeatedly([] {});
  session->Start();
  wait_for_periodic_flushes.Run();

  base::RunLoop wait_for_stop;
  session->SetOnStopCallback([&wait_for_stop] { wait_for_stop.Quit(); });
  session->Stop();
  wait_for_stop.Run();
}

TEST_F(TracingServiceTest, PerfettoClientConsumerLegacyJson) {
  // Set up API bindings.
  EnableClientApiConsumer();

  // Start a tracing session with legacy JSON exporting.
  auto session =
      perfetto::Tracing::NewTrace(perfetto::BackendType::kCustomBackend);
  perfetto::TraceConfig perfetto_config = GetDefaultPerfettoConfig(
      base::trace_event::TraceConfig(), /*privacy_filtering_enabled=*/false,
      /*convert_to_legacy_json=*/true);
  session->Setup(perfetto_config);
  base::RunLoop wait_for_start_loop;
  session->SetOnStartCallback(
      [&wait_for_start_loop] { wait_for_start_loop.Quit(); });
  session->Start();

  // Stop the session and wait for it to stop. Note that we can't use the
  // blocking API here because the service runs on the current sequence.
  base::RunLoop wait_for_stop_loop;
  session->SetOnStopCallback(
      [&wait_for_stop_loop] { wait_for_stop_loop.Quit(); });
  session->Stop();
  wait_for_stop_loop.Run();

  // Read and verify the JSON data.
  base::RunLoop wait_for_data_loop;
  TracePacketTokenizer tokenizer;
  std::string json;
  session->ReadTrace([&wait_for_data_loop, &tokenizer, &json](
                         perfetto::TracingSession::ReadTraceCallbackArgs args) {
    if (args.size) {
      auto packets = tokenizer.Parse(
          base::as_bytes(base::span(std::string_view(args.data, args.size))));
      for (const auto& packet : packets) {
        for (const auto& slice : packet.slices()) {
          json += std::string(reinterpret_cast<const char*>(slice.start),
                              slice.size);
        }
      }
    }
    if (!args.has_more)
      wait_for_data_loop.Quit();
  });
  wait_for_data_loop.Run();
  DCHECK(!tokenizer.has_more());

  std::optional<base::Value> result =
      base::JSONReader::Read(json, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->GetDict().contains("traceEvents"));
}

class CustomDataSource : public perfetto::DataSource<CustomDataSource> {
 public:
  struct Events {
    base::RunLoop wait_for_setup_loop;
    base::RunLoop wait_for_start_loop;
    base::RunLoop wait_for_stop_loop;
  };

  static void set_events(Events* events) { events_ = events; }

  void OnSetup(const SetupArgs&) override {
    events_->wait_for_setup_loop.Quit();
  }
  void OnStart(const StartArgs&) override {
    events_->wait_for_start_loop.Quit();
  }
  void OnStop(const StopArgs&) override { events_->wait_for_stop_loop.Quit(); }

 private:
  static Events* events_;
};

CustomDataSource::Events* CustomDataSource::events_;

TEST_F(TracingServiceTest, PerfettoClientProducer) {
  // Set up API bindings.
  EnableClientApiConsumer();
  EnableClientApiProducer();

  perfetto::DataSourceDescriptor dsd;
  dsd.set_name("com.example.custom_data_source");
  CustomDataSource::Events ds_events;
  CustomDataSource::set_events(&ds_events);
  CustomDataSource::Register(dsd);

  // Start a tracing session using the client API.
  auto session =
      perfetto::Tracing::NewTrace(perfetto::BackendType::kCustomBackend);
  perfetto::TraceConfig perfetto_config;
  perfetto_config.add_buffers()->set_size_kb(1024);
  auto* ds_cfg = perfetto_config.add_data_sources()->mutable_config();
  ds_cfg->set_name("com.example.custom_data_source");
  session->Setup(perfetto_config);
  session->Start();

  ds_events.wait_for_setup_loop.Run();
  ds_events.wait_for_start_loop.Run();

  // Write more data to check the commit flow works too.
  size_t kNumPackets = 1000;
  CustomDataSource::Trace([kNumPackets](CustomDataSource::TraceContext ctx) {
    for (size_t i = 0; i < kNumPackets / 2; i++) {
      ctx.NewTracePacket()->set_for_testing()->set_str(
          tracing::kPerfettoTestString);
    }
    ctx.Flush();
  });

  // Write half of the data from another thread to check TLS is hooked up
  // properly.
  base::Thread thread("TestThread");
  thread.Start();
  thread.task_runner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([kNumPackets] {
        CustomDataSource::Trace(
            [kNumPackets](CustomDataSource::TraceContext ctx) {
              for (size_t i = 0; i < kNumPackets / 2; i++) {
                ctx.NewTracePacket()->set_for_testing()->set_str(
                    tracing::kPerfettoTestString);
              }
              ctx.Flush();
            });
      }));
  thread.Stop();

  // Stop the session and wait for it to stop. Note that we can't use the
  // blocking variants here because the service runs on the current sequence.
  base::RunLoop wait_for_stop_loop;
  session->SetOnStopCallback(
      [&wait_for_stop_loop] { wait_for_stop_loop.Quit(); });
  session->Stop();
  ds_events.wait_for_stop_loop.Run();
  wait_for_stop_loop.Run();

  // Read and verify the data.
  EXPECT_EQ(kNumPackets, ReadAndCountTestPackets(*session));
}

TEST_F(TracingServiceTest, PerfettoClientProducerReconnect) {
  EnableClientApiConsumer();
  EnableClientApiProducer();

  perfetto::DataSourceDescriptor dsd;
  dsd.set_name("com.example.custom_data_source_reconnect");
  CustomDataSource::Events ds_events;
  CustomDataSource::set_events(&ds_events);
  CustomDataSource::Register(dsd);

  // First tracing session.
  {
    auto session =
        perfetto::Tracing::NewTrace(perfetto::BackendType::kCustomBackend);
    perfetto::TraceConfig perfetto_config;
    perfetto_config.add_buffers()->set_size_kb(1024);
    auto* ds_cfg = perfetto_config.add_data_sources()->mutable_config();
    ds_cfg->set_name("com.example.custom_data_source_reconnect");
    session->Setup(perfetto_config);
    session->Start();

    ds_events.wait_for_setup_loop.Run();
    ds_events.wait_for_start_loop.Run();

    size_t kNumPackets = 10;
    CustomDataSource::Trace([kNumPackets](CustomDataSource::TraceContext ctx) {
      for (size_t i = 0; i < kNumPackets; i++) {
        ctx.NewTracePacket()->set_for_testing()->set_str(
            tracing::kPerfettoTestString);
      }
      ctx.Flush();
    });

    base::RunLoop wait_for_stop_loop;
    session->SetOnStopCallback(
        [&wait_for_stop_loop] { wait_for_stop_loop.Quit(); });
    session->Stop();
    ds_events.wait_for_stop_loop.Run();
    wait_for_stop_loop.Run();

    EXPECT_EQ(kNumPackets, ReadAndCountTestPackets(*session));
  }

  // Simulate Mojo disconnect by dropping the service's producer endpoints.
  perfetto_service()->DisconnectAllProducersForTesting();

  // Reconnect the producer.
  EnableClientApiProducer();

  // Second tracing session after reconnection.
  {
    CustomDataSource::Events ds_events_reconnect;
    CustomDataSource::set_events(&ds_events_reconnect);

    auto session =
        perfetto::Tracing::NewTrace(perfetto::BackendType::kCustomBackend);
    perfetto::TraceConfig perfetto_config;
    perfetto_config.add_buffers()->set_size_kb(1024);
    auto* ds_cfg = perfetto_config.add_data_sources()->mutable_config();
    ds_cfg->set_name("com.example.custom_data_source_reconnect");
    session->Setup(perfetto_config);
    session->Start();

    ds_events_reconnect.wait_for_setup_loop.Run();
    ds_events_reconnect.wait_for_start_loop.Run();

    size_t kNumPackets = 10;
    CustomDataSource::Trace([kNumPackets](CustomDataSource::TraceContext ctx) {
      for (size_t i = 0; i < kNumPackets; i++) {
        ctx.NewTracePacket()->set_for_testing()->set_str(
            tracing::kPerfettoTestString);
      }
      ctx.Flush();
    });

    base::RunLoop wait_for_stop_loop;
    session->SetOnStopCallback(
        [&wait_for_stop_loop] { wait_for_stop_loop.Quit(); });
    session->Stop();
    ds_events_reconnect.wait_for_stop_loop.Run();
    wait_for_stop_loop.Run();

    EXPECT_EQ(kNumPackets, ReadAndCountTestPackets(*session));
  }
}

TEST_F(TracingServiceTest, TraceToFile) {
  // Set up API bindings.
  EnableClientApiConsumer();

  // Register a mock producer with an in-process Perfetto service.
  auto pid = 123;
  size_t kNumPackets = 10;
  MockProducer producer;
  base::RunLoop on_producer_connected;
  producer.Connect(perfetto_service(),
                   std::string("org.chromium-") + base::NumberToString(pid));
  EXPECT_CALL(producer, OnConnect())
      .WillOnce(
          base::test::RunOnceClosure(on_producer_connected.QuitClosure()));
  on_producer_connected.Run();
  producer.RegisterDataSource("com.example.mock_data_source");

  base::FilePath output_file_path;
  ASSERT_TRUE(base::CreateTemporaryFile(&output_file_path));

  base::File output_file;
  output_file.Initialize(output_file_path,
                         base::File::FLAG_OPEN | base::File::FLAG_WRITE);

  // Start a tracing session using the client API.
  auto session =
      perfetto::Tracing::NewTrace(perfetto::BackendType::kCustomBackend);
  perfetto::TraceConfig perfetto_config;
  perfetto_config.add_buffers()->set_size_kb(1024);
  auto* ds_cfg = perfetto_config.add_data_sources()->mutable_config();
  ds_cfg->set_name("com.example.mock_data_source");
  perfetto::base::ScopedFile fd = ToPerfettoScopedFile(std::move(output_file));
  session->Setup(perfetto_config, fd.get());

  base::RunLoop wait_for_start;
  std::unique_ptr<perfetto::TraceWriter> writer;
  EXPECT_CALL(producer, OnStartDataSource("com.example.mock_data_source", _))
      .WillOnce(
          [&](const std::string& name, perfetto::DataSourceInstanceID ds_id) {
            writer = producer.CreateTraceWriter(ds_id);
            wait_for_start.Quit();
          });

  session->Start();
  wait_for_start.Run();

  MockProducer::WritePackets(*writer, kNumPackets);

  // Stop the session and wait for it to stop. Note that we can't use the
  // blocking API here because the service runs on the current sequence.
  base::RunLoop wait_for_stop_loop;
  session->SetOnStopCallback(
      [&wait_for_stop_loop] { wait_for_stop_loop.Quit(); });
  session->Stop();
  wait_for_stop_loop.Run();

  // Read and verify the data.
  std::string trace;
  base::ScopedAllowBlockingForTesting allow_blocking;
  ASSERT_TRUE(base::ReadFileToString(output_file_path, &trace));
  EXPECT_EQ(kNumPackets, CountTestPackets(trace.data(), trace.length()));
}

TEST_F(TracingServiceTest, DeferredConsumerConnection) {
  perfetto::DataSourceDescriptor dsd;
  dsd.set_name("com.example.custom_data_source_deferred");
  CustomDataSource::Events ds_events;
  CustomDataSource::set_events(&ds_events);
  CustomDataSource::Register(dsd);

  // Create, configure, and start a tracing session BEFORE the consumer and
  // producer are connected to the tracing service (simulating early startup).
  auto session =
      perfetto::Tracing::NewTrace(perfetto::BackendType::kCustomBackend);
  perfetto::TraceConfig perfetto_config;
  perfetto_config.add_buffers()->set_size_kb(1024);
  auto* ds_cfg = perfetto_config.add_data_sources()->mutable_config();
  ds_cfg->set_name("com.example.custom_data_source_deferred");
  session->Setup(perfetto_config);
  session->Start();

  // Wait for InitializeConsumer() -> ConnectConsumer() to execute on the
  // Perfetto task runner before SetConsumerConnectionFactory() is called.
  base::RunLoop wait_for_consumer_init;
  PerfettoTracedProcess::GetTaskRunner()->PostTask(
      FROM_HERE, wait_for_consumer_init.QuitClosure());
  wait_for_consumer_init.Run();

  // Now connect both consumer and producer to the tracing service; the pending
  // consumer endpoint should connect and start the buffered session.
  EnableClientApiConsumer();
  EnableClientApiProducer();

  ds_events.wait_for_setup_loop.Run();
  ds_events.wait_for_start_loop.Run();

  size_t kNumPackets = 10;
  CustomDataSource::Trace([kNumPackets](CustomDataSource::TraceContext ctx) {
    for (size_t i = 0; i < kNumPackets; i++) {
      ctx.NewTracePacket()->set_for_testing()->set_str(
          tracing::kPerfettoTestString);
    }
    ctx.Flush();
  });

  base::RunLoop wait_for_stop_loop;
  session->SetOnStopCallback(
      [&wait_for_stop_loop] { wait_for_stop_loop.Quit(); });
  session->Stop();
  ds_events.wait_for_stop_loop.Run();
  wait_for_stop_loop.Run();

  EXPECT_EQ(kNumPackets, ReadAndCountTestPackets(*session));
}

// Fake tracing service that exposes the raw mojom::ProducerClient of the client
// API producer, to simulate a compromised tracing service. See
// crbug.com/575094506.
class FakePerfettoService : public mojom::PerfettoService {
 public:
  void ConnectProducerAndWait() {
    base::RunLoop wait_for_connection;
    on_connected_ = wait_for_connection.QuitClosure();
    PerfettoTracedProcess::Get().ConnectProducer(
        receiver_.BindNewPipeAndPassRemote());
    wait_for_connection.Run();
  }

  mojom::ProducerClient& producer_client() { return *producer_client_; }
  bool is_producer_connected() const { return producer_client_.is_connected(); }

  // mojom::PerfettoService implementation:
  void ConnectToProducerHost(
      mojo::PendingRemote<mojom::ProducerClient> producer_client,
      mojo::PendingReceiver<mojom::ProducerHost> producer_host_receiver,
      base::UnsafeSharedMemoryRegion shared_memory,
      uint64_t shared_memory_buffer_page_size_bytes) override {
    producer_client_.Bind(std::move(producer_client));
    // Keep the ProducerHost pipe open so the producer stays connected.
    producer_host_receiver_ = std::move(producer_host_receiver);
    std::move(on_connected_).Run();
  }

 private:
  mojo::Receiver<mojom::PerfettoService> receiver_{this};
  mojo::Remote<mojom::ProducerClient> producer_client_;
  mojo::PendingReceiver<mojom::ProducerHost> producer_host_receiver_;
  base::OnceClosure on_connected_;
};

constexpr char kValidationDataSourceName[] =
    "com.example.validation_data_source";

class ValidationTestDataSource
    : public perfetto::DataSource<ValidationTestDataSource> {
 public:
  static inline int setup_count = 0;
  static inline int start_count = 0;

  static void RegisterAndReset() {
    perfetto::DataSourceDescriptor dsd;
    dsd.set_name(kValidationDataSourceName);
    Register(dsd);
    setup_count = 0;
    start_count = 0;
  }

  void OnSetup(const SetupArgs&) override { setup_count++; }
  void OnStart(const StartArgs&) override { start_count++; }
  void OnStop(const StopArgs&) override {}
};

perfetto::DataSourceConfig MakeValidationConfig(uint32_t target_buffer = 1) {
  perfetto::DataSourceConfig config;
  config.set_name(kValidationDataSourceName);
  config.set_target_buffer(target_buffer);
  return config;
}

// Sends messages to a newly connected producer with `send` and expects them
// to be rejected with `expected_error`, disconnecting the producer without
// setting up or starting the data source.
void ExpectBadMessage(base::FunctionRef<void(mojom::ProducerClient&)> send,
                      std::string_view expected_error) {
  FakePerfettoService fake_service;
  fake_service.ConnectProducerAndWait();
  mojo::test::BadMessageObserver bad_message_observer;
  send(fake_service.producer_client());
  EXPECT_EQ(expected_error, bad_message_observer.WaitForBadMessage());
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(fake_service.is_producer_connected());
  EXPECT_EQ(0, ValidationTestDataSource::setup_count);
  EXPECT_EQ(0, ValidationTestDataSource::start_count);
}

TEST_F(TracingServiceTest, ProducerClientRejectsInvalidMessages) {
  ValidationTestDataSource::RegisterAndReset();

  ExpectBadMessage(
      [](mojom::ProducerClient& client) {
        client.SetupDataSource(1u, MakeValidationConfig());
      },
      "Unexpected SetupDataSource");
  ExpectBadMessage(
      [](mojom::ProducerClient& client) {
        client.StartDataSource(1u, base::DoNothing());
      },
      "Unexpected StartDataSource");
  ExpectBadMessage(
      [](mojom::ProducerClient& client) {
        client.OnTracingStart();
        client.OnTracingStart();
      },
      "Unexpected OnTracingStart");
  ExpectBadMessage(
      [](mojom::ProducerClient& client) {
        client.OnTracingStart();
        client.SetupDataSource(1u, MakeValidationConfig(/*target_buffer=*/0));
      },
      "Invalid SetupDataSource target_buffer");
  ExpectBadMessage(
      [](mojom::ProducerClient& client) {
        client.OnTracingStart();
        // Would be truncated to 0 as a perfetto::BufferID.
        client.SetupDataSource(1u,
                               MakeValidationConfig(/*target_buffer=*/0x10000));
      },
      "Invalid SetupDataSource target_buffer");
  ExpectBadMessage(
      [](mojom::ProducerClient& client) {
        client.OnTracingStart();
        client.StartDataSource(1u, base::DoNothing());
      },
      "Invalid StartDataSource id");
}

TEST_F(TracingServiceTest, ProducerClientAcceptsValidMessages) {
  ValidationTestDataSource::RegisterAndReset();
  FakePerfettoService fake_service;
  fake_service.ConnectProducerAndWait();
  mojo::test::BadMessageObserver bad_message_observer;
  mojom::ProducerClient& client = fake_service.producer_client();

  client.OnTracingStart();
  client.SetupDataSource(1u, MakeValidationConfig());
  base::RunLoop wait_for_start;
  client.StartDataSource(1u, wait_for_start.QuitClosure());
  wait_for_start.Run();
  client.Flush(1u, {1u});
  client.ClearIncrementalState();
  base::RunLoop wait_for_stop;
  client.StopDataSource(1u, wait_for_stop.QuitClosure());
  wait_for_stop.Run();

  // Stopping a data source that was set up but never started is valid.
  client.SetupDataSource(2u, MakeValidationConfig());
  client.StopDataSource(2u, base::DoNothing());
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(2, ValidationTestDataSource::setup_count);
  EXPECT_EQ(1, ValidationTestDataSource::start_count);
  EXPECT_FALSE(bad_message_observer.got_bad_message());
  EXPECT_TRUE(fake_service.is_producer_connected());
}

class FakeTracedProcess : public mojom::TracedProcess {
 public:
  mojo::PendingRemote<mojom::TracedProcess> BindAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void Reset() {
    receiver_.reset();
    connect_request_.Clear();
  }

  bool WaitForRequest() { return connect_request_.Wait(); }

  mojom::ConnectToTracingRequestPtr TakeRequest() {
    return connect_request_.Take();
  }

  // mojom::TracedProcess implementation:
  void ConnectToTracingService(
      mojom::ConnectToTracingRequestPtr request,
      ConnectToTracingServiceCallback callback) override {
    connect_request_.SetValue(std::move(request));
    std::move(callback).Run();
  }

 private:
  mojo::Receiver<mojom::TracedProcess> receiver_{this};
  base::test::TestFuture<mojom::ConnectToTracingRequestPtr> connect_request_;
};

TEST_F(TracingServiceTest, QueryServiceStateWaitsForPendingProducer) {
  perfetto::DataSourceDescriptor dsd;
  dsd.set_name("com.example.query_state_ds");
  CustomDataSource::Register(dsd);

  FakeTracedProcess fake_process;
  std::vector<mojom::ClientInfoPtr> clients;
  clients.push_back(mojom::ClientInfo::New(base::GetCurrentProcId(),
                                           fake_process.BindAndPassRemote()));
  service()->Initialize(std::move(clients));

  mojo::Remote<mojom::ConsumerHost> consumer_host;
  service()->BindConsumerHost(consumer_host.BindNewPipeAndPassReceiver());

  base::test::TestFuture<bool, const std::string&> query_future;
  consumer_host->QueryServiceState(query_future.GetCallback());

  // QueryServiceState should wait while the initial client has not yet
  // connected and registered its initial data sources.
  ASSERT_TRUE(fake_process.WaitForRequest());
  consumer_host.FlushForTesting();
  EXPECT_FALSE(query_future.IsReady());

  // Now complete the producer connection; this registers CustomDataSource and
  // signals OnInitialDataSourcesRegistered().
  PerfettoTracedProcess::Get().ConnectProducer(
      std::move(fake_process.TakeRequest()->perfetto_service));
  ASSERT_TRUE(query_future.Wait());

  EXPECT_TRUE(query_future.Get<0>());
  perfetto::protos::gen::TracingServiceState service_state;
  ASSERT_TRUE(service_state.ParseFromString(query_future.Get<1>()));
  bool found_ds = false;
  for (const auto& ds : service_state.data_sources()) {
    if (ds.ds_descriptor().name() == "com.example.query_state_ds") {
      found_ds = true;
      break;
    }
  }
  EXPECT_TRUE(found_ds);
}

TEST_F(TracingServiceTest, QueryServiceStateUnblocksOnProducerDisconnect) {
  FakeTracedProcess fake_process;
  std::vector<mojom::ClientInfoPtr> clients;
  clients.push_back(
      mojom::ClientInfo::New(/*pid=*/4242, fake_process.BindAndPassRemote()));
  service()->Initialize(std::move(clients));

  mojo::Remote<mojom::ConsumerHost> consumer_host;
  service()->BindConsumerHost(consumer_host.BindNewPipeAndPassReceiver());

  base::test::TestFuture<bool, const std::string&> query_future;
  consumer_host->QueryServiceState(query_future.GetCallback());

  ASSERT_TRUE(fake_process.WaitForRequest());
  consumer_host.FlushForTesting();
  EXPECT_FALSE(query_future.IsReady());

  // Dropping the pending client should unblock QueryServiceState immediately.
  fake_process.Reset();
  ASSERT_TRUE(query_future.Wait());
  EXPECT_TRUE(query_future.Get<0>());
}

TEST_F(TracingServiceTest, QueryServiceStateTimesOutOnUnresponsiveProducer) {
  FakeTracedProcess fake_process;
  std::vector<mojom::ClientInfoPtr> clients;
  clients.push_back(
      mojom::ClientInfo::New(/*pid=*/4243, fake_process.BindAndPassRemote()));
  service()->Initialize(std::move(clients));

  mojo::Remote<mojom::ConsumerHost> consumer_host;
  service()->BindConsumerHost(consumer_host.BindNewPipeAndPassReceiver());

  base::test::TestFuture<bool, const std::string&> first_query;
  consumer_host->QueryServiceState(first_query.GetCallback());

  ASSERT_TRUE(fake_process.WaitForRequest());
  consumer_host.FlushForTesting();
  EXPECT_FALSE(first_query.IsReady());

  FastForwardBy(PerfettoService::kProducerRegistrationTimeout);
  ASSERT_TRUE(first_query.Wait());
  EXPECT_TRUE(first_query.Get<0>());

  // Subsequent queries should not block again on the timed-out producer.
  base::test::TestFuture<bool, const std::string&> second_query;
  consumer_host->QueryServiceState(second_query.GetCallback());
  consumer_host.FlushForTesting();
  ASSERT_TRUE(second_query.IsReady());
  EXPECT_TRUE(second_query.Get<0>());
}

}  // namespace tracing
