// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/glic_invoke_task.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "base/barrier_closure.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/notreached.h"
#include "base/strings/escape.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/ui/actor_ui_state_manager.h"
#include "chrome/browser/enterprise/data_protection/data_protection_clipboard_utils.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/selection/selection_context.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/chrome_features.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/base_window.h"

namespace glic {

namespace {

// Based on URLToImageMarkup from clipboard_utilities.cc.
std::u16string GetImageMarkup(const GURL& src_url,
                              content::RenderFrameHost* rfh) {
  if (!src_url.is_valid()) {
    return u"";
  }
  std::u16string alt = u"";
  auto* contents = content::WebContents::FromRenderFrameHost(rfh);
  if (contents) {
    std::u16string title = base::EscapeForHTML(contents->GetTitle());
    if (!title.empty()) {
      alt = base::StrCat({u" alt=\"", title, u"\""});
    }
  }
  std::u16string spec = base::EscapeForHTML(base::UTF8ToUTF16(src_url.spec()));
  return base::StrCat({u"<img src=\"", spec, u"\"", alt, u"></img>"});
}

ui::ClipboardMetadata CreateClipboardMetadata(
    ui::ClipboardFormatType format_type,
    size_t size,
    bool is_drag_and_drop) {
  ui::ClipboardMetadata metadata;
  metadata.format_type = format_type;
  metadata.size = size;
  metadata.is_drag_and_drop = is_drag_and_drop;
  return metadata;
}

void ExtractThumbnailData(const GlicInvokeOptions& options,
                          std::vector<uint8_t>& thumbnail_data) {
  if (options.additional_context && options.additional_context->context) {
    for (const auto& part : options.additional_context->context->parts) {
      if (part->is_data() && part->get_data()->mime_type == "image/png") {
        const auto& buffer = part->get_data()->data;
        thumbnail_data = std::vector<uint8_t>(buffer.begin(), buffer.end());
        break;
      }
    }
  }
}

void ExtractTextData(const GlicInvokeOptions& options,
                     std::u16string& text_data) {
  if (options.additional_context && options.additional_context->context) {
    if (std::optional<std::u16string> text =
            ExtractSelectedText(*options.additional_context->context)) {
      text_data = *std::move(text);
    }
  }
}

content::BrowserContext* GetBrowserContext(
    content::GlobalRenderFrameHostId rfh_id) {
  auto* rfh = content::RenderFrameHost::FromID(rfh_id);
  return rfh ? rfh->GetBrowserContext() : nullptr;
}

}  // namespace

bool IsUserActionPanel(ClientLoadErrorReason reason) {
  return reason == ClientLoadErrorReason::kSignIn ||
         reason == ClientLoadErrorReason::kProviderSwitchNotice ||
         reason == ClientLoadErrorReason::kAssistantChoicePrompt;
}

SequentialTaskGroup::SequentialTaskGroup() = default;
SequentialTaskGroup::SequentialTaskGroup(
    std::vector<std::unique_ptr<GlicInvokeTask>> tasks,
    base::RepeatingCallback<void(std::optional<GlicTaskType>, base::TimeDelta)>
        telemetry_cb)
    : tasks_(std::move(tasks)), telemetry_cb_(std::move(telemetry_cb)) {}
SequentialTaskGroup::~SequentialTaskGroup() = default;

void SequentialTaskGroup::Start(base::OnceClosure done_callback) {
  CHECK_EQ(next_task_index_, 0u);
  done_callback_ = std::move(done_callback);
  RunNextTask();
}

void SequentialTaskGroup::NotifySequenceCompleted(bool success) {
  for (auto& task : tasks_) {
    task->OnSequenceCompleted(success);
  }
}

std::optional<GlicTaskType> SequentialTaskGroup::GetLastActiveTaskType() const {
  if (!last_active_task_index_.has_value()) {
    return std::nullopt;
  }
  return tasks_[*last_active_task_index_]->GetType();
}

void SequentialTaskGroup::RunNextTask() {
  if (last_active_task_index_.has_value() && telemetry_cb_) {
    base::TimeDelta duration =
        base::TimeTicks::Now() - current_task_start_time_;
    telemetry_cb_.Run(tasks_[*last_active_task_index_]->GetType(), duration);
  }

  while (next_task_index_ < tasks_.size() &&
         !tasks_[next_task_index_]->ShouldRun()) {
    ++next_task_index_;
  }

  if (next_task_index_ >= tasks_.size()) {
    std::move(done_callback_).Run();
    return;
  }
  current_task_start_time_ = base::TimeTicks::Now();
  last_active_task_index_ = next_task_index_++;
  tasks_[*last_active_task_index_]->Start(base::BindOnce(
      &SequentialTaskGroup::RunNextTask, weak_ptr_factory_.GetWeakPtr()));
}

ParallelTaskGroup::ParallelTaskGroup() = default;
ParallelTaskGroup::ParallelTaskGroup(
    std::vector<std::unique_ptr<GlicInvokeTask>> tasks)
    : tasks_(std::move(tasks)) {}
ParallelTaskGroup::~ParallelTaskGroup() = default;

void ParallelTaskGroup::Start(base::OnceClosure done_callback) {
  if (tasks_.empty()) {
    std::move(done_callback).Run();
    return;
  }
  base::RepeatingClosure barrier =
      base::BarrierClosure(tasks_.size(), std::move(done_callback));
  for (auto& task : tasks_) {
    task->Start(barrier);
  }
}

WaitForNavigationTask::WaitForNavigationTask(
    content::WebContents* web_contents) {
  Observe(web_contents);
}

WaitForNavigationTask::~WaitForNavigationTask() = default;

void WaitForNavigationTask::Start(base::OnceClosure done_callback) {
  if (!web_contents() ||
      !web_contents()->HasUncommittedNavigationInPrimaryMainFrame()) {
    std::move(done_callback).Run();
    return;
  }
  done_callback_ = std::move(done_callback);
}

void WaitForNavigationTask::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      !navigation_handle->HasCommitted()) {
    return;
  }
  Observe(nullptr);
  if (done_callback_) {
    std::move(done_callback_).Run();
  }
}

