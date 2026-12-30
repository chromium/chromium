// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/permissions/contexts/gpu_permission_context.h"

#include <memory>
#include <utility>

#include "base/feature_list.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/permissions/permission_decision.h"
#include "components/permissions/permission_prompt_decision.h"
#include "components/permissions/permission_request_data.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/common/content_features.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace permissions {

GpuPermissionContext::GpuPermissionContext(
    content::BrowserContext* browser_context)
    : ContentSettingPermissionContextBase(
          browser_context,
          ContentSettingsType::GPU,
          network::mojom::PermissionsPolicyFeature::kNotFound) {}

GpuPermissionContext::~GpuPermissionContext() = default;

bool GpuPermissionContext::IsPermissionActive() const {
  return base::FeatureList::IsEnabled(::features::kGpuApiPermission);
}

// WebGL is available on insecure origins, so the permission must be too.
// Otherwise it would be denied there even while inactive.
bool GpuPermissionContext::IsRestrictedToSecureOrigins() const {
  return false;
}

ContentSetting GpuPermissionContext::GetContentSettingStatusInternal(
    content::RenderFrameHost* render_frame_host,
    const GURL& requesting_origin,
    const GURL& embedding_origin) const {
  if (!IsPermissionActive()) {
    return CONTENT_SETTING_ALLOW;
  }
  // While active, requests without a frame (e.g. from workers) are denied,
  // since there is no way to check which frames they belong to.
  if (!render_frame_host) {
    return CONTENT_SETTING_BLOCK;
  }
  // Fenced frames are denied, like other permissions in fenced frames.
  if (render_frame_host->IsNestedWithinFencedFrame()) {
    return CONTENT_SETTING_BLOCK;
  }
  // Frames follow the top-level decision only if they are same-origin with
  // every ancestor, including across fenced frame boundaries. Otherwise, e.g.
  // in cross-origin iframes (even same-site ones), the permission is denied.
  // `requesting_origin` can't be used for this, since it is canonicalized to
  // `embedding_origin` for delegated permissions.
  const url::Origin& origin = render_frame_host->GetLastCommittedOrigin();
  for (content::RenderFrameHost* ancestor =
           render_frame_host->GetParentOrOuterDocument();
       ancestor; ancestor = ancestor->GetParentOrOuterDocument()) {
    if (!ancestor->GetLastCommittedOrigin().IsSameOriginWith(origin)) {
      return CONTENT_SETTING_BLOCK;
    }
  }
  return ContentSettingPermissionContextBase::GetContentSettingStatusInternal(
      render_frame_host, requesting_origin, embedding_origin);
}

// A request gets here when the site has no decision yet (Ask). The permission
// is never prompted for, so the request is denied. The denial is final for
// this request, which records it for the blocked indicator, but it isn't
// persisted, so the site stays undecided and the user can allow it from the
// indicator.
void GpuPermissionContext::DecidePermission(
    std::unique_ptr<PermissionRequestData> request_data,
    BrowserPermissionCallback callback) {
  NotifyPermissionSet(
      *request_data, std::move(callback), /*persist=*/false,
      /*permission_result=*/nullptr,
      PermissionPromptDecision{.overall_decision = PermissionDecision::kDeny,
                               .is_final = true});
}

}  // namespace permissions
