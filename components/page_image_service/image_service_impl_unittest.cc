// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_image_service/image_service_impl.h"

#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>

#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "components/omnibox/browser/remote_suggestions_service.h"
#include "components/omnibox/browser/test_scheme_classifier.h"
#include "components/optimization_guide/core/hints/hints_fetcher.h"
#include "components/optimization_guide/core/hints/optimization_guide_decision.h"
#include "components/optimization_guide/core/hints/test_optimization_guide_decider.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/proto/common_types.pb.h"
#include "components/optimization_guide/proto/hints.pb.h"
#include "components/optimization_guide/proto/salient_image_metadata.pb.h"
#include "components/page_image_service/metrics_util.h"
#include "components/page_image_service/mojom/page_image_service.mojom.h"
#include "components/search_engines/search_engines_test_environment.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_starter_pack_data.h"
#include "components/sync/test/test_sync_service.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using testing::ElementsAre;

namespace optimization_guide {
namespace {

class ImageServiceTestOptGuide : public TestOptimizationGuideDecider {
 public:
  void CanApplyOptimizationOnDemand(
      const std::vector<GURL>& urls,
      OptimizationTypeSet optimization_types,
      proto::RequestContext request_context,
      OnDemandOptimizationGuideDecisionRepeatingCallback callback,
      std::optional<proto::RequestContextMetadata> request_context_metadata =
          std::nullopt) override {
    requests_received_++;

    // For this test, we just want to store the parameters which were used in
    // the call, and the test will manually send a response to `callback`.
    on_demand_call_urls_ = urls;
    on_demand_call_optimization_types_ = optimization_types;
    on_demand_call_request_context_ = request_context;
    on_demand_call_callback_ = std::move(callback);
  }

  size_t requests_received_ = 0;

  std::vector<GURL> on_demand_call_urls_;
  OptimizationTypeSet on_demand_call_optimization_types_;
  proto::RequestContext on_demand_call_request_context_;
  OnDemandOptimizationGuideDecisionRepeatingCallback on_demand_call_callback_;
};

}  // namespace
}  // namespace optimization_guide

namespace page_image_service {

class ImageServiceImplTest : public testing::Test {
 public:
  ImageServiceImplTest() = default;

  void SetUp() override {
    search_engines_test_environment_.template_url_service()->Load();
    remote_suggestions_service_ = std::make_unique<RemoteSuggestionsService>(
        /*document_suggestions_service=*/nullptr,
        /*enterprise_search_aggregator_suggestions_service=*/nullptr,
        test_url_loader_factory_.GetSafeWeakWrapper());
    test_opt_guide_ =
        std::make_unique<optimization_guide::ImageServiceTestOptGuide>();
    test_sync_service_ = std::make_unique<syncer::TestSyncService>();
    image_service_ = std::make_unique<ImageServiceImpl>(
        search_engines_test_environment_.template_url_service(),
        remote_suggestions_service_.get(), test_opt_guide_.get(),
        test_sync_service_.get(), std::make_unique<TestSchemeClassifier>());
  }

  TemplateURL* AddCustomEngine(
      std::string_view keyword,
      const std::string& search_url,
      const std::string& suggestions_url,
      TemplateURLData::ActiveStatus is_active,
      int prepopulate_id = 0,
      template_url_starter_pack_data::StarterPackId starter_pack_id =
          template_url_starter_pack_data::StarterPackId::kNone) {
    TemplateURLData data;
    data.SetShortName(u"Custom Google");
    data.SetKeyword(base::ASCIIToUTF16(keyword));
    data.SetURL(search_url);
    data.suggestions_url = suggestions_url;
    data.is_active = is_active;
    data.prepopulate_id = prepopulate_id;
    data.starter_pack_id = static_cast<int>(starter_pack_id);
    return search_engines_test_environment_.template_url_service()->Add(
        std::make_unique<TemplateURL>(data));
  }

