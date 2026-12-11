// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/dino/dino_bookmark_metrics_service.h"

#include <memory>

#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/time/time.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/dino/dino_bookmark_metrics_service_factory.h"
#include "chrome/browser/dino/dino_metrics.h"
#include "chrome/browser/dino/dino_prefs.h"
#include "chrome/test/base/testing_profile.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace dino {

namespace {

std::unique_ptr<TestingProfile> BuildProfileWithBookmarkMetrics(
    const base::FilePath& path = base::FilePath()) {
  TestingProfile::Builder builder;
  if (!path.empty()) {
    builder.SetPath(path);
  }
  builder.AddTestingFactory(BookmarkModelFactory::GetInstance(),
                            BookmarkModelFactory::GetDefaultFactory());
  builder.AddTestingFactory(
      DinoBookmarkMetricsServiceFactory::GetInstance(),
      DinoBookmarkMetricsServiceFactory::GetDefaultFactory());
  return builder.Build();
}

}  // namespace

class DinoBookmarkMetricsServiceTest : public testing::Test {
 protected:
  std::unique_ptr<TestingProfile> BuildProfileWithBookmarks(
      bool wait_for_load = true,
      bool with_dino_bookmark = false) {
    TestingProfile::Builder builder;
    builder.AddTestingFactory(BookmarkModelFactory::GetInstance(),
                              BookmarkModelFactory::GetDefaultFactory());
    std::unique_ptr<TestingProfile> profile = builder.Build();
    if (wait_for_load) {
      bookmarks::BookmarkModel* model =
          BookmarkModelFactory::GetForBrowserContext(profile.get());
      bookmarks::test::WaitForBookmarkModelToLoad(model);
      if (with_dino_bookmark) {
        model->AddURL(model->bookmark_bar_node(), 0, u"Dino",
                      GURL("chrome://dino"));
      }
    }
    return profile;
  }

  void SetIphSaver(TestingProfile* profile, base::TimeDelta time_since_save) {
    profile->GetPrefs()->SetBoolean(prefs::kDinoGameBookmarkedFromIph, true);
    profile->GetPrefs()->SetTime(prefs::kDinoGameBookmarkSaveTimestamp,
                                 base::Time::Now() - time_since_save);
  }

  void RunMetricsService(TestingProfile* profile) {
    DinoBookmarkMetricsService service(
        BookmarkModelFactory::GetForBrowserContext(profile),
        profile->GetPrefs());
    task_environment_.FastForwardBy(base::Milliseconds(1));
    service.Shutdown();
  }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
};

TEST_F(DinoBookmarkMetricsServiceTest,
       RecordsDinoHasBookmarkFalseWhenNotBookmarked) {
  base::HistogramTester histogram_tester;
  std::unique_ptr<TestingProfile> profile = BuildProfileWithBookmarkMetrics();
  bookmarks::test::WaitForBookmarkModelToLoad(
      BookmarkModelFactory::GetForBrowserContext(profile.get()));

  histogram_tester.ExpectUniqueSample(kDinoHasBookmarkHistogram, false, 1);
}

TEST_F(DinoBookmarkMetricsServiceTest,
       RecordsDinoHasBookmarkTrueWhenBookmarked) {
  base::ScopedTempDir profile_dir;
  ASSERT_TRUE(profile_dir.CreateUniqueTempDir());

  // Populate and persist a chrome://dino bookmark to the profile's storage.
  {
    std::unique_ptr<TestingProfile> initial_profile =
        BuildProfileWithBookmarkMetrics(profile_dir.GetPath());
    bookmarks::BookmarkModel* initial_model =
        BookmarkModelFactory::GetForBrowserContext(initial_profile.get());
    bookmarks::test::WaitForBookmarkModelToLoad(initial_model);
    initial_model->AddURL(initial_model->bookmark_bar_node(), 0, u"Dino",
                          GURL("chrome://dino"));
    initial_model->CommitPendingWriteForTest();
    task_environment_.FastForwardBy(base::Seconds(10));
  }

  // Reload the profile from disk and verify the baseline metric is true.
  base::HistogramTester histogram_tester;
  std::unique_ptr<TestingProfile> reloaded_profile =
      BuildProfileWithBookmarkMetrics(profile_dir.GetPath());
  bookmarks::test::WaitForBookmarkModelToLoad(
      BookmarkModelFactory::GetForBrowserContext(reloaded_profile.get()));

  histogram_tester.ExpectUniqueSample(kDinoHasBookmarkHistogram, true, 1);
}

