// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_TEST_MOCK_PERMISSION_CONTROLLER_H_
#define CONTENT_PUBLIC_TEST_MOCK_PERMISSION_CONTROLLER_H_

#include <memory>

#include "base/memory/weak_ptr.h"
#include "content/public/browser/permission_controller.h"
#include "content/public/browser/permission_result.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace blink {
enum class PermissionType;
}

namespace url {
class Origin;
}

namespace content {

// Mock of the permission controller for unit tests.
class MockPermissionController : public PermissionController {
 public:
  MockPermissionController();

  MockPermissionController(const MockPermissionController&) = delete;
  MockPermissionController& operator=(const MockPermissionController&) = delete;

  ~MockPermissionController() override;

  // PermissionController:
  MOCK_METHOD(
      blink::mojom::PermissionStatus,
      GetPermissionStatusForWorker,
      (const blink::mojom::PermissionDescriptorPtr& permission_descriptor,
       RenderProcessHost* render_process_host,
       const url::Origin& worker_origin));
  MOCK_METHOD(
      PermissionResult,
      GetPermissionResultForWorker,
      (const blink::mojom::PermissionDescriptorPtr& permission_descriptor,
       RenderProcessHost* render_process_host,
       const url::Origin& worker_origin));
  MOCK_METHOD(
      blink::mojom::PermissionStatus,
      GetPermissionStatusForCurrentDocument,
      (const blink::mojom::PermissionDescriptorPtr& permission_descriptor,
       RenderFrameHost* render_frame_host));
  MOCK_METHOD(
      content::PermissionResult,
      GetPermissionResultForCurrentDocument,
      (const blink::mojom::PermissionDescriptorPtr& permission_descriptor,
       RenderFrameHost* render_frame_host));
  MOCK_METHOD(
      blink::mojom::PermissionStatus,
      GetCombinedPermissionAndDeviceStatus,
      (const blink::mojom::PermissionDescriptorPtr& permission_descriptor,
       RenderFrameHost* render_frame_host));
  MOCK_METHOD(
      content::PermissionResult,
      GetPermissionResultForOriginWithoutContext,
      (const blink::mojom::PermissionDescriptorPtr& permission_descriptor,
       const url::Origin& requesting_origin));
  MOCK_METHOD(
      content::PermissionResult,
      GetPermissionResultForOriginWithoutContext,
      (const blink::mojom::PermissionDescriptorPtr& permission_descriptor,
       const url::Origin& requesting_origin,
       const url::Origin& embedding_origin));
  MOCK_METHOD(
      blink::mojom::PermissionStatus,
      GetPermissionStatusForEmbeddedRequester,
      (const blink::mojom::PermissionDescriptorPtr& permission_descriptor,
       RenderFrameHost* render_frame_host,
       const url::Origin& requesting_origin));
  MOCK_METHOD(bool,
              IsSubscribedToPermissionChangeEvent,
              (blink::PermissionType permission,
               RenderFrameHost* render_frame_host));
  MOCK_METHOD(void, NotifyExclusionAreaChanged, (WebContents * web_contents));
  MOCK_METHOD(void,
              RequestPermissionFromCurrentDocument,
              (RenderFrameHost * render_frame_host,
               PermissionRequestDescription request_description,
               base::OnceCallback<void(PermissionResult)> callback));
  MOCK_METHOD(void,
              RequestPermissionsFromCurrentDocument,
              (RenderFrameHost * render_frame_host,
               PermissionRequestDescription request_description,
               base::OnceCallback<void(const std::vector<PermissionResult>&)>
                   callback));
  MOCK_METHOD(void,
              ResetPermission,
              (blink::PermissionType permission, const url::Origin& origin));
  MOCK_METHOD(
      std::unique_ptr<PermissionSubscription>,
      SubscribeToPermissionResultChange,
      (blink::mojom::PermissionDescriptorPtr permission_descriptor,
       RenderProcessHost* render_process_host,
       RenderFrameHost* render_frame_host,
       const GURL& requesting_origin,
       bool should_include_device_status,
       const base::RepeatingCallback<void(PermissionResult)>& callback));
  MOCK_METHOD(void,
              UnsubscribeFromPermissionResultChange,
              (SubscriptionId subscription_id));

  // Creates a PermissionSubscription backed by this mock controller that will
  // invoke UnsubscribeFromPermissionResultChange(`id`) when destroyed.
  std::unique_ptr<PermissionSubscription> CreateSubscription(SubscriptionId id);

 private:
  base::WeakPtrFactory<MockPermissionController> weak_factory_{this};
};

}  // namespace content

#endif  // CONTENT_PUBLIC_TEST_MOCK_PERMISSION_CONTROLLER_H_
