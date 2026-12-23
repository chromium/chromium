// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/geolocation/geolocation_service_impl.h"

#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/features.h"
#include "content/browser/permissions/permission_controller_impl.h"
#include "content/browser/permissions/permission_util.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/document_user_data.h"
#include "content/public/browser/permission_controller.h"
#include "content/public/browser/permission_descriptor_util.h"
#include "content/public/browser/permission_request_description.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "services/device/public/mojom/geolocation_client_id.mojom-shared.h"
#include "services/device/public/mojom/geoposition.mojom.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "third_party/blink/public/common/permissions/permission_utils.h"

#if BUILDFLAG(IS_IOS)
#include "services/device/public/cpp/geolocation/geolocation_system_permission_manager.h"
#endif

namespace content {

// `GeolocationProxy` acts as a Mojo intermediary between the renderer client
// and the backing `GeolocationImpl`. It forwards all calls and monitors
// the connection lifetime of both ends.
//
// `GeolocationServiceImpl` uses this to track active sessions and manage
// the browser-side activity count (UI location indicator). Disconnections on
// either end trigger `OnProxyDisconnected` to update state.
class GeolocationServiceImpl::GeolocationProxy
    : public device::mojom::Geolocation {
 public:
  GeolocationProxy(
      GeolocationServiceImpl* service_impl,
      mojo::PendingRemote<device::mojom::Geolocation> geolocation_impl_remote,
      mojo::PendingReceiver<device::mojom::Geolocation> renderer_receiver)
      : service_impl_(service_impl),
        geolocation_impl_remote_(std::move(geolocation_impl_remote)),
        renderer_receiver_(this, std::move(renderer_receiver)) {
    renderer_receiver_.set_disconnect_handler(base::BindOnce(
        &GeolocationProxy::OnDisconnect, base::Unretained(this)));
    geolocation_impl_remote_.set_disconnect_handler(base::BindOnce(
        &GeolocationProxy::OnDisconnect, base::Unretained(this)));
  }

  ~GeolocationProxy() override {
    // Unbind `renderer_receiver_` before `pending_position_callback_` is
    // destroyed so dropping an unanswered callback does not trigger a Mojo
    // responder DCHECK.
    renderer_receiver_.reset();
  }

  // Closes the backing Device Service connection so no further queries or
  // position updates can flow while the owning document is inactive, without
  // immediately disconnecting `renderer_receiver_`.
  void DetachFromBackend() {
    weak_factory_.InvalidateWeakPtrs();
    geolocation_impl_remote_.reset();
  }

  // device::mojom::Geolocation:
  void SetHighAccuracyHint(bool high_accuracy) override {
    if (!geolocation_impl_remote_.is_bound() ||
        !service_impl_->render_frame_host().IsActive()) {
      return;
    }
    geolocation_impl_remote_->SetHighAccuracyHint(high_accuracy);
  }
  void QueryNextPosition(QueryNextPositionCallback callback) override {
    if (!pending_position_callback_.is_null()) {
      // Overlapped QueryNextPosition calls are a connection error; mirror
      // GeolocationImpl's contract even when detached from the backend.
      OnDisconnect();
      return;
    }
    pending_position_callback_ = std::move(callback);
    if (!geolocation_impl_remote_.is_bound() ||
        !service_impl_->render_frame_host().IsActive()) {
      // Hold `pending_position_callback_` silently while inactive rather than
      // disconnecting immediately (which could race Blink's BFCache teardown);
      // it is cleaned up on client disconnect, restore, eviction, or teardown.
      return;
    }
    geolocation_impl_remote_->QueryNextPosition(base::BindOnce(
        &GeolocationProxy::OnPositionResult, weak_factory_.GetWeakPtr()));
  }

 private:
  void OnPositionResult(device::mojom::GeopositionResultPtr result) {
    if (!service_impl_->render_frame_host().IsActive()) {
      return;
    }
    CHECK(!pending_position_callback_.is_null());
    std::move(pending_position_callback_).Run(std::move(result));
  }

  void OnDisconnect() { service_impl_->OnProxyDisconnected(this); }

  // `GeolocationServiceImpl` owns `this` (via `active_proxies_` or
  // `detached_proxies_`), so `service_impl_` is guaranteed to outlive `this`.
  const raw_ptr<GeolocationServiceImpl> service_impl_;
  // Declared before `renderer_receiver_` so `renderer_receiver_` is destroyed
  // before any unanswered `pending_position_callback_`.
  QueryNextPositionCallback pending_position_callback_;
  mojo::Remote<device::mojom::Geolocation> geolocation_impl_remote_;
  mojo::Receiver<device::mojom::Geolocation> renderer_receiver_;
  base::WeakPtrFactory<GeolocationProxy> weak_factory_{this};
};

namespace {

using GeolocationPermissionLevel = device::mojom::GeolocationPermissionLevel;

GeolocationPermissionLevel GetPermissionLevel(
    const PermissionResult& permission_result) {
  if (base::FeatureList::IsEnabled(
          content_settings::features::kApproximateGeolocationPermission)) {
    if (permission_result.status == blink::mojom::PermissionStatus::GRANTED) {
      // A GRANTED permission must have an associated setting. The setting is
      // assumed to be the `GeolocationSetting` variant, which is then
      // extracted.
      CHECK(permission_result.retrieved_permission_setting.has_value());
      GeolocationSetting geo_setting = std::get<GeolocationSetting>(
          *(permission_result.retrieved_permission_setting));
      if (geo_setting.precise == PermissionOption::kAllowed) {
        return GeolocationPermissionLevel::kPrecise;
      } else if (geo_setting.approximate == PermissionOption::kAllowed) {
        return GeolocationPermissionLevel::kApproximate;
      }
    }
    // Otherwise, the permission is considered denied.
    return GeolocationPermissionLevel::kDenied;
  }
  // With the feature disabled, the result is either granted for precise or
  // denied.
  return permission_result.status == blink::mojom::PermissionStatus::GRANTED
             ? GeolocationPermissionLevel::kPrecise
             : GeolocationPermissionLevel::kDenied;
}

// Resolves the `RenderFrameHost` whose browser-level geolocation permission
// backs `render_frame_host`. GuestViews in a guest `StoragePartition` (e.g.
// <webview> and <controlledframe>) delegate geolocation grants to their
// embedder frame, so walk out of any guest frame trees to the enclosing
// attached non-guest embedder frame.
RenderFrameHost* GetPermissionObservingFrameHost(
    RenderFrameHost* render_frame_host) {
  RenderFrameHost* current = render_frame_host;
  while (current &&
         current->GetSiteInstance()->GetSecurityPrincipal().IsGuest()) {
    // Exclude prospective owners: an unattached guest can report a prospective
    // owner that has not attached it and may change before attachment, so match
    // `GuestViewBase::embedder_rfh()` by resolving only attached embedders.
    current =
        static_cast<RenderFrameHostImpl*>(current->GetMainFrame())
            ->GetParentOrOuterDocumentOrEmbedderExcludingProspectiveOwners();
  }
  return current;
}
}  // namespace

GeolocationServiceImplContext::GeolocationServiceImplContext() = default;

GeolocationServiceImplContext::~GeolocationServiceImplContext() = default;

void GeolocationServiceImplContext::RequestPermission(
    RenderFrameHost* render_frame_host,
    bool user_gesture,
    blink::mojom::GeolocationAccuracy accuracy,
    PermissionCallback callback) {
  if (has_pending_permission_request_) {
    mojo::ReportBadMessage(
        "GeolocationService client may only create one Geolocation at a "
        "time.");
    return;
  }

  has_pending_permission_request_ = true;

  // Map the requested accuracy to the appropriate permission type.
  // GEOLOCATION_APPROXIMATE is used specifically when the site accepts or
  // requests reduced precision for privacy.
  blink::PermissionType permission_type =
      (accuracy == blink::mojom::GeolocationAccuracy::kApproximate)
          ? blink::PermissionType::GEOLOCATION_APPROXIMATE
          : blink::PermissionType::GEOLOCATION;

  render_frame_host->GetBrowserContext()
      ->GetPermissionController()
      ->RequestPermissionFromCurrentDocument(
          render_frame_host,
          PermissionRequestDescription(
              content::PermissionDescriptorUtil::
                  CreatePermissionDescriptorForPermissionType(permission_type),
              user_gesture),
          base::BindOnce(&GeolocationServiceImplContext::HandlePermissionResult,
                         weak_factory_.GetWeakPtr(), std::move(callback)));
}

void GeolocationServiceImplContext::HandlePermissionResult(
    PermissionCallback callback,
    PermissionResult permission_result) {
  has_pending_permission_request_ = false;
  std::move(callback).Run(permission_result);
}

GeolocationServiceImpl::GeolocationServiceImpl(
    RenderFrameHost* render_frame_host)
    : DocumentUserData<GeolocationServiceImpl>(render_frame_host),
      WebContentsObserver(WebContents::FromRenderFrameHost(render_frame_host)) {
}

GeolocationServiceImpl::~GeolocationServiceImpl() {
  // Unregister before notifying WebContents observers via
  // `DecrementActivityCount()` so teardown cannot re-enter
  // `RenderFrameHostStateChanged()` and double-decrement.
  Observe(nullptr);
  if (!active_proxies_.empty()) {
    active_proxies_.clear();
    DecrementActivityCount();
  }
}

void GeolocationServiceImpl::Bind(
    mojo::PendingReceiver<blink::mojom::GeolocationService> receiver) {
  receiver_set_.Add(this, std::move(receiver),
                    std::make_unique<GeolocationServiceImplContext>());
#if BUILDFLAG(IS_IOS)
  device::GeolocationSystemPermissionManager*
      geolocation_system_permission_manager =
          device::GeolocationSystemPermissionManager::GetInstance();
  if (geolocation_system_permission_manager) {
    geolocation_system_permission_manager->RequestSystemPermission();
  }
#endif
}

void GeolocationServiceImpl::CreateGeolocation(
    mojo::PendingReceiver<device::mojom::Geolocation> receiver,
    bool user_gesture,
    blink::mojom::GeolocationAccuracy accuracy,
    CreateGeolocationCallback callback) {
  if (!render_frame_host().IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kGeolocation)) {
    std::move(callback).Run(blink::mojom::PermissionStatus::DENIED);
    return;
  }

