// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_sharing/tab_bottom_sheet/android/co_browse_views_bridge.h"

#include <cstdint>
#include <utility>

#include "base/android/callback_android.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/context_sharing/tab_bottom_sheet/android/co_browse_container_type.h"
#include "components/tabs/public/tab_interface.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/android/window_android.h"
#include "ui/color/color_provider.h"

// JNI headers must be included after standard headers to ensure types like
// ui::WindowAndroid and content::WebContents are declared before use, and to
// avoid 'specialization after instantiation' errors for ToJniType.
#include "chrome/browser/context_sharing/tab_bottom_sheet/android/jni_headers/CoBrowseViewFactory_jni.h"
#include "chrome/browser/context_sharing/tab_bottom_sheet/android/jni_headers/CoBrowseViews_jni.h"
#include "chrome/browser/context_sharing/tab_bottom_sheet/public/android/jni_headers/CoBrowseComponentProvider_jni.h"

using jni_zero::AttachCurrentThread;

namespace context_sharing {

// static
jni_zero::ScopedJavaLocalRef<jobject>
CoBrowseViewsBridge::GetViewFromCoBrowseViews(
    jni_zero::JavaRef<jobject> java_co_browse_views) {
  if (!java_co_browse_views) {
    return nullptr;
  }
  JNIEnv* env = AttachCurrentThread();
  return Java_CoBrowseViews_getView(env, java_co_browse_views);
}

// static
jni_zero::ScopedJavaLocalRef<jobject>
CoBrowseViewsBridge::GetSidePanelBackPressDelegateFromCoBrowseViews(
    jni_zero::JavaRef<jobject> java_co_browse_views) {
  if (!java_co_browse_views) {
    return nullptr;
  }
  return Java_CoBrowseViews_getSidePanelBackPressDelegate(AttachCurrentThread(),
                                                          java_co_browse_views);
}

CoBrowseViewsBridge::CoBrowseViewsBridge(
    tabs::TabInterface& tab,
    context_sharing::TabBottomSheetClientType client_type,
    context_sharing::CoBrowseContainerType container_type,
    jni_zero::JavaRef<jobject> bottom_sheet_content_provider,
    bool enable_pinch_to_zoom,
    ui::ColorId background_color_id,
    ui::ColorId placeholder_elem_color_id,
    base::RepeatingClosure close_callback)
    : tab_(tab),
      client_type_(client_type),
      container_type_(container_type),
      enable_pinch_to_zoom_(enable_pinch_to_zoom),
      background_color_id_(background_color_id),
      placeholder_elem_color_id_(placeholder_elem_color_id),
      close_callback_(std::move(close_callback)),
      is_tab_active_(tab.IsActivated()),
      bottom_sheet_content_provider_(bottom_sheet_content_provider),
      tab_insert_subscription_(tab.RegisterDidInsert(
          base::BindRepeating(&CoBrowseViewsBridge::OnTabInserted,
                              base::Unretained(this)))),
      tab_did_activate_subscription_(tab.RegisterDidActivate(
          base::BindRepeating(&CoBrowseViewsBridge::OnTabDidActivate,
                              base::Unretained(this)))),
      tab_will_deactivate_subscription_(tab.RegisterWillDeactivate(
          base::BindRepeating(&CoBrowseViewsBridge::OnTabWillDeactivate,
                              base::Unretained(this)))),
      tab_will_detach_subscription_(tab.RegisterWillDetach(
          base::BindRepeating(&CoBrowseViewsBridge::OnTabWillDetach,
                              base::Unretained(this)))) {}

CoBrowseViewsBridge::~CoBrowseViewsBridge() {
  if (bottom_sheet_content_provider_) {
    JNIEnv* env = AttachCurrentThread();
    Java_CoBrowseComponentProvider_destroy(env, bottom_sheet_content_provider_);
    bottom_sheet_content_provider_.Reset();
  }

  DestroyCoBrowseViews();
}

bool CoBrowseViewsBridge::CreateCoBrowseViews(
    content::WebContents* web_contents,
    bool request_focus) {
  Observe(web_contents);
  TabAndroid* tab_android = GetTabAndroid();
  if (!tab_android) {
    LOG(WARNING) << "Cannot create CoBrowseViews: TabAndroid is null.";
    return false;
  }

  content::WebContents* tab_contents = tab_android->GetContents();
  if (!tab_contents) {
    LOG(WARNING)
        << "Cannot create CoBrowseViews: TabAndroid has no WebContents.";
    return false;
  }

  ui::WindowAndroid* window_android = tab_contents->GetTopLevelNativeWindow();
  if (!window_android) {
    LOG(WARNING) << "Cannot create CoBrowseViews: WindowAndroid is null.";
    return false;
  }

  DestroyCoBrowseViews();

  window_android_ = window_android;

  const ui::ColorProvider* color_provider = window_android->GetColorProvider();
  CHECK(color_provider);
  int32_t background_color =
      static_cast<int32_t>(color_provider->GetColor(background_color_id_));
  int32_t placeholder_elem_color = static_cast<int32_t>(
      color_provider->GetColor(placeholder_elem_color_id_));

  if (!tab_android->IsActivated()) {
    is_tab_active_ = false;
  }

  JNIEnv* env = AttachCurrentThread();
  java_co_browse_views_.Reset(Java_CoBrowseViewFactory_buildCoBrowseViews(
      env, window_android, web_contents, background_color,
      placeholder_elem_color, static_cast<int>(client_type_),
      static_cast<int>(container_type_), request_focus,
      bottom_sheet_content_provider_,
      close_callback_ ? close_callback_ : base::DoNothing()));
  if (is_loading_ && !java_co_browse_views_.is_null()) {
    Java_CoBrowseViews_setIsLoading(env, java_co_browse_views_,
                                    /*is_loading=*/true);
  }
  if (!is_tab_active_ && !java_co_browse_views_.is_null()) {
    Java_CoBrowseViews_setIsTabActive(env, java_co_browse_views_,
                                      /*is_tab_active=*/false);
  }

  return !java_co_browse_views_.is_null();
}

void CoBrowseViewsBridge::SetWebContents(content::WebContents* web_contents,
                                         bool request_focus) {
  Observe(web_contents);
  if (web_contents) {
    web_contents->SetIgnoreZoomGestures(!enable_pinch_to_zoom_);
    if (!zoom::ZoomController::FromWebContents(web_contents)) {
      zoom::ZoomController::CreateForWebContents(web_contents);
    }
  }

  TabAndroid* tab_android = GetTabAndroid();
  CHECK(tab_android);
  content::WebContents* tab_contents = tab_android->GetContents();
  ui::WindowAndroid* current_window =
      (tab_contents && !tab_android->IsOffscreenRendering())
          ? tab_contents->GetTopLevelNativeWindow()
          : nullptr;

  if (tab_contents && tab_android->IsOffscreenRendering()) {
    LOG(WARNING)
        << "Tab is offscreen rendering, current_window is set to null.";
  }

  if (!java_co_browse_views_ || (current_window != window_android_ &&
                                 !tab_android->IsOffscreenRendering())) {
    CreateCoBrowseViews(web_contents, request_focus);
    return;
  }

  // Only lower `is_tab_active_` here, never raise it from `IsActivated()`:
  // during the tab model's `willSet` phase `OnTabWillDeactivate` has already
  // cleared `is_tab_active_` while `IsActivated()` still returns true.
  if (!tab_android->IsActivated()) {
    SetTabActive(false);
  }
  JNIEnv* env = AttachCurrentThread();
  Java_CoBrowseViews_setWebContents(env, java_co_browse_views_, web_contents,
                                    request_focus);
}

void CoBrowseViewsBridge::SetIsLoading(bool is_loading) {
  is_loading_ = is_loading;
  if (!java_co_browse_views_.is_null()) {
    JNIEnv* env = AttachCurrentThread();
    Java_CoBrowseViews_setIsLoading(env, java_co_browse_views_, is_loading);
  }
}

jni_zero::ScopedJavaLocalRef<jobject> CoBrowseViewsBridge::GetCoBrowseViews() {
  if (!java_co_browse_views_) {
    return nullptr;
  }
  JNIEnv* env = AttachCurrentThread();
  return jni_zero::ScopedJavaLocalRef<jobject>(env, java_co_browse_views_);
}

bool CoBrowseViewsBridge::HasJavaWebContentsForTesting() const {
  if (!java_co_browse_views_) {
    return false;
  }
  JNIEnv* env = AttachCurrentThread();
  return !Java_CoBrowseViews_getWebContents(env, java_co_browse_views_)
              .is_null();
}

bool CoBrowseViewsBridge::IsEmptyPlaceholderVisibleForTesting() const {
  if (!java_co_browse_views_) {
    return false;
  }
  JNIEnv* env = AttachCurrentThread();
  return Java_CoBrowseViews_isEmptyPlaceholderVisibleForTesting(  // IN-TEST
      env, java_co_browse_views_);
}

void CoBrowseViewsBridge::WebContentsDestroyed() {
  if (java_co_browse_views_) {
    JNIEnv* env = AttachCurrentThread();
    Java_CoBrowseViews_setWebContents(env, java_co_browse_views_, nullptr,
                                      /*requestFocus=*/false);
  }
}

void CoBrowseViewsBridge::DidChangeCloseSignalInterceptStatus() {
  if (java_co_browse_views_) {
    JNIEnv* env = AttachCurrentThread();
    Java_CoBrowseViews_didChangeCloseSignalInterceptStatus(
        env, java_co_browse_views_);
  }
}

void CoBrowseViewsBridge::DestroyCoBrowseViews() {
  if (!java_co_browse_views_) {
    return;
  }
  JNIEnv* env = AttachCurrentThread();
  Java_CoBrowseViews_setWebContents(env, java_co_browse_views_, nullptr,
                                    /*request_focus=*/false);
  Java_CoBrowseViews_destroy(env, java_co_browse_views_);
  java_co_browse_views_.Reset();
  window_android_ = nullptr;
}

TabAndroid* CoBrowseViewsBridge::GetTabAndroid() const {
  return TabAndroid::FromTabHandle(tab_->GetHandle());
}

void CoBrowseViewsBridge::OnTabInserted(tabs::TabInterface* tab) {
  if (!java_co_browse_views_) {
    return;
  }
  TabAndroid* tab_android = GetTabAndroid();
  if (!tab_android) {
    return;
  }
  content::WebContents* tab_contents = tab_android->GetContents();
  ui::WindowAndroid* current_window =
      (tab_contents && !tab_android->IsOffscreenRendering())
          ? tab_contents->GetTopLevelNativeWindow()
          : nullptr;

  if (current_window && current_window != window_android_) {
    CreateCoBrowseViews(web_contents(), /*request_focus=*/false);
  }
}

void CoBrowseViewsBridge::SetTabActive(bool is_tab_active) {
  is_tab_active_ = is_tab_active;
  if (!java_co_browse_views_) {
    return;
  }
  JNIEnv* env = AttachCurrentThread();
  Java_CoBrowseViews_setIsTabActive(env, java_co_browse_views_, is_tab_active_);
}

void CoBrowseViewsBridge::OnTabDidActivate(tabs::TabInterface* tab) {
  SetTabActive(true);
}

void CoBrowseViewsBridge::OnTabWillDeactivate(tabs::TabInterface* tab) {
  SetTabActive(false);
}

void CoBrowseViewsBridge::OnTabWillDetach(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  SetTabActive(false);
}

}  // namespace context_sharing
