// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/content_suggestions/ui/cells/content_suggestions_tile_saver.h"

#import <memory>

#import "base/run_loop.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "base/task/thread_pool/thread_pool_instance.h"
#import "base/test/run_until.h"
#import "base/test/task_environment.h"
#import "components/ntp_tiles/ntp_tile.h"
#import "components/prefs/pref_service.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/browser/favicon/ui_bundled/favicon_attributes_provider.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/common/app_group/app_group_constants.h"
#import "ios/chrome/common/ntp_tile/ntp_tile.h"
#import "ios/chrome/common/ui/favicon/favicon_attributes.h"
#import "ios/chrome/test/block_cleanup_test.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "net/base/apple/url_conversions.h"
#import "testing/gtest_mac.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "ui/base/test/ios/ui_image_test_utils.h"

namespace {

// Archives `object` with secure coding into `out_data`, aborting the test on
// failure.
void ArchiveObject(id<NSSecureCoding> object, NSData** out_data) {
  NSError* error = nil;
  NSData* data = [NSKeyedArchiver archivedDataWithRootObject:object
                                       requiringSecureCoding:YES
                                                       error:&error];
  ASSERT_EQ(error, nil);
  ASSERT_NE(data, nil);
  *out_data = data;
}

class ContentSuggestionsTileSaverControllerTest : public BlockCleanupTest {
 protected:
  void SetUp() override {
    BlockCleanupTest::SetUp();

    NSUserDefaults* sharedDefaults = app_group::GetGroupUserDefaults();
    [sharedDefaults
        removeObjectForKey:app_group::kSuggestedItemsForMultiprofile];
    [sharedDefaults
        removeObjectForKey:
            app_group::kSuggestedItemsLastModificationDateForMultiprofile];

    profile_ =
        profile_manager_.AddProfileWithBuilder(TestProfileIOS::Builder());
    account_manager_service_ =
        ChromeAccountManagerServiceFactory::GetForProfile(profile_);
    GetApplicationContext()->GetLocalState()->SetString(
        prefs::kLastUsedProfile, profile_->GetProfileName());

    FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    system_identity_manager->AddIdentity(identity);

    if ([[NSFileManager defaultManager]
            fileExistsAtPath:[TestFaviconDirectory() path]]) {
      [[NSFileManager defaultManager] removeItemAtURL:TestFaviconDirectory()
                                                error:nil];
    }
    CreateMockImage([UIColor blackColor]);
  }

  void TearDown() override {
    account_manager_service_ = nullptr;
    profile_ = nullptr;
    if ([[NSFileManager defaultManager]
            fileExistsAtPath:[TestFaviconDirectory() path]]) {
      [[NSFileManager defaultManager] removeItemAtURL:TestFaviconDirectory()
                                                error:nil];
    }
    BlockCleanupTest::TearDown();
  }

  UIImage* CreateMockImage(UIColor* color) {
    mock_image_ = ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(
        CGSizeMake(10, 10), color);
    // Save the image to disk and reload it.
    NSData* image_data = UIImagePNGRepresentation(mock_image_);
    NSURL* mock_image_url = [NSFileManager.defaultManager.temporaryDirectory
        URLByAppendingPathComponent:@"mock_image"];
    [image_data writeToURL:mock_image_url atomically:YES];
    mock_image_ = [UIImage imageWithContentsOfFile:mock_image_url.path];
    return mock_image_;
  }

  NSURL* TestFaviconDirectory() {
    return
        [[[[NSFileManager defaultManager] URLsForDirectory:NSDocumentDirectory
                                                 inDomains:NSUserDomainMask]
            firstObject] URLByAppendingPathComponent:@"testFaviconDirectory"];
  }

