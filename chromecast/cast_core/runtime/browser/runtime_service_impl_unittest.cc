// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromecast/cast_core/runtime/browser/runtime_service_impl.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/metrics_hashes.h"
#include "base/metrics/record_histogram_checker.h"
#include "base/metrics/statistics_recorder.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/synchronization/lock.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/thread_annotations.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "base/time/time_override.h"
#include "base/uuid.h"
#include "chromecast/browser/cast_content_window.h"
#include "chromecast/browser/cast_web_service.h"
#include "chromecast/browser/cast_web_view.h"
#include "chromecast/browser/cast_web_view_factory.h"
#include "chromecast/browser/test/mock_cast_web_view.h"
#include "chromecast/cast_core/grpc/grpc_server.h"
#include "chromecast/cast_core/grpc/thread_safe_reactor_handle.h"
#include "chromecast/metrics/metrics_recorder.h"
#include "components/cast_receiver/browser/public/content_browser_client_mixins.h"
#include "components/cast_receiver/browser/public/runtime_application.h"
#include "components/cast_receiver/browser/public/runtime_application_dispatcher.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/cast_core/public/src/proto/metrics/metrics_recorder.castcore.pb.h"
#include "third_party/cast_core/public/src/proto/runtime/runtime_service.castcore.pb.h"

namespace chromecast {
namespace {

class FakeCastContentWindow : public CastContentWindow {
 public:
  explicit FakeCastContentWindow(mojom::CastWebViewParamsPtr params)
      : CastContentWindow(std::move(params)) {}
  ~FakeCastContentWindow() override = default;

  void CreateWindow(mojom::ZOrder z_order,
                    VisibilityPriority visibility_priority) override {}
  void GrantScreenAccess() override {}
  void RevokeScreenAccess() override {}
  void RequestVisibility(VisibilityPriority visibility_priority) override {}
  void EnableTouchInput(bool enabled) override {}
};

class FakeCastWebView : public CastWebView {
 public:
  explicit FakeCastWebView(std::unique_ptr<CastContentWindow> window)
      : window_(std::move(window)) {}
  ~FakeCastWebView() override = default;

  CastContentWindow* window() const override { return window_.get(); }
  content::WebContents* web_contents() const override { return nullptr; }
  CastWebContents* cast_web_contents() override { return &cast_web_contents_; }
  base::TimeDelta shutdown_delay() const override { return base::TimeDelta(); }
  void OwnerDestroyed() override {}

 private:
  std::unique_ptr<CastContentWindow> window_;
  testing::NiceMock<MockCastWebContents> cast_web_contents_;
};

class FakeCastWebViewFactory : public CastWebViewFactory {
 public:
  FakeCastWebViewFactory()
      : CastWebViewFactory(reinterpret_cast<content::BrowserContext*>(this)) {}
  ~FakeCastWebViewFactory() override = default;

  std::unique_ptr<CastWebView> CreateWebView(
      mojom::CastWebViewParamsPtr params,
      CastWebService* web_service) override {
    auto window = std::make_unique<FakeCastContentWindow>(std::move(params));
    return std::make_unique<FakeCastWebView>(std::move(window));
  }
};

class FakeRuntimeApplication : public cast_receiver::RuntimeApplication {
 public:
  FakeRuntimeApplication(std::string session_id,
                         cast_receiver::ApplicationConfig config)
      : session_id_(std::move(session_id)), config_(std::move(config)) {}
  ~FakeRuntimeApplication() override = default;

  const std::string& GetDisplayName() const override {
    return config_.display_name;
  }
  const std::string& GetAppId() const override { return config_.app_id; }
  const std::string& GetCastSessionId() const override { return session_id_; }
  bool IsStreamingApplication() const override { return false; }
  bool IsApplicationRunning() const override { return is_running_; }
  void Load(StatusCallback callback) override {
    is_running_ = true;
    std::move(callback).Run(cast_receiver::OkStatus());
  }
  void Launch(StatusCallback callback) override {
    std::move(callback).Run(cast_receiver::OkStatus());
  }
  void Stop(StatusCallback callback) override {
    is_running_ = false;
    std::move(callback).Run(cast_receiver::OkStatus());
  }
  void SetUrlRewriteRules(
      url_rewrite::mojom::UrlRequestRewriteRulesPtr) override {}
  void SetMediaBlocking(bool, bool) override {}
  void SetVisibility(bool) override {}
  void SetTouchInputEnabled(bool) override {}

 private:
  std::string session_id_;
  cast_receiver::ApplicationConfig config_;
  bool is_running_ = false;
};

class FakeRuntimeApplicationDispatcher
    : public cast_receiver::RuntimeApplicationDispatcher<
          RuntimeApplicationServiceImpl> {
 public:
  ~FakeRuntimeApplicationDispatcher() override = default;

  RuntimeApplicationServiceImpl* CreateApplication(
      std::string session_id,
      cast_receiver::ApplicationConfig app_config,
      EmbedderApplicationFactory factory) override {
    auto app = std::make_unique<FakeRuntimeApplication>(session_id,
                                                        std::move(app_config));
    auto embedder_app = std::move(factory).Run(std::move(app));
    auto [iter, inserted] =
        loaded_apps_.emplace(std::move(session_id), std::move(embedder_app));
    DCHECK(inserted);
    return iter->second.get();
  }

  RuntimeApplicationServiceImpl* GetApplication(
      const std::string& session_id) override {
    auto iter = loaded_apps_.find(session_id);
    return iter == loaded_apps_.end() ? nullptr : iter->second.get();
  }

  std::unique_ptr<RuntimeApplicationServiceImpl> DestroyApplication(
      const std::string& session_id) override {
    auto iter = loaded_apps_.find(session_id);
    if (iter == loaded_apps_.end()) {
      return nullptr;
    }
    auto app = std::move(iter->second);
    loaded_apps_.erase(iter);
    return app;
  }

 private:
  base::flat_map<std::string, std::unique_ptr<RuntimeApplicationServiceImpl>>
      loaded_apps_;
};

class FakeRuntimeServiceDelegate : public RuntimeServiceImpl::Delegate {
 public:
  void FlushPersistentState(base::OnceClosure on_flushed) override {
    ++flush_calls_;
    pending_on_flushed_ = std::move(on_flushed);
  }

  int flush_calls() const { return flush_calls_; }
  bool has_pending_flush() const { return !pending_on_flushed_.is_null(); }
  void CompleteFlush() { std::move(pending_on_flushed_).Run(); }

 private:
  int flush_calls_ = 0;
  base::OnceClosure pending_on_flushed_;
};

class QueueingRuntimeServiceDelegate : public RuntimeServiceImpl::Delegate {
 public:
  void FlushPersistentState(base::OnceClosure on_flushed) override {
    pending_.push_back(std::move(on_flushed));
  }

