// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_FILTERS_MAC_AUDIO_TOOLBOX_AUDIO_DECODER_H_
#define MEDIA_FILTERS_MAC_AUDIO_TOOLBOX_AUDIO_DECODER_H_

#include <AudioToolbox/AudioToolbox.h>

#include <memory>
#include <optional>
#include <vector>

#include "base/apple/scoped_typeref.h"
#include "base/memory/free_deleter.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_decoder.h"
#include "media/base/audio_decoder_config.h"
#include "media/base/audio_discard_helper.h"
#include "media/base/channel_layout.h"
#include "media/base/media_export.h"
#include "media/formats/mp4/usac.rs.h"

namespace media {

class LimitingAudioQueue;
class MediaLog;

// Audio decoder based on macOS's AudioToolbox API. The AudioToolbox
// API is required to decode codecs that aren't supported by Chromium.
class MEDIA_EXPORT AudioToolboxAudioDecoder : public AudioDecoder {
 public:
  explicit AudioToolboxAudioDecoder(std::unique_ptr<MediaLog> media_log);

  AudioToolboxAudioDecoder(const AudioToolboxAudioDecoder&) = delete;
  AudioToolboxAudioDecoder& operator=(const AudioToolboxAudioDecoder&) = delete;

  ~AudioToolboxAudioDecoder() override;

  // AudioDecoder implementation.
  AudioDecoderType GetDecoderType() const override;
  void Initialize(const AudioDecoderConfig& config,
                  CdmContext* cdm_context,
                  InitCB init_cb,
                  const OutputCB& output_cb,
                  const WaitingCB& waiting_cb) override;
  void Decode(scoped_refptr<DecoderBuffer> buffer, DecodeCB decode_cb) override;
  void Reset(base::OnceClosure reset_cb) override;
  bool NeedsBitstreamConversion() const override;

 private:
  struct ScopedAudioConverterRefTraits {
    static AudioConverterRef InvalidValue() { return nullptr; }
    static AudioConverterRef Retain(AudioConverterRef converter);
    static void Release(AudioConverterRef converter);
  };
  using ScopedAudioConverterRef =
      base::apple::ScopedTypeRef<AudioConverterRef,
                                 ScopedAudioConverterRefTraits>;

  bool CreateDecoder(const AudioDecoderConfig& config);
  bool SetOutputChannelLayout(AudioConverterRef converter,
                              ChannelLayout channel_layout,
                              int channels);
  bool ConfigureUsacConverter(AudioConverterRef converter,
                              const std::vector<uint8_t>& magic_cookie);
  bool RecreateUsacDecoder(const mp4::UsacConfig& new_config);

  void OnOutputReady(AudioDiscardHelper::TimeInfo time_info,
                     scoped_refptr<AudioBuffer> output_buffer);

  std::unique_ptr<MediaLog> media_log_;

  // "Converter" for turning encoded samples into raw audio.
  ScopedAudioConverterRef decoder_;

  // Initial and active USAC configurations for xHE-AAC streams.
  std::optional<mp4::UsacConfig> initial_usac_config_;
  std::optional<mp4::UsacConfig> usac_config_;
  bool usac_config_changed_ = false;

  // Fixed output stream parameters established in CreateDecoder().
  ChannelLayout channel_layout_ = CHANNEL_LAYOUT_UNSUPPORTED;
  int sample_rate_ = 0;
  int channels_ = 0;

  // Callback that delivers output frames.
  OutputCB output_cb_;

  std::unique_ptr<AudioDiscardHelper> discard_helper_;

  std::unique_ptr<LimitingAudioQueue> limiter_queue_;

  // Staging structures for receiving decoded data.
  std::unique_ptr<AudioBus> output_bus_;
  std::unique_ptr<AudioBufferList, base::FreeDeleter> output_buffer_list_;

  // Keeps track of the last input timestamp to use for output generated during
  // flush (EOS).
  base::TimeDelta last_input_timestamp_ = kNoTimestamp;
};

}  // namespace media

#endif  // MEDIA_FILTERS_MAC_AUDIO_TOOLBOX_AUDIO_DECODER_H_
