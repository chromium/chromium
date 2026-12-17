// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/well_known_change_password/well_known_change_password_state.h"

#include <cstddef>

#include "base/files/file_util.h"
#include "base/task/current_thread.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/task_environment.h"
#include "base/test/test_mock_time_task_runner.h"
#include "base/time/time.h"
#include "base/timer/mock_timer.h"
#include "components/affiliations/core/browser/affiliation_service_impl.h"
#include "components/affiliations/core/browser/mock_affiliation_fetcher.h"
#include "components/affiliations/core/browser/mock_affiliation_fetcher_factory.h"
#include "components/affiliations/core/browser/mock_affiliation_service.h"
#include "components/password_manager/core/browser/well_known_change_password/well_known_change_password_util.h"
#include "net/base/isolation_info.h"
#include "net/base/load_flags.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_network_connection_tracker.h"
#include "services/network/test/test_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/origin.h"

namespace password_manager {

// To simulate different arrivals of the response codes, a delay for the
// response is added.
struct ResponseDelayParams {
  int change_password_delay;
  int not_exist_delay;
};

constexpr char kOrigin[] = "https://foo.bar";

class MockWellKnownChangePasswordStateDelegate
    : public WellKnownChangePasswordStateDelegate {
 public:
  MockWellKnownChangePasswordStateDelegate() = default;
  ~MockWellKnownChangePasswordStateDelegate() override = default;

  MOCK_METHOD(void, OnProcessingFinished, (bool), (override));
};

class WellKnownChangePasswordStateTest
    : public testing::Test,
      public testing::WithParamInterface<ResponseDelayParams> {
 public:
  WellKnownChangePasswordStateTest() {
    auto origin = url::Origin::Create(GURL(kOrigin));
    auto site_origin = url::Origin::Create(net::SchemefulSite(origin).GetURL());
    trusted_params_.isolation_info = net::IsolationInfo::Create(
        net::IsolationInfo::RequestType::kOther, site_origin, site_origin,
        net::SiteForCookies());
    state_.FetchNonExistingResource(
        test_shared_loader_factory_.get(), GURL(kOrigin),
        url::Origin::Create(GURL(kOrigin)), trusted_params_);
  }
  // Mocking and sending the response for the non_existing request with status
  // code |status| after a time delay |delay|.
  void RespondeToNonExistingRequest(net::HttpStatusCode status, int delay);
  // Mocking and setting the response for the change_password request with
  // status code |status| after a time delay |delay|.
  void RespondeToChangePasswordRequest(net::HttpStatusCode status, int delay);

  MockWellKnownChangePasswordStateDelegate* delegate() { return &delegate_; }
  WellKnownChangePasswordState* state() { return &state_; }
  network::SharedURLLoaderFactory* test_shared_loader_factory() {
    return test_shared_loader_factory_.get();
  }

  // Wait until all PostTasks are processed.
  void FastForwardPostTasks() {
    task_environment_.FastForwardUntilNoTasksRemain();
  }

  // Fast forward by certain amount of time.
  void FastForwardBy(base::TimeDelta delta) {
    task_environment_.FastForwardBy(delta);
  }

 private:
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  testing::StrictMock<MockWellKnownChangePasswordStateDelegate> delegate_;
  WellKnownChangePasswordState state_{&delegate_};
  network::ResourceRequest::TrustedParams trusted_params_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  scoped_refptr<network::SharedURLLoaderFactory> test_shared_loader_factory_ =
      base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
          &test_url_loader_factory_);
};

void WellKnownChangePasswordStateTest::RespondeToNonExistingRequest(
    net::HttpStatusCode status,
    int delay) {
  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;
  EXPECT_EQ(CreateWellKnownNonExistingResourceURL(GURL(kOrigin)), request.url);
  EXPECT_EQ(network::mojom::CredentialsMode::kOmit, request.credentials_mode);
  EXPECT_EQ(net::LOAD_DISABLE_CACHE, request.load_flags);
  EXPECT_EQ(url::Origin::Create(GURL(kOrigin)), request.request_initiator);
  EXPECT_TRUE(request.trusted_params->EqualsForTesting(trusted_params_));
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(
          [](net::HttpStatusCode status,
             network::TestURLLoaderFactory* factory) {
            factory->SimulateResponseForPendingRequest(
                CreateWellKnownNonExistingResourceURL(GURL(kOrigin)),
                network::URLLoaderCompletionStatus(net::OK),
                network::CreateURLResponseHead(status), "");
          },
          status, &test_url_loader_factory_),
      base::Milliseconds(delay));
}