  size_t count() const { return pending_.size(); }
  void Complete(size_t index) { std::move(pending_[index]).Run(); }

 private:
  std::vector<base::OnceClosure> pending_;
};

class RuntimeServiceImplTest : public testing::Test {
 public:
  RuntimeServiceImplTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    base::SetRecordActionTaskRunner(
        base::SingleThreadTaskRunner::GetCurrentDefault());
    endpoint_ = MakeEndpoint("runtime");

    mixins_ =
        cast_receiver::ContentBrowserClientMixins::Create(base::NullCallback());
    web_service_ = std::make_unique<CastWebService>(
        reinterpret_cast<content::BrowserContext*>(this), nullptr);
    web_service_->OverrideWebViewFactory(&web_view_factory_);
  }

  void TearDown() override {
    if (runtime_service_) {
      runtime_service_->Stop();
      runtime_service_.reset();
    }
    if (web_service_) {
      web_service_->DeleteOwnedWebViews();
      web_service_.reset();
    }
    mixins_.reset();
  }

 protected:
  std::string MakeEndpoint(const std::string& prefix) const {
    return "unix-abstract:cast-runtime-test." + prefix + "." +
           base::Uuid::GenerateRandomV4().AsLowercaseString();
  }

  // Pumps immediate tasks without advancing MOCK_TIME (unlike RunLoop::Run(),
  // which auto-advances MOCK_TIME into CastRuntimeMetricsRecorderService's
  // repeating timer or the 1500 ms flush timeout while waiting for gRPC I/O).
  template <typename Predicate>
  bool WaitForGrpcWithoutAdvancingMockTime(Predicate pred) {
    const base::TimeTicks deadline =
        base::subtle::TimeTicksNowIgnoringOverride() + base::Seconds(10);
    while (base::subtle::TimeTicksNowIgnoringOverride() < deadline) {
      task_environment_.FastForwardBy(base::TimeDelta());
      if (pred()) {
        return true;
      }
      base::PlatformThread::Sleep(base::Milliseconds(1));
    }
    return pred();
  }

  base::test::TaskEnvironment task_environment_;
  std::string endpoint_;
  std::unique_ptr<cast_receiver::ContentBrowserClientMixins> mixins_;
  FakeCastWebViewFactory web_view_factory_;
  std::unique_ptr<CastWebService> web_service_;
  FakeRuntimeServiceDelegate delegate_;
  std::unique_ptr<RuntimeServiceImpl> runtime_service_;
};

TEST_F(RuntimeServiceImplTest,
       StopMetricsRecorderWaitsForPersistentStateFlushBeforeReplying) {
  runtime_service_ =
      std::make_unique<RuntimeServiceImpl>(*mixins_, *web_service_, &delegate_);
  ASSERT_TRUE(runtime_service_->Start("test-runtime-id", endpoint_).ok());

  cast::runtime::RuntimeServiceStub stub(endpoint_);
  base::test::TestFuture<
      cast::utils::GrpcStatusOr<cast::runtime::StopMetricsRecorderResponse>>
      stop_response;

  auto call =
      stub.CreateCall<cast::runtime::RuntimeServiceStub::StopMetricsRecorder>();
  std::move(call).InvokeAsync(stop_response.GetSequenceBoundCallback());

  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
      [&]() { return delegate_.flush_calls() == 1; }));
  ASSERT_TRUE(delegate_.has_pending_flush());
  task_environment_.FastForwardBy(base::Milliseconds(1499));
  base::PlatformThread::Sleep(base::Milliseconds(10));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(stop_response.IsReady());

  delegate_.CompleteFlush();
  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
      [&]() { return stop_response.IsReady(); }));
  EXPECT_TRUE(stop_response.Get().ok());
}

TEST_F(RuntimeServiceImplTest,
       StopMetricsRecorderRepliesAfterFlushTimeoutAndIgnoresLateCompletion) {
  runtime_service_ =
      std::make_unique<RuntimeServiceImpl>(*mixins_, *web_service_, &delegate_);
  ASSERT_TRUE(runtime_service_->Start("test-runtime-id", endpoint_).ok());

  cast::runtime::RuntimeServiceStub stub(endpoint_);
  base::test::TestFuture<
      cast::utils::GrpcStatusOr<cast::runtime::StopMetricsRecorderResponse>>
      stop_response;

  auto call =
      stub.CreateCall<cast::runtime::RuntimeServiceStub::StopMetricsRecorder>();
  std::move(call).InvokeAsync(stop_response.GetSequenceBoundCallback());

  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
      [&]() { return delegate_.flush_calls() == 1; }));
  ASSERT_TRUE(delegate_.has_pending_flush());

  task_environment_.FastForwardBy(base::Milliseconds(1499));
  base::PlatformThread::Sleep(base::Milliseconds(10));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(stop_response.IsReady());

  // Advancing past the 1500 ms flush timeout must send the response even when
  // the delegate has not called back.
  task_environment_.FastForwardBy(base::Milliseconds(1));
  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
      [&]() { return stop_response.IsReady(); }));
  EXPECT_TRUE(stop_response.Get().ok());

  // A late flush completion after the timeout must be ignored without writing
  // a second response or crashing.
  delegate_.CompleteFlush();
  task_environment_.FastForwardBy(base::TimeDelta());
}

TEST_F(RuntimeServiceImplTest,
       StopApplicationWaitsForPersistentStateFlushBeforeReplying) {
  runtime_service_ =
      std::make_unique<RuntimeServiceImpl>(*mixins_, *web_service_, &delegate_);
  runtime_service_->SetApplicationDispatcherForTesting(
      std::make_unique<FakeRuntimeApplicationDispatcher>());
  ASSERT_TRUE(runtime_service_->Start("test-runtime-id", endpoint_).ok());

  cast::runtime::RuntimeServiceStub stub(endpoint_);

  base::test::TestFuture<
      cast::utils::GrpcStatusOr<cast::runtime::LoadApplicationResponse>>
      load_response;
  auto load_call =
      stub.CreateCall<cast::runtime::RuntimeServiceStub::LoadApplication>();
  load_call.request().set_cast_session_id("test-session-id");
  load_call.request().mutable_application_config()->set_app_id("test-app-id");
  load_call.request().mutable_application_config()->set_display_name(
      "Test App");
  load_call.request()
      .mutable_application_config()
      ->mutable_cast_web_app_config()
      ->set_url("https://example.com/");
  load_call.request()
      .mutable_runtime_application_service_info()
      ->set_grpc_endpoint(MakeEndpoint("runtime-app"));
  std::move(load_call).InvokeAsync(load_response.GetSequenceBoundCallback());
  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
      [&]() { return load_response.IsReady(); }));
  ASSERT_TRUE(load_response.Get().ok());

  base::test::TestFuture<
      cast::utils::GrpcStatusOr<cast::runtime::StopApplicationResponse>>
      stop_response;
  auto stop_call =
      stub.CreateCall<cast::runtime::RuntimeServiceStub::StopApplication>();
  stop_call.request().set_cast_session_id("test-session-id");
  stop_call.request().set_app_id("test-app-id");
  std::move(stop_call).InvokeAsync(stop_response.GetSequenceBoundCallback());

  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
      [&]() { return delegate_.flush_calls() == 1; }));
  ASSERT_TRUE(delegate_.has_pending_flush());
  task_environment_.FastForwardBy(base::Milliseconds(1499));
  base::PlatformThread::Sleep(base::Milliseconds(10));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(stop_response.IsReady());

  delegate_.CompleteFlush();
  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
      [&]() { return stop_response.IsReady(); }));
  ASSERT_TRUE(stop_response.Get().ok());
  EXPECT_EQ("test-app-id", stop_response.Get()->app_id());
  EXPECT_EQ("test-session-id", stop_response.Get()->cast_session_id());
}

