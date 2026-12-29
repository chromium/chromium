// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromecast/cast_core/runtime/browser/runtime_service_impl.h"

#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/ref_counted.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "chromecast/browser/cast_web_service.h"
#include "chromecast/cast_core/cast_core_switches.h"
#include "chromecast/cast_core/runtime/browser/core_conversions.h"
#include "chromecast/cast_core/runtime/browser/runtime_application_service_impl.h"
#include "chromecast/metrics/cast_event_builder_impl.h"
#include "components/cast_receiver/browser/public/content_browser_client_mixins.h"
#include "components/cast_receiver/browser/public/embedder_application.h"
#include "components/cast_receiver/common/public/status.h"
#include "third_party/cast_core/public/src/proto/common/application_config.pb.h"

namespace chromecast {
namespace {

constexpr base::TimeDelta kDefaultMetricsReportInterval = base::Seconds(60);
// Bounded below Cast Core's RPC deadlines (5 s for StopMetricsRecorder,
// 10 s for StopApplication) so a slow flush never trips a gRPC timeout.
constexpr base::TimeDelta kStopFlushTimeout = base::Milliseconds(1500);

class OnceClosureGate : public base::RefCounted<OnceClosureGate> {
 public:
  OnceClosureGate(base::OnceClosure callback, std::string_view flush_name)
      : callback_(std::move(callback)), flush_name_(flush_name) {}

  void Run() {
    if (callback_) {
      std::move(callback_).Run();
    }
  }

  void OnTimeout() {
    if (callback_) {
      LOG(WARNING) << "Timed out after " << kStopFlushTimeout.InMilliseconds()
                   << " ms waiting for " << flush_name_;
      std::move(callback_).Run();
    }
  }

 private:
  friend class base::RefCounted<OnceClosureGate>;
  ~OnceClosureGate() = default;

  base::OnceClosure callback_;
  std::string_view flush_name_;
};

}  // namespace

RuntimeServiceImpl::PendingMetricsStop::PendingMetricsStop() = default;
RuntimeServiceImpl::PendingMetricsStop::~PendingMetricsStop() = default;
RuntimeServiceImpl::PendingMetricsStop::PendingMetricsStop(
    PendingMetricsStop&&) noexcept = default;
RuntimeServiceImpl::PendingMetricsStop&
RuntimeServiceImpl::PendingMetricsStop::operator=(
    PendingMetricsStop&&) noexcept = default;

RuntimeServiceImpl::SupersededMetricsStop::SupersededMetricsStop() = default;
RuntimeServiceImpl::SupersededMetricsStop::~SupersededMetricsStop() = default;
RuntimeServiceImpl::SupersededMetricsStop::SupersededMetricsStop(
    SupersededMetricsStop&&) noexcept = default;
RuntimeServiceImpl::SupersededMetricsStop&
RuntimeServiceImpl::SupersededMetricsStop::operator=(
    SupersededMetricsStop&&) noexcept = default;

RuntimeServiceImpl::RuntimeServiceImpl(
    cast_receiver::ContentBrowserClientMixins& browser_mixins,
    CastWebService& web_service,
    Delegate* delegate)
    : application_dispatcher_(
          browser_mixins
              .CreateApplicationDispatcher<RuntimeApplicationServiceImpl>()),
      task_runner_(base::SequencedTaskRunner::GetCurrentDefault()),
      web_service_(web_service),
      delegate_(delegate),
      metrics_recorder_(this) {
  heartbeat_timer_.SetTaskRunner(task_runner_);
  metrics_recorder_service_.emplace(
      &metrics_recorder_, &action_recorder_,
      base::BindRepeating(&RuntimeServiceImpl::RecordMetrics,
                          weak_factory_.GetWeakPtr()),
      kDefaultMetricsReportInterval);
}

RuntimeServiceImpl::~RuntimeServiceImpl() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Stop();
}

