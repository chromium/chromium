// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/media/midi_host.h"

#include <algorithm>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/process/process.h"
#include "base/task/bind_post_task.h"
#include "base/trace_event/trace_event.h"
#include "content/browser/bad_message.h"
#include "content/browser/browser_main_loop.h"
#include "content/browser/permissions/permission_util.h"
#include "content/browser/security/cpsp/child_process_security_policy_impl.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/permission_controller.h"
#include "content/public/browser/permission_descriptor_util.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "media/midi/message_util.h"
#include "media/midi/midi_message_queue.h"
#include "media/midi/midi_service.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "third_party/blink/public/common/features.h"

namespace content {
namespace {

// The total number of bytes which we're allowed to send to the OS
// before knowing that they have been successfully sent.
const size_t kMaxInFlightBytes = 10 * 1024 * 1024;  // 10 MB.

// We keep track of the number of bytes successfully sent to
// the hardware.  Every once in a while we report back to the renderer
// the number of bytes sent since the last report. This threshold determines
// how many bytes will be sent before reporting back to the renderer.
const size_t kAcknowledgementThresholdBytes = 1024 * 1024;  // 1 MB.

}  // namespace

using midi::IsDataByte;
using midi::IsSystemRealTimeMessage;
using midi::IsValidWebMIDIData;
using midi::kEndOfSysExByte;
using midi::kSysExByte;
using midi::mojom::PortState;
using midi::mojom::Result;

// Follows the permissions of the document that requested the session on the
// UI thread, and reports the ones it loses to the MidiHost.
class MidiHost::PermissionObserver {
 public:
  using RevokedCallback = base::RepeatingCallback<void(bool midi, bool sysex)>;

  // `observe_midi` and `observe_sysex` select the permissions granted when the
  // session was requested.
  PermissionObserver(WeakDocumentPtr document,
                     bool observe_midi,
                     bool observe_sysex,
                     RevokedCallback revoked_callback)
      : document_(std::move(document)),
        observe_midi_(observe_midi),
        observe_sysex_(observe_sysex),
        revoked_callback_(std::move(revoked_callback)) {
    CHECK_CURRENTLY_ON(BrowserThread::UI);
    // Check before subscribing so an already-revoked session does not register
    // subscriptions.
    if (CheckPermissions()) {
      return;
    }
    RenderFrameHost* render_frame_host = document_.AsRenderFrameHostIfValid();
    if (PermissionController* controller = GetController(render_frame_host)) {
      // The MIDI status can follow the SysEx setting without a MIDI
      // notification, so any change re-checks both permissions.
      for (auto type :
           {blink::PermissionType::MIDI, blink::PermissionType::MIDI_SYSEX}) {
        subscriptions_.push_back(controller->SubscribeToPermissionResultChange(
            PermissionDescriptorUtil::
                CreatePermissionDescriptorForPermissionType(type),
            /*render_process_host=*/nullptr, render_frame_host,
            PermissionUtil::GetLastCommittedOriginAsURL(render_frame_host),
            /*should_include_device_status=*/false,
            base::IgnoreArgs<PermissionResult>(base::BindRepeating(
                base::IgnoreResult(&PermissionObserver::CheckPermissions),
                weak_factory_.GetWeakPtr()))));
      }
    }
  }

 private:
  static PermissionController* GetController(
      RenderFrameHost* render_frame_host) {
    return render_frame_host ? render_frame_host->GetBrowserContext()
                                   ->GetPermissionController()
                             : nullptr;
  }

  // A document that is gone no longer holds any permission.
  static bool IsGranted(RenderFrameHost* render_frame_host,
                        blink::PermissionType type) {
    PermissionController* controller = GetController(render_frame_host);
    return controller &&
           controller->GetPermissionStatusForCurrentDocument(
               PermissionDescriptorUtil::
                   CreatePermissionDescriptorForPermissionType(type),
               render_frame_host) == blink::mojom::PermissionStatus::GRANTED;
  }

  // Returns true if the MIDI permission is revoked.
  bool CheckPermissions() {
    RenderFrameHost* render_frame_host = document_.AsRenderFrameHostIfValid();
    const bool midi_granted =
        IsGranted(render_frame_host, blink::PermissionType::MIDI);
    const bool sysex_granted =
        IsGranted(render_frame_host, blink::PermissionType::MIDI_SYSEX);
    // MIDI access that only came with SysEx ends once neither is granted.
    const bool revoke_midi = !midi_granted && (observe_midi_ || !sysex_granted);
    const bool revoke_sysex = observe_sysex_ && !sysex_granted;
    if (revoke_midi) {
      subscriptions_.clear();
    }
    // The host ignores repeated reports.
    if (revoke_midi || revoke_sysex) {
      revoked_callback_.Run(revoke_midi, revoke_sysex);
    }
    return revoke_midi;
  }