SetTabPendingActuationTask::SetTabPendingActuationTask(
    Profile* profile,
    tabs::TabHandle tab_handle)
    : profile_(profile), tab_handle_(tab_handle) {}

SetTabPendingActuationTask::~SetTabPendingActuationTask() = default;

void SetTabPendingActuationTask::Start(base::OnceClosure done_callback) {
  if (auto* ui_state_manager = actor::ui::ActorUiStateManager::Get(profile_)) {
    ui_state_manager->SetTabPendingActuation(tab_handle_);
  }
  std::move(done_callback).Run();
}

void SetTabPendingActuationTask::OnSequenceCompleted(bool success) {
  if (auto* ui_state_manager = actor::ui::ActorUiStateManager::Get(profile_)) {
    ui_state_manager->ClearTabPendingActuation(tab_handle_);
  }
}

ShowInstanceTask::ShowInstanceTask(
    GlicInstanceImpl& instance,
    ShowOptions options,
    bool activate_surface,
    base::OnceCallback<void(ShowInstanceResult)> on_shown,
    base::OnceCallback<void(GlicInvokeError)> error_callback)
    : instance_(instance),
      options_(std::move(options)),
      activate_surface_(activate_surface),
      on_shown_(std::move(on_shown)),
      error_callback_(std::move(error_callback)) {}

ShowInstanceTask::~ShowInstanceTask() = default;