  // Plants a stale file in `TestFaviconDirectory()`, invokes
  // `SaveMostVisitedToDisk` with an empty tile list, and asserts that
  // `ClearOutdatedIcons` finishes and removes the stale file.
  void SaveEmptyTilesAndWaitForOutdatedIconCleanup() {
    NSFileManager* file_manager = NSFileManager.defaultManager;
    NSURL* favicon_directory = TestFaviconDirectory();
    ASSERT_TRUE([file_manager createDirectoryAtURL:favicon_directory
                       withIntermediateDirectories:YES
                                        attributes:nil
                                             error:nil]);
    NSURL* stale_file =
        [favicon_directory URLByAppendingPathComponent:@"stale.png"];
    ASSERT_TRUE([[@"stale" dataUsingEncoding:NSUTF8StringEncoding]
        writeToURL:stale_file
        atomically:YES]);

    id mock_favicon_fetcher = OCMClassMock([FaviconAttributesProvider class]);
    SetupMockCallback(mock_favicon_fetcher, {}, {});
    content_suggestions_tile_saver::SaveMostVisitedToDisk(
        ntp_tiles::NTPTilesVector(), mock_favicon_fetcher, favicon_directory,
        account_manager_service_);
    NSString* stale_file_path = stale_file.path;
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return ![file_manager fileExistsAtPath:stale_file_path]; }));
  }

  void SetupMockCallback(id mock,
                         std::set<GURL> image_urls,
                         std::set<GURL> fallback_urls) {
    OCMStub([[mock ignoringNonObjectArgs]
                fetchFaviconAttributesForURL:GURL()
                                  completion:[OCMArg isNotNil]])
        .andDo(^(NSInvocation* invocation) {
          GURL* urltest;
          [invocation getArgument:&urltest atIndex:2];
          if (image_urls.find(GURL(*urltest)) != image_urls.end()) {
            __unsafe_unretained void (^callback)(id);
            [invocation getArgument:&callback atIndex:3];
            callback([FaviconAttributes attributesWithImage:mock_image_]);
          } else if (fallback_urls.find(GURL(*urltest)) !=
                     fallback_urls.end()) {
            __unsafe_unretained void (^callback)(id);
            [invocation getArgument:&callback atIndex:3];
            callback([FaviconAttributes
                attributesWithMonogram:@"C"
                             textColor:UIColor.whiteColor
                       backgroundColor:UIColor.blueColor
                defaultBackgroundColor:NO]);
          }
        });
  }

  // Checks that `tile` has an image and no fallback data.
  // Checks that `tile` title and url match `expected_title` and
  // `expected_url`.
  // Checks that the file pointed by `tile` match `mock_image_`.
  void VerifyWithImage(NTPTile* tile,
                       NSString* expected_title,
                       NSURL* expected_url) {
    EXPECT_NSNE(tile, nil);
    EXPECT_NSEQ(tile.title, expected_title);
    EXPECT_NSEQ(tile.URL, expected_url);
    EXPECT_NSNE(tile.faviconFileName, nil);
    EXPECT_NSEQ(tile.fallbackTextColor, nil);
    EXPECT_NSEQ(tile.fallbackBackgroundColor, nil);
    EXPECT_TRUE([[NSFileManager defaultManager]
        fileExistsAtPath:[[TestFaviconDirectory()
                             URLByAppendingPathComponent:tile.faviconFileName]
                             path]]);
    UIImage* stored_image = [UIImage
        imageWithContentsOfFile:
            [[TestFaviconDirectory()
                URLByAppendingPathComponent:tile.faviconFileName] path]];
    EXPECT_NSEQ(UIImagePNGRepresentation(stored_image),
                UIImagePNGRepresentation(mock_image_));
  }

  // Checks that `tile` has fallback data.
  // Checks that `tile` title and url match `expected_title` and
  // `expected_url`.
  // Checks that the file pointed by `tile` does not exist.
  void VerifyWithFallback(NTPTile* tile,
                          NSString* expected_title,
                          NSURL* expected_url) {
    EXPECT_NSNE(tile, nil);
    EXPECT_NSEQ(tile.title, expected_title);
    EXPECT_NSEQ(tile.URL, expected_url);
    EXPECT_NSNE(tile.faviconFileName, nil);
    EXPECT_NSEQ(tile.fallbackTextColor, UIColor.whiteColor);
    EXPECT_NSEQ(tile.fallbackBackgroundColor, UIColor.blueColor);
    EXPECT_EQ(tile.fallbackIsDefaultColor, NO);
    EXPECT_FALSE([[NSFileManager defaultManager]
        fileExistsAtPath:[[TestFaviconDirectory()
                             URLByAppendingPathComponent:tile.faviconFileName]
                             path]]);
  }

  // Checks that `tile` has an image and fallback data.
  // Checks that `tile` title and url match `expected_title` and
  // `expected_url`.
  // Checks that the file pointed by `tile` match `mock_image_`.
  void VerifyWithFallbackAndImage(NTPTile* tile,
                                  NSString* expected_title,
                                  NSURL* expected_url) {
    EXPECT_NSNE(tile, nil);
    EXPECT_NSEQ(tile.title, expected_title);
    EXPECT_NSEQ(tile.URL, expected_url);
    EXPECT_NSNE(tile.faviconFileName, nil);
    EXPECT_NSEQ(tile.fallbackTextColor, UIColor.whiteColor);
    EXPECT_NSEQ(tile.fallbackBackgroundColor, UIColor.blueColor);
    EXPECT_EQ(tile.fallbackIsDefaultColor, NO);
    EXPECT_TRUE([[NSFileManager defaultManager]
        fileExistsAtPath:[[TestFaviconDirectory()
                             URLByAppendingPathComponent:tile.faviconFileName]
                             path]]);
    UIImage* stored_image = [UIImage
        imageWithContentsOfFile:
            [[TestFaviconDirectory()
                URLByAppendingPathComponent:tile.faviconFileName] path]];
    EXPECT_NSEQ(UIImagePNGRepresentation(stored_image),
                UIImagePNGRepresentation(mock_image_));
  }

  // Flushes ThreadPool tasks and drains any resulting main-thread replies.
  void FlushAsyncTasks() {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

 protected:
  base::test::TaskEnvironment scoped_task_environment_;
  IOSChromeScopedTestingLocalState local_state;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  raw_ptr<ChromeAccountManagerService> account_manager_service_ = nullptr;
  UIImage* mock_image_;
};

