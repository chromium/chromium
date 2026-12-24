// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_CONTEXT_MENU_CONTEXT_MENU_NATIVE_DELEGATE_IMPL_H_
#define CHROME_BROWSER_ANDROID_CONTEXT_MENU_CONTEXT_MENU_NATIVE_DELEGATE_IMPL_H_

#include "base/memory/raw_ptr.h"
#include "chrome/browser/contextmenu/jni_headers/ContextMenuNativeDelegateImpl_shared_jni.h"
#include "chrome/common/chrome_render_frame.mojom.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/render_frame_host.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"

namespace content {
class WebContents;
}

class ContextMenuNativeDelegateImpl {
 public:
  explicit ContextMenuNativeDelegateImpl(
      content::WebContents* const web_contents,
      const content::ContextMenuParams& context_menu_params);

  ContextMenuNativeDelegateImpl(const ContextMenuNativeDelegateImpl&) = delete;
  ContextMenuNativeDelegateImpl& operator=(
      const ContextMenuNativeDelegateImpl&) = delete;

  ~ContextMenuNativeDelegateImpl();

  void RetrieveImageForContextMenu(
      content::RenderFrameHost* render_frame_host,
      jni_zero::JavaRef<JCallback<JBitmap>> jcallback,
      int32_t max_width_px,
      int32_t max_height_px);
  void RetrieveImageForShare(
      content::RenderFrameHost* render_frame_host,
      jni_zero::JavaRef<
          JCallback<JContextMenuNativeDelegateImpl_ImageCallbackResult>>
          jcallback,
      int32_t max_width_px,
      int32_t max_height_px,
      int32_t j_image_type);
  void StartDownload(content::RenderFrameHost* render_frame_host,
                     const GURL& gurl,
                     bool jis_media);
  void SearchForImage(content::RenderFrameHost* render_frame_host);
  void InspectElement(content::RenderFrameHost* render_frame_host,
                      int32_t x,
                      int32_t y);
  void SetPictureInPicture(content::RenderFrameHost* render_frame_host,
                           bool enter_pip);
  void CopyVideoFrame(content::RenderFrameHost* render_frame_host);
  void DownloadVideoFrame(content::RenderFrameHost* render_frame_host);
  void ShowInterestInElement();

 protected:
  using ImageRetrieveCallback = base::OnceCallback<void(
      mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame>
          chrome_render_frame_ptr,
      const std::vector<uint8_t>& thumbnail_data,
      const gfx::Size& original_size,
      const gfx::Size& downscaled_size,
      const std::string& image_extension,
      const std::vector<lens::mojom::LatencyLogPtr>)>;

 private:
  void RetrieveImageInternal(ImageRetrieveCallback retrieve_callback,
                             content::RenderFrameHost* render_frame_host,
                             int32_t max_width_px,
                             int32_t max_height_px,
                             chrome::mojom::ImageFormat image_format);

  const raw_ptr<content::WebContents> web_contents_;
  const content::ContextMenuParams context_menu_params_;
};

#endif  // CHROME_BROWSER_ANDROID_CONTEXT_MENU_CONTEXT_MENU_NATIVE_DELEGATE_IMPL_H_
