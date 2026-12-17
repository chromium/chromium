// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/file_suggestion/drive_service.h"

#include <optional>
#include <string_view>

#include "base/barrier_closure.h"
#include "base/hash/hash.h"
#include "base/i18n/icubridge/date_time_formatter.h"
#include "base/i18n/icubridge/icu_bridge.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/time_formatting.h"
#include "base/json/json_reader.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/new_tab_page/modules/modules_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/search/ntp_features.h"
#include "components/segmentation_platform/public/result.h"
#include "components/segmentation_platform/public/testing/mock_segmentation_platform_service.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "content/public/test/browser_task_environment.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "ui/base/l10n/l10n_util.h"

namespace {

constexpr char kConsumerDriveFilesEndpointPrefix[] =
    "https://www.googleapis.com/drive/v3/files";

const char kSpreadsheetFileIconUrl[] =
    "https://drive-thirdparty.googleusercontent.com/32/type/application/"
    "vnd.google-apps.spreadsheet";

const char kDocFileIconUrl[] =
    "https://drive-thirdparty.googleusercontent.com/32/type/application/"
    "vnd.google-apps.document";

}  // namespace

class DriveServiceTest : public testing::Test {
 public:
  DriveServiceTest()
      : task_environment_(content::BrowserTaskEnvironment::IO_MAINLOOP,
                          base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    testing::Test::SetUp();
    service_ = std::make_unique<DriveService>(
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_),
        identity_test_env.identity_manager(),
        &mock_segmentation_platform_service_,
        base::i18n::GetKnownLanguageTag("en-US"));
    identity_test_env.MakePrimaryAccountAvailable(
        "example@google.com", signin::ConsentLevel::kSignin);
  }

  void TearDown() override {
    service_.reset();
    test_url_loader_factory_.ClearResponses();
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<DriveService> service_;
  signin::IdentityTestEnvironment identity_test_env;
  segmentation_platform::MockSegmentationPlatformService
      mock_segmentation_platform_service_;
  base::HistogramTester histogram_tester_;
};

TEST_F(DriveServiceTest, PassesDataOnSuccess) {
  std::vector<file_suggestion::mojom::FilePtr> actual_documents;
  auto quit_closure = task_environment_.QuitClosure();
  base::MockCallback<DriveService::GetFilesCallback> callback;

  EXPECT_CALL(callback, Run(testing::_))
      .Times(1)
      .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> documents) {
        actual_documents = std::move(documents);
        quit_closure.Run();
      });

  service_->GetDriveFiles(callback.Get());

  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "foo", base::Time());
  EXPECT_EQ(1, test_url_loader_factory_.NumPending());
  std::string request_body(test_url_loader_factory_.pending_requests()
                               ->at(0)
                               .request.request_body->elements()
                               ->at(0)
                               .As<network::DataElementBytes>()
                               .AsStringPiece());
  auto body_value = base::JSONReader::Read(
      request_body, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  EXPECT_EQ("en-US", *body_value->GetDict().FindStringByDottedPath(
                         "client_info.language_code"));
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://appsitemsuggest-pa.googleapis.com/v1/items",
      R"(
        {
          "item": [
            {
              "itemId":"234",
              "url":"https://google.com/foo",
              "driveItem": {
                "title": "Foo foo",
                "mimeType": "application/vnd.google-apps.spreadsheet"
              },
              "justification": {
                "unstructuredJustificationDescription": {
                  "textSegment": [
                    {
                      "text": "Foo foo"
                    }
                  ]
                }
              }
            },
            {
              "itemId":"123",
              "url":"https://google.com/bar",
              "driveItem": {
                "title": "Bar",
                "mimeType": "application/vnd.google-apps.document"
              },
              "justification": {
                "unstructuredJustificationDescription": {
                  "textSegment": [
                    {
                      "text": "Foo "
                    },
                    {
                      "text": "bar foo bar"
                    }
                  ]
                }
              }
            },
            {
              "driveItem": {
              }
            }
          ]
        }
      )",
      net::HTTP_OK,
      network::TestURLLoaderFactory::ResponseMatchFlags::kUrlMatchPrefix);
  task_environment_.RunUntilQuit();

  EXPECT_EQ(2u, actual_documents.size());
  EXPECT_EQ("Foo foo", actual_documents.at(0)->title);
  EXPECT_EQ(kSpreadsheetFileIconUrl, actual_documents.at(0)->icon_url.spec());
  EXPECT_EQ("Foo foo", actual_documents.at(0)->justification_text);
  EXPECT_EQ("https://google.com/foo", actual_documents.at(0)->item_url.spec());
  EXPECT_EQ("Bar", actual_documents.at(1)->title);
  EXPECT_EQ("123", actual_documents.at(1)->id);
  EXPECT_EQ(kDocFileIconUrl, actual_documents.at(1)->icon_url.spec());
  EXPECT_EQ("Foo bar foo bar", actual_documents.at(1)->justification_text);
  EXPECT_EQ("https://google.com/bar", actual_documents.at(1)->item_url.spec());
  ASSERT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.Modules.DataRequest",
                   base::PersistentHash(ntp_modules::kDriveModuleId)));
  // The third item is malformed. So, even though we can display the first two
  // items, we report a content error.
  ASSERT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.Drive.ItemSuggestRequestResult",
                   ItemSuggestRequestResult::kContentError));
  ASSERT_EQ(1,
            histogram_tester_.GetBucketCount("NewTabPage.Drive.FileCount", 2));
}