  void ExpectSuggestSkippedWithOptimizationGuideFallback(const GURL& page_url) {
    mojom::Options options;
    options.suggest_images = true;
    options.optimization_guide_images = true;

    image_service_->FetchImageFor(mojom::ClientId::Journeys, page_url, options,
                                  base::DoNothing());

    EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);
    EXPECT_EQ(
        histogram_tester_.GetBucketCount("PageImageService.Backend",
                                         PageImageServiceBackend::kSuggest),
        0);
    EXPECT_EQ(histogram_tester_.GetBucketCount(
                  "PageImageService.Backend",
                  PageImageServiceBackend::kOptimizationGuide),
              1);
  }

  PageImageServiceConsentStatus GetConsentStatusToFetchImageAwaitResult(
      mojom::ClientId client_id) {
    PageImageServiceConsentStatus out_status;
    base::RunLoop loop;
    image_service_->GetConsentToFetchImage(
        client_id,
        base::BindLambdaForTesting([&](PageImageServiceConsentStatus status) {
          out_status = status;
          loop.Quit();
        }));
    loop.Run();
    return out_status;
  }

  ImageServiceImplTest(const ImageServiceImplTest&) = delete;
  ImageServiceImplTest& operator=(const ImageServiceImplTest&) = delete;

 protected:
  base::test::SingleThreadTaskEnvironment task_environment{
      base::test::SingleThreadTaskEnvironment::TimeSource::MOCK_TIME};
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};

  network::TestURLLoaderFactory test_url_loader_factory_;

  search_engines::SearchEnginesTestEnvironment search_engines_test_environment_;
  std::unique_ptr<RemoteSuggestionsService> remote_suggestions_service_;
  std::unique_ptr<optimization_guide::ImageServiceTestOptGuide> test_opt_guide_;
  std::unique_ptr<syncer::TestSyncService> test_sync_service_;
  std::unique_ptr<ImageServiceImpl> image_service_;

  base::HistogramTester histogram_tester_;
};

// Helper method that stores `image_url` into `out_image_url`.
void StoreImageUrlResponse(GURL* out_image_url, const GURL& image_url) {
  DCHECK(out_image_url);
  *out_image_url = image_url;
}

// Stores an image response and exits out of `loop` if it is defined.
void QuitLoopAndStoreImageUrlResponse(base::RunLoop* loop,
                                      GURL* out_image_url,
                                      const GURL& image_url) {
  DCHECK(out_image_url);
  *out_image_url = image_url;
  loop->Quit();
}

void AppendResponse(std::vector<GURL>* responses, const GURL& image_url) {
  DCHECK(responses);
  responses->push_back(image_url);
}

TEST_F(ImageServiceImplTest, DoesNotRegisterForNavigationRelatedMetadata) {
  ASSERT_EQ(test_opt_guide_->registered_optimization_types().size(), 0U);
}

TEST_F(ImageServiceImplTest, GetConsentToFetchImage) {
  test_sync_service_->SetDownloadStatusFor(
      {syncer::DataType::BOOKMARKS,
       syncer::DataType::HISTORY_DELETE_DIRECTIVES},
      syncer::SyncService::DataTypeDownloadStatus::kWaitingForUpdates);
  test_sync_service_->FireStateChanged();

  EXPECT_EQ(GetConsentStatusToFetchImageAwaitResult(mojom::ClientId::Journeys),
            PageImageServiceConsentStatus::kTimedOut);
  EXPECT_EQ(GetConsentStatusToFetchImageAwaitResult(
                mojom::ClientId::JourneysSidePanel),
            PageImageServiceConsentStatus::kTimedOut);
  EXPECT_EQ(
      GetConsentStatusToFetchImageAwaitResult(mojom::ClientId::NtpRealbox),
      PageImageServiceConsentStatus::kFailure);
  EXPECT_EQ(GetConsentStatusToFetchImageAwaitResult(mojom::ClientId::NtpQuests),
            PageImageServiceConsentStatus::kTimedOut);
  EXPECT_EQ(GetConsentStatusToFetchImageAwaitResult(mojom::ClientId::Bookmarks),
            PageImageServiceConsentStatus::kTimedOut);
  EXPECT_EQ(GetConsentStatusToFetchImageAwaitResult(
                mojom::ClientId::NtpTabResumption),
            PageImageServiceConsentStatus::kTimedOut);

  test_sync_service_->SetDownloadStatusFor(
      {syncer::DataType::HISTORY_DELETE_DIRECTIVES},
      syncer::SyncService::DataTypeDownloadStatus::kUpToDate);
  test_sync_service_->FireStateChanged();

  EXPECT_EQ(GetConsentStatusToFetchImageAwaitResult(mojom::ClientId::Journeys),
            PageImageServiceConsentStatus::kSuccess);
  EXPECT_EQ(GetConsentStatusToFetchImageAwaitResult(
                mojom::ClientId::JourneysSidePanel),
            PageImageServiceConsentStatus::kSuccess);
  // NTP Realbox still false as it does not have an approved privacy model yet.
  EXPECT_EQ(
      GetConsentStatusToFetchImageAwaitResult(mojom::ClientId::NtpRealbox),
      PageImageServiceConsentStatus::kFailure);
  EXPECT_EQ(GetConsentStatusToFetchImageAwaitResult(mojom::ClientId::NtpQuests),
            PageImageServiceConsentStatus::kSuccess);
  EXPECT_EQ(GetConsentStatusToFetchImageAwaitResult(mojom::ClientId::Bookmarks),
            PageImageServiceConsentStatus::kTimedOut);
  EXPECT_EQ(GetConsentStatusToFetchImageAwaitResult(
                mojom::ClientId::NtpTabResumption),
            PageImageServiceConsentStatus::kSuccess);
}

