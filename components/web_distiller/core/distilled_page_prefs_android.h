// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_WEB_DISTILLER_CORE_DISTILLED_PAGE_PREFS_ANDROID_H_
#define COMPONENTS_WEB_DISTILLER_CORE_DISTILLED_PAGE_PREFS_ANDROID_H_

#include <stdint.h>

#include "base/memory/raw_ptr.h"
#include "components/web_distiller/core/android/jni_headers/DistilledPagePrefs_shared_jni.h"
#include "components/web_distiller/core/distilled_page_prefs.h"
#include "third_party/jni_zero/jni_zero.h"

namespace web_distiller {
namespace android {

class DistilledPagePrefsObserverAndroid;

class DistilledPagePrefsAndroid {
 public:
  DistilledPagePrefsAndroid(jni_zero::JavaRef<JDistilledPagePrefs> obj,
                            DistilledPagePrefs* distilled_page_prefs_ptr);

  DistilledPagePrefsAndroid(const DistilledPagePrefsAndroid&) = delete;
  DistilledPagePrefsAndroid& operator=(const DistilledPagePrefsAndroid&) =
      delete;

  virtual ~DistilledPagePrefsAndroid();
  void Destroy();
  void SetFontFamily(int32_t font_family);
  int32_t GetFontFamily();
  void SetUserPrefTheme(int32_t theme);
  void SetDefaultTheme(int32_t theme);
  int32_t GetTheme();
  void SetUserPrefFontScaling(float scaling);
  void SetDefaultFontScaling(float scaling);
  float GetFontScaling();
  void SetLinksEnabled(bool enabled);
  bool GetLinksEnabled();

  void AddObserver(DistilledPagePrefsObserverAndroid* obs);
  void RemoveObserver(DistilledPagePrefsObserverAndroid* obs);

 private:
  raw_ptr<DistilledPagePrefs> distilled_page_prefs_;
};

class DistilledPagePrefsObserverAndroid : public DistilledPagePrefs::Observer {
 public:
  explicit DistilledPagePrefsObserverAndroid(
      jni_zero::JavaRef<JDistilledPagePrefs_DistilledPagePrefsObserverWrapper>
          obj);
  ~DistilledPagePrefsObserverAndroid() override;

  // DistilledPagePrefs::Observer implementation.
  void OnChangeFontFamily(mojom::FontFamily new_font_family) override;
  void OnChangeTheme(mojom::Theme new_theme,
                     ThemeSettingsUpdateSource source) override;
  void OnChangeFontScaling(float scaling) override;
  void OnChangeLinksEnabled(bool enabled) override;

 private:
  jni_zero::ScopedJavaGlobalRef<
      JDistilledPagePrefs_DistilledPagePrefsObserverWrapper>
      java_ref_;
};

}  // namespace android
}  // namespace web_distiller

#endif  // COMPONENTS_WEB_DISTILLER_CORE_DISTILLED_PAGE_PREFS_ANDROID_H_