TEST_F(DriveServiceTest, PassesDataToMultipleRequestsToDriveService) {
  auto quit_closure = task_environment_.QuitClosure();
  auto barrier_closure = base::BarrierClosure(4, quit_closure);

  std::vector<file_suggestion::mojom::FilePtr> response1;
  std::vector<file_suggestion::mojom::FilePtr> response2;
  std::vector<file_suggestion::mojom::FilePtr> response3;
  std::vector<file_suggestion::mojom::FilePtr> response4;

  base::MockCallback<DriveService::GetFilesCallback> callback1;
  base::MockCallback<DriveService::GetFilesCallback> callback2;
  base::MockCallback<DriveService::GetFilesCallback> callback3;
  base::MockCallback<DriveService::GetFilesCallback> callback4;
  EXPECT_CALL(callback1, Run(testing::_))
      .Times(1)
      .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> documents) {
        response1 = std::move(documents);
        barrier_closure.Run();
      });
  EXPECT_CALL(callback2, Run(testing::_))
      .Times(1)
      .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> documents) {
        response2 = std::move(documents);
        barrier_closure.Run();
      });
  EXPECT_CALL(callback3, Run(testing::_))
      .Times(1)
      .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> documents) {
        response3 = std::move(documents);
        barrier_closure.Run();
      });
  EXPECT_CALL(callback4, Run(testing::_))
      .Times(1)
      .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> documents) {
        response4 = std::move(documents);
        barrier_closure.Run();
      });
  service_->GetDriveFiles(callback1.Get());
  service_->GetDriveFiles(callback2.Get());
  service_->GetDriveFiles(callback3.Get());
  service_->GetDriveFiles(callback4.Get());

  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "foo", base::Time());

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://appsitemsuggest-pa.googleapis.com/v1/items",
      R"(
        {
          "item": [
            {
              "itemId":"234",
              "url": "https://google.com/foo",
              "driveItem": {
                "title": "Foo foo",
                "mimeType": "application/vnd.google-apps.spreadsheet"
              },
              "justification": {
                "unstructuredJustificationDescription": {
                  "textSegment": [
                    {
                      "text": "Foo foo"
                    }
                  ]
                }
              }
            }
          ]
        }
      )",
      net::HTTP_OK,
      network::TestURLLoaderFactory::ResponseMatchFlags::kUrlMatchPrefix);
  task_environment_.RunUntilQuit();

  EXPECT_EQ(1u, response1.size());
  EXPECT_EQ(1u, response2.size());
  EXPECT_EQ(1u, response3.size());
  EXPECT_EQ(1u, response4.size());
  EXPECT_EQ("Foo foo", response1.at(0)->title);
  EXPECT_EQ(kSpreadsheetFileIconUrl, response1.at(0)->icon_url.spec());
  EXPECT_EQ("Foo foo", response1.at(0)->justification_text);
  EXPECT_EQ("234", response1.at(0)->id);
  EXPECT_EQ("Foo foo", response2.at(0)->title);
  EXPECT_EQ(kSpreadsheetFileIconUrl, response2.at(0)->icon_url.spec());
  EXPECT_EQ("Foo foo", response2.at(0)->justification_text);
  EXPECT_EQ("234", response2.at(0)->id);
  EXPECT_EQ("Foo foo", response3.at(0)->title);
  EXPECT_EQ(kSpreadsheetFileIconUrl, response3.at(0)->icon_url.spec());
  EXPECT_EQ("Foo foo", response3.at(0)->justification_text);
  EXPECT_EQ("234", response3.at(0)->id);
  EXPECT_EQ("Foo foo", response4.at(0)->title);
  EXPECT_EQ(kSpreadsheetFileIconUrl, response4.at(0)->icon_url.spec());
  EXPECT_EQ("Foo foo", response4.at(0)->justification_text);
  EXPECT_EQ("234", response4.at(0)->id);
  ASSERT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.Modules.DataRequest",
                   base::PersistentHash(ntp_modules::kDriveModuleId)));
  ASSERT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.Drive.ItemSuggestRequestResult",
                   ItemSuggestRequestResult::kSuccess));
  ASSERT_EQ(1,
            histogram_tester_.GetBucketCount("NewTabPage.Drive.FileCount", 1));
}

TEST_F(DriveServiceTest, PassesCachedDataIfRequested) {
  constexpr char kDriveData[] = R"(
        {
          "item": [
            {
              "itemId":"234",
              "url":"https://google.com/foo",
              "driveItem": {
                "title": "Foo foo",
                "mimeType": "application/vnd.google-apps.spreadsheet"
              },
              "justification": {
                "unstructuredJustificationDescription": {
                  "textSegment": [
                    {
                      "text": "Foo foo"
                    }
                  ]
                }
              }
            }
          ]
        }
      )";
  std::vector<file_suggestion::mojom::FilePtr> response;
  base::MockCallback<DriveService::GetFilesCallback> callback;

  auto quit_closure = task_environment_.QuitClosure();
  EXPECT_CALL(callback, Run(testing::_))
      .WillRepeatedly(
          [&](std::vector<file_suggestion::mojom::FilePtr> documents) {
            response = std::move(documents);
            quit_closure.Run();
          });

  // Enable caching.
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpDriveModule,
      {{ntp_features::kNtpDriveModuleCacheMaxAgeSParam, "10"}});

  // First request populates the cache.
  service_->GetDriveFiles(callback.Get());
  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "foo_token", base::Time());
  task_environment_.RunUntilIdle();
  EXPECT_EQ(1, test_url_loader_factory_.NumPending());
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://appsitemsuggest-pa.googleapis.com/v1/items", kDriveData,
      net::HTTP_OK,
      network::TestURLLoaderFactory::ResponseMatchFlags::kUrlMatchPrefix);
  task_environment_.RunUntilQuit();

  EXPECT_FALSE(response.empty());
  EXPECT_EQ("234", response[0]->id);
  EXPECT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.Modules.DataRequest",
                   base::PersistentHash(ntp_modules::kDriveModuleId)));

  // Subsequent fetch should use cache.
  response.clear();
  service_->GetDriveFiles(callback.Get());
  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "foo_token", base::Time());
  task_environment_.RunUntilIdle();
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
  EXPECT_FALSE(response.empty());
  EXPECT_EQ("234", response[0]->id);
  EXPECT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.Modules.DataRequest",
                   base::PersistentHash(ntp_modules::kDriveModuleId)));

  // Should re-request if cache expires.
  quit_closure = task_environment_.QuitClosure();
  response.clear();
  task_environment_.AdvanceClock(base::Seconds(11));
  service_->GetDriveFiles(callback.Get());
  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "foo_token", base::Time());
  task_environment_.RunUntilIdle();
  EXPECT_EQ(1, test_url_loader_factory_.NumPending());
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://appsitemsuggest-pa.googleapis.com/v1/items", kDriveData,
      net::HTTP_OK,
      network::TestURLLoaderFactory::ResponseMatchFlags::kUrlMatchPrefix);
  task_environment_.RunUntilQuit();

  EXPECT_EQ("234", response[0]->id);
  EXPECT_EQ(2, histogram_tester_.GetBucketCount(
                   "NewTabPage.Modules.DataRequest",
                   base::PersistentHash(ntp_modules::kDriveModuleId)));

  // Should re-request if token changes.
  quit_closure = task_environment_.QuitClosure();
  response.clear();
  service_->GetDriveFiles(callback.Get());
  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "bar_token", base::Time());
  task_environment_.RunUntilIdle();
  EXPECT_EQ(1, test_url_loader_factory_.NumPending());
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://appsitemsuggest-pa.googleapis.com/v1/items", kDriveData,
      net::HTTP_OK,
      network::TestURLLoaderFactory::ResponseMatchFlags::kUrlMatchPrefix);
  task_environment_.RunUntilQuit();
  EXPECT_EQ("234", response[0]->id);
  EXPECT_EQ(3, histogram_tester_.GetBucketCount(
                   "NewTabPage.Modules.DataRequest",
                   base::PersistentHash(ntp_modules::kDriveModuleId)));
}