TEST_F(ContentSuggestionsTileSaverControllerTest, SaveMostVisitedToDisk) {
  ntp_tiles::NTPTile image_tile = ntp_tiles::NTPTile();
  image_tile.title = u"Title";
  image_tile.url = GURL("http://image.com");

  ntp_tiles::NTPTile fallback_tile = ntp_tiles::NTPTile();
  fallback_tile.title = u"Title";
  fallback_tile.url = GURL("http://fallback.com");

  id mock_favicon_fetcher = OCMClassMock([FaviconAttributesProvider class]);
  SetupMockCallback(mock_favicon_fetcher, {image_tile.url},
                    {fallback_tile.url});

  ntp_tiles::NTPTilesVector tiles = {
      fallback_tile,  // NTP tile with fallback data
      image_tile,     // NTP tile with favicon
  };

  content_suggestions_tile_saver::SaveMostVisitedToDisk(
      tiles, mock_favicon_fetcher, TestFaviconDirectory(),
      account_manager_service_);
  // Wait for all asynchronous tasks to complete.
  scoped_task_environment_.RunUntilIdle();

  // Read most visited from disk.
  NSDictionary<NSURL*, NTPTile*>* saved_tiles =
      content_suggestions_tile_saver::ReadSavedMostVisited(
          account_manager_service_);

  EXPECT_EQ(saved_tiles.count, 2U);

  NSString* fallback_title = base::SysUTF16ToNSString(fallback_tile.title);
  NSURL* fallback_url = net::NSURLWithGURL(fallback_tile.url);
  NTPTile* fallback_saved_tile = [saved_tiles objectForKey:fallback_url];
  VerifyWithFallback(fallback_saved_tile, fallback_title, fallback_url);

  NSString* image_title = base::SysUTF16ToNSString(image_tile.title);
  NSURL* image_url = net::NSURLWithGURL(image_tile.url);
  NTPTile* image_saved_tile = [saved_tiles objectForKey:image_url];
  VerifyWithImage(image_saved_tile, image_title, image_url);
}

