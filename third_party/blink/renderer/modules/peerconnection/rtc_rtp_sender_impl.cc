// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/peerconnection/rtc_rtp_sender_impl.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/single_thread_task_runner.h"
#include "third_party/blink/renderer/modules/peerconnection/peer_connection_util.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_rtp_transceiver_impl.h"
#include "third_party/blink/renderer/modules/peerconnection/webrtc_media_stream_track_adapter_map.h"
#include "third_party/blink/renderer/platform/heap/cross_thread_persistent.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_component.h"
#include "third_party/blink/renderer/platform/peerconnection/rtc_dtmf_sender_handler.h"
#include "third_party/blink/renderer/platform/peerconnection/rtc_encoded_audio_stream_transformer.h"
#include "third_party/blink/renderer/platform/peerconnection/rtc_encoded_video_stream_transformer.h"
#include "third_party/blink/renderer/platform/peerconnection/rtc_rtp_sender_platform.h"
#include "third_party/blink/renderer/platform/peerconnection/rtc_stats.h"
#include "third_party/blink/renderer/platform/peerconnection/rtc_void_request.h"
#include "third_party/blink/renderer/platform/peerconnection/sframe_encryptor_adapter.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/hash_map.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/thread_safe_ref_counted.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"
#include "third_party/webrtc/api/dtls_transport_interface.h"
#include "third_party/webrtc/api/encoded_audio_frame_injector_interface.h"
#include "third_party/webrtc/api/encoded_video_frame_injector_interface.h"
#include "third_party/webrtc/api/media_stream_interface.h"
#include "third_party/webrtc/api/media_types.h"
#include "third_party/webrtc/api/peer_connection_interface.h"
#include "third_party/webrtc/api/rtc_error.h"
#include "third_party/webrtc/api/rtp_parameters.h"
#include "third_party/webrtc/api/rtp_sender_interface.h"
#include "third_party/webrtc/api/scoped_refptr.h"
#include "third_party/webrtc/api/sframe/sframe_encryptor_interface.h"