TEST_F(DriveServiceTest, PassesDataIfSegmentationIsEnabled) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(ntp_features::kNtpDriveModuleSegmentation);

  segmentation_platform::ClassificationResult result(
      segmentation_platform::PredictionStatus::kSucceeded);

  EXPECT_CALL(
      mock_segmentation_platform_service_,
      GetClassificationResult(testing::_, testing::_, testing::_, testing::_))
      .WillOnce(base::test::RunOnceCallback<3>(result));

  std::vector<file_suggestion::mojom::FilePtr> actual_documents;
  auto quit_closure = task_environment_.QuitClosure();
  base::MockCallback<DriveService::GetFilesCallback> callback;

  EXPECT_CALL(callback, Run(testing::_))
      .Times(1)
      .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> documents) {
        actual_documents = std::move(documents);
        quit_closure.Run();
      });

  service_->GetDriveFiles(callback.Get());

  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "foo", base::Time());
  EXPECT_EQ(1, test_url_loader_factory_.NumPending());
  std::string request_body(test_url_loader_factory_.pending_requests()
                               ->at(0)
                               .request.request_body->elements()
                               ->at(0)
                               .As<network::DataElementBytes>()
                               .AsStringPiece());
  auto body_value = base::JSONReader::Read(
      request_body, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  EXPECT_EQ("en-US", *body_value->GetDict().FindStringByDottedPath(
                         "client_info.language_code"));
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://appsitemsuggest-pa.googleapis.com/v1/items",
      R"(
        {
          "item": [
            {
              "itemId":"234",
              "url": "https://google.com/foo",
              "driveItem": {
                "title": "Foo foo",
                "mimeType": "application/vnd.google-apps.spreadsheet"
              },
              "justification": {
                "unstructuredJustificationDescription": {
                  "textSegment": [
                    {
                      "text": "Foo foo"
                    }
                  ]
                }
              }
            }
          ]
        }
      )",
      net::HTTP_OK,
      network::TestURLLoaderFactory::ResponseMatchFlags::kUrlMatchPrefix);
  task_environment_.RunUntilQuit();

  EXPECT_EQ(1u, actual_documents.size());
}

TEST_F(DriveServiceTest, AddsClientTagIfRequested) {
  // Set client tag.
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpDriveModule,
      {{ntp_features::kNtpDriveModuleExperimentGroupParam, "foo"}});

  service_->GetDriveFiles(DriveService::GetFilesCallback());
  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "foo_token", base::Time());
  EXPECT_EQ(1, test_url_loader_factory_.NumPending());
  std::string request_body(test_url_loader_factory_.pending_requests()
                               ->at(0)
                               .request.request_body->elements()
                               ->at(0)
                               .As<network::DataElementBytes>()
                               .AsStringPiece());
  auto body_value = base::JSONReader::Read(
      request_body, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  EXPECT_EQ("foo", *body_value->GetDict().FindStringByDottedPath(
                       "client_info.client_tags.name"));
}

TEST_F(DriveServiceTest, PassesNoDataOnAuthError) {
  bool token_is_valid = true;

  base::MockCallback<DriveService::GetFilesCallback> callback;

  EXPECT_CALL(callback, Run(testing::_))
      .Times(1)
      .WillOnce([&token_is_valid](
                    std::vector<file_suggestion::mojom::FilePtr> suggestions) {
        token_is_valid = !suggestions.empty();
      });

  service_->GetDriveFiles(callback.Get());

  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromConnectionError(net::ERR_FAILED));

  EXPECT_FALSE(token_is_valid);
  ASSERT_EQ(0, histogram_tester_.GetBucketCount(
                   "NewTabPage.Modules.DataRequest",
                   base::PersistentHash(ntp_modules::kDriveModuleId)));
}

TEST_F(DriveServiceTest, PassesNoDataOnNetError) {
  bool empty_response = false;
  auto quit_closure = task_environment_.QuitClosure();
  base::MockCallback<DriveService::GetFilesCallback> callback;

  EXPECT_CALL(callback, Run(testing::_))
      .Times(1)
      .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> suggestions) {
        empty_response = suggestions.empty();
        quit_closure.Run();
      });

  service_->GetDriveFiles(callback.Get());

  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "foo", base::Time());

  ASSERT_EQ(1u, test_url_loader_factory_.pending_requests()->size());

  EXPECT_EQ(
      test_url_loader_factory_.pending_requests()
          ->at(0)
          .request.headers.ToString(),
      "Content-Type: application/json\r\nAuthorization: Bearer foo\r\n\r\n");
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://appsitemsuggest-pa.googleapis.com/v1/items", std::string(),
      net::HTTP_BAD_REQUEST,
      network::TestURLLoaderFactory::ResponseMatchFlags::kUrlMatchPrefix);
  task_environment_.RunUntilQuit();

  EXPECT_TRUE(empty_response);
  ASSERT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.Modules.DataRequest",
                   base::PersistentHash(ntp_modules::kDriveModuleId)));
  ASSERT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.Drive.ItemSuggestRequestResult",
                   ItemSuggestRequestResult::kNetworkError));
}