  // If the geolocation service is destroyed before the callback is run, ensure
  // it is called with DENIED status.
  auto scoped_callback = mojo::WrapCallbackWithDefaultInvokeIfNotRun(
      std::move(callback), blink::mojom::PermissionStatus::DENIED);

  receiver_set_.current_context()->RequestPermission(
      &render_frame_host(), user_gesture, accuracy,
      // `this` might be destroyed before the permission request finishes (on
      // cross-document navigation, RenderFrame deletion, or frame teardown).
      // Use a WeakPtr to skip the callback if the service is gone.
      base::BindOnce(
          &GeolocationServiceImpl::CreateGeolocationWithPermissionResult,
          weak_factory_.GetWeakPtr(), std::move(receiver),
          std::move(scoped_callback)));
}

void GeolocationServiceImpl::CreateGeolocationWithPermissionResult(
    mojo::PendingReceiver<device::mojom::Geolocation> receiver,
    CreateGeolocationCallback callback,
    PermissionResult permission_result) {
  GeolocationPermissionLevel permission_level =
      GetPermissionLevel(permission_result);

  RenderFrameHost* permission_rfh =
      GetPermissionObservingFrameHost(&render_frame_host());
  device::mojom::GeolocationContext* geolocation_context =
      GetGeolocationContext();
  if (!render_frame_host().IsActive() ||
      permission_level == GeolocationPermissionLevel::kDenied ||
      !geolocation_context || !permission_rfh) {
    std::move(callback).Run(blink::mojom::PermissionStatus::DENIED);
    return;
  }

  CHECK_EQ(permission_rfh->GetBrowserContext(),
           render_frame_host().GetBrowserContext());

  requesting_origin_ =
      render_frame_host().GetMainFrame()->GetLastCommittedOrigin();
  const GURL observing_origin_url = PermissionUtil::GetLastCommittedOriginAsURL(
      permission_rfh->GetMainFrame());

  bool has_precise_permission =
      permission_level == GeolocationPermissionLevel::kPrecise;

  mojo::PendingRemote<device::mojom::Geolocation> geolocation_impl_remote;
  geolocation_context->BindGeolocation(
      geolocation_impl_remote.InitWithNewPipeAndPassReceiver(),
      requesting_origin_,
      device::mojom::GeolocationClientId::kGeolocationServiceImpl,
      has_precise_permission);

  active_proxies_.push_back(std::make_unique<GeolocationProxy>(
      this, std::move(geolocation_impl_remote), std::move(receiver)));
  if (active_proxies_.size() == 1) {
    IncrementActivityCount();
  }

  std::move(callback).Run(blink::mojom::PermissionStatus::GRANTED);
  permission_subscription_ =
      PermissionControllerImpl::FromBrowserContext(
          render_frame_host().GetBrowserContext())
          ->SubscribeToPermissionResultChange(
              PermissionDescriptorUtil::
                  CreatePermissionDescriptorForPermissionType(
                      blink::PermissionType::GEOLOCATION),
              /*render_process_host=*/nullptr, permission_rfh,
              observing_origin_url,
              /*should_include_device_status=*/false,
              base::BindRepeating(
                  &GeolocationServiceImpl::HandlePermissionResultChange,
                  weak_factory_.GetWeakPtr()));
}