void ShowInstanceTask::Start(base::OnceClosure done_callback) {
  base::WeakPtr<GlicInstanceImpl> weak_instance = instance_->GetWeakPtr();
  base::WeakPtr<ShowInstanceTask> weak_this = weak_ptr_factory_.GetWeakPtr();
  if (activate_surface_ && options_) {
    if (auto* side_panel_options =
            std::get_if<SidePanelShowOptions>(&options_->embedder_options)) {
      // Keep `options_` owned by `this` during activation so that if
      // `ActivateTab()` or `window->Activate()` synchronously closes the tab,
      // `~GlicInvokeHandler()` -> `~ShowInstanceTask()` destroys
      // `SidePanelShowOptions::tab` (`raw_ref`) before `~TabInterface()`.
      const tabs::TabHandle tab_handle = side_panel_options->tab->GetHandle();
      // Suppress automatic activation (`OnBrowserActivated` /
      // `OnBoundTabActivated`) so switching to a backgrounded side panel does
      // not synchronously hijack `Show()` with `kReshowInactive` or schedule an
      // async focus-stealing reshow.
      base::ScopedClosureRunner automatic_activation_suppression =
          instance_->SuppressAutomaticActivation();
      if (BrowserWindowInterface* target_browser =
              side_panel_options->tab->GetBrowserWindowInterface()) {
        if (!side_panel_options->tab->IsActivated()) {
          if (auto* tab_list = TabListInterface::From(target_browser)) {
            tab_list->ActivateTab(tab_handle);
          }
          if (!weak_this) {
            return;
          }
        }
        // Re-fetch after ActivateTab() in case tab/window state changed.
        if (tabs::TabInterface* live_tab = tab_handle.Get()) {
          if (BrowserWindowInterface* live_browser =
                  live_tab->GetBrowserWindowInterface()) {
            if (auto* window = live_browser->GetWindow()) {
              window->Activate();
            }
          }
        }
      }
      if (!weak_this || !weak_instance) {
        return;
      }
      if (!tab_handle.Get()) {
        options_.reset();
        if (error_callback_) {
          std::move(error_callback_).Run(GlicInvokeError::kTabClosed);
        }
        return;
      }
    }
  }
  auto on_shown = std::move(on_shown_);
  GlicInstanceImpl::ShowResult show_result;
  if (auto options = std::exchange(options_, std::nullopt)) {
    // Move `options_` and `on_shown_` out before `ShowWithResult()`, as
    // `ShowWithResult()` can synchronously close the embedder and
    // cancel/destroy the owning `GlicInvokeHandler` (and `this`).
    show_result = weak_instance->ShowWithResult(std::move(*options));
  }
  if (on_shown) {
    std::move(on_shown).Run(ShowInstanceResult{
        .panel_opened = weak_instance && weak_instance->IsShowing(),
        .turn_id_delivered = show_result.turn_id_delivered,
    });
  }
  std::move(done_callback).Run();
}

SetupHiddenPanelTask::SetupHiddenPanelTask(GlicInstanceImpl& instance,
                                           tabs::TabHandle tab_handle)
    : instance_(instance), tab_handle_(tab_handle) {}

SetupHiddenPanelTask::~SetupHiddenPanelTask() = default;

void SetupHiddenPanelTask::Start(base::OnceClosure done_callback) {
  instance_->SuppressShowOnNextTabAddedToTask(true);
  if (tabs::TabInterface* tab = tab_handle_.Get()) {
    instance_->BindTabWithoutShowing(tab, GlicPinTrigger::kActuation,
                                     /*pin_on_bind=*/true);
  }
  std::move(done_callback).Run();
}

MaybeInitializeHiddenClientTask::MaybeInitializeHiddenClientTask(
    GlicInstanceImpl* instance,
    mojom::InvocationSource invocation_source,
    mojom::FreOverride fre_override,
    std::optional<std::string> turn_id,
    base::OnceClosure on_turn_id_delivered)
    : instance_(instance),
      invocation_source_(invocation_source),
      fre_override_(fre_override),
      turn_id_(std::move(turn_id)),
      on_turn_id_delivered_(std::move(on_turn_id_delivered)) {}

MaybeInitializeHiddenClientTask::~MaybeInitializeHiddenClientTask() = default;

// This task has no effect if the instance is not hidden.
void MaybeInitializeHiddenClientTask::Start(base::OnceClosure done_callback) {
  if (!instance_->HasActiveEmbedder()) {
    auto on_turn_id_delivered = std::move(on_turn_id_delivered_);
    const bool turn_id_delivered = instance_->MaybeInitializeHiddenClient(
        invocation_source_, fre_override_, std::move(turn_id_));
    if (turn_id_delivered && on_turn_id_delivered) {
      std::move(on_turn_id_delivered).Run();
    }
    instance_->host().SetWebContentsVisibilityOverride(
        content::Visibility::VISIBLE);
    forced_shown_ = true;
    instance_->SetHiddenInitializing(true);
  }
  std::move(done_callback).Run();
}

void MaybeInitializeHiddenClientTask::OnSequenceCompleted(bool success) {
  if (forced_shown_) {
    instance_->host().SetWebContentsVisibilityOverride(std::nullopt);
    instance_->SetHiddenInitializing(false);
  }
}

WaitForClientConnectedTask::WaitForClientConnectedTask(Host& host)
    : host_(host) {
  observation_.Observe(&*host_);
}