TEST_F(DriveServiceTest, PassesNoDataOnEmptyResponse) {
  bool empty_response = false;
  auto quit_closure = task_environment_.QuitClosure();

  base::MockCallback<DriveService::GetFilesCallback> callback;

  EXPECT_CALL(callback, Run(testing::_))
      .Times(1)
      .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> suggestions) {
        empty_response = suggestions.empty();
        quit_closure.Run();
      });

  service_->GetDriveFiles(callback.Get());

  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "foo", base::Time());

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://appsitemsuggest-pa.googleapis.com/v1/items", "", net::HTTP_OK,
      network::TestURLLoaderFactory::ResponseMatchFlags::kUrlMatchPrefix);
  task_environment_.RunUntilQuit();

  EXPECT_TRUE(empty_response);
  ASSERT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.Modules.DataRequest",
                   base::PersistentHash(ntp_modules::kDriveModuleId)));
  ASSERT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.Drive.ItemSuggestRequestResult",
                   ItemSuggestRequestResult::kJsonParseError));
}

TEST_F(DriveServiceTest, PassesNoDataOnMissingItemKey) {
  auto quit_closure = task_environment_.QuitClosure();
  std::vector<file_suggestion::mojom::FilePtr> actual_documents;
  base::MockCallback<DriveService::GetFilesCallback> callback;

  EXPECT_CALL(callback, Run(testing::_))
      .Times(1)
      .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> documents) {
        actual_documents = std::move(documents);
        quit_closure.Run();
      });

  service_->GetDriveFiles(callback.Get());

  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "foo", base::Time());

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://appsitemsuggest-pa.googleapis.com/v1/items",
      R"(
        {}
      )",
      net::HTTP_OK,
      network::TestURLLoaderFactory::ResponseMatchFlags::kUrlMatchPrefix);
  task_environment_.RunUntilQuit();

  EXPECT_TRUE(actual_documents.empty());
  ASSERT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.Modules.DataRequest",
                   base::PersistentHash(ntp_modules::kDriveModuleId)));
  ASSERT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.Drive.ItemSuggestRequestResult",
                   ItemSuggestRequestResult::kContentError));
}

class DriveServiceFakeDataTest : public DriveServiceTest {
 public:
  DriveServiceFakeDataTest() {
    features_.InitAndEnableFeatureWithParameters(
        ntp_features::kNtpDriveModule, {{"NtpDriveModuleDataParam", "fake"}});
  }

 private:
  base::test::ScopedFeatureList features_;
};

TEST_F(DriveServiceFakeDataTest, ReturnsFakeData) {
  std::vector<file_suggestion::mojom::FilePtr> fake_documents;
  base::MockCallback<DriveService::GetFilesCallback> callback;
  EXPECT_CALL(callback, Run(testing::_))
      .Times(1)
      .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> documents) {
        fake_documents = std::move(documents);
      });

  service_->GetDriveFiles(callback.Get());
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(fake_documents.empty());
}

TEST_F(DriveServiceTest, WidgetPlatformRequests20FilesAndParsesMetadata) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(ntp_features::kNtpWidgetPlatform);

  const base::Time now = base::Time::Now();
  const std::string recent_time =
      base::TimeFormatAsIso8601(now - base::Days(2));
  const std::string last_week_time =
      base::TimeFormatAsIso8601(now - base::Days(9));
  const std::string earlier_time =
      base::TimeFormatAsIso8601(now - base::Days(20));

  std::vector<file_suggestion::mojom::FilePtr> actual_documents;
  auto quit_closure = task_environment_.QuitClosure();
  base::MockCallback<DriveService::GetFilesCallback> callback;
  EXPECT_CALL(callback, Run(testing::_))
      .Times(1)
      .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> documents) {
        actual_documents = std::move(documents);
        quit_closure.Run();
      });

  service_->GetDriveFiles(callback.Get());
  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "foo", base::Time());

  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  std::string request_body(test_url_loader_factory_.pending_requests()
                               ->at(0)
                               .request.request_body->elements()
                               ->at(0)
                               .As<network::DataElementBytes>()
                               .AsStringPiece());
  auto body_value = base::JSONReader::Read(
      request_body, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(body_value.has_value());
  EXPECT_EQ(20, body_value->GetDict().FindInt("max_suggestions"));
  std::optional<std::string_view> fields =
      body_value->GetDict().FindStr("type_detail_fields");
  ASSERT_TRUE(fields.has_value());
  EXPECT_NE(std::string_view::npos, fields->find("drive_item.lastModified"));
  EXPECT_NE(std::string_view::npos, fields->find("drive_item.lastViewedByMe"));
  EXPECT_NE(std::string_view::npos, fields->find("drive_item.sharedWithMe"));
  EXPECT_NE(std::string_view::npos, fields->find("drive_item.actionItem"));

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://appsitemsuggest-pa.googleapis.com/v1/items",
      base::StringPrintf(
          R"(
            {
              "item": [
                {
                  "itemId": "recent_mention",
                  "url": "https://google.com/1",
                  "driveItem": {
                    "title": "Recent Mention",
                    "mimeType": "application/vnd.google-apps.presentation",
                    "actionItem": [
                      {"id": "a1", "type": "MENTION"}
                    ]
                  },
                  "justification": {
                    "eventTime": "%s",
                    "unstructuredJustificationDescription": {
                      "textSegment": [{"text": "Lynn mentioned you"}]
                    }
                  }
                },
                {
                  "itemId": "last_week_fallback",
                  "url": "https://google.com/2",
                  "driveItem": {
                    "title": "Last Week Doc",
                    "mimeType": "application/vnd.google-apps.document",
                    "lastModified": "%s",
                    "actionItem": [
                      {"id": "a2", "type": "SUGGESTION"}
                    ]
                  },
                  "justification": {
                    "unstructuredJustificationDescription": {
                      "textSegment": [{"text": "You edited"}]
                    }
                  }
                },
                {
                  "itemId": "earlier_this_month",
                  "url": "https://google.com/3",
                  "driveItem": {
                    "title": "Earlier Sheet",
                    "mimeType": "application/vnd.google-apps.spreadsheet"
                  },
                  "justification": {
                    "eventTime": "%s",
                    "unstructuredJustificationDescription": {
                      "textSegment": [{"text": "Ana commented"}]
                    }
                  }
                },
                {
                  "itemId": "no_timestamp",
                  "url": "https://google.com/4",
                  "driveItem": {
                    "title": "No Timestamp",
                    "mimeType": "application/vnd.google-apps.document"
                  },
                  "justification": {
                    "unstructuredJustificationDescription": {
                      "textSegment": [{"text": "You opened"}]
                    }
                  }
                }
              ]
            }
          )",
          recent_time.c_str(), last_week_time.c_str(), earlier_time.c_str()),
      net::HTTP_OK,
      network::TestURLLoaderFactory::ResponseMatchFlags::kUrlMatchPrefix);
  task_environment_.RunUntilQuit();

  ASSERT_EQ(4u, actual_documents.size());
  EXPECT_EQ(file_suggestion::mojom::TimeBucket::kRecent,
            actual_documents[0]->time_bucket);
  EXPECT_TRUE(actual_documents[0]->has_mention);
  EXPECT_EQ(file_suggestion::mojom::TimeBucket::kLastWeek,
            actual_documents[1]->time_bucket);
  EXPECT_FALSE(actual_documents[1]->has_mention);
  EXPECT_EQ(file_suggestion::mojom::TimeBucket::kEarlierThisMonth,
            actual_documents[2]->time_bucket);
  EXPECT_FALSE(actual_documents[2]->has_mention);
  EXPECT_EQ(file_suggestion::mojom::TimeBucket::kRecent,
            actual_documents[3]->time_bucket);
  EXPECT_FALSE(actual_documents[3]->has_mention);
}

