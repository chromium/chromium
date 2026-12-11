// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_PUBLIC_SERVICE_GLIC_WEB_DOCUMENT_SESSION_H_
#define CHROME_BROWSER_GLIC_PUBLIC_SERVICE_GLIC_WEB_DOCUMENT_SESSION_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/glic/host/glic.mojom-forward.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/glic_instance_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/document_user_data.h"
#include "mojo/public/cpp/bindings/pending_remote.h"

namespace content {
class RenderFrameHost;
}  // namespace content

namespace glic {

class GlicModal;
class GlicSharingManager;
class GlicWebHost;

// Document-scoped session attaching an active Gemini Web primary main-frame
// document to a `GlicInstance` without awakening `GlicInstanceImpl::host_`,
// and owning any active tab-scoped modal UI.
class GlicWebDocumentSession
    : public content::DocumentUserData<GlicWebDocumentSession> {
 public:
  using InstanceChangedCallback =
      base::RepeatingCallback<void(bool is_attached)>;

  ~GlicWebDocumentSession() override;
  GlicWebDocumentSession(const GlicWebDocumentSession&) = delete;
  GlicWebDocumentSession& operator=(const GlicWebDocumentSession&) = delete;

  // Ensures a `GlicWebDocumentSession` exists and is attached for `rfh`.
  // Returns nullptr if `rfh` is not a live active primary main frame in a Glic-
  // enabled non-OTR tab/profile.
  static GlicWebDocumentSession* EnsureForCurrentDocument(
      content::RenderFrameHost* rfh);
  static GlicWebDocumentSession* EnsureForCurrentDocument(
      content::RenderFrameHost* rfh,
      const std::optional<std::string>& initial_conversation_id);

  bool IsAttached() const;
  bool IsActive() const;
  void Detach();

  tabs::TabInterface* tab() const;
  std::optional<InstanceId> instance_id() const;
  std::optional<std::string> conversation_id() const;
  GlicSharingManager* sharing_manager() const;
  std::vector<tabs::TabHandle> GetInstanceWebTabHandles() const;

  base::CallbackListSubscription AddPinnedTabsChangedCallback(
      GlicSharingManagerInternal::PinnedTabsChangedCallback callback);
  base::CallbackListSubscription AddPinnedTabDataChangedCallback(
      GlicSharingManagerInternal::PinnedTabDataChangedCallback callback);
  // Subscribes to throttled pin-candidate change notifications on the
  // currently attached instance. Returns an empty subscription when detached,
  // does not fire an initial notification, and does not survive instance
  // rebinding (`SwitchConversation()` / `RegisterConversation()`) — callers
  // must drop and re-register on `AddInstanceChangedCallback()`.
  base::CallbackListSubscription AddPinCandidatesChangedCallback(
      base::RepeatingClosure callback);
  void SubscribeToTabFavicon(
      tabs::TabHandle tab_handle,
      mojo::PendingRemote<mojom::TabFaviconHandler> remote);
  void UnpinAllTabs(GlicUnpinTrigger trigger);
  // Delegates directly to the attached instance's
  // `GlicPinCandidateProvider::GetPinCandidates()`. Note that the provider
  // scores queries against URL-fallback tab titles, hostnames, and tab-group
  // titles, and retains non-matching tabs in MRU order; callers exposing
  // results to web surfaces should account for ranking-order URL/domain
  // signals in addition to stripping URL/domain fields from responses.
  std::vector<raw_ptr<tabs::TabInterface>> GetPinCandidates(
      const mojom::GetPinCandidatesOptions& options) const;
  void GetContextFromTab(
      tabs::TabHandle tab_handle,
      const mojom::TabContextOptions& options,
      base::OnceCallback<void(GlicGetContextResult)> callback);

  // Switches this web tab session to `conversation_id` (or rotates to a new
  // blank zero-state instance if nullopt/empty) without opening Side Panel.
  bool SwitchConversation(std::optional<std::string> conversation_id,
                          std::optional<std::string> title,
                          std::optional<std::string> turn_id);

  // Registers `conversation_id` on the current blank instance, or rebinds this
  // session onto an existing owner of `conversation_id`.
  bool RegisterConversation(std::string conversation_id,
                            std::optional<std::string> title,
                            std::optional<std::string> turn_id);

  void SetActiveModal(std::unique_ptr<GlicModal> modal);
  void ClearActiveModal();
  GlicModal* active_modal() const { return active_modal_.get(); }
  bool HasOpenModal() const { return active_modal_ != nullptr; }

  // Notified synchronously whenever the bound `GlicInstance` changes or
  // detaches (`is_attached == false`, including during
  // `GlicInstance::RegisterWillBeDestroyed` prior to `GlicSharingManager`
  // destruction).
  base::CallbackListSubscription AddInstanceChangedCallback(
      InstanceChangedCallback callback);

  base::WeakPtr<GlicWebDocumentSession> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  friend class content::DocumentUserData<GlicWebDocumentSession>;

  explicit GlicWebDocumentSession(content::RenderFrameHost* rfh);

  bool Attach(tabs::TabInterface* tab,
              const std::optional<std::string>& initial_conversation_id);
  bool PrepareForConversationChange();
  void OnWebHostInstanceChanged(bool is_attached);
  void OnWebHostBackForwardCacheEvicted();
  void OnWebHostReactivated();
  void ReleaseCachedBlankInstance();

  std::unique_ptr<GlicWebHost> web_host_;
  base::CallbackListSubscription web_host_instance_subscription_;
  base::CallbackListSubscription web_host_bfcache_evicted_subscription_;
  base::CallbackListSubscription web_host_reactivated_subscription_;
  std::unique_ptr<GlicModal> active_modal_;
  std::optional<std::string> last_conversation_id_;
  // Blank, uncommitted instance kept alive while this document resides in
  // BackForwardCache so background cross-origin unpinning continues to run and
  // Back navigation can reassociate with the same instance.
  std::optional<InstanceId> bfcache_instance_id_;
  base::RepeatingCallbackList<void(bool is_attached)>
      instance_changed_callbacks_;

  DOCUMENT_USER_DATA_KEY_DECL();

  base::WeakPtrFactory<GlicWebDocumentSession> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_PUBLIC_SERVICE_GLIC_WEB_DOCUMENT_SESSION_H_
