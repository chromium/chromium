// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"

#import <memory>

#import "base/memory/raw_ptr.h"
#import "components/infobars/core/infobar_manager.h"
#import "ios/chrome/browser/infobars/model/test/fake_infobar_ios.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "testing/platform_test.h"
#import "ui/base/page_transition_types.h"

// Test fixture for testing `InfoBarManagerImpl`.
class InfoBarManagerImplTest : public PlatformTest {
 protected:
  InfoBarManagerImplTest() {
    auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
    navigation_manager_ = navigation_manager.get();
    web_state_.SetNavigationManager(std::move(navigation_manager));
    InfoBarManagerImpl::CreateForWebState(&web_state_);
  }

  // Returns the `InfoBarManager` attached to `web_state_`.
  infobars::InfoBarManager* manager() {
    return InfoBarManagerImpl::FromWebState(&web_state_);
  }

  // Adds a `FakeInfobarIOS` to the `InfoBarManager` and returns it.
  infobars::InfoBar* AddInfobar() {
    return manager()->AddInfoBar(std::make_unique<FakeInfobarIOS>());
  }

  // Creates a navigation item with `transition` as its transition type.
  std::unique_ptr<web::NavigationItem> CreateNavigationItem(
      ui::PageTransition transition) {
    std::unique_ptr<web::NavigationItem> item = web::NavigationItem::Create();
    item->SetTransitionType(transition);
    return item;
  }

  // Starts a browser-initiated navigation to `item`. The pending item becomes
  // the visible item while the last committed item is unchanged.
  void StartPendingNavigation(web::NavigationItem* item) {
    navigation_manager_->SetPendingItem(item);
    navigation_manager_->SetVisibleItem(item);
  }

  // Makes `item` the last committed item without notifying observers.
  void SetCommittedItem(web::NavigationItem* item) {
    navigation_manager_->SetPendingItem(nullptr);
    navigation_manager_->SetLastCommittedItem(item);
    navigation_manager_->SetVisibleItem(item);
  }

  // Notifies the `WebState`'s observers that a navigation has committed.
  void NotifyNavigationFinished(bool is_same_document) {
    web::FakeNavigationContext context;
    context.SetWebState(&web_state_);
    context.SetHasCommitted(true);
    context.SetIsSameDocument(is_same_document);
    web_state_.OnNavigationFinished(&context);
  }

  // Commits a navigation to `item` and notifies the `WebState`'s observers.
  void CommitItem(web::NavigationItem* item, bool is_same_document = false) {
    SetCommittedItem(item);
    NotifyNavigationFinished(is_same_document);
  }

  web::FakeWebState web_state_;
  raw_ptr<web::FakeNavigationManager> navigation_manager_ = nullptr;
};

// Tests that an infobar added for the committed page is expired by the commit
// of the next cross-document navigation.
TEST_F(InfoBarManagerImplTest, ExpireInfobarOnNextCommittedNavigation) {
  std::unique_ptr<web::NavigationItem> first_item =
      CreateNavigationItem(ui::PAGE_TRANSITION_TYPED);
  CommitItem(first_item.get());

  AddInfobar();
  ASSERT_EQ(1U, manager()->infobars().size());

  std::unique_ptr<web::NavigationItem> second_item =
      CreateNavigationItem(ui::PAGE_TRANSITION_TYPED);
  CommitItem(second_item.get());
  EXPECT_EQ(0U, manager()->infobars().size());
}

// Tests that an infobar added while a browser-initiated navigation is in
// flight (i.e. while the pending item is the visible item) is expired when
// that navigation commits, since it was added on behalf of the previous page.
TEST_F(InfoBarManagerImplTest, ExpireInfobarAddedDuringPendingNavigation) {
  std::unique_ptr<web::NavigationItem> first_item =
      CreateNavigationItem(ui::PAGE_TRANSITION_TYPED);
  CommitItem(first_item.get());

  // Start a browser-initiated navigation. The page from `first_item` is still
  // displayed and keeps running until the pending navigation commits.
  std::unique_ptr<web::NavigationItem> second_item =
      CreateNavigationItem(ui::PAGE_TRANSITION_TYPED);
  StartPendingNavigation(second_item.get());

  AddInfobar();
  ASSERT_EQ(1U, manager()->infobars().size());

  // Committing the navigation replaces the displayed page, so the infobar
  // added while the previous page was displayed must be expired.
  CommitItem(second_item.get());
  EXPECT_EQ(0U, manager()->infobars().size());
}

