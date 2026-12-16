// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_SPEECH_SODA_SPEECH_SOURCE_H_
#define CHROME_BROWSER_TTC_CORE_SPEECH_SODA_SPEECH_SOURCE_H_

#include <stdint.h>

#include <memory>
#include <string>
#include <string_view>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "chrome/browser/ttc/core/speech/speech_source.h"
#include "chrome/services/speech/buildflags/buildflags.h"
#include "components/soda/constants.h"
#include "components/soda/soda_installer.h"
#include "media/mojo/mojom/speech_recognition.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"

#if !BUILDFLAG(ENABLE_SPEECH_SERVICE)
#error "Requires ENABLE_SPEECH_SERVICE."
#endif

class Profile;

namespace media {
class AudioParameters;
struct SpeechRecognitionResult;
}  // namespace media

namespace ttc {

// Desktop `SpeechSource` implementation backed by Chrome's on-device SODA
// SpeechRecognitionService. Emits both partial and final hypotheses (including
// empty finals so callers can retract noise-rescored partials) and observes
// `SodaInstaller` when SODA is still downloading on `Start()`.
class SodaSpeechSource : public SpeechSource,
                         public media::mojom::SpeechRecognitionRecognizerClient,
                         public speech::SodaInstaller::Observer {
 public:
  using SpeechRecognitionContextBinder = base::RepeatingCallback<void(
      mojo::PendingReceiver<media::mojom::SpeechRecognitionContext>)>;

  explicit SodaSpeechSource(Profile& profile);
  ~SodaSpeechSource() override;

  SodaSpeechSource(const SodaSpeechSource&) = delete;
  SodaSpeechSource& operator=(const SodaSpeechSource&) = delete;

  // Test-only factories allowing injection of a fake speech recognition
  // context binder with or without profile SODA readiness observation.
  static std::unique_ptr<SodaSpeechSource> CreateForTesting(
      SpeechRecognitionContextBinder context_binder);
  static std::unique_ptr<SodaSpeechSource> CreateForTesting(
      Profile& profile,
      SpeechRecognitionContextBinder context_binder);

  // SpeechSource:
  void Start(std::string_view locale,
             HypothesisCallback on_hypothesis,
             SegmentResetCallback on_segment_reset,
             UnavailableCallback on_unavailable) override;
  void Stop() override;
  void PushAudioChunk(base::span<const int16_t> pcm_data,
                      const media::AudioParameters& params) override;

  bool is_started_for_testing() const { return is_started_; }
  bool is_recognizer_bound_for_testing() const {
    return recognizer_remote_.is_bound();
  }
  bool is_observing_soda_installer_for_testing() const {
    return soda_installer_observation_.IsObserving();
  }

 private:
  SodaSpeechSource(Profile* profile,
                   bool requires_profile_readiness,
                   SpeechRecognitionContextBinder context_binder);

  void BindContextAndRecognizer();
  void PostUnavailable();
  void HandleUnavailable();

  // media::mojom::SpeechRecognitionRecognizerClient:
  void OnSpeechRecognitionRecognitionEvent(
      const media::SpeechRecognitionResult& result,
      OnSpeechRecognitionRecognitionEventCallback reply) override;
  void OnSpeechRecognitionStopped() override;
  void OnSpeechRecognitionError() override;
  void OnLanguageIdentificationEvent(
      media::mojom::LanguageIdentificationEventPtr event) override;

  // speech::SodaInstaller::Observer:
  void OnSodaInstalled(speech::LanguageCode language_code) override;
  void OnSodaInstallError(speech::LanguageCode language_code,
                          speech::SodaInstaller::ErrorCode error_code) override;
  void OnSodaProgress(speech::LanguageCode language_code,
                      int progress) override;

  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtr<Profile> weak_profile_;
  const bool requires_profile_readiness_;
  SpeechRecognitionContextBinder context_binder_;
  HypothesisCallback on_hypothesis_;
  UnavailableCallback on_unavailable_;
  std::string locale_;
  bool is_started_ = false;
  // Audio duration dropped while waiting for SODA download before the
  // recognizer pipe binds, so audio_end_time stays aligned with pushed audio.
  base::TimeDelta dropped_audio_before_bind_;

  base::ScopedObservation<speech::SodaInstaller,
                          speech::SodaInstaller::Observer>
      soda_installer_observation_{this};

  mojo::Remote<media::mojom::SpeechRecognitionContext> context_remote_;
  mojo::Remote<media::mojom::SpeechRecognitionRecognizer> recognizer_remote_;
  mojo::Receiver<media::mojom::SpeechRecognitionRecognizerClient>
      client_receiver_{this};

  base::WeakPtrFactory<SodaSpeechSource> weak_factory_{this};
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_SPEECH_SODA_SPEECH_SOURCE_H_