cast_receiver::Status RuntimeServiceImpl::Start() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto* command_line = base::CommandLine::ForCurrentProcess();
  std::string runtime_id = command_line->GetSwitchValueASCII(
      cast::core::switches::kCastCoreRuntimeId);
  if (runtime_id.empty()) {
    // This may happen during unfreeze of the browser process. Usually the cast
    // service process is dead, too, but a certain condition how this happens on
    // Android is not known. Most probable cause is OS reboot/update etc.
    LOG(ERROR) << "Runtime id must be specified in command line with: --"
               << cast::core::switches::kCastCoreRuntimeId;
    return cast_receiver::Status(
        cast_receiver::StatusCode::kFailedPrecondition);
  }

  std::string runtime_service_path = command_line->GetSwitchValueASCII(
      cast::core::switches::kRuntimeServicePath);
  if (runtime_service_path.empty()) {
    // This may happen during unfreeze of the browser process with cast service
    // process dead.
    LOG(ERROR)
        << "Runtime service endpoint must be specified in command line with: --"
        << cast::core::switches::kRuntimeServicePath;
    return cast_receiver::Status(
        cast_receiver::StatusCode::kFailedPrecondition);
  }

  auto status = Start(runtime_id, runtime_service_path);
  if (!status.ok()) {
    return status;
  }

  bool enable_grpc_over_tcpip =
      command_line->HasSwitch(cast::core::switches::kEnableGrpcOverTcpIp);
  std::string cast_core_service_endpoint = command_line->GetSwitchValueASCII(
      cast::core::switches::kCastCoreServiceEndpoint);
  std::string authentication_token = command_line->GetSwitchValueASCII(
      cast::core::switches::kRuntimeAuthToken);
  MaybeAuthenticateRuntime(enable_grpc_over_tcpip, runtime_id,
                           cast_core_service_endpoint, authentication_token);

  return status;
}

cast_receiver::Status RuntimeServiceImpl::Start(
    std::string_view runtime_id,
    std::string_view runtime_service_endpoint) {
  CHECK(!grpc_server_);
  CHECK(!runtime_id.empty());
  CHECK(!runtime_service_endpoint.empty());

  grpc_server_.emplace();
  grpc_server_
      ->SetHandler<cast::runtime::RuntimeServiceHandler::LoadApplication>(
          base::BindPostTask(
              task_runner_,
              base::BindRepeating(&RuntimeServiceImpl::HandleLoadApplication,
                                  weak_factory_.GetWeakPtr())));
  grpc_server_
      ->SetHandler<cast::runtime::RuntimeServiceHandler::LaunchApplication>(
          base::BindPostTask(
              task_runner_,
              base::BindRepeating(&RuntimeServiceImpl::HandleLaunchApplication,
                                  weak_factory_.GetWeakPtr())));
  grpc_server_
      ->SetHandler<cast::runtime::RuntimeServiceHandler::StopApplication>(
          base::BindPostTask(
              task_runner_,
              base::BindRepeating(&RuntimeServiceImpl::HandleStopApplication,
                                  weak_factory_.GetWeakPtr())));
  grpc_server_
      ->SetThreadSafeHandler<cast::runtime::RuntimeServiceHandler::Heartbeat>(
          base::BindPostTask(
              task_runner_,
              base::BindRepeating(&RuntimeServiceImpl::HandleHeartbeat,
                                  weak_factory_.GetWeakPtr())));
  grpc_server_
      ->SetHandler<cast::runtime::RuntimeServiceHandler::StartMetricsRecorder>(
          base::BindPostTask(
              task_runner_, base::BindRepeating(
                                &RuntimeServiceImpl::HandleStartMetricsRecorder,
                                weak_factory_.GetWeakPtr())));
  grpc_server_->SetThreadSafeHandler<
      cast::runtime::RuntimeServiceHandler::StopMetricsRecorder>(
      base::BindPostTask(
          task_runner_,
          base::BindRepeating(&RuntimeServiceImpl::HandleStopMetricsRecorder,
                              weak_factory_.GetWeakPtr())));

  auto status = grpc_server_->Start(std::string(runtime_service_endpoint));
  // Browser runtime must crash if the runtime service failed to start to
  // avoid the process to dangle without any proper connection to the Cast
  // Core.
  if (!status.ok()) {
    LOG(ERROR) << "Failed to start runtime service: status="
               << status.error_message();
    return cast_receiver::Status(cast_receiver::StatusCode::kInvalidArgument);
  }

  LOG(INFO) << "Runtime service started: runtime_id=" << runtime_id
#if DCHECK_IS_ON()
            << ", endpoint=" << grpc_server_->endpoint()
#endif  // DCHECK_IS_ON()
      ;

  return cast_receiver::OkStatus();
}