TEST_F(ContentSuggestionsTileSaverControllerTest, UpdateSingleFaviconFallback) {
  // Set up test with 3 saved sites, 2 of which have a favicon.
  ntp_tiles::NTPTile image_tile1 = ntp_tiles::NTPTile();
  image_tile1.title = u"Title1";
  image_tile1.url = GURL("http://image1.com");

  ntp_tiles::NTPTile image_tile2 = ntp_tiles::NTPTile();
  image_tile2.title = u"Title2";
  image_tile2.url = GURL("http://image2.com");

  ntp_tiles::NTPTile fallback_tile = ntp_tiles::NTPTile();
  fallback_tile.title = u"Title";
  fallback_tile.url = GURL("http://fallback.com");

  id mock_favicon_fetcher = OCMClassMock([FaviconAttributesProvider class]);
  SetupMockCallback(mock_favicon_fetcher, {image_tile1.url, image_tile2.url},
                    {fallback_tile.url});

  ntp_tiles::NTPTilesVector tiles = {image_tile1, fallback_tile, image_tile2};

  content_suggestions_tile_saver::SaveMostVisitedToDisk(
      tiles, mock_favicon_fetcher, TestFaviconDirectory(),
      account_manager_service_);
  // Wait for all asynchronous tasks to complete.
  scoped_task_environment_.RunUntilIdle();

  // Read most visited from disk.
  NSDictionary<NSURL*, NTPTile*>* saved_tiles =
      content_suggestions_tile_saver::ReadSavedMostVisited(
          account_manager_service_);

  EXPECT_EQ(saved_tiles.count, 3U);

  NSString* image_title1 = base::SysUTF16ToNSString(image_tile1.title);
  NSURL* image_url1 = net::NSURLWithGURL(image_tile1.url);
  NTPTile* image_saved_tile1 = [saved_tiles objectForKey:image_url1];
  VerifyWithImage(image_saved_tile1, image_title1, image_url1);

  NSString* image_title2 = base::SysUTF16ToNSString(image_tile2.title);
  NSURL* image_url2 = net::NSURLWithGURL(image_tile2.url);
  NTPTile* image_saved_tile2 = [saved_tiles objectForKey:image_url2];
  VerifyWithImage(image_saved_tile2, image_title2, image_url2);

  NSString* fallback_title = base::SysUTF16ToNSString(fallback_tile.title);
  NSURL* fallback_url = net::NSURLWithGURL(fallback_tile.url);
  NTPTile* fallback_saved_tile = [saved_tiles objectForKey:fallback_url];
  VerifyWithFallback(fallback_saved_tile, fallback_title, fallback_url);

  // Mock returning a fallback value for the first image tile.
  id mock_favicon_fetcher2 = OCMClassMock([FaviconAttributesProvider class]);
  SetupMockCallback(mock_favicon_fetcher2, {image_tile2.url},
                    {image_tile1.url, fallback_tile.url});
  content_suggestions_tile_saver::UpdateSingleFavicon(
      image_tile1.url, mock_favicon_fetcher2, TestFaviconDirectory(),
      account_manager_service_);
  // Wait for all asynchronous tasks to complete.
  scoped_task_environment_.RunUntilIdle();

  // Read most visited from disk.
  NSDictionary<NSURL*, NTPTile*>* saved_tiles_after_update =
      content_suggestions_tile_saver::ReadSavedMostVisited(
          account_manager_service_);

  EXPECT_EQ(saved_tiles_after_update.count, 3U);

  // Verify that the first image tile now has callback data.
  image_saved_tile1 = [saved_tiles_after_update objectForKey:image_url1];
  VerifyWithFallback(image_saved_tile1, image_title1, image_url1);

  // Verify that the other two tiles did not change.
  image_saved_tile2 = [saved_tiles objectForKey:image_url2];
  VerifyWithImage(image_saved_tile2, image_title2, image_url2);
  fallback_saved_tile = [saved_tiles_after_update objectForKey:fallback_url];
  VerifyWithFallback(fallback_saved_tile, fallback_title, fallback_url);
}

// Checks that the image saved for an item is deleted when the item is deleted.
TEST_F(ContentSuggestionsTileSaverControllerTest, DeleteOutdatedImage) {
  ntp_tiles::NTPTile image_tile1 = ntp_tiles::NTPTile();
  image_tile1.title = u"Title";
  image_tile1.url = GURL("http://image1.com");

  ntp_tiles::NTPTile image_tile2 = ntp_tiles::NTPTile();
  image_tile2.title = u"Title";
  image_tile2.url = GURL("http://image2.com");

  id mock_favicon_fetcher = OCMClassMock([FaviconAttributesProvider class]);
  SetupMockCallback(mock_favicon_fetcher, {image_tile1.url, image_tile2.url},
                    {});

  ntp_tiles::NTPTilesVector tiles = {
      image_tile1,
  };

  content_suggestions_tile_saver::SaveMostVisitedToDisk(
      tiles, mock_favicon_fetcher, TestFaviconDirectory(),
      account_manager_service_);
  // Wait for all asynchronous tasks to complete.
  scoped_task_environment_.RunUntilIdle();

  NSDictionary<NSURL*, NTPTile*>* saved_tiles =
      content_suggestions_tile_saver::ReadSavedMostVisited(
          account_manager_service_);
  NSString* image_title1 = base::SysUTF16ToNSString(image_tile1.title);
  NSURL* image_url1 = net::NSURLWithGURL(image_tile1.url);
  NTPTile* saved_tile1 = [saved_tiles objectForKey:image_url1];
  VerifyWithImage(saved_tile1, image_title1, image_url1);

  ntp_tiles::NTPTilesVector tiles2 = {
      image_tile2,
  };

  content_suggestions_tile_saver::SaveMostVisitedToDisk(
      tiles2, mock_favicon_fetcher, TestFaviconDirectory(),
      account_manager_service_);
  // Wait for all asynchronous tasks to complete.
  scoped_task_environment_.RunUntilIdle();
  NSDictionary<NSURL*, NTPTile*>* saved_tiles2 =
      content_suggestions_tile_saver::ReadSavedMostVisited(
          account_manager_service_);
  NSString* image_title2 = base::SysUTF16ToNSString(image_tile2.title);
  NSURL* image_url2 = net::NSURLWithGURL(image_tile2.url);
  NTPTile* saved_tile2 = [saved_tiles2 objectForKey:image_url2];
  VerifyWithImage(saved_tile2, image_title2, image_url2);

  EXPECT_FALSE([[NSFileManager defaultManager]
      fileExistsAtPath:[[TestFaviconDirectory()
                           URLByAppendingPathComponent:saved_tile1
                                                           .faviconFileName]
                           path]]);
}

