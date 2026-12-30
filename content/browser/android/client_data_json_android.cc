// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/webauth/client_data_json.h"

#include <jni.h>
#include <stdint.h>

#include <cstddef>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "base/android/jni_bytebuffer.h"
#include "base/android/jni_string.h"
#include "base/containers/span.h"
#include "third_party/blink/public/mojom/webauthn/authenticator.mojom.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "content/public/android/content_jni_headers/ClientDataJsonImpl_jni.h"

namespace content {
namespace {

void DeserializePaymentOptionsFromJavaByteBuffer(
    JNIEnv* env,
    jni_zero::JavaRef<JByteBuffer> jbuffer,
    mojo::StructPtr<blink::mojom::PaymentOptions>* out) {
  CHECK(out, base::NotFatalUntil::M159);
  if (jbuffer.is_null()) {
    *out = nullptr;
    return;
  }
  base::span<const uint8_t> span =
      base::android::JavaByteBufferToSpan(env, jbuffer);
  if (span.empty()) {
    *out = nullptr;
    return;
  }
  bool success = blink::mojom::PaymentOptions::Deserialize(span, out);
  CHECK(success, base::NotFatalUntil::M159);
}

}  // namespace

static std::string JNI_ClientDataJsonImpl_BuildClientDataJson(
    JNIEnv* env,
    int32_t jclient_data_request_type,
    const std::string& caller_origin,
    std::vector<uint8_t>&& challenge,
    bool jis_cross_origin,
    jni_zero::JavaRef<JByteBuffer> joptions_byte_buffer,
    const std::string& relying_party_id,
    jni_zero::JavaRef<JOrigin> jtop_origin) {
  webauthn::ClientDataRequestType type =
      static_cast<webauthn::ClientDataRequestType>(jclient_data_request_type);
  bool is_cross_origin = jis_cross_origin;

  blink::mojom::PaymentOptionsPtr options;
  DeserializePaymentOptionsFromJavaByteBuffer(env, joptions_byte_buffer,
                                              &options);

  webauthn::ClientDataJsonParams client_data_json_params(
      /*type=*/type, /*origin=*/url::Origin::Create(GURL(caller_origin)),
      /*top_origin=*/url::Origin::FromJavaObject(env, jtop_origin),
      /*challenge=*/std::move(challenge),
      /*is_cross_origin_iframe=*/is_cross_origin);
  return BuildClientDataJsonWithPayment(std::move(client_data_json_params),
                                        std::move(options), relying_party_id);
}

}  // namespace content

DEFINE_JNI(ClientDataJsonImpl)
