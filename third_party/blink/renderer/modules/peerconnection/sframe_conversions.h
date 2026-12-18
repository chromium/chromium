// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_SFRAME_CONVERSIONS_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_SFRAME_CONVERSIONS_H_

#include "third_party/blink/renderer/bindings/modules/v8/v8_sframe_cipher_suite.h"
#include "third_party/blink/renderer/modules/modules_export.h"
#include "third_party/webrtc/api/sframe/sframe_types.h"

// Conversions from the WebIDL types of Sframe transforms to WebRTC types.

namespace blink {

// Maps the IDL cipher suite to its WebRTC equivalent.
MODULES_EXPORT webrtc::SframeCipherSuite ToWebrtcCipherSuite(
    V8SFrameCipherSuite::Enum cipher_suite);

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_PEERCONNECTION_SFRAME_CONVERSIONS_H_
