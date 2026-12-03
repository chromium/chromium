// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_CONTEXT_GLIC_PIN_CANDIDATE_PROVIDER_IMPL_H_
#define CHROME_BROWSER_GLIC_HOST_CONTEXT_GLIC_PIN_CANDIDATE_PROVIDER_IMPL_H_

#include <memory>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/glic/common/glic_tab_observer.h"
#include "chrome/browser/glic/host/context/glic_pin_candidate_provider.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "mojo/public/cpp/bindings/remote.h"

class Profile;

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace glic {

class GlicPinnedTabManager;
class GlicWebTabDelegate;

// Computes the ranked list of tabs that can be pinned (shared) with a Glic
// instance, and pushes updates to a subscribed observer as tabs change.
class GlicPinCandidateProviderImpl : public GlicPinCandidateProvider {
 public:
  // `pinned_tab_manager` is used to exclude already pinned tabs and must
  // outlive this object. `web_tab_delegate` may be null.
  GlicPinCandidateProviderImpl(Profile* profile,
                               GlicPinnedTabManager* pinned_tab_manager,
                               GlicWebTabDelegate* web_tab_delegate);
  ~GlicPinCandidateProviderImpl() override;

  GlicPinCandidateProviderImpl(const GlicPinCandidateProviderImpl&) = delete;
  GlicPinCandidateProviderImpl& operator=(const GlicPinCandidateProviderImpl&) =
      delete;

  // GlicPinCandidateProvider:
  std::vector<raw_ptr<tabs::TabInterface>> GetPinCandidates(
      const mojom::GetPinCandidatesOptions& options) override;
  void SubscribeToPinCandidates(
      mojom::GetPinCandidatesOptionsPtr options,
      mojo::PendingRemote<mojom::PinCandidatesObserver> observer) override;

  // Visible for testing.
  virtual bool IsValidForSharing(tabs::TabInterface* tab);

 private:
  class UpdateThrottler;

  void OnTabEvent(const GlicTabEvent& event);

  void OnPinCandidatesObserverDisconnected();

  // Sends the current list of pin candidates to the observer.
  void SendPinCandidatesUpdate();

  // Returns a vector of tabs for potential pin candidates. The vector
  // is not sorted or truncated.
  std::vector<raw_ptr<tabs::TabInterface>> GetUnsortedPinCandidates();

  // The profile whose tabs are offered as pin candidates.
  raw_ptr<Profile> profile_;

  raw_ptr<GlicPinnedTabManager> pinned_tab_manager_;
  raw_ptr<GlicWebTabDelegate> web_tab_delegate_;

  // The observer for pin candidate changes.
  mojo::Remote<mojom::PinCandidatesObserver> pin_candidates_observer_;

  // The options for the pin candidate observer.
  mojom::GetPinCandidatesOptionsPtr pin_candidates_options_;

  // A timer to debounce pin candidate updates.
  std::unique_ptr<UpdateThrottler> pin_candidate_updater_;

  // Tracks tab events for the current profile.
  std::unique_ptr<GlicTabObserver> tab_observer_;

  base::WeakPtrFactory<GlicPinCandidateProviderImpl> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_CONTEXT_GLIC_PIN_CANDIDATE_PROVIDER_IMPL_H_