TEST_F(ImageServiceImplTest, SyncInitialization) {
  // Put Sync into the initializing state.
  test_sync_service_->SetDownloadStatusFor(
      {syncer::DataType::BOOKMARKS,
       syncer::DataType::HISTORY_DELETE_DIRECTIVES},
      syncer::SyncService::DataTypeDownloadStatus::kWaitingForUpdates);
  test_sync_service_->FireStateChanged();

  mojom::Options options;
  options.suggest_images = false;
  options.optimization_guide_images = true;

  std::vector<GURL> responses;
  image_service_->FetchImageFor(mojom::ClientId::Journeys,
                                GURL("https://page-url.com"), options,
                                base::BindOnce(&AppendResponse, &responses));
  EXPECT_EQ(test_opt_guide_->requests_received_, 0U)
      << "Expect no immediate requests, because the consent should be "
         "throttling it.";
  EXPECT_TRUE(responses.empty());

  task_environment.FastForwardBy(base::Seconds(10));
  EXPECT_EQ(test_opt_guide_->requests_received_, 0U)
      << "After 10 seconds, the throttle should have killed the request, never "
         "passing it to the backend.";
  ASSERT_EQ(responses.size(), 1U);
  EXPECT_EQ(responses[0], GURL());

  // Now send another request.
  image_service_->FetchImageFor(mojom::ClientId::Journeys,
                                GURL("https://page-url.com"), options,
                                base::BindOnce(&AppendResponse, &responses));
  task_environment.FastForwardBy(base::Seconds(3));
  EXPECT_EQ(test_opt_guide_->requests_received_, 0U) << "Still throttled.";

  // Now set the test sync service to active.
  test_sync_service_->SetDownloadStatusFor(
      {syncer::DataType::BOOKMARKS,
       syncer::DataType::HISTORY_DELETE_DIRECTIVES},
      syncer::SyncService::DataTypeDownloadStatus::kUpToDate);
  test_sync_service_->FireStateChanged();
  task_environment.FastForwardBy(kOptimizationGuideBatchingTimeout);
  EXPECT_EQ(test_opt_guide_->requests_received_, 1U)
      << "The test backend should immediately get the request after Sync "
         "activates, and the consent throttle unthrottles, and after the "
         "short aggregation timeout expires.";

  // This test only covers sync unthrottling, so we don't care about fulfilling
  // the actual request. That's covered by
  // OptimizationGuideSalientImagesEndToEnd.
}

