// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/side_panel/internal/android/dev/side_panel_window_scoped_dev_feature.h"

#include <memory>
#include <string>

#include "base/functional/bind.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/android/side_panel_native_view_android.h"
#include "chrome/browser/ui/side_panel/internal/android/side_panel_coordinator_android.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/grit/theme_resources.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/base/models/image_model.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/ui/side_panel/internal/android/dev_jni_headers/SidePanelWindowScopedDevFeatureImpl_jni.h"

namespace {
using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;
}  // namespace

static int64_t JNI_SidePanelWindowScopedDevFeatureImpl_Init(
    JNIEnv* env,
    JavaRef<JSidePanelWindowScopedDevFeatureImpl> caller,
    BrowserWindowInterface* browser_window) {
  return reinterpret_cast<intptr_t>(
      new SidePanelWindowScopedDevFeature(env, caller, browser_window));
}

SidePanelWindowScopedDevFeature::SidePanelWindowScopedDevFeature(
    JNIEnv* env,
    JavaRef<JSidePanelWindowScopedDevFeatureImpl> java_dev_feature,
    BrowserWindowInterface* browser_window)
    : java_dev_feature_(env, java_dev_feature),
      browser_window_(browser_window) {
  CHECK(browser_window_);

  auto* registry = SidePanelRegistry::From(browser_window_);
  CHECK(registry);

  auto entry = std::make_unique<SidePanelEntry>(
      SidePanelType::kToolbar,
      SidePanelEntry::Key(SidePanelEntry::Id::kSidePanelDev),
      base::BindRepeating(&SidePanelWindowScopedDevFeature::GetOrCreateView,
                          base::Unretained(this)),
      base::BindRepeating([]() { return 0; }));
  entry->SetProperty(kSidePanelTitleKey,
                     std::u16string(u"Developer Panel (Window Scoped)"));
  entry->SetProperty(kSidePanelIconKey,
                     ui::ImageModel::FromResourceId(IDR_PRODUCT_LOGO_32));
  registry->Register(std::move(entry));
}

SidePanelWindowScopedDevFeature::~SidePanelWindowScopedDevFeature() {
  if (auto* registry = SidePanelRegistry::From(browser_window_)) {
    registry->Deregister(
        SidePanelEntry::Key(SidePanelEntry::Id::kSidePanelDev));
  }
}

void SidePanelWindowScopedDevFeature::Toggle() {
  auto* side_panel_ui = SidePanelUI::From(browser_window_);
  CHECK(side_panel_ui);

  side_panel_ui->Toggle(SidePanelEntryKey(SidePanelEntry::Id::kSidePanelDev),
                        SidePanelOpenTrigger::kToolbarButton);
}

void SidePanelWindowScopedDevFeature::Destroy() {
  delete this;
}

SidePanelNativeView SidePanelWindowScopedDevFeature::GetOrCreateView(
    SidePanelEntryScope& scope) const {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JView> view = java_dev_feature()->getOrCreateView(env);
  CHECK(view);
  return std::make_unique<SidePanelNativeViewAndroid>(view);
}

ScopedJavaLocalRef<JSidePanelWindowScopedDevFeatureImpl>
SidePanelWindowScopedDevFeature::java_dev_feature() const {
  JNIEnv* env = AttachCurrentThread();
  // `ScopedJavaGlobalWeakRef` is untyped.
  ScopedJavaLocalRef<JSidePanelWindowScopedDevFeatureImpl> local_ref =
      java_dev_feature_.get(env).As<JSidePanelWindowScopedDevFeatureImpl>();
  CHECK(local_ref);
  return local_ref;
}

DEFINE_JNI(SidePanelWindowScopedDevFeatureImpl)