void RuntimeServiceImpl::ResetGrpcServices() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (heartbeat_reactor_) {
    heartbeat_timer_.Stop();
    // Reset the writes callback as we're not expecting any more responses
    // from gRPC framework.
    heartbeat_reactor_->SetWritesAvailableCallback(base::DoNothing());
    heartbeat_reactor_->Write(grpc::Status::OK);
    heartbeat_reactor_ = nullptr;
    LOG(INFO) << "Heartbeat reactor is reset";
  }

  heartbeat_timer_.Stop();
  metrics_recorder_stub_.reset();

  LOG(INFO) << "Pending apps and Core services terminated";
}

cast_receiver::Status RuntimeServiceImpl::Stop() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (metrics_recorder_service_) {
    if (metrics_recorder_stub_) {
      metrics_recorder_service_->FlushImmediately();
    }
    metrics_recorder_service_.reset();
  }

  if (pending_metrics_stop_) {
    auto pending = std::move(*pending_metrics_stop_);
    pending_metrics_stop_.reset();
    for (auto& reactor : pending.reactors) {
      reactor->Write(
          grpc::Status(grpc::StatusCode::ABORTED, "Runtime service stopped"));
    }
  }

  if (!superseded_metrics_stops_.empty()) {
    auto superseded_stops = std::exchange(superseded_metrics_stops_, {});
    for (auto& [generation, superseded] : superseded_stops) {
      for (auto& reactor : superseded.reactors) {
        reactor->Write(
            grpc::Status(grpc::StatusCode::ABORTED, "Runtime service stopped"));
      }
    }
  }

  ResetGrpcServices();

  if (grpc_server_) {
    grpc_server_->Stop();
    grpc_server_.reset();
  }

  weak_factory_.InvalidateWeakPtrs();

  LOG(INFO) << "Runtime service stopped";
  return cast_receiver::OkStatus();
}

void RuntimeServiceImpl::SetApplicationDispatcherForTesting(
    std::unique_ptr<cast_receiver::RuntimeApplicationDispatcher<
        RuntimeApplicationServiceImpl>> application_dispatcher) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  application_dispatcher_ = std::move(application_dispatcher);
}

std::unique_ptr<CastEventBuilder> RuntimeServiceImpl::CreateEventBuilder() {
  return std::make_unique<CastEventBuilderImpl>();
}

void RuntimeServiceImpl::HandleLoadApplication(
    cast::runtime::LoadApplicationRequest request,
    cast::runtime::RuntimeServiceHandler::LoadApplication::Reactor* reactor) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!grpc_server_) {
    // gRPC server has been shut down and all reactors have been cancelled.
    return;
  }

  if (request.cast_session_id().empty()) {
    LOG(ERROR) << "Session ID is empty";
    reactor->Write(grpc::Status(grpc::StatusCode::INVALID_ARGUMENT,
                                "Application session ID is missing"));
    return;
  }

  if (application_dispatcher_->GetApplication(request.cast_session_id())) {
    reactor->Write(grpc::Status(grpc::StatusCode::FAILED_PRECONDITION,
                                "Application already exist"));
    return;
  }

  if (!request.has_application_config()) {
    reactor->Write(
        grpc::Status(grpc::INVALID_ARGUMENT, "Application config is missing"));
    return;
  }

  LOG(INFO) << "Loading application: session_id=" << request.cast_session_id();
  RuntimeApplicationServiceImpl* platform_app =
      application_dispatcher_->CreateApplication(
          request.cast_session_id(),
          ToReceiverConfig(request.application_config()),
          base::BindOnce(
              [](scoped_refptr<base::SequencedTaskRunner> task_runner,
                 cast::common::ApplicationConfig config,
                 CastWebService& web_service,
                 std::unique_ptr<cast_receiver::RuntimeApplication>
                     runtime_application) {
                return std::make_unique<RuntimeApplicationServiceImpl>(
                    std::move(runtime_application), std::move(config),
                    std::move(task_runner), web_service);
              },
              task_runner_, std::move(request.application_config()),
              std::ref(*web_service_)));
  platform_app->Load(
      request,
      base::BindPostTask(
          task_runner_,
          base::BindOnce(&RuntimeServiceImpl::OnApplicationLoaded,
                         weak_factory_.GetWeakPtr(), request.cast_session_id(),
                         std::move(reactor))));
}