  const WeakDocumentPtr document_;
  const bool observe_midi_;
  const bool observe_sysex_;
  const RevokedCallback revoked_callback_;
  std::vector<std::unique_ptr<PermissionController::PermissionSubscription>>
      subscriptions_;
  base::WeakPtrFactory<PermissionObserver> weak_factory_{this};
};

MidiHost::MidiHost(ChildProcessId renderer_process_id,
                   midi::MidiService* midi_service)
    : renderer_process_id_(renderer_process_id),
      has_midi_permission_(false),
      has_midi_sysex_permission_(false),
      midi_service_(midi_service),
      sent_bytes_in_flight_(0),
      bytes_sent_since_last_acknowledgement_(0),
      output_port_count_(0) {
  CHECK(midi_service_);
}

MidiHost::~MidiHost() {
  CHECK_CURRENTLY_ON(BrowserThread::IO, base::NotFatalUntil::M160);
  if (midi_client_ && midi_service_) {
    EndSession();
  }
}

// static
void MidiHost::BindReceiver(
    ChildProcessId render_process_id,
    WeakDocumentPtr document,
    blink::mojom::PermissionStatus midi_status,
    blink::mojom::PermissionStatus midi_sysex_status,
    midi::MidiService* midi_service,
    mojo::PendingReceiver<midi::mojom::MidiSessionProvider> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::IO, base::NotFatalUntil::M160);
  auto host = base::WrapUnique(new MidiHost(render_process_id, midi_service));
  host->ObservePermissions(std::move(document), midi_status, midi_sysex_status);
  mojo::MakeSelfOwnedReceiver(std::move(host), std::move(receiver));
}

void MidiHost::ObservePermissions(
    WeakDocumentPtr document,
    blink::mojom::PermissionStatus midi_status,
    blink::mojom::PermissionStatus midi_sysex_status) {
  CHECK_CURRENTLY_ON(BrowserThread::IO);
  using blink::mojom::PermissionStatus;
  const bool observe_midi = midi_status == PermissionStatus::GRANTED;
  const bool observe_sysex = midi_sysex_status == PermissionStatus::GRANTED;
  // Without kBlockMidiByDefault, an embedder (such as Android WebView) may
  // grant access on request while still reporting ASK, so only DENIED blocks
  // the session at bind time and only GRANTED statuses are observed for later
  // changes.
  const bool block_unless_granted =
      base::FeatureList::IsEnabled(blink::features::kBlockMidiByDefault);
  // The SysEx permission implies the MIDI permission.
  midi_permission_revoked_ =
      !observe_midi && !observe_sysex &&
      (block_unless_granted || midi_status == PermissionStatus::DENIED);
  midi_sysex_permission_revoked_ =
      !observe_sysex &&
      (block_unless_granted || midi_sysex_status == PermissionStatus::DENIED);
  if (observe_midi || observe_sysex) {
    permission_observer_.emplace(
        GetUIThreadTaskRunner({}), std::move(document), observe_midi,
        observe_sysex,
        base::BindPostTask(
            GetIOThreadTaskRunner({}),
            base::BindRepeating(&MidiHost::OnPermissionRevoked,
                                weak_ptr_factory_.GetWeakPtr())));
  }
}

void MidiHost::OnPermissionRevoked(bool midi, bool sysex) {
  CHECK_CURRENTLY_ON(BrowserThread::IO);
  if (sysex) {
    midi_sysex_permission_revoked_ = true;
  }
  if (!midi) {
    return;
  }
  midi_permission_revoked_ = true;
  permission_observer_.Reset();
  if (!midi_client_) {
    // No session was started, or the page already ended it.
    return;
  }
  if (pending_session_receiver_) {
    // Without a started session, closing both pipes rejects the request.
    pending_session_receiver_.reset();
    EndSession();
    return;
  }
  // The page expects the client pipe to stay open once the session started,
  // so only leave the MIDI service, as after Detach(), and close the session.
  if (midi_service_) {
    midi_service_->EndSession(this);
    midi_service_ = nullptr;
  }
  midi_session_.reset();
}

