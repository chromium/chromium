// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_SERVICES_TTS_MAC_TTS_SERVICE_MAC_H_
#define CONTENT_SERVICES_TTS_MAC_TTS_SERVICE_MAC_H_

#include <cstddef>
#include <cstdint>
#include <memory>

#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "content/common/content_export.h"
#include "content/services/tts_mac/public/mojom/tts_mac.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"

namespace content {

// Utility-process implementation of `tts_mac::mojom::TtsService`, backed by
// macOS `AVSpeechSynthesizer` inside `Sandbox::kTts`.
//
// Sequence-affine: must be constructed, called, and destroyed on a single
// sequence; `AVSpeechSynthesizerDelegate` callbacks from arbitrary system
// threads are marshaled back to that sequence before invoking member methods.
class CONTENT_EXPORT TtsServiceMac final : public tts_mac::mojom::TtsService {
 public:
  explicit TtsServiceMac(
      mojo::PendingReceiver<tts_mac::mojom::TtsService> receiver);
  TtsServiceMac(const TtsServiceMac&) = delete;
  TtsServiceMac& operator=(const TtsServiceMac&) = delete;
  ~TtsServiceMac() override;

  // tts_mac::mojom::TtsService:
  void Speak(
      tts_mac::mojom::TtsUtteranceRequestPtr utterance,
      mojo::PendingRemote<tts_mac::mojom::TtsEventObserver> observer) override;
  void Stop() override;
  void Pause() override;
  void Resume() override;

  // Maps and clamps Web Speech API continuous parameters to valid
  // `AVSpeechUtterance` ranges, safely handling non-finite and extreme values.
  static float MapWebSpeechRateToAVSpeechRate(double web_rate);
  static float MapWebSpeechPitchToAVSpeechPitch(double web_pitch);
  static float MapWebSpeechVolumeToAVSpeechVolume(double web_volume);

  // Called on the service sequence by `ChromeTtsServiceDelegate`.
  void OnDidStart(uint64_t generation);
  void OnDidFinish(uint64_t generation);
  void OnDidCancel(uint64_t generation);
  void OnWillSpeakRange(uint64_t generation,
                        size_t char_index,
                        size_t char_length);

 private:
  struct ObjCStorage;

  SEQUENCE_CHECKER(sequence_checker_);

  std::unique_ptr<ObjCStorage> objc_storage_;
  // Monotonically increasing generation IDs assigned to each utterance starting
  // at 1 so valid generations are always non-zero; `active_generation_ == 0`
  // indicates no active utterance.
  uint64_t next_generation_ = 1;
  uint64_t active_generation_ = 0;
  size_t active_utf16_length_ = 0;
  bool started_ = false;
  // Whether the active utterance has been paused and not resumed since.
  bool paused_ = false;
  mojo::Remote<tts_mac::mojom::TtsEventObserver> observer_;
  mojo::Receiver<tts_mac::mojom::TtsService> receiver_;
  base::WeakPtrFactory<TtsServiceMac> weak_factory_{this};
};

}  // namespace content

#endif  // CONTENT_SERVICES_TTS_MAC_TTS_SERVICE_MAC_H_