void RuntimeServiceImpl::HandleLaunchApplication(
    cast::runtime::LaunchApplicationRequest request,
    cast::runtime::RuntimeServiceHandler::LaunchApplication::Reactor* reactor) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!grpc_server_) {
    // gRPC server has been shut down and all reactors have been cancelled.
    return;
  }

  if (request.cast_session_id().empty()) {
    LOG(ERROR) << "Session id is empty";
    reactor->Write(grpc::Status(grpc::StatusCode::INVALID_ARGUMENT,
                                "Sesssion id is missing"));
    return;
  }

  RuntimeApplicationServiceImpl* platform_app =
      application_dispatcher_->GetApplication(request.cast_session_id());
  if (!platform_app) {
    LOG(ERROR) << "Application does not exist";
    reactor->Write(grpc::Status(grpc::StatusCode::INVALID_ARGUMENT,
                                "Application does not exists"));
    return;
  }

  LOG(INFO) << "Launching application: session_id="
            << request.cast_session_id();
  platform_app->Launch(
      request,
      base::BindPostTask(
          task_runner_,
          base::BindOnce(&RuntimeServiceImpl::OnApplicationLaunching,
                         weak_factory_.GetWeakPtr(), request.cast_session_id(),
                         std::move(reactor))));
}

void RuntimeServiceImpl::HandleStopApplication(
    cast::runtime::StopApplicationRequest request,
    cast::runtime::RuntimeServiceHandler::StopApplication::Reactor* reactor) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!grpc_server_) {
    // gRPC server has been shut down and all reactors have been cancelled.
    return;
  }

  if (request.cast_session_id().empty()) {
    LOG(ERROR) << "Session id is missing";
    reactor->Write(grpc::Status(grpc::StatusCode::INVALID_ARGUMENT,
                                "Sesssion id is missing"));
    return;
  }

  RuntimeApplicationServiceImpl* platform_app =
      application_dispatcher_->GetApplication(request.cast_session_id());
  if (!platform_app) {
    LOG(ERROR) << "Application doesn't exist anymore: session_id="
               << request.cast_session_id();
    reactor->Write(
        grpc::Status(grpc::StatusCode::NOT_FOUND, "Application not found"));
    return;
  }

  LOG(INFO) << "Stopping application: session_id=" << request.cast_session_id();
  platform_app->Stop(
      request, base::BindOnce(&RuntimeServiceImpl::OnApplicationStopping,
                              weak_factory_.GetWeakPtr(),
                              request.cast_session_id(), std::move(reactor)));
}

void RuntimeServiceImpl::HandleHeartbeat(
    cast::runtime::HeartbeatRequest request,
    scoped_refptr<cast::utils::ThreadSafeReactorHandle<
        cast::runtime::RuntimeServiceHandler::Heartbeat::Reactor>> reactor) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!grpc_server_) {
    // gRPC server has been shut down and all reactors have been cancelled.
    return;
  }

  if (heartbeat_reactor_) {
    LOG(WARNING) << "Heartbeats are requested with active heartbeat reactor";
    heartbeat_reactor_->SetWritesAvailableCallback(base::DoNothing());
    heartbeat_reactor_->Write(
        grpc::Status(grpc::StatusCode::ABORTED, "Duplicate heartbeat aborted"));
  }

  if (!request.has_heartbeat_period() ||
      request.heartbeat_period().seconds() <= 0) {
    LOG(ERROR) << "Failed to create a heartbeat as period is not valid";
    reactor->Write(grpc::Status(grpc::StatusCode::INVALID_ARGUMENT,
                                "Incorrect heartbeat period"));
    return;
  }

  heartbeat_period_ = base::Seconds(request.heartbeat_period().seconds());
  heartbeat_reactor_ = std::move(reactor);
  // Set the write callback once for all future calls from gRPC framework.
  heartbeat_reactor_->SetWritesAvailableCallback(base::BindPostTask(
      task_runner_, base::BindRepeating(&RuntimeServiceImpl::OnHeartbeatSent,
                                        weak_factory_.GetWeakPtr())));
  LOG(INFO) << "Starting heartbeat: period=" << heartbeat_period_;

  SendHeartbeat();
}

