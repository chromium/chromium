// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_PEERCONNECTION_SFRAME_ENCRYPTOR_ADAPTER_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_PEERCONNECTION_SFRAME_ENCRYPTOR_ADAPTER_H_

#include <cstdint>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "third_party/blink/renderer/platform/platform_export.h"
#include "third_party/blink/renderer/platform/wtf/hash_map.h"
#include "third_party/webrtc/api/rtc_error.h"

namespace base {
class SingleThreadTaskRunner;
}  // namespace base

namespace webrtc {
class SframeEncryptorInterface;
}  // namespace webrtc

namespace blink {

// Adapts the threading of a WebRTC Sframe encryptor handle for use on the
// renderer main thread. WebRTC reports key update results on the signaling
// thread and requires the handle to be released there. This adapter is owned
// and used on the renderer main thread: key update results are reported on
// that thread, and the WebRTC handle is released on the signaling thread on
// destruction. Pending key update callbacks are destroyed without being run
// when the adapter is destroyed.
class PLATFORM_EXPORT SframeEncryptorAdapter final {
 public:
  using KeyUpdateCallback = base::OnceCallback<void(webrtc::RTCError)>;

  SframeEncryptorAdapter(
      scoped_refptr<base::SingleThreadTaskRunner> main_task_runner,
      scoped_refptr<base::SingleThreadTaskRunner> signaling_task_runner,
      scoped_refptr<webrtc::SframeEncryptorInterface> encryptor);
  SframeEncryptorAdapter(const SframeEncryptorAdapter&) = delete;
  SframeEncryptorAdapter& operator=(const SframeEncryptorAdapter&) = delete;
  ~SframeEncryptorAdapter();

  // Sets the encryption key. `callback` is run on the renderer main thread
  // with the result, unless this adapter is destroyed first.
  void SetEncryptionKey(uint64_t key_id,
                        base::span<const uint8_t> key_material,
                        KeyUpdateCallback callback);

 private:
  void OnKeyUpdated(uint64_t request_id, webrtc::RTCError error);

  const scoped_refptr<base::SingleThreadTaskRunner> main_task_runner_;
  const scoped_refptr<base::SingleThreadTaskRunner> signaling_task_runner_;

  scoped_refptr<webrtc::SframeEncryptorInterface> encryptor_;

  // Callbacks of in-flight key updates, keyed by request ID. Kept on the main
  // thread so that only `weak_factory_` pointers cross threads.
  HashMap<uint64_t, KeyUpdateCallback> pending_callbacks_;

  // Starts at 1 since 0 is the empty value of integer HashMap keys.
  uint64_t next_request_id_ = 1;

  base::WeakPtrFactory<SframeEncryptorAdapter> weak_factory_{this};
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_PEERCONNECTION_SFRAME_ENCRYPTOR_ADAPTER_H_
