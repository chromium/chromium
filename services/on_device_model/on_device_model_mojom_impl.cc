// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/on_device_model/on_device_model_mojom_impl.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/task/bind_post_task.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/trace_event/trace_event.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/on_device_model/backend.h"
#include "services/on_device_model/public/cpp/features.h"
#include "services/on_device_model/public/cpp/service_client.h"
#include "services/on_device_model/public/cpp/tool_validation.h"

namespace on_device_model {

namespace {

constexpr char kIdleDisconnectReason[] = "Disconnected due to idle timeout.";

// The amount of time a session can remain inactive before the model unloads.
const base::FeatureParam<base::TimeDelta> kModelIdleTimeout{
    &optimization_guide::features::kOptimizationGuideModelExecution,
    "on_device_model_active_session_idle_timeout", kDefaultModelIdleTimeout};

constexpr base::TimeDelta kAsrIdleTimerUpdateInterval = base::Seconds(10);

// Validates all tool declarations within `input` against `validator`.
std::optional<std::string> ValidateInputToolDeclarations(
    const mojom::Input& input,
    ToolDeclarationValidator& validator) {
  for (const mojom::InputPiecePtr& piece : input.pieces) {
    if (!piece->is_tool_declaration()) {
      continue;
    }
    const mojom::ToolDeclaration& decl = *piece->get_tool_declaration();
    if (auto result =
            validator.Add(decl.name, decl.description, decl.input_schema);
        !result.has_value()) {
      return std::move(result).error();
    }
  }
  return std::nullopt;
}

}  // namespace

class AsrStreamWrapper;

class SessionWrapper final : public mojom::Session {
 public:
  SessionWrapper(base::WeakPtr<OnDeviceModelMojomImpl> model,
                 mojo::PendingReceiver<mojom::Session> receiver,
                 std::unique_ptr<BackendSession> session,
                 mojom::Priority priority,
                 ToolDeclarationValidator tool_validator);
  ~SessionWrapper() override;

  void UpdateIdleTimer() {
    if (model_) {
      model_->UpdateIdleTimer();
    }
  }

  SessionWrapper(const SessionWrapper&) = delete;
  SessionWrapper& operator=(const SessionWrapper&) = delete;

  // mojom::Session:
  void Append(mojom::AppendOptionsPtr options,
              mojo::PendingRemote<mojom::ContextClient> client) override;
  void Generate(
      mojom::GenerateOptionsPtr options,
      mojo::PendingRemote<mojom::StreamingResponder> responder) override;
  void GetSizeInTokens(mojom::InputPtr input,
                       GetSizeInTokensCallback callback) override;
  void Score(const std::string& text, ScoreCallback callback) override;
  void ScoreTokens(const std::vector<std::string>& texts,
                   ScoreTokensCallback callback) override;
  void GetProbabilitiesBlocking(
      const std::string& text,
      GetProbabilitiesBlockingCallback callback) override;
  void Clone(mojo::PendingReceiver<mojom::Session> session) override;
  void SetPriority(mojom::Priority priority) override { priority_ = priority; }
  void Hint(mojom::HintOptionsPtr options) override;

  mojo::Receiver<mojom::Session>& receiver() { return receiver_; }
  BackendSession& backend() { return *session_; }
  void AsrStream(
      mojom::AsrStreamOptionsPtr options,
      mojo::PendingReceiver<mojom::AsrStreamInput> stream,
      mojo::PendingRemote<mojom::AsrStreamResponder> response) override;

  bool IsForeground() const {
    return priority_ == mojom::Priority::kForeground;
  }

  void OnAsrStreamDisconnected();

 private:
  void AppendInternal(mojom::AppendOptionsPtr options,
                      mojo::PendingRemote<mojom::ContextClient> client,
                      mojo::ReportBadMessageCallback bad_message_callback,
                      base::OnceClosure on_complete) {
    session_->Append(std::move(options), std::move(client),
                     std::move(bad_message_callback), std::move(on_complete));
  }