void WellKnownChangePasswordStateTest::RespondeToChangePasswordRequest(
    net::HttpStatusCode status,
    int delay) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(
          &WellKnownChangePasswordState::SetChangePasswordResponseCode,
          base::Unretained(&state_), status),
      base::Milliseconds(delay));
}

TEST_P(WellKnownChangePasswordStateTest, Support_Ok) {
  ResponseDelayParams params = GetParam();

  EXPECT_CALL(*delegate(), OnProcessingFinished(true));

  RespondeToChangePasswordRequest(net::HTTP_OK, params.change_password_delay);
  RespondeToNonExistingRequest(net::HTTP_NOT_FOUND, params.not_exist_delay);
  FastForwardPostTasks();
}

TEST_P(WellKnownChangePasswordStateTest, Support_PartialContent) {
  ResponseDelayParams params = GetParam();

  EXPECT_CALL(*delegate(), OnProcessingFinished(true));

  RespondeToChangePasswordRequest(net::HTTP_PARTIAL_CONTENT,
                                  params.change_password_delay);
  RespondeToNonExistingRequest(net::HTTP_NOT_FOUND, params.not_exist_delay);
  FastForwardPostTasks();
}

TEST_P(WellKnownChangePasswordStateTest, NoSupport_NotFound) {
  ResponseDelayParams params = GetParam();

  EXPECT_CALL(*delegate(), OnProcessingFinished(false));

  RespondeToChangePasswordRequest(net::HTTP_NOT_FOUND,
                                  params.change_password_delay);
  RespondeToNonExistingRequest(net::HTTP_NOT_FOUND, params.not_exist_delay);
  FastForwardPostTasks();
}

TEST_P(WellKnownChangePasswordStateTest, NoSupport_Ok) {
  ResponseDelayParams params = GetParam();

  EXPECT_CALL(*delegate(), OnProcessingFinished(false));

  RespondeToChangePasswordRequest(net::HTTP_OK, params.change_password_delay);
  RespondeToNonExistingRequest(net::HTTP_OK, params.not_exist_delay);
  FastForwardPostTasks();
}

// Expect no support because the State should not handle redirects.
TEST_P(WellKnownChangePasswordStateTest, NoSupport_Redirect) {
  ResponseDelayParams params = GetParam();

  EXPECT_CALL(*delegate(), OnProcessingFinished(false));

  RespondeToChangePasswordRequest(net::HTTP_PERMANENT_REDIRECT,
                                  params.change_password_delay);
  RespondeToNonExistingRequest(net::HTTP_NOT_FOUND, params.not_exist_delay);
  FastForwardPostTasks();
}

TEST_P(WellKnownChangePasswordStateTest,
       NoAwaitForPrefetchResultIfWellKnownChangePasswordSupported) {
  testing::NiceMock<affiliations::MockAffiliationService>
      mock_affiliation_service;
  EXPECT_CALL(mock_affiliation_service, FetchChangePasswordURL);
  state()->FetchChangePasswordURL(&mock_affiliation_service,
                                  GURL("https://example.com"));

  EXPECT_CALL(*delegate(), OnProcessingFinished(true));

  ResponseDelayParams params = GetParam();
  RespondeToChangePasswordRequest(net::HTTP_OK, params.change_password_delay);
  RespondeToNonExistingRequest(net::HTTP_NOT_FOUND, params.not_exist_delay);

  // FastForwardBy makes sure the prefech timeout is not reached.
  const int64_t ms_to_forward =
      std::max(params.change_password_delay, params.not_exist_delay) + 1;
  FastForwardBy(base::Milliseconds(ms_to_forward));
}

TEST_P(WellKnownChangePasswordStateTest, TimeoutTriggersOnProcessingFinished) {
  testing::NiceMock<affiliations::MockAffiliationService>
      mock_affiliation_service;
  EXPECT_CALL(mock_affiliation_service, FetchChangePasswordURL);
  state()->FetchChangePasswordURL(&mock_affiliation_service,
                                  GURL("https://example.com"));

  ResponseDelayParams params = GetParam();
  RespondeToChangePasswordRequest(net::HTTP_NOT_FOUND,
                                  params.change_password_delay);
  RespondeToNonExistingRequest(net::HTTP_NOT_FOUND, params.not_exist_delay);
  const int64_t ms_to_forward =
      std::max(params.change_password_delay, params.not_exist_delay) + 1;
  FastForwardBy(base::Milliseconds(ms_to_forward));

  EXPECT_CALL(*delegate(), OnProcessingFinished(false));
  FastForwardBy(WellKnownChangePasswordState::kFetchTimeout);
  EXPECT_TRUE(state()->change_password_url_override().is_empty());
}