WaitForClientConnectedTask::~WaitForClientConnectedTask() = default;

void WaitForClientConnectedTask::Start(base::OnceClosure done_callback) {
  if (host_->IsWebClientConnected()) {
    std::move(done_callback).Run();
    return;
  }
  done_callback_ = std::move(done_callback);
}

void WaitForClientConnectedTask::WebClientConnected() {
  observation_.Reset();
  if (done_callback_) {
    std::move(done_callback_).Run();
  }
}

WaitForClientReadyTask::WaitForClientReadyTask(
    Host& host,
    ClientReadyRequirement client_ready_requirement,
    base::OnceCallback<void(GlicInvokeError)> error_callback)
    : host_(host),
      client_ready_requirement_(client_ready_requirement),
      error_callback_(std::move(error_callback)) {}

WaitForClientReadyTask::~WaitForClientReadyTask() = default;

void WaitForClientReadyTask::Start(base::OnceClosure done_callback) {
  done_callback_ = std::move(done_callback);
  // TODO(b/573171097): Have Invoke send an explicit load request to the
  // instance/host that is guaranteed to resolve, rather than triggering load
  // and waiting for load separately.
  if (!host_->IsAwake()) {
    CheckState(ClientLoadState::kError);
    return;
  }
  observation_.Observe(&*host_);
  CheckState(host_->client_load_state());
}

void WaitForClientReadyTask::ClientLoadErrorOccurred(
    const ClientLoadError& error) {
  // E.g. the user's assistant choice needs a relaunch: the error reason becomes
  // `kPendingProviderChange` but the client load state stays `kError`.
  CheckState(host_->client_load_state());
}

void WaitForClientReadyTask::ClientLoadStateChanged(ClientLoadState state) {
  CheckState(state);
}

void WaitForClientReadyTask::CheckState(ClientLoadState state) {
  if (!done_callback_) {
    return;
  }

  switch (state) {
    case ClientLoadState::kReady:
      observation_.Reset();
      std::move(done_callback_).Run();
      break;

    case ClientLoadState::kError:
      if (host_->instance().IsShowing()) {
        const std::optional<ClientLoadErrorReason> reason =
            host_->client_load_error_reason();
        if (reason.has_value() && IsUserActionPanel(*reason)) {
          // The client is waiting for the user on a visible sign-in panel,
          // provider switch notice, or assistant choice prompt, not broken.
          // See ClientReadyRequirement.
          if (client_ready_requirement_ ==
              ClientReadyRequirement::kClientRequired) {
            break;
          }
          observation_.Reset();
          std::move(done_callback_).Run();
          break;
        }
        if (reason == ClientLoadErrorReason::kPendingProviderChange &&
            client_ready_requirement_ == ClientReadyRequirement::kShowOnly) {
          // The panel is showing the relaunch-required notice for a pending
          // provider change, which is what a show-only invocation should show.
          // Invocations that need the client (`kClientRequired`) fall through
          // and fail fast since the change requires a relaunch.
          observation_.Reset();
          std::move(done_callback_).Run();
          break;
        }
      }
      observation_.Reset();
      if (error_callback_) {
        std::move(error_callback_).Run(GlicInvokeError::kClientLoadError);
      }
      break;

    case ClientLoadState::kLoading:
      // Loading in progress, continue waiting.
      break;
  }
}

PostCallbackTask::PostCallbackTask(base::OnceClosure callback)
    : PostCallbackTask(std::move(callback), {}) {}

PostCallbackTask::PostCallbackTask(base::OnceClosure callback,
                                   base::OnceCallback<bool()> should_post)
    : callback_(std::move(callback)), should_post_(std::move(should_post)) {}

PostCallbackTask::~PostCallbackTask() = default;

void PostCallbackTask::Start(base::OnceClosure done_callback) {
  if (callback_ && (!should_post_ || std::move(should_post_).Run())) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, std::move(callback_));
  }
  std::move(done_callback).Run();
}

StabilizationTask::StabilizationTask(content::WebContents* web_contents) {
  Observe(web_contents);
}

StabilizationTask::~StabilizationTask() = default;

