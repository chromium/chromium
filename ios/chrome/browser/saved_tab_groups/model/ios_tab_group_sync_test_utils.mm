// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/saved_tab_groups/model/ios_tab_group_sync_test_utils.h"

#import <memory>
#import <utility>

#import "base/check.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ui/base/page_transition_types.h"
#import "url/gurl.h"

namespace tab_groups::utils {

void ConfigurePendingNavigation(web::FakeWebState* web_state,
                                const GURL& committed_url,
                                const std::u16string& committed_title,
                                const GURL& pending_url,
                                const std::u16string& pending_title,
                                bool pending_is_visible) {
  CHECK(web_state);

  auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
  navigation_manager->AddItem(committed_url, ui::PAGE_TRANSITION_TYPED);
  web::NavigationItem* committed_item = navigation_manager->GetItemAtIndex(0);
  if (!committed_title.empty()) {
    committed_item->SetTitle(committed_title);
  }

  navigation_manager->AddItem(pending_url, ui::PAGE_TRANSITION_TYPED);
  web::NavigationItem* pending_item = navigation_manager->GetItemAtIndex(1);
  navigation_manager->SetLastCommittedItemIndex(0);
  navigation_manager->SetLastCommittedItem(committed_item);
  navigation_manager->SetPendingItem(pending_item);

  if (pending_is_visible) {
    web_state->SetLastCommittedURL(committed_url);
    web_state->SetVisibleURL(pending_url);
    web_state->SetTitle(pending_title);
    navigation_manager->SetVisibleItem(pending_item);
  } else {
    web_state->SetCurrentURL(committed_url);
    web_state->SetTitle(committed_title);
    navigation_manager->SetVisibleItem(committed_item);
  }

  web_state->SetNavigationManager(std::move(navigation_manager));
}

}  // namespace tab_groups::utils