// Allows only explicitly allowlisted histograms recorded on the test thread so
// incidental Chromium histograms (e.g., from ThreadController or MessagePump on
// the test thread or background threads) cannot cause spurious metrics batches.
class AllowedHistogramChecker : public base::RecordHistogramChecker {
 public:
  void Allow(std::string_view histogram_name) {
    base::AutoLock lock(lock_);
    allowed_hashes_.insert(base::HashMetricNameAs32Bits(histogram_name));
  }

  bool ShouldRecord(uint32_t histogram_hash) const override {
    if (base::PlatformThread::CurrentId() != test_thread_id_) {
      return false;
    }
    base::AutoLock lock(lock_);
    return allowed_hashes_.contains(histogram_hash);
  }

 private:
  const base::PlatformThreadId test_thread_id_ =
      base::PlatformThread::CurrentId();
  mutable base::Lock lock_;
  base::flat_set<uint32_t> allowed_hashes_ GUARDED_BY(lock_);
};

// Fake gRPC MetricsRecorderService server used by unit tests.
//
// Threading and synchronization:
// - Construction, destruction, Start(), Stop(), and endpoint() must be called
//   on the test thread; `hold_requests_` is set in Start() before the gRPC
//   server begins dispatching RPCs and only read by gRPC worker threads
//   thereafter.
// - HandleRecord() runs on gRPC server worker threads.
// - SetOnRecordCallback(), ReleaseHeldReactors(), GetRequestCount(),
//   HasHistogram(), HasUserAction(), HasImplDefinedEvent(), and
//   GetEventCount() are thread-safe and synchronize via `lock_`, which guards
//   `on_record_callback_`, `request_count_`, `events_`, and `held_reactors_`.
// - `lock_` is released before invoking `on_record_callback_` or writing to
//   gRPC reactors to avoid deadlock or lock-order inversion.
class FakeMetricsRecorderServer {
 public:
  using RecordReactorHandle =
      scoped_refptr<cast::utils::ThreadSafeReactorHandle<
          cast::metrics::MetricsRecorderServiceHandler::Record::Reactor>>;

  explicit FakeMetricsRecorderServer(std::string endpoint)
      : endpoint_(std::move(endpoint)) {}

  ~FakeMetricsRecorderServer() { Stop(); }

  void Start(bool hold_requests = false) {
    hold_requests_ = hold_requests;
    server_.SetThreadSafeHandler<
        cast::metrics::MetricsRecorderServiceHandler::Record>(
        base::BindRepeating(&FakeMetricsRecorderServer::HandleRecord,
                            base::Unretained(this)));
    ASSERT_TRUE(server_.Start(endpoint_).ok());
  }

  void SetOnRecordCallback(base::RepeatingClosure callback) {
    base::AutoLock lock(lock_);
    on_record_callback_ = std::move(callback);
  }

  void Stop() {
    SetOnRecordCallback(base::NullCallback());
    ReleaseHeldReactors();
    if (server_.is_running()) {
      server_.Stop();
    }
  }

  void ReleaseHeldReactors() {
    std::vector<RecordReactorHandle> reactors;
    {
      base::AutoLock lock(lock_);
      reactors.swap(held_reactors_);
    }
    for (auto& reactor : reactors) {
      reactor->Write(cast::metrics::RecordResponse());
    }
  }

  const std::string& endpoint() const { return endpoint_; }

  size_t GetRequestCount() const {
    base::AutoLock lock(lock_);
    return request_count_;
  }

  bool HasHistogram(std::string_view name) const {
    base::AutoLock lock(lock_);
    for (const auto& event : events_) {
      if (event.has_histogram() && event.histogram().name() == name) {
        return true;
      }
    }
    return false;
  }

  bool HasUserAction(std::string_view name) const {
    base::AutoLock lock(lock_);
    for (const auto& event : events_) {
      if (event.has_user_action_event() &&
          event.user_action_event().name() == name) {
        return true;
      }
    }
    return false;
  }

  bool HasImplDefinedEvent(std::string_view name) const {
    base::AutoLock lock(lock_);
    for (const auto& event : events_) {
      if (event.has_impl_defined_event() &&
          event.impl_defined_event().name() == name) {
        return true;
      }
    }
    return false;
  }

  size_t GetEventCount() const {
    base::AutoLock lock(lock_);
    return events_.size();
  }

 private:
  void HandleRecord(cast::metrics::RecordRequest request,
                    RecordReactorHandle reactor) {
    base::RepeatingClosure callback;
    bool hold = false;
    {
      base::AutoLock lock(lock_);
      ++request_count_;
      for (auto& event : *request.mutable_event()) {
        events_.push_back(std::move(event));
      }
      callback = on_record_callback_;
      if (hold_requests_) {
        held_reactors_.push_back(std::move(reactor));
        hold = true;
      }
    }
    if (!hold) {
      reactor->Write(cast::metrics::RecordResponse());
    }
    if (callback) {
      callback.Run();
    }
  }

  std::string endpoint_;
  bool hold_requests_ = false;
  cast::utils::GrpcServer server_;

  mutable base::Lock lock_;
  base::RepeatingClosure on_record_callback_ GUARDED_BY(lock_);
  size_t request_count_ GUARDED_BY(lock_) = 0;
  std::vector<cast::metrics::Event> events_ GUARDED_BY(lock_);
  std::vector<RecordReactorHandle> held_reactors_ GUARDED_BY(lock_);
};

}  // namespace

