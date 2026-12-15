// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_MEDIASTREAM_USER_MEDIA_REQUEST_PROVIDER_IMPL_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_MEDIASTREAM_USER_MEDIA_REQUEST_PROVIDER_IMPL_H_

#include "third_party/blink/renderer/core/html/user_media_request_provider.h"
#include "third_party/blink/renderer/modules/mediastream/user_media_request.h"
#include "third_party/blink/renderer/modules/modules_export.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"

namespace blink {

class HTMLMediaCaptureElementBase;
class LocalDOMWindow;

class MODULES_EXPORT UserMediaRequestProviderCallbacks final
    : public UserMediaRequest::Callbacks {
 public:
  explicit UserMediaRequestProviderCallbacks(
      HTMLMediaCaptureElementBase* element);

  void OnSuccess(const MediaStreamVector& streams,
                 CaptureController* capture_controller) override;

  void OnError(ScriptWrappable* callback_this_value,
               const V8MediaStreamError* error,
               CaptureController* capture_controller,
               UserMediaRequestResult result) override;

  void Cancel() { cancelled_ = true; }
  void SetRequest(UserMediaRequest* request) { request_ = request; }
  UserMediaRequest* Request() { return request_; }

  void Trace(Visitor* visitor) const override;

 private:
  WeakMember<HTMLMediaCaptureElementBase> element_;
  WeakMember<UserMediaRequest> request_;
  bool cancelled_ = false;
};

class MODULES_EXPORT UserMediaRequestProviderImpl final
    : public GarbageCollected<UserMediaRequestProviderImpl>,
      public UserMediaRequestProvider {
 public:
  static void ProvideTo(LocalDOMWindow&);

  explicit UserMediaRequestProviderImpl(LocalDOMWindow&);

  void StartRequest(
      HTMLMediaCaptureElementBase*,
      const Vector<mojom::blink::PermissionDescriptorPtr>&) override;

  void CancelRequest(HTMLMediaCaptureElementBase*) override;

  void Trace(Visitor* visitor) const override;

 private:
  HeapHashMap<WeakMember<HTMLMediaCaptureElementBase>,
              WeakMember<UserMediaRequestProviderCallbacks>>
      pending_requests_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_MEDIASTREAM_USER_MEDIA_REQUEST_PROVIDER_IMPL_H_
