// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_TAB_WEB_CONTENTS_DELEGATE_ANDROID_H_
#define CHROME_BROWSER_ANDROID_TAB_WEB_CONTENTS_DELEGATE_ANDROID_H_

#include <memory>
#include <optional>

#include "base/scoped_multi_source_observation.h"
#include "chrome/android/tab_web_contents_delegate_jni/TabWebContentsDelegateAndroidImpl_shared_jni.h"
#include "components/embedder_support/android/delegate/web_contents_delegate_android.h"
#include "components/find_in_page/find_result_observer.h"
#include "components/find_in_page/find_tab_helper.h"
#include "components/paint_preview/buildflags/buildflags.h"
#include "content/public/browser/immersive_playback_options.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/blink/public/mojom/frame/blocked_navigation_types.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "url/origin.h"

namespace content {
struct FileChooserParams;
class WebContents;
}

namespace gfx {
class Rect;
class RectF;
}

namespace url {
class Origin;
}

namespace android {

// Chromium Android specific WebContentsDelegate.
// Should contain any WebContentsDelegate implementations required by
// the Chromium Android port but not to be shared with WebView.
class TabWebContentsDelegateAndroid
    : public web_contents_delegate_android::WebContentsDelegateAndroid,
      public find_in_page::FindResultObserver,
      public content::WebContentsObserver {
 public:
  TabWebContentsDelegateAndroid(
      JNIEnv* env,
      jni_zero::JavaRef<JTabWebContentsDelegateAndroidImpl> obj,
      content::WebContents* web_contents);

  TabWebContentsDelegateAndroid(const TabWebContentsDelegateAndroid&) = delete;
  TabWebContentsDelegateAndroid& operator=(
      const TabWebContentsDelegateAndroid&) = delete;

  ~TabWebContentsDelegateAndroid() override;

  // Marks `web_contents` so that its next `beforeunload` completion leaves the
  // page open, giving Java's TabRemover sole authority to close it. See
  // BeforeUnloadFired().
  //
  // A mark covers exactly one completion and is dropped on the abandonments
  // that leave the tab behind: `web_contents` went away, its primary page
  // changed, or `web_contents` left the tab whose closure marked it. A gone
  // renderer is not among them, because the `beforeunload` timeout still
  // produces a completion for the mark to meet. Some abandonments produce
  // neither a completion nor a drop -- a dispatch consumed by an inner-delegate
  // attach, or a hang on a build with the beforeunload timeout suppressed --
  // and strand the mark until the next completion spends it. A null
  // `web_contents` is a no-op.
  static void SetSuppressBeforeUnloadAutoClose(
      content::WebContents* web_contents,
      bool suppress);

  void BeforeUnloadFired(content::WebContents* web_contents,
                         bool proceed,
                         bool* proceed_to_fire_unload) override;

  void RunFileChooser(content::RenderFrameHost* render_frame_host,
                      scoped_refptr<content::FileSelectListener> listener,
                      const blink::mojom::FileChooserParams& params) override;
  bool ShouldFocusLocationBarByDefault(content::WebContents* source) override;
  void NavigationStateChanged(content::WebContents* source,
                              content::InvalidateTypes changed_flags) override;
  void FindMatchRectsReply(content::WebContents* web_contents,
                           int version,
                           const std::vector<gfx::RectF>& rects,
                           const gfx::RectF& active_rect) override;
  bool IsWebContentsCreationOverridden(
      content::RenderFrameHost* opener,
      content::SiteInstance* source_site_instance,
      content::mojom::WindowContainerType window_container_type,
      const GURL& opener_url,
      const std::string& frame_name,
      const GURL& target_url) override;
  content::WebContents* CreateCustomWebContents(
      content::RenderFrameHost* opener,
      content::SiteInstance* source_site_instance,
      bool is_new_browsing_instance,
      const GURL& opener_url,
      const std::string& frame_name,
      const GURL& target_url,
      ui::mojom::WindowOpenDisposition disposition,
      const blink::mojom::WindowFeatures& window_features,
      const content::StoragePartitionConfig& partition_config,
      content::SessionStorageNamespaceHandle* session_storage_namespace)
      override;
  content::JavaScriptDialogManager* GetJavaScriptDialogManager(
      content::WebContents* source) override;
  void RequestMediaAccessPermission(
      content::WebContents* web_contents,
      const content::MediaStreamRequest& request,
      content::MediaResponseCallback callback) override;
  bool CheckMediaAccessPermission(content::RenderFrameHost* render_frame_host,
                                  const url::Origin& security_origin,
                                  blink::mojom::MediaStreamType type) override;
  void SetOverlayMode(bool use_overlay_mode) override;
  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback) override;
  bool ShouldResumeRequestsForCreatedWindow() override;
  bool ShouldAllowRunningInsecureContent(content::WebContents* web_contents,
                                         bool allowed_per_prefs,
                                         const url::Origin& origin,
                                         const GURL& resource_url) override;
  content::WebContents* AddNewContents(
      content::WebContents* source,
      std::unique_ptr<content::WebContents> new_contents,
      const GURL& target_url,
      ui::mojom::WindowOpenDisposition disposition,
      const blink::mojom::WindowFeatures& window_features,
      bool user_gesture,
      bool* was_blocked) override;
  void OnDidBlockNavigation(
      content::WebContents* web_contents,
      const GURL& blocked_url,
      const GURL& initiator_url,
      const url::Origin& initiator_origin,
      scoped_refptr<content::InitiatorNavigationState>
          initiator_navigation_state,
      blink::mojom::NavigationBlockedReason reason) override;
  void UpdateUserGestureCarryoverInfo(
      content::WebContents* web_contents) override;
  content::PictureInPictureResult EnterPictureInPicture(
      content::WebContents* web_contents) override;
  void ExitPictureInPicture() override;
  bool IsBackForwardCacheSupported(content::WebContents& web_contents) override;
  content::PreloadingEligibility IsPrerender2Supported(
      content::WebContents& web_contents,
      content::PreloadingTriggerType trigger_type) override;
  device::mojom::GeolocationContext* GetInstalledWebappGeolocationContext()
      override;
  content::KeyboardEventProcessingResult PreHandleKeyboardEvent(
      content::WebContents* source,
      const input::NativeWebKeyboardEvent& event) override;
  void RequestPointerLock(content::WebContents* web_contents,
                          bool user_gesture,
                          bool last_unlocked_by_target) override;
  void LostPointerLock() override;

#if BUILDFLAG(ENABLE_PAINT_PREVIEW)
  void CapturePaintPreviewOfSubframe(
      content::WebContents* web_contents,
      const gfx::Rect& rect,
      const base::UnguessableToken& guid,
      content::RenderFrameHost* render_frame_host) override;
#endif