class RuntimeServiceImplMetricsTest : public testing::Test {
 public:
  RuntimeServiceImplMetricsTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    statistics_recorder_ =
        base::StatisticsRecorder::CreateTemporaryForTesting();
    auto histogram_checker = std::make_unique<AllowedHistogramChecker>();
    histogram_checker_ = histogram_checker.get();
    base::StatisticsRecorder::SetRecordChecker(std::move(histogram_checker));
    base::SetRecordActionTaskRunner(
        base::SingleThreadTaskRunner::GetCurrentDefault());
    endpoint_ = MakeEndpoint("runtime");
    metrics_endpoint_ = MakeEndpoint("metrics");

    web_service_ = std::make_unique<CastWebService>(
        reinterpret_cast<content::BrowserContext*>(this), nullptr);
    web_service_->OverrideWebViewFactory(&web_view_factory_);
    mixins_ =
        cast_receiver::ContentBrowserClientMixins::Create(base::NullCallback());
  }

  ~RuntimeServiceImplMetricsTest() override {
    if (runtime_service_) {
      runtime_service_->Stop();
      runtime_service_.reset();
    }
    task_environment_.FastForwardBy(base::TimeDelta());
    if (web_service_) {
      web_service_->DeleteOwnedWebViews();
      web_service_.reset();
    }
    mixins_.reset();
    histogram_checker_ = nullptr;
    statistics_recorder_.reset();
  }

 protected:
  std::string MakeEndpoint(std::string_view prefix) const {
    return "unix-abstract:cast-runtime-metrics-test." + std::string(prefix) +
           "." + base::Uuid::GenerateRandomV4().AsLowercaseString();
  }

  template <typename Predicate>
  bool WaitForGrpcWithoutAdvancingMockTime(Predicate pred) {
    const base::TimeTicks deadline =
        base::subtle::TimeTicksNowIgnoringOverride() + base::Seconds(10);
    while (base::subtle::TimeTicksNowIgnoringOverride() < deadline) {
      task_environment_.FastForwardBy(base::TimeDelta());
      if (pred()) {
        return true;
      }
      base::PlatformThread::Sleep(base::Milliseconds(1));
    }
    return pred();
  }

  bool has_metrics_recorder_stub() const {
    return runtime_service_->metrics_recorder_stub_.has_value();
  }

  bool has_metrics_recorder_service() const {
    return runtime_service_->metrics_recorder_service_.has_value();
  }

  size_t pending_stop_metrics_reactor_count() const {
    return runtime_service_->pending_metrics_stop_
               ? runtime_service_->pending_metrics_stop_->reactors.size()
               : 0u;
  }

  void StartMetricsRecorder(cast::runtime::RuntimeServiceStub& stub,
                            const std::string& metrics_endpoint) {
    auto call = stub.CreateCall<
        cast::runtime::RuntimeServiceStub::StartMetricsRecorder>();
    call.request().mutable_metrics_recorder_service_info()->set_grpc_endpoint(
        metrics_endpoint);

    base::test::TestFuture<
        cast::utils::GrpcStatusOr<cast::runtime::StartMetricsRecorderResponse>>
        response;
    std::move(call).InvokeAsync(response.GetSequenceBoundCallback());
    ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
        [&]() { return response.IsReady(); }));
    ASSERT_TRUE(response.Get().ok()) << response.Get().status().error_message();
  }

  grpc::Status StopMetricsRecorderSync(
      cast::runtime::RuntimeServiceStub& stub) {
    auto call = stub.CreateCall<
        cast::runtime::RuntimeServiceStub::StopMetricsRecorder>();
    base::test::TestFuture<
        cast::utils::GrpcStatusOr<cast::runtime::StopMetricsRecorderResponse>>
        response;
    std::move(call).InvokeAsync(response.GetSequenceBoundCallback());
    EXPECT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
        [&]() { return response.IsReady(); }));
    return response.Get().status();
  }

  void RecordTestMetrics(std::string_view histogram_name,
                         const char* action_name,
                         const std::string& cast_event_name) {
    histogram_checker_->Allow(histogram_name);
    base::UmaHistogramBoolean(histogram_name, true);
    base::RecordAction(base::UserMetricsAction(action_name));
    auto* recorder = MetricsRecorder::GetInstance();
    ASSERT_NE(recorder, nullptr);
    recorder->RecordCastEvent(recorder->CreateEventBuilder(cast_event_name));
  }

  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<base::StatisticsRecorder> statistics_recorder_;
  raw_ptr<AllowedHistogramChecker> histogram_checker_ = nullptr;
  std::string endpoint_;
  std::string metrics_endpoint_;
  FakeCastWebViewFactory web_view_factory_;
  std::unique_ptr<CastWebService> web_service_;
  std::unique_ptr<cast_receiver::ContentBrowserClientMixins> mixins_;
  FakeRuntimeServiceDelegate delegate_;
  std::unique_ptr<RuntimeServiceImpl> runtime_service_;
};

TEST_F(RuntimeServiceImplMetricsTest,
       StopMetricsRecorderFlushesBufferedMetricsBeforeResponding) {
  runtime_service_ =
      std::make_unique<RuntimeServiceImpl>(*mixins_, *web_service_);
  FakeMetricsRecorderServer metrics_server(metrics_endpoint_);
  metrics_server.Start();

  ASSERT_TRUE(runtime_service_->Start("test-runtime-id", endpoint_).ok());

  cast::runtime::RuntimeServiceStub stub(endpoint_);
  StartMetricsRecorder(stub, metrics_server.endpoint());
  ASSERT_TRUE(has_metrics_recorder_stub());
  ASSERT_TRUE(has_metrics_recorder_service());

  // Record metrics within the 60s periodic reporting interval.
  RecordTestMetrics("Cast.Test.ShortSessionHistogram", "Cast.Test.ShortAction",
                    "Cast.Test.ShortEvent");
  EXPECT_EQ(metrics_server.GetRequestCount(), 0u);

  // StopMetricsRecorder must flush buffered metrics before responding and
  // reset the stub and service afterwards.
  grpc::Status stop_status = StopMetricsRecorderSync(stub);
  EXPECT_TRUE(stop_status.ok()) << stop_status.error_message();
  EXPECT_GT(metrics_server.GetRequestCount(), 0u);
  EXPECT_TRUE(metrics_server.HasHistogram("Cast.Test.ShortSessionHistogram"));
  EXPECT_TRUE(metrics_server.HasUserAction("Cast.Test.ShortAction"));
  EXPECT_TRUE(metrics_server.HasImplDefinedEvent("Cast.Test.ShortEvent"));
  EXPECT_FALSE(has_metrics_recorder_stub());
  EXPECT_FALSE(has_metrics_recorder_service());

  // Re-starting metrics recording after a stop must re-create the recorder
  // service so subsequent metrics are also flushed on stop.
  StartMetricsRecorder(stub, metrics_server.endpoint());
  ASSERT_TRUE(has_metrics_recorder_stub());
  ASSERT_TRUE(has_metrics_recorder_service());

  RecordTestMetrics("Cast.Test.SecondSessionHistogram",
                    "Cast.Test.SecondAction", "Cast.Test.SecondEvent");
  stop_status = StopMetricsRecorderSync(stub);
  EXPECT_TRUE(stop_status.ok()) << stop_status.error_message();
  EXPECT_TRUE(metrics_server.HasHistogram("Cast.Test.SecondSessionHistogram"));
  EXPECT_TRUE(metrics_server.HasUserAction("Cast.Test.SecondAction"));
  EXPECT_TRUE(metrics_server.HasImplDefinedEvent("Cast.Test.SecondEvent"));

  runtime_service_->Stop();
  metrics_server.Stop();
}