TEST_P(WellKnownChangePasswordStateTest,
       PrefetchCallbackTriggersOnProcessingFinished) {
  auto mock_fetcher = std::make_unique<affiliations::MockAffiliationFetcher>();
  auto mock_fetcher_factory =
      std::make_unique<affiliations::MockAffiliationFetcherFactory>();
  base::OnceCallback<void(
      affiliations::AffiliationFetcherInterface::FetchResult)>
      fetch_result_callback;
  EXPECT_CALL(*(mock_fetcher.get()), StartRequest)
      .WillOnce(testing::SaveArgByMove<2>(&fetch_result_callback));
  EXPECT_CALL(*(mock_fetcher_factory.get()), CreateInstance)
      .WillOnce(testing::Return(testing::ByMove(std::move(mock_fetcher))));
  scoped_refptr<base::TestMockTimeTaskRunner> background_task_runner =
      base::MakeRefCounted<base::TestMockTimeTaskRunner>();
  auto affiliation_service =
      std::make_unique<affiliations::AffiliationServiceImpl>(
          test_shared_loader_factory(), background_task_runner);

  network::TestNetworkConnectionTracker* network_connection_tracker =
      network::TestNetworkConnectionTracker::GetInstance();
  base::FilePath database_path;
  ASSERT_TRUE(CreateTemporaryFile(&database_path));
  affiliation_service->Init(network_connection_tracker, database_path);
  affiliation_service->SetFetcherFactoryForTesting(
      std::move(mock_fetcher_factory));
  state()->FetchChangePasswordURL(affiliation_service.get(),
                                  GURL("https://example.com"));

  ResponseDelayParams params = GetParam();
  RespondeToChangePasswordRequest(net::HTTP_NOT_FOUND,
                                  params.change_password_delay);
  RespondeToNonExistingRequest(net::HTTP_NOT_FOUND, params.not_exist_delay);
  const int64_t ms_to_forward =
      std::max(params.change_password_delay, params.not_exist_delay) + 1;
  FastForwardBy(base::Milliseconds(ms_to_forward));

  EXPECT_CALL(*delegate(), OnProcessingFinished(false));
  std::move(fetch_result_callback)
      .Run(affiliations::AffiliationFetcherInterface::FetchResult());
  // Unblocks tasks on the main runner that contains the prefetch closure.
  FastForwardBy(base::Milliseconds(0));

  // Destroy the affiliation service and backend.
  affiliation_service->Shutdown();
  background_task_runner->RunUntilIdle();
}

TEST_P(WellKnownChangePasswordStateTest,
       NoDoubleNotifyIfWellKnownChangePasswordSupported) {
  testing::NiceMock<affiliations::MockAffiliationService>
      mock_affiliation_service;
  EXPECT_CALL(mock_affiliation_service, FetchChangePasswordURL);
  state()->FetchChangePasswordURL(&mock_affiliation_service,
                                  GURL("https://example.com"));

  EXPECT_CALL(*delegate(), OnProcessingFinished(true)).Times(1);

  ResponseDelayParams params = GetParam();
  RespondeToChangePasswordRequest(net::HTTP_OK, params.change_password_delay);
  RespondeToNonExistingRequest(net::HTTP_NOT_FOUND, params.not_exist_delay);

  // Forward everything. If it is called twice, it will fail.
  FastForwardPostTasks();
}