// Checks the different icon transition for an item.
// Checks that when a fallback exists, it persists even if an image is set.
// Checks that if a new icon is received it replaces the old one.
TEST_F(ContentSuggestionsTileSaverControllerTest, UpdateEntry) {
  ntp_tiles::NTPTile tile = ntp_tiles::NTPTile();

  // Set up a red favicon.
  tile.title = u"Title";
  tile.url = GURL("http://url.com");
  NSString* ns_title = base::SysUTF16ToNSString(tile.title);
  NSURL* ns_url = net::NSURLWithGURL(tile.url);

  UIImage* red_image = CreateMockImage([UIColor redColor]);
  id mock_favicon_image_fetcher =
      OCMClassMock([FaviconAttributesProvider class]);
  SetupMockCallback(mock_favicon_image_fetcher, {tile.url}, {});
  id mock_favicon_fallback_fetcher =
      OCMClassMock([FaviconAttributesProvider class]);
  SetupMockCallback(mock_favicon_fallback_fetcher, {}, {tile.url});
  ntp_tiles::NTPTilesVector tiles = {
      tile,
  };
  content_suggestions_tile_saver::SaveMostVisitedToDisk(
      tiles, mock_favicon_image_fetcher, TestFaviconDirectory(),
      account_manager_service_);
  // Wait for all asynchronous tasks to complete.
  scoped_task_environment_.RunUntilIdle();
  NSDictionary<NSURL*, NTPTile*>* saved =
      content_suggestions_tile_saver::ReadSavedMostVisited(
          account_manager_service_);
  NTPTile* saved_tile = [saved objectForKey:ns_url];
  VerifyWithImage(saved_tile, ns_title, ns_url);

  // Update image to blue
  UIImage* blue_image = CreateMockImage([UIColor blueColor]);
  EXPECT_NSNE(UIImagePNGRepresentation(red_image),
              UIImagePNGRepresentation(blue_image));
  content_suggestions_tile_saver::SaveMostVisitedToDisk(
      tiles, mock_favicon_image_fetcher, TestFaviconDirectory(),
      account_manager_service_);
  // Wait for all asynchronous tasks to complete.
  scoped_task_environment_.RunUntilIdle();
  saved = content_suggestions_tile_saver::ReadSavedMostVisited(
      account_manager_service_);
  saved_tile = [saved objectForKey:ns_url];
  VerifyWithImage(saved_tile, ns_title, ns_url);

  // Update with fallback
  content_suggestions_tile_saver::SaveMostVisitedToDisk(
      tiles, mock_favicon_fallback_fetcher, TestFaviconDirectory(),
      account_manager_service_);
  // Wait for all asynchronous tasks to complete.
  scoped_task_environment_.RunUntilIdle();
  saved = content_suggestions_tile_saver::ReadSavedMostVisited(
      account_manager_service_);
  saved_tile = [saved objectForKey:ns_url];
  VerifyWithFallback(saved_tile, ns_title, ns_url);

  // Update image to green
  UIImage* green_image = CreateMockImage([UIColor greenColor]);
  EXPECT_NSNE(UIImagePNGRepresentation(blue_image),
              UIImagePNGRepresentation(green_image));
  content_suggestions_tile_saver::SaveMostVisitedToDisk(
      tiles, mock_favicon_image_fetcher, TestFaviconDirectory(),
      account_manager_service_);
  // Wait for all asynchronous tasks to complete.
  scoped_task_environment_.RunUntilIdle();
  saved = content_suggestions_tile_saver::ReadSavedMostVisited(
      account_manager_service_);
  saved_tile = [saved objectForKey:ns_url];
  // Fallback should still be present.
  VerifyWithFallbackAndImage(saved_tile, ns_title, ns_url);

  // Remove tile.
  content_suggestions_tile_saver::SaveMostVisitedToDisk(
      ntp_tiles::NTPTilesVector(), mock_favicon_image_fetcher,
      TestFaviconDirectory(), account_manager_service_);
  // Wait for all asynchronous tasks to complete.
  scoped_task_environment_.RunUntilIdle();
  EXPECT_FALSE([[NSFileManager defaultManager]
      fileExistsAtPath:[[TestFaviconDirectory()
                           URLByAppendingPathComponent:saved_tile
                                                           .faviconFileName]
                           path]]);
}

