// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/embedder_support/android/delegate/html_color_picker_bridge.h"

#include <stddef.h>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/embedder_support/android/web_contents_delegate_jni/HtmlColorPickerBridge_jni.h"

namespace web_contents_delegate_android {

HtmlColorPickerBridge::HtmlColorPickerBridge(
    content::WebContents* web_contents,
    SkColor initial_color,
    const std::vector<blink::mojom::ColorSuggestionPtr>& suggestions)
    : web_contents_(web_contents) {
  // End with the initial color if no window was found.
  auto* window_android = web_contents->GetNativeView()->GetWindowAndroid();
  if (!window_android) {
    OnColorChosen(initial_color);
    return;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();

  // Create a bridge to communicate with Java-side code.
  j_color_chooser_.Reset(HtmlColorPickerBridgeJni::create(
      env, jni_zero::MakeRaw(this), window_android,
      web_contents->GetJavaWebContents()));

  // End with the initial color if the bridge creation failed.
  if (j_color_chooser_.is_null()) {
    OnColorChosen(initial_color);
    return;
  }

  // For an element that includes suggestions, send them to Java.
  for (const auto& suggestion : suggestions) {
    j_color_chooser_->addColorSuggestion(env, suggestion->color,
                                         suggestion->label);
  }

  // Show the color picker dialog.
  j_color_chooser_->showColorPicker(env, initial_color);
}

HtmlColorPickerBridge::~HtmlColorPickerBridge() {
  if (!j_color_chooser_.is_null()) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    j_color_chooser_->detach(env);
  }
}

void HtmlColorPickerBridge::End() {
  if (!j_color_chooser_.is_null()) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    j_color_chooser_->closeColorPicker(env);
  }
}

void HtmlColorPickerBridge::SetSelectedColor(SkColor color) {
  // Not implemented since the color is set on the java side only, in theory
  // it can be set from JS which would override the user selection but
  // we don't support that for now.
}

void HtmlColorPickerBridge::OnColorChosen(int32_t color) {
  web_contents_->DidChooseColorInColorChooser(color);
  web_contents_->DidEndColorChooser();
}

}  // namespace web_contents_delegate_android

DEFINE_JNI(HtmlColorPickerBridge)
