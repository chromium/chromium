// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/android/settings/glic_navigation_utils_android.h"

#include <string>
#include <string_view>

#include "base/android/jni_string.h"
#include "base/check.h"
#include "chrome/browser/profiles/profile.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/glic/android/jni_headers/GlicNavigationUtils_jni.h"

namespace glic {

void ShowGlicSettings(GlicSettingsPage settings_page,
                      std::string_view highlight_field) {
  Java_GlicNavigationUtils_showGlicSettings(jni_zero::AttachCurrentThread(),
                                            static_cast<int>(settings_page),
                                            std::string(highlight_field));
}

void ShowSignIn(Profile* profile, content::WebContents* web_contents) {
  CHECK(profile);
  Java_GlicNavigationUtils_showSignIn(jni_zero::AttachCurrentThread(), profile,
                                      web_contents);
}

}  // namespace glic