// Tests that `SaveMostVisitedToDisk` does not strongly retain
// `favicon_provider` across its background task and handles deallocation of
// the provider before the reply runs.
TEST_F(ContentSuggestionsTileSaverControllerTest,
       SaveMostVisitedToDiskDoesNotRetainFaviconProvider) {
  ntp_tiles::NTPTile image_tile;
  image_tile.title = u"Title";
  image_tile.url = GURL("http://image.com");
  ntp_tiles::NTPTilesVector tiles = {image_tile};

  __weak FaviconAttributesProvider* weak_favicon_fetcher = nil;
  @autoreleasepool {
    id mock_favicon_fetcher = OCMClassMock([FaviconAttributesProvider class]);
    weak_favicon_fetcher = mock_favicon_fetcher;
    ASSERT_TRUE(weak_favicon_fetcher);

    content_suggestions_tile_saver::SaveMostVisitedToDisk(
        tiles, mock_favicon_fetcher, TestFaviconDirectory(),
        account_manager_service_);
  }

  EXPECT_FALSE(weak_favicon_fetcher);

  // Drain `ClearOutdatedIcons` and its `GetFaviconsAndSave` reply to confirm
  // the reply completes safely after the provider is deallocated.
  FlushAsyncTasks();
}

// Tests that `UpdateSingleFavicon` ignores an async favicon callback if
// `account_manager_service` is destroyed before the callback runs.
TEST_F(ContentSuggestionsTileSaverControllerTest,
       UpdateSingleFaviconIgnoresCallbackAfterAccountManagerServiceDestroyed) {
  auto temp_account_manager_service =
      std::make_unique<ChromeAccountManagerService>(
          GetApplicationContext()->GetLocalState(), profile_->GetProfileName());

  ntp_tiles::NTPTile image_tile;
  image_tile.title = u"Title";
  image_tile.url = GURL("http://image.com");
  ntp_tiles::NTPTilesVector tiles = {image_tile};

  id mock_initial_fetcher = OCMClassMock([FaviconAttributesProvider class]);
  SetupMockCallback(mock_initial_fetcher, {image_tile.url}, {});
  content_suggestions_tile_saver::SaveMostVisitedToDisk(
      tiles, mock_initial_fetcher, TestFaviconDirectory(),
      temp_account_manager_service.get());

  NSURL* image_url = net::NSURLWithGURL(image_tile.url);
  NTPTile* initial_tile = [content_suggestions_tile_saver::ReadSavedMostVisited(
      account_manager_service_) objectForKey:image_url];
  ASSERT_NSNE(initial_tile, nil);
  NSString* favicon_path = [[TestFaviconDirectory()
      URLByAppendingPathComponent:initial_tile.faviconFileName] path];
  ASSERT_TRUE(base::test::RunUntil([&] {
    return [[NSFileManager defaultManager] fileExistsAtPath:favicon_path];
  }));

  __block void (^captured_callback)(FaviconAttributes*) = nil;
  id mock_async_fetcher = OCMClassMock([FaviconAttributesProvider class]);
  id capture_callback =
      [OCMArg checkWithBlock:^BOOL(void (^callback)(FaviconAttributes*)) {
        captured_callback = callback;
        return callback != nil;
      }];
  OCMStub([[mock_async_fetcher ignoringNonObjectArgs]
      fetchFaviconAttributesForURL:GURL()
                        completion:capture_callback]);

  content_suggestions_tile_saver::UpdateSingleFavicon(
      image_tile.url, mock_async_fetcher, TestFaviconDirectory(),
      temp_account_manager_service.get());
  ASSERT_TRUE(captured_callback);

  temp_account_manager_service->Shutdown();
  temp_account_manager_service.reset();

  captured_callback([FaviconAttributes attributesWithMonogram:@"C"
                                                    textColor:UIColor.whiteColor
                                              backgroundColor:UIColor.blackColor
                                       defaultBackgroundColor:NO]);
  UIImage* replacement_image =
      ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(CGSizeMake(10, 10),
                                                            UIColor.whiteColor);
  captured_callback([FaviconAttributes attributesWithImage:replacement_image]);
  FlushAsyncTasks();

  NSDictionary<NSURL*, NTPTile*>* saved_tiles =
      content_suggestions_tile_saver::ReadSavedMostVisited(
          account_manager_service_);
  NSString* image_title = base::SysUTF16ToNSString(image_tile.title);
  VerifyWithImage([saved_tiles objectForKey:image_url], image_title, image_url);
}

