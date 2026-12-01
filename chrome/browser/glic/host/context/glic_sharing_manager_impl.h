// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_CONTEXT_GLIC_SHARING_MANAGER_IMPL_H_
#define CHROME_BROWSER_GLIC_HOST_CONTEXT_GLIC_SHARING_MANAGER_IMPL_H_

#include <memory>
#include <variant>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/glic/host/context/glic_focused_browser_manager.h"
#include "chrome/browser/glic/host/context/glic_focused_tab_manager_interface.h"
#include "chrome/browser/glic/host/context/glic_pin_candidate_provider.h"
#include "chrome/browser/glic/host/context/glic_pinned_tab_manager.h"
#include "chrome/browser/glic/host/context/glic_tab_data.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"

namespace glic {

class GlicStablePinningDelegatingSharingManager;

// Implements GlicSharingManagerInternal and provides additional functionality
// needed by chrome/browser/glic. It also provides some common sharing-related
// functionality.
class GlicSharingManagerImpl : public GlicSharingManagerInternal,
                               public GlicPinCandidateProvider {
 public:
  GlicSharingManagerImpl(
      std::unique_ptr<GlicFocusedTabManagerInterface> focused_tab_manager,
      std::unique_ptr<GlicFocusedBrowserManager> focused_browser_manager,
      GlicPinnedTabManager* pinned_tab_manager,
      Profile* profile);
  GlicSharingManagerImpl(
      std::unique_ptr<GlicFocusedTabManagerInterface> focused_tab_manager,
      GlicFocusedBrowserManager* focused_browser_manager,
      GlicPinnedTabManager* pinned_tab_manager,
      Profile* profile);
  ~GlicSharingManagerImpl() override;

  GlicSharingManagerImpl(const GlicSharingManagerImpl&) = delete;
  GlicSharingManagerImpl& operator=(const GlicSharingManagerImpl&) = delete;

  // Grants special access to internals for enforcing invariants,
  // without exposing generally.
  friend class GlicStablePinningDelegatingSharingManager;

  // GlicSharingManagerInternal implementation.

  using FocusedTabChangedCallback =
      base::RepeatingCallback<void(const FocusedTabData&)>;
  base::CallbackListSubscription AddFocusedTabChangedCallback(
      FocusedTabChangedCallback callback) override;

  using FocusedTabDataChangedCallback =
      base::RepeatingCallback<void(const mojom::TabData*)>;
  base::CallbackListSubscription AddFocusedTabDataChangedCallback(
      FocusedTabDataChangedCallback callback) override;
  FocusedTabData GetFocusedTabData() override;

  using FocusedBrowserChangedCallback =
      base::RepeatingCallback<void(BrowserWindowInterface*)>;
  base::CallbackListSubscription AddFocusedBrowserChangedCallback(
      FocusedBrowserChangedCallback callback) override;
  BrowserWindowInterface* GetFocusedBrowser() const override;

  using TabPinningStatusChangedCallback =
      base::RepeatingCallback<void(tabs::TabInterface*, bool)>;
  base::CallbackListSubscription AddTabPinningStatusChangedCallback(
      TabPinningStatusChangedCallback callback) override;

  using PinnedTabsChangedCallback = base::RepeatingCallback<void(
      const std::vector<raw_ptr<tabs::TabInterface>>&)>;
  base::CallbackListSubscription AddPinnedTabsChangedCallback(
      PinnedTabsChangedCallback callback) override;

  using PinnedTabDataChangedCallback =
      base::RepeatingCallback<void(const TabDataChange&)>;
  base::CallbackListSubscription AddPinnedTabDataChangedCallback(
      PinnedTabDataChangedCallback callback) override;

  using TabPinningStatusEventCallback =
      base::RepeatingCallback<void(tabs::TabInterface*,
                                   GlicPinningStatusEvent)>;
  base::CallbackListSubscription AddTabPinningStatusEventCallback(
      TabPinningStatusEventCallback callback) override;

  bool PinTabs(base::span<const tabs::TabHandle> tab_handles,
               GlicPinTrigger trigger) override;

  void SetPinTrigger(tabs::TabHandle tab_handle,
                     GlicPinTrigger trigger) override;

  bool UnpinTabs(base::span<const tabs::TabHandle> tab_handles,
                 GlicUnpinTrigger trigger) override;

  void UnpinAllTabs(GlicUnpinTrigger trigger) override;

  std::optional<GlicPinnedTabUsage> GetPinnedTabUsage(
      tabs::TabHandle tab_handle) override;

  int32_t GetMaxPinnedTabs() const override;

  int32_t GetNumPinnedTabs() const override;

  bool IsTabPinned(tabs::TabHandle tab_handle) const override;
  bool IsTabShared(tabs::TabInterface* tab) const override;

  bool IsTabFocused(tabs::TabHandle tab_handle) const override;

  int32_t SetMaxPinnedTabs(uint32_t max_pinned_tabs) override;

  std::vector<raw_ptr<tabs::TabInterface>> GetPinnedTabs() const override;

  std::optional<GlicGetContextError> CheckPreliminaryContextSharingEligibility(
      tabs::TabHandle tab_handle) const override;

  void GetContextFromTab(
      tabs::TabHandle tab_handle,
      const mojom::TabContextOptions& options,
      base::OnceCallback<void(GlicGetContextResult)> callback) override;

  void GetContextForActorFromTab(
      tabs::TabHandle tab_handle,
      const mojom::TabContextOptions& options,
      base::OnceCallback<void(GlicGetContextResult)> callback) override;

  void GetImageBytes(
      tabs::TabHandle tab_handle,
      const std::string& document_id,
      int32_t dom_node_id,
      base::OnceCallback<void(GlicGetImageBytesResult)> callback) override;

  void SubscribeToPinCandidates(
      mojom::GetPinCandidatesOptionsPtr options,
      mojo::PendingRemote<mojom::PinCandidatesObserver> observer) override;

  void OnConversationTurnSubmitted() override;

  base::WeakPtr<GlicSharingManagerInternal> GetWeakPtr() override;

 private:
  void GetContextFromTabImpl(
      tabs::TabInterface* tab,
      const mojom::TabContextOptions& options,
      base::OnceCallback<void(GlicGetContextResult)> callback);

  GlicFocusedBrowserManager* focused_browser_manager() const;
  GlicPinnedTabManager* pinned_tab_manager() const;

  std::variant<std::unique_ptr<GlicFocusedBrowserManager>,
               raw_ptr<GlicFocusedBrowserManager>>
      focused_browser_manager_;
  std::unique_ptr<GlicFocusedTabManagerInterface> focused_tab_manager_;
  std::variant<std::unique_ptr<GlicPinnedTabManager>,
               raw_ptr<GlicPinnedTabManager>>
      pinned_tab_manager_;

  // The profile for which to manage sharing.
  raw_ptr<Profile> profile_;

  base::WeakPtrFactory<GlicSharingManagerImpl> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_CONTEXT_GLIC_SHARING_MANAGER_IMPL_H_
