// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/context/glic_sharing_manager_coordinator.h"

#include "chrome/browser/glic/host/context/glic_active_pinned_focused_tab_manager.h"
#include "chrome/browser/glic/host/context/glic_empty_focused_browser_manager.h"
#include "chrome/browser/glic/host/context/glic_pin_candidate_provider_impl.h"
#include "chrome/browser/glic/host/context/glic_pinned_tab_manager_impl.h"
#include "chrome/browser/glic/host/context/glic_sharing_manager_impl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/host/context/glic_focused_browser_manager_impl.h"
#include "chrome/browser/glic/host/context/glic_focused_tab_manager.h"
#else
#include "chrome/browser/glic/host/context/glic_empty_pinned_tab_manager.h"
#endif

namespace glic {

GlicSharingManagerCoordinator::GlicSharingManagerCoordinator(
    Profile* profile,
    GlicInstance* glic_instance,
    GlicWebTabDelegate* web_tab_delegate)
    : pinned_tab_manager_(
          std::make_unique<GlicPinnedTabManagerImpl>(profile,
                                                     glic_instance,
                                                     web_tab_delegate)),
      pin_candidate_provider_(std::make_unique<GlicPinCandidateProviderImpl>(
          profile,
          pinned_tab_manager_.get(),
          web_tab_delegate)),
#if !BUILDFLAG(IS_ANDROID)
      detached_focused_browser_manager_(
          std::make_unique<GlicFocusedBrowserManagerImpl>(glic_instance,
                                                          profile)),
      detached_mode_sharing_manager_(
          std::make_unique<GlicPinAwareDetachedFocusedTabManager>(
              &sharing_manager_,
              detached_focused_browser_manager_.get()),
          detached_focused_browser_manager_.get(),
          pinned_tab_manager_.get(),
          profile),
      live_mode_sharing_manager_(std::make_unique<GlicFocusedTabManager>(
                                     detached_focused_browser_manager_.get()),
                                 detached_focused_browser_manager_.get(),
                                 pinned_tab_manager_.get(),
                                 profile),
#endif
      attached_mode_sharing_manager_(
          std::make_unique<GlicActivePinnedFocusedTabManager>(
              profile,
              &sharing_manager_),
          std::make_unique<GlicEmptyFocusedBrowserManager>(),
          pinned_tab_manager_.get(),
          profile),
      sharing_manager_(&attached_mode_sharing_manager_) {
}

GlicSharingManagerCoordinator::~GlicSharingManagerCoordinator() = default;

GlicSharingManagerInternal&
GlicSharingManagerCoordinator::GetActiveSharingManager() {
  return sharing_manager_;
}

GlicPinCandidateProvider&
GlicSharingManagerCoordinator::pin_candidate_provider() {
  return *pin_candidate_provider_;
}

GlicPinnedTabManager* GlicSharingManagerCoordinator::GetPinnedTabManager() {
  return pinned_tab_manager_.get();
}

GlicFocusedBrowserManager*
GlicSharingManagerCoordinator::GetDetachedFocusedBrowserManager() {
#if !BUILDFLAG(IS_ANDROID)
  return detached_focused_browser_manager_.get();
#else
  return nullptr;
#endif
}

void GlicSharingManagerCoordinator::UpdateState(
    mojom::PanelStateKind panel_state_kind,
    mojom::WebClientMode interaction_mode) {
  if (panel_state_kind != mojom::PanelStateKind::kHidden) {
    last_non_hidden_panel_state_kind_ = panel_state_kind;
  }
  interaction_mode_ = interaction_mode;
  UpdateSharingManagerDelegate();
}

void GlicSharingManagerCoordinator::OnGlicWindowActivationChanged(bool active) {
  sharing_manager_.OnGlicWindowActivationChanged(active);
}

void GlicSharingManagerCoordinator::UpdateSharingManagerDelegate() {
  if (last_non_hidden_panel_state_kind_ == mojom::PanelStateKind::kAttached) {
    sharing_manager_.SetDelegate(&attached_mode_sharing_manager_);
    return;
  }
#if !BUILDFLAG(IS_ANDROID)
  if (interaction_mode_ == mojom::WebClientMode::kAudio) {
    sharing_manager_.SetDelegate(&live_mode_sharing_manager_);
    return;
  }

  sharing_manager_.SetDelegate(&detached_mode_sharing_manager_);
#else
  NOTREACHED() << "Android only has attached mode";
#endif
}

}  // namespace glic