TEST_F(ImageServiceImplTest, SuggestBackendEndToEnd) {
  mojom::Options options;
  options.suggest_images = true;
  options.optimization_guide_images = true;

  base::RunLoop loop;

  GURL response;
  image_service_->FetchImageFor(
      mojom::ClientId::Journeys,
      GURL("https://www.google.com/search?q=santa+monica"), options,
      base::BindOnce(&QuitLoopAndStoreImageUrlResponse, &loop, &response));

  // Test histograms with literal names to validate client-sliced names.
  // This also validates that the correct backend was selected.
  EXPECT_EQ(histogram_tester_.GetBucketCount("PageImageService.Backend",
                                             PageImageServiceBackend::kSuggest),
            1);
  EXPECT_EQ(
      histogram_tester_.GetBucketCount("PageImageService.Backend.Journeys",
                                       PageImageServiceBackend::kSuggest),
      1);

  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  GURL request_url = test_url_loader_factory_.GetPendingRequest(0)->request.url;
  EXPECT_EQ(request_url.GetHost(), "www.google.com");

  test_url_loader_factory_.AddResponse(request_url.spec(), R"([
  "santa monica",
  [
    "santa monica"
  ],
  [
    ""
  ],
  [],
  {
    "google:clientdata": {
      "bpc": false,
      "tlw": false
    },
    "google:suggestdetail": [
      {
        "google:entityinfo": "CggvbS8wNl9raBISQ2l0eSBpbiBDYWxpZm9ybmlhMnRodHRwczovL2VuY3J5cHRlZC10Ym4wLmdzdGF0aWMuY29tL2ltYWdlcz9xPXRibjpBTmQ5R2NTd3ZOaHc3cktRV2dqRG9vUC1zY1ptRHlTSlNJWWpCT1gwVkVDRDU1czM4dHA0eEZORWcwTTdQdUEmcz0xMDoMU2FudGEgTW9uaWNhSgcjNDI0MjQyUjVnc19zc3A9ZUp6ajR0RFAxVGN3aThfT01HRDA0aWxPekN0SlZNak56OHRNVGdRQVdDY0hxd3AMcBo="
      }
    ],
    "google:suggestrelevance": [
      1300
    ],
    "google:suggestsubtypes": [
      [
        131,
        433,
        512
      ]
    ],
    "google:suggesttype": [
      "ENTITY"
    ],
    "google:verbatimrelevance": 1300
  }
])");

  // Successfully fetching the image quits this loop.
  loop.Run();
  // This expected value matches the hardcoded proto above.
  EXPECT_EQ(response, GURL("https://encrypted-tbn0.gstatic.com/"
                           "images?q=tbn:ANd9GcSwvNhw7rKQWgjDooP-"
                           "scZmDySJSIYjBOX0VECD55s38tp4xFNEg0M7PuA&s=10"));

  // Test histograms with literal names to validate client-sliced names.
  EXPECT_EQ(histogram_tester_.GetBucketCount(
                "PageImageService.Backend.Suggest.Result",
                PageImageServiceResult::kSuccess),
            1);
  EXPECT_EQ(histogram_tester_.GetBucketCount(
                "PageImageService.Backend.Suggest.Result.Journeys",
                PageImageServiceResult::kSuccess),
            1);
}

TEST_F(ImageServiceImplTest, DestructionCancelsPendingSuggestRequests) {
  mojom::Options options;
  options.suggest_images = true;
  int callback_count = 0;
  for (const char* query : {"santa+monica", "los+angeles"}) {
    image_service_->FetchImageFor(
        mojom::ClientId::Journeys,
        GURL(std::string("https://www.google.com/search?q=") + query), options,
        base::BindLambdaForTesting([&](const GURL&) { ++callback_count; }));
  }
  ASSERT_EQ(test_url_loader_factory_.NumPending(), 2);
  base::test::TestFuture<void> first_disconnected;
  base::test::TestFuture<void> second_disconnected;
  test_url_loader_factory_.GetPendingRequest(0)->client.set_disconnect_handler(
      first_disconnected.GetCallback());
  test_url_loader_factory_.GetPendingRequest(1)->client.set_disconnect_handler(
      second_disconnected.GetCallback());

  image_service_.reset();

  ASSERT_TRUE(first_disconnected.Wait());
  ASSERT_TRUE(second_disconnected.Wait());
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);
  EXPECT_EQ(callback_count, 0);
  histogram_tester_.ExpectTotalCount("PageImageService.Backend.Suggest.Result",
                                     0);
}

