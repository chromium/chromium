// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/webmidi/midi_access_initializer.h"

#include <memory>
#include <utility>

#include "base/task/single_thread_task_runner.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-blink.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/permissions/permission.mojom-blink.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_midi_options.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/navigator.h"
#include "third_party/blink/renderer/modules/permissions/permission_utils.h"
#include "third_party/blink/renderer/modules/webmidi/midi_access.h"
#include "third_party/blink/renderer/modules/webmidi/midi_port.h"
#include "third_party/blink/renderer/modules/webmidi/navigator_web_midi.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"

namespace blink {

using midi::mojom::PortState;
using midi::mojom::Result;

MIDIAccessInitializer::MIDIAccessInitializer(ScriptState* script_state,
                                             const MIDIOptions* options)
    : resolver_(MakeGarbageCollected<ScriptPromiseResolver<MIDIAccess>>(
          script_state)),
      options_(options),
      permission_service_(ExecutionContext::From(script_state)) {}

ScriptPromise<MIDIAccess> MIDIAccessInitializer::Start(LocalDOMWindow* window) {
  // See https://bit.ly/2S0zRAS for task types.
  scoped_refptr<base::SingleThreadTaskRunner> task_runner =
      window->GetTaskRunner(TaskType::kMiscPlatformAPI);

  ConnectToPermissionService(
      window,
      permission_service_.BindNewPipeAndPassReceiver(std::move(task_runner)));

  permission_service_->RequestPermission(
      CreateMidiPermissionDescriptor(
          base::FeatureList::IsEnabled(blink::features::kBlockMidiByDefault)
              ? true
              : options_->hasSysex() && options_->sysex()),
      BindOnce(&MIDIAccessInitializer::OnPermissionRequestResult,
               WrapPersistent(this)));

  return resolver_->Promise();
}

void MIDIAccessInitializer::DidAddInputPort(const String& id,
                                            const String& manufacturer,
                                            const String& name,
                                            const String& version,
                                            PortState state) {
  DCHECK(dispatcher_);
  port_descriptors_.emplace_back(id, manufacturer, name, MIDIPortType::kInput,
                                 version, state);
}

void MIDIAccessInitializer::DidAddOutputPort(const String& id,
                                             const String& manufacturer,
                                             const String& name,
                                             const String& version,
                                             PortState state) {
  DCHECK(dispatcher_);
  port_descriptors_.emplace_back(id, manufacturer, name, MIDIPortType::kOutput,
                                 version, state);
}

void MIDIAccessInitializer::DidSetInputPortState(unsigned port_index,
                                                 PortState state) {
  // didSetInputPortState() is not allowed to call before didStartSession()
  // is called. Once didStartSession() is called, MIDIAccessorClient methods
  // are delegated to MIDIAccess. See constructor of MIDIAccess.
  NOTREACHED();
}

void MIDIAccessInitializer::DidSetOutputPortState(unsigned port_index,
                                                  PortState state) {
  // See comments on didSetInputPortState().
  NOTREACHED();
}

void MIDIAccessInitializer::DidStartSession(Result result) {
  self_keep_alive_.Clear();
  DCHECK(dispatcher_);
  // We would also have AbortError and SecurityError according to the spec.
  // SecurityError is handled in OnPermissionRequestResult().
  switch (result) {
    case Result::NOT_INITIALIZED:
      NOTREACHED();
    case Result::OK:
      resolver_->Resolve(MakeGarbageCollected<MIDIAccess>(
          dispatcher_, options_->hasSysex() && options_->sysex(),
          port_descriptors_, resolver_->GetExecutionContext()));
      return;
    case Result::NOT_SUPPORTED:
      resolver_->RejectWithDOMException(
          DOMExceptionCode::kNotSupportedError,
          "An unexpected error occurred while initializing the Web MIDI API");
      return;
    case Result::INITIALIZATION_ERROR:
      resolver_->RejectWithDOMException(
          DOMExceptionCode::kInvalidStateError,
          "Platform dependent initialization failed.");
      return;
  }
}

void MIDIAccessInitializer::OnSessionStartFailed() {
  resolver_->RejectWithDOMException(DOMExceptionCode::kAbortError,
                                    "The MIDI system failed to start.");
  self_keep_alive_.Clear();
}

void MIDIAccessInitializer::Trace(Visitor* visitor) const {
  visitor->Trace(resolver_);
  visitor->Trace(dispatcher_);
  visitor->Trace(options_);
  visitor->Trace(permission_service_);
}

void MIDIAccessInitializer::StartSession() {
  DCHECK(!dispatcher_);

  dispatcher_ =
      MakeGarbageCollected<MIDIDispatcher>(resolver_->GetExecutionContext());
  dispatcher_->SetClient(this);
}

void MIDIAccessInitializer::OnPermissionRequestResult(
    mojom::blink::PermissionStatusWithDetailsPtr status) {
  permission_service_.reset();
  ExecutionContext* context = resolver_->GetExecutionContext();
  if (!context) {
    return;
  }
  // The policy may have changed while the permission request was pending.
  if (!context->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kMidiFeature)) {
    resolver_->RejectWithDOMException(
        DOMExceptionCode::kSecurityError,
        NavigatorWebMIDI::kFeaturePolicyErrorMessage);
    return;
  }
  if (status->status == mojom::blink::PermissionStatus::GRANTED) {
    // After `OnPermissionRequestResult` returns there is nothing retaining the
    // object.  Use `self_keep_alive_` to prevent it from being garbage
    // collected before the promise is resolved.  See crbug.com/447189642
    self_keep_alive_ = this;
    StartSession();
  } else {
    resolver_->RejectWithDOMException(
        DOMExceptionCode::kNotAllowedError,
        "Permission to use Web MIDI API was not granted.");
  }
}

}  // namespace blink