TEST_F(DriveServiceTest, WidgetPlatformCapsResultsAt20Files) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(ntp_features::kNtpWidgetPlatform);

  std::vector<file_suggestion::mojom::FilePtr> actual_documents;
  auto quit_closure = task_environment_.QuitClosure();
  base::MockCallback<DriveService::GetFilesCallback> callback;
  EXPECT_CALL(callback, Run(testing::_))
      .Times(1)
      .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> documents) {
        actual_documents = std::move(documents);
        quit_closure.Run();
      });

  service_->GetDriveFiles(callback.Get());
  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "foo", base::Time());

  std::string items_json;
  for (int i = 0; i < 25; ++i) {
    if (i > 0) {
      items_json += ",";
    }
    items_json += base::StringPrintf(
        R"({
          "itemId": "id_%d",
          "url": "https://google.com/%d",
          "driveItem": {
            "title": "File %d",
            "mimeType": "application/vnd.google-apps.document"
          },
          "justification": {
            "unstructuredJustificationDescription": {
              "textSegment": [{"text": "You opened"}]
            }
          }
        })",
        i, i, i);
  }

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://appsitemsuggest-pa.googleapis.com/v1/items",
      base::StrCat({"{\"item\": [", items_json, "]}"}), net::HTTP_OK,
      network::TestURLLoaderFactory::ResponseMatchFlags::kUrlMatchPrefix);
  task_environment_.RunUntilQuit();

  EXPECT_EQ(20u, actual_documents.size());
}

