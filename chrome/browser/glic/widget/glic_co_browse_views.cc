// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/widget/glic_co_browse_views.h"

#include <utility>

#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/context_sharing/tab_bottom_sheet/android/co_browse_views_bridge.h"
#include "chrome/browser/context_sharing/tab_bottom_sheet/public/android/jni_headers/CoBrowseComponentProvider_shared_jni.h"
#include "chrome/browser/glic/android/jni_headers/GlicBottomSheetComponentProvider_jni.h"
#include "chrome/browser/glic/android/jni_headers/GlicSidePanelComponentProvider_jni.h"
#include "chrome/browser/glic/android/jni_headers/GlicUiUtils_jni.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/base/base_window.h"

namespace glic {

GlicCoBrowseViews::GlicCoBrowseViews(base::WeakPtr<tabs::TabInterface> tab,
                                     Profile* profile,
                                     bool is_bottom_sheet)
    : tab_(tab),
      profile_(CHECK_DEREF(profile)),
      is_bottom_sheet_(is_bottom_sheet) {
  if (tab_) {
    will_detach_subscription_ = tab_->RegisterWillDetach(base::BindRepeating(
        &GlicCoBrowseViews::OnTabWillDetach, weak_ptr_factory_.GetWeakPtr()));
  }
  if (is_bottom_sheet_) {
    if (auto* glic_service = GlicKeyedService::Get(&profile_.get())) {
      consent_subscription_ = glic_service->enabling().RegisterOnConsentChanged(
          base::BindRepeating(&GlicCoBrowseViews::UpdateJavaNativeFre,
                              weak_ptr_factory_.GetWeakPtr()));
    }
  }
}

GlicCoBrowseViews::~GlicCoBrowseViews() {
  views_bridge_.reset();
  bottom_sheet_provider_.Reset();
}

base::ScopedClosureRunner GlicCoBrowseViews::Configure(Params params) {
  const uint64_t generation = ++generation_;
  close_callback_ = std::move(params.close_callback);
  on_native_fre_accepted_ = std::move(params.native_fre_accepted_callback);
  ClearContainerFocus();
  SetIsLoading(params.is_loading, /*preserve_focus=*/false);
  SetWebContents(params.web_contents, /*preserve_focus=*/false);
  return base::ScopedClosureRunner(
      base::BindOnce(&GlicCoBrowseViews::ResetIfGenerationMatches,
                     weak_ptr_factory_.GetWeakPtr(), generation));
}

jni_zero::ScopedJavaLocalRef<JCoBrowseViews>
GlicCoBrowseViews::GetOrCreateJavaCoBrowseViews() {
  EnsureBridgeCreated();
  if (!views_bridge_) {
    return nullptr;
  }
  views_bridge_->SetWebContents(web_contents_.get(), /*request_focus=*/false);
  UpdateJavaNativeFre();
  return views_bridge_->GetCoBrowseViews();
}

void GlicCoBrowseViews::RecreateJavaCoBrowseViews() {
  if (views_bridge_) {
    views_bridge_->CreateCoBrowseViews(web_contents_.get(),
                                       /*request_focus=*/false);
  }
}

void GlicCoBrowseViews::OnPanelClosed() {
  ClearContainerFocus();
  ResetNativeFre();
}

void GlicCoBrowseViews::SetWebContents(content::WebContents* web_contents,
                                       bool preserve_focus) {
  const bool had_focus = preserve_focus && HasFocus();
  web_contents_ = web_contents ? web_contents->GetWeakPtr() : nullptr;
  if (views_bridge_) {
    views_bridge_->SetWebContents(web_contents_.get(), /*request_focus=*/false);
  }
  if (had_focus) {
    RequestFocus();
  }
}

void GlicCoBrowseViews::SetIsLoading(bool is_loading, bool preserve_focus) {
  const bool was_showing_placeholder = ShouldShowLoadingPlaceholder();
  const bool had_focus = preserve_focus && HasFocus();
  is_loading_ = is_loading;
  const bool now_showing_placeholder = ShouldShowLoadingPlaceholder();
  if (had_focus && now_showing_placeholder != was_showing_placeholder) {
    // Park focus on the container before hiding either subtree so Android
    // View.setFlags() does not trigger rootViewRequestFocus() on an outgoing
    // focused child.
    RequestContainerFocus();
  }
  UpdateJavaIsLoading();
  if (had_focus && was_showing_placeholder && !now_showing_placeholder) {
    RequestFocus();
  }
}

void GlicCoBrowseViews::RequestFocus() {
  if (!IsBrowserWindowActive() || ShouldShowNativeFre()) {
    return;
  }
  if (web_contents_ && !ShouldShowLoadingPlaceholder()) {
    web_contents_->Focus();
  } else {
    RequestContainerFocus();
  }
}

bool GlicCoBrowseViews::HasFocus() const {
  if (!IsBrowserWindowActive()) {
    return false;
  }
  if (web_contents_) {
    if (auto* view = web_contents_->GetRenderWidgetHostView();
        view && view->HasFocus()) {
      return true;
    }
  }
  return HasContainerFocus();
}

jni_zero::ScopedJavaLocalRef<JView> GlicCoBrowseViews::GetContainerView()
    const {
  if (!views_bridge_) {
    return nullptr;
  }
  return context_sharing::CoBrowseViewsBridge::GetViewFromCoBrowseViews(
      views_bridge_->GetCoBrowseViews());
}

bool GlicCoBrowseViews::RequestContainerFocus() {
  auto container_view = GetContainerView();
  if (!container_view) {
    return false;
  }
  return GlicUiUtilsJni::requestContainerFocus(jni_zero::AttachCurrentThread(),
                                               container_view);
}

bool GlicCoBrowseViews::HasContainerFocus() const {
  auto container_view = GetContainerView();
  if (!container_view) {
    return false;
  }
  return GlicUiUtilsJni::hasContainerFocus(jni_zero::AttachCurrentThread(),
                                           container_view);
}

void GlicCoBrowseViews::ClearContainerFocus() {
  auto container_view = GetContainerView();
  if (!container_view) {
    return;
  }
  GlicUiUtilsJni::clearContainerFocus(jni_zero::AttachCurrentThread(),
                                      container_view);
}

void GlicCoBrowseViews::PrepareForShow(bool show_native_fre) {
  if (is_bottom_sheet_ && show_native_fre) {
    showing_native_fre_ = true;
    ClearContainerFocus();
  }
  UpdateJavaNativeFre();
}

void GlicCoBrowseViews::OnNativeFreAccepted() {
  // Java owns the FRE view teardown after accept, so only clear the state.
  showing_native_fre_ = false;
  UpdateJavaIsLoading();
  if (on_native_fre_accepted_) {
    on_native_fre_accepted_.Run();
  }
}

void GlicCoBrowseViews::DidChangeCloseSignalInterceptStatus() {
  ++close_signal_intercept_status_change_count_for_testing_;
  if (views_bridge_) {
    views_bridge_->DidChangeCloseSignalInterceptStatus();
  }
}

bool GlicCoBrowseViews::HasJavaWebContentsForTesting() const {
  return views_bridge_ &&
         views_bridge_->HasJavaWebContentsForTesting();  // IN-TEST
}

bool GlicCoBrowseViews::HasJavaNativeFreForTesting() const {
  if (!bottom_sheet_provider_) {
    return false;
  }
  return bottom_sheet_provider_->isNativeFreShowingForTesting(  // IN-TEST
      jni_zero::AttachCurrentThread());
}

bool GlicCoBrowseViews::IsShowingNativeFreForTesting() const {
  return ShouldShowNativeFre();
}

bool GlicCoBrowseViews::ShouldShowLoadingPlaceholderForTesting() const {
  return ShouldShowLoadingPlaceholder();
}

void GlicCoBrowseViews::RequestCloseForTesting() {
  OnCloseRequested();
}

void GlicCoBrowseViews::EnsureBridgeCreated() {
  if (views_bridge_) {
    return;
  }
  if (!tab_) {
    return;
  }
  TabAndroid* tab_android = TabAndroid::FromTabInterface(tab_.get());
  if (!tab_android) {
    return;
  }
  JNIEnv* env = jni_zero::AttachCurrentThread();
  // Both providers implement `CoBrowseComponentProvider`; JNI mirror types have
  // a flat hierarchy. `CoBrowseViewsBridge` retains its own global ref, so only
  // the bottom-sheet provider is kept here for native FRE updates.
  jni_zero::ScopedJavaLocalRef<JCoBrowseComponentProvider> component_provider;
  if (is_bottom_sheet_) {
    jni_zero::ScopedJavaLocalRef<JGlicBottomSheetComponentProvider> provider =
        GlicBottomSheetComponentProviderJni::createProvider(
            env, profile_->GetJavaObject(), jni_zero::MakeRaw(this));
    bottom_sheet_provider_.Reset(env, provider);
    component_provider = std::move(provider).As<JCoBrowseComponentProvider>();
  } else {
    component_provider = GlicSidePanelComponentProviderJni::createProvider(env)
                             .As<JCoBrowseComponentProvider>();
  }
  const auto container_type =
      is_bottom_sheet_ ? context_sharing::CoBrowseContainerType::kBottomSheet
                       : context_sharing::CoBrowseContainerType::kSidePanel;
  views_bridge_ = std::make_unique<context_sharing::CoBrowseViewsBridge>(
      *tab_, context_sharing::TabBottomSheetClientType::kGlic, container_type,
      component_provider,
      /*enable_pinch_to_zoom=*/false, kColorGlicBackground,
      kColorGlicPlaceholderElem,
      base::BindRepeating(&GlicCoBrowseViews::OnCloseRequested,
                          weak_ptr_factory_.GetWeakPtr()));

  UpdateJavaIsLoading();
  UpdateJavaNativeFre();
}

void GlicCoBrowseViews::ResetIfGenerationMatches(uint64_t generation) {
  if (generation_ != generation) {
    return;
  }
  close_callback_.Reset();
  on_native_fre_accepted_.Reset();
  ClearContainerFocus();
  SetIsLoading(false, /*preserve_focus=*/false);
  SetWebContents(nullptr, /*preserve_focus=*/false);
}

bool GlicCoBrowseViews::IsBrowserWindowActive() const {
  if (!tab_) {
    return false;
  }
  if (auto* browser_window = tab_->GetBrowserWindowInterface()) {
    if (auto* window = browser_window->GetWindow()) {
      return window->IsActive();
    }
  }
  // Unit tests using MockTabInterface may not attach a BrowserWindowInterface.
  return true;
}

void GlicCoBrowseViews::OnCloseRequested() {
  if (close_callback_) {
    close_callback_.Run();
  }
}

void GlicCoBrowseViews::OnTabWillDetach(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason detach_reason) {
  if (detach_reason == tabs::TabInterface::DetachReason::kDelete) {
    consent_subscription_ = {};
    views_bridge_.reset();
    bottom_sheet_provider_.Reset();
  }
}

bool GlicCoBrowseViews::ShouldShowNativeFre() const {
  return showing_native_fre_ &&
         !GlicEnabling::HasConsentedForProfile(&profile_.get());
}

void GlicCoBrowseViews::UpdateJavaNativeFre() {
  if (!ShouldShowNativeFre()) {
    ResetNativeFre();
    return;
  }
  UpdateJavaIsLoading();
  if (!bottom_sheet_provider_) {
    return;
  }
  bottom_sheet_provider_->configureNativeFre(jni_zero::AttachCurrentThread(),
                                             /*showNativeFre=*/true);
}

void GlicCoBrowseViews::ResetNativeFre() {
  if (std::exchange(showing_native_fre_, false) && bottom_sheet_provider_) {
    bottom_sheet_provider_->configureNativeFre(jni_zero::AttachCurrentThread(),
                                               /*showNativeFre=*/false);
  }
  UpdateJavaIsLoading();
}

bool GlicCoBrowseViews::ShouldShowLoadingPlaceholder() const {
  // The native FRE takes precedence over the loading placeholder. Once the FRE
  // is accepted or dismissed, the placeholder shows if Glic is still loading.
  return is_loading_ && !ShouldShowNativeFre();
}

void GlicCoBrowseViews::UpdateJavaIsLoading() {
  if (views_bridge_) {
    views_bridge_->SetIsLoading(ShouldShowLoadingPlaceholder());
  }
}

DEFINE_JNI(GlicBottomSheetComponentProvider)

}  // namespace glic