// Tests that `SaveMostVisitedToDisk` and `UpdateSingleFavicon` safely no-op
// when `account_manager_service` is null.
TEST_F(ContentSuggestionsTileSaverControllerTest,
       SaveAndUpdateNoOpWithNullAccountManagerService) {
  ntp_tiles::NTPTile tile;
  tile.title = u"Title";
  tile.url = GURL("http://image.com");
  ntp_tiles::NTPTilesVector tiles = {tile};

  id strict_mock_fetcher =
      OCMStrictClassMock([FaviconAttributesProvider class]);
  content_suggestions_tile_saver::SaveMostVisitedToDisk(
      tiles, strict_mock_fetcher, TestFaviconDirectory(), nullptr);
  content_suggestions_tile_saver::UpdateSingleFavicon(
      tile.url, strict_mock_fetcher, TestFaviconDirectory(), nullptr);
  FlushAsyncTasks();

  EXPECT_EQ(content_suggestions_tile_saver::ReadSavedMostVisited(
                account_manager_service_)
                .count,
            0U);
}

// Tests that non-dictionary values stored in shared user defaults are ignored
// without crashing and are safely overwritten on the next save.
TEST_F(ContentSuggestionsTileSaverControllerTest,
       MalformedUserDefaultsTopLevelTypeIgnoredAndOverwritten) {
  NSUserDefaults* shared_defaults = app_group::GetGroupUserDefaults();
  [shared_defaults setObject:@"invalid_string_entry"
                      forKey:app_group::kSuggestedItemsForMultiprofile];
  [shared_defaults
      setObject:@"invalid_string_entry"
         forKey:app_group::kSuggestedItemsLastModificationDateForMultiprofile];

  EXPECT_EQ(content_suggestions_tile_saver::ReadSavedMostVisited(
                account_manager_service_)
                .count,
            0U);
  EXPECT_EQ(content_suggestions_tile_saver::ReadSavedMostVisited(nullptr).count,
            0U);

  ntp_tiles::NTPTile tile = ntp_tiles::NTPTile();
  tile.title = u"Title";
  tile.url = GURL("http://example.com");
  id mock_favicon_fetcher = OCMClassMock([FaviconAttributesProvider class]);
  SetupMockCallback(mock_favicon_fetcher, {tile.url}, {});

  NSURL* favicon_directory = TestFaviconDirectory();
  content_suggestions_tile_saver::SaveMostVisitedToDisk(
      {tile}, mock_favicon_fetcher, favicon_directory,
      account_manager_service_);

  NSDictionary<NSURL*, NTPTile*>* saved_tiles =
      content_suggestions_tile_saver::ReadSavedMostVisited(
          account_manager_service_);
  EXPECT_EQ(saved_tiles.count, 1U);
  NSURL* expected_url = net::NSURLWithGURL(tile.url);
  NTPTile* saved_tile = [saved_tiles objectForKey:expected_url];
  ASSERT_NE(saved_tile, nil);
  NSURL* expected_favicon_url = [favicon_directory
      URLByAppendingPathComponent:saved_tile.faviconFileName];
  NSFileManager* file_manager = NSFileManager.defaultManager;
  NSString* expected_favicon_path = expected_favicon_url.path;
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return [file_manager fileExistsAtPath:expected_favicon_path]; }));
  VerifyWithImage(saved_tile, @"Title", expected_url);
}

// Tests that non-NSData account entries in shared user defaults do not crash
// reading or cleanup, including the kNoAccount fallback, and that reading skips
// malformed entries to find a valid identity in the same profile.
TEST_F(ContentSuggestionsTileSaverControllerTest,
       MalformedAccountEntryFallsBackToValidIdentity) {
  FakeSystemIdentity* identity1 = [FakeSystemIdentity fakeIdentity1];
  NSString* identity1_gaia_id = identity1.gaiaId.ToNSString();
  NSUserDefaults* shared_defaults = app_group::GetGroupUserDefaults();

  // When all profile identities have malformed entries, ReadSavedMostVisited
  // falls back to kNoAccount and ignores a non-NSData entry there as well.
  [shared_defaults setObject:@{
    identity1_gaia_id : @"not_nsdata",
    app_group::kNoAccount : @[],
  }
                      forKey:app_group::kSuggestedItemsForMultiprofile];
  EXPECT_EQ(content_suggestions_tile_saver::ReadSavedMostVisited(
                account_manager_service_)
                .count,
            0U);

  FakeSystemIdentity* identity2 = [FakeSystemIdentity fakeIdentity2];
  FakeSystemIdentityManager* system_identity_manager =
      FakeSystemIdentityManager::FromSystemIdentityManager(
          GetApplicationContext()->GetSystemIdentityManager());
  system_identity_manager->AddIdentity(identity2);

  NSURL* tile_url = [NSURL URLWithString:@"http://example.com/"];
  NTPTile* tile = [[NTPTile alloc] initWithTitle:@"Example"
                                             URL:tile_url
                                        position:0];
  tile.faviconFileName = @"valid.png";
  NSData* valid_data = nil;
  ASSERT_NO_FATAL_FAILURE(ArchiveObject(@{tile_url : tile}, &valid_data));

  [shared_defaults setObject:@{
    identity1_gaia_id : @"not_nsdata",
    identity2.gaiaId.ToNSString() : valid_data,
    app_group::kDefault : @123,
    @"other_account" : @"not_nsdata",
  }
                      forKey:app_group::kSuggestedItemsForMultiprofile];

  // Reading with nullptr checks kDefault (malformed) and returns empty.
  EXPECT_EQ(content_suggestions_tile_saver::ReadSavedMostVisited(nullptr).count,
            0U);

  // Reading with account_manager_service_ skips identity1's malformed entry
  // and decodes identity2's valid entry.
  NSDictionary<NSURL*, NTPTile*>* saved_tiles =
      content_suggestions_tile_saver::ReadSavedMostVisited(
          account_manager_service_);
  EXPECT_EQ(saved_tiles.count, 1U);
  NTPTile* decoded_tile = [saved_tiles objectForKey:tile_url];
  ASSERT_NE(decoded_tile, nil);
  EXPECT_NSEQ(decoded_tile.title, @"Example");

  // SaveMostVisitedToDisk leaves @"other_account" untouched, so
  // ClearOutdatedIcons exercises the non-NSData entry during cleanup.
  ASSERT_NO_FATAL_FAILURE(SaveEmptyTilesAndWaitForOutdatedIconCleanup());
}

