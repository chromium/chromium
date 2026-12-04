// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_COMMON_GLIC_TAB_OBSERVER_IMPL_H_
#define CHROME_BROWSER_GLIC_COMMON_GLIC_TAB_OBSERVER_IMPL_H_

#include <map>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/glic/common/glic_tab_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "components/tabs/public/tab_interface.h"

class BrowserCollection;
class BrowserWindowInterface;
class TabStripModel;

// Non-Android implementation of GlicTabObserver.
class GlicTabObserverImpl : public GlicTabObserver,
                            public BrowserCollectionObserver,
                            public TabStripModelObserver {
 public:
  GlicTabObserverImpl(Profile* profile, EventCallback callback);
  ~GlicTabObserverImpl() override;

  // BrowserCollectionObserver:
  void OnBrowserCreated(BrowserWindowInterface* browser) override;
  void OnBrowserClosed(BrowserWindowInterface* browser) override;

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;
  void TabGroupedStateChanged(TabStripModel* tab_strip_model,
                              std::optional<tab_groups::TabGroupId> old_group,
                              std::optional<tab_groups::TabGroupId> new_group,
                              tabs::TabHandle tab) override;
  void OnTabGroupChanged(const TabGroupChange& change) override;

 private:
  void StartObservingBrowser(BrowserWindowInterface* browser);
  void StartObservingTab(tabs::TabInterface* tab);
  void StopObservingTab(tabs::TabInterface* tab);
  void OnTabUIChanged();
  TabCreationType DetermineTabCreationType(tabs::TabInterface* new_tab);

  raw_ptr<Profile> profile_;
  EventCallback callback_;
  base::ScopedObservation<BrowserCollection, BrowserCollectionObserver>
      browser_observation_{this};
  std::map<tabs::TabHandle, base::CallbackListSubscription>
      tab_ui_subscriptions_;

  base::WeakPtrFactory<GlicTabObserverImpl> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_GLIC_COMMON_GLIC_TAB_OBSERVER_IMPL_H_