TEST_P(WellKnownChangePasswordStateTest,
       PrefetchCallbackFirst_ThenHttpResponses_NoSupport) {
  testing::NiceMock<affiliations::MockAffiliationService>
      mock_affiliation_service;
  affiliations::AffiliationService::ChangePasswordUrlCallback prefetch_callback;
  EXPECT_CALL(mock_affiliation_service, FetchChangePasswordURL)
      .WillOnce([&](const GURL& url,
                    affiliations::AffiliationService::ChangePasswordUrlCallback
                        callback) { prefetch_callback = std::move(callback); });
  state()->FetchChangePasswordURL(&mock_affiliation_service,
                                  GURL("https://example.com"));

  // 1. Prefetch callback runs first.
  // We do NOT expect OnProcessingFinished yet.
  std::move(prefetch_callback)
      .Run(affiliations::AffiliationService::ChangePasswordUrlMatch(
          GURL("https://example.com/change-password")));
  FastForwardBy(base::Milliseconds(0));

  // 2. Now HTTP requests finish (not supported).
  EXPECT_CALL(*delegate(), OnProcessingFinished(false));
  ResponseDelayParams params = GetParam();
  RespondeToChangePasswordRequest(net::HTTP_NOT_FOUND,
                                  params.change_password_delay);
  RespondeToNonExistingRequest(net::HTTP_NOT_FOUND, params.not_exist_delay);
  FastForwardPostTasks();
  EXPECT_EQ(GURL("https://example.com/change-password"),
            state()->change_password_url_override());
}

TEST_P(WellKnownChangePasswordStateTest,
       TimeoutFirst_ThenHttpResponses_NoSupport) {
  testing::NiceMock<affiliations::MockAffiliationService>
      mock_affiliation_service;
  EXPECT_CALL(mock_affiliation_service, FetchChangePasswordURL);
  state()->FetchChangePasswordURL(&mock_affiliation_service,
                                  GURL("https://example.com"));

  // 1. Timeout happens first.
  // We do NOT expect OnProcessingFinished yet.
  FastForwardBy(WellKnownChangePasswordState::kFetchTimeout);

  // 2. Now HTTP requests finish (not supported).
  EXPECT_CALL(*delegate(), OnProcessingFinished(false));
  ResponseDelayParams params = GetParam();
  RespondeToChangePasswordRequest(net::HTTP_NOT_FOUND,
                                  params.change_password_delay);
  RespondeToNonExistingRequest(net::HTTP_NOT_FOUND, params.not_exist_delay);
  FastForwardPostTasks();
}

TEST_P(WellKnownChangePasswordStateTest,
       PrefetchCallbackArrivesLate_AfterWellKnownSupported) {
  testing::NiceMock<affiliations::MockAffiliationService>
      mock_affiliation_service;
  affiliations::AffiliationService::ChangePasswordUrlCallback prefetch_callback;
  EXPECT_CALL(mock_affiliation_service, FetchChangePasswordURL)
      .WillOnce([&](const GURL& url,
                    affiliations::AffiliationService::ChangePasswordUrlCallback
                        callback) { prefetch_callback = std::move(callback); });
  state()->FetchChangePasswordURL(&mock_affiliation_service,
                                  GURL("https://example.com"));

  // 1. HTTP requests finish first and indicate support.
  EXPECT_CALL(*delegate(), OnProcessingFinished(true)).Times(1);
  ResponseDelayParams params = GetParam();
  RespondeToChangePasswordRequest(net::HTTP_OK, params.change_password_delay);
  RespondeToNonExistingRequest(net::HTTP_NOT_FOUND, params.not_exist_delay);
  FastForwardPostTasks();

  // 2. Late prefetch callback arrives.
  // We do NOT expect another OnProcessingFinished call.
  std::move(prefetch_callback)
      .Run(affiliations::AffiliationService::ChangePasswordUrlMatch(
          GURL("https://example.com/change-password")));
  FastForwardPostTasks();
  EXPECT_TRUE(state()->change_password_url_override().is_empty());
}