void MidiHost::CompleteStartSession(Result result) {
  CHECK_CURRENTLY_ON(BrowserThread::IO, base::NotFatalUntil::M160);
  CHECK(midi_client_);
  if (result == Result::OK) {
    midi_session_.Bind(std::move(pending_session_receiver_));
  }
  midi_client_->SessionStarted(result);
}

void MidiHost::AddInputPort(const midi::mojom::PortInfo& info) {
  base::AutoLock auto_lock(messages_queues_lock_);
  // MidiMessageQueue is created later in ReceiveMidiData().
  received_messages_queues_.push_back(nullptr);
  CallClient(&midi::mojom::MidiSessionClient::AddInputPort,
             midi::mojom::PortInfo::New(info));
}

void MidiHost::AddOutputPort(const midi::mojom::PortInfo& info) {
  base::AutoLock auto_lock(output_port_count_lock_);
  output_port_count_++;
  CallClient(&midi::mojom::MidiSessionClient::AddOutputPort,
             midi::mojom::PortInfo::New(info));
}

void MidiHost::SetInputPortState(uint32_t port, PortState state) {
  CallClient(&midi::mojom::MidiSessionClient::SetInputPortState, port, state);
}

void MidiHost::SetOutputPortState(uint32_t port, PortState state) {
  CallClient(&midi::mojom::MidiSessionClient::SetOutputPortState, port, state);
}

void MidiHost::ReceiveMidiData(uint32_t port,
                               base::span<const uint8_t> data,
                               base::TimeTicks timestamp) {
  TRACE_EVENT0("midi", "MidiHost::ReceiveMidiData");

  // Drop all input once the document has lost the MIDI permission.
  if (midi_permission_revoked_) {
    return;
  }

  base::AutoLock auto_lock(messages_queues_lock_);
  if (received_messages_queues_.size() <= port) {
    return;
  }

  // Lazy initialization
  if (received_messages_queues_[port] == nullptr) {
    received_messages_queues_[port] =
        std::make_unique<midi::MidiMessageQueue>(true);
  }

  received_messages_queues_[port]->Add(data);
  std::vector<uint8_t> message;
  while (true) {
    received_messages_queues_[port]->Get(&message);
    if (message.empty()) {
      break;
    }

    if (base::FeatureList::IsEnabled(blink::features::kBlockMidiByDefault)) {
      // MIDI devices may send messages even if the renderer doesn't have
      // permission to receive them. Don't kill the renderer as SendData() does.
      if (!has_midi_permission_) {
        // TODO(crbug.com/40637524): This should check permission with the Frame
        // and not the Process.
        has_midi_permission_ =
            ChildProcessSecurityPolicyImpl::GetInstance()->CanSendMidiMessage(
                renderer_process_id_);
        if (!has_midi_permission_) {
          continue;
        }
      }
    }

    // MIDI devices may send a system exclusive messages even if the renderer
    // doesn't have a permission to receive it. Don't kill the renderer as
    // SendData() does.
    if (message[0] == kSysExByte) {
      if (midi_sysex_permission_revoked_) {
        continue;
      }
      if (!has_midi_sysex_permission_) {
        // TODO(crbug.com/40637524): This should check permission with the Frame
        // and not the Process.
        has_midi_sysex_permission_ =
            ChildProcessSecurityPolicyImpl::GetInstance()
                ->CanSendMidiSysExMessage(renderer_process_id_);
        if (!has_midi_sysex_permission_) {
          continue;
        }
      }
    }

    // Send to the renderer.
    CallClient(&midi::mojom::MidiSessionClient::DataReceived, port, message,
               timestamp);
  }
}

void MidiHost::AccumulateMidiBytesSent(size_t n) {
  {
    base::AutoLock auto_lock(in_flight_lock_);
    if (n <= sent_bytes_in_flight_) {
      sent_bytes_in_flight_ -= n;
    }
  }

  if (bytes_sent_since_last_acknowledgement_ + n >=
      bytes_sent_since_last_acknowledgement_) {
    bytes_sent_since_last_acknowledgement_ += n;
  }

  if (bytes_sent_since_last_acknowledgement_ >=
      kAcknowledgementThresholdBytes) {
    CallClient(&midi::mojom::MidiSessionClient::AcknowledgeSentData,
               bytes_sent_since_last_acknowledgement_);
    bytes_sent_since_last_acknowledgement_ = 0;
  }
}

void MidiHost::Detach() {
  midi_service_ = nullptr;
}