  void GenerateInternal(mojom::GenerateOptionsPtr input,
                        mojo::PendingRemote<mojom::StreamingResponder> response,
                        base::OnceClosure on_complete) {
    session_->Generate(
        std::move(input), std::move(response),
        base::BindOnce(&SessionWrapper::OnGenerateComplete,
                       weak_ptr_factory_.GetWeakPtr(), std::move(on_complete)));
  }

  void OnGenerateComplete(base::OnceClosure on_complete,
                          bool session_invalidated) {
    std::move(on_complete).Run();
    if (session_invalidated && model_) {
      // An in-flight Generate() failed or was cancelled, so the backend session
      // may be partially mutated. Close the pipe to prevent reuse. Note this
      // deletes `this`.
      model_->RemoveSession(this);
    }
  }

  void GetSizeInTokensInternal(
      mojom::InputPtr input,
      mojo::ReportBadMessageCallback bad_message_callback,
      GetSizeInTokensCallback callback,
      base::OnceClosure on_complete) {
    session_->SizeInTokens(std::move(input), std::move(bad_message_callback),
                           std::move(callback).Then(std::move(on_complete)));
  }

  void ScoreInternal(const std::string& text,
                     ScoreCallback callback,
                     base::OnceClosure on_complete) {
    session_->Score(text, std::move(callback).Then(std::move(on_complete)));
  }

  void ScoreTokensInternal(std::vector<std::string> texts,
                           ScoreTokensCallback callback,
                           base::OnceClosure on_complete) {
    session_->ScoreTokens(std::move(texts),
                          std::move(callback).Then(std::move(on_complete)));
  }

  void GetProbabilitiesBlockingInternal(
      const std::string& text,
      GetProbabilitiesBlockingCallback callback,
      base::OnceClosure on_complete) {
    session_->GetProbabilitiesBlocking(
        text, std::move(callback).Then(std::move(on_complete)));
  }

  void HintInternal(mojom::HintOptionsPtr options,
                    base::OnceClosure on_complete) {
    session_->Hint(std::move(options));
    std::move(on_complete).Run();
  }

  void CloneInternal(mojo::PendingReceiver<mojom::Session> session,
                     ToolDeclarationValidator tool_validator);
  void AsrStreamInternal(
      mojom::AsrStreamOptionsPtr options,
      mojo::PendingReceiver<mojom::AsrStreamInput> stream,
      mojo::PendingRemote<mojom::AsrStreamResponder> response,
      base::OnceClosure on_complete);
  void RejectBadMessage(std::string_view message);

  base::WeakPtr<OnDeviceModelMojomImpl> model_;
  mojo::Receiver<mojom::Session> receiver_;
  std::unique_ptr<BackendSession> session_;
  mojom::Priority priority_;
  ToolDeclarationValidator tool_validator_;
  std::unique_ptr<AsrStreamWrapper> asr_session_;
  base::WeakPtrFactory<SessionWrapper> weak_ptr_factory_{this};
};

class AsrStreamWrapper final : public mojom::AsrStreamInput {
 public:
  AsrStreamWrapper(base::WeakPtr<SessionWrapper> session,
                   mojo::PendingReceiver<mojom::AsrStreamInput> receiver)
      : session_(session), receiver_(this, std::move(receiver)) {
    receiver_.set_disconnect_handler(base::BindOnce(
        &AsrStreamWrapper::OnDisconnect, weak_ptr_factory_.GetWeakPtr()));
  }
  ~AsrStreamWrapper() override = default;

  AsrStreamWrapper(const AsrStreamWrapper&) = delete;
  AsrStreamWrapper& operator=(const AsrStreamWrapper&) = delete;

  void OnDisconnect() {
    if (session_) {
      session_->OnAsrStreamDisconnected();
    }
  }

