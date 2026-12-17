// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_RTC_TRANSPORT_RTC_TRANSPORT_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_RTC_TRANSPORT_RTC_TRANSPORT_H_

#include <stdint.h>

#include <memory>

#include "base/types/pass_key.h"
#include "third_party/blink/renderer/bindings/core/v8/idl_types.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_dtls_parameters.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_send_packet_parameters.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_transport_config.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_rtc_transport_ice_candidate_init.h"
#include "third_party/blink/renderer/core/dom/events/event_target.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/execution_context/execution_context_lifecycle_observer.h"
#include "third_party/blink/renderer/core/typed_arrays/dom_array_buffer.h"
#include "third_party/blink/renderer/modules/event_target_modules.h"
#include "third_party/blink/renderer/modules/modules_export.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_transport/rtc_received_packet.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/script_wrappable.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/heap/prefinalizer.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/webrtc/api/candidate.h"
#include "third_party/webrtc/api/datagram_connection.h"
#include "third_party/webrtc/api/scoped_refptr.h"
#include "third_party/webrtc/api/units/timestamp.h"
#include "third_party/webrtc/rtc_base/buffer.h"
#include "third_party/webrtc/rtc_base/rtc_certificate.h"

namespace blink {

// Async adapter of webrtc::DatagramConnection to allow mocking out threading in
// unittests.
//
// Created, used and destroyed on the thread of the RtcTransport that owns it.
// Destroying it terminates the underlying connection.
class AsyncDatagramConnection {
 public:
  virtual ~AsyncDatagramConnection() = default;
  virtual void AddRemoteCandidate(const webrtc::Candidate& candidate) = 0;

  virtual void Writable(ScriptPromiseResolver<IDLBoolean>* resolver) = 0;

  virtual void SetRemoteDtlsParameters(
      String digestAlgorithm,
      Vector<uint8_t> fingerprint,
      webrtc::DatagramConnection::SSLRole ssl_role) = 0;

  virtual void SendPackets(
      std::unique_ptr<Vector<Vector<uint8_t>>> packet_payloads) = 0;
};

class MODULES_EXPORT RtcTransport final
    : public EventTarget,
      public ExecutionContextLifecycleObserver {
  DEFINE_WRAPPERTYPEINFO();
  USING_PRE_FINALIZER(RtcTransport, Dispose);

 public:
  using PassKey = base::PassKey<RtcTransport>;
  static RtcTransport* Create(ExecutionContext* context,
                              const RtcTransportConfig* config,
                              ExceptionState& exception_state);
  static RtcTransport* CreateForTests(
      ExecutionContext* context,
      const RtcTransportConfig* config,
      ExceptionState& exception_state,
      std::unique_ptr<AsyncDatagramConnection> async_datagram_connection =
          nullptr,
      webrtc::scoped_refptr<webrtc::DatagramConnection> datagram_connection =
          nullptr);

  RtcTransport(PassKey, ExecutionContext* context);
  ~RtcTransport() override;

  // ExecutionContextLifecycleObserver implementation
  void ContextDestroyed() final;

  // EventTarget
  const AtomicString& InterfaceName() const override {
    return event_target_names::kRTCTransport;
  }

  ExecutionContext* GetExecutionContext() const override {
    return ExecutionContextLifecycleObserver::GetExecutionContext();
  }

  // IDL implementation
  void addRemoteCandidate(RtcTransportICECandidateInit* init,
                          ExceptionState& exception_state);

  HeapVector<Member<RtcReceivedPacket>> getReceivedPackets();

  void sendPackets(HeapVector<Member<RtcSendPacketParameters>> packets);

  ScriptPromise<IDLBoolean> writable(ScriptState* script_state);

  void setRemoteDtlsParameters(RtcDtlsParameters* parameters);

  String fingerprintDigestAlgorithm() { return fingerprintDigestAlgorithm_; }

  DOMArrayBuffer* fingerprint() { return DOMArrayBuffer::Create(digest_); }

  DEFINE_ATTRIBUTE_EVENT_LISTENER(icecandidate, kIcecandidate)
  DEFINE_ATTRIBUTE_EVENT_LISTENER(writablechange, kWritablechange)

  void OnPacketReceivedOnMainThread(Vector<uint8_t> data,
                                    webrtc::Timestamp receive_time);
  void OnCandidateGatheredOnMainThread(webrtc::Candidate candidate);
  void OnWritableChangeOnMainThread();

  // ScriptWrappable implementation
  void Trace(Visitor* visitor) const override;

 private:
  // Pre-finalizer
  void Dispose();

  // Null once the context has been destroyed.
  std::unique_ptr<AsyncDatagramConnection> async_datagram_connection_;

  HeapVector<Member<RtcReceivedPacket>> received_packets_;
  webrtc::scoped_refptr<webrtc::RTCCertificate> certificate_;
  String fingerprintDigestAlgorithm_;
  webrtc::Buffer digest_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_RTC_TRANSPORT_RTC_TRANSPORT_H_
