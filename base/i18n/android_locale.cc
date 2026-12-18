// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/i18n/android_locale.h"

#include <optional>
#include <string>
#include <string_view>

#include "base/android/jni_string.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/tag_converters.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "base/base_jni/LocaleUtils_jni.h"

namespace base::i18n {

std::string GetAndroidDefaultCountryCode() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return Java_LocaleUtils_getDefaultCountryCode(env);
}

LanguageTag GetAndroidDefaultLocale() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  std::string locale_str = Java_LocaleUtils_getDefaultLocaleString(env);

  // The default java.util.Locale is not guaranteed to map to a well-formed
  // BCP 47 language tag. Apps (notably WebView host apps) can call
  // Locale.setDefault() with arbitrary values, e.g. Locale.ROOT (-> ""),
  // new Locale("", "US") (-> "-US") or new Locale("en", "USA") (-> "en-USA").
  if (std::optional<LanguageTag> tag = GetLanguageTagFromString(locale_str)) {
    return *tag;
  }

  // Try to salvage the language subtag alone (e.g. "en" from "en-USA").
  std::string_view language =
      std::string_view(locale_str).substr(0, locale_str.find('-'));
  if (std::optional<LanguageTag> tag = GetLanguageTagFromString(language)) {
    return *tag;
  }

  return GetKnownLanguageTag("en-US");
}

}  // namespace base::i18n

DEFINE_JNI(LocaleUtils)