void GeolocationServiceImpl::HandlePermissionResultChange(
    PermissionResult permission_result) {
  device::mojom::GeolocationContext* geolocation_context =
      GetGeolocationContext();
  if (!geolocation_context) {
    return;
  }

  GeolocationPermissionLevel permission_level =
      GetPermissionLevel(permission_result);
  if (permission_level == GeolocationPermissionLevel::kDenied &&
      permission_subscription_) {
    permission_subscription_.reset();
  }
  geolocation_context->OnPermissionUpdated(requesting_origin_,
                                           permission_level);
}

void GeolocationServiceImpl::RenderFrameHostStateChanged(
    RenderFrameHost* render_frame_host,
    RenderFrameHost::LifecycleState old_state,
    RenderFrameHost::LifecycleState new_state) {
  if (render_frame_host != &this->render_frame_host()) {
    return;
  }

  if (new_state == RenderFrameHost::LifecycleState::kActive) {
    // Any detached proxies predate the document becoming inactive. An honest
    // renderer already closed its Geolocation pipe on PageVisibilityChanged()
    // before acknowledging BFCache entry, so close any surviving pipes now.
    detached_proxies_.clear();
    return;
  }

  if (old_state == RenderFrameHost::LifecycleState::kInBackForwardCache) {
    detached_proxies_.clear();
  }
  DetachActiveProxies();
}