// Tests that corrupt archives, unexpected root/entry classes, and tiles with a
// nil faviconFileName do not crash decoding or icon cleanup.
TEST_F(ContentSuggestionsTileSaverControllerTest,
       MalformedArchivedDataIgnored) {
  NSURL* url = [NSURL URLWithString:@"http://example.com/"];
  NTPTile* tile_without_filename = [[NTPTile alloc] initWithTitle:@"NoIcon"
                                                              URL:url
                                                         position:0];

  NSData* corrupt_data =
      [@"not_an_archive" dataUsingEncoding:NSUTF8StringEncoding];
  NSData* non_dict_root = nil;
  NSData* url_root = nil;
  NSData* tile_root = nil;
  NSData* wrong_value_dict = nil;
  NSData* wrong_key_dict = nil;
  NSData* nil_filename_dict = nil;
  ASSERT_NO_FATAL_FAILURE(ArchiveObject(@"root_string", &non_dict_root));
  ASSERT_NO_FATAL_FAILURE(ArchiveObject(url, &url_root));
  ASSERT_NO_FATAL_FAILURE(ArchiveObject(tile_without_filename, &tile_root));
  ASSERT_NO_FATAL_FAILURE(ArchiveObject(@{url : url}, &wrong_value_dict));
  ASSERT_NO_FATAL_FAILURE(
      ArchiveObject(@{@"not_a_url" : tile_without_filename}, &wrong_key_dict));
  ASSERT_NO_FATAL_FAILURE(
      ArchiveObject(@{url : tile_without_filename}, &nil_filename_dict));

  NSUserDefaults* shared_defaults = app_group::GetGroupUserDefaults();

  NSDictionary<NSString*, NSData*>* rejected_archives = @{
    @"corrupt" : corrupt_data,
    @"non_dict_root" : non_dict_root,
    @"url_root" : url_root,
    @"tile_root" : tile_root,
    @"wrong_value_dict" : wrong_value_dict,
    @"wrong_key_dict" : wrong_key_dict,
  };

  // Each malformed archive returns empty from ReadSavedMostVisited.
  for (NSString* label in rejected_archives) {
    SCOPED_TRACE(base::SysNSStringToUTF8(label));
    [shared_defaults setObject:@{app_group::kDefault : rejected_archives[label]}
                        forKey:app_group::kSuggestedItemsForMultiprofile];
    EXPECT_EQ(
        content_suggestions_tile_saver::ReadSavedMostVisited(nullptr).count,
        0U);
  }

  // Place all malformed archives under distinct account keys so
  // WriteSavedMostVisited does not overwrite them before ClearOutdatedIcons
  // iterates over every account's data.
  NSMutableDictionary<NSString*, NSData*>* all_archives =
      [rejected_archives mutableCopy];
  all_archives[@"nil_filename_dict"] = nil_filename_dict;
  [shared_defaults setObject:all_archives
                      forKey:app_group::kSuggestedItemsForMultiprofile];

  ASSERT_NO_FATAL_FAILURE(SaveEmptyTilesAndWaitForOutdatedIconCleanup());
}

}  // anonymous namespace
