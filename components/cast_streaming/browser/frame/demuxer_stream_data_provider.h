// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CAST_STREAMING_BROWSER_FRAME_DEMUXER_STREAM_DATA_PROVIDER_H_
#define COMPONENTS_CAST_STREAMING_BROWSER_FRAME_DEMUXER_STREAM_DATA_PROVIDER_H_

#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "components/cast_streaming/browser/common/demuxer_stream_client.h"
#include "components/cast_streaming/common/frame/demuxer_stream_traits.h"
#include "components/cast_streaming/common/public/mojom/demuxer_connector.mojom.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/system/data_pipe.h"

namespace cast_streaming {

// Forward declarations of concrete types. Definitions to follow.
template <typename TMojoReceiverType>
class DemuxerStreamDataProvider;

using AudioDemuxerStreamDataProvider =
    DemuxerStreamDataProvider<mojom::AudioBufferRequester>;
using VideoDemuxerStreamDataProvider =
    DemuxerStreamDataProvider<mojom::VideoBufferRequester>;

// Helper class to simplify responding to calls made over AudioBufferRequester
// and VideoBufferRequester mojo APIs.
//
// |TMojoReceiverType| is the interface used for requesting data buffers.
// Currently expected to be either AudioBufferRequester or VideoBufferRequester.
template <typename TMojoReceiverType>
class DemuxerStreamDataProvider : public DemuxerStreamTraits<TMojoReceiverType>,
                                  public TMojoReceiverType {
 public:
  // See DemuxerStreamTraits for further details on these types.
  using Traits = DemuxerStreamTraits<TMojoReceiverType>;
  using GetBufferResponseType = typename Traits::GetBufferResponseType;
  using StreamInfoType = typename Traits::StreamInfoType;
  using ConfigType = typename Traits::ConfigType;

  // The callback type which will be used to request a new buffer be read. The
  // callback is expected to call ProvideBuffer() once a buffer is available.
  // The callback parameter provided when calling a RequestBufferCB is to be
  // called if there no buffers available for reading at time of calling.
  using RequestBufferCB = base::RepeatingCallback<void(base::OnceClosure)>;

  // |request_buffer| is the callback which will be used to request a new
  // buffer be read. The callback is expected to call ProvideBuffer() once a
  // buffer is available.
  DemuxerStreamDataProvider(
      mojo::PendingReceiver<TMojoReceiverType> pending_receiver,
      RequestBufferCB request_buffer,
      base::OnceClosure on_mojo_disconnect,
      ConfigType config)
      : config_(std::move(config)),
        request_buffer_(std::move(request_buffer)),
        on_mojo_disconnect_(std::move(on_mojo_disconnect)),
        receiver_(this, std::move(pending_receiver)),
        bitstream_enable_weak_factory_(this),
        weak_factory_(this) {
    receiver_.set_disconnect_handler(base::BindOnce(
        &DemuxerStreamDataProvider::OnFatalError, weak_factory_.GetWeakPtr()));
  }

  // Sets the new config to be passed to the renderer process as part of the
  // response to the ongoing GetBuffer() request.
  void OnNewStreamInfo(ConfigType config,
                       mojo::ScopedDataPipeConsumerHandle handle) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    is_new_stream_info_pending_ = false;
    config_ = std::move(config);
    next_stream_info_ =
        StreamInfoType::element_type::New(config_, std::move(handle));
    if (current_callback_) {
      is_buffer_request_deferred_ = false;
      std::move(current_callback_)
          .Run(GetBufferResponseType::element_type::NewStreamInfo(
              std::move(next_stream_info_)));
    }
  }