TEST_F(RuntimeServiceImplMetricsTest,
       StopMetricsRecorderWaitsForBothMetricsAndPersistentStateFlush) {
  runtime_service_ =
      std::make_unique<RuntimeServiceImpl>(*mixins_, *web_service_, &delegate_);
  FakeMetricsRecorderServer metrics_server(metrics_endpoint_);
  metrics_server.Start(/*hold_requests=*/true);

  ASSERT_TRUE(runtime_service_->Start("test-runtime-id", endpoint_).ok());

  cast::runtime::RuntimeServiceStub stub(endpoint_);
  StartMetricsRecorder(stub, metrics_server.endpoint());
  RecordTestMetrics("Cast.Test.BothFlushHistogram", "Cast.Test.BothFlushAction",
                    "Cast.Test.BothFlushEvent");

  base::test::TestFuture<
      cast::utils::GrpcStatusOr<cast::runtime::StopMetricsRecorderResponse>>
      stop_response;
  auto call =
      stub.CreateCall<cast::runtime::RuntimeServiceStub::StopMetricsRecorder>();
  std::move(call).InvokeAsync(stop_response.GetSequenceBoundCallback());

  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime([&]() {
    return metrics_server.HasHistogram("Cast.Test.BothFlushHistogram") &&
           delegate_.flush_calls() == 1;
  }));
  EXPECT_FALSE(stop_response.IsReady());

  // Completing persistent state flush alone must not finish the RPC while
  // metrics flush is still in flight.
  delegate_.CompleteFlush();
  task_environment_.FastForwardBy(base::TimeDelta());
  base::PlatformThread::Sleep(base::Milliseconds(10));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(stop_response.IsReady());

  // Once the held metrics Record RPC finishes, StopMetricsRecorder responds.
  metrics_server.ReleaseHeldReactors();
  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
      [&]() { return stop_response.IsReady(); }));
  EXPECT_TRUE(stop_response.Get().ok());
  EXPECT_TRUE(metrics_server.HasHistogram("Cast.Test.BothFlushHistogram"));
  EXPECT_FALSE(has_metrics_recorder_stub());
  EXPECT_FALSE(has_metrics_recorder_service());

  // Now verify the reverse completion order: metrics finishes first, then
  // persistent state finishes.
  StartMetricsRecorder(stub, metrics_server.endpoint());
  RecordTestMetrics("Cast.Test.ReverseFlushHistogram",
                    "Cast.Test.ReverseFlushAction",
                    "Cast.Test.ReverseFlushEvent");

  base::test::TestFuture<
      cast::utils::GrpcStatusOr<cast::runtime::StopMetricsRecorderResponse>>
      second_stop_response;
  auto second_call =
      stub.CreateCall<cast::runtime::RuntimeServiceStub::StopMetricsRecorder>();
  std::move(second_call)
      .InvokeAsync(second_stop_response.GetSequenceBoundCallback());

  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime([&]() {
    return metrics_server.HasHistogram("Cast.Test.ReverseFlushHistogram") &&
           delegate_.flush_calls() == 2;
  }));

  metrics_server.ReleaseHeldReactors();
  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
      [&]() { return !has_metrics_recorder_stub(); }));
  EXPECT_FALSE(second_stop_response.IsReady());

  delegate_.CompleteFlush();
  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
      [&]() { return second_stop_response.IsReady(); }));
  EXPECT_TRUE(second_stop_response.Get().ok());

  runtime_service_->Stop();
  metrics_server.Stop();
}

TEST_F(RuntimeServiceImplMetricsTest,
       StopMetricsRecorderRepliesAfterMetricsFlushTimeoutAndIgnoresLateReply) {
  runtime_service_ =
      std::make_unique<RuntimeServiceImpl>(*mixins_, *web_service_);
  FakeMetricsRecorderServer metrics_server(metrics_endpoint_);
  metrics_server.Start(/*hold_requests=*/true);

  ASSERT_TRUE(runtime_service_->Start("test-runtime-id", endpoint_).ok());

  cast::runtime::RuntimeServiceStub stub(endpoint_);
  StartMetricsRecorder(stub, metrics_server.endpoint());
  RecordTestMetrics("Cast.Test.MetricsTimeoutHistogram",
                    "Cast.Test.MetricsTimeoutAction",
                    "Cast.Test.MetricsTimeoutEvent");

  base::test::TestFuture<
      cast::utils::GrpcStatusOr<cast::runtime::StopMetricsRecorderResponse>>
      stop_response;
  auto call =
      stub.CreateCall<cast::runtime::RuntimeServiceStub::StopMetricsRecorder>();
  std::move(call).InvokeAsync(stop_response.GetSequenceBoundCallback());

  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime([&]() {
    return metrics_server.HasHistogram("Cast.Test.MetricsTimeoutHistogram");
  }));
  task_environment_.FastForwardBy(base::Milliseconds(1499));
  base::PlatformThread::Sleep(base::Milliseconds(10));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(stop_response.IsReady());

  // Advancing past the 1500 ms stop flush timeout must finish the RPC even
  // when the metrics sink has not replied yet.
  task_environment_.FastForwardBy(base::Milliseconds(1));
  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
      [&]() { return stop_response.IsReady(); }));
  EXPECT_TRUE(stop_response.Get().ok());
  EXPECT_FALSE(has_metrics_recorder_stub());
  EXPECT_FALSE(has_metrics_recorder_service());

  // A late metrics RPC reply after timeout must be ignored without crashing.
  metrics_server.ReleaseHeldReactors();
  task_environment_.FastForwardBy(base::TimeDelta());

  runtime_service_->Stop();
  metrics_server.Stop();
}

