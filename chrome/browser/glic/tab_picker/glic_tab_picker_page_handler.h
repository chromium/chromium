// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_TAB_PICKER_GLIC_TAB_PICKER_PAGE_HANDLER_H_
#define CHROME_BROWSER_GLIC_TAB_PICKER_GLIC_TAB_PICKER_PAGE_HANDLER_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/glic/common/glic_tab_observer.h"
#include "chrome/browser/glic/tab_picker/glic_tab_picker.mojom.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_observer.h"
#include "components/tabs/public/tab_interface.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"

class BrowserWindowInterface;
class Profile;
class ProfileBrowserCollection;

namespace content {
class WebContents;
}  // namespace content

namespace glic {

class GlicTabPickerDelegate;
class GlicTabPreviewProvider;

// Handles Mojo requests and pushes live tab/window/thumbnail updates for
// chrome://glic-tab-picker/.
class GlicTabPickerPageHandler : public tab_picker::mojom::PageHandler,
                                 public BrowserCollectionObserver {
 public:
  GlicTabPickerPageHandler(
      Profile* profile,
      base::WeakPtr<GlicTabPickerDelegate> delegate,
      mojo::PendingRemote<tab_picker::mojom::Page> page,
      mojo::PendingReceiver<tab_picker::mojom::PageHandler> receiver);
  GlicTabPickerPageHandler(const GlicTabPickerPageHandler&) = delete;
  GlicTabPickerPageHandler& operator=(const GlicTabPickerPageHandler&) = delete;
  ~GlicTabPickerPageHandler() override;

  // Sets or replaces the delegate if `GlicTabPickerUI::Initialize()` runs
  // after `CreatePageHandler()`.
  void SetDelegate(base::WeakPtr<GlicTabPickerDelegate> delegate);

  // tab_picker::mojom::PageHandler:
  void GetInitialState(GetInitialStateCallback callback) override;
  void GetShareButtonLabel(uint32_t count,
                           GetShareButtonLabelCallback callback) override;
  void SetPreviewTab(std::optional<int32_t> tab_id) override;
  void ConfirmSelection(const std::vector<int32_t>& selected_tab_ids) override;
  void Cancel() override;

  // BrowserCollectionObserver:
  void OnBrowserCreated(BrowserWindowInterface* browser) override;
  void OnBrowserClosed(BrowserWindowInterface* browser) override;

 private:
  struct EligibilitySubscriptionEntry {
    EligibilitySubscriptionEntry();
    ~EligibilitySubscriptionEntry();
    EligibilitySubscriptionEntry(EligibilitySubscriptionEntry&&);
    EligibilitySubscriptionEntry& operator=(EligibilitySubscriptionEntry&&);

    base::WeakPtr<content::WebContents> observed_contents;
    base::CallbackListSubscription subscription;
    optimization_guide::PageContextEligibilityStatus last_status =
        optimization_guide::PageContextEligibilityStatus::kUnknown;
  };

  void StartObserving();
  void StopObserving();
  void OnDisconnected();
  void SyncTabEligibilitySubscriptions();
  void OnTabEligibilityChanged(
      tabs::TabHandle handle,
      optimization_guide::PageContextEligibilityStatus status);
  void OnTabEvent(const GlicTabEvent& event);
  void OnSelectedTabsChanged();
  void ScheduleWindowsUpdate();
  void FlushScheduledWindowsUpdate();
  void PushWindowsUpdate();
  void OnPreviewUpdated(uint64_t request_id,
                        int32_t tab_id,
                        std::optional<mojo_base::BigBuffer> jpeg_data);

  bool IsPickerManagedTab(tabs::TabInterface* tab) const;
  bool IsEligiblePickerTab(tabs::TabInterface* tab) const;
  tabs::TabInterface* ResolveEligibleTab(int32_t tab_id) const;
  uint32_t ComputeMaxSelectableTabs() const;
  std::vector<tab_picker::mojom::WindowGroupPtr> BuildWindowGroups() const;
  std::vector<int32_t> BuildSharedTabIds() const;

  raw_ptr<Profile> profile_;
  base::WeakPtr<GlicTabPickerDelegate> delegate_;
  mojo::Remote<tab_picker::mojom::Page> page_;
  mojo::Receiver<tab_picker::mojom::PageHandler> receiver_;

  std::unique_ptr<GlicTabObserver> tab_observer_;
  base::ScopedObservation<ProfileBrowserCollection, BrowserCollectionObserver>
      browser_collection_observation_{this};
  base::CallbackListSubscription selection_changed_subscription_;
  base::flat_map<tabs::TabHandle, EligibilitySubscriptionEntry>
      tab_eligibility_subscriptions_;

  uint64_t preview_request_id_ = 0;
  std::optional<int32_t> preview_tab_id_;
  bool initial_state_sent_ = false;
  bool is_closing_ = false;
  bool windows_update_scheduled_ = false;
  std::unique_ptr<GlicTabPreviewProvider> preview_provider_;

  base::WeakPtrFactory<GlicTabPickerPageHandler> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_TAB_PICKER_GLIC_TAB_PICKER_PAGE_HANDLER_H_
