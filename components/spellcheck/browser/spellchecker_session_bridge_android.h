// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SPELLCHECK_BROWSER_SPELLCHECKER_SESSION_BRIDGE_ANDROID_H_
#define COMPONENTS_SPELLCHECK_BROWSER_SPELLCHECKER_SESSION_BRIDGE_ANDROID_H_

#include <jni.h>
#include <stdint.h>

#include <memory>
#include <string>
#include <vector>

#include "components/spellcheck/browser/android/jni_headers/SpellCheckerSessionBridge_shared_jni.h"
#include "components/spellcheck/common/spellcheck.mojom.h"
#include "components/spellcheck/common/spelling_marker.h"
#include "third_party/jni_zero/jni_zero.h"

// A class used to interface between the Java class of the same name and the
// android SpellCheckHost.  This class receives text to be spellchecked, sends
// that text to the Java side via JNI to be spellchecked, and then sends those
// results to the renderer.
class SpellCheckerSessionBridge {
 public:
  SpellCheckerSessionBridge();

  SpellCheckerSessionBridge(const SpellCheckerSessionBridge&) = delete;
  SpellCheckerSessionBridge& operator=(const SpellCheckerSessionBridge&) =
      delete;

  ~SpellCheckerSessionBridge();

  using RequestTextCheckCallback =
      spellcheck::mojom::SpellCheckHost::RequestTextCheckCallback;

  // Receives text to be checked and sends it to Java to be
  // spellchecked.
  void RequestTextCheck(
      const std::u16string& text,
      const std::vector<spellcheck::SpellingMarker>& spelling_markers,
      RequestTextCheckCallback callback);

  // Receives information from Java side about the typos in a given string
  // of text, processes these and sends them to the renderer.
  void ProcessSpellCheckResults(
      JNIEnv* env,
      jni_zero::JavaRef<JArray<int32_t>> offset_array,
      jni_zero::JavaRef<JArray<int32_t>> length_array,
      jni_zero::JavaRef<JArray<JArray<jstring>>> suggestions_array,
      jni_zero::JavaRef<JArray<int32_t>> spellcheck_result_decorations,
      jni_zero::JavaRef<JArray<bool>> hide_suggestion_menu_booleans_array);

  // Sets the handle to the Java SpellCheckerSessionBridge object to null,
  // marking the Java object for garbage collection.
  void DisconnectSession();

 private:
  class SpellingRequest {
   public:
    SpellingRequest(
        const std::u16string& text,
        const std::vector<spellcheck::SpellingMarker>& spelling_markers,
        RequestTextCheckCallback callback);

    SpellingRequest(const SpellingRequest&) = delete;
    SpellingRequest& operator=(const SpellingRequest&) = delete;

    ~SpellingRequest();

    std::u16string text_;
    std::vector<spellcheck::SpellingMarker> spelling_markers_;
    RequestTextCheckCallback callback_;
  };

  std::unique_ptr<SpellingRequest> active_request_;
  std::unique_ptr<SpellingRequest> pending_request_;

  jni_zero::ScopedJavaGlobalRef<JSpellCheckerSessionBridge> java_object_;
  bool java_object_initialization_failed_;
};

namespace jni_zero {

template <>
struct ToJniTrait<JSpellingMarker, spellcheck::SpellingMarker> {
  static ScopedJavaLocalRef<JSpellingMarker> Convert(
      JNIEnv* env,
      const spellcheck::SpellingMarker& spelling_marker);
};

}  // namespace jni_zero

#endif  // COMPONENTS_SPELLCHECK_BROWSER_SPELLCHECKER_SESSION_BRIDGE_ANDROID_H_