  // Stops reading frames until a new StreamInfo has been applied by a call to
  // OnNewStreamInfo().
  void WaitForNewStreamInfo() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    is_new_stream_info_pending_ = true;
    // A pending mirroring preload would block the first remoting read.
    preload_buffer_cb_.Reset();
    bitstream_enable_weak_factory_.InvalidateWeakPtrs();
    is_bitstream_enable_in_progress_ = false;
    is_buffer_request_deferred_ = false;
    if (current_callback_) {
      std::move(current_callback_).Run(nullptr);
    }
  }

  // Sets the buffer to be passed to the renderer process as part of the
  // response to the ongoing GetBuffer() request.
  void ProvideBuffer(media::mojom::DecoderBufferPtr buffer) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

    // Only occurs on a FlushUntil() call. If preloading is ongoing, that will
    // occur as part of the next GetBuffer() call.
    if (!buffer) {
      is_buffer_request_deferred_ = false;
      if (current_callback_) {
        std::move(current_callback_).Run(nullptr);
      }
      return;
    }

    if (preload_buffer_cb_) {
      std::move(preload_buffer_cb_).Run(std::move(buffer));
      if (current_callback_) {
        request_buffer_.Run(base::BindOnce(
            &DemuxerStreamClient::OnNoBuffersAvailable, client_));
      }
      return;
    }

    CHECK(current_callback_, base::NotFatalUntil::M163);
    CHECK(!next_stream_info_, base::NotFatalUntil::M163);
    is_buffer_request_deferred_ = false;
    std::move(current_callback_)
        .Run(GetBufferResponseType::element_type::NewBuffer(std::move(buffer)));
  }

  const ConfigType& config() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return config_;
  }

  void SetClient(base::WeakPtr<DemuxerStreamClient> client) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (client_ && client_.get() == client.get()) {
      return;
    }
    bitstream_enable_weak_factory_.InvalidateWeakPtrs();
    is_bitstream_enable_in_progress_ = false;
    is_buffer_request_deferred_ = false;
    auto pending_cbs = std::exchange(pending_bitstream_enable_cbs_, {});
    client_ = std::move(client);
    if (client_ && is_bitstream_converter_enabled_) {
      // Replay the renderer's earlier EnableBitstreamConverter() request on the
      // new client. During mirroring `client_` was null so the call was
      // dropped, and DecoderStream does not re-issue it on config changes.
      pending_bitstream_enable_cbs_ = std::move(pending_cbs);
      StartEnableBitstreamConverter();
      return;
    }
    for (auto& cb : pending_cbs) {
      if (cb) {
        std::move(cb).Run(true);
      }
    }
  }

  // Pre-loads a buffer before receiving any calls from the DemuxerStream, then
  // returns it via |callback|.
  using PreloadBufferCB =
      base::OnceCallback<void(media::mojom::DecoderBufferPtr)>;
  void PreloadBuffer(PreloadBufferCB callback) {
    // Check if another preload call is already in progress. This should only
    // occur if a new config was received before the old preload call could be
    // completed.
    if (preload_buffer_cb_) {
      DLOG(WARNING) << "Overwriting previous preload_buffer_cb_";
    }

    CHECK(!current_callback_, base::NotFatalUntil::M163);
    preload_buffer_cb_ = std::move(callback);
    request_buffer_.Run(
        base::BindOnce(&DemuxerStreamClient::OnNoBuffersAvailable, client_));
  }

 private:
  using EnableBitstreamConverterCallback =
      typename TMojoReceiverType::EnableBitstreamConverterCallback;
  using GetBufferCallback = typename TMojoReceiverType::GetBufferCallback;

  void OnFatalError() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (client_) {
      client_->OnError();
    }
    if (on_mojo_disconnect_) {
      std::move(on_mojo_disconnect_).Run();
    }
  }

  void StartEnableBitstreamConverter() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    CHECK(client_, base::NotFatalUntil::M163);
    CHECK(!is_bitstream_enable_in_progress_, base::NotFatalUntil::M163);
    is_bitstream_enable_in_progress_ = true;
    client_->EnableBitstreamConverter(
        base::BindOnce(&DemuxerStreamDataProvider::OnBitstreamConverterEnabled,
                       bitstream_enable_weak_factory_.GetWeakPtr()));
  }

  void OnBitstreamConverterEnabled(bool success) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    is_bitstream_enable_in_progress_ = false;
    const bool had_deferred_request =
        std::exchange(is_buffer_request_deferred_, false);
    auto pending_cbs = std::exchange(pending_bitstream_enable_cbs_, {});
    const bool had_mojo_caller = !pending_cbs.empty();
    for (auto& cb : pending_cbs) {
      if (cb) {
        std::move(cb).Run(success);
      }
    }
    if (!success) {
      // When a Mojo caller was waiting, FrameInjectingDemuxer disconnects on
      // failure; otherwise tear down the session directly.
      if (!had_mojo_caller) {
        OnFatalError();
      }
      return;
    }
    if (had_deferred_request && current_callback_ &&
        !is_new_stream_info_pending_ && !next_stream_info_ &&
        !preload_buffer_cb_) {
      request_buffer_.Run(
          base::BindOnce(&DemuxerStreamClient::OnNoBuffersAvailable, client_));
    }
  }

  // TMojoReceiverType implementation.
  void GetBuffer(GetBufferCallback callback) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

    if (current_callback_) {
      // This should never occur if the API is being used as intended, as only
      // one GetBuffer() call should be ongoing at a time.
      mojo::ReportBadMessage(
          "Multiple calls made to BufferRequester::GetBuffer()");
      return;
    }

    current_callback_ = std::move(callback);
    if (is_new_stream_info_pending_) {
      std::move(current_callback_).Run(nullptr);
      return;
    }

    if (next_stream_info_) {
      std::move(current_callback_)
          .Run(GetBufferResponseType::element_type::NewStreamInfo(
              std::move(next_stream_info_)));
      return;
    }

    // If preloading is already ongoing, then a new buffer request isn't needed.
    // Instead just continue the preloading callback which will call this
    // upon completion.
    if (!preload_buffer_cb_) {
      if (is_bitstream_enable_in_progress_) {
        is_buffer_request_deferred_ = true;
      } else {
        request_buffer_.Run(base::BindOnce(
            &DemuxerStreamClient::OnNoBuffersAvailable, client_));
      }
    }
  }

  void EnableBitstreamConverter(
      EnableBitstreamConverterCallback callback) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    is_bitstream_converter_enabled_ = true;
    if (!client_) {
      std::move(callback).Run(true);
      LOG(WARNING)
          << "EnableBitstreamConverter() called when no client was available";
      return;
    }
    pending_bitstream_enable_cbs_.push_back(std::move(callback));
    if (!is_bitstream_enable_in_progress_) {
      StartEnableBitstreamConverter();
    }
  }

  // Set by WaitForNewStreamInfo() to signify that a new StreamInfo is expected
  // and all GetBuffer() calls prior to this change should be blocked.
  bool is_new_stream_info_pending_ = false;

  // Set once the renderer requests bitstream conversion, so we can replay it
  // when attaching a new remoting client later.
  bool is_bitstream_converter_enabled_ = false;
  bool is_bitstream_enable_in_progress_ = false;
  bool is_buffer_request_deferred_ = false;

  PreloadBufferCB preload_buffer_cb_;

  // The most recently set config.
  ConfigType config_;

  // The stream info to be sent to the remote upon its next GetBuffer() call,
  // or empty.
  StreamInfoType next_stream_info_;

  // The callback associated with the most recent GetBuffer() call.
  GetBufferCallback current_callback_;

  std::vector<EnableBitstreamConverterCallback> pending_bitstream_enable_cbs_;

  // Callback to request a new buffer be read from the receiver.
  RequestBufferCB request_buffer_;

  // Client to use when the associated DemuxerStream requires an action be
  // performed.
  base::WeakPtr<DemuxerStreamClient> client_;

  // Callback called upon a mojo disconnection.
  base::OnceClosure on_mojo_disconnect_;

  SEQUENCE_CHECKER(sequence_checker_);

  mojo::Receiver<TMojoReceiverType> receiver_;

  base::WeakPtrFactory<DemuxerStreamDataProvider>
      bitstream_enable_weak_factory_;
  base::WeakPtrFactory<DemuxerStreamDataProvider> weak_factory_;
};

}  // namespace cast_streaming

#endif  // COMPONENTS_CAST_STREAMING_BROWSER_FRAME_DEMUXER_STREAM_DATA_PROVIDER_H_
