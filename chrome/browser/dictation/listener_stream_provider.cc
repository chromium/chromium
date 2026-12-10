// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/dictation/listener_stream_provider.h"

#include <algorithm>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

#include "base/check.h"
#include "base/dcheck_is_on.h"
#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/state_transitions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/dictation/dictation_context_fetcher.h"
#include "chrome/browser/dictation/dictation_keyed_service.h"
#include "chrome/browser/dictation/features.h"
#include "chrome/browser/dictation/logging.h"
#include "chrome/browser/dictation/metrics.h"
#include "chrome/browser/dictation/stream_provider_delegate.h"
#include "chrome/browser/dictation/target.h"
#include "chrome/common/extensions/api/dictation_private.h"
#include "chrome/common/extensions/extension_constants.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "content/public/browser/browser_context.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/mojom/api_permission_id.mojom.h"
#include "extensions/common/permissions/permissions_data.h"

namespace dictation {

namespace {

extensions::api::dictation_private::DictationContext ConvertToApiContext(
    DictationContext result) {
  extensions::api::dictation_private::DictationContext api_context;
  if (result.annotated_page_content.has_value()) {
    std::vector<uint8_t> proto_data(
        result.annotated_page_content->ByteSizeLong());
    if (!proto_data.empty()) {
      result.annotated_page_content->SerializeToArray(proto_data.data(),
                                                      proto_data.size());
    }
    api_context.annotated_page_content = std::move(proto_data);
  }

  api_context.inner_text = std::move(result.inner_text);
  api_context.editable_content = std::move(result.editable_content);
  return api_context;
}

std::optional<std::string> GetSecondaryRoutingKey() {
  std::string secondary_routing_key;
  base::TrimWhitespaceASCII(kSecondaryRoutingKey.Get(), base::TRIM_ALL,
                            &secondary_routing_key);
  if (secondary_routing_key.empty()) {
    return std::nullopt;
  }
  return secondary_routing_key;
}

const char* ToString(StreamProvider::StreamState state) {
  switch (state) {
    case StreamProvider::StreamState::kInitializing:
      return "kInitializing";
    case StreamProvider::StreamState::kFailed:
      return "kFailed";
    case StreamProvider::StreamState::kTranscribing:
      return "kTranscribing";
    case StreamProvider::StreamState::kComplete:
      return "kComplete";
  }
}

std::ostream& operator<<(std::ostream& out, StreamProvider::StreamState state) {
  return out << ToString(state);
}

void DCheckStreamStateTransition(StreamProvider::StreamState old_state,
                                 StreamProvider::StreamState new_state) {
#if DCHECK_IS_ON()
  using enum StreamProvider::StreamState;
  static const base::NoDestructor<
      base::StateTransitions<StreamProvider::StreamState>>
      kTransitions(base::StateTransitions<StreamProvider::StreamState>({
          // The extension may redundantly report kInitializing when it starts
          // a stream.
          {kInitializing, {kInitializing, kTranscribing, kFailed, kComplete}},
          {kTranscribing, {kFailed, kComplete}},
          {kFailed, {}},
          {kComplete, {}},
      }));
  DCHECK(kTransitions->IsTransitionValid(old_state, new_state))
      << "Invalid transition: " << ToString(old_state) << " -> "
      << ToString(new_state);
#endif  // DCHECK_IS_ON()
}

// Returns the ID of the extension that should receive dictationPrivate events.
// Since the stream is stateful, only one dictation implementation can handle a
// stream. If any enabled extension other than the Dictation Connector component
// extension has access to the dictationPrivate API, returns that extension's
// ID. Otherwise returns the component extension's ID.
extensions::ExtensionId GetTargetExtensionId(
    content::BrowserContext* browser_context) {
  CHECK(browser_context);
  const extensions::ExtensionRegistry* registry =
      extensions::ExtensionRegistry::Get(browser_context);
  CHECK(registry);

  std::vector<extensions::ExtensionId> candidates;
  for (const auto& extension : registry->enabled_extensions()) {
    if (extension->id() != extension_misc::kDictationConnectorExtensionId &&
        extension->permissions_data()->HasAPIPermission(
            extensions::mojom::APIPermissionID::kDictationPrivate)) {
      candidates.push_back(extension->id());
    }
  }

  if (candidates.empty()) {
    return extension_misc::kDictationConnectorExtensionId;
  }

  if (candidates.size() == 1) {
    VT_LOG(browser_context) << "Dictation test implementation found";
    return candidates.front();
  }

  // It is unlikely that multiple test implementations would be installed, but
  // if there are, select one deterministically by extension ID.
  const extensions::ExtensionId& selected =
      *std::ranges::min_element(candidates);
  VT_LOG(browser_context)
      << "Multiple dictation test implementations found; selecting "
      << selected;
  return selected;
}

}  // namespace

ListenerStreamProvider::ListenerStreamProvider(
    content::BrowserContext* browser_context,
    StreamProviderDelegate& delegate,
    bool use_on_device_backend)
    : delegate_(delegate),
      browser_context_(browser_context),
      use_on_device_backend_(use_on_device_backend) {}

ListenerStreamProvider::~ListenerStreamProvider() {
  RecordExitMetric(DictationStreamEndTrigger::kDestructor);
  // No-op if an outcome was already recorded or the stream never transcribed.
  RecordTextOutcome(/*committed=*/false);
  VT_LOG(browser_context_) << "Stream(" << stream_id_ << ") destroyed";
  if (stream_id_) {
    GetMultiplexer().UnregisterStreamProvider(stream_id_);
  }
}

void ListenerStreamProvider::BindToTargetAndConnect(Target& target) {
  target_ = &target;

  // TODO(b/531048253): Ensure `target` still points to a valid Document.

  DictationMultiplexer& multiplexer = GetMultiplexer();
  stream_id_ = multiplexer.GenerateStreamId();
  multiplexer.RegisterStreamProvider(stream_id_, this);

  VT_LOG(browser_context_) << "Stream(" << stream_id_ << ")::" << __func__;

  context_fetcher_ = target_->CreateContextFetcher();
  if (!context_fetcher_) {
    StartStream(std::nullopt);
    return;
  }

  if (kSendContextAsync.Get()) {
    StartStream(std::nullopt);
    context_fetcher_->Fetch(
        base::BindOnce(&ListenerStreamProvider::OnAsyncContextCaptured,
                       weak_ptr_factory_.GetWeakPtr()));
  } else {
    context_fetcher_->Fetch(
        base::BindOnce(&ListenerStreamProvider::OnStartContextCaptured,
                       weak_ptr_factory_.GetWeakPtr()));
  }
}

void ListenerStreamProvider::DetachTarget() {
  context_fetcher_.reset();
  target_ = nullptr;
}

void ListenerStreamProvider::StartStream(
    std::optional<DictationContext> result) {
  extensions::api::dictation_private::StartStreamDetails details;
  details.stream_id = stream_id_.value();

  target_extension_id_ = GetTargetExtensionId(browser_context_);

  VT_LOG(browser_context_) << "Stream(" << stream_id_ << ")::" << __func__;

  if (result.has_value()) {
    details.context = ConvertToApiContext(std::move(*result));
  }

  extensions::api::dictation_private::StartStreamFlags flags;
  flags.eval_mode = kDictationEvalMode.Get();
  flags.web_speech_api_backend = use_on_device_backend_;
  flags.secondary_routing_key = GetSecondaryRoutingKey();
  details.flags = std::move(flags);

  auto event_args = base::MakeRefCounted<extensions::EventArgs>(
      extensions::api::dictation_private::OnStartStream::Create(details));
  auto event = std::make_unique<extensions::Event>(
      extensions::events::DICTATION_PRIVATE_ON_START_STREAM,
      extensions::api::dictation_private::OnStartStream::kEventName,
      std::move(event_args), browser_context_);

  needs_end_stream_ = true;
  extensions::EventRouter::Get(browser_context_)
      ->DispatchEventToExtension(target_extension_id_, std::move(event));
}

void ListenerStreamProvider::OnStartContextCaptured(DictationContext result) {
  ForwardSelectedTextToTarget(result);
  StartStream(std::move(result));
}

void ListenerStreamProvider::ForwardSelectedTextToTarget(
    const DictationContext& context) {
  CHECK(target_);
  if (context.editable_content) {
    target_->SetSelectedText(base::UTF8ToUTF16(*context.editable_content));
  }
}

void ListenerStreamProvider::OnAsyncContextCaptured(DictationContext result) {
  CHECK(stream_id_);
  CHECK(!target_extension_id_.empty());
  ForwardSelectedTextToTarget(result);

  extensions::api::dictation_private::ContextUpdateDetails details;
  details.stream_id = stream_id_.value();
  details.context = ConvertToApiContext(std::move(result));

  auto event_args = base::MakeRefCounted<extensions::EventArgs>(
      extensions::api::dictation_private::OnContextUpdate::Create(details));
  auto event = std::make_unique<extensions::Event>(
      extensions::events::DICTATION_PRIVATE_ON_CONTEXT_UPDATE,
      extensions::api::dictation_private::OnContextUpdate::kEventName,
      std::move(event_args), browser_context_);

  extensions::EventRouter::Get(browser_context_)
      ->DispatchEventToExtension(target_extension_id_, std::move(event));
}

void ListenerStreamProvider::Stop(DictationStreamEndTrigger trigger) {
  VT_LOG(browser_context_) << "Stream(" << stream_id_ << ")::" << __func__;
  RecordExitMetric(trigger);
  context_fetcher_.reset();

  if (!stream_id_) {
    return;
  }

  if (!needs_end_stream_) {
    return;
  }

  CHECK(!target_extension_id_.empty());

  extensions::api::dictation_private::EndStreamDetails details;
  details.stream_id = stream_id_.value();

  auto event_args = base::MakeRefCounted<extensions::EventArgs>(
      extensions::api::dictation_private::OnEndStream::Create(details));
  auto event = std::make_unique<extensions::Event>(
      extensions::events::DICTATION_PRIVATE_ON_END_STREAM,
      extensions::api::dictation_private::OnEndStream::kEventName,
      std::move(event_args), browser_context_);

  needs_end_stream_ = false;
  extensions::EventRouter::Get(browser_context_)
      ->DispatchEventToExtension(target_extension_id_, std::move(event));
}

void ListenerStreamProvider::OnTranscriptionUpdated(const std::string& data,
                                                    bool is_final) {
  VT_LOG(browser_context_) << "Stream(" << stream_id_ << ")::" << __func__
                           << " data: " << data << ", is_final: " << is_final;
  latest_transcription_ = data;
  is_final_for_testing_ = is_final;

  // TODO(b/531048253): Observe changes to the target and end the stream if the
  // element is no longer valid.

  if (target_) {
    target_->SetComposition(base::UTF8ToUTF16(data), is_final);
  }
}

void ListenerStreamProvider::OnStreamStateChanged(StreamState state,
                                                  StreamErrorReason reason) {
  if (state == StreamState::kComplete) {
    RecordExitMetric(DictationStreamEndTrigger::kSpeechComplete);
    VT_LOG(browser_context_) << "Stream(" << stream_id_ << ")::" << __func__
                             << " Complete pending commit";
    if (target_) {
      target_->CommitComposition(
          base::UTF8ToUTF16(latest_transcription_),
          base::BindOnce(&ListenerStreamProvider::OnPendingInsertionsComplete,
                         weak_ptr_factory_.GetWeakPtr()));
      // Once the extension informs us that the stream is complete, we need to
      // wait for our target to finish inserting text, before marking this
      // stream provider complete. Otherwise this provider would be deleted
      // while having uncommitted text.
      return;
    }
    OnPendingInsertionsComplete();
    return;
  }

  if (state == StreamState::kFailed) {
    RecordExitMetric(DictationStreamEndTrigger::kSpeechError);
    RecordTextOutcome(/*committed=*/false);
  }

  if (state == StreamState::kTranscribing) {
    has_started_transcribing_ = true;
  }

  VT_LOG(browser_context_) << "Stream(" << stream_id_ << ")::" << __func__
                           << " " << state_ << " --> " << state;

  DCheckStreamStateTransition(state_, state);
  StreamState old_state = state_;
  state_ = state;

  delegate_->DidUpdateStreamProviderState(*this, old_state, reason);
}

void ListenerStreamProvider::OnPendingInsertionsComplete() {
  VT_LOG(browser_context_) << "Stream(" << stream_id_ << ")::" << __func__
                           << " " << state_ << " --> "
                           << StreamState::kComplete;

  RecordTextOutcome(/*committed=*/!latest_transcription_.empty());

  DCheckStreamStateTransition(state_, StreamState::kComplete);
  StreamState old_state = state_;
  state_ = StreamState::kComplete;

  delegate_->DidUpdateStreamProviderState(*this, old_state);
}

void ListenerStreamProvider::RecordExitMetric(
    DictationStreamEndTrigger trigger) {
  if (trigger == DictationStreamEndTrigger::kTest) {
    return;
  }

  if (has_recorded_exit_status_) {
    return;
  }
  has_recorded_exit_status_ = true;

  DictationStreamExitStatus status;
  switch (trigger) {
    case DictationStreamEndTrigger::kDoneButton:
    case DictationStreamEndTrigger::kEscapeKey:
    case DictationStreamEndTrigger::kEnterKey:
    case DictationStreamEndTrigger::kHotkeyToggle:
    case DictationStreamEndTrigger::kHotkeyHoldReleased:
      status = DictationStreamExitStatus::kUserDone;
      break;
    case DictationStreamEndTrigger::kCancelButton:
      status = DictationStreamExitStatus::kUserCancelled;
      break;
    case DictationStreamEndTrigger::kSpeechComplete:
    case DictationStreamEndTrigger::kFocusChange:
    case DictationStreamEndTrigger::kUserTyping:
    case DictationStreamEndTrigger::kNewSessionTriggered:
    case DictationStreamEndTrigger::kShutdown:
    case DictationStreamEndTrigger::kHotkeyHoldAbort:
      status = DictationStreamExitStatus::kAutoDone;
      break;
    case DictationStreamEndTrigger::kDestructor:
      status = DictationStreamExitStatus::kAutoCancelled;
      break;
    case DictationStreamEndTrigger::kSpeechError:
      status = DictationStreamExitStatus::kSpeechError;
      break;
    case DictationStreamEndTrigger::kTest:
      NOTREACHED();
  }

  RecordDictationStreamExitStatus(status);
}

void ListenerStreamProvider::RecordTextOutcome(bool committed) {
  if (!has_started_transcribing_ || has_recorded_text_outcome_) {
    return;
  }
  has_recorded_text_outcome_ = true;

  if (committed) {
    RecordDictationTextCommitted();
  } else {
    RecordDictationTextNone();
  }
}

const std::string&
ListenerStreamProvider::GetLatestTranscriptionForTesting()  // IN-TEST
    const {
  return latest_transcription_;
}

bool ListenerStreamProvider::IsTranscriptionFinalForTesting() const {
  return is_final_for_testing_;
}

ListenerStreamProvider::StreamState ListenerStreamProvider::GetState() const {
  return state_;
}

Target* ListenerStreamProvider::GetTarget() {
  return target_.get();
}

const Target* ListenerStreamProvider::GetTarget() const {
  return target_.get();
}

base::WeakPtr<ListenerStreamProvider> ListenerStreamProvider::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

DictationMultiplexer& ListenerStreamProvider::GetMultiplexer() const {
  DictationKeyedService* service = DictationKeyedService::Get(browser_context_);
  CHECK(service);
  return service->multiplexer();
}

}  // namespace dictation