void RuntimeServiceImpl::HandleStartMetricsRecorder(
    cast::runtime::StartMetricsRecorderRequest request,
    cast::runtime::RuntimeServiceHandler::StartMetricsRecorder::Reactor*
        reactor) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!grpc_server_) {
    // gRPC server has been shut down and all reactors have been cancelled.
    return;
  }

  if (request.metrics_recorder_service_info().grpc_endpoint().empty()) {
    reactor->Write(grpc::Status(grpc::StatusCode::INVALID_ARGUMENT,
                                "MetricsRecord service endpoint is missing"));
    return;
  }

  DLOG(INFO) << "Started recording metrics: endpoint="
             << request.metrics_recorder_service_info().grpc_endpoint();
  if (pending_metrics_stop_) {
    auto pending = std::move(*pending_metrics_stop_);
    pending_metrics_stop_.reset();
    const bool metrics_flush_interrupted = !pending.metrics_flushed;
    if (metrics_flush_interrupted) {
      LOG(WARNING) << "StartMetricsRecorder arrived while metrics flush was in "
                      "flight; dispatching remaining batches immediately and "
                      "aborting superseded stop";
      if (metrics_recorder_service_ && metrics_recorder_stub_) {
        metrics_recorder_service_->FlushImmediately();
      }
    }
    metrics_recorder_service_.reset();

    if (!pending.persistent_state_flushed) {
      // Keep superseded stop reactors pending until their own bounded
      // persistent-state flush completes so we do not reply before cookies,
      // DOM storage, and prefs are flushed.
      SupersededMetricsStop superseded;
      superseded.reactors = std::move(pending.reactors);
      superseded.metrics_flush_interrupted = metrics_flush_interrupted;
      superseded_metrics_stops_.emplace(pending.generation,
                                        std::move(superseded));
    } else {
      FinishStopMetricsReactors(std::move(pending.reactors),
                                metrics_flush_interrupted);
    }
  }
  metrics_recorder_stub_.emplace(
      request.metrics_recorder_service_info().grpc_endpoint());
  if (!metrics_recorder_service_) {
    metrics_recorder_service_.emplace(
        &metrics_recorder_, &action_recorder_,
        base::BindRepeating(&RuntimeServiceImpl::RecordMetrics,
                            weak_factory_.GetWeakPtr()),
        kDefaultMetricsReportInterval);
  }
  reactor->Write(cast::runtime::StartMetricsRecorderResponse());
}

