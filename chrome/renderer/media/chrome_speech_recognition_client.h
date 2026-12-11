// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_RENDERER_MEDIA_CHROME_SPEECH_RECOGNITION_CLIENT_H_
#define CHROME_RENDERER_MEDIA_CHROME_SPEECH_RECOGNITION_CLIENT_H_

#include <cstddef>
#include <memory>
#include <optional>
#include <string>

#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/synchronization/lock.h"
#include "base/time/time.h"
#include "content/public/renderer/render_frame_observer.h"
#include "media/base/audio_buffer.h"
#include "media/base/speech_recognition_client.h"
#include "media/mojo/common/audio_data_s16_converter.h"
#include "media/mojo/mojom/speech_recognition.mojom.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"

namespace content {
class RenderFrame;
}  // namespace content

namespace media {
class ReconfigurableAudioBusPoolImpl;
}  // namespace media

// Forwards rendered audio from a RenderFrame to the speech recognition service.
//
// Threading and synchronization:
// - Constructed, destroyed, and interacted with via Mojo and lifecycle hooks
//   (Initialize, Reset, Reconfigure, OnRecognizerBound,
//   AddAudioBusOnMainSequence, SendAudioToSpeechRecognitionService,
//   OnRecognizerDisconnected, SpeechRecognition*Changed) on the owning main
//   sequence.
// - AddAudio(const media::AudioBus&) is called on the real-time audio rendering
//   thread (never concurrently with Reconfigure()); it must not block or
//   allocate, so it probes `lock_` via AutoTryLock and acquires buffers from
//   `audio_bus_pool_` via TryGetAudioBus().
// - AddAudio(scoped_refptr<media::AudioBuffer>, ...) is called on the media
//   sequence (a single caller sequence per instance). An instance uses only one
//   AddAudio() overload, so inherited media::AudioDataS16Converter state is
//   never accessed concurrently.
// - `lock_` guards cross-thread state shared among these sequences:
//   `is_recognizer_bound_`, `on_ready_callback_`, `is_multichannel_supported_`,
//   and pending AudioBuffer tracking (`pending_audio_buffer_duration_`,
//   `pending_audio_buffer_count_`, `dropped_audio_buffer_`).
class ChromeSpeechRecognitionClient
    : public content::RenderFrameObserver,
      public media::SpeechRecognitionClient,
      public media::mojom::SpeechRecognitionBrowserObserver,
      public media::AudioDataS16Converter {
 public:
  // Callback posting converted audio to SendAudioToSpeechRecognitionService()
  // on the main sequence. `media_start_pts` is std::nullopt when audio is
  // contiguous with the previous buffer or has no presentation timestamp.
  // `tracked_duration` is non-null only for the AddAudio(AudioBuffer) path and
  // decrements the pending AudioBuffer accounting under `lock_`; std::nullopt
  // indicates the AddAudio(AudioBus) path, which is bounded by
  // `audio_bus_pool_`.
  using SendAudioToSpeechRecognitionServiceCallback =
      base::RepeatingCallback<void(
          media::mojom::AudioDataS16Ptr audio_data,
          std::optional<base::TimeDelta> media_start_pts,
          std::optional<base::TimeDelta> tracked_duration)>;
  using InitializeCallback = base::RepeatingCallback<void()>;

  explicit ChromeSpeechRecognitionClient(content::RenderFrame* render_frame);
  ChromeSpeechRecognitionClient(const ChromeSpeechRecognitionClient&) = delete;
  ChromeSpeechRecognitionClient& operator=(
      const ChromeSpeechRecognitionClient&) = delete;
  ~ChromeSpeechRecognitionClient() override;

  // content::RenderFrameObserver
  void OnDestruct() override;

  // media::SpeechRecognitionClient
  void AddAudio(scoped_refptr<media::AudioBuffer> buffer,
                std::optional<base::TimeDelta> media_start_pts) override;

  // Must call Reconfigure() first and can't be called concurrently with
  // Reconfigure().
  void AddAudio(const media::AudioBus& audio_bus) override;

  bool IsSpeechRecognitionAvailable() override;
  void SetOnReadyCallback(
      SpeechRecognitionClient::OnReadyCallback callback) override;

  // Must be called on the main owning sequence. Must be called before the first
  // call to AddAudio(media::AudioBus*), cannot be called concurrently with
  // AddAudio().
  void Reconfigure(const media::AudioParameters& audio_parameters) override;

  // Callback executed when the recognizer is bound. Sets the flag indicating
  // whether the speech recognition service supports multichannel audio.
  void OnRecognizerBound(bool is_multichannel_supported);

  // media::mojom::SpeechRecognitionBrowserObserver
  void SpeechRecognitionAvailabilityChanged(
      bool is_speech_recognition_available) override;
  void SpeechRecognitionLanguageChanged(const std::string& language) override;
  void SpeechRecognitionMaskOffensiveWordsChanged(
      bool mask_offensive_words) override;

 private:
  using AddAudioCallback = base::RepeatingCallback<
      void(std::unique_ptr<media::AudioBus>, int, media::ChannelLayout)>;

  // Initialize the speech recognition client and construct all of the mojo
  // pipes.
  void Initialize();

  // Resets the mojo pipe to the speech recognition recognizer and speech
  // recognition service. Maintains the pipe to the browser so that it may be
  // notified when to reinitialize the pipes.
  void Reset();

  // Processes an audio bus on on the main sequence.
  void AddAudioBusOnMainSequence(std::unique_ptr<media::AudioBus> audio_bus,
                                 int sample_rate,
                                 media::ChannelLayout channel_layout);

  // Sends converted audio to `speech_recognition_recognizer_` on the main
  // sequence. `media_start_pts` is std::nullopt when audio is contiguous with
  // the previous buffer or no presentation timestamp is available. When
  // `tracked_duration` is non-null (AddAudio(AudioBuffer) path), decrements
  // `pending_audio_buffer_duration_` and `pending_audio_buffer_count_` under
  // `lock_`; when std::nullopt (AddAudio(AudioBus) path), no AudioBuffer
  // accounting update is performed because `audio_bus_pool_` bounds in-flight
  // buffers.
  void SendAudioToSpeechRecognitionService(
      media::mojom::AudioDataS16Ptr audio_data,
      std::optional<base::TimeDelta> media_start_pts,
      std::optional<base::TimeDelta> tracked_duration);

  // Called when the speech recognition context or the speech recognition
  // recognizer is disconnected. Sends an error message to the UI and halts
  // future transcriptions.
  void OnRecognizerDisconnected();

  ChromeSpeechRecognitionClient::InitializeCallback initialize_callback_;

  base::RepeatingClosure reset_callback_;

  // Sends audio to the speech recognition thread on the renderer thread.
  SendAudioToSpeechRecognitionServiceCallback send_audio_callback_;

  mojo::Receiver<media::mojom::SpeechRecognitionBrowserObserver>
      speech_recognition_availability_observer_{this};
  mojo::Remote<media::mojom::SpeechRecognitionClientBrowserInterface>
      speech_recognition_client_browser_interface_;

  mojo::Remote<media::mojom::SpeechRecognitionContext>
      speech_recognition_context_;
  mojo::Remote<media::mojom::SpeechRecognitionRecognizer>
      speech_recognition_recognizer_;

  AddAudioCallback add_audio_on_main_sequence_callback_;
  std::unique_ptr<media::ReconfigurableAudioBusPoolImpl> audio_bus_pool_;
  SEQUENCE_CHECKER(main_sequence_checker_);

  // Cached audio parameters used with media::AudioBus.
  media::AudioParameters audio_parameters_;

  // Protects state accessed concurrently from the main, media, and audio
  // rendering threads.
  mutable base::Lock lock_;

  // Whether all mojo pipes are bound to the speech recognition service.
  bool is_recognizer_bound_ GUARDED_BY(lock_) = false;

  media::SpeechRecognitionClient::OnReadyCallback on_ready_callback_
      GUARDED_BY(lock_);

  // A flag indicating whether the speech recognition service supports
  // multichannel audio.
  bool is_multichannel_supported_ GUARDED_BY(lock_) = false;

  // Tracks decoded audio queued from
  // AddAudio(scoped_refptr<media::AudioBuffer>, ...) to the main sequence to
  // prevent unbounded task queue growth if the main sequence stalls.
  base::TimeDelta pending_audio_buffer_duration_ GUARDED_BY(lock_);
  size_t pending_audio_buffer_count_ GUARDED_BY(lock_) = 0;

  // Tracks whether an AudioBuffer was dropped so the next forwarded buffer
  // resends its media_start_pts if omitted.
  bool dropped_audio_buffer_ GUARDED_BY(lock_) = false;

  base::WeakPtrFactory<ChromeSpeechRecognitionClient> weak_factory_{this};
};

#endif  // CHROME_RENDERER_MEDIA_CHROME_SPEECH_RECOGNITION_CLIENT_H_