TEST_F(DinoBookmarkMetricsServiceTest, DoesNotRecordForOffTheRecordProfile) {
  std::unique_ptr<TestingProfile> profile = BuildProfileWithBookmarkMetrics();
  bookmarks::test::WaitForBookmarkModelToLoad(
      BookmarkModelFactory::GetForBrowserContext(profile.get()));

  base::HistogramTester histogram_tester;
  Profile* otr_profile =
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_EQ(nullptr,
            DinoBookmarkMetricsServiceFactory::GetForProfile(otr_profile));
  histogram_tester.ExpectTotalCount(kDinoHasBookmarkHistogram, 0);
}

TEST_F(DinoBookmarkMetricsServiceTest, RecordsWhenModelAlreadyLoaded) {
  std::unique_ptr<TestingProfile> profile = BuildProfileWithBookmarks(
      /*wait_for_load=*/true, /*with_dino_bookmark=*/true);

  base::HistogramTester histogram_tester;
  RunMetricsService(profile.get());
  histogram_tester.ExpectUniqueSample(kDinoHasBookmarkHistogram, true, 1);
}

TEST_F(DinoBookmarkMetricsServiceTest,
       DoesNotRecordIfShutdownBeforeLoadCompletes) {
  std::unique_ptr<TestingProfile> profile =
      BuildProfileWithBookmarks(/*wait_for_load=*/false);
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(profile.get());
  ASSERT_FALSE(model->loaded());
  SetIphSaver(profile.get(), base::Days(30));

  base::HistogramTester histogram_tester;
  DinoBookmarkMetricsService service(model, profile->GetPrefs());
  service.Shutdown();
  bookmarks::test::WaitForBookmarkModelToLoad(model);

  histogram_tester.ExpectTotalCount(kDinoHasBookmarkHistogram, 0);
  histogram_tester.ExpectTotalCount(kDinoSaverBookmarkRetained28dHistogram, 0);
  EXPECT_FALSE(profile->GetPrefs()->GetBoolean(
      prefs::kDinoGameBookmarkRetained28dLogged));
}

TEST_F(DinoBookmarkMetricsServiceTest, DoesNotRecordRetentionForNonIphSaver) {
  std::unique_ptr<TestingProfile> profile = BuildProfileWithBookmarks(
      /*wait_for_load=*/true, /*with_dino_bookmark=*/true);
  profile->GetPrefs()->SetTime(prefs::kDinoGameBookmarkSaveTimestamp,
                               base::Time::Now() - base::Days(30));

  base::HistogramTester histogram_tester;
  RunMetricsService(profile.get());

  histogram_tester.ExpectTotalCount(kDinoSaverBookmarkRetained28dHistogram, 0);
  EXPECT_FALSE(profile->GetPrefs()->GetBoolean(
      prefs::kDinoGameBookmarkRetained28dLogged));
}

TEST_F(DinoBookmarkMetricsServiceTest, DoesNotRecordRetentionBefore28Days) {
  std::unique_ptr<TestingProfile> profile = BuildProfileWithBookmarks(
      /*wait_for_load=*/true, /*with_dino_bookmark=*/true);
  SetIphSaver(profile.get(), base::Days(28) - base::Seconds(1));

  base::HistogramTester histogram_tester;
  RunMetricsService(profile.get());

  histogram_tester.ExpectTotalCount(kDinoSaverBookmarkRetained28dHistogram, 0);
  EXPECT_FALSE(profile->GetPrefs()->GetBoolean(
      prefs::kDinoGameBookmarkRetained28dLogged));
}

