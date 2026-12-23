// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/bookmarks/bookmarks_service_host_factory.h"

#include <memory>
#include <string>
#include <utility>

#include "base/test/test_future.h"
#include "base/uuid.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/bookmarks/managed_bookmark_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/browser_apis/bookmarks/bookmarks_api.mojom.h"
#include "components/browser_apis/bookmarks/bookmarks_service.h"
#include "components/browser_apis/bookmarks/bookmarks_service_host.h"
#include "components/keyed_service/core/keyed_service_base_factory.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/mojom/base/error.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

std::unique_ptr<TestingProfile> BuildProfileWithLoadedBookmarkModel() {
  TestingProfile::Builder builder;
  builder.AddTestingFactory(BookmarkModelFactory::GetInstance(),
                            BookmarkModelFactory::GetDefaultFactory());
  builder.AddTestingFactory(ManagedBookmarkServiceFactory::GetInstance(),
                            ManagedBookmarkServiceFactory::GetDefaultFactory());
  std::unique_ptr<TestingProfile> profile = builder.Build();
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(profile.get());
  bookmarks::test::WaitForBookmarkModelToLoad(model);
  return profile;
}

bookmarks_api::mojom::BookmarkNodePtr MakeUrlNode(const std::string& title,
                                                  const GURL& url) {
  auto url_node = bookmarks_api::mojom::Url::New();
  url_node->title = title;
  url_node->url = url;
  return bookmarks_api::mojom::BookmarkNode::NewUrl(std::move(url_node));
}

class BookmarksServiceHostFactoryTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(BookmarksServiceHostFactoryTest, LazyAndSharedAcrossProfileAndOtr) {
  std::unique_ptr<TestingProfile> profile =
      BuildProfileWithLoadedBookmarkModel();

  // The host is not created eagerly with the profile.
  const KeyedServiceBaseFactory* base_factory =
      BookmarksServiceHostFactory::GetInstance();
  EXPECT_FALSE(base_factory->IsServiceCreated(profile.get()));

  Profile* otr_profile =
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);

  bookmarks_api::BookmarksServiceHost* host1 =
      BookmarksServiceHostFactory::GetForProfile(profile.get());
  bookmarks_api::BookmarksServiceHost* host2 =
      BookmarksServiceHostFactory::GetForProfile(profile.get());
  bookmarks_api::BookmarksServiceHost* otr_host =
      BookmarksServiceHostFactory::GetForProfile(otr_profile);

  ASSERT_NE(host1, nullptr);
  EXPECT_EQ(host1, host2);
  EXPECT_EQ(host1, otr_host);
  ASSERT_NE(host1->GetBookmarksService(), nullptr);
  EXPECT_TRUE(host1->GetBookmarksService()->GetBookmarks().has_value());

  mojo::Remote<bookmarks_api::mojom::BookmarksService> remote;
  host1->Accept(remote.BindNewPipeAndPassReceiver());
  base::test::TestFuture<
      bookmarks_api::mojom::BookmarksService::GetBookmarksResult>
      future;
  remote->GetBookmarks(future.GetCallback());
  EXPECT_TRUE(future.Get().has_value());
}

TEST_F(BookmarksServiceHostFactoryTest, RespectsEditBookmarksEnabledPref) {
  std::unique_ptr<TestingProfile> profile =
      BuildProfileWithLoadedBookmarkModel();
  bookmarks_api::BookmarksServiceHost* host =
      BookmarksServiceHostFactory::GetForProfile(profile.get());
  ASSERT_NE(host, nullptr);

  mojo::Remote<bookmarks_api::mojom::BookmarksService> remote;
  host->Accept(remote.BindNewPipeAndPassReceiver());

  base::Uuid first_folder_id;
  {
    base::test::TestFuture<
        bookmarks_api::mojom::BookmarksService::GetBookmarksResult>
        snapshot_future;
    remote->GetBookmarks(snapshot_future.GetCallback());
    ASSERT_TRUE(snapshot_future.Get().has_value());
    ASSERT_FALSE(snapshot_future.Get().value()->root->children.empty());
    first_folder_id =
        snapshot_future.Get().value()->root->children[0]->id.value();
  }

  // Disabling `kEditBookmarksEnabled` rejects mutations with
  // `kPermissionDenied`.
  profile->GetPrefs()->SetBoolean(bookmarks::prefs::kEditBookmarksEnabled,
                                  false);
  {
    base::test::TestFuture<
        bookmarks_api::mojom::BookmarksService::CreateBookmarkNodeResult>
        create_future;
    remote->CreateBookmarkNode(
        first_folder_id, 0,
        MakeUrlNode("Blocked", GURL("https://blocked.example")),
        create_future.GetCallback());
    ASSERT_FALSE(create_future.Get().has_value());
    EXPECT_EQ(create_future.Get().error()->code,
              mojo_base::mojom::Code::kPermissionDenied);
  }

  // Re-enabling `kEditBookmarksEnabled` allows mutations again.
  profile->GetPrefs()->SetBoolean(bookmarks::prefs::kEditBookmarksEnabled,
                                  true);
  {
    base::test::TestFuture<
        bookmarks_api::mojom::BookmarksService::CreateBookmarkNodeResult>
        create_future;
    remote->CreateBookmarkNode(
        first_folder_id, 0,
        MakeUrlNode("Allowed", GURL("https://allowed.example")),
        create_future.GetCallback());
    EXPECT_TRUE(create_future.Get().has_value());
  }
}

TEST_F(BookmarksServiceHostFactoryTest, RejectsRootParent) {
  std::unique_ptr<TestingProfile> profile =
      BuildProfileWithLoadedBookmarkModel();
  bookmarks_api::BookmarksServiceHost* host =
      BookmarksServiceHostFactory::GetForProfile(profile.get());
  ASSERT_NE(host, nullptr);

  mojo::Remote<bookmarks_api::mojom::BookmarksService> remote;
  host->Accept(remote.BindNewPipeAndPassReceiver());

  base::test::TestFuture<
      bookmarks_api::mojom::BookmarksService::GetBookmarksResult>
      snapshot_future;
  remote->GetBookmarks(snapshot_future.GetCallback());
  ASSERT_TRUE(snapshot_future.Get().has_value());
  base::Uuid root_id = snapshot_future.Get().value()->root->id;

  // Creating under the synthetic root node is rejected with `kInvalidArgument`.
  base::test::TestFuture<
      bookmarks_api::mojom::BookmarksService::CreateBookmarkNodeResult>
      create_future;
  remote->CreateBookmarkNode(
      root_id, 0, MakeUrlNode("Root Child", GURL("https://root.example")),
      create_future.GetCallback());
  ASSERT_FALSE(create_future.Get().has_value());
  EXPECT_EQ(create_future.Get().error()->code,
            mojo_base::mojom::Code::kInvalidArgument);
}

}  // namespace
