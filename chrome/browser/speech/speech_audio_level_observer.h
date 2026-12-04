// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SPEECH_SPEECH_AUDIO_LEVEL_OBSERVER_H_
#define CHROME_BROWSER_SPEECH_SPEECH_AUDIO_LEVEL_OBSERVER_H_

#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "content/public/browser/web_contents_user_data.h"

namespace speech {

// Per-WebContents relay for live speech recognition audio levels on the UI
// thread.
class SpeechAudioLevelObserver
    : public content::WebContentsUserData<SpeechAudioLevelObserver> {
 public:
  class Observer : public base::CheckedObserver {
   public:
    // Called on the UI thread with the normalized speech audio `level` in
    // [0.0, 1.0], where 0.0 represents silence or the ambient noise floor.
    virtual void OnSpeechAudioLevelChanged(float level) = 0;
  };

  SpeechAudioLevelObserver(const SpeechAudioLevelObserver&) = delete;
  SpeechAudioLevelObserver& operator=(const SpeechAudioLevelObserver&) = delete;
  ~SpeechAudioLevelObserver() override;

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);
  void NotifySpeechAudioLevelChanged(float level);

 private:
  friend class content::WebContentsUserData<SpeechAudioLevelObserver>;
  explicit SpeechAudioLevelObserver(content::WebContents* contents);

  base::ObserverList<Observer> observers_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace speech

#endif  // CHROME_BROWSER_SPEECH_SPEECH_AUDIO_LEVEL_OBSERVER_H_