void StabilizationTask::Start(base::OnceClosure done_callback) {
  done_callback_ = std::move(done_callback);
  stabilization_timer_.Start(
      FROM_HERE, base::Milliseconds(300),
      base::BindOnce(&StabilizationTask::OnStabilized, base::Unretained(this)));
}

void StabilizationTask::PrimaryMainFrameWasResized(bool width_changed) {
  if (stabilization_timer_.IsRunning()) {
    stabilization_timer_.Reset();
  }
}

void StabilizationTask::OnStabilized() {
  Observe(nullptr);
  std::move(done_callback_).Run();
}

WaitForFreCompletionTask::WaitForFreCompletionTask(::Profile* profile)
    : profile_(profile) {}

WaitForFreCompletionTask::~WaitForFreCompletionTask() = default;

void WaitForFreCompletionTask::Start(base::OnceClosure done_callback) {
  done_callback_ = std::move(done_callback);
  if (GlicEnabling::HasConsentedForProfile(profile_)) {
    std::move(done_callback_).Run();
    return;
  }

  subscription_ = GlicKeyedService::Get(profile_)
                      ->enabling()
                      .RegisterProfileReadyStateChanged(base::BindRepeating(
                          &WaitForFreCompletionTask::OnProfileReadyStateChanged,
                          base::Unretained(this)));
}

void WaitForFreCompletionTask::OnProfileReadyStateChanged() {
  if (GlicEnabling::HasConsentedForProfile(profile_)) {
    subscription_ = {};
    std::move(done_callback_).Run();
  }
}

SendToClientTask::SendToClientTask(
    GlicInstanceImpl* instance,
    mojom::InvokeOptionsPtr mojo_options,
    std::optional<InvokeWithAutoSubmitPasskey> auto_submit_passkey,
    base::RepeatingCallback<bool()> should_run,
    PrepareOptionsCallback prepare_options)
    : instance_(instance),
      mojo_options_(std::move(mojo_options)),
      auto_submit_passkey_(std::move(auto_submit_passkey)),
      should_run_(std::move(should_run)),
      prepare_options_(std::move(prepare_options)) {}

SendToClientTask::~SendToClientTask() = default;

bool SendToClientTask::ShouldRun() const {
  return !should_run_ || should_run_.Run();
}

void SendToClientTask::Start(base::OnceClosure done_callback) {
  mojom::InvokeOptionsPtr options = std::move(mojo_options_);
  if (prepare_options_) {
    options = std::move(prepare_options_).Run(std::move(options));
  }
  CHECK(options);

  done_callback_ = std::move(done_callback);

  if (auto_submit_passkey_) {
    instance_->host().InvokeWithAutoSubmit(
        *auto_submit_passkey_, std::move(options),
        base::BindOnce(&SendToClientTask::OnAck,
                       weak_ptr_factory_.GetWeakPtr()));
  } else {
    instance_->host().Invoke(std::move(options),
                             base::BindOnce(&SendToClientTask::OnAck,
                                            weak_ptr_factory_.GetWeakPtr()));
  }
}

void SendToClientTask::OnAck() {
  std::move(done_callback_).Run();
}

// TODO(b/505088942): Add more robust error handling.
WaitForActuationTask::WaitForActuationTask(
    GlicInstanceImpl* instance,
    base::TimeDelta start_timeout,
    base::OnceCallback<void(GlicInvokeError)> error_callback)
    : instance_(instance),
      start_timeout_(start_timeout),
      error_callback_(std::move(error_callback)) {
  GlicActorTaskManager* task_manager = instance_->GetActorTaskManager();
  if (task_manager) {
    if (task_manager->IsActuating()) {
      did_start_ = true;
    }
    subscription_ =
        task_manager->AddActuatingChangedCallback(base::BindRepeating(
            &WaitForActuationTask::OnActuatingChanged, base::Unretained(this)));
  }
}

WaitForActuationTask::~WaitForActuationTask() = default;

void WaitForActuationTask::Start(base::OnceClosure done_callback) {
  done_callback_ = std::move(done_callback);

  GlicActorTaskManager* task_manager = instance_->GetActorTaskManager();
  if (!task_manager) {
    std::move(error_callback_).Run(GlicInvokeError::kInvalidConfiguration);
    return;
  }

  task_started_ = true;
  Update();
}

void WaitForActuationTask::OnActuatingChanged(bool actuating) {
  did_start_ = did_start_ || actuating;
  did_finish_ = did_start_ && !actuating;
  Update();
}