TEST_F(DriveServiceTest, ConsumerDrivePassesDataAndRecencySubtitlesOnSuccess) {
  const base::Time now = base::Time::Now();
  const base::Time midnight_today = now.LocalMidnight();
  const base::Time yesterday =
      midnight_today.LocalMidnightWithOffset(-1) + base::Hours(12);
  const base::Time three_days_ago =
      midnight_today.LocalMidnightWithOffset(-3) + base::Hours(12);
  const base::Time ten_days_ago =
      midnight_today.LocalMidnightWithOffset(-10) + base::Hours(12);
  const base::Time last_year = now - base::Days(400);
  const auto& date_formatter =
      base::i18n::IcuBridge::GetInstance().date_time_formatter();
  auto format_expected_date = [&](base::Time t) {
    base::Time::Exploded t_exploded;
    base::Time::Exploded now_exploded;
    t.LocalExplode(&t_exploded);
    now.LocalExplode(&now_exploded);
    return t_exploded.year == now_exploded.year
               ? date_formatter.Format(
                     t, base::i18n::datetime_options::MD::Medium())
               : date_formatter.Format(
                     t, base::i18n::datetime_options::YMD::Medium());
  };

  std::vector<file_suggestion::mojom::FilePtr> actual_files;
  auto quit_closure = task_environment_.QuitClosure();
  base::MockCallback<DriveService::GetFilesCallback> callback;
  EXPECT_CALL(callback, Run(testing::_))
      .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> files) {
        actual_files = std::move(files);
        quit_closure.Run();
      });

  service_->GetDriveFiles(callback.Get(),
                          DriveService::Backend::kConsumerDriveApi);

  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "test_token", base::Time());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;
  EXPECT_EQ(net::HttpRequestHeaders::kGetMethod, request.method);
  EXPECT_EQ(network::mojom::CredentialsMode::kOmit, request.credentials_mode);
  EXPECT_EQ("Bearer test_token",
            request.headers.GetHeader(net::HttpRequestHeaders::kAuthorization));
  EXPECT_TRUE(
      request.url.spec().starts_with(kConsumerDriveFilesEndpointPrefix));
  EXPECT_EQ(std::string::npos, request.url.spec().find("sharedWithMeTime"));

  std::string response = base::StringPrintf(
      R"({
        "files": [
          {
            "id": "1",
            "name": "Today Opened Doc",
            "mimeType": "application/vnd.google-apps.document",
            "webViewLink": "https://docs.google.com/document/d/1",
            "viewedByMeTime": "%s",
            "modifiedTime": "%s"
          },
          {
            "id": "2",
            "name": "Yesterday Edited Sheet",
            "mimeType": "application/vnd.google-apps.spreadsheet",
            "webViewLink": "https://docs.google.com/spreadsheets/d/2",
            "viewedByMeTime": "%s",
            "modifiedTime": "%s"
          },
          {
            "id": "3",
            "name": "Past Week Opened Doc",
            "mimeType": "application/vnd.google-apps.document",
            "webViewLink": "https://docs.google.com/document/d/3",
            "viewedByMeTime": "%s"
          },
          {
            "id": "4",
            "name": "Last Week Edited Doc",
            "mimeType": "application/vnd.google-apps.document",
            "webViewLink": "https://docs.google.com/document/d/4",
            "modifiedTime": "%s",
            "sharedWithMeTime": "%s"
          },
          {
            "id": "5",
            "name": "Previous Year Opened Doc",
            "mimeType": "application/vnd.google-apps.document",
            "webViewLink": "https://docs.google.com/document/d/5",
            "viewedByMeTime": "%s"
          },
          {
            "id": "6",
            "name": "No Timestamp Doc",
            "mimeType": "application/vnd.google-apps.document",
            "webViewLink": "https://docs.google.com/document/d/6"
          }
        ]
      })",
      base::TimeFormatAsIso8601(now).c_str(),
      base::TimeFormatAsIso8601(yesterday).c_str(),
      base::TimeFormatAsIso8601(three_days_ago).c_str(),
      base::TimeFormatAsIso8601(yesterday).c_str(),
      base::TimeFormatAsIso8601(three_days_ago).c_str(),
      base::TimeFormatAsIso8601(ten_days_ago).c_str(),
      base::TimeFormatAsIso8601(now).c_str(),
      base::TimeFormatAsIso8601(last_year).c_str());

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kConsumerDriveFilesEndpointPrefix, response, net::HTTP_OK,
      network::TestURLLoaderFactory::ResponseMatchFlags::kUrlMatchPrefix);
  task_environment_.RunUntilQuit();

  ASSERT_EQ(6u, actual_files.size());

  // Viewed more recently than edited -> "Opened today".
  EXPECT_EQ("1", actual_files[0]->id);
  EXPECT_EQ("Today Opened Doc", actual_files[0]->title);
  EXPECT_EQ(kDocFileIconUrl, actual_files[0]->icon_url.spec());
  EXPECT_EQ("https://docs.google.com/document/d/1",
            actual_files[0]->item_url.spec());
  EXPECT_EQ(
      l10n_util::GetStringUTF8(IDS_NTP_MODULES_CONSUMER_DRIVE_OPENED_TODAY),
      actual_files[0]->justification_text);
  EXPECT_EQ(file_suggestion::mojom::TimeBucket::kRecent,
            actual_files[0]->time_bucket);
  EXPECT_FALSE(actual_files[0]->has_mention);

  // Edited more recently than viewed -> "Edited yesterday".
  EXPECT_EQ("2", actual_files[1]->id);
  EXPECT_EQ(kSpreadsheetFileIconUrl, actual_files[1]->icon_url.spec());
  EXPECT_EQ(
      l10n_util::GetStringUTF8(IDS_NTP_MODULES_CONSUMER_DRIVE_EDITED_YESTERDAY),
      actual_files[1]->justification_text);
  EXPECT_EQ(file_suggestion::mojom::TimeBucket::kRecent,
            actual_files[1]->time_bucket);

  // Opened earlier in the current year -> "Opened <Month Day>" (no year).
  EXPECT_EQ("3", actual_files[2]->id);
  EXPECT_EQ(
      l10n_util::GetStringFUTF8(IDS_NTP_MODULES_CONSUMER_DRIVE_OPENED_DATE,
                                format_expected_date(three_days_ago)),
      actual_files[2]->justification_text);
  EXPECT_EQ(file_suggestion::mojom::TimeBucket::kRecent,
            actual_files[2]->time_bucket);

  // Edited earlier -> "Edited <date>".
  EXPECT_EQ("4", actual_files[3]->id);
  EXPECT_EQ(
      l10n_util::GetStringFUTF8(IDS_NTP_MODULES_CONSUMER_DRIVE_EDITED_DATE,
                                format_expected_date(ten_days_ago)),
      actual_files[3]->justification_text);
  EXPECT_EQ(file_suggestion::mojom::TimeBucket::kLastWeek,
            actual_files[3]->time_bucket);

  // Previous year -> includes year.
  EXPECT_EQ("5", actual_files[4]->id);
  EXPECT_EQ(l10n_util::GetStringFUTF8(
                IDS_NTP_MODULES_CONSUMER_DRIVE_OPENED_DATE,
                date_formatter.Format(
                    last_year, base::i18n::datetime_options::YMD::Medium())),
            actual_files[4]->justification_text);
  EXPECT_EQ(file_suggestion::mojom::TimeBucket::kEarlierThisMonth,
            actual_files[4]->time_bucket);

  EXPECT_EQ("6", actual_files[5]->id);
  EXPECT_EQ(
      l10n_util::GetStringUTF8(IDS_NTP_MODULES_CONSUMER_DRIVE_RECENTLY_USED),
      actual_files[5]->justification_text);
  EXPECT_EQ(file_suggestion::mojom::TimeBucket::kRecent,
            actual_files[5]->time_bucket);

  EXPECT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.Modules.DataRequest",
                   base::PersistentHash(ntp_modules::kDriveModuleId)));
  EXPECT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.ConsumerDrive.RequestResult",
                   ItemSuggestRequestResult::kSuccess));
  EXPECT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.ConsumerDrive.FileCount", 6));
}

