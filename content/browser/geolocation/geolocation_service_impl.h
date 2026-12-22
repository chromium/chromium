// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_GEOLOCATION_GEOLOCATION_SERVICE_IMPL_H_
#define CONTENT_BROWSER_GEOLOCATION_GEOLOCATION_SERVICE_IMPL_H_

#include <cstddef>
#include <memory>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "content/common/content_export.h"
#include "content/public/browser/document_user_data.h"
#include "content/public/browser/permission_controller.h"
#include "content/public/browser/permission_result.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "services/device/public/mojom/geolocation.mojom.h"
#include "services/device/public/mojom/geolocation_context.mojom.h"
#include "third_party/blink/public/mojom/geolocation/geolocation_service.mojom.h"
#include "url/origin.h"

namespace blink {
namespace mojom {
enum class PermissionStatus;
}
}  // namespace blink

namespace content {

class GeolocationServiceImplContext {
 public:
  GeolocationServiceImplContext();

  GeolocationServiceImplContext(const GeolocationServiceImplContext&) = delete;
  GeolocationServiceImplContext& operator=(
      const GeolocationServiceImplContext&) = delete;

  ~GeolocationServiceImplContext();
  using PermissionCallback = base::OnceCallback<void(PermissionResult)>;
  void RequestPermission(RenderFrameHost* render_frame_host,
                         bool user_gesture,
                         blink::mojom::GeolocationAccuracy accuracy,
                         PermissionCallback callback);

 private:
  bool has_pending_permission_request_ = false;

  void HandlePermissionResult(PermissionCallback callback,
                              PermissionResult permission_result);

  base::WeakPtrFactory<GeolocationServiceImplContext> weak_factory_{this};
};

class CONTENT_EXPORT GeolocationServiceImpl
    : public blink::mojom::GeolocationService,
      public DocumentUserData<GeolocationServiceImpl>,
      public WebContentsObserver {
 public:
  GeolocationServiceImpl(const GeolocationServiceImpl&) = delete;
  GeolocationServiceImpl& operator=(const GeolocationServiceImpl&) = delete;

  ~GeolocationServiceImpl() override;

  // Binds to the GeolocationService.
  void Bind(mojo::PendingReceiver<blink::mojom::GeolocationService> receiver);

  // Creates a Geolocation instance.
  // This may not be called a second time until the Geolocation instance has
  // been created.
  void CreateGeolocation(
      mojo::PendingReceiver<device::mojom::Geolocation> receiver,
      bool user_gesture,
      blink::mojom::GeolocationAccuracy accuracy,
      CreateGeolocationCallback callback) override;

  void HandlePermissionResultChange(PermissionResult permission_result);

  // WebContentsObserver:
  void RenderFrameHostStateChanged(
      RenderFrameHost* render_frame_host,
      RenderFrameHost::LifecycleState old_state,
      RenderFrameHost::LifecycleState new_state) override;

  size_t GetDetachedProxyCountForTesting() const;

 private:
  explicit GeolocationServiceImpl(RenderFrameHost* render_frame_host);

  friend DocumentUserData;
  DOCUMENT_USER_DATA_KEY_DECL();

  // Private helper to manage connection lifetimes.
  class GeolocationProxy;

  // Creates the Geolocation Service.
  void CreateGeolocationWithPermissionResult(
      mojo::PendingReceiver<device::mojom::Geolocation> receiver,
      CreateGeolocationCallback callback,
      PermissionResult permission_result);

  void IncrementActivityCount();
  void DecrementActivityCount();

  device::mojom::GeolocationContext* GetGeolocationContext();

  void DetachActiveProxies();
  void OnProxyDisconnected(GeolocationProxy* proxy);

  // Used to subscribe to permission status changes. Assigning a new
  // subscription releases the previous one.
  std::unique_ptr<PermissionController::PermissionSubscription>
      permission_subscription_;

  // Tracks the origin bound to `GeolocationContext`. Used to update or
  // terminate access upon permission changes.
  url::Origin requesting_origin_;

  // Along with each `GeolocationService` receiver, store a
  // `GeolocationServiceImplContext` to track whether a permission request is
  // currently pending on that receiver.
  mojo::ReceiverSet<blink::mojom::GeolocationService,
                    std::unique_ptr<GeolocationServiceImplContext>>
      receiver_set_;

  // Active proxies managing connections between the renderer and the backing
  // GeolocationImpl. When non-empty, this service is counted as active on the
  // owning `WebContentsImpl`.
  std::vector<std::unique_ptr<GeolocationProxy>> active_proxies_;

  // Proxies whose backing GeolocationImpl remote has been closed because the
  // document became inactive. Kept until the renderer disconnects or the
  // document is restored, evicted, or destroyed so an honest renderer does not
  // race a disconnect against PageBroadcast::SetPageLifecycleState.
  std::vector<std::unique_ptr<GeolocationProxy>> detached_proxies_;

  base::WeakPtrFactory<GeolocationServiceImpl> weak_factory_{this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_GEOLOCATION_GEOLOCATION_SERVICE_IMPL_H_