void WaitForActuationTask::Update() {
  if (!task_started_) {
    return;
  }

  if (did_finish_ && done_callback_) {
    timer_.Stop();
    subscription_ = {};  // Stop listening
    std::move(done_callback_).Run();
    return;
  }

  // Not done yet.
  if (!did_start_) {
    if (!timer_.IsRunning()) {
      timer_.Start(FROM_HERE, start_timeout_,
                   base::BindOnce(&WaitForActuationTask::OnTimeout,
                                  base::Unretained(this)));
    }
  } else {
    // Actuation started, stop the initial timeout timer if it was running.
    timer_.Stop();
  }
}

void WaitForActuationTask::OnTimeout() {
  timer_.Stop();
  subscription_ = {};
  std::move(error_callback_).Run(GlicInvokeError::kTimeout);
}

ClipboardPolicyTask::ClipboardPolicyTask(
    GlicInstanceImpl* instance,
    const GlicInvokeOptions& options,
    base::OnceCallback<void(GlicInvokeError)> error_callback)
    : instance_(instance), error_callback_(std::move(error_callback)) {
  if (options.RequiresPromptClipboardPolicyCheck()) {
    source_rfh_id_ = options.prompt_policy->source_rfh_id;
    text_data_ = base::UTF8ToUTF16(base::JoinString(options.prompts, "\n"));
    return;
  }
  if (!options.additional_context.has_value() ||
      !options.additional_context->source_rfh_id) {
    return;
  }
  source_rfh_id_ = options.additional_context->source_rfh_id;
  ExtractThumbnailData(options, thumbnail_data_);
  ExtractTextData(options, text_data_);
  src_url_ = GURL(options.additional_context->context->name.value_or(""));
  is_drag_and_drop_ =
      (options.GetInvocationSource() == mojom::InvocationSource::kWebDragDrop);
  auto* source_rfh = content::RenderFrameHost::FromID(source_rfh_id_);
  if (source_rfh) {
    image_markup_ = GetImageMarkup(src_url_, source_rfh);
  }
}

ClipboardPolicyTask::~ClipboardPolicyTask() = default;

bool ClipboardPolicyTask::TryCreateClipboardData(
    content::ClipboardPasteData& data,
    ui::ClipboardMetadata& metadata) {
  // Having both is invalid because ClipboardMetadata only supports one format.
  if (!thumbnail_data_.empty() && !text_data_.empty()) {
    std::move(error_callback_).Run(GlicInvokeError::kInvalidConfiguration);
    return false;
  }

  if (thumbnail_data_.empty() && text_data_.empty()) {
    std::move(error_callback_)
        .Run(GlicInvokeError::kAdditionalContextNoClipboardMetadata);
    return false;
  }

  ui::ClipboardFormatType format_type = ui::ClipboardFormatType::PngType();
  size_t data_size = thumbnail_data_.size();
  if (!text_data_.empty()) {
    format_type = ui::ClipboardFormatType::PlainTextType();
    data_size = text_data_.size() * sizeof(char16_t);
  }

  metadata = CreateClipboardMetadata(format_type, data_size, is_drag_and_drop_);
  data.png = thumbnail_data_;
  data.text = text_data_;
  data.html = image_markup_;
  return true;
}

CopyPolicyTask::CopyPolicyTask(
    GlicInstanceImpl* instance,
    const GlicInvokeOptions& options,
    base::OnceCallback<void(GlicInvokeError)> error_callback)
    : ClipboardPolicyTask(instance, options, std::move(error_callback)) {}

CopyPolicyTask::~CopyPolicyTask() = default;