size_t GeolocationServiceImpl::GetDetachedProxyCountForTesting() const {
  return detached_proxies_.size();
}

void GeolocationServiceImpl::DetachActiveProxies() {
  permission_subscription_.reset();
  if (active_proxies_.empty()) {
    return;
  }

  std::vector<std::unique_ptr<GeolocationProxy>> proxies =
      std::exchange(active_proxies_, {});
  for (auto& proxy : proxies) {
    proxy->DetachFromBackend();
    detached_proxies_.push_back(std::move(proxy));
  }
  DecrementActivityCount();
}

void GeolocationServiceImpl::OnProxyDisconnected(GeolocationProxy* proxy) {
  const size_t erased_active =
      std::erase_if(active_proxies_, [proxy](const auto& active_proxy) {
        return active_proxy.get() == proxy;
      });
  if (erased_active > 0) {
    if (active_proxies_.empty()) {
      DecrementActivityCount();
    }
    return;
  }

  std::erase_if(detached_proxies_, [proxy](const auto& detached_proxy) {
    return detached_proxy.get() == proxy;
  });
}

void GeolocationServiceImpl::IncrementActivityCount() {
  auto* web_contents = WebContents::FromRenderFrameHost(&render_frame_host());
  static_cast<WebContentsImpl*>(web_contents)
      ->IncrementGeolocationActiveFrameCount();
}

void GeolocationServiceImpl::DecrementActivityCount() {
  auto* web_contents = WebContents::FromRenderFrameHost(&render_frame_host());
  static_cast<WebContentsImpl*>(web_contents)
      ->DecrementGeolocationActiveFrameCount();
}

// Fetches the GeolocationContext from the WebContents. This is done on-demand
// to avoid a potential Use-After-Free of the GeolocationContext, which has a
// shorter lifetime than the RenderFrameHost. Refer to crbug.com/396303129 for
// more information.
device::mojom::GeolocationContext*
GeolocationServiceImpl::GetGeolocationContext() {
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host());

  if (!web_contents) {
    return nullptr;
  }

  return static_cast<WebContentsImpl*>(web_contents)->GetGeolocationContext();
}

DOCUMENT_USER_DATA_KEY_IMPL(GeolocationServiceImpl);

}  // namespace content
