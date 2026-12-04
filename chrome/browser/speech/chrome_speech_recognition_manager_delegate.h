// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SPEECH_CHROME_SPEECH_RECOGNITION_MANAGER_DELEGATE_H_
#define CHROME_BROWSER_SPEECH_CHROME_SPEECH_RECOGNITION_MANAGER_DELEGATE_H_

#include <string>

#include "base/containers/flat_map.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/time/time.h"
#endif
#include "content/public/browser/speech_recognition_event_listener.h"
#include "content/public/browser/speech_recognition_manager_delegate.h"
#include "content/public/browser/speech_recognition_session_config.h"

namespace content {
struct GlobalRenderFrameHostId;
}  // namespace content

namespace url {
class Origin;
}  // namespace url

namespace speech {

// This is Chrome's implementation of the SpeechRecognitionManagerDelegate
// interface.
class ChromeSpeechRecognitionManagerDelegate
    : public content::SpeechRecognitionManagerDelegate,
      public content::SpeechRecognitionEventListener {
 public:
  friend class ChromeSpeechRecognitionTest;

  ChromeSpeechRecognitionManagerDelegate();

  ChromeSpeechRecognitionManagerDelegate(
      const ChromeSpeechRecognitionManagerDelegate&) = delete;
  ChromeSpeechRecognitionManagerDelegate& operator=(
      const ChromeSpeechRecognitionManagerDelegate&) = delete;

  ~ChromeSpeechRecognitionManagerDelegate() override;

#if BUILDFLAG(IS_ANDROID)
  // Maps `volume` and `noise_volume` (each in [0.0, 1.0]) to a
  // speech-above-noise level in [0.0, 1.0], mapping levels at or below
  // `noise_volume` to 0.0.
  static float NormalizeSpeechAudioLevel(float volume, float noise_volume);
#endif  // BUILDFLAG(IS_ANDROID)

 protected:
  // SpeechRecognitionEventListener methods.
  void OnRecognitionStart(int session_id) override;
  void OnAudioStart(int session_id) override;
  void OnSoundStart(int session_id) override;
  void OnSoundEnd(int session_id) override;
  void OnAudioEnd(int session_id) override;
  void OnRecognitionEnd(int session_id) override;
  void OnRecognitionResults(
      int session_id,
      const std::vector<media::mojom::WebSpeechRecognitionResultPtr>& result)
      override;
  void OnRecognitionError(
      int session_id,
      const media::mojom::SpeechRecognitionError& error) override;
  void OnAudioLevelsChange(int session_id,
                           float volume,
                           float noise_volume) override;

  // SpeechRecognitionManagerDelegate methods.
  void CheckRecognitionIsAllowed(
      int session_id,
      base::OnceCallback<void(bool ask_user, bool is_allowed)> callback)
      override;
  content::SpeechRecognitionEventListener* GetEventListener() override;
#if !BUILDFLAG(IS_ANDROID)
  base::flat_map<std::string, std::string> GetRoutingParams(
      const url::Origin& origin) override;
  // This will bind to the Speech Recognition Service if available.
  void BindSpeechRecognitionContext(
      mojo::PendingReceiver<media::mojom::SpeechRecognitionContext> receiver,
      const std::string& language,
      const content::GlobalRenderFrameHostId& render_frame_host_id) override;
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
  virtual void ForwardAudioLevelToUI(int session_id, float level);
#endif  // BUILDFLAG(IS_ANDROID)

 private:
  // Checks for mojom::ViewType::kTabContents host in the UI thread and notifies
  // back the result in the IO thread through |callback|.
  static void CheckRenderFrameType(
      base::OnceCallback<void(bool ask_user, bool is_allowed)> callback,
      content::GlobalRenderFrameHostId global_id);

#if BUILDFLAG(IS_ANDROID)
  struct SessionAudioLevelState {
    float noise_baseline = -1.0f;
    float last_notified_level = -1.0f;
    base::TimeTicks last_update_time;
    bool is_capturing_sound = false;
  };

  void ResetAudioLevelState(int session_id, bool erase_session);

  // Keyed by speech recognition `session_id`; accessed exclusively on the IO
  // thread.
  base::flat_map<int, SessionAudioLevelState> audio_level_states_;
#endif  // BUILDFLAG(IS_ANDROID)
};

}  // namespace speech

#endif  // CHROME_BROWSER_SPEECH_CHROME_SPEECH_RECOGNITION_MANAGER_DELEGATE_H_