void CopyPolicyTask::Start(base::OnceClosure done_callback) {
  done_callback_ = std::move(done_callback);

  if (!source_rfh_id_) {
    std::move(error_callback_)
        .Run(GlicInvokeError::kAdditionalContextNoSourceFrame);
    return;
  }

  auto* source_rfh = content::RenderFrameHost::FromID(source_rfh_id_);
  if (!source_rfh) {
    std::move(error_callback_)
        .Run(GlicInvokeError::kAdditionalContextNoSourceFrame);
    return;
  }

  content::ClipboardEndpoint source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(
          source_rfh->GetMainFrame()->GetLastCommittedURL(),
          {.off_the_record =
               source_rfh->GetBrowserContext()->IsOffTheRecord()}),
      base::BindRepeating(
          [](content::GlobalRenderFrameHostId rfh_id)
              -> content::BrowserContext* {
            auto* rfh = content::RenderFrameHost::FromID(rfh_id);
            return rfh ? rfh->GetBrowserContext() : nullptr;
          },
          source_rfh->GetGlobalId()),
      *source_rfh);

  content::ClipboardPasteData data;
  ui::ClipboardMetadata metadata;
  if (!TryCreateClipboardData(data, metadata)) {
    return;
  }

  enterprise_data_protection::IsClipboardCopyAllowedByPolicy(
      source, metadata, data,
      base::BindOnce(&CopyPolicyTask::OnCopyPolicyCheckComplete,
                     weak_ptr_factory_.GetWeakPtr()));
}

void CopyPolicyTask::OnCopyPolicyCheckComplete(
    const ui::ClipboardFormatType& data_type,
    const content::ClipboardPasteData& data,
    std::optional<std::u16string> replacement_data) {
  if (replacement_data.has_value() || data.empty()) {
    std::move(error_callback_)
        .Run(GlicInvokeError::kAdditionalContextFailedCopyPolicy);
    return;
  }

  std::move(done_callback_).Run();
}

PastePolicyTask::PastePolicyTask(
    GlicInstanceImpl* instance,
    const GlicInvokeOptions& options,
    base::OnceCallback<void(GlicInvokeError)> error_callback)
    : ClipboardPolicyTask(instance, options, std::move(error_callback)) {
  if (!source_rfh_id_) {
    return;
  }
  auto* source_rfh = content::RenderFrameHost::FromID(source_rfh_id_);
  if (!source_rfh) {
    return;
  }

  content::ClipboardEndpoint source = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(
          source_rfh->GetMainFrame()->GetLastCommittedURL(),
          {.off_the_record =
               source_rfh->GetBrowserContext()->IsOffTheRecord()}),
      base::BindRepeating(&GetBrowserContext, source_rfh->GetGlobalId()),
      *source_rfh);

  cached_source_ = enterprise_data_protection::CacheFullPasteSource(source);
}

PastePolicyTask::~PastePolicyTask() = default;

void PastePolicyTask::Start(base::OnceClosure done_callback) {
  done_callback_ = std::move(done_callback);

  if (!cached_source_.has_value()) {
    std::move(error_callback_)
        .Run(GlicInvokeError::kAdditionalContextNoSourceFrame);
    return;
  }

  content::ClipboardPasteData data;
  ui::ClipboardMetadata metadata;
  if (!TryCreateClipboardData(data, metadata)) {
    return;
  }

  auto* host = &instance_->host();
  auto* glic_rfh = host->GetGuestMainFrame();
  if (!glic_rfh) {
    std::move(error_callback_)
        .Run(GlicInvokeError::kAdditionalContextNoClientFrame);
    return;
  }

  content::ClipboardEndpoint destination = content::ClipboardEndpoint::ForFrame(
      ui::DataTransferEndpoint(
          glic_rfh->GetLastCommittedURL(),
          {.off_the_record = glic_rfh->GetBrowserContext()->IsOffTheRecord()}),
      base::BindRepeating(&GetBrowserContext, glic_rfh->GetGlobalId()),
      *glic_rfh);

  enterprise_data_protection::PasteIfAllowedByPolicy(
      cached_source_.value(), destination, metadata, std::move(data),
      base::BindOnce(&PastePolicyTask::OnPastePolicyCheckComplete,
                     weak_ptr_factory_.GetWeakPtr()));
}

void PastePolicyTask::OnPastePolicyCheckComplete(
    std::optional<content::ClipboardPasteData> data) {
  if (!data || (!thumbnail_data_.empty() && data->png.empty()) ||
      (!text_data_.empty() && data->text.empty())) {
    // Policy denied or error.
    std::move(error_callback_)
        .Run(GlicInvokeError::kAdditionalContextFailedPastePolicy);
    return;
  }
  std::move(done_callback_).Run();
}

bool GlicInvokeTask::ShouldRun() const {
  return true;
}

std::optional<GlicTaskType> GlicInvokeTask::GetType() const {
  return std::nullopt;
}