void RuntimeServiceImpl::HandleStopMetricsRecorder(
    cast::runtime::StopMetricsRecorderRequest request,
    StopMetricsReactorHandle reactor) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!grpc_server_) {
    // gRPC server has been shut down and all reactors have been cancelled.
    return;
  }

  if (pending_metrics_stop_) {
    DVLOG(1) << "Metrics stop already in progress; coalescing stop request";
    pending_metrics_stop_->reactors.push_back(std::move(reactor));
    return;
  }

  if (!metrics_recorder_service_) {
    LOG(ERROR) << "Dropping metrics recording stop request as service is not "
                  "available anymore";
    reactor->Write(grpc::Status(grpc::StatusCode::UNAVAILABLE,
                                "Metrics recording service is not available"));
    return;
  }

  const uint64_t generation = next_metrics_stop_generation_++;
  pending_metrics_stop_.emplace();
  pending_metrics_stop_->generation = generation;
  pending_metrics_stop_->reactors.push_back(std::move(reactor));

  if (metrics_recorder_stub_) {
    DVLOG(1) << "Stopping metrics recorder and flushing buffered metrics";
    auto gate = base::MakeRefCounted<OnceClosureGate>(
        base::BindOnce(&RuntimeServiceImpl::OnMetricsFlushedForStop,
                       weak_factory_.GetWeakPtr(), generation),
        "metrics flush");
    task_runner_->PostDelayedTask(
        FROM_HERE, base::BindOnce(&OnceClosureGate::OnTimeout, gate),
        kStopFlushTimeout);
    metrics_recorder_service_->OnCloseSoon(base::BindPostTask(
        task_runner_, base::BindOnce(&OnceClosureGate::Run, gate)));
  } else {
    DVLOG(1) << "Metrics recorder stub is not set; stopping without metrics "
                "flush";
    metrics_recorder_service_.reset();
    pending_metrics_stop_->metrics_flushed = true;
  }

  // Flush persistent browser state in parallel before replying because the host
  // may terminate this process upon receiving the response. Runtimes that skip
  // StopMetricsRecorder do not get this pre-termination fence.
  FlushPersistentState(
      base::BindOnce(&RuntimeServiceImpl::OnPersistentStateFlushedForStop,
                     weak_factory_.GetWeakPtr(), generation));
}

void RuntimeServiceImpl::OnApplicationLoaded(
    std::string session_id,
    cast::runtime::RuntimeServiceHandler::LoadApplication::Reactor* reactor,
    cast_receiver::Status status) {
  auto* platform_app = application_dispatcher_->GetApplication(session_id);
  if (!platform_app) {
    LOG(ERROR) << "Application doesn't exist anymore: session_id="
               << session_id;
    reactor->Write(
        grpc::Status(grpc::StatusCode::NOT_FOUND, "Application not found"));
    return;
  }

  if (!status.ok()) {
    LOG(ERROR) << "Failed to load application: session_id=" << session_id
               << ", status=" << status;
    platform_app->Stop(cast::runtime::StopApplicationRequest(),
                       base::DoNothing());
    application_dispatcher_->DestroyApplication(session_id);
    reactor->Write(grpc::Status(static_cast<grpc::StatusCode>(status.code()),
                                std::string(status.message())));
    return;
  }

  cast::runtime::LoadApplicationResponse response;
  response.mutable_message_port_info();
  response.mutable_runtime_application_service_info()->set_grpc_endpoint(
      platform_app->endpoint());

  DLOG(INFO) << "Runtime application service loaded: endpoint="
             << platform_app->endpoint();

  reactor->Write(std::move(response));
}

void RuntimeServiceImpl::OnApplicationLaunching(
    std::string session_id,
    cast::runtime::RuntimeServiceHandler::LaunchApplication::Reactor* reactor,
    cast_receiver::Status status) {
  auto* platform_app = application_dispatcher_->GetApplication(session_id);
  if (!platform_app) {
    LOG(ERROR) << "Application doesn't exist anymore: session_id="
               << session_id;
    reactor->Write(
        grpc::Status(grpc::StatusCode::NOT_FOUND, "Application not found"));
    return;
  }

  if (!status.ok()) {
    LOG(ERROR) << "Failed to launch application: session_id=" << session_id
               << ", status=" << status;
    platform_app->Stop(cast::runtime::StopApplicationRequest(),
                       base::DoNothing());
    application_dispatcher_->DestroyApplication(session_id);
    reactor->Write(grpc::Status(static_cast<grpc::StatusCode>(status.code()),
                                std::string(status.message())));
    return;
  }

  reactor->Write(cast::runtime::LaunchApplicationResponse());
}

void RuntimeServiceImpl::OnApplicationStopping(
    std::string session_id,
    cast::runtime::RuntimeServiceHandler::StopApplication::Reactor* reactor,
    cast_receiver::Status status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  auto platform_app = application_dispatcher_->DestroyApplication(session_id);
  DCHECK(platform_app);
  std::string app_id = platform_app->app_id();
  platform_app.reset();

  FlushPersistentState(base::BindOnce(
      &RuntimeServiceImpl::OnApplicationStopFlushed, weak_factory_.GetWeakPtr(),
      std::move(session_id), std::move(app_id), reactor));
}

