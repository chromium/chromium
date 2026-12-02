// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_OVERLAYS_MODEL_OVERLAY_REQUEST_IMPL_H_
#define IOS_CHROME_BROWSER_OVERLAYS_MODEL_OVERLAY_REQUEST_IMPL_H_

#import "base/memory/weak_ptr.h"
#include "ios/chrome/browser/overlays/model/overlay_callback_manager_impl.h"
#include "ios/chrome/browser/overlays/model/public/overlay_request.h"

// Internal implementation of OverlayRequest.
class OverlayRequestImpl : public OverlayRequest,
                           public base::SupportsUserData {
 public:
  OverlayRequestImpl();
  ~OverlayRequestImpl() override;

  // OverlayRequest:
  OverlayCallbackManager* GetCallbackManager() override;
  web::WebState* GetQueueWebState() override;
  OverlayRequestId GetRequestId() const override;
  base::WeakPtr<OverlayRequest> GetWeakPtr() override;
  base::SupportsUserData* data() override;

 private:
  friend class OverlayRequestQueueImpl;

  // Setter for the return value for GetQueueWebState().  Called by the
  // OverlayRequestQueueImpl when the request is added.
  void set_queue_web_state(base::WeakPtr<web::WebState> queue_web_state) {
    queue_web_state_ = queue_web_state;
  }

  const OverlayRequestId request_id_;
  base::WeakPtr<web::WebState> queue_web_state_;
  OverlayCallbackManagerImpl callback_manager_;
  base::WeakPtrFactory<OverlayRequestImpl> weak_factory_{this};
};

#endif  // IOS_CHROME_BROWSER_OVERLAYS_MODEL_OVERLAY_REQUEST_IMPL_H_