TEST_F(DinoBookmarkMetricsServiceTest,
       DoesNotRecordRetentionWhenSaveTimestampInFuture) {
  std::unique_ptr<TestingProfile> profile = BuildProfileWithBookmarks(
      /*wait_for_load=*/true, /*with_dino_bookmark=*/true);
  SetIphSaver(profile.get(), -base::Days(1));

  base::HistogramTester histogram_tester;
  RunMetricsService(profile.get());

  histogram_tester.ExpectTotalCount(kDinoSaverBookmarkRetained28dHistogram, 0);
  EXPECT_FALSE(profile->GetPrefs()->GetBoolean(
      prefs::kDinoGameBookmarkRetained28dLogged));
}

TEST_F(DinoBookmarkMetricsServiceTest,
       DoesNotRecordRetentionWhenSaveTimestampNull) {
  std::unique_ptr<TestingProfile> profile = BuildProfileWithBookmarks();
  profile->GetPrefs()->SetBoolean(prefs::kDinoGameBookmarkedFromIph, true);

  base::HistogramTester histogram_tester;
  RunMetricsService(profile.get());

  histogram_tester.ExpectTotalCount(kDinoSaverBookmarkRetained28dHistogram, 0);
  EXPECT_FALSE(profile->GetPrefs()->GetBoolean(
      prefs::kDinoGameBookmarkRetained28dLogged));
}

TEST_F(DinoBookmarkMetricsServiceTest,
       DoesNotRecordRetentionWhenAlreadyLogged) {
  std::unique_ptr<TestingProfile> profile = BuildProfileWithBookmarks(
      /*wait_for_load=*/true, /*with_dino_bookmark=*/true);
  SetIphSaver(profile.get(), base::Days(30));
  profile->GetPrefs()->SetBoolean(prefs::kDinoGameBookmarkRetained28dLogged,
                                  true);

  base::HistogramTester histogram_tester;
  RunMetricsService(profile.get());

  histogram_tester.ExpectTotalCount(kDinoSaverBookmarkRetained28dHistogram, 0);
}

TEST_F(DinoBookmarkMetricsServiceTest,
       RecordsRetentionTrueAt28DaysWhenBookmarked) {
  std::unique_ptr<TestingProfile> profile = BuildProfileWithBookmarks(
      /*wait_for_load=*/true, /*with_dino_bookmark=*/true);
  SetIphSaver(profile.get(), base::Days(28));

  base::HistogramTester histogram_tester;
  RunMetricsService(profile.get());

  histogram_tester.ExpectUniqueSample(kDinoSaverBookmarkRetained28dHistogram,
                                      true, 1);
  EXPECT_TRUE(profile->GetPrefs()->GetBoolean(
      prefs::kDinoGameBookmarkRetained28dLogged));
}

TEST_F(DinoBookmarkMetricsServiceTest,
       RecordsRetentionFalseAt28DaysWhenNotBookmarked) {
  std::unique_ptr<TestingProfile> profile = BuildProfileWithBookmarks();
  SetIphSaver(profile.get(), base::Days(30));

  base::HistogramTester histogram_tester;
  RunMetricsService(profile.get());

  histogram_tester.ExpectUniqueSample(kDinoSaverBookmarkRetained28dHistogram,
                                      false, 1);
  EXPECT_TRUE(profile->GetPrefs()->GetBoolean(
      prefs::kDinoGameBookmarkRetained28dLogged));
}

TEST_F(DinoBookmarkMetricsServiceTest, RecordsRetentionAtMostOnce) {
  std::unique_ptr<TestingProfile> profile = BuildProfileWithBookmarks(
      /*wait_for_load=*/true, /*with_dino_bookmark=*/true);
  SetIphSaver(profile.get(), base::Days(28));

  base::HistogramTester histogram_tester;
  RunMetricsService(profile.get());
  RunMetricsService(profile.get());

  histogram_tester.ExpectUniqueSample(kDinoSaverBookmarkRetained28dHistogram,
                                      true, 1);
  EXPECT_TRUE(profile->GetPrefs()->GetBoolean(
      prefs::kDinoGameBookmarkRetained28dLogged));
}

}  // namespace dino
