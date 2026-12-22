// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_EMBEDDER_SUPPORT_ANDROID_DELEGATE_HTML_COLOR_PICKER_BRIDGE_H_
#define COMPONENTS_EMBEDDER_SUPPORT_ANDROID_DELEGATE_HTML_COLOR_PICKER_BRIDGE_H_

#include <vector>

#include "base/compiler_specific.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/safety_checks.h"
#include "components/embedder_support/android/web_contents_delegate_jni/HtmlColorPickerBridge_shared_jni.h"
#include "content/public/browser/color_chooser.h"
#include "third_party/blink/public/mojom/choosers/color_chooser.mojom.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}

namespace web_contents_delegate_android {

// Glues the Java (ColorPickerDialogView.java) picker with the native part.
class HtmlColorPickerBridge : public content::ColorChooser {
  // TODO(https://crbug.com/495898193): Remove this macro.
  SANITIZED_OBJECT();

 public:
  HtmlColorPickerBridge(
      content::WebContents* tab,
      SkColor initial_color,
      const std::vector<blink::mojom::ColorSuggestionPtr>& suggestions);

  HtmlColorPickerBridge(const HtmlColorPickerBridge&) = delete;
  HtmlColorPickerBridge& operator=(const HtmlColorPickerBridge&) = delete;

  ~HtmlColorPickerBridge() override;

  void OnColorChosen(int32_t color);

  // ColorPicker interface
  void End() override;
  void SetSelectedColor(SkColor color) override;

 private:
  jni_zero::ScopedJavaGlobalRef<JHtmlColorPickerBridge> j_color_chooser_;

  // The web contents invoking the color chooser.  No ownership. because it will
  // outlive this class.
  raw_ptr<content::WebContents> web_contents_;
};

}  // namespace web_contents_delegate_android

#endif  // COMPONENTS_EMBEDDER_SUPPORT_ANDROID_DELEGATE_HTML_COLOR_PICKER_BRIDGE_H_
