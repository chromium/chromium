// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromecast/cast_core/runtime/browser/runtime_service_impl.h"

#include <memory>
#include <string>
#include <utility>

#include "base/containers/flat_map.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/user_metrics.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "base/time/time_override.h"
#include "base/uuid.h"
#include "chromecast/browser/cast_content_window.h"
#include "chromecast/browser/cast_web_service.h"
#include "chromecast/browser/cast_web_view.h"
#include "chromecast/browser/cast_web_view_factory.h"
#include "chromecast/browser/test/mock_cast_web_view.h"
#include "components/cast_receiver/browser/public/content_browser_client_mixins.h"
#include "components/cast_receiver/browser/public/runtime_application.h"
#include "components/cast_receiver/browser/public/runtime_application_dispatcher.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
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

}  // namespace
}  // namespace chromecast