TEST_F(DriveServiceTest, ConsumerDriveSkipsMalformedItemsAndNonHttpUrls) {
  std::vector<file_suggestion::mojom::FilePtr> actual_files;
  auto quit_closure = task_environment_.QuitClosure();
  base::MockCallback<DriveService::GetFilesCallback> callback;
  EXPECT_CALL(callback, Run(testing::_))
      .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> files) {
        actual_files = std::move(files);
        quit_closure.Run();
      });

  service_->GetDriveFiles(callback.Get(),
                          DriveService::Backend::kConsumerDriveApi);
  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "test_token", base::Time());

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kConsumerDriveFilesEndpointPrefix,
      R"json({
        "files": [
          {
            "id": "valid",
            "name": "Valid Doc",
            "mimeType": "application/vnd.google-apps.document",
            "webViewLink": "https://docs.google.com/document/d/valid"
          },
          {
            "id": "bad_scheme",
            "name": "Bad Scheme",
            "mimeType": "application/vnd.google-apps.document",
            "webViewLink": "javascript:alert(1)"
          },
          {
            "id": "missing_fields"
          }
        ]
      })json",
      net::HTTP_OK,
      network::TestURLLoaderFactory::ResponseMatchFlags::kUrlMatchPrefix);
  task_environment_.RunUntilQuit();

  ASSERT_EQ(1u, actual_files.size());
  EXPECT_EQ("valid", actual_files[0]->id);
  EXPECT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.ConsumerDrive.RequestResult",
                   ItemSuggestRequestResult::kContentError));
  EXPECT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.ConsumerDrive.FileCount", 1));
}

TEST_F(DriveServiceTest, ConsumerDriveReturnsEmptyOnAuthError) {
  std::vector<file_suggestion::mojom::FilePtr> actual_files;
  auto quit_closure = task_environment_.QuitClosure();
  base::MockCallback<DriveService::GetFilesCallback> callback;
  EXPECT_CALL(callback, Run(testing::_))
      .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> files) {
        actual_files = std::move(files);
        quit_closure.Run();
      });

  service_->GetDriveFiles(callback.Get(),
                          DriveService::Backend::kConsumerDriveApi);
  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromConnectionError(net::ERR_FAILED));
  task_environment_.RunUntilQuit();

  EXPECT_TRUE(actual_files.empty());
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
}

TEST_F(DriveServiceTest, ConsumerDriveReturnsEmptyOnNetworkError) {
  std::vector<file_suggestion::mojom::FilePtr> actual_files;
  auto quit_closure = task_environment_.QuitClosure();
  base::MockCallback<DriveService::GetFilesCallback> callback;
  EXPECT_CALL(callback, Run(testing::_))
      .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> files) {
        actual_files = std::move(files);
        quit_closure.Run();
      });

  service_->GetDriveFiles(callback.Get(),
                          DriveService::Backend::kConsumerDriveApi);
  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "test_token", base::Time());
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kConsumerDriveFilesEndpointPrefix, "", net::HTTP_INTERNAL_SERVER_ERROR,
      network::TestURLLoaderFactory::ResponseMatchFlags::kUrlMatchPrefix);
  task_environment_.RunUntilQuit();

  EXPECT_TRUE(actual_files.empty());
  EXPECT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.ConsumerDrive.RequestResult",
                   ItemSuggestRequestResult::kNetworkError));
}

TEST_F(DriveServiceTest, ConsumerDriveReturnsEmptyOnInvalidJson) {
  std::vector<file_suggestion::mojom::FilePtr> actual_files;
  auto quit_closure = task_environment_.QuitClosure();
  base::MockCallback<DriveService::GetFilesCallback> callback;
  EXPECT_CALL(callback, Run(testing::_))
      .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> files) {
        actual_files = std::move(files);
        quit_closure.Run();
      });

  service_->GetDriveFiles(callback.Get(),
                          DriveService::Backend::kConsumerDriveApi);
  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "test_token", base::Time());
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kConsumerDriveFilesEndpointPrefix, "not valid json", net::HTTP_OK,
      network::TestURLLoaderFactory::ResponseMatchFlags::kUrlMatchPrefix);
  task_environment_.RunUntilQuit();

  EXPECT_TRUE(actual_files.empty());
  EXPECT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.ConsumerDrive.RequestResult",
                   ItemSuggestRequestResult::kJsonParseError));
}

TEST_F(DriveServiceTest, ConsumerDriveCoalescesConcurrentRequests) {
  std::vector<file_suggestion::mojom::FilePtr> files1;
  std::vector<file_suggestion::mojom::FilePtr> files2;
  base::RepeatingClosure barrier =
      base::BarrierClosure(2, task_environment_.QuitClosure());
  base::MockCallback<DriveService::GetFilesCallback> callback1;
  base::MockCallback<DriveService::GetFilesCallback> callback2;

  EXPECT_CALL(callback1, Run(testing::_))
      .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> files) {
        files1 = std::move(files);
        barrier.Run();
      });
  EXPECT_CALL(callback2, Run(testing::_))
      .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> files) {
        files2 = std::move(files);
        barrier.Run();
      });

  service_->GetDriveFiles(callback1.Get(),
                          DriveService::Backend::kConsumerDriveApi);
  service_->GetDriveFiles(callback2.Get(),
                          DriveService::Backend::kConsumerDriveApi);

  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "test_token", base::Time());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kConsumerDriveFilesEndpointPrefix,
      R"({
        "files": [
          {
            "id": "1",
            "name": "Shared Doc",
            "mimeType": "application/vnd.google-apps.document",
            "webViewLink": "https://docs.google.com/document/d/1"
          }
        ]
      })",
      net::HTTP_OK,
      network::TestURLLoaderFactory::ResponseMatchFlags::kUrlMatchPrefix);
  task_environment_.RunUntilQuit();

  ASSERT_EQ(1u, files1.size());
  ASSERT_EQ(1u, files2.size());
  EXPECT_EQ("1", files1[0]->id);
  EXPECT_EQ("1", files2[0]->id);
}