TEST_F(ImageServiceImplTest, SuggestCallbackCanDestroyService) {
  mojom::Options options;
  options.suggest_images = true;
  base::test::TestFuture<void> completed;
  image_service_->FetchImageFor(
      mojom::ClientId::Journeys,
      GURL("https://www.google.com/search?q=santa+monica"), options,
      base::BindLambdaForTesting([&](const GURL& url) {
        EXPECT_TRUE(url.is_empty());
        image_service_.reset();
        completed.SetValue();
      }));
  int pending_callback_count = 0;
  image_service_->FetchImageFor(
      mojom::ClientId::Journeys,
      GURL("https://www.google.com/search?q=los+angeles"), options,
      base::BindLambdaForTesting(
          [&](const GURL&) { ++pending_callback_count; }));
  ASSERT_EQ(test_url_loader_factory_.NumPending(), 2);
  const GURL request_url =
      test_url_loader_factory_.GetPendingRequest(0)->request.url;
  base::test::TestFuture<void> disconnected;
  test_url_loader_factory_.GetPendingRequest(1)->client.set_disconnect_handler(
      disconnected.GetCallback());

  test_url_loader_factory_.AddResponse(request_url.spec(),
                                       R"(["santa monica", ["santa monica"]])");

  ASSERT_TRUE(completed.Wait());
  ASSERT_TRUE(disconnected.Wait());
  EXPECT_FALSE(image_service_);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);
  EXPECT_EQ(pending_callback_count, 0);
  histogram_tester_.ExpectUniqueSample(
      "PageImageService.Backend.Suggest.Result",
      PageImageServiceResult::kNoImage, 1);
}

// `IsGoogleSuggestEndpoint` rejects engines with an empty `suggestions_url`
// before selecting Suggest, so requests either complete synchronously with
// `kNoValidBackend` (when Optimization Guide is disabled) or fall back to
// Optimization Guide (when enabled). The crbug.com/577867847 async `!loader_`
// path is covered by
// `SuggestEntityImageURLFetcherTest.NoSuggestionsUrlCompletesAsynchronously`.
TEST_F(ImageServiceImplTest, SuggestBackendWithoutSuggestionsUrl) {
  ASSERT_TRUE(AddCustomEngine(
      "nosuggest", "https://www.google.co.uk/search?q={searchTerms}",
      /*suggestions_url=*/"", TemplateURLData::ActiveStatus::kTrue));

  const GURL page_url("https://www.google.co.uk/search?q=santa+monica");

  mojom::Options options;
  options.suggest_images = true;
  options.optimization_guide_images = false;

  GURL response("https://not-yet-responded.com");
  image_service_->FetchImageFor(
      mojom::ClientId::Journeys, page_url, options,
      base::BindOnce(&StoreImageUrlResponse, &response));

  EXPECT_EQ(response, GURL());
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);
  EXPECT_EQ(histogram_tester_.GetBucketCount("PageImageService.Backend",
                                             PageImageServiceBackend::kSuggest),
            0);
  EXPECT_EQ(histogram_tester_.GetBucketCount(
                "PageImageService.Backend.Journeys",
                PageImageServiceBackend::kNoValidBackend),
            1);

  ExpectSuggestSkippedWithOptimizationGuideFallback(page_url);
}

TEST_F(ImageServiceImplTest, SuggestBackendRejectsInactiveOsddEngine) {
  ASSERT_TRUE(AddCustomEngine(
      "google-de", "https://www.google.de/search?q={searchTerms}",
      "https://www.google.com/complete/search?q={searchTerms}",
      TemplateURLData::ActiveStatus::kUnspecified, /*prepopulate_id=*/0));
  ExpectSuggestSkippedWithOptimizationGuideFallback(
      GURL("https://www.google.de/search?q=santa+monica"));
}

TEST_F(ImageServiceImplTest, SuggestBackendRejectsDeactivatedEngine) {
  ASSERT_TRUE(AddCustomEngine(
      "google-de", "https://www.google.de/search?q={searchTerms}",
      "https://www.google.com/complete/search?q={searchTerms}",
      TemplateURLData::ActiveStatus::kFalse, /*prepopulate_id=*/1));
  ExpectSuggestSkippedWithOptimizationGuideFallback(
      GURL("https://www.google.de/search?q=santa+monica"));
}