  // find_in_page::FindResultObserver:
  void OnFindResultAvailable(content::WebContents* web_contents) override;
  void OnFindTabHelperDestroyed(find_in_page::FindTabHelper* helper) override;

  // content::WebContentsObserver:
  // Bring WebContentsObserver::BeforeUnloadFired(bool) into the scope so the
  // WebContentsDelegate::BeforeUnloadFired() override below does not hide it.
  using content::WebContentsObserver::BeforeUnloadFired;
  void DidReceiveFindReply(int request_id,
                           int number_of_matches,
                           const gfx::Rect& selection_rect,
                           int active_match_ordinal,
                           bool final_update) override;

  bool ShouldEnableEmbeddedMediaExperience() const;
  bool IsDocumentPictureInPictureBlockedBySystem() const override;
  bool IsPictureInPictureEnabled() const override;
  bool CanShowAppBanners() const;

  // Returns true if this tab is currently presented in the context of custom
  // tabs. Tabs can be moved between different activities so the returned value
  // might change over the lifetime of the tab.
  bool IsCustomTab() const;
  const GURL GetManifestScope() const;
  bool IsInstalledWebappDelegateGeolocation() const;
  bool IsModalContextMenu() const;
  bool IsDynamicSafeAreaInsetsEnabled() const;

  void DraggableRegionsChanged(
      const std::vector<blink::mojom::DraggableRegionPtr>& regions,
      content::WebContents* contents) override;

  bool IsImmersivePlaybackEnabled() const override;

  // Reports whether `web_contents` is currently marked by
  // SetSuppressBeforeUnloadAutoClose(). Production code reads the mark only
  // through BeforeUnloadFired(), which consumes it; this is the non-consuming
  // peek tests need to tell "mark still set" from "mark spent".
  static bool ShouldSuppressBeforeUnloadAutoCloseForTesting(
      const content::WebContents* web_contents);

 private:
  jni_zero::ScopedJavaLocalRef<JTabWebContentsDelegateAndroidImpl>
  GetJavaDelegateImpl(JNIEnv* env) const;

  std::unique_ptr<device::mojom::GeolocationContext>
      installed_webapp_geolocation_context_;

  base::ScopedMultiSourceObservation<find_in_page::FindTabHelper,
                                     find_in_page::FindResultObserver>
      find_result_observations_{this};

  void NavigationStateChangedDeferred(content::WebContents* source,
                                      content::InvalidateTypes changed_flags);

  base::WeakPtrFactory<TabWebContentsDelegateAndroid> weak_ptr_factory_{this};
};

}  // namespace android

#endif  // CHROME_BROWSER_ANDROID_TAB_WEB_CONTENTS_DELEGATE_ANDROID_H_
