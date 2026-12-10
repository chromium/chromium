// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"

#include <algorithm>

#include "base/check.h"
#include "base/memory/raw_ref.h"
#include "base/no_destructor.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "ui/base/base_window.h"
#include "ui/base/l10n/l10n_util.h"

GlobalBrowserCollection::GlobalBrowserCollection()
    : platform_delegate_(*this) {}

GlobalBrowserCollection::~GlobalBrowserCollection() = default;

// static
GlobalBrowserCollection* GlobalBrowserCollection::GetInstance() {
  CHECK(g_browser_process);
  GlobalFeatures* features = g_browser_process->GetFeatures();
  CHECK(features);
  GlobalBrowserCollection* collection = features->global_browser_collection();
  CHECK(collection);
  return collection;
}

bool GlobalBrowserCollection::IsEmpty() const {
  return browsers_creation_order_.empty();
}

size_t GlobalBrowserCollection::GetSize() const {
  return browsers_creation_order_.size();
}

BrowserCollection::BrowserVector GlobalBrowserCollection::GetBrowsers(
    Order order) {
  CHECK(order == Order::kCreation || order == Order::kActivation);
  return order == Order::kCreation ? browsers_creation_order_
                                   : browsers_activation_order_;
}

void GlobalBrowserCollection::OnBrowserCreated(
    BrowserWindowInterface* browser) {
  browsers_creation_order_.push_back(browser);

  // Push the browser to the back of the activation order list. It will be moved
  // to the front when the browser is eventually activated (which may or may
  // not happen immediately after creation).
  browsers_activation_order_.push_back(browser);

  for (BrowserCollectionObserver& observer : observers()) {
    observer.OnBrowserCreated(browser);
  }
}

void GlobalBrowserCollection::OnBrowserClosed(BrowserWindowInterface* browser) {
  std::erase(browsers_activation_order_, browser);
  std::erase(browsers_creation_order_, browser);
  for (BrowserCollectionObserver& observer : observers()) {
    observer.OnBrowserClosed(browser);
  }
}

void GlobalBrowserCollection::OnBrowserActivated(
    BrowserWindowInterface* browser) {
  // Move `browser` to the front of the activation list.
  auto it = std::ranges::find(browsers_activation_order_, browser);
  CHECK(it != browsers_activation_order_.end());
  std::rotate(browsers_activation_order_.begin(), it, it + 1);

  for (BrowserCollectionObserver& observer : observers()) {
    observer.OnBrowserActivated(browser);
  }
}

void GlobalBrowserCollection::OnBrowserDeactivated(
    BrowserWindowInterface* browser) {
  for (BrowserCollectionObserver& observer : observers()) {
    observer.OnBrowserDeactivated(browser);
  }
}

GlobalBrowserCollectionPlatformDelegate*
GlobalBrowserCollection::GetPlatformDelegate() {
  return &platform_delegate_;
}

BrowserWindowInterface* GlobalBrowserCollection::GetActiveBrowser() {
  BrowserWindowInterface* browser = GetLastActiveBrowser();
  return (browser && browser->GetWindow() && browser->GetWindow()->IsActive())
             ? browser
             : nullptr;
}

size_t GlobalBrowserCollection::GetIncognitoBrowserCount() {
  size_t incognito_browser_count = 0;
  ForEach([&incognito_browser_count](BrowserWindowInterface* browser) {
    if (!browser->GetProfile()->IsIncognitoProfile()) {
      return true;
    }
#if !BUILDFLAG(IS_ANDROID)
    if (browser->GetType() == BrowserWindowInterface::Type::TYPE_DEVTOOLS) {
      return true;
    }
#endif
    incognito_browser_count++;
    return true;
  });
  return incognito_browser_count;
}

size_t GlobalBrowserCollection::GetGuestBrowserCount() {
  size_t guest_browser_count = 0;
  ForEach([&guest_browser_count](BrowserWindowInterface* browser) {
    if (browser->GetProfile()->IsGuestSession()
#if !BUILDFLAG(IS_ANDROID)
        && browser->GetType() != BrowserWindowInterface::Type::TYPE_DEVTOOLS
#endif
    ) {
      ++guest_browser_count;
    }
    return true;
  });
  return guest_browser_count;
}

size_t GlobalBrowserCollection::GetIsolatedBrowserCount() {
  size_t isolated_browser_count = 0;
  ForEach([&isolated_browser_count](BrowserWindowInterface* browser) {
    if (!browser->GetProfile()->IsEnterpriseIsolatedModeProfile()) {
      return true;
    }
#if !BUILDFLAG(IS_ANDROID)
    if (browser->GetType() == BrowserWindowInterface::Type::TYPE_DEVTOOLS) {
      return true;
    }
#endif
    isolated_browser_count++;
    return true;
  });
  return isolated_browser_count;
}

std::u16string
GlobalBrowserCollection::GetDialogWithIncognitoAndIsolatedVariants(
    int incognito_message_id,
    int isolated_message_id,
    int combined_message_id) {
  const size_t isolated_browser_count = GetIsolatedBrowserCount();
  const size_t incognito_browser_count = GetIncognitoBrowserCount();
  if (isolated_browser_count == 0) {
    return l10n_util::GetPluralStringFUTF16(incognito_message_id,
                                            incognito_browser_count);
  }

  if (incognito_browser_count == 0) {
    return l10n_util::GetPluralStringFUTF16(isolated_message_id,
                                            isolated_browser_count);
  }
  return l10n_util::GetPluralStringFUTF16(
      combined_message_id, incognito_browser_count + isolated_browser_count);
}