void MidiHost::StartSession(
    mojo::PendingReceiver<midi::mojom::MidiSession> session_receiver,
    mojo::PendingRemote<midi::mojom::MidiSessionClient> client) {
  CHECK_CURRENTLY_ON(BrowserThread::IO, base::NotFatalUntil::M160);
  // Ensure that this `midi_session_` isn't already bound to another
  // MidiSessionRequest.
  if (pending_session_receiver_ || midi_client_) {
    bad_message::ReceivedBadMessage(renderer_process_id_,
                                    bad_message::MH_MULTIPLE_MIDI_SESSIONS);
    return;
  }

  // Dropping the pipes lets the page reject the request.
  if (midi_permission_revoked_) {
    return;
  }

  pending_session_receiver_ = std::move(session_receiver);
  midi_client_.Bind(std::move(client));
  midi_client_.set_disconnect_handler(
      base::BindOnce(&MidiHost::EndSession, base::Unretained(this)));

  if (midi_service_) {
    midi_service_->StartSession(this);
  }
}

void MidiHost::SendData(uint32_t port,
                        const std::vector<uint8_t>& data,
                        base::TimeTicks timestamp) {
  CHECK_CURRENTLY_ON(BrowserThread::IO, base::NotFatalUntil::M160);
  {
    base::AutoLock auto_lock(output_port_count_lock_);
    if (output_port_count_ <= port) {
      bad_message::ReceivedBadMessage(renderer_process_id_,
                                      bad_message::MH_INVALID_MIDI_PORT);
      return;
    }
  }

  if (data.empty()) {
    return;
  }

  // Blink running in a renderer checks permission to raise a SecurityError
  // in JavaScript. The actual permission check for security purposes
  // happens here in the browser process.
  if (base::FeatureList::IsEnabled(blink::features::kBlockMidiByDefault)) {
    if (!has_midi_permission_ && !std::ranges::contains(data, kSysExByte)) {
      has_midi_permission_ =
          ChildProcessSecurityPolicyImpl::GetInstance()->CanSendMidiMessage(
              renderer_process_id_);
      if (!has_midi_permission_) {
        bad_message::ReceivedBadMessage(renderer_process_id_,
                                        bad_message::MH_MIDI_PERMISSION);
        return;
      }
    }
  }

  // Check `has_midi_sysex_permission_` here to avoid searching kSysExByte in
  // large bulk data transfers for correct uses.
  if (!has_midi_sysex_permission_ && std::ranges::contains(data, kSysExByte)) {
    has_midi_sysex_permission_ =
        ChildProcessSecurityPolicyImpl::GetInstance()->CanSendMidiSysExMessage(
            renderer_process_id_);
    if (!has_midi_sysex_permission_) {
      bad_message::ReceivedBadMessage(renderer_process_id_,
                                      bad_message::MH_MIDI_SYSEX_PERMISSION);
      return;
    }
  }

  // The page is not told about permission changes, so drop such data quietly.
  if (midi_permission_revoked_ || (midi_sysex_permission_revoked_ &&
                                   std::ranges::contains(data, kSysExByte))) {
    return;
  }

  if (!IsValidWebMIDIData(data)) {
    return;
  }

  {
    base::AutoLock auto_lock(in_flight_lock_);
    // Sanity check that we won't send too much data.
    // TODO(yukawa): Consider to send an error event back to the renderer
    // after some future discussion in W3C.
    if (data.size() + sent_bytes_in_flight_ > kMaxInFlightBytes) {
      return;
    }
    sent_bytes_in_flight_ += data.size();
  }
  if (midi_service_) {
    midi_service_->DispatchSendMidiData(this, port, data, timestamp);
  }
}

template <typename Method, typename... Params>
void MidiHost::CallClient(Method method, Params... params) {
  if (!BrowserThread::CurrentlyOn(BrowserThread::IO)) {
    GetIOThreadTaskRunner({})->PostTask(
        FROM_HERE, base::BindOnce(&MidiHost::CallClient<Method, Params...>,
                                  weak_ptr_factory_.GetWeakPtr(), method,
                                  std::move(params)...));
    return;
  }
  // The session may have ended, or lost the MIDI permission, in the meantime.
  if (!midi_client_ || midi_permission_revoked_) {
    return;
  }
  (midi_client_.get()->*method)(std::move(params)...);
}

void MidiHost::EndSession() {
  permission_observer_.Reset();
  if (midi_service_) {
    midi_service_->EndSession(this);
  }
  midi_client_.reset();
  midi_session_.reset();
}

}  // namespace content