TEST_F(DriveServiceTest,
       ConsumerDriveUsesCacheWithinMaxAgeAndRefetchesAfterExpiry) {
  constexpr char kResponse[] = R"({
    "files": [
      {
        "id": "cached",
        "name": "Cached Doc",
        "mimeType": "application/vnd.google-apps.document",
        "webViewLink": "https://docs.google.com/document/d/cached"
      }
    ]
  })";

  // First fetch populates cache.
  {
    std::vector<file_suggestion::mojom::FilePtr> files;
    auto quit_closure = task_environment_.QuitClosure();
    base::MockCallback<DriveService::GetFilesCallback> callback;
    EXPECT_CALL(callback, Run(testing::_))
        .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> result) {
          files = std::move(result);
          quit_closure.Run();
        });
    service_->GetDriveFiles(callback.Get(),
                            DriveService::Backend::kConsumerDriveApi);
    identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
        "test_token", base::Time());
    ASSERT_EQ(1, test_url_loader_factory_.NumPending());
    test_url_loader_factory_.SimulateResponseForPendingRequest(
        kConsumerDriveFilesEndpointPrefix, kResponse, net::HTTP_OK,
        network::TestURLLoaderFactory::ResponseMatchFlags::kUrlMatchPrefix);
    task_environment_.RunUntilQuit();
    ASSERT_EQ(1u, files.size());
    EXPECT_EQ("cached", files[0]->id);
  }
  EXPECT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.ConsumerDrive.RequestResult",
                   ItemSuggestRequestResult::kSuccess));

  // Second fetch within 5 minutes serves from cache without a network request.
  task_environment_.FastForwardBy(base::Minutes(2));
  {
    std::vector<file_suggestion::mojom::FilePtr> files;
    auto quit_closure = task_environment_.QuitClosure();
    base::MockCallback<DriveService::GetFilesCallback> callback;
    EXPECT_CALL(callback, Run(testing::_))
        .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> result) {
          files = std::move(result);
          quit_closure.Run();
        });
    service_->GetDriveFiles(callback.Get(),
                            DriveService::Backend::kConsumerDriveApi);
    identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
        "test_token", base::Time());
    EXPECT_EQ(0, test_url_loader_factory_.NumPending());
    task_environment_.RunUntilQuit();
    ASSERT_EQ(1u, files.size());
    EXPECT_EQ("cached", files[0]->id);
  }
  EXPECT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.ConsumerDrive.RequestResult",
                   ItemSuggestRequestResult::kSuccess));

  // After cache expiry, a fresh network request is issued.
  task_environment_.FastForwardBy(base::Minutes(4));
  {
    std::vector<file_suggestion::mojom::FilePtr> files;
    auto quit_closure = task_environment_.QuitClosure();
    base::MockCallback<DriveService::GetFilesCallback> callback;
    EXPECT_CALL(callback, Run(testing::_))
        .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> result) {
          files = std::move(result);
          quit_closure.Run();
        });
    service_->GetDriveFiles(callback.Get(),
                            DriveService::Backend::kConsumerDriveApi);
    identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
        "test_token", base::Time());
    ASSERT_EQ(1, test_url_loader_factory_.NumPending());
    test_url_loader_factory_.SimulateResponseForPendingRequest(
        kConsumerDriveFilesEndpointPrefix, kResponse, net::HTTP_OK,
        network::TestURLLoaderFactory::ResponseMatchFlags::kUrlMatchPrefix);
    task_environment_.RunUntilQuit();
    ASSERT_EQ(1u, files.size());
  }

  EXPECT_EQ(2, histogram_tester_.GetBucketCount(
                   "NewTabPage.Modules.DataRequest",
                   base::PersistentHash(ntp_modules::kDriveModuleId)));
  EXPECT_EQ(2, histogram_tester_.GetBucketCount(
                   "NewTabPage.ConsumerDrive.RequestResult",
                   ItemSuggestRequestResult::kSuccess));
}

TEST_F(DriveServiceTest, ConsumerDriveDoesNotCacheInvalidResponses) {
  constexpr char kValidResponse[] = R"({
    "files": [
      {
        "id": "recovered",
        "name": "Recovered Doc",
        "mimeType": "application/vnd.google-apps.document",
        "webViewLink": "https://docs.google.com/document/d/recovered"
      }
    ]
  })";

  auto fetch_once = [&](const std::string& response_body) {
    std::vector<file_suggestion::mojom::FilePtr> files;
    auto quit_closure = task_environment_.QuitClosure();
    base::MockCallback<DriveService::GetFilesCallback> callback;
    EXPECT_CALL(callback, Run(testing::_))
        .WillOnce([&](std::vector<file_suggestion::mojom::FilePtr> result) {
          files = std::move(result);
          quit_closure.Run();
        });
    service_->GetDriveFiles(callback.Get(),
                            DriveService::Backend::kConsumerDriveApi);
    identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
        "test_token", base::Time());
    EXPECT_EQ(1, test_url_loader_factory_.NumPending());
    test_url_loader_factory_.SimulateResponseForPendingRequest(
        kConsumerDriveFilesEndpointPrefix, response_body, net::HTTP_OK,
        network::TestURLLoaderFactory::ResponseMatchFlags::kUrlMatchPrefix);
    task_environment_.RunUntilQuit();
    return files;
  };

  // Malformed JSON should not be cached.
  EXPECT_TRUE(fetch_once("not valid json").empty());
  // Valid JSON missing "files" should not be cached either.
  task_environment_.FastForwardBy(base::Minutes(1));
  EXPECT_TRUE(fetch_once("{}").empty());
  // Subsequent request within the 5-minute TTL still hits the network and
  // recovers.
  task_environment_.FastForwardBy(base::Minutes(1));
  std::vector<file_suggestion::mojom::FilePtr> files =
      fetch_once(kValidResponse);
  ASSERT_EQ(1u, files.size());
  EXPECT_EQ("recovered", files[0]->id);
  EXPECT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.ConsumerDrive.RequestResult",
                   ItemSuggestRequestResult::kJsonParseError));
  EXPECT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.ConsumerDrive.RequestResult",
                   ItemSuggestRequestResult::kContentError));
  EXPECT_EQ(1, histogram_tester_.GetBucketCount(
                   "NewTabPage.ConsumerDrive.RequestResult",
                   ItemSuggestRequestResult::kSuccess));
}