  void AddAudioChunk(mojom::AudioDataPtr data) override {
    if (!session_) {
      return;  // Session was already closed.
    }
    auto now = base::TimeTicks::Now();

    // Throttle timer resets to avoid flooding the sequence manager with dead
    // delayed tasks.
    if (now - last_timer_restart_ > kAsrIdleTimerUpdateInterval) {
      session_->UpdateIdleTimer();
      last_timer_restart_ = now;
    }
    session_->backend().AsrAddAudioChunk(std::move(data));
  }

 private:
  base::WeakPtr<SessionWrapper> session_;
  mojo::Receiver<mojom::AsrStreamInput> receiver_;
  base::TimeTicks last_timer_restart_ = base::TimeTicks::Now();
  base::WeakPtrFactory<AsrStreamWrapper> weak_ptr_factory_{this};
};

SessionWrapper::SessionWrapper(base::WeakPtr<OnDeviceModelMojomImpl> model,
                               mojo::PendingReceiver<mojom::Session> receiver,
                               std::unique_ptr<BackendSession> session,
                               mojom::Priority priority,
                               ToolDeclarationValidator tool_validator)
    : model_(model),
      receiver_(this, std::move(receiver)),
      session_(std::move(session)),
      priority_(priority),
      tool_validator_(std::move(tool_validator)) {}

SessionWrapper::~SessionWrapper() {
  // Close `receiver_` before tearing down `session_` so any in-flight Mojo
  // response callbacks owned by `session_` see a closed binding on destruction.
  receiver_.reset();
}

void SessionWrapper::OnAsrStreamDisconnected() {
  UpdateIdleTimer();
  session_->AsrEndStream();
  asr_session_.reset();
}

void SessionWrapper::RejectBadMessage(std::string_view message) {
  receiver_.ReportBadMessage(message);
  if (model_) {
    // `ReportBadMessage()` closes `receiver_` without running its disconnect
    // handler; remove `this` immediately so its backend resources and any
    // queued tasks are released. Note this deletes `this`.
    model_->RemoveSession(this);
  }
}

void SessionWrapper::Append(mojom::AppendOptionsPtr options,
                            mojo::PendingRemote<mojom::ContextClient> client) {
  if (std::optional<std::string> error =
          ValidateInputToolDeclarations(*options->input, tool_validator_)) {
    RejectBadMessage(base::StrCat({"Append(): ", *error}));
    return;
  }
  if (!model_) {
    return;
  }

  mojo::ReportBadMessageCallback bad_message_callback =
      base::BindPostTaskToCurrentDefault(receiver_.GetBadMessageCallback());
  auto append_internal = base::BindOnce(
      &SessionWrapper::AppendInternal, weak_ptr_factory_.GetWeakPtr(),
      std::move(options), std::move(client), std::move(bad_message_callback));

  model_->AddAndRunPendingTask(std::move(append_internal),
                               weak_ptr_factory_.GetWeakPtr());
}

void SessionWrapper::Generate(
    mojom::GenerateOptionsPtr options,
    mojo::PendingRemote<mojom::StreamingResponder> responder) {
  if (!model_) {
    return;
  }

  auto generate_internal = base::BindOnce(
      &SessionWrapper::GenerateInternal, weak_ptr_factory_.GetWeakPtr(),
      std::move(options), std::move(responder));

  model_->AddAndRunPendingTask(std::move(generate_internal),
                               weak_ptr_factory_.GetWeakPtr());
}

void SessionWrapper::GetSizeInTokens(mojom::InputPtr input,
                                     GetSizeInTokensCallback callback) {
  // `GetSizeInTokens()` does not mutate session state, so validate with a
  // throwaway per-call validator (allowing callers to measure tool declarations
  // before passing the same declarations to `Append()`).
  ToolDeclarationValidator validator;
  if (std::optional<std::string> error =
          ValidateInputToolDeclarations(*input, validator)) {
    RejectBadMessage(base::StrCat({"GetSizeInTokens(): ", *error}));
    return;
  }
  if (!model_) {
    return;
  }

  mojo::ReportBadMessageCallback bad_message_callback =
      base::BindPostTaskToCurrentDefault(receiver_.GetBadMessageCallback());
  auto size_in_tokens_internal = base::BindOnce(
      &SessionWrapper::GetSizeInTokensInternal, weak_ptr_factory_.GetWeakPtr(),
      std::move(input), std::move(bad_message_callback), std::move(callback));

  model_->AddAndRunPendingTask(std::move(size_in_tokens_internal),
                               weak_ptr_factory_.GetWeakPtr());
}

void SessionWrapper::Score(const std::string& text, ScoreCallback callback) {
  if (!model_) {
    return;
  }

  model_->AddAndRunPendingTask(
      base::BindOnce(&SessionWrapper::ScoreInternal,
                     weak_ptr_factory_.GetWeakPtr(), text, std::move(callback)),
      weak_ptr_factory_.GetWeakPtr());
}

void SessionWrapper::ScoreTokens(const std::vector<std::string>& texts,
                                 ScoreTokensCallback callback) {
  if (texts.empty() || texts.size() > mojom::kMaxScoreTokensBatchSize) {
    RejectBadMessage("ScoreTokens() batch size out of range");
    return;
  }
  size_t total_bytes = 0;
  for (const std::string& text : texts) {
    if (text.empty()) {
      RejectBadMessage("ScoreTokens() text must not be empty");
      return;
    }
    if (text.size() > mojom::kMaxScoreTokensTotalBytes - total_bytes) {
      RejectBadMessage("ScoreTokens() total byte size exceeded");
      return;
    }
    total_bytes += text.size();
  }
  if (!model_) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  model_->AddAndRunPendingTask(
      base::BindOnce(&SessionWrapper::ScoreTokensInternal,
                     weak_ptr_factory_.GetWeakPtr(), texts,
                     std::move(callback)),
      weak_ptr_factory_.GetWeakPtr());
}

void SessionWrapper::GetProbabilitiesBlocking(
    const std::string& text,
    GetProbabilitiesBlockingCallback callback) {
  if (!model_) {
    std::move(callback).Run(std::vector<float>());
    return;
  }

  model_->AddAndRunPendingTask(
      base::BindOnce(&SessionWrapper::GetProbabilitiesBlockingInternal,
                     weak_ptr_factory_.GetWeakPtr(), text, std::move(callback)),
      weak_ptr_factory_.GetWeakPtr());
}

void SessionWrapper::Clone(mojo::PendingReceiver<mojom::Session> session) {
  if (!model_) {
    return;
  }

  // Snapshot `tool_validator_` synchronously so the clone inherits tool
  // declarations from preceding queued `Append()` calls, but not from any
  // `Append()` received after `Clone()`.
  model_->AddAndRunPendingTask(
      base::IgnoreArgs<base::OnceClosure>(base::BindOnce(
          &SessionWrapper::CloneInternal, weak_ptr_factory_.GetWeakPtr(),
          std::move(session), tool_validator_)),
      weak_ptr_factory_.GetWeakPtr());
}

void SessionWrapper::Hint(mojom::HintOptionsPtr options) {
  if (!model_) {
    return;
  }
  model_->AddAndRunPendingTask(
      base::BindOnce(&SessionWrapper::HintInternal,
                     weak_ptr_factory_.GetWeakPtr(), std::move(options)),
      weak_ptr_factory_.GetWeakPtr());
}

void SessionWrapper::AsrStream(
    mojom::AsrStreamOptionsPtr options,
    mojo::PendingReceiver<mojom::AsrStreamInput> stream,
    mojo::PendingRemote<mojom::AsrStreamResponder> response) {
  if (!model_) {
    return;
  }
  model_->AddAndRunPendingTask(
      base::BindOnce(&SessionWrapper::AsrStreamInternal,
                     weak_ptr_factory_.GetWeakPtr(), std::move(options),
                     std::move(stream), std::move(response)),
      weak_ptr_factory_.GetWeakPtr());
}

void SessionWrapper::CloneInternal(
    mojo::PendingReceiver<mojom::Session> session,
    ToolDeclarationValidator tool_validator) {
  if (!model_) {
    return;
  }

  model_->AddSession(std::move(session), session_->Clone(), priority_,
                     std::move(tool_validator));
}

void SessionWrapper::AsrStreamInternal(
    mojom::AsrStreamOptionsPtr options,
    mojo::PendingReceiver<mojom::AsrStreamInput> stream,
    mojo::PendingRemote<mojom::AsrStreamResponder> response,
    base::OnceClosure on_complete) {
  if (!model_) {
    return;
  }
  auto speech_stream_wrapper = std::make_unique<AsrStreamWrapper>(
      weak_ptr_factory_.GetWeakPtr(), std::move(stream));
  asr_session_ = std::move(speech_stream_wrapper);
  session_->AsrStream(std::move(options), std::move(response));
  std::move(on_complete).Run();
}

struct OnDeviceModelMojomImpl::PendingTask {
  base::WeakPtr<SessionWrapper> session;
  base::OnceClosure task;
  base::TimeTicks start = base::TimeTicks::Now();
};

OnDeviceModelMojomImpl::ReceiverContext::ReceiverContext() = default;
OnDeviceModelMojomImpl::ReceiverContext::ReceiverContext(ReceiverContext&&) =
    default;
OnDeviceModelMojomImpl::ReceiverContext&
OnDeviceModelMojomImpl::ReceiverContext::operator=(ReceiverContext&&) = default;
OnDeviceModelMojomImpl::ReceiverContext::~ReceiverContext() = default;

OnDeviceModelMojomImpl::OnDeviceModelMojomImpl(
    std::unique_ptr<BackendModel> model,
    mojo::PendingReceiver<mojom::OnDeviceModel> receiver,
    base::OnceCallback<void(base::WeakPtr<mojom::OnDeviceModel>)> on_delete)
    : model_(std::move(model)), on_delete_(std::move(on_delete)) {
  receivers_.Add(this, std::move(receiver), ReceiverContext());
  receivers_.set_disconnect_handler(
      base::BindRepeating(&OnDeviceModelMojomImpl::ModelDisconnected,
                          weak_ptr_factory_.GetWeakPtr()));
  RestartIdleTimer();
}

OnDeviceModelMojomImpl::~OnDeviceModelMojomImpl() = default;

void OnDeviceModelMojomImpl::AddAndRunPendingTask(
    base::OnceCallback<void(base::OnceClosure finish_callback)> task,
    base::WeakPtr<SessionWrapper> session) {
  TRACE_EVENT("optimization_guide",
              "OnDeviceModelMojomImpl::AddAndRunPendingTask");
  base::ScopedClosureRunner task_finished(base::BindPostTaskToCurrentDefault(
      base::BindOnce(&OnDeviceModelMojomImpl::TaskFinished,
                     weak_ptr_factory_.GetWeakPtr())));
  pending_tasks_.push_back(base::WrapUnique(new PendingTask{
      .session = session,
      .task = base::BindOnce(std::move(task),
                             base::BindOnce([](base::ScopedClosureRunner) {},
                                            std::move(task_finished))),
  }));
  RunTaskIfPossible();
}

void OnDeviceModelMojomImpl::StartSession(
    mojo::PendingReceiver<mojom::Session> session,
    mojom::SessionParamsPtr params) {
  TRACE_EVENT("optimization_guide", "OnDeviceModelMojomImpl::StartSession");
  // If the idle timer is active (no ongoing request), restart the timer.
  if (idle_timer_) {
    RestartIdleTimer();
  }
  const ReceiverContext& context = receivers_.current_context();
  AddSession(
      std::move(session),
      model_->CreateSession(context.adaptation.get(),
                            context.has_post_processor, std::move(params)),
      mojom::Priority::kForeground, ToolDeclarationValidator());
}

void OnDeviceModelMojomImpl::ClassifyTextSafety(
    const std::string& text,
    ClassifyTextSafetyCallback callback) {
  NOTREACHED();
}

void OnDeviceModelMojomImpl::DetectLanguage(const std::string& text,
                                            DetectLanguageCallback callback) {
  NOTREACHED();
}

void OnDeviceModelMojomImpl::LoadAdaptation(
    mojom::LoadAdaptationParamsPtr params,
    mojo::PendingReceiver<mojom::OnDeviceModel> model,
    LoadAdaptationCallback callback) {
  TRACE_EVENT("optimization_guide", "OnDeviceModelMojomImpl::LoadAdaptation");
  auto load_adaptation =
      base::BindOnce(&OnDeviceModelMojomImpl::LoadAdaptationInternal,
                     weak_ptr_factory_.GetWeakPtr(), std::move(params),
                     std::move(model), std::move(callback));
  AddAndRunPendingTask(
      base::IgnoreArgs<base::OnceClosure>(std::move(load_adaptation)),
      /*session=*/nullptr);
}

void OnDeviceModelMojomImpl::LoadPostProcessor(
    mojom::LoadPostProcessorParamsPtr params,
    mojo::PendingReceiver<mojom::OnDeviceModel> model,
    LoadPostProcessorCallback callback) {
  TRACE_EVENT("optimization_guide",
              "OnDeviceModelMojomImpl::LoadPostProcessor");
  auto load_post_processor =
      base::BindOnce(&OnDeviceModelMojomImpl::LoadPostProcessorInternal,
                     weak_ptr_factory_.GetWeakPtr(), std::move(params),
                     std::move(model), std::move(callback));
  AddAndRunPendingTask(
      base::IgnoreArgs<base::OnceClosure>(std::move(load_post_processor)),
      /*session=*/nullptr);
}

void OnDeviceModelMojomImpl::AddSession(
    mojo::PendingReceiver<mojom::Session> receiver,
    std::unique_ptr<BackendSession> session,
    mojom::Priority priority,
    ToolDeclarationValidator tool_validator) {
  TRACE_EVENT("optimization_guide", "OnDeviceModelMojomImpl::AddSession");
  auto current_session = std::make_unique<SessionWrapper>(
      weak_ptr_factory_.GetWeakPtr(), std::move(receiver), std::move(session),
      priority, std::move(tool_validator));
  SessionWrapper* current_session_ptr = current_session.get();
  sessions_.insert(std::move(current_session));
  current_session_ptr->receiver().set_disconnect_handler(
      base::BindOnce(&OnDeviceModelMojomImpl::SessionDisconnected,
                     base::Unretained(this), current_session_ptr));
}

void OnDeviceModelMojomImpl::SetForceQueueingForTesting(bool force_queueing) {
  force_queueing_for_testing_ = force_queueing;
  if (!force_queueing) {
    RunTaskIfPossible();
  }
}

void OnDeviceModelMojomImpl::RemoveSession(SessionWrapper* ptr) {
  SessionDisconnected(ptr);
}

void OnDeviceModelMojomImpl::SessionDisconnected(SessionWrapper* ptr) {
  TRACE_EVENT("optimization_guide",
              "OnDeviceModelMojomImpl::SessionDisconnected");
  auto it = sessions_.find(ptr);
  if (it != sessions_.end()) {
    sessions_.erase(it);
  }
}

void OnDeviceModelMojomImpl::ModelDisconnected() {
  TRACE_EVENT("optimization_guide",
              "OnDeviceModelMojomImpl::ModelDisconnected");
  if (receivers_.empty()) {
    std::move(on_delete_).Run(weak_ptr_factory_.GetWeakPtr());
  }
}

void OnDeviceModelMojomImpl::LoadAdaptationInternal(
    mojom::LoadAdaptationParamsPtr params,
    mojo::PendingReceiver<mojom::OnDeviceModel> model,
    LoadAdaptationCallback callback) {
  TRACE_EVENT("optimization_guide",
              "OnDeviceModelMojomImpl::LoadAdaptationInternal");
  ReceiverContext context;
  context.adaptation = model_->LoadAdaptation(std::move(params));
  receivers_.Add(this, std::move(model), std::move(context));
  std::move(callback).Run(mojom::LoadModelResult::kSuccess);
}

void OnDeviceModelMojomImpl::LoadPostProcessorInternal(
    mojom::LoadPostProcessorParamsPtr params,
    mojo::PendingReceiver<mojom::OnDeviceModel> model,
    LoadPostProcessorCallback callback) {
  TRACE_EVENT("optimization_guide",
              "OnDeviceModelMojomImpl::LoadPostProcessorInternal");
  mojom::LoadModelResult result = model_->LoadPostProcessor(std::move(params));
  if (result == mojom::LoadModelResult::kSuccess) {
    ReceiverContext context;
    context.has_post_processor = true;
    receivers_.Add(this, std::move(model), std::move(context));
  }
  std::move(callback).Run(result);
}

void OnDeviceModelMojomImpl::RunTaskIfPossible() {
  TRACE_EVENT("optimization_guide",
              "OnDeviceModelMojomImpl::RunTaskIfPossible");
  if (is_running_ || force_queueing_for_testing_) {
    return;
  }

  if (pending_tasks_.empty()) {
    // If the queue is empty, make sure the idle timer is running.
    RestartIdleTimer();
    return;
  }

  std::unique_ptr<PendingTask> pending_task;
  // First try to take any foreground tasks.
  for (auto it = pending_tasks_.begin(); it != pending_tasks_.end(); ++it) {
    SessionWrapper* session = (*it)->session.get();
    if (!session || session->IsForeground()) {
      pending_task = std::move(*it);
      pending_tasks_.erase(it);
      break;
    }
  }
  // If no foreground task is available, take what's left.
  const bool is_foreground = (pending_task != nullptr);
  if (!pending_task) {
    pending_task = std::move(pending_tasks_.front());
    pending_tasks_.pop_front();
  }

  base::UmaHistogramMediumTimes(
      base::StrCat({"OnDeviceModel.QueueTime.",
                    is_foreground ? "Foreground" : "Background"}),
      base::TimeTicks::Now() - pending_task->start);

  is_running_ = true;
  idle_timer_ = std::nullopt;
  std::move(pending_task->task).Run();
}

void OnDeviceModelMojomImpl::TaskFinished() {
  TRACE_EVENT("optimization_guide", "OnDeviceModelMojomImpl::TaskFinished");
  is_running_ = false;
  RunTaskIfPossible();
}

void OnDeviceModelMojomImpl::RestartIdleTimer() {
  TRACE_EVENT("optimization_guide", "OnDeviceModelMojomImpl::RestartIdleTimer");
  idle_timer_.emplace();
  idle_timer_->Start(FROM_HERE, kModelIdleTimeout.Get(),
                     base::BindOnce(&OnDeviceModelMojomImpl::OnIdleTimeout,
                                    base::Unretained(this)));
}

void OnDeviceModelMojomImpl::UpdateIdleTimer() {
  // Only restart if active to avoid accidentally re-enabling the timer while a
  // standard text task is running.
  if (idle_timer_) {
    RestartIdleTimer();
  }
}

void OnDeviceModelMojomImpl::OnIdleTimeout() {
  TRACE_EVENT("optimization_guide", "OnDeviceModelMojomImpl::OnIdleTimeout");
  for (auto& session : sessions_) {
    session->receiver().ResetWithReason(
        static_cast<uint32_t>(ModelDisconnectReason::kIdleShutdown),
        kIdleDisconnectReason);
  }
  sessions_.clear();
  receivers_.ClearWithReason(
      static_cast<uint32_t>(ModelDisconnectReason::kIdleShutdown),
      kIdleDisconnectReason);
  ModelDisconnected();
}

}  // namespace on_device_model
