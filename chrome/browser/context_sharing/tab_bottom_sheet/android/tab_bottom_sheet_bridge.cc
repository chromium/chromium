// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_sharing/tab_bottom_sheet/android/tab_bottom_sheet_bridge.h"

#include "base/check_deref.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "chrome/browser/android/tab_android.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"

// JNI headers must be included after standard headers to ensure types like
// ui::WindowAndroid and content::WebContents are declared before use, and to
// avoid 'specialization after instantiation' errors for ToJniType.
#include "chrome/browser/context_sharing/tab_bottom_sheet/android/jni_headers/TabBottomSheetNativeInterface_jni.h"

using jni_zero::AttachCurrentThread;

namespace context_sharing {

namespace {
using ManagerInitializedCallbackList =
    base::RepeatingCallbackList<void(ui::WindowAndroid*)>;

ManagerInitializedCallbackList& GetManagerInitializedCallbackList() {
  static base::NoDestructor<ManagerInitializedCallbackList> s_list;
  return *s_list;
}

std::optional<bool> g_is_manager_ready_for_testing;
}  // namespace

void JNI_TabBottomSheetNativeInterface_OnManagerInitialized(
    ui::WindowAndroid* window_android) {
  GetManagerInitializedCallbackList().Notify(window_android);
}

TabBottomSheetBridge::TabBottomSheetBridge(Observer* observer,
                                           tabs::TabInterface* tab)
    : observer_(observer), tab_(CHECK_DEREF(tab)) {
  JNIEnv* env = AttachCurrentThread();
  java_bridge_.Reset(TabBottomSheetNativeInterfaceJni::New(
      env, jni_zero::MakeRaw(this), GetTabAndroid()));
}

TabBottomSheetBridge::~TabBottomSheetBridge() {
  if (java_bridge_) {
    java_bridge_->destroy(AttachCurrentThread());
  }
}

bool TabBottomSheetBridge::Show(
    jni_zero::JavaRef<JCoBrowseViews> co_browse_views,
    bool animate,
    bool starts_expanded) {
  if (co_browse_views.is_null()) {
    return false;
  }
  return java_bridge_->show(AttachCurrentThread(), co_browse_views, animate,
                            starts_expanded);
}

void TabBottomSheetBridge::Close(bool animate) {
  java_bridge_->close(AttachCurrentThread(), animate);
}

void TabBottomSheetBridge::SuppressBottomSheetForTesting(bool suppress) {
  java_bridge_->suppressBottomSheetForTesting(  // IN-TEST
      AttachCurrentThread(), suppress);
}

// static
void TabBottomSheetBridge::SetManagerReadyForTesting(
    std::optional<bool> is_ready) {
  g_is_manager_ready_for_testing = is_ready;
}

// static
void TabBottomSheetBridge::NotifyManagerInitializedForTesting(
    ui::WindowAndroid* window) {
  GetManagerInitializedCallbackList().Notify(window);
}

bool TabBottomSheetBridge::IsManagerReady() const {
  if (g_is_manager_ready_for_testing.has_value()) {
    return *g_is_manager_ready_for_testing;
  }
  if (!java_bridge_) {
    return false;
  }
  return java_bridge_->isManagerReady(AttachCurrentThread());
}

base::CallbackListSubscription
TabBottomSheetBridge::RegisterManagerInitializedCallback(
    ManagerInitializedCallback callback) {
  return GetManagerInitializedCallbackList().Add(std::move(callback));
}

void TabBottomSheetBridge::OnClosed() {
  observer_->OnClosed();
}

void TabBottomSheetBridge::OnSuppressed() {
  observer_->OnSuppressed();
}

void TabBottomSheetBridge::OnOpened(bool is_expanded) {
  observer_->OnOpened(is_expanded);
}

TabAndroid* TabBottomSheetBridge::GetTabAndroid() const {
  return TabAndroid::FromTabHandle(tab_->GetHandle());
}

DEFINE_JNI(TabBottomSheetNativeInterface)

}  // namespace context_sharing