TEST_P(WellKnownChangePasswordStateTest,
       FetchCallbackStoresPatternedChangePasswordUrlOverride) {
  auto mock_fetcher = std::make_unique<affiliations::MockAffiliationFetcher>();
  auto mock_fetcher_factory =
      std::make_unique<affiliations::MockAffiliationFetcherFactory>();
  base::OnceCallback<void(
      affiliations::AffiliationFetcherInterface::FetchResult)>
      fetch_result_callback;
  EXPECT_CALL(*mock_fetcher, StartRequest)
      .WillOnce(testing::SaveArgByMove<2>(&fetch_result_callback));
  EXPECT_CALL(*mock_fetcher_factory, CreateInstance)
      .WillOnce(testing::Return(testing::ByMove(std::move(mock_fetcher))));
  auto background_task_runner =
      base::MakeRefCounted<base::TestMockTimeTaskRunner>();
  auto affiliation_service =
      std::make_unique<affiliations::AffiliationServiceImpl>(
          test_shared_loader_factory(), background_task_runner);

  network::TestNetworkConnectionTracker* network_connection_tracker =
      network::TestNetworkConnectionTracker::GetInstance();
  base::FilePath database_path;
  ASSERT_TRUE(CreateTemporaryFile(&database_path));
  affiliation_service->Init(network_connection_tracker, database_path);
  affiliation_service->SetFetcherFactoryForTesting(
      std::move(mock_fetcher_factory));
  state()->FetchChangePasswordURL(
      affiliation_service.get(),
      GURL("https://example.com/.well-known/change-password"));

  ResponseDelayParams params = GetParam();
  RespondeToChangePasswordRequest(net::HTTP_NOT_FOUND,
                                  params.change_password_delay);
  RespondeToNonExistingRequest(net::HTTP_NOT_FOUND, params.not_exist_delay);
  const int64_t ms_to_forward =
      std::max(params.change_password_delay, params.not_exist_delay) + 1;
  FastForwardBy(base::Milliseconds(ms_to_forward));

  affiliations::GroupedFacets group;
  group.facets = {
      affiliations::Facet(affiliations::FacetURI::FromPotentiallyInvalidSpec(
          "https://example.com"))};
  affiliations::ChangePasswordPattern pattern;
  pattern.url_pattern_re2 = "^https://example\\.com/.*";
  pattern.change_password_url = GURL("https://example.com/settings/password");
  group.facets.back().change_password_patterns.push_back(pattern);

  affiliations::AffiliationFetcherInterface::ParsedFetchResponse parsed_result;
  parsed_result.groupings.push_back(std::move(group));
  affiliations::AffiliationFetcherInterface::FetchResult fetch_result;
  fetch_result.data = std::move(parsed_result);
  fetch_result.http_status_code = net::HTTP_OK;

  EXPECT_CALL(*delegate(), OnProcessingFinished(false));
  std::move(fetch_result_callback).Run(std::move(fetch_result));
  FastForwardBy(base::Milliseconds(0));
  EXPECT_EQ(GURL("https://example.com/settings/password"),
            state()->change_password_url_override());

  affiliation_service->Shutdown();
  background_task_runner->FastForwardUntilNoTasksRemain();
}

TEST_P(WellKnownChangePasswordStateTest,
       FetchCallbackWithEmptyUrlStopsTimerAndFinishes) {
  testing::NiceMock<affiliations::MockAffiliationService>
      mock_affiliation_service;
  affiliations::AffiliationService::ChangePasswordUrlCallback prefetch_callback;
  EXPECT_CALL(mock_affiliation_service, FetchChangePasswordURL)
      .WillOnce([&](const GURL& url,
                    affiliations::AffiliationService::ChangePasswordUrlCallback
                        callback) { prefetch_callback = std::move(callback); });
  state()->FetchChangePasswordURL(&mock_affiliation_service,
                                  GURL("https://example.com"));

  ResponseDelayParams params = GetParam();
  RespondeToChangePasswordRequest(net::HTTP_NOT_FOUND,
                                  params.change_password_delay);
  RespondeToNonExistingRequest(net::HTTP_NOT_FOUND, params.not_exist_delay);
  const int64_t ms_to_forward =
      std::max(params.change_password_delay, params.not_exist_delay) + 1;
  FastForwardBy(base::Milliseconds(ms_to_forward));

  EXPECT_CALL(*delegate(), OnProcessingFinished(false)).Times(1);
  std::move(prefetch_callback)
      .Run(affiliations::AffiliationService::ChangePasswordUrlMatch(
          GURL(),
          {affiliations::FacetURI::FromCanonicalSpec("https://example.com")},
          {"example.com"}));
  EXPECT_TRUE(state()->change_password_url_override().is_empty());
  testing::Mock::VerifyAndClearExpectations(delegate());

  // Advancing past the fetch timeout must not trigger a duplicate callback.
  EXPECT_CALL(*delegate(), OnProcessingFinished).Times(0);
  FastForwardBy(WellKnownChangePasswordState::kFetchTimeout);
}

constexpr ResponseDelayParams kDelayParams[] = {{0, 1}, {1, 0}};

INSTANTIATE_TEST_SUITE_P(All,
                         WellKnownChangePasswordStateTest,
                         ::testing::ValuesIn(kDelayParams));

}  // namespace password_manager