TEST_F(ImageServiceImplTest, SuggestBackendRejectsStarterPackEngine) {
  ASSERT_TRUE(AddCustomEngine(
      "@aimode", "https://www.google.de/search?q={searchTerms}",
      "https://www.google.com/complete/search?q={searchTerms}",
      TemplateURLData::ActiveStatus::kTrue, /*prepopulate_id=*/0,
      template_url_starter_pack_data::StarterPackId::kAiMode));
  ExpectSuggestSkippedWithOptimizationGuideFallback(
      GURL("https://www.google.de/search?q=santa+monica"));
}

TEST_F(ImageServiceImplTest, SuggestBackendAllowsActiveCustomGoogleEngine) {
  ASSERT_TRUE(AddCustomEngine(
      "google-de", "https://www.google.de/search?q={searchTerms}",
      "https://www.google.com/complete/search?q={searchTerms}",
      TemplateURLData::ActiveStatus::kTrue, /*prepopulate_id=*/0));

  mojom::Options options;
  options.suggest_images = true;
  options.optimization_guide_images = true;

  image_service_->FetchImageFor(
      mojom::ClientId::Journeys,
      GURL("https://www.google.de/search?q=santa+monica"), options,
      base::DoNothing());

  EXPECT_EQ(histogram_tester_.GetBucketCount("PageImageService.Backend",
                                             PageImageServiceBackend::kSuggest),
            1);
  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  EXPECT_EQ(
      test_url_loader_factory_.GetPendingRequest(0)->request.url.GetHost(),
      "www.google.com");
}

TEST_F(ImageServiceImplTest,
       SuggestBackendAllowsDefaultSearchProviderWithUnspecifiedStatus) {
  TemplateURL* engine = AddCustomEngine(
      "google-de", "https://www.google.de/search?q={searchTerms}",
      "https://www.google.com/complete/search?q={searchTerms}",
      TemplateURLData::ActiveStatus::kUnspecified, /*prepopulate_id=*/0);
  ASSERT_TRUE(engine);
  TemplateURLService* template_url_service =
      search_engines_test_environment_.template_url_service();
  template_url_service->SetUserSelectedDefaultSearchProvider(engine);
  // SetUserSelectedDefaultSearchProvider() marks the engine active; reset it to
  // kUnspecified so this test specifically covers the DSE branch.
  engine->set_is_active(TemplateURLData::ActiveStatus::kUnspecified);
  ASSERT_EQ(template_url_service->GetDefaultSearchProvider(), engine);
  ASSERT_FALSE(
      engine->CanBeUsedForKeywordMatching(/*is_off_the_record=*/false));

  mojom::Options options;
  options.suggest_images = true;
  options.optimization_guide_images = true;

  image_service_->FetchImageFor(
      mojom::ClientId::Journeys,
      GURL("https://www.google.de/search?q=santa+monica"), options,
      base::DoNothing());

  EXPECT_EQ(histogram_tester_.GetBucketCount("PageImageService.Backend",
                                             PageImageServiceBackend::kSuggest),
            1);
  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  EXPECT_EQ(
      test_url_loader_factory_.GetPendingRequest(0)->request.url.GetHost(),
      "www.google.com");
}

TEST_F(ImageServiceImplTest, SuggestBackendRejectsNonGoogleSuggestUrl) {
  ASSERT_TRUE(AddCustomEngine("google-de",
                              "https://www.google.de/search?q={searchTerms}",
                              "https://evil.example/suggest?q={searchTerms}",
                              TemplateURLData::ActiveStatus::kTrue));
  ExpectSuggestSkippedWithOptimizationGuideFallback(
      GURL("https://www.google.de/search?q=santa+monica"));
}

TEST_F(ImageServiceImplTest, SuggestBackendRejectsHttpSuggestUrl) {
  ASSERT_TRUE(AddCustomEngine(
      "google-de", "https://www.google.de/search?q={searchTerms}",
      "http://www.google.com/complete/search?q={searchTerms}",
      TemplateURLData::ActiveStatus::kTrue));
  ExpectSuggestSkippedWithOptimizationGuideFallback(
      GURL("https://www.google.de/search?q=santa+monica"));
}

