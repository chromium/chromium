// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/browser_window/public/global_browser_collection_platform_delegate.h"

#include <jni.h>

#include <memory>

#include "chrome/browser/ui/browser_window/internal/jni/GlobalBrowserCollectionPlatformDelegate_jni.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "third_party/jni_zero/jni_zero.h"

struct GlobalBrowserCollectionPlatformDelegate::Impl {
  jni_zero::ScopedJavaGlobalRef<JGlobalBrowserCollectionPlatformDelegate>
      j_delegate;
};

GlobalBrowserCollectionPlatformDelegate::
    GlobalBrowserCollectionPlatformDelegate(GlobalBrowserCollection& parent)
    : impl_(std::make_unique<Impl>()), parent_(parent) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  impl_->j_delegate.Reset(env,
                          GlobalBrowserCollectionPlatformDelegateJni::create(
                              env, reinterpret_cast<int64_t>(this)));
}

GlobalBrowserCollectionPlatformDelegate::
    ~GlobalBrowserCollectionPlatformDelegate() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  impl_->j_delegate->destroy(env);
}

void GlobalBrowserCollectionPlatformDelegate::OnBrowserCreated(
    int64_t j_browser_window_ptr) {
  BrowserWindowInterface* browser_window =
      reinterpret_cast<BrowserWindowInterface*>(j_browser_window_ptr);
  parent_->OnBrowserCreated(browser_window);
}

void GlobalBrowserCollectionPlatformDelegate::OnBrowserClosed(
    int64_t j_browser_window_ptr) {
  BrowserWindowInterface* browser_window =
      reinterpret_cast<BrowserWindowInterface*>(j_browser_window_ptr);
  parent_->OnBrowserClosed(browser_window);
}

void GlobalBrowserCollectionPlatformDelegate::OnBrowserActivated(
    int64_t j_browser_window_ptr) {
  BrowserWindowInterface* browser_window =
      reinterpret_cast<BrowserWindowInterface*>(j_browser_window_ptr);
  parent_->OnBrowserActivated(browser_window);
}

void GlobalBrowserCollectionPlatformDelegate::OnBrowserDeactivated(
    int64_t j_browser_window_ptr) {
  BrowserWindowInterface* browser_window =
      reinterpret_cast<BrowserWindowInterface*>(j_browser_window_ptr);
  parent_->OnBrowserDeactivated(browser_window);
}

DEFINE_JNI(GlobalBrowserCollectionPlatformDelegate)