TEST_F(RuntimeServiceImplMetricsTest,
       StopFlushesBufferedMetricsBeforeResettingStub) {
  runtime_service_ =
      std::make_unique<RuntimeServiceImpl>(*mixins_, *web_service_);
  FakeMetricsRecorderServer metrics_server(metrics_endpoint_);
  metrics_server.Start();

  ASSERT_TRUE(runtime_service_->Start("test-runtime-id", endpoint_).ok());

  cast::runtime::RuntimeServiceStub stub(endpoint_);
  StartMetricsRecorder(stub, metrics_server.endpoint());
  ASSERT_TRUE(has_metrics_recorder_stub());

  RecordTestMetrics("Cast.Test.StopFlushHistogram", "Cast.Test.StopFlushAction",
                    "Cast.Test.StopFlushEvent");
  EXPECT_EQ(metrics_server.GetRequestCount(), 0u);

  // Stopping the runtime directly must flush buffered metrics while
  // metrics_recorder_stub_ is still alive, then reset both stub and service.
  ASSERT_TRUE(runtime_service_->Stop().ok());
  EXPECT_FALSE(has_metrics_recorder_stub());
  EXPECT_FALSE(has_metrics_recorder_service());

  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime([&]() {
    return metrics_server.HasHistogram("Cast.Test.StopFlushHistogram") &&
           metrics_server.HasUserAction("Cast.Test.StopFlushAction") &&
           metrics_server.HasImplDefinedEvent("Cast.Test.StopFlushEvent");
  }));
  EXPECT_GT(metrics_server.GetRequestCount(), 0u);

  metrics_server.Stop();
}

TEST_F(RuntimeServiceImplMetricsTest,
       StopFlushesAllBatchesIncludingCastEventsBeforeResettingStub) {
  runtime_service_ =
      std::make_unique<RuntimeServiceImpl>(*mixins_, *web_service_);
  FakeMetricsRecorderServer metrics_server(metrics_endpoint_);
  metrics_server.Start();

  ASSERT_TRUE(runtime_service_->Start("test-runtime-id", endpoint_).ok());

  cast::runtime::RuntimeServiceStub stub(endpoint_);
  StartMetricsRecorder(stub, metrics_server.endpoint());

  // Queue a Cast event followed by >50 user actions so the Cast event sits
  // outside the final 50-event batch; direct Stop() must still flush every
  // batch before teardown.
  auto* recorder = MetricsRecorder::GetInstance();
  ASSERT_NE(recorder, nullptr);
  recorder->RecordCastEvent(
      recorder->CreateEventBuilder("Cast.Test.StopMultiBatchCastEvent"));
  constexpr size_t kNumActions = 60;
  for (size_t i = 0; i < kNumActions; ++i) {
    base::RecordAction(base::UserMetricsAction("Cast.Test.StopBatchAction"));
  }

  ASSERT_TRUE(runtime_service_->Stop().ok());
  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime([&]() {
    return metrics_server.GetRequestCount() >= 2u &&
           metrics_server.GetEventCount() >= kNumActions + 1;
  }));
  EXPECT_TRUE(
      metrics_server.HasImplDefinedEvent("Cast.Test.StopMultiBatchCastEvent"));

  metrics_server.Stop();
}

TEST_F(RuntimeServiceImplMetricsTest,
       StopFlushesNewEventsWhilePeriodicRecordIsInFlight) {
  runtime_service_ =
      std::make_unique<RuntimeServiceImpl>(*mixins_, *web_service_);
  FakeMetricsRecorderServer metrics_server(metrics_endpoint_);
  metrics_server.Start(/*hold_requests=*/true);

  ASSERT_TRUE(runtime_service_->Start("test-runtime-id", endpoint_).ok());

  cast::runtime::RuntimeServiceStub stub(endpoint_);
  StartMetricsRecorder(stub, metrics_server.endpoint());

  // Trigger a periodic 60 s report and hold its Record RPC so ack_pending_ is
  // true when Stop() runs.
  RecordTestMetrics("Cast.Test.PeriodicHistogram", "Cast.Test.PeriodicAction",
                    "Cast.Test.PeriodicEvent");
  task_environment_.FastForwardBy(base::Seconds(60));
  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime([&]() {
    return metrics_server.HasHistogram("Cast.Test.PeriodicHistogram");
  }));

  // Record a new event while the periodic Record RPC is still awaiting an ACK.
  auto* recorder = MetricsRecorder::GetInstance();
  ASSERT_NE(recorder, nullptr);
  recorder->RecordCastEvent(
      recorder->CreateEventBuilder("Cast.Test.DuringPeriodicStopEvent"));

  ASSERT_TRUE(runtime_service_->Stop().ok());
  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime([&]() {
    return metrics_server.HasImplDefinedEvent(
        "Cast.Test.DuringPeriodicStopEvent");
  }));
  EXPECT_GE(metrics_server.GetRequestCount(), 2u);

  metrics_server.ReleaseHeldReactors();
  metrics_server.Stop();
}

TEST_F(RuntimeServiceImplMetricsTest,
       StopMetricsRecorderWithoutStubCompletesCleanly) {
  runtime_service_ =
      std::make_unique<RuntimeServiceImpl>(*mixins_, *web_service_);
  ASSERT_TRUE(runtime_service_->Start("test-runtime-id", endpoint_).ok());
  EXPECT_FALSE(has_metrics_recorder_stub());

  cast::runtime::RuntimeServiceStub stub(endpoint_);
  grpc::Status first_status = StopMetricsRecorderSync(stub);
  EXPECT_TRUE(first_status.ok()) << first_status.error_message();
  EXPECT_FALSE(has_metrics_recorder_service());

  // A subsequent stop request after the service was already stopped returns
  // UNAVAILABLE without crashing.
  grpc::Status second_status = StopMetricsRecorderSync(stub);
  EXPECT_EQ(second_status.error_code(), grpc::StatusCode::UNAVAILABLE);
}

