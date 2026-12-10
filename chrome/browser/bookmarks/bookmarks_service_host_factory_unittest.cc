// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/bookmarks/bookmarks_service_host_factory.h"

#include <memory>

#include "base/test/test_future.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/bookmarks/managed_bookmark_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/browser_apis/bookmarks/bookmarks_api.mojom.h"
#include "components/browser_apis/bookmarks/bookmarks_service.h"
#include "components/browser_apis/bookmarks/bookmarks_service_host.h"
#include "components/keyed_service/core/keyed_service_base_factory.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"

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

}  // namespace
