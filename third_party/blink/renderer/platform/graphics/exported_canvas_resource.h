// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_GRAPHICS_EXPORTED_CANVAS_RESOURCE_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_GRAPHICS_EXPORTED_CANVAS_RESOURCE_H_

#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/threading/platform_thread.h"
#include "components/viz/common/resources/release_callback.h"
#include "components/viz/common/resources/transferable_resource.h"
#include "gpu/command_buffer/client/client_shared_image.h"
#include "gpu/command_buffer/common/sync_token.h"
#include "third_party/blink/renderer/platform/graphics/web_graphics_context_3d_provider_wrapper.h"
#include "third_party/blink/renderer/platform/platform_export.h"
#include "third_party/blink/renderer/platform/wtf/thread_safe_ref_counted.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/hdr_metadata.h"

namespace blink {

class StaticBitmapImage;

class PLATFORM_EXPORT ExportedCanvasResource
    : public ThreadSafeRefCounted<ExportedCanvasResource> {
 public:
  explicit ExportedCanvasResource(
      scoped_refptr<gpu::ClientSharedImage> client_si,
      const gpu::SyncToken& sync_token,
      viz::TransferableResource::ResourceSource resource_source,
      const gfx::HDRMetadata& hdr_metadata,
      base::WeakPtr<WebGraphicsContext3DProviderWrapper> provider,
      bool accelerated_raster,
      base::RepeatingCallback<void(gpu::SyncToken)> wait_sync_token,
      viz::ReleaseCallback release_callback,
      bool use_legacy_external_canvas_resource_bitmap_path);

  ~ExportedCanvasResource();

  static void OnPlaceholderReleasedResource(
      scoped_refptr<ExportedCanvasResource> resource);

  gfx::Size Size() const;
  bool OriginClean() const;
  void SetOriginClean(bool clean);
  // Returns a StaticBitmapImage representing this resource in top-left
  // orientation (`kOriginTopLeft`). For unaccelerated bottom-left resources,
  // pixel rows are vertically flipped during the CPU copy to match the
  // accelerated path's contract.
  scoped_refptr<StaticBitmapImage> Bitmap();
  void EndDisplayCompositorAccess(gpu::SharedImageExportResult export_result,
                                  bool is_lost);
  void EndDisplayCompositorAccess(gpu::SyncToken export_result, bool is_lost);
  viz::TransferableResource PrepareTransferableResource();

  scoped_refptr<gpu::ClientSharedImage> GetSharedImageForTesting() {
    return shared_image_;
  }

  gpu::SyncToken GetSyncTokenForTesting() const { return sync_token_; }

 private:
  bool is_cross_thread() const {
    return base::PlatformThread::CurrentRef() != owning_thread_ref_;
  }

  bool origin_clean_ = true;
  bool is_lost_ = false;
  gpu::SyncToken last_access_sync_token_;

  const base::PlatformThreadRef owning_thread_ref_;
  const scoped_refptr<base::SingleThreadTaskRunner> owning_thread_task_runner_;

  const scoped_refptr<gpu::ClientSharedImage> shared_image_;
  const gpu::SyncToken sync_token_;
  const gfx::HDRMetadata hdr_metadata_;
  const viz::TransferableResource::ResourceSource resource_source_;
  const bool accelerated_raster_;

  base::WeakPtr<WebGraphicsContext3DProviderWrapper> context_provider_wrapper_;

  base::RepeatingCallback<void(gpu::SyncToken)> wait_sync_token_;
  viz::ReleaseCallback release_callback_;

  const bool use_legacy_external_canvas_resource_bitmap_path_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_GRAPHICS_EXPORTED_CANVAS_RESOURCE_H_