// Tests that an infobar replaced while a browser-initiated navigation is in
// flight is expired when that navigation commits.
TEST_F(InfoBarManagerImplTest, ExpireInfobarReplacedDuringPendingNavigation) {
  std::unique_ptr<web::NavigationItem> first_item =
      CreateNavigationItem(ui::PAGE_TRANSITION_TYPED);
  CommitItem(first_item.get());

  infobars::InfoBar* infobar = AddInfobar();
  ASSERT_EQ(1U, manager()->infobars().size());

  std::unique_ptr<web::NavigationItem> second_item =
      CreateNavigationItem(ui::PAGE_TRANSITION_TYPED);
  StartPendingNavigation(second_item.get());

  manager()->ReplaceInfoBar(infobar, std::make_unique<FakeInfobarIOS>());
  ASSERT_EQ(1U, manager()->infobars().size());

  CommitItem(second_item.get());
  EXPECT_EQ(0U, manager()->infobars().size());
}

// Tests that an infobar added while the first navigation of a `WebState` is in
// flight (e.g. when a new tab is inserted) is not expired by that navigation's
// commit.
TEST_F(InfoBarManagerImplTest, KeepInfobarAddedBeforeFirstCommit) {
  std::unique_ptr<web::NavigationItem> item =
      CreateNavigationItem(ui::PAGE_TRANSITION_TYPED);
  StartPendingNavigation(item.get());

  AddInfobar();
  ASSERT_EQ(1U, manager()->infobars().size());

  CommitItem(item.get());
  EXPECT_EQ(1U, manager()->infobars().size());
}

// Tests that an infobar added before the first navigation of a `WebState`
// opened by another page commits is expired by that commit.
TEST_F(InfoBarManagerImplTest, ExpireInfobarAddedBeforeFirstCommitWithOpener) {
  web_state_.SetHasOpener(true);
  std::unique_ptr<web::NavigationItem> item =
      CreateNavigationItem(ui::PAGE_TRANSITION_TYPED);
  StartPendingNavigation(item.get());

  AddInfobar();
  ASSERT_EQ(1U, manager()->infobars().size());

  CommitItem(item.get());
  EXPECT_EQ(0U, manager()->infobars().size());
}

// Tests that an infobar added for a navigation that has already committed is
// not expired by that navigation's own commit notification.
TEST_F(InfoBarManagerImplTest, KeepInfobarAddedForCommittedNavigation) {
  std::unique_ptr<web::NavigationItem> first_item =
      CreateNavigationItem(ui::PAGE_TRANSITION_TYPED);
  CommitItem(first_item.get());

  // The navigation to `second_item` commits before `WebStateObserver`s are
  // notified; an infobar added by an observer notified earlier than
  // `InfoBarManagerImpl` is associated with the committed navigation.
  std::unique_ptr<web::NavigationItem> second_item =
      CreateNavigationItem(ui::PAGE_TRANSITION_TYPED);
  SetCommittedItem(second_item.get());
  AddInfobar();
  ASSERT_EQ(1U, manager()->infobars().size());

  NotifyNavigationFinished(/*is_same_document=*/false);
  EXPECT_EQ(1U, manager()->infobars().size());
}

// Tests that reloading the current page expires its infobars.
TEST_F(InfoBarManagerImplTest, ExpireInfobarOnReload) {
  std::unique_ptr<web::NavigationItem> item =
      CreateNavigationItem(ui::PAGE_TRANSITION_TYPED);
  CommitItem(item.get());

  AddInfobar();
  ASSERT_EQ(1U, manager()->infobars().size());

  item->SetTransitionType(ui::PAGE_TRANSITION_RELOAD);
  CommitItem(item.get());
  EXPECT_EQ(0U, manager()->infobars().size());
}

// Tests that a same-document navigation does not expire infobars.
TEST_F(InfoBarManagerImplTest, KeepInfobarOnSameDocumentNavigation) {
  std::unique_ptr<web::NavigationItem> first_item =
      CreateNavigationItem(ui::PAGE_TRANSITION_TYPED);
  CommitItem(first_item.get());

  AddInfobar();
  ASSERT_EQ(1U, manager()->infobars().size());

  std::unique_ptr<web::NavigationItem> second_item =
      CreateNavigationItem(ui::PAGE_TRANSITION_LINK);
  CommitItem(second_item.get(), /*is_same_document=*/true);
  EXPECT_EQ(1U, manager()->infobars().size());
}