void RuntimeServiceImpl::OnApplicationStopFlushed(
    std::string session_id,
    std::string app_id,
    cast::runtime::RuntimeServiceHandler::StopApplication::Reactor* reactor) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!grpc_server_) {
    return;
  }

  cast::runtime::StopApplicationResponse response;
  response.set_app_id(std::move(app_id));
  response.set_cast_session_id(std::move(session_id));
  reactor->Write(std::move(response));
}

void RuntimeServiceImpl::OnMetricsFlushedForStop(uint64_t generation) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!pending_metrics_stop_ ||
      pending_metrics_stop_->generation != generation) {
    return;
  }

  metrics_recorder_service_.reset();
  metrics_recorder_stub_.reset();
  pending_metrics_stop_->metrics_flushed = true;
  MaybeFinishStopMetricsRecorder();
}

void RuntimeServiceImpl::OnPersistentStateFlushedForStop(uint64_t generation) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (auto it = superseded_metrics_stops_.find(generation);
      it != superseded_metrics_stops_.end()) {
    auto superseded = std::move(it->second);
    superseded_metrics_stops_.erase(it);
    if (!grpc_server_) {
      return;
    }
    FinishStopMetricsReactors(std::move(superseded.reactors),
                              superseded.metrics_flush_interrupted);
    return;
  }

  if (!pending_metrics_stop_ ||
      pending_metrics_stop_->generation != generation) {
    return;
  }

  pending_metrics_stop_->persistent_state_flushed = true;
  MaybeFinishStopMetricsRecorder();
}

void RuntimeServiceImpl::MaybeFinishStopMetricsRecorder() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!pending_metrics_stop_ || !pending_metrics_stop_->metrics_flushed ||
      !pending_metrics_stop_->persistent_state_flushed) {
    return;
  }

  LOG(INFO) << "Stopped recording metrics";
  auto pending = std::move(*pending_metrics_stop_);
  pending_metrics_stop_.reset();
  if (!grpc_server_) {
    return;
  }
  FinishStopMetricsReactors(std::move(pending.reactors),
                            /*metrics_flush_interrupted=*/false);
}

void RuntimeServiceImpl::FinishStopMetricsReactors(
    std::vector<StopMetricsReactorHandle> reactors,
    bool metrics_flush_interrupted) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  for (auto& reactor : reactors) {
    if (metrics_flush_interrupted) {
      reactor->Write(
          grpc::Status(grpc::StatusCode::ABORTED,
                       "Metrics stop superseded by StartMetricsRecorder"));
    } else {
      reactor->Write(cast::runtime::StopMetricsRecorderResponse());
    }
  }
}

void RuntimeServiceImpl::FlushPersistentState(base::OnceClosure on_flushed) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!delegate_) {
    std::move(on_flushed).Run();
    return;
  }

  auto gate = base::MakeRefCounted<OnceClosureGate>(std::move(on_flushed),
                                                    "persistent state flush");
  task_runner_->PostDelayedTask(
      FROM_HERE, base::BindOnce(&OnceClosureGate::OnTimeout, gate),
      kStopFlushTimeout);
  delegate_->FlushPersistentState(base::BindPostTask(
      task_runner_, base::BindOnce(&OnceClosureGate::Run, gate)));
}

void RuntimeServiceImpl::SendHeartbeat() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!heartbeat_reactor_) {
    LOG(WARNING) << "Heartbeat reactor has been destroyed";
    return;
  }

  DVLOG(2) << "Sending heartbeat";
  heartbeat_reactor_->Write(cast::runtime::HeartbeatResponse());
}