std::optional<GlicTaskType> SequentialTaskGroup::GetType() const {
  return GlicTaskType::kSequentialTaskGroup;
}

std::optional<GlicTaskType> ParallelTaskGroup::GetType() const {
  return GlicTaskType::kParallelTaskGroup;
}

std::optional<GlicTaskType> WaitForNavigationTask::GetType() const {
  return GlicTaskType::kWaitForNavigation;
}

std::optional<GlicTaskType> SetTabPendingActuationTask::GetType() const {
  return GlicTaskType::kSetTabPendingActuation;
}

std::optional<GlicTaskType> ShowInstanceTask::GetType() const {
  return GlicTaskType::kShowInstance;
}

std::optional<GlicTaskType> SetupHiddenPanelTask::GetType() const {
  return GlicTaskType::kSetupHiddenPanel;
}

std::optional<GlicTaskType> MaybeInitializeHiddenClientTask::GetType() const {
  return GlicTaskType::kMaybeInitializeHiddenClient;
}

std::optional<GlicTaskType> WaitForClientConnectedTask::GetType() const {
  return GlicTaskType::kWaitForClientConnected;
}

std::optional<GlicTaskType> PostCallbackTask::GetType() const {
  return GlicTaskType::kPostCallback;
}

std::optional<GlicTaskType> StabilizationTask::GetType() const {
  return GlicTaskType::kStabilization;
}

std::optional<GlicTaskType> WaitForFreCompletionTask::GetType() const {
  return GlicTaskType::kWaitForFreCompletion;
}

std::optional<GlicTaskType> SendToClientTask::GetType() const {
  return GlicTaskType::kSendToClient;
}

std::optional<GlicTaskType> WaitForActuationTask::GetType() const {
  return GlicTaskType::kWaitForActuation;
}

std::optional<GlicTaskType> CopyPolicyTask::GetType() const {
  return GlicTaskType::kCopyPolicy;
}

std::optional<GlicTaskType> PastePolicyTask::GetType() const {
  return GlicTaskType::kPastePolicy;
}

std::optional<GlicTaskType> WaitForClientReadyTask::GetType() const {
  return GlicTaskType::kWaitForClientReady;
}

// LINT.IfChange(GlicTaskTypeToDiagnosticString)
std::string_view GlicTaskTypeToDiagnosticString(GlicTaskType task_type) {
  switch (task_type) {
    case GlicTaskType::kUnknown:
      return "UNKNOWN";
    case GlicTaskType::kSequentialTaskGroup:
      return "SEQUENTIAL_TASK_GROUP";
    case GlicTaskType::kParallelTaskGroup:
      return "PARALLEL_TASK_GROUP";
    case GlicTaskType::kWaitForNavigation:
      return "WAIT_FOR_NAVIGATION";
    case GlicTaskType::kSetTabPendingActuation:
      return "SET_TAB_PENDING_ACTUATION";
    case GlicTaskType::kShowInstance:
      return "SHOW_INSTANCE";
    case GlicTaskType::kSetupHiddenPanel:
      return "SETUP_HIDDEN_PANEL";
    case GlicTaskType::kMaybeInitializeHiddenClient:
      return "MAYBE_INITIALIZE_HIDDEN_CLIENT";
    case GlicTaskType::kWaitForClientConnected:
      return "WAIT_FOR_CLIENT_CONNECTED";
    case GlicTaskType::kPostCallback:
      return "POST_CALLBACK";
    case GlicTaskType::kStabilization:
      return "STABILIZATION";
    case GlicTaskType::kWaitForFreCompletion:
      return "WAIT_FOR_FRE_COMPLETION";
    case GlicTaskType::kSendToClient:
      return "SEND_TO_CLIENT";
    case GlicTaskType::kWaitForActuation:
      return "WAIT_FOR_ACTUATION";
    case GlicTaskType::kClipboardPolicy:
      return "CLIPBOARD_POLICY";
    case GlicTaskType::kCopyPolicy:
      return "COPY_POLICY";
    case GlicTaskType::kPastePolicy:
      return "PASTE_POLICY";
    case GlicTaskType::kWaitForClientReady:
      return "WAIT_FOR_CLIENT_READY";
  }
  NOTREACHED();
}
// LINT.ThenChange(//chrome/browser/glic/service/glic_invoke_task.h:GlicTaskType)

}  // namespace glic