TEST_F(RuntimeServiceImplMetricsTest,
       RepeatedStopMetricsRecorderWhileFlushInFlightCoalesces) {
  runtime_service_ =
      std::make_unique<RuntimeServiceImpl>(*mixins_, *web_service_);
  FakeMetricsRecorderServer metrics_server(metrics_endpoint_);
  metrics_server.Start(/*hold_requests=*/true);

  ASSERT_TRUE(runtime_service_->Start("test-runtime-id", endpoint_).ok());

  cast::runtime::RuntimeServiceStub stub(endpoint_);
  StartMetricsRecorder(stub, metrics_server.endpoint());

  RecordTestMetrics("Cast.Test.CoalesceHistogram", "Cast.Test.CoalesceAction",
                    "Cast.Test.CoalesceEvent");

  base::test::TestFuture<
      cast::utils::GrpcStatusOr<cast::runtime::StopMetricsRecorderResponse>>
      response1;
  auto call1 =
      stub.CreateCall<cast::runtime::RuntimeServiceStub::StopMetricsRecorder>();
  std::move(call1).InvokeAsync(response1.GetSequenceBoundCallback());

  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime([&]() {
    return metrics_server.HasHistogram("Cast.Test.CoalesceHistogram");
  }));
  EXPECT_EQ(pending_stop_metrics_reactor_count(), 1u);
  EXPECT_FALSE(response1.IsReady());

  // Issue a second StopMetricsRecorder while the first flush is still pending.
  base::test::TestFuture<
      cast::utils::GrpcStatusOr<cast::runtime::StopMetricsRecorderResponse>>
      response2;
  auto call2 =
      stub.CreateCall<cast::runtime::RuntimeServiceStub::StopMetricsRecorder>();
  std::move(call2).InvokeAsync(response2.GetSequenceBoundCallback());

  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
      [&]() { return pending_stop_metrics_reactor_count() == 2u; }));
  EXPECT_FALSE(response1.IsReady());
  EXPECT_FALSE(response2.IsReady());

  // Complete the held Record RPC; both stop requests must finish with OK.
  metrics_server.ReleaseHeldReactors();
  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
      [&]() { return response1.IsReady() && response2.IsReady(); }));
  EXPECT_TRUE(response1.Get().ok()) << response1.Get().status().error_message();
  EXPECT_TRUE(response2.Get().ok()) << response2.Get().status().error_message();
  EXPECT_EQ(pending_stop_metrics_reactor_count(), 0u);
  EXPECT_FALSE(has_metrics_recorder_stub());
  EXPECT_FALSE(has_metrics_recorder_service());

  runtime_service_->Stop();
  metrics_server.Stop();
}

TEST_F(RuntimeServiceImplMetricsTest,
       StopWhileStopMetricsRecorderFlushInFlightDoesNotCrash) {
  runtime_service_ =
      std::make_unique<RuntimeServiceImpl>(*mixins_, *web_service_);
  FakeMetricsRecorderServer metrics_server(metrics_endpoint_);
  metrics_server.Start(/*hold_requests=*/true);

  ASSERT_TRUE(runtime_service_->Start("test-runtime-id", endpoint_).ok());

  cast::runtime::RuntimeServiceStub stub(endpoint_);
  StartMetricsRecorder(stub, metrics_server.endpoint());

  RecordTestMetrics("Cast.Test.RaceStopHistogram", "Cast.Test.RaceStopAction",
                    "Cast.Test.RaceStopEvent");

  base::test::TestFuture<
      cast::utils::GrpcStatusOr<cast::runtime::StopMetricsRecorderResponse>>
      stop_response;
  auto call =
      stub.CreateCall<cast::runtime::RuntimeServiceStub::StopMetricsRecorder>();
  std::move(call).InvokeAsync(stop_response.GetSequenceBoundCallback());

  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime([&]() {
    return metrics_server.HasHistogram("Cast.Test.RaceStopHistogram");
  }));
  EXPECT_FALSE(stop_response.IsReady());

  // Stop the runtime while both StopMetricsRecorder and Record are in flight.
  ASSERT_TRUE(runtime_service_->Stop().ok());
  EXPECT_FALSE(has_metrics_recorder_stub());
  EXPECT_FALSE(has_metrics_recorder_service());

  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
      [&]() { return stop_response.IsReady(); }));
  EXPECT_EQ(stop_response.Get().status().error_code(),
            grpc::StatusCode::ABORTED);

  // Complete the in-flight Record RPC after Stop() and drain posted tasks to
  // verify no UAF occurs.
  metrics_server.ReleaseHeldReactors();
  metrics_server.Stop();
  task_environment_.FastForwardBy(base::TimeDelta());
}

TEST_F(RuntimeServiceImplMetricsTest,
       StopMetricsRecorderFlushesMultipleBatchesBeforeResponding) {
  runtime_service_ =
      std::make_unique<RuntimeServiceImpl>(*mixins_, *web_service_);
  FakeMetricsRecorderServer metrics_server(metrics_endpoint_);
  metrics_server.Start();

  ASSERT_TRUE(runtime_service_->Start("test-runtime-id", endpoint_).ok());

  cast::runtime::RuntimeServiceStub stub(endpoint_);
  StartMetricsRecorder(stub, metrics_server.endpoint());

  // Record more than kMaxBatchSize (50) events to verify all batches drain
  // before StopMetricsRecorderResponse is sent.
  auto* recorder = MetricsRecorder::GetInstance();
  ASSERT_NE(recorder, nullptr);
  constexpr size_t kNumEvents = 65;
  for (size_t i = 0; i < kNumEvents; ++i) {
    recorder->RecordCastEvent(
        recorder->CreateEventBuilder("Cast.Test.BatchEvent"));
  }

  grpc::Status stop_status = StopMetricsRecorderSync(stub);
  EXPECT_TRUE(stop_status.ok()) << stop_status.error_message();
  EXPECT_GE(metrics_server.GetRequestCount(), 2u);
  EXPECT_GE(metrics_server.GetEventCount(), kNumEvents);

  runtime_service_->Stop();
  metrics_server.Stop();
}

TEST_F(RuntimeServiceImplMetricsTest,
       StartMetricsRecorderDuringPersistentStateFlushStillWaitsForFlush) {
  runtime_service_ =
      std::make_unique<RuntimeServiceImpl>(*mixins_, *web_service_, &delegate_);
  FakeMetricsRecorderServer metrics_server(metrics_endpoint_);
  metrics_server.Start();

  ASSERT_TRUE(runtime_service_->Start("test-runtime-id", endpoint_).ok());

  // Issue StopMetricsRecorder before StartMetricsRecorder (no metrics stub yet,
  // so metrics_flushed is immediately true while FlushPersistentState is still
  // in flight).
  cast::runtime::RuntimeServiceStub stub(endpoint_);
  base::test::TestFuture<
      cast::utils::GrpcStatusOr<cast::runtime::StopMetricsRecorderResponse>>
      stop_response;
  auto stop_call =
      stub.CreateCall<cast::runtime::RuntimeServiceStub::StopMetricsRecorder>();
  std::move(stop_call).InvokeAsync(stop_response.GetSequenceBoundCallback());

  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
      [&]() { return delegate_.flush_calls() == 1; }));
  EXPECT_FALSE(stop_response.IsReady());

  // A subsequent StartMetricsRecorder must not cause the superseded stop to
  // reply before its persistent state flush finishes.
  StartMetricsRecorder(stub, metrics_server.endpoint());
  base::PlatformThread::Sleep(base::Milliseconds(10));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(stop_response.IsReady());

  // Once the persistent state flush completes, the superseded stop replies OK.
  delegate_.CompleteFlush();
  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
      [&]() { return stop_response.IsReady(); }));
  EXPECT_TRUE(stop_response.Get().ok());

  runtime_service_->Stop();
  metrics_server.Stop();
}

