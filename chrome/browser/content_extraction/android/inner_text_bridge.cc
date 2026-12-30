// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "components/content_extraction/content/browser/inner_text.h"
#include "content/public/browser/render_frame_host.h"
#include "third_party/jni_zero/default_conversions.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/content_extraction/android/jni_headers/InnerTextBridge_jni.h"

namespace {
void OnGotInnerText(
    base::OnceCallback<void(std::optional<std::string_view>)>
        optional_string_callback,
    std::unique_ptr<content_extraction::InnerTextResult> inner_text) {
  if (!optional_string_callback) {
    return;
  }

  if (!inner_text) {
    std::move(optional_string_callback).Run(std::nullopt);
  } else {
    std::move(optional_string_callback).Run(inner_text->inner_text);
  }
}
}  // namespace

static void JNI_InnerTextBridge_GetInnerText(
    content::RenderFrameHost* render_frame_host,
    base::OnceCallback<void(std::optional<std::string_view>)> callback) {
  if (!render_frame_host) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  content_extraction::GetInnerText(
      *render_frame_host, std::nullopt,
      base::BindOnce(&OnGotInnerText, std::move(callback)));
}

DEFINE_JNI(InnerTextBridge)