TEST_F(ImageServiceImplTest, SuggestBackendRejectsNonStandardPortSuggestUrl) {
  ASSERT_TRUE(AddCustomEngine(
      "google-de", "https://www.google.de/search?q={searchTerms}",
      "https://www.google.com:8443/complete/search?q={searchTerms}",
      TemplateURLData::ActiveStatus::kTrue));
  ExpectSuggestSkippedWithOptimizationGuideFallback(
      GURL("https://www.google.de/search?q=santa+monica"));
}

TEST_F(ImageServiceImplTest, SuggestBackendRejectsSubdomainSuggestUrl) {
  ASSERT_TRUE(AddCustomEngine(
      "google-de", "https://www.google.de/search?q={searchTerms}",
      "https://evil.google.com/complete/search?q={searchTerms}",
      TemplateURLData::ActiveStatus::kTrue));
  ExpectSuggestSkippedWithOptimizationGuideFallback(
      GURL("https://www.google.de/search?q=santa+monica"));
}

TEST_F(ImageServiceImplTest, SuggestBackendRejectsHostInjectionSuggestUrl) {
  ASSERT_TRUE(AddCustomEngine("google-de",
                              "https://www.google.de/search?q={searchTerms}",
                              "https://www.google.com{searchTerms}",
                              TemplateURLData::ActiveStatus::kTrue));
  ExpectSuggestSkippedWithOptimizationGuideFallback(
      GURL("https://www.google.de/search?q=.evil.example"));
}

// This also tests batching, because it's an integral part of how Optimization
// Guide backend works.
TEST_F(ImageServiceImplTest, OptimizationGuideSalientImagesEndToEnd) {
  mojom::Options options;
  options.suggest_images = false;
  options.optimization_guide_images = true;

  GURL response_1;
  GURL response_2;
  GURL response_3;
  image_service_->FetchImageFor(
      mojom::ClientId::Journeys, GURL("https://1.com"), options,
      base::BindOnce(&StoreImageUrlResponse, &response_1));
  image_service_->FetchImageFor(
      mojom::ClientId::Journeys, GURL("https://2.com"), options,
      base::BindOnce(&StoreImageUrlResponse, &response_2));
  image_service_->FetchImageFor(
      mojom::ClientId::Journeys, GURL("https://1.com"), options,
      base::BindOnce(&StoreImageUrlResponse, &response_3));
  image_service_->FetchImageFor(
      mojom::ClientId::Journeys, GURL("https://httpimage.com"), options,
      base::BindOnce(&StoreImageUrlResponse, &response_3));
  task_environment.FastForwardBy(kOptimizationGuideBatchingTimeout);

  // Verify that the OptimizationGuide backend got one appropriate call.
  ASSERT_EQ(test_opt_guide_->requests_received_, 1U);
  EXPECT_THAT(
      test_opt_guide_->on_demand_call_urls_,
      ElementsAre(GURL("https://1.com"), GURL("https://2.com"),
                  GURL("https://1.com"), GURL("https://httpimage.com")));
  EXPECT_THAT(test_opt_guide_->on_demand_call_optimization_types_,
              ElementsAre(optimization_guide::proto::SALIENT_IMAGE));
  EXPECT_EQ(test_opt_guide_->on_demand_call_request_context_,
            optimization_guide::proto::CONTEXT_JOURNEYS);

  // Test histograms with literal names to validate client-sliced names.
  EXPECT_EQ(histogram_tester_.GetBucketCount(
                "PageImageService.Backend",
                PageImageServiceBackend::kOptimizationGuide),
            4);
  EXPECT_EQ(histogram_tester_.GetBucketCount(
                "PageImageService.Backend.Journeys",
                PageImageServiceBackend::kOptimizationGuide),
            4);

  // Verify the decision can be parsed and sent back to the original caller.
  optimization_guide::OptimizationGuideDecisionWithMetadata decision;
  {
    decision.decision = optimization_guide::OptimizationGuideDecision::kTrue;

    optimization_guide::proto::SalientImageMetadata salient_image_metadata;
    auto* thumbnail = salient_image_metadata.add_thumbnails();
    thumbnail->set_image_url("https://image-url.com/foo.png");

    decision.metadata.set_any_metadata(
        optimization_guide::AnyWrapProto(salient_image_metadata));
  }

  // Verify the decision can be parsed and sent back to the original caller.
  optimization_guide::OptimizationGuideDecisionWithMetadata http_decision;
  {
    http_decision.decision =
        optimization_guide::OptimizationGuideDecision::kTrue;

    optimization_guide::proto::SalientImageMetadata salient_image_metadata;
    auto* thumbnail = salient_image_metadata.add_thumbnails();
    thumbnail->set_image_url("http://image-url.com/foo.png");

    http_decision.metadata.set_any_metadata(
        optimization_guide::AnyWrapProto(salient_image_metadata));
  }

  // Verify that the repeating callback can be called twice with the two
  // different URLs, the "https://1.com" one being deduplicated.
  test_opt_guide_->on_demand_call_callback_.Run(
      GURL("https://2.com"),
      {{optimization_guide::proto::SALIENT_IMAGE, decision}});
  EXPECT_EQ(response_1, GURL());
  EXPECT_EQ(response_2, GURL("https://image-url.com/foo.png"));
  EXPECT_EQ(response_3, GURL());
  test_opt_guide_->on_demand_call_callback_.Run(
      GURL("https://1.com"),
      {{optimization_guide::proto::SALIENT_IMAGE, decision}});
  EXPECT_EQ(response_1, GURL("https://image-url.com/foo.png"));
  EXPECT_EQ(response_2, GURL("https://image-url.com/foo.png"));
  EXPECT_EQ(response_3, GURL("https://image-url.com/foo.png"));
  test_opt_guide_->on_demand_call_callback_.Run(
      GURL("https://httpimage.com"),
      {{optimization_guide::proto::SALIENT_IMAGE, http_decision}});

  // Test histograms with literal names to validate client-sliced names.
  histogram_tester_.ExpectBucketCount(
      "PageImageService.Backend.OptimizationGuide.Result",
      PageImageServiceResult::kSuccess, 2);
  histogram_tester_.ExpectBucketCount(
      "PageImageService.Backend.OptimizationGuide.Result.Journeys",
      PageImageServiceResult::kSuccess, 2);
  histogram_tester_.ExpectBucketCount(
      "PageImageService.Backend.OptimizationGuide.Result",
      PageImageServiceResult::kResponseMalformed, 1);
  histogram_tester_.ExpectBucketCount(
      "PageImageService.Backend.OptimizationGuide.Result.Journeys",
      PageImageServiceResult::kResponseMalformed, 1);
}

