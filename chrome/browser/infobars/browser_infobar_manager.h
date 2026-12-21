// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_INFOBARS_BROWSER_INFOBAR_MANAGER_H_
#define CHROME_BROWSER_INFOBARS_BROWSER_INFOBAR_MANAGER_H_

#include <map>
#include <memory>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_multi_source_observation.h"
#include "base/scoped_observation.h"
#include "chrome/browser/infobars/infobar_spec.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "components/infobars/core/infobar_delegate.h"
#include "components/infobars/core/infobar_manager.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class BrowserProcess;
class BrowserWindowInterface;
class PrefService;
class Profile;

namespace content {
class WebContents;
}

namespace tabs {
class TabInterface;
}

namespace infobars {

class InfoBar;

// BrowserInfoBarManager handles the lifecycle and scope management of modern
// InfoBars. Registered as a GlobalFeature.
class BrowserInfoBarManager : public BrowserCollectionObserver,
                              public ProfileObserver,
                              public infobars::InfoBarManager::Observer {
 public:
  explicit BrowserInfoBarManager(BrowserProcess* browser_process);
  BrowserInfoBarManager(const BrowserInfoBarManager&) = delete;
  BrowserInfoBarManager& operator=(const BrowserInfoBarManager&) = delete;
  ~BrowserInfoBarManager() override;

  DECLARE_USER_DATA(BrowserInfoBarManager);

  static BrowserInfoBarManager* From(BrowserProcess* browser_process);

  // Registers a spec. Each identifier can only be registered once.
  void Register(InfoBarSpec spec);

  // Returns true if an InfoBarSpec with the given identifier is registered.
  bool IsRegistered(
      infobars::InfoBarDelegate::InfoBarIdentifier identifier) const;

  // Shows the infobar in `tab`. Returns the added infobar, or null if none
  // was added (for example, when a promotional spec is suppressed because
  // `prefs::kPromotionsEnabled` is disabled). The infobar can be closed (and
  // destroyed) at any time; a caller that retains the pointer must hold it
  // via InfoBar::AsWeakPtr().
  infobars::InfoBar* Show(
      tabs::TabInterface* tab,
      infobars::InfoBarDelegate::InfoBarIdentifier identifier);

  // As above, with per-show overrides.
  infobars::InfoBar* Show(
      tabs::TabInterface* tab,
      infobars::InfoBarDelegate::InfoBarIdentifier identifier,
      InfoBarShowParams params);

  // Shows the infobar in `web_contents`, supporting non-tab hosts such as side
  // panels. `web_contents` must be non-null. Returns the added infobar, or null
  // if none was added.
  infobars::InfoBar* Show(
      content::WebContents* web_contents,
      infobars::InfoBarDelegate::InfoBarIdentifier identifier);

  // As above, with per-show overrides.
  infobars::InfoBar* Show(
      content::WebContents* web_contents,
      infobars::InfoBarDelegate::InfoBarIdentifier identifier,
      InfoBarShowParams params);

  // Replaces `old_infobar` in place without reporting a result for it.
  // Returns the replacement infobar, or null if replacement did not occur
  // (for example, when a promotional spec is suppressed because
  // `prefs::kPromotionsEnabled` is disabled), in which case `old_infobar`
  // remains in place untouched.
  infobars::InfoBar* Replace(
      infobars::InfoBar* old_infobar,
      infobars::InfoBarDelegate::InfoBarIdentifier identifier,
      InfoBarShowParams params = InfoBarShowParams());

  // Shows the infobar in every browser. Returns true if any instance was
  // added. Returns false if `identifier` is already active (either process-wide
  // or profile-scoped) or if a promotional spec is suppressed because
  // `prefs::kPromotionsEnabled` is disabled.
  bool ShowGlobally(infobars::InfoBarDelegate::InfoBarIdentifier identifier);

  // As above, with per-show overrides applied to every instance, including
  // ones mirrored into browsers created later. `params.scope` must be
  // unset; scope overrides are a Show() concept.
  bool ShowGlobally(infobars::InfoBarDelegate::InfoBarIdentifier identifier,
                    InfoBarShowParams params);

  // Returns true while the process-wide context created by `ShowGlobally()` is
  // active, even with no open browser windows. Profile-scoped instances created
  // by `ShowForProfile()` do not count. Returns false for unregistered
  // identifiers, attempts rolled back for zero eligible active tabs, and
  // sessions hidden via `Hide()` or dismissed by the user.
  bool IsActiveGlobally(
      infobars::InfoBarDelegate::InfoBarIdentifier identifier) const;

  // Shows a `InfoBarScope::kGlobal` infobar across all eligible browsers
  // belonging to `profile` (which must be non-null). Multiple profiles can
  // concurrently display the same identifier without colliding, and active
  // entries are automatically evicted when `profile` is destroyed. Returns
  // false if `profile->ShutdownStarted()` is true, if a process-wide
  // `ShowGlobally()` or same-profile `ShowForProfile()` instance of
  // `identifier` is already active, or if no instance was added.
  bool ShowForProfile(Profile* profile,
                      infobars::InfoBarDelegate::InfoBarIdentifier identifier);

  // As above, with per-show overrides applied to every instance, including
  // ones mirrored into browsers created later for `profile`. `params.scope`
  // must be unset.
  bool ShowForProfile(Profile* profile,
                      infobars::InfoBarDelegate::InfoBarIdentifier identifier,
                      InfoBarShowParams params);

  // Hides the infobar in `web_contents`. Removes tab-scoped instances;
  // instances tracked by the global machinery are skipped (use the
  // identifier-only overload).
  void Hide(content::WebContents* web_contents,
            infobars::InfoBarDelegate::InfoBarIdentifier identifier);

  // Removes an infobar returned by Show() without reporting a result. No-op
  // if the infobar is already closing.
  void Hide(infobars::InfoBar* infobar);

  // Hides the infobar in browsers belonging to `profile` (which must be
  // non-null). For `InfoBarScope::kGlobal` scope, hides only the
  // `ShowForProfile()` instance scoped to `profile` (leaving other profiles'
  // and process-wide `ShowGlobally()` instances untouched). For
  // `InfoBarScope::kTab` scope, hides every tracked instance in tabs of
  // browsers belonging to `profile`.
  void Hide(Profile* profile,
            infobars::InfoBarDelegate::InfoBarIdentifier identifier);

  // Hides the infobar everywhere. For `InfoBarScope::kGlobal` scope, it is
  // every mirrored instance (both process-wide and profile-scoped), and the
  // infobar stops appearing in new windows and tabs. For `InfoBarScope::kTab`
  // scope, it is every instance that `Show()` or `Replace()` added and that is
  // still showing, in any tab of any browser. The `browser_filter` only applies
  // to `kTab` scope and limits the hiding to the browsers it accepts.
  void Hide(infobars::InfoBarDelegate::InfoBarIdentifier identifier,
            const InfoBarSpec::BrowserFilter& browser_filter =
                InfoBarSpec::BrowserFilter());

  // Populates global infobars on `browser`'s incoming active tab before
  // `BrowserWindow::OnActiveTabChanged()` swaps its `InfoBarContainer`.
  void PrepareForActiveTabChange(BrowserWindowInterface* browser);

  // BrowserCollectionObserver:
  void OnBrowserCreated(BrowserWindowInterface* browser) override;
  void OnBrowserClosed(BrowserWindowInterface* browser) override;

  // ProfileObserver:
  void OnProfileWillBeDestroyed(Profile* profile) override;

  // infobars::InfoBarManager::Observer:
  void OnInfoBarRemoved(infobars::InfoBar* infobar, bool animate) override;
  void OnManagerWillBeDestroyed(infobars::InfoBarManager* manager) override;

 private:
  class TabInfoBarTracker;
  struct GlobalInfoBarContext;
  // Identifies an active global or profile-scoped infobar. `profile` is null
  // for process-wide ShowGlobally() instances and non-null for
  // ShowForProfile() instances.
  struct GlobalInfoBarKey {
    infobars::InfoBarDelegate::InfoBarIdentifier identifier;
    raw_ptr<Profile> profile = nullptr;

    bool operator==(const GlobalInfoBarKey&) const = default;
  };
  struct GlobalInfoBarKeyCompare {
    bool operator()(const GlobalInfoBarKey& a, const GlobalInfoBarKey& b) const;
  };
  using SharedInfoBarSpec = base::RefCountedData<InfoBarSpec>;

  // Shared implementation for the `Show()` overloads, named `ShowInternal()`
  // to distinguish it from public `Show(content::WebContents*, ...)` with the
  // same parameter types. Public `Show()` overloads `CHECK()` their non-null
  // `tab` or `web_contents` argument first; `ShowInternal()` accepts a nullable
  // `web_contents` (such as when `tab->GetContents()` is null), checks spec and
  // policy eligibility, adds the tab-scoped InfoBar, and tracks the instance.
  infobars::InfoBar* ShowInternal(
      content::WebContents* web_contents,
      infobars::InfoBarDelegate::InfoBarIdentifier identifier,
      InfoBarShowParams params);

  bool ShowGlobalInternal(
      Profile* profile,
      infobars::InfoBarDelegate::InfoBarIdentifier identifier,
      InfoBarShowParams params);

  void PopulateGlobalInfoBarsForActiveTab(BrowserWindowInterface* browser);
  GlobalInfoBarContext* FindGlobalContext(const GlobalInfoBarKey& key);
  bool ShouldShowGlobalInfoBarInBrowser(const GlobalInfoBarKey& key,
                                        const GlobalInfoBarContext& context,
                                        BrowserWindowInterface* browser) const;
  void HideGlobalInternal(const GlobalInfoBarKey& key, bool suppress_outcome);
  void StopObservingProfileIfUnused(Profile* profile);
  void OnActiveTabChanged(BrowserWindowInterface* browser);
  void StartObservingBrowsersIfNeeded();
  void StopObservingBrowsersIfIdle();

  // Returns true if `spec` is suppressed by enterprise policy. Checked at show
  // time (`Show()`, `Replace()`, `ShowGlobally()`); already-visible infobars
  // are intentionally not auto-closed mid-session on dynamic policy updates to
  // avoid dismissing prompts the user may actively be reading.
  bool IsBlockedByPolicy(const InfoBarSpec& spec) const;

  const raw_ptr<PrefService> local_state_;
  ui::ScopedUnownedUserData<BrowserInfoBarManager> scoped_unowned_user_data_;

  std::map<infobars::InfoBarDelegate::InfoBarIdentifier,
           scoped_refptr<const SharedInfoBarSpec>>
      registered_specs_;

  // Tracking for active global and profile-scoped infobars and their instances.
  std::map<GlobalInfoBarKey,
           std::unique_ptr<GlobalInfoBarContext>,
           GlobalInfoBarKeyCompare>
      active_global_infobars_;

  // FIFO activation order for `active_global_infobars_`.
  std::vector<GlobalInfoBarKey> active_global_order_;

  const std::unique_ptr<TabInfoBarTracker> tab_infobars_;

  // Track the last active tab's InfoBarManager for each browser.
  std::map<BrowserWindowInterface*, infobars::InfoBarManager*>
      last_active_managers_;

  // Subscriptions for active tab changes in each browser.
  std::map<BrowserWindowInterface*, base::CallbackListSubscription>
      active_tab_subscriptions_;

  base::ScopedObservation<GlobalBrowserCollection, BrowserCollectionObserver>
      browser_collection_observation_{this};

  base::ScopedMultiSourceObservation<Profile, ProfileObserver>
      profile_observations_{this};

  base::ScopedMultiSourceObservation<infobars::InfoBarManager,
                                     infobars::InfoBarManager::Observer>
      infobar_manager_observations_{this};

  base::WeakPtrFactory<BrowserInfoBarManager> weak_factory_{this};
};

}  // namespace infobars

#endif  // CHROME_BROWSER_INFOBARS_BROWSER_INFOBAR_MANAGER_H_
