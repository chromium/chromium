// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_ACCESSIBILITY_CAPTIONING_CONTROLLER_H_
#define CONTENT_BROWSER_ACCESSIBILITY_CAPTIONING_CONTROLLER_H_

#include <string>

#include "content/public/android/content_jni_headers/CaptioningController_shared_jni.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {

class WebContents;

// System captioning bridge for Android. Owned by WebContents.
class CaptioningController : public WebContentsObserver,
                             public WebContentsUserData<CaptioningController> {
 public:
  ~CaptioningController() override;

  CaptioningController(const CaptioningController&) = delete;
  CaptioningController& operator=(const CaptioningController&) = delete;

  void SetTextTrackSettings(bool textTracksEnabled,
                            const std::string& textTrackBackgroundColor,
                            const std::string& textTrackFontFamily,
                            const std::string& textTrackFontStyle,
                            const std::string& textTrackFontVariant,
                            const std::string& textTrackTextColor,
                            const std::string& textTrackTextShadow,
                            const std::string& textTrackTextSize);

 private:
  explicit CaptioningController(WebContents* web_contents);
  friend class WebContentsUserData<CaptioningController>;
  WEB_CONTENTS_USER_DATA_KEY_DECL();

  // WebContentsObserver implementation.
  void PrimaryPageChanged(Page& page) override;
  void RenderViewReady() override;

  jni_zero::ScopedJavaLocalRef<JCaptioningController> GetFromWebContents(
      JNIEnv* env,
      WebContents* web_contents);
};

}  // namespace content

#endif  // CONTENT_BROWSER_ACCESSIBILITY_CAPTIONING_CONTROLLER_H_