namespace blink {

namespace {

// TODO(hbos): Replace RTCVoidRequest with something resolving promises based
// on RTCError, as to surface both exception type and error message.
// https://crbug.com/790007
void OnReplaceTrackCompleted(blink::RTCVoidRequest* request, bool result) {
  if (result) {
    request->RequestSucceeded();
  } else {
    request->RequestFailed(
        webrtc::RTCError(webrtc::RTCErrorType::INVALID_MODIFICATION));
  }
}

void OnSetParametersCompleted(blink::RTCVoidRequest* request,
                              webrtc::RTCError result) {
  if (result.ok())
    request->RequestSucceeded();
  else
    request->RequestFailed(result);
}

}  // namespace

RtpSenderState::RtpSenderState(
    scoped_refptr<base::SingleThreadTaskRunner> main_task_runner,
    scoped_refptr<base::SingleThreadTaskRunner> signaling_task_runner,
    webrtc::scoped_refptr<webrtc::RtpSenderInterface> webrtc_sender,
    std::unique_ptr<blink::WebRtcMediaStreamTrackAdapterMap::AdapterRef>
        track_ref,
    std::vector<std::string> stream_ids)
    : main_task_runner_(std::move(main_task_runner)),
      signaling_task_runner_(std::move(signaling_task_runner)),
      webrtc_sender_(std::move(webrtc_sender)),
      webrtc_dtls_transport_(webrtc_sender_->dtls_transport()),
      webrtc_dtls_transport_information_(webrtc::DtlsTransportState::kNew),
      is_initialized_(false),
      track_ref_(std::move(track_ref)),
      stream_ids_(std::move(stream_ids)) {
  DCHECK(main_task_runner_);
  DCHECK(signaling_task_runner_);
  DCHECK(webrtc_sender_);
  if (webrtc_dtls_transport_) {
    webrtc_dtls_transport_information_ = webrtc_dtls_transport_->Information();
  }
}

RtpSenderState::RtpSenderState(RtpSenderState&& other)
    : main_task_runner_(other.main_task_runner_),
      signaling_task_runner_(other.signaling_task_runner_),
      webrtc_sender_(std::move(other.webrtc_sender_)),
      webrtc_dtls_transport_(std::move(other.webrtc_dtls_transport_)),
      webrtc_dtls_transport_information_(
          other.webrtc_dtls_transport_information_),
      is_initialized_(other.is_initialized_),
      track_ref_(std::move(other.track_ref_)),
      stream_ids_(std::move(other.stream_ids_)) {
  other.main_task_runner_ = nullptr;
  other.signaling_task_runner_ = nullptr;
}

RtpSenderState::~RtpSenderState() {
  // It's OK to not be on the main thread if this state has been moved, in which
  // case |main_task_runner_| is null.
  DCHECK(!main_task_runner_ || main_task_runner_->BelongsToCurrentThread());
}

RtpSenderState& RtpSenderState::operator=(RtpSenderState&& other) {
  DCHECK_EQ(main_task_runner_, other.main_task_runner_);
  DCHECK_EQ(signaling_task_runner_, other.signaling_task_runner_);
  other.main_task_runner_ = nullptr;
  other.signaling_task_runner_ = nullptr;
  webrtc_sender_ = std::move(other.webrtc_sender_);
  webrtc_dtls_transport_ = std::move(other.webrtc_dtls_transport_);
  webrtc_dtls_transport_information_ = other.webrtc_dtls_transport_information_;
  is_initialized_ = other.is_initialized_;
  track_ref_ = std::move(other.track_ref_);
  stream_ids_ = std::move(other.stream_ids_);
  return *this;
}

bool RtpSenderState::is_initialized() const {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  return is_initialized_;
}

void RtpSenderState::Initialize() {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  if (track_ref_)
    track_ref_->InitializeOnMainThread();
  is_initialized_ = true;
}

scoped_refptr<base::SingleThreadTaskRunner> RtpSenderState::main_task_runner()
    const {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  return main_task_runner_;
}

scoped_refptr<base::SingleThreadTaskRunner>
RtpSenderState::signaling_task_runner() const {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  return signaling_task_runner_;
}

webrtc::scoped_refptr<webrtc::RtpSenderInterface>
RtpSenderState::webrtc_sender() const {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  return webrtc_sender_;
}

webrtc::scoped_refptr<webrtc::DtlsTransportInterface>
RtpSenderState::webrtc_dtls_transport() const {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  return webrtc_dtls_transport_;
}

webrtc::DtlsTransportInformation
RtpSenderState::webrtc_dtls_transport_information() const {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  return webrtc_dtls_transport_information_;
}

const std::unique_ptr<blink::WebRtcMediaStreamTrackAdapterMap::AdapterRef>&
RtpSenderState::track_ref() const {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  return track_ref_;
}

void RtpSenderState::set_track_ref(
    std::unique_ptr<blink::WebRtcMediaStreamTrackAdapterMap::AdapterRef>
        track_ref) {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  DCHECK(!is_initialized_ || !track_ref || track_ref->is_initialized());
  track_ref_ = std::move(track_ref);
}

std::vector<std::string> RtpSenderState::stream_ids() const {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  return stream_ids_;
}

class RTCRtpSenderImpl::RTCRtpSenderInternal
    : public ThreadSafeRefCounted<
          RTCRtpSenderImpl::RTCRtpSenderInternal,
          RTCRtpSenderImpl::RTCRtpSenderInternalTraits> {
 public:
  RTCRtpSenderInternal(
      webrtc::scoped_refptr<webrtc::PeerConnectionInterface>
          native_peer_connection,
      scoped_refptr<blink::WebRtcMediaStreamTrackAdapterMap> track_map,
      RtpSenderState state)
      : native_peer_connection_(std::move(native_peer_connection)),
        track_map_(std::move(track_map)),
        main_task_runner_(state.main_task_runner()),
        signaling_task_runner_(state.signaling_task_runner()),
        webrtc_sender_(state.webrtc_sender()),
        state_(std::move(state)) {
    DCHECK(track_map_);
    DCHECK(state_.is_initialized());
    if (webrtc_sender_->media_type() == webrtc::MediaType::AUDIO) {
      encoded_audio_transformer_ =
          std::make_unique<RTCEncodedAudioStreamTransformer>(main_task_runner_);
      webrtc_sender_->SetFrameTransformer(
          encoded_audio_transformer_->Delegate());
    } else {
      CHECK(webrtc_sender_->media_type() == webrtc::MediaType::VIDEO);
      encoded_video_transformer_ =
          std::make_unique<RTCEncodedVideoStreamTransformer>(
              main_task_runner_, /*metronome=*/nullptr);
      webrtc_sender_->SetFrameTransformer(
          encoded_video_transformer_->Delegate());
    }
  }

  const RtpSenderState& state() const {
    DCHECK(main_task_runner_->BelongsToCurrentThread());
    return state_;
  }

  void set_state(RtpSenderState state, TransceiverStateUpdateMode update_mode) {
    DCHECK(main_task_runner_->BelongsToCurrentThread());
    DCHECK_EQ(state.main_task_runner(), main_task_runner_);
    DCHECK_EQ(state.signaling_task_runner(), signaling_task_runner_);
    DCHECK(state.webrtc_sender() == webrtc_sender_);
    DCHECK(state.is_initialized());
    switch (update_mode) {
      case TransceiverStateUpdateMode::kAll:
        // Blocking signaling-thread operations surface an up-to-date track
        // state, superseding any earlier in-flight ReplaceTrack() callbacks.
        ++synced_track_state_id_;
        break;
      case TransceiverStateUpdateMode::kSetDescription:
        // Async SDP callbacks preserve the existing track_ref_ rather than
        // surfacing a newer track state.
        break;
    }
    state_ = std::move(state);
  }

  void ReplaceTrack(MediaStreamComponent* with_track,
                    CrossThreadOnceFunction<void(bool)> callback) {
    DCHECK(main_task_runner_->BelongsToCurrentThread());
    std::unique_ptr<blink::WebRtcMediaStreamTrackAdapterMap::AdapterRef>
        track_ref;
    if (with_track) {
      track_ref = track_map_->GetOrCreateLocalTrackAdapter(with_track);
    }
    if (RuntimeEnabledFeatures::WebRtcDeferReplaceTrackTaskEnabled()) {
      // Defer posting to the signaling thread by one main-thread task so that
      // synchronous operations invoked in the same JS turn (such as
      // removeTrack() or addTrack()) do not flush ReplaceTrack() ahead of
      // themselves via their blocking signaling-thread invoke.
      PostCrossThreadTask(
          *main_task_runner_, FROM_HERE,
          CrossThreadBindOnce(&RTCRtpSenderImpl::RTCRtpSenderInternal::
                                  StartReplaceTrackOnMainThread,
                              WrapRefCounted(this), std::move(track_ref),
                              std::move(callback)));
    } else {
      StartReplaceTrackOnMainThread(std::move(track_ref), std::move(callback));
    }
  }

  std::unique_ptr<blink::RtcDtmfSenderHandler> GetDtmfSender() const {
    // The webrtc_sender() is a proxy, so this is a blocking call to the
    // webrtc signalling thread.
    DCHECK(main_task_runner_->BelongsToCurrentThread());
    auto dtmf_sender = webrtc_sender_->GetDtmfSender();
    return std::make_unique<RtcDtmfSenderHandler>(main_task_runner_,
                                                  dtmf_sender.get());
  }

  std::unique_ptr<webrtc::RtpParameters> GetParameters() {
    // The webrtc_sender() is a proxy, so this is a blocking call to the
    // webrtc signalling thread.
    parameters_ = webrtc_sender_->GetParameters();
    return std::make_unique<webrtc::RtpParameters>(parameters_);
  }

  void SetParameters(
      Vector<webrtc::RtpEncodingParameters> encodings,
      std::optional<webrtc::DegradationPreference> degradation_preference,
      CrossThreadOnceFunction<void(webrtc::RTCError)> callback) {
    DCHECK(main_task_runner_->BelongsToCurrentThread());

    webrtc::RtpParameters new_parameters = parameters_;

    new_parameters.degradation_preference = degradation_preference;

    for (wtf_size_t i = 0; i < new_parameters.encodings.size(); ++i) {
      // Encodings have other parameters in the native layer that aren't exposed
      // to the blink layer. So instead of copying the new struct over the old
      // one, we copy the members one by one over the old struct, effectively
      // patching the changes done by the user.
      const auto& encoding = encodings[i];
      new_parameters.encodings[i].active = encoding.active;
      new_parameters.encodings[i].bitrate_priority = encoding.bitrate_priority;
      new_parameters.encodings[i].network_priority = encoding.network_priority;
      new_parameters.encodings[i].max_bitrate_bps = encoding.max_bitrate_bps;
      new_parameters.encodings[i].max_framerate = encoding.max_framerate;
      new_parameters.encodings[i].rid = encoding.rid;
      new_parameters.encodings[i].scale_resolution_down_by =
          encoding.scale_resolution_down_by;
      new_parameters.encodings[i].scale_resolution_down_to =
          encoding.scale_resolution_down_to;
      new_parameters.encodings[i].scalability_mode = encoding.scalability_mode;
      new_parameters.encodings[i].adaptive_ptime = encoding.adaptive_ptime;
      new_parameters.encodings[i].codec = encoding.codec;
      new_parameters.encodings[i].encoding_complexity =
          encoding.encoding_complexity;
      new_parameters.encodings[i].request_key_frame =
          encoding.request_key_frame;
    }

    PostCrossThreadTask(
        *signaling_task_runner_, FROM_HERE,
        CrossThreadBindOnce(&RTCRtpSenderImpl::RTCRtpSenderInternal::
                                SetParametersOnSignalingThread,
                            WrapRefCounted(this), std::move(new_parameters),
                            std::move(callback)));
  }

  void GetStats(RTCStatsReportCallback callback) {
    PostCrossThreadTask(
        *signaling_task_runner_, FROM_HERE,
        CrossThreadBindOnce(
            &RTCRtpSenderImpl::RTCRtpSenderInternal::GetStatsOnSignalingThread,
            WrapRefCounted(this), CrossThreadBindOnce(std::move(callback))));
  }

  bool RemoveFromPeerConnection(webrtc::PeerConnectionInterface* pc) {
    DCHECK(main_task_runner_->BelongsToCurrentThread());
    if (!pc->RemoveTrackOrError(webrtc_sender_).ok())
      return false;
    // TODO(hbos): Removing the track should null the sender's track, or we
    // should do |webrtc_sender_->SetTrack(null)| but that is not allowed on a
    // stopped sender. In the meantime, there is a discrepancy between layers.
    // https://crbug.com/webrtc/7945
    ++synced_track_state_id_;
    state_.set_track_ref(nullptr);
    return true;
  }

  void SetStreams(const Vector<String>& stream_ids) {
    DCHECK(main_task_runner_->BelongsToCurrentThread());
    PostCrossThreadTask(
        *signaling_task_runner_, FROM_HERE,
        CrossThreadBindOnce(&RTCRtpSenderImpl::RTCRtpSenderInternal::
                                SetStreamsOnSignalingThread,
                            WrapRefCounted(this), stream_ids));
  }

  scoped_refptr<webrtc::EncodedVideoFrameInjectorInterface>
  CreateEncodedVideoFrameInjector(
      webrtc::KeyFrameCallback keyframe_callback,
      webrtc::BitrateInfoCallback bitrate_callback) {
    DCHECK(main_task_runner_->BelongsToCurrentThread());
    auto webrtc_injector = webrtc_sender_->CreateEncodedVideoFrameInjector(
        std::move(keyframe_callback), std::move(bitrate_callback));
    return scoped_refptr<webrtc::EncodedVideoFrameInjectorInterface>(
        webrtc_injector.get());
  }

  scoped_refptr<webrtc::EncodedAudioFrameInjectorInterface>
  CreateEncodedAudioFrameInjector(
      webrtc::TargetBitrateCallback bitrate_callback) {
    DCHECK(main_task_runner_->BelongsToCurrentThread());
    auto webrtc_injector = webrtc_sender_->CreateEncodedAudioFrameInjector(
        std::move(bitrate_callback));
    return scoped_refptr<webrtc::EncodedAudioFrameInjectorInterface>(
        webrtc_injector.get());
  }

  webrtc::RTCErrorOr<std::unique_ptr<SframeEncryptorAdapter>>
  CreateSframeEncryptor(const webrtc::SframeEncryptorInit& init) {
    DCHECK(main_task_runner_->BelongsToCurrentThread());
    auto sframe_encryptor = webrtc_sender_->CreateSframeEncryptorOrError(init);
    if (!sframe_encryptor.ok()) {
      return sframe_encryptor.MoveError();
    }
    return std::make_unique<SframeEncryptorAdapter>(
        main_task_runner_, signaling_task_runner_,
        scoped_refptr<webrtc::SframeEncryptorInterface>(
            sframe_encryptor.value().get()));
  }

  webrtc::RTCError SetSframeEncryptor(
      webrtc::SframeMode mode,
      webrtc::scoped_refptr<webrtc::SframeMediaEncryptorInterface> encryptor) {
    CHECK(main_task_runner_->BelongsToCurrentThread());
    CHECK(encryptor);
    return webrtc_sender_->SetSframeEncryptor(mode, std::move(encryptor));
  }

  RTCEncodedAudioStreamTransformer* GetEncodedAudioStreamTransformer() const {
    return encoded_audio_transformer_.get();
  }

  RTCEncodedVideoStreamTransformer* GetEncodedVideoStreamTransformer() const {
    return encoded_video_transformer_.get();
  }

  void OnPeerConnectionClosed() {
    CHECK(main_task_runner_->BelongsToCurrentThread());
    is_peer_connection_closed_ = true;
  }

  void GenerateKeyFrame(
      const String& rid,
      CrossThreadOnceFunction<void(Vector<String>)> on_layers_selected,
      CrossThreadOnceFunction<void(webrtc::RTCError)> on_encoder_error) {
    DCHECK(main_task_runner_->BelongsToCurrentThread());
    PostCrossThreadTask(
        *signaling_task_runner_, FROM_HERE,
        CrossThreadBindOnce(&RTCRtpSenderImpl::RTCRtpSenderInternal::
                                GenerateKeyFrameOnSignalingThread,
                            WrapRefCounted(this), rid,
                            std::move(on_layers_selected),
                            std::move(on_encoder_error)));
  }

 private:
  friend class ThreadSafeRefCounted<RTCRtpSenderInternal,
                                    RTCRtpSenderInternalTraits>;
  friend struct RTCRtpSenderImpl::RTCRtpSenderInternalTraits;

  ~RTCRtpSenderInternal() {
    // Ensured by destructor traits.
    DCHECK(main_task_runner_->BelongsToCurrentThread());
  }

  void StartReplaceTrackOnMainThread(
      std::unique_ptr<WebRtcMediaStreamTrackAdapterMap::AdapterRef> track_ref,
      CrossThreadOnceFunction<void(bool)> callback) {
    CHECK(main_task_runner_->BelongsToCurrentThread());
    if (is_peer_connection_closed_) {
      track_ref.reset();
      std::move(callback).Run(false);
      return;
    }
    webrtc::scoped_refptr<webrtc::MediaStreamTrackInterface> webrtc_track =
        track_ref ? track_ref->webrtc_track() : nullptr;
    uint64_t replace_track_id = 0;
    if (track_ref) {
      replace_track_id = next_replace_track_id_++;
      CHECK(pending_replace_track_id_to_ref_
                .insert(replace_track_id, std::move(track_ref))
                .is_new_entry);
    }
    if (!PostCrossThreadTask(
            *signaling_task_runner_, FROM_HERE,
            CrossThreadBindOnce(&RTCRtpSenderImpl::RTCRtpSenderInternal::
                                    ReplaceTrackOnSignalingThread,
                                WrapRefCounted(this), replace_track_id,
                                std::move(webrtc_track), synced_track_state_id_,
                                std::move(callback))) &&
        replace_track_id != 0) {
      pending_replace_track_id_to_ref_.erase(replace_track_id);
    }
  }

  void ReplaceTrackOnSignalingThread(
      uint64_t replace_track_id,
      webrtc::scoped_refptr<webrtc::MediaStreamTrackInterface> webrtc_track,
      uint64_t expected_track_state_id,
      CrossThreadOnceFunction<void(bool)> callback) {
    DCHECK(signaling_task_runner_->BelongsToCurrentThread());
    bool result = webrtc_sender_->SetTrack(webrtc_track.get());
    PostCrossThreadTask(
        *main_task_runner_, FROM_HERE,
        CrossThreadBindOnce(
            &RTCRtpSenderImpl::RTCRtpSenderInternal::ReplaceTrackCallback,
            WrapRefCounted(this), result, replace_track_id,
            expected_track_state_id, std::move(callback)));
  }

  void ReplaceTrackCallback(bool result,
                            uint64_t replace_track_id,
                            uint64_t expected_track_state_id,
                            CrossThreadOnceFunction<void(bool)> callback) {
    DCHECK(main_task_runner_->BelongsToCurrentThread());
    std::unique_ptr<WebRtcMediaStreamTrackAdapterMap::AdapterRef> track_ref;
    if (replace_track_id != 0) {
      track_ref = pending_replace_track_id_to_ref_.Take(replace_track_id);
    }
    // If a blocking signaling-thread operation (e.g. addTrack or removeTrack)
    // ran after ReplaceTrackOnSignalingThread() and already updated state via
    // set_state() or RemoveFromPeerConnection(), ignore this stale track_ref
    // so we don't clobber the newer track or drop its adapter ref from
    // track_map_.
    if (result && expected_track_state_id == synced_track_state_id_) {
      state_.set_track_ref(std::move(track_ref));
    }
    std::move(callback).Run(result);
  }

  void GetStatsOnSignalingThread(RTCStatsReportCallback callback) {
    native_peer_connection_->GetStats(
        webrtc::scoped_refptr<webrtc::RtpSenderInterface>(webrtc_sender_.get()),
        CreateRTCStatsCollectorCallback(main_task_runner_,
                                        std::move(callback)));
  }

  void SetParametersOnSignalingThread(
      webrtc::RtpParameters parameters,
      CrossThreadOnceFunction<void(webrtc::RTCError)> callback) {
    DCHECK(signaling_task_runner_->BelongsToCurrentThread());

    webrtc_sender_->SetParametersAsync(
        parameters,
        [callback = std::move(callback),
         task_runner = main_task_runner_](webrtc::RTCError error) mutable {
          PostCrossThreadTask(
              *task_runner, FROM_HERE,
              CrossThreadBindOnce(std::move(callback), std::move(error)));
        });
  }

  void SetStreamsOnSignalingThread(const Vector<String>& stream_ids) {
    DCHECK(signaling_task_runner_->BelongsToCurrentThread());
    std::vector<std::string> ids;
    for (auto stream_id : stream_ids)
      ids.emplace_back(stream_id.Utf8());

    webrtc_sender_->SetStreams(std::move(ids));
  }

  void GenerateKeyFrameOnSignalingThread(
      const String& rid,
      CrossThreadOnceFunction<void(Vector<String>)> on_layers_selected,
      CrossThreadOnceFunction<void(webrtc::RTCError)> on_encoder_error) {
    DCHECK(signaling_task_runner_->BelongsToCurrentThread());
    // Select all active encodings in order, filtering to `rid` when specified
    // and deduplicating empty rids (e.g. legacy SSRC simulcast). Uses
    // `GetParametersReadOnly()` so this does not mutate `last_transaction_id_`.
    // TODO(crbug.com/354881878): When simulcast is rejected in negotiation
    // (dropped to unicast), WebRTC's `DisableSimulcastInSender()` leaves
    // `encodings[0].rid` populated; once WebRTC clears it on unicast fallback,
    // requesting that rid will reject with NotFoundError automatically.
    webrtc::RtpParameters parameters = webrtc_sender_->GetParametersReadOnly();
    Vector<String> active_rids;
    for (const auto& encoding : parameters.encodings) {
      if (!encoding.active) {
        continue;
      }
      String encoding_rid = String::FromUtf8(encoding.rid);
      if ((rid.IsNull() || encoding_rid == rid) &&
          !active_rids.Contains(encoding_rid)) {
        active_rids.push_back(std::move(encoding_rid));
      }
    }
    // Notify the caller BEFORE instructing the encoder so pending-request
    // registration can be posted ahead of any resulting key frame.
    std::move(on_layers_selected).Run(active_rids);
    if (active_rids.empty()) {
      return;
    }
    std::vector<std::string> webrtc_rids;
    for (const String& active_rid : active_rids) {
      if (!active_rid.empty()) {
        webrtc_rids.push_back(active_rid.Utf8());
      }
    }
    // Intentionally not deduplicating against pending requests (spec step
    // "remove layers already found in pending tasks"): as written that step can
    // leave a task with no layers, and a cross-thread snapshot of pending rids
    // is racy. Always instructing the encoder is observably equivalent because
    // VideoStreamEncoder coalesces key frame requests. See
    // https://crbug.com/354881878.
    webrtc::RTCError error = webrtc_sender_->GenerateKeyFrame(webrtc_rids);
    if (!error.ok()) {
      std::move(on_encoder_error).Run(std::move(error));
    }
  }

  const webrtc::scoped_refptr<webrtc::PeerConnectionInterface>
      native_peer_connection_;
  const scoped_refptr<blink::WebRtcMediaStreamTrackAdapterMap> track_map_;
  // Task runners and webrtc sender: Same information as stored in
  // |state_| but const and safe to touch on the signaling thread to
  // avoid race with set_state().
  const scoped_refptr<base::SingleThreadTaskRunner> main_task_runner_;
  const scoped_refptr<base::SingleThreadTaskRunner> signaling_task_runner_;
  const webrtc::scoped_refptr<webrtc::RtpSenderInterface> webrtc_sender_;
  std::unique_ptr<RTCEncodedAudioStreamTransformer> encoded_audio_transformer_;
  std::unique_ptr<RTCEncodedVideoStreamTransformer> encoded_video_transformer_;
  RtpSenderState state_;
  // Incremented on the main thread whenever `set_state()` surfaces a newer
  // track state from a blocking signaling-thread operation or
  // `RemoveFromPeerConnection()` clears `track_ref_`. Used to ignore stale
  // `ReplaceTrackCallback()` updates.
  uint64_t synced_track_state_id_ = 0;
  // Monotonic non-zero IDs (0 is reserved for null-track replaceTrack and is
  // also the empty key sentinel for blink::HashMap<uint64_t, ...>).
  uint64_t next_replace_track_id_ = 1;
  // Keeps in-flight ReplaceTrack() AdapterRefs owned on the main thread so
  // they are never destroyed on the signaling thread if a reply task cannot be
  // posted back to a shut-down frame task runner.
  HashMap<uint64_t,
          std::unique_ptr<WebRtcMediaStreamTrackAdapterMap::AdapterRef>>
      pending_replace_track_id_to_ref_;
  webrtc::RtpParameters parameters_;
  bool is_peer_connection_closed_ = false;
};

struct RTCRtpSenderImpl::RTCRtpSenderInternalTraits {
  static void Destruct(const RTCRtpSenderInternal* sender) {
    // RTCRtpSenderInternal owns AdapterRefs which have to be destroyed on the
    // main thread, this ensures delete always happens there.
    if (!sender->main_task_runner_->BelongsToCurrentThread()) {
      PostCrossThreadTaskToMainThreadWithFallback(
          *sender->main_task_runner_, FROM_HERE, [sender] {
            return CrossThreadBindOnce(
                &RTCRtpSenderImpl::RTCRtpSenderInternalTraits::Destruct,
                CrossThreadUnretained(sender));
          });
      return;
    }
    delete sender;
  }
};

uintptr_t RTCRtpSenderImpl::getId(
    const webrtc::RtpSenderInterface* webrtc_sender) {
  return reinterpret_cast<uintptr_t>(webrtc_sender);
}

RTCRtpSenderImpl::RTCRtpSenderImpl(
    webrtc::scoped_refptr<webrtc::PeerConnectionInterface>
        native_peer_connection,
    scoped_refptr<blink::WebRtcMediaStreamTrackAdapterMap> track_map,
    RtpSenderState state)
    : internal_(base::MakeRefCounted<RTCRtpSenderInternal>(
          std::move(native_peer_connection),
          std::move(track_map),
          std::move(state))) {}

RTCRtpSenderImpl::RTCRtpSenderImpl(const RTCRtpSenderImpl& other)
    : internal_(other.internal_) {}

RTCRtpSenderImpl::~RTCRtpSenderImpl() {}

RTCRtpSenderImpl& RTCRtpSenderImpl::operator=(const RTCRtpSenderImpl& other) {
  internal_ = other.internal_;
  return *this;
}

const RtpSenderState& RTCRtpSenderImpl::state() const {
  return internal_->state();
}

void RTCRtpSenderImpl::set_state(RtpSenderState state,
                                 TransceiverStateUpdateMode update_mode) {
  internal_->set_state(std::move(state), update_mode);
}

std::unique_ptr<blink::RTCRtpSenderPlatform> RTCRtpSenderImpl::ShallowCopy()
    const {
  return std::make_unique<RTCRtpSenderImpl>(*this);
}

uintptr_t RTCRtpSenderImpl::Id() const {
  return getId(internal_->state().webrtc_sender().get());
}

webrtc::scoped_refptr<webrtc::DtlsTransportInterface>
RTCRtpSenderImpl::DtlsTransport() {
  return internal_->state().webrtc_dtls_transport();
}

webrtc::DtlsTransportInformation RTCRtpSenderImpl::DtlsTransportInformation() {
  return internal_->state().webrtc_dtls_transport_information();
}

MediaStreamComponent* RTCRtpSenderImpl::Track() const {
  const auto& track_ref = internal_->state().track_ref();
  return track_ref ? track_ref->track() : nullptr;
}

Vector<String> RTCRtpSenderImpl::StreamIds() const {
  const auto& stream_ids = internal_->state().stream_ids();
  Vector<String> wtf_stream_ids(static_cast<wtf_size_t>(stream_ids.size()));
  for (wtf_size_t i = 0; i < stream_ids.size(); ++i) {
    wtf_stream_ids[i] = String::FromUtf8(stream_ids[i]);
  }
  return wtf_stream_ids;
}

void RTCRtpSenderImpl::ReplaceTrack(MediaStreamComponent* with_track,
                                    RTCVoidRequest* request) {
  internal_->ReplaceTrack(
      with_track, CrossThreadBindOnce(&OnReplaceTrackCompleted,
                                      WrapCrossThreadPersistent(request)));
}

std::unique_ptr<blink::RtcDtmfSenderHandler> RTCRtpSenderImpl::GetDtmfSender()
    const {
  return internal_->GetDtmfSender();
}

std::unique_ptr<webrtc::RtpParameters> RTCRtpSenderImpl::GetParameters() const {
  return internal_->GetParameters();
}

void RTCRtpSenderImpl::SetParameters(
    Vector<webrtc::RtpEncodingParameters> encodings,
    std::optional<webrtc::DegradationPreference> degradation_preference,
    blink::RTCVoidRequest* request) {
  internal_->SetParameters(
      std::move(encodings), degradation_preference,
      CrossThreadBindOnce(&OnSetParametersCompleted,
                          WrapCrossThreadPersistent(request)));
}

void RTCRtpSenderImpl::GetStats(RTCStatsReportCallback callback) {
  internal_->GetStats(std::move(callback));
}

void RTCRtpSenderImpl::SetStreams(const Vector<String>& stream_ids) {
  internal_->SetStreams(stream_ids);
}

void RTCRtpSenderImpl::ReplaceTrack(
    MediaStreamComponent* with_track,
    CrossThreadOnceFunction<void(bool)> callback) {
  internal_->ReplaceTrack(with_track, std::move(callback));
}

bool RTCRtpSenderImpl::RemoveFromPeerConnection(
    webrtc::PeerConnectionInterface* pc) {
  return internal_->RemoveFromPeerConnection(pc);
}

void RTCRtpSenderImpl::OnPeerConnectionClosed() {
  internal_->OnPeerConnectionClosed();
}

RTCEncodedAudioStreamTransformer*
RTCRtpSenderImpl::GetEncodedAudioStreamTransformer() const {
  return internal_->GetEncodedAudioStreamTransformer();
}

RTCEncodedVideoStreamTransformer*
RTCRtpSenderImpl::GetEncodedVideoStreamTransformer() const {
  return internal_->GetEncodedVideoStreamTransformer();
}

scoped_refptr<webrtc::EncodedVideoFrameInjectorInterface>
RTCRtpSenderImpl::CreateEncodedVideoFrameInjector(
    webrtc::KeyFrameCallback keyframe_callback,
    webrtc::BitrateInfoCallback bitrate_callback) {
  return internal_->CreateEncodedVideoFrameInjector(
      std::move(keyframe_callback), std::move(bitrate_callback));
}

scoped_refptr<webrtc::EncodedAudioFrameInjectorInterface>
RTCRtpSenderImpl::CreateEncodedAudioFrameInjector(
    webrtc::TargetBitrateCallback bitrate_callback) {
  return internal_->CreateEncodedAudioFrameInjector(
      std::move(bitrate_callback));
}

webrtc::RTCErrorOr<std::unique_ptr<SframeEncryptorAdapter>>
RTCRtpSenderImpl::CreateSframeEncryptor(
    const webrtc::SframeEncryptorInit& init) {
  return internal_->CreateSframeEncryptor(init);
}

webrtc::RTCError RTCRtpSenderImpl::SetSframeEncryptor(
    webrtc::SframeMode mode,
    webrtc::scoped_refptr<webrtc::SframeMediaEncryptorInterface> encryptor) {
  return internal_->SetSframeEncryptor(mode, std::move(encryptor));
}

void RTCRtpSenderImpl::GenerateKeyFrame(
    const String& rid,
    CrossThreadOnceFunction<void(Vector<String>)> on_layers_selected,
    CrossThreadOnceFunction<void(webrtc::RTCError)> on_encoder_error) {
  internal_->GenerateKeyFrame(rid, std::move(on_layers_selected),
                              std::move(on_encoder_error));
}

}  // namespace blink
