// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CONTENT_SETTINGS_ANDROID_CONTENT_SETTINGS_OBSERVER_ANDROID_H_
#define COMPONENTS_CONTENT_SETTINGS_ANDROID_CONTENT_SETTINGS_OBSERVER_ANDROID_H_

#include "base/scoped_observation.h"
#include "components/content_settings/android/content_settings_jni_headers/ContentSettingsObserver_shared_jni.h"
#include "components/content_settings/core/browser/content_settings_observer.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings_pattern.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content_settings {

class AndroidObserver : public Observer {
 public:
  AndroidObserver(
      jni_zero::JavaRef<JContentSettingsObserver> obj,
      jni_zero::JavaRef<JBrowserContextHandle> jbrowser_context_handle);

  ~AndroidObserver() override;

  // content_settings::Observer:
  void OnContentSettingChanged(
      const ContentSettingsPattern& primary_pattern,
      const ContentSettingsPattern& secondary_pattern,
      ContentSettingsTypeSet content_type_set) override;

 private:
  jni_zero::ScopedJavaGlobalRef<JContentSettingsObserver> jobject_;
  base::ScopedObservation<HostContentSettingsMap, content_settings::Observer>
      content_settings_observation_{this};
};

}  // namespace content_settings

#endif  // COMPONENTS_CONTENT_SETTINGS_ANDROID_CONTENT_SETTINGS_OBSERVER_ANDROID_H_