TEST_F(ImageServiceImplTest, OptimizationGuideBatchingRespectsMaxUrls) {
  mojom::Options options;
  options.suggest_images = false;
  options.optimization_guide_images = true;

  std::vector<GURL> responses;

  size_t max_batch = optimization_guide::HintsFetcher::kMaxUrls;
  // Fetch one LESS than the max batch size, to verify no requests are sent.
  for (size_t i = 0; i < max_batch - 1; ++i) {
    image_service_->FetchImageFor(
        mojom::ClientId::Journeys,
        GURL("https://" + base::NumberToString(i) + ".com"), options,
        base::BindOnce(&AppendResponse, &responses));
    EXPECT_EQ(test_opt_guide_->requests_received_, 0U) << "i = " << i;
  }

  image_service_->FetchImageFor(mojom::ClientId::Journeys,
                                GURL("https://last.com"), options,
                                base::BindOnce(&AppendResponse, &responses));
  EXPECT_EQ(test_opt_guide_->requests_received_, 1U);
  ASSERT_EQ(test_opt_guide_->on_demand_call_urls_.size(), max_batch);
  EXPECT_EQ(test_opt_guide_->on_demand_call_urls_[0], GURL("https://0.com/"));
  EXPECT_EQ(test_opt_guide_->on_demand_call_urls_[max_batch - 1],
            GURL("https://last.com"));

  image_service_->FetchImageFor(mojom::ClientId::Journeys,
                                GURL("https://one_more.com"), options,
                                base::BindOnce(&AppendResponse, &responses));
  EXPECT_EQ(test_opt_guide_->requests_received_, 1U)
      << "Expect that making more request restarts the queue.";
}

}  // namespace page_image_service
