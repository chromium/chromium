// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/accessibility/penguin/penguin_client.h"

#include <memory>

#include "build/build_config.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"

#if BUILDFLAG(IS_ANDROID)
#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "components/accessibility/penguin_jni_headers/PenguinClient_jni.h"
#endif

namespace penguin {

// static
PenguinClient* PenguinClient::Create(content::BrowserContext* context) {
  return nullptr;
}

PenguinClient::PenguinClient(content::BrowserContext* context) {}

PenguinClient::~PenguinClient() = default;

void PenguinClient::PerformAPICall(const std::string& image_data,
                                   const std::string& text_input,
                                   PenguinCompactResponseCallback callback) {}

void PenguinClient::PerformAPICall(const std::string& image_data,
                                   const std::string& text_input,
                                   PenguinFullResponseCallback callback) {}

void PenguinClient::PerformAPICall(content::WebContents* web_contents,
                                   const std::string& text_input,
                                   PenguinCompactResponseCallback callback) {}

void PenguinClient::PerformAPICall(content::WebContents* web_contents,
                                   const std::string& text_input,
                                   PenguinFullResponseCallback callback) {}

void PenguinClient::PerformAPICall(content::WebContents* web_contents,
                                   const std::string& text_input,
                                   PenguinCompactResponseCallback callback,
                                   const gfx::Rect& source_rect) {}

void PenguinClient::PerformAPICall(content::WebContents* web_contents,
                                   const std::string& text_input,
                                   PenguinFullResponseCallback callback,
                                   const gfx::Rect& source_rect) {}

void PenguinClient::PerformAPICall(const std::string& text_input,
                                   PenguinCompactResponseCallback callback) {}

void PenguinClient::PerformAPICall(const std::string& text_input,
                                   PenguinFullResponseCallback callback) {}

#if BUILDFLAG(IS_ANDROID)

void PenguinClient::PerformAPICall_var1(JNIEnv* env,
                                        jni_zero::JavaRef<jstring> j_image_data,
                                        jni_zero::JavaRef<jstring> j_text_input,
                                        jni_zero::JavaRef<jobject> j_callback,
                                        bool j_include_full_response) {}

void PenguinClient::PerformAPICall_var2(
    JNIEnv* env,
    jni_zero::JavaRef<jobject> j_web_contents,
    jni_zero::JavaRef<jstring> j_text_input,
    jni_zero::JavaRef<jobject> j_callback,
    bool j_include_full_response) {}

void PenguinClient::PerformAPICall_var3(
    JNIEnv* env,
    jni_zero::JavaRef<jobject> j_web_contents,
    jni_zero::JavaRef<jstring> j_text_input,
    jni_zero::JavaRef<jobject> j_callback,
    jni_zero::JavaRef<jobject> j_source_rect,
    bool j_include_full_response) {}

void PenguinClient::PerformAPICall_var4(JNIEnv* env,
                                        jni_zero::JavaRef<jstring> j_text_input,
                                        jni_zero::JavaRef<jobject> j_callback,
                                        bool j_include_full_response) {}

#endif

}  // namespace penguin

#if BUILDFLAG(IS_ANDROID)
DEFINE_JNI(PenguinClient)
#endif
