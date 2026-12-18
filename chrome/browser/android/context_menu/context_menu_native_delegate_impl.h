// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_CONTEXT_MENU_CONTEXT_MENU_NATIVE_DELEGATE_IMPL_H_
#define CHROME_BROWSER_ANDROID_CONTEXT_MENU_CONTEXT_MENU_NATIVE_DELEGATE_IMPL_H_

#include "base/memory/raw_ptr.h"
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

  void RetrieveImageForContextMenu(JNIEnv* env,
                                   content::RenderFrameHost* render_frame_host,
                                   jni_zero::JavaRef<jobject> jcallback,
                                   int32_t max_width_px,
                                   int32_t max_height_px);
  void RetrieveImageForShare(JNIEnv* env,
                             content::RenderFrameHost* render_frame_host,
                             jni_zero::JavaRef<jobject> jcallback,
                             int32_t max_width_px,
                             int32_t max_height_px,
                             int32_t j_image_type);
  void StartDownload(JNIEnv* env,
                     content::RenderFrameHost* render_frame_host,
                     const GURL& gurl,
                     bool jis_media);
  void SearchForImage(JNIEnv* env, content::RenderFrameHost* render_frame_host);
  void InspectElement(JNIEnv* env,
                      content::RenderFrameHost* render_frame_host,
                      int32_t x,
                      int32_t y);
  void SetPictureInPicture(JNIEnv* env,
                           content::RenderFrameHost* render_frame_host,
                           bool enter_pip);
  void CopyVideoFrame(JNIEnv* env, content::RenderFrameHost* render_frame_host);
  void DownloadVideoFrame(JNIEnv* env,
                          content::RenderFrameHost* render_frame_host);
  void ShowInterestInElement(JNIEnv* env);

 protected:
  using ImageRetrieveCallback = base::OnceCallback<void(
      mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame>
          chrome_render_frame_ptr,
      jni_zero::JavaRef<jobject> jcallback,
      const std::vector<uint8_t>& thumbnail_data,
      const gfx::Size& original_size,
      const gfx::Size& downscaled_size,
      const std::string& image_extension,
      const std::vector<lens::mojom::LatencyLogPtr>)>;

 private:
  void RetrieveImageInternal(JNIEnv* env,
                             ImageRetrieveCallback retrieve_callback,
                             content::RenderFrameHost* render_frame_host,
                             jni_zero::JavaRef<jobject> jcallback,
                             int32_t max_width_px,
                             int32_t max_height_px,
                             chrome::mojom::ImageFormat image_format);

  const raw_ptr<content::WebContents> web_contents_;
  const content::ContextMenuParams context_menu_params_;
};

#endif  // CHROME_BROWSER_ANDROID_CONTEXT_MENU_CONTEXT_MENU_NATIVE_DELEGATE_IMPL_H_