void RuntimeServiceImpl::OnHeartbeatSent(
    grpc::Status status,
    cast::runtime::RuntimeServiceHandler::Heartbeat::Reactor* reactor) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // There might be duplicate SendHeartbeat requests from Cast Core. The ones
  // that are not associated with |heartbeat_reactor_| must be ignored.
  // Note that GrpcServerStreamingHandler passes |reactor| = nullptr when
  // !status.ok().
  if (!heartbeat_reactor_ ||
      (reactor && !heartbeat_reactor_->Compare(reactor))) {
    // The |reactor| was cancelled as the heartbeat response was scheduled
    // for send.
    LOG(WARNING) << "Ignoring heartbeat from previous request";
    return;
  }

  if (!status.ok()) {
    // Runtime failed to send the heartbeat to Core - assume Core has crashed
    // and reset.
    LOG(ERROR) << "Failed to send heartbeats: "
               << cast::utils::GrpcStatusToString(status);
    heartbeat_reactor_ = nullptr;
    ResetGrpcServices();
    return;
  }

  // Everything is ok - schedule another heartbeat.
  heartbeat_timer_.Start(
      FROM_HERE, heartbeat_period_,
      base::BindPostTask(task_runner_,
                         base::BindOnce(&RuntimeServiceImpl::SendHeartbeat,
                                        weak_factory_.GetWeakPtr())));
}

void RuntimeServiceImpl::MaybeAuthenticateRuntime(
    bool enable_grpc_over_tcpip,
    const std::string& runtime_id,
    const std::string& cast_core_service_endpoint,
    const std::string& authentication_token) {
  if (!enable_grpc_over_tcpip) {
    LOG(INFO) << "Skipping runtime authentication as not requested";
    return;
  }

  CHECK(!cast_core_service_endpoint.empty())
      << "Cast Core service endpoint must be specified for authentication";
  CHECK(!authentication_token.empty())
      << "Auth token must be present for TCP/IP endpoints";

  cast_core_service_stub_.emplace(cast_core_service_endpoint);
  auto call =
      cast_core_service_stub_
          ->CreateCall<cast::core::CastCoreServiceStub::AuthenticateRuntime>();
  call.request().set_runtime_id(runtime_id);
  call.request().set_authentication_token(authentication_token);
  call.request().mutable_runtime_service_info()->set_grpc_endpoint(
      grpc_server_->endpoint());
  call.request().set_challenge("my challenge");
  std::move(call).InvokeAsync(base::BindPostTask(
      task_runner_, base::BindOnce(&RuntimeServiceImpl::OnRuntimeAuthenticated,
                                   weak_factory_.GetWeakPtr())));
}

void RuntimeServiceImpl::OnRuntimeAuthenticated(
    cast::utils::GrpcStatusOr<cast::core::AuthenticateRuntimeResponse>
        response_or) {
  if (!response_or.ok()) {
    LOG(ERROR) << "Failed to authenticate runtime";
    return;
  }

  LOG(INFO) << "Runtime is authenticated: sig="
            << response_or->challenge_signature()
            << ", chain=" << response_or->certificate_chain_size();

  // TODO(vigeni): Add signature verification.
}

void RuntimeServiceImpl::RecordMetrics(
    cast::metrics::RecordRequest request,
    CastRuntimeMetricsRecorderService::RecordCompleteCallback
        record_complete_callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!metrics_recorder_stub_) {
    task_runner_->PostTask(FROM_HERE, std::move(record_complete_callback));
    return;
  }

  auto call =
      metrics_recorder_stub_
          ->CreateCall<cast::metrics::MetricsRecorderServiceStub::Record>(
              std::move(request));
  std::move(call).InvokeAsync(base::BindPostTask(
      task_runner_, base::BindOnce(&RuntimeServiceImpl::OnMetricsRecorded,
                                   weak_factory_.GetWeakPtr(),
                                   std::move(record_complete_callback))));
}

void RuntimeServiceImpl::OnMetricsRecorded(
    CastRuntimeMetricsRecorderService::RecordCompleteCallback
        record_complete_callback,
    cast::utils::GrpcStatusOr<cast::metrics::RecordResponse> response_or) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!response_or.ok()) {
    LOG(ERROR) << "Failed to record metrics: " << response_or.ToString();
  }

  std::move(record_complete_callback).Run();
}

}  // namespace chromecast
