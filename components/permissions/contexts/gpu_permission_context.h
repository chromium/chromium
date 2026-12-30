// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PERMISSIONS_CONTEXTS_GPU_PERMISSION_CONTEXT_H_
#define COMPONENTS_PERMISSIONS_CONTEXTS_GPU_PERMISSION_CONTEXT_H_

#include <memory>

#include "components/content_settings/core/common/content_settings.h"
#include "components/permissions/content_setting_permission_context_base.h"

class GURL;

namespace content {
class BrowserContext;
class RenderFrameHost;
}  // namespace content

namespace permissions {

struct PermissionRequestData;

// Permission context for web APIs that run code on the GPU. The permission is
// only applied while it is active. Otherwise, it is always granted.
class GpuPermissionContext : public ContentSettingPermissionContextBase {
 public:
  explicit GpuPermissionContext(content::BrowserContext* browser_context);
  ~GpuPermissionContext() override;

  GpuPermissionContext(const GpuPermissionContext&) = delete;
  GpuPermissionContext& operator=(const GpuPermissionContext&) = delete;

 private:
  bool IsPermissionActive() const;

  // PermissionContextBase:
  bool IsRestrictedToSecureOrigins() const override;
  void DecidePermission(std::unique_ptr<PermissionRequestData> request_data,
                        BrowserPermissionCallback callback) override;

  // ContentSettingPermissionContextBase:
  ContentSetting GetContentSettingStatusInternal(
      content::RenderFrameHost* render_frame_host,
      const GURL& requesting_origin,
      const GURL& embedding_origin) const override;
};

}  // namespace permissions

#endif  // COMPONENTS_PERMISSIONS_CONTEXTS_GPU_PERMISSION_CONTEXT_H_