TEST_F(
    RuntimeServiceImplMetricsTest,
    StartMetricsRecorderInterruptingMetricsFlushDispatchesRemainingAndAborts) {
  runtime_service_ =
      std::make_unique<RuntimeServiceImpl>(*mixins_, *web_service_);
  FakeMetricsRecorderServer metrics_server(metrics_endpoint_);
  metrics_server.Start(/*hold_requests=*/true);

  ASSERT_TRUE(runtime_service_->Start("test-runtime-id", endpoint_).ok());

  cast::runtime::RuntimeServiceStub stub(endpoint_);
  StartMetricsRecorder(stub, metrics_server.endpoint());

  // Record a Cast event followed by >50 user actions so the first Record RPC
  // leaves a second batch queued in send_buffer_.
  auto* recorder = MetricsRecorder::GetInstance();
  ASSERT_NE(recorder, nullptr);
  recorder->RecordCastEvent(
      recorder->CreateEventBuilder("Cast.Test.InterruptedFlushCastEvent"));
  constexpr size_t kNumActions = 60;
  for (size_t i = 0; i < kNumActions; ++i) {
    base::RecordAction(
        base::UserMetricsAction("Cast.Test.InterruptedFlushAction"));
  }

  base::test::TestFuture<
      cast::utils::GrpcStatusOr<cast::runtime::StopMetricsRecorderResponse>>
      stop_response;
  auto stop_call =
      stub.CreateCall<cast::runtime::RuntimeServiceStub::StopMetricsRecorder>();
  std::move(stop_call).InvokeAsync(stop_response.GetSequenceBoundCallback());

  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime([&]() {
    return metrics_server.HasUserAction("Cast.Test.InterruptedFlushAction");
  }));
  EXPECT_FALSE(stop_response.IsReady());

  // Restarting metrics recording while the first batch is still held must
  // dispatch the remaining buffered batch immediately before replacing the stub
  // and finish the superseded stop with ABORTED.
  StartMetricsRecorder(stub, metrics_server.endpoint());
  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime([&]() {
    return stop_response.IsReady() &&
           metrics_server.HasImplDefinedEvent(
               "Cast.Test.InterruptedFlushCastEvent");
  }));
  EXPECT_GE(metrics_server.GetRequestCount(), 2u);
  EXPECT_EQ(stop_response.Get().status().error_code(),
            grpc::StatusCode::ABORTED);

  metrics_server.ReleaseHeldReactors();
  runtime_service_->Stop();
  metrics_server.Stop();
}

TEST_F(RuntimeServiceImplMetricsTest,
       StaleFlushCompletionAfterRestartDoesNotPrematurelyFinishNextStop) {
  QueueingRuntimeServiceDelegate queueing_delegate;
  base::ScopedClosureRunner reset_runtime_service(
      base::BindLambdaForTesting([this]() {
        if (runtime_service_) {
          runtime_service_->Stop();
          runtime_service_.reset();
        }
      }));

  runtime_service_ = std::make_unique<RuntimeServiceImpl>(
      *mixins_, *web_service_, &queueing_delegate);
  FakeMetricsRecorderServer metrics_server(metrics_endpoint_);
  metrics_server.Start(/*hold_requests=*/true);

  ASSERT_TRUE(runtime_service_->Start("test-runtime-id", endpoint_).ok());

  cast::runtime::RuntimeServiceStub stub(endpoint_);
  StartMetricsRecorder(stub, metrics_server.endpoint());
  RecordTestMetrics("Cast.Test.Gen1Histogram", "Cast.Test.Gen1Action",
                    "Cast.Test.Gen1Event");

  // Start Stop #1 (generation 1) and hold both metrics and persistent flush.
  base::test::TestFuture<
      cast::utils::GrpcStatusOr<cast::runtime::StopMetricsRecorderResponse>>
      stop1_response;
  auto stop1_call =
      stub.CreateCall<cast::runtime::RuntimeServiceStub::StopMetricsRecorder>();
  std::move(stop1_call).InvokeAsync(stop1_response.GetSequenceBoundCallback());
  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime([&]() {
    return metrics_server.HasHistogram("Cast.Test.Gen1Histogram") &&
           queueing_delegate.count() == 1u;
  }));

  // Restart metrics recording while Stop #1 is still flushing. Stop #1 must
  // wait for its own persistent-state flush before replying, while metrics
  // recording restarts cleanly.
  StartMetricsRecorder(stub, metrics_server.endpoint());
  base::PlatformThread::Sleep(base::Milliseconds(10));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(stop1_response.IsReady());

  // Release Stop #1's held Record RPC (its old service was already destroyed),
  // then record new metrics and start Stop #2 (generation 2).
  metrics_server.ReleaseHeldReactors();
  RecordTestMetrics("Cast.Test.Gen2Histogram", "Cast.Test.Gen2Action",
                    "Cast.Test.Gen2Event");

  base::test::TestFuture<
      cast::utils::GrpcStatusOr<cast::runtime::StopMetricsRecorderResponse>>
      stop2_response;
  auto stop2_call =
      stub.CreateCall<cast::runtime::RuntimeServiceStub::StopMetricsRecorder>();
  std::move(stop2_call).InvokeAsync(stop2_response.GetSequenceBoundCallback());
  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime([&]() {
    return metrics_server.HasHistogram("Cast.Test.Gen2Histogram") &&
           queueing_delegate.count() == 2u;
  }));

  // Release Stop #2's metrics flush, then fire Stop #1's persistent flush
  // callback (index 0). Stop #1 resolves with ABORTED (since its metrics flush
  // was interrupted by StartMetricsRecorder), and Stop #2 must NOT respond yet
  // because its own persistent flush (index 1) has not completed.
  metrics_server.ReleaseHeldReactors();
  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
      [&]() { return !has_metrics_recorder_stub(); }));
  queueing_delegate.Complete(0);
  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
      [&]() { return stop1_response.IsReady(); }));
  EXPECT_EQ(stop1_response.Get().status().error_code(),
            grpc::StatusCode::ABORTED);
  base::PlatformThread::Sleep(base::Milliseconds(10));
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(stop2_response.IsReady());

  // Now complete Stop #2's own persistent flush (index 1); Stop #2 finishes.
  queueing_delegate.Complete(1);
  ASSERT_TRUE(WaitForGrpcWithoutAdvancingMockTime(
      [&]() { return stop2_response.IsReady(); }));
  EXPECT_TRUE(stop2_response.Get().ok());
  EXPECT_TRUE(metrics_server.HasHistogram("Cast.Test.Gen2Histogram"));

  runtime_service_->Stop();
  runtime_service_.reset();
  metrics_server.Stop();
}

}  // namespace chromecast
