// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/browser/remote_suggestions_service.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/field_trial.h"
#include "base/strings/stringprintf.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/types/optional_ref.h"
#include "components/lens/lens_features.h"
#include "components/omnibox/common/omnibox_feature_configs.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/search_engines/search_engines_test_environment.h"
#include "components/search_engines/template_url_service.h"
#include "components/variations/net/variations_http_headers.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "components/variations/variations_ids_provider.h"
#include "net/base/load_flags.h"
#include "net/base/request_priority.h"
#include "net/base/url_util.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "url/gurl.h"

namespace {

using testing::_;
using testing::NiceMock;

void CheckUrl(
    const GURL& url,
    const std::string& expected_base_url,
    const std::vector<std::pair<std::string, std::string>>& expected_params) {
  EXPECT_EQ(url.possibly_invalid_spec().substr(
                0, url.possibly_invalid_spec().find('?')),
            expected_base_url);
  std::vector<std::pair<std::string, std::string>> actual_params;
  for (net::QueryIterator it(url); !it.IsAtEnd(); it.Advance()) {
    actual_params.push_back(
        {std::string(it.GetKey()), std::string(it.GetValue())});
  }
  EXPECT_THAT(actual_params,
              testing::UnorderedElementsAreArray(expected_params));
}

std::unique_ptr<TemplateURL> CreateGoogleTemplateURL(
    const std::string& url = "https://www.google.com/search?q={searchTerms}",
    const std::string& suggestions_url =
        "https://www.google.com/suggest?q={searchTerms}") {
  TemplateURLData data;
  data.SetURL(url);
  data.suggestions_url = suggestions_url;
  return std::make_unique<TemplateURL>(data);
}

class TestObserver : public RemoteSuggestionsService::Observer {
 public:
  explicit TestObserver(RemoteSuggestionsService* service) : service_(service) {
    service_->AddObserver(this);
  }
  TestObserver(const TestObserver&) = delete;
  TestObserver& operator=(const TestObserver&) = delete;
  ~TestObserver() override { service_->RemoveObserver(this); }

  base::UnguessableToken request_id() { return request_id_; }
  GURL url() { return url_; }
  bool response_received() { return response_received_; }
  std::string response_body() { return response_body_; }

  // RemoteSuggestionsService::Observer:
  void OnRequestCreated(const base::UnguessableToken& request_id,
                        const network::ResourceRequest* request) override {
    request_id_ = request_id;
    url_ = request->url;
  }
  void OnRequestStarted(const base::UnguessableToken& request_id,
                        network::SimpleURLLoader* loader,
                        const std::string& request_body) override {
    ASSERT_EQ(request_id_, request_id);
  }
  void OnRequestCompleted(
      const base::UnguessableToken& request_id,
      const int response_code,
      base::optional_ref<std::string> response_body) override {
    ASSERT_EQ(request_id_, request_id);
    response_received_ = true;
    response_body_ = response_body ? *response_body : "";
  }

 private:
  raw_ptr<RemoteSuggestionsService> service_;
  base::UnguessableToken request_id_;
  GURL url_;
  bool response_received_{false};
  std::string response_body_;
};

class MockDelegate : public NiceMock<RemoteSuggestionsService::Delegate> {
 public:
  explicit MockDelegate(RemoteSuggestionsService* service) {
    service->SetDelegate(weak_ptr_factory_.GetWeakPtr());
  }
  ~MockDelegate() override = default;
  MockDelegate(const MockDelegate&) = delete;
  MockDelegate& operator=(const MockDelegate&) = delete;

  // RemoteSuggestionsService::Delegate:
  MOCK_METHOD(
      void,
      OnRequestCompleted,
      (const network::SimpleURLLoader* source,
       const int response_code,
       std::optional<std::string> response_body,
       RemoteSuggestionsService::CompletionCallback completion_callback),
      (override));

  MOCK_METHOD(
      void,
      OnIndexedRequestCompleted,
      (const int request_index,
       const network::SimpleURLLoader* source,
       const int response_code,
       std::optional<std::string> response_body,
       RemoteSuggestionsService::IndexedCompletionCallback completion_callback),
      (override));
};

}  // namespace

class RemoteSuggestionsServiceTest : public testing::Test {
 public:
  RemoteSuggestionsServiceTest() = default;

  scoped_refptr<network::SharedURLLoaderFactory> GetUrlLoaderFactory() {
    return test_url_loader_factory_.GetSafeWeakWrapper();
  }

  void OnRequestCompleted(const network::SimpleURLLoader* source,
                          const int response_code,
                          std::optional<std::string> response_body) {
    response_body_ = std::move(response_body).value_or("");
  }

  TemplateURLService& template_url_service() {
    return *search_engines_test_environment_.template_url_service();
  }

  std::string response_body() { return response_body_; }

 protected:
  base::test::SingleThreadTaskEnvironment task_environment_;
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  network::TestURLLoaderFactory test_url_loader_factory_{
      /*observe_loader_requests=*/true};
  search_engines::SearchEnginesTestEnvironment search_engines_test_environment_;
  std::string response_body_;
};

TEST_F(RemoteSuggestionsServiceTest, AttachCookies_ZeroPrefixSuggest) {
  network::ResourceRequest resource_request;
  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        resource_request = request;
      }));

  RemoteSuggestionsService service(
      /*document_suggestions_service_=*/nullptr,
      /*enterprise_search_aggregator_suggestions_service_*/ nullptr,
      GetUrlLoaderFactory());

  TemplateURLRef::SearchTermsArgs search_terms_args;
  search_terms_args.current_page_url = "https://www.google.com/";
  auto loader = service.StartZeroPrefixSuggestionsRequest(
      RemoteRequestType::kZeroSuggest, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());

  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(net::LOAD_DO_NOT_SAVE_COOKIES, resource_request.load_flags);
  EXPECT_TRUE(resource_request.site_for_cookies.IsEquivalent(
      net::SiteForCookies::FromUrl(resource_request.url)))
      << resource_request.site_for_cookies.ToDebugString();
  const std::string kRequestUrl = "https://www.google.com/complete/s";
  EXPECT_EQ(kRequestUrl,
            resource_request.url.spec().substr(0, kRequestUrl.size()));
}

TEST_F(RemoteSuggestionsServiceTest, AttachCookies_Suggest) {
  network::ResourceRequest resource_request;
  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        resource_request = request;
      }));

  RemoteSuggestionsService service(
      /*document_suggestions_service_=*/nullptr,
      /*enterprise_search_aggregator_suggestions_service_*/ nullptr,
      GetUrlLoaderFactory());

  TemplateURLRef::SearchTermsArgs search_terms_args;
  search_terms_args.current_page_url = "https://www.google.com/";
  auto loader = service.StartSuggestionsRequest(
      RemoteRequestType::kSearch, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());

  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(resource_request.site_for_cookies.IsEquivalent(
      net::SiteForCookies::FromUrl(resource_request.url)))
      << resource_request.site_for_cookies.ToDebugString();
  const std::string kRequestUrl = "https://www.google.com/complete/s";
  EXPECT_EQ(kRequestUrl,
            resource_request.url.spec().substr(0, kRequestUrl.size()));
}

TEST_F(RemoteSuggestionsServiceTest, AttachCookies_DeleteSuggest) {
  network::ResourceRequest resource_request;
  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        resource_request = request;
      }));

  RemoteSuggestionsService service(
      /*document_suggestions_service_=*/nullptr,
      /*enterprise_search_aggregator_suggestions_service_*/ nullptr,
      GetUrlLoaderFactory());
  auto loader = service.StartDeletionRequest(
      "https://google.com/complete/delete",
      /*is_off_the_record=*/false, base::DoNothing());

  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(resource_request.site_for_cookies.IsEquivalent(
      net::SiteForCookies::FromUrl(resource_request.url)))
      << resource_request.site_for_cookies.ToDebugString();
}

TEST_F(RemoteSuggestionsServiceTest, BypassCache) {
  network::ResourceRequest resource_request;
  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        resource_request = request;
      }));

  RemoteSuggestionsService service(
      /*document_suggestions_service_=*/nullptr,
      /*enterprise_search_aggregator_suggestions_service_*/ nullptr,
      GetUrlLoaderFactory());

  TemplateURLRef::SearchTermsArgs search_terms_args;
  search_terms_args.current_page_url = "https://www.google.com/";
  search_terms_args.bypass_cache = true;
  auto loader = service.StartZeroPrefixSuggestionsRequest(
      RemoteRequestType::kZeroSuggest, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());

  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(net::LOAD_DO_NOT_SAVE_COOKIES | net::LOAD_BYPASS_CACHE,
            resource_request.load_flags);
  EXPECT_TRUE(resource_request.site_for_cookies.IsEquivalent(
      net::SiteForCookies::FromUrl(resource_request.url)))
      << resource_request.site_for_cookies.ToDebugString();
  const std::string kRequestUrl = "https://www.google.com/complete/s";
  EXPECT_EQ(kRequestUrl,
            resource_request.url.spec().substr(0, kRequestUrl.size()));
}

TEST_F(RemoteSuggestionsServiceTest, Observer) {
  base::HistogramTester histogram_tester;

  TemplateURLData template_url_data;
  template_url_data.suggestions_url = "https://www.example.com/suggest";
  template_url_service().SetUserSelectedDefaultSearchProvider(
      template_url_service().Add(
          std::make_unique<TemplateURL>(template_url_data)));

  RemoteSuggestionsService service(
      /*document_suggestions_service_=*/nullptr,
      /*enterprise_search_aggregator_suggestions_service_*/ nullptr,
      GetUrlLoaderFactory());
  TestObserver observer(&service);
  auto loader = service.StartZeroPrefixSuggestionsRequest(
      RemoteRequestType::kZeroSuggest, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(),
      TemplateURLRef::SearchTermsArgs(),
      template_url_service().search_terms_data(),
      base::BindOnce(&RemoteSuggestionsServiceTest::OnRequestCompleted,
                     base::Unretained(this)));

  // Verify request histogram was recorded.
  histogram_tester.ExpectTotalCount("Omnibox.SuggestRequestsSent", 1);
  histogram_tester.ExpectBucketCount("Omnibox.SuggestRequestsSent", 3, 1);

  // Verify the observer got notified of request start.
  const std::string kRequestUrl = "https://www.example.com/suggest";
  CheckUrl(observer.url(), kRequestUrl, {});
  ASSERT_FALSE(observer.response_received());

  base::RunLoop().RunUntilIdle();

  // Verify the pending request and resolve it.
  ASSERT_TRUE(test_url_loader_factory_.IsPending(kRequestUrl));
  const std::string kResponseBody = "example response";
  test_url_loader_factory_.AddResponse(kRequestUrl, kResponseBody);

  base::RunLoop().RunUntilIdle();

  // Verify the observer got notified of request completion.
  CheckUrl(observer.url(), kRequestUrl, {});
  ASSERT_TRUE(observer.response_received());
  ASSERT_EQ(observer.response_body(), kResponseBody);

  // Verify the service client got notified of request completion.
  ASSERT_EQ(response_body(), kResponseBody);
}

TEST_F(RemoteSuggestionsServiceTest, ResponseTimeHistograms) {
  base::HistogramTester histogram_tester;

  TemplateURLData template_url_data;
  template_url_data.suggestions_url = "https://www.example.com/suggest";
  template_url_service().SetUserSelectedDefaultSearchProvider(
      template_url_service().Add(
          std::make_unique<TemplateURL>(template_url_data)));

  RemoteSuggestionsService service(
      /*document_suggestions_service_=*/nullptr,
      /*enterprise_search_aggregator_suggestions_service_*/ nullptr,
      GetUrlLoaderFactory());
  TestObserver observer(&service);

  // Add a mock response.
  const std::string kRequestUrl = "https://www.example.com/suggest";
  const std::string kResponseBody = "example response";
  test_url_loader_factory_.AddResponse(kRequestUrl, kResponseBody);

  // Start the request.
  auto loader = service.StartZeroPrefixSuggestionsRequest(
      RemoteRequestType::kZeroSuggest, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(),
      TemplateURLRef::SearchTermsArgs(),
      template_url_service().search_terms_data(),
      base::BindOnce(&RemoteSuggestionsServiceTest::OnRequestCompleted,
                     base::Unretained(this)));

  base::RunLoop().RunUntilIdle();

  // Verify request histogram was recorded.
  histogram_tester.ExpectTotalCount("Omnibox.SuggestRequestsSent", 1);
  histogram_tester.ExpectBucketCount("Omnibox.SuggestRequestsSent", 3, 1);

  // Verify slicing by INVALID_SPEC is not recorded.
  histogram_tester.ExpectTotalCount("Omnibox.SuggestRequestsSent.INVALID_SPEC",
                                    0);

  // Verify response histograms were recorded.
  histogram_tester.ExpectTotalCount(
      "Omnibox.SuggestRequestsSent.HttpResponseCode", 1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SuggestRequestsSent.HttpResponseCode.ZeroSuggest", 1);
  histogram_tester.ExpectTotalCount("Omnibox.SuggestRequestsSent.ResponseTime",
                                    1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SuggestRequestsSent.ResponseTime.ZeroSuggest", 1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SuggestRequestsSent.ResponseTime.Successful", 1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SuggestRequestsSent.ResponseTime.ZeroSuggest.Successful", 1);

  // Verify slicing by INVALID_SPEC is not recorded.
  histogram_tester.ExpectTotalCount(
      "Omnibox.SuggestRequestsSent.ResponseTime.INVALID_SPEC", 0);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SuggestRequestsSent.ResponseTime.INVALID_SPEC.ZeroSuggest."
      "Successful",
      0);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SuggestRequestsSent.HttpResponseCode.INVALID_SPEC", 0);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SuggestRequestsSent.HttpResponseCode.INVALID_SPEC.ZeroSuggest",
      0);

  // Try a new request with a different response code and a page classification.
  test_url_loader_factory_.ClearResponses();
  test_url_loader_factory_.AddResponse(kRequestUrl, kResponseBody,
                                       net::HTTP_NOT_FOUND);
  auto search_terms_args = TemplateURLRef::SearchTermsArgs();
  search_terms_args.page_classification =
      metrics::OmniboxEventProto::CONTEXTUAL_SEARCHBOX;
  loader = service.StartZeroPrefixSuggestionsRequest(
      RemoteRequestType::kZeroSuggest, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(),
      base::BindOnce(&RemoteSuggestionsServiceTest::OnRequestCompleted,
                     base::Unretained(this)));

  base::RunLoop().RunUntilIdle();

  // Verify request histogram was recorded.
  histogram_tester.ExpectTotalCount("Omnibox.SuggestRequestsSent", 2);
  histogram_tester.ExpectBucketCount("Omnibox.SuggestRequestsSent", 3, 2);

  // Verify slicing by page classification is recorded.
  histogram_tester.ExpectBucketCount(
      "Omnibox.SuggestRequestsSent.CONTEXTUAL_SEARCHBOX", 3, 1);

  // Verify response histograms were recorded.
  histogram_tester.ExpectTotalCount(
      "Omnibox.SuggestRequestsSent.HttpResponseCode", 2);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SuggestRequestsSent.HttpResponseCode.ZeroSuggest", 2);
  histogram_tester.ExpectTotalCount("Omnibox.SuggestRequestsSent.ResponseTime",
                                    2);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SuggestRequestsSent.ResponseTime.ZeroSuggest", 2);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SuggestRequestsSent.ResponseTime.Successful", 1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SuggestRequestsSent.ResponseTime.Failed", 1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SuggestRequestsSent.ResponseTime.ZeroSuggest.Successful", 1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SuggestRequestsSent.ResponseTime.ZeroSuggest.Failed", 1);

  // Verify slicing by page classification is recorded.
  histogram_tester.ExpectTotalCount(
      "Omnibox.SuggestRequestsSent.ResponseTime.CONTEXTUAL_SEARCHBOX", 1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SuggestRequestsSent.ResponseTime.CONTEXTUAL_SEARCHBOX."
      "ZeroSuggest."
      "Failed",
      1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SuggestRequestsSent.HttpResponseCode.CONTEXTUAL_SEARCHBOX", 1);
  histogram_tester.ExpectTotalCount(
      "Omnibox.SuggestRequestsSent.HttpResponseCode.CONTEXTUAL_SEARCHBOX."
      "ZeroSuggest",
      1);
}

TEST_F(RemoteSuggestionsServiceTest, Delegate) {
  base::HistogramTester histogram_tester;

  TemplateURLData template_url_data;
  template_url_data.suggestions_url = "https://www.example.com/suggest";
  template_url_service().SetUserSelectedDefaultSearchProvider(
      template_url_service().Add(
          std::make_unique<TemplateURL>(template_url_data)));

  RemoteSuggestionsService service(
      /*document_suggestions_service_=*/nullptr,
      /*enterprise_search_aggregator_suggestions_service_*/ nullptr,
      GetUrlLoaderFactory());

  // Set up a delegate that will be replaced.
  MockDelegate delegate1(&service);
  EXPECT_CALL(delegate1, OnRequestCompleted(_, _, _, _)).Times(0);

  // Set up a delegate that will be deallocated.
  {
    MockDelegate delegate2(&service);
    EXPECT_CALL(delegate2, OnRequestCompleted(_, _, _, _)).Times(0);
  }

  // Set up a delegate that will call the completion callback asynchronously.
  MockDelegate delegate3(&service);
  EXPECT_CALL(delegate3, OnRequestCompleted(_, _, _, _))
      .WillOnce(
          [](const network::SimpleURLLoader* source, const int response_code,
             std::optional<std::string> response_body,
             RemoteSuggestionsService::CompletionCallback completion_callback) {
            base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE,
                base::BindOnce(std::move(completion_callback), source,
                               response_code, std::move(response_body)));
          });

  auto loader = service.StartZeroPrefixSuggestionsRequest(
      RemoteRequestType::kZeroSuggest, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(),
      TemplateURLRef::SearchTermsArgs(),
      template_url_service().search_terms_data(),
      base::BindOnce(&RemoteSuggestionsServiceTest::OnRequestCompleted,
                     base::Unretained(this)));

  base::RunLoop().RunUntilIdle();

  // Verify the pending request and resolve it.
  const std::string kRequestUrl = "https://www.example.com/suggest";
  ASSERT_TRUE(test_url_loader_factory_.IsPending(kRequestUrl));
  const std::string kResponseBody = "example response";
  test_url_loader_factory_.AddResponse(kRequestUrl, kResponseBody);

  base::RunLoop().RunUntilIdle();

  // Verify the service client got notified of request completion.
  ASSERT_EQ(response_body(), kResponseBody);
}

TEST_F(RemoteSuggestionsServiceTest, CrOSOverridenOrAppendedQueryParams) {
  // Set up a non-Google search provider.
  TemplateURLData template_url_data;
  template_url_data.SetURL("https://www.example.com/search?q={searchTerms}");
  template_url_data.suggestions_url =
      "https://www.example.com/suggest?q={searchTerms}";
  TemplateURL template_url(template_url_data);

  TemplateURLRef::SearchTermsArgs search_terms_args(u"query");
  search_terms_args.page_classification =
      metrics::OmniboxEventProto::NTP_REALBOX;

  GURL endpoint_url = RemoteSuggestionsService::EndpointUrl(
      template_url, search_terms_args, SearchTermsData());

  // No additional query params is appended for the realbox entry point.
  CheckUrl(endpoint_url, "https://www.example.com/suggest", {{"q", "query"}});

  // No additional query params is appended for the ChromeOS app_list launcher
  // entry point for non-Google template URL.
  search_terms_args.page_classification =
      metrics::OmniboxEventProto::CHROMEOS_APP_LIST;
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      template_url, search_terms_args, SearchTermsData());
  CheckUrl(endpoint_url, "https://www.example.com/suggest", {{"q", "query"}});

  // Set up a Google search provider.
  auto google_template_url = CreateGoogleTemplateURL();

  // `sclient=` is appended for the ChromeOS app_list launcher entry point for
  // Google template URL.
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"}, {"sclient", "cros-launcher"}});
}

TEST_F(RemoteSuggestionsServiceTest,
       AimInputStateQueryParamsAppendedIfAvailable) {
  // Set up a Google search provider.
  auto google_template_url = CreateGoogleTemplateURL(
      "https://www.google.com/search?q={searchTerms}&client=chrome-compose",
      "https://www.google.com/suggest?q={searchTerms}&client=chrome-compose");

  TemplateURLRef::SearchTermsArgs search_terms_args(u"query");
  search_terms_args.input_state.active_tool =
      omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH;
  search_terms_args.input_state.active_model =
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR;
  GURL url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // `azm` and 'sam' should be getting attached as URL params and the
  // chrome-compose param should not be getting overridden.
  CheckUrl(url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"client", "chrome-compose"},
            {"azm", "1"},
            {"sam", "1"}});

  // When `will_fulfill_in_aim` is false, `shaq=1` should also be appended.
  search_terms_args.input_state.will_fulfill_in_aim = false;
  url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());
  CheckUrl(url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"client", "chrome-compose"},
            {"azm", "1"},
            {"sam", "1"},
            {"shaq", "1"}});
}

TEST_F(RemoteSuggestionsServiceTest, PreviousQueryAppendedIfAvailable) {
  auto google_template_url = CreateGoogleTemplateURL();

  TemplateURLRef::SearchTermsArgs search_terms_args(u"current_query");
  search_terms_args.previous_query = "previous_query_text";

  GURL url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  CheckUrl(url, "https://www.google.com/suggest",
           {{"q", "current_query"}, {"pq", "previous_query_text"}});
}

TEST_F(RemoteSuggestionsServiceTest, SuggestInventoryQueryParamAppended) {
  // Set up a Google search provider.
  auto google_template_url = CreateGoogleTemplateURL(
      "https://www.google.com/search?q={searchTerms}&client=chrome-compose",
      "https://www.google.com/suggest?q={searchTerms}&client=chrome-compose");

  TemplateURLRef::SearchTermsArgs search_terms_args(u"query");
  search_terms_args.suggest_inventory =
      omnibox::SuggestInventory::SUGGEST_INVENTORY_TRAVEL;
  GURL url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // 'azi' should be getting attached as a URL param and the chrome-compose
  // param should not be getting overridden.
  CheckUrl(url, "https://www.google.com/suggest",
           {{"q", "query"}, {"client", "chrome-compose"}, {"azi", "1"}});
}

TEST_F(RemoteSuggestionsServiceTest,
       SuggestInventoryDefaultQueryParamNotAppended) {
  // Set up a Google search provider.
  auto google_template_url = CreateGoogleTemplateURL(
      "https://www.google.com/search?q={searchTerms}&client=chrome-compose",
      "https://www.google.com/suggest?q={searchTerms}&client=chrome-compose");

  TemplateURLRef::SearchTermsArgs search_terms_args(u"query");
  search_terms_args.suggest_inventory =
      omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT;
  GURL url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // 'azi' should not be getting attached since it is default.
  CheckUrl(url, "https://www.google.com/suggest",
           {{"q", "query"}, {"client", "chrome-compose"}});
}

TEST_F(RemoteSuggestionsServiceTest,
       LensOverlaySuggestInputsAppendedQueryParamsForContextualSearchbox) {
  // Set up a Google search provider.
  auto google_template_url = CreateGoogleTemplateURL();

  TemplateURLRef::SearchTermsArgs search_terms_args(u"query");
  search_terms_args.page_classification =
      metrics::OmniboxEventProto::CONTEXTUAL_SEARCHBOX;
  search_terms_args.lens_overlay_suggest_inputs =
      std::make_optional<lens::proto::LensOverlaySuggestInputs>();
  search_terms_args.lens_overlay_suggest_inputs->set_encoded_image_signals(
      "iil");

  GURL endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // No additional query params is appended for empty Lens suggest inputs.
  // iil is not expected to be sent for contextual searchbox requests.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"}, {"client", "chrome-contextual"}, {"gs_ps", "1"}});

  search_terms_args.lens_overlay_suggest_inputs->set_encoded_request_id(
      "vsrid");
  search_terms_args.lens_overlay_suggest_inputs->set_search_session_id(
      "gsessionid");
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // No additional query params are appended for empty Lens suggest inputs
  // because send_gsession_vsrid_for_contextual_suggest is false.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"}, {"client", "chrome-contextual"}, {"gs_ps", "1"}});

  search_terms_args.lens_overlay_suggest_inputs
      ->set_send_gsession_vsrid_for_contextual_suggest(true);
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // Appended gsessionid and vsrids.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"client", "chrome-contextual"},
            {"gs_ps", "1"},
            {"vsrid", "vsrid"},
            {"gsessionid", "gsessionid"}});

  search_terms_args.lens_overlay_suggest_inputs
      ->set_contextual_visual_input_type("vit");
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // Appended vit.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"client", "chrome-contextual"},
            {"gs_ps", "1"},
            {"vit", "vit"},
            {"vsrid", "vsrid"},
            {"gsessionid", "gsessionid"}});
}

TEST_F(RemoteSuggestionsServiceTest,
       LensOverlaySuggestInputsAppendedQueryParamsForLensComposeboxContextual) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      lens::features::kLensAimSuggestions,
      {{lens::features::kLensAimSuggestionsType.name,
        lens::features::kLensAimSuggestionsTypeContextual}});

  // Set up a Google search provider.
  auto google_template_url = CreateGoogleTemplateURL();

  TemplateURLRef::SearchTermsArgs search_terms_args(u"query");
  search_terms_args.page_classification =
      metrics::OmniboxEventProto::LENS_SIDE_PANEL_COMPOSEBOX;
  search_terms_args.lens_overlay_suggest_inputs =
      std::make_optional<lens::proto::LensOverlaySuggestInputs>();
  search_terms_args.lens_overlay_suggest_inputs->set_encoded_image_signals(
      "iil");

  GURL endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // No additional query params is appended for empty Lens suggest inputs.
  // iil is not expected to be sent for contextual searchbox requests.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"}, {"client", "chrome-contextual"}, {"gs_ps", "1"}});

  search_terms_args.lens_overlay_suggest_inputs->set_encoded_request_id(
      "vsrid");
  search_terms_args.lens_overlay_suggest_inputs->set_search_session_id(
      "gsessionid");
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // No additional query params are appended for empty Lens suggest inputs
  // because send_gsession_vsrid_for_contextual_suggest is false.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"}, {"client", "chrome-contextual"}, {"gs_ps", "1"}});

  search_terms_args.lens_overlay_suggest_inputs
      ->set_send_gsession_vsrid_for_contextual_suggest(true);
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // Appended gsessionid and vsrids.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"client", "chrome-contextual"},
            {"gs_ps", "1"},
            {"vsrid", "vsrid"},
            {"gsessionid", "gsessionid"}});

  search_terms_args.lens_overlay_suggest_inputs
      ->set_contextual_visual_input_type("vit");
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // Appended vit.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"client", "chrome-contextual"},
            {"gs_ps", "1"},
            {"vit", "vit"},
            {"vsrid", "vsrid"},
            {"gsessionid", "gsessionid"}});
}

TEST_F(RemoteSuggestionsServiceTest,
       LensOverlaySuggestInputsAppendedQueryParamsForLensComposeboxMultimodal) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      lens::features::kLensAimSuggestions,
      {{lens::features::kLensAimSuggestionsType.name,
        lens::features::kLensAimSuggestionsTypeMultimodal}});

  // Set up a Google search provider.
  auto google_template_url = CreateGoogleTemplateURL();

  TemplateURLRef::SearchTermsArgs search_terms_args(u"query");
  search_terms_args.page_classification =
      metrics::OmniboxEventProto::LENS_SIDE_PANEL_COMPOSEBOX;
  search_terms_args.lens_overlay_suggest_inputs =
      std::make_optional<lens::proto::LensOverlaySuggestInputs>();

  GURL endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // Just the client param is appended.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"}, {"client", "chrome-multimodal"}, {"gs_ps", "1"}});

  search_terms_args.lens_overlay_suggest_inputs->set_encoded_image_signals(
      "iil");

  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // The iil query param is appended.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"client", "chrome-multimodal"},
            {"iil", "iil"},
            {"gs_ps", "1"}});

  search_terms_args.lens_overlay_suggest_inputs->set_encoded_request_id(
      "vsrid");
  search_terms_args.lens_overlay_suggest_inputs->set_search_session_id(
      "gsessionid");
  search_terms_args.lens_overlay_suggest_inputs
      ->set_encoded_visual_search_interaction_log_data("vsint");

  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // No additional query params are appended for empty Lens suggest inputs
  // because send_gsession_vsrid_vit_for_lens_suggest and
  // send_vsint_for_lens_suggest are false.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"client", "chrome-multimodal"},
            {"iil", "iil"},
            {"gs_ps", "1"}});

  search_terms_args.lens_overlay_suggest_inputs
      ->set_send_gsession_vsrid_vit_for_lens_suggest(true);
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // Appended gsessionid and vsrids.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"client", "chrome-multimodal"},
            {"iil", "iil"},
            {"gs_ps", "1"},
            {"vsrid", "vsrid"},
            {"gsessionid", "gsessionid"}});

  search_terms_args.lens_overlay_suggest_inputs
      ->set_contextual_visual_input_type("vit");
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // Appended vit.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"client", "chrome-multimodal"},
            {"iil", "iil"},
            {"gs_ps", "1"},
            {"vit", "vit"},
            {"vsrid", "vsrid"},
            {"gsessionid", "gsessionid"}});

  search_terms_args.lens_overlay_suggest_inputs
      ->set_send_vsint_for_lens_suggest(true);
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // Appended vsint.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"client", "chrome-multimodal"},
            {"iil", "iil"},
            {"vsint", "vsint"},
            {"gs_ps", "1"},
            {"vit", "vit"},
            {"vsrid", "vsrid"},
            {"gsessionid", "gsessionid"}});
}

TEST_F(RemoteSuggestionsServiceTest,
       LensOverlaySuggestInputsAppendedQueryParamsForLensSearchbox) {
  // Set up a Google search provider.
  auto google_template_url = CreateGoogleTemplateURL();

  TemplateURLRef::SearchTermsArgs search_terms_args(u"query");
  search_terms_args.page_classification =
      metrics::OmniboxEventProto::LENS_SIDE_PANEL_SEARCHBOX;
  search_terms_args.lens_overlay_suggest_inputs =
      std::make_optional<lens::proto::LensOverlaySuggestInputs>();

  GURL endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // Just just the client param is appended.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"}, {"client", "chrome-multimodal"}});

  search_terms_args.lens_overlay_suggest_inputs->set_encoded_image_signals(
      "iil");

  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // The iil query param is appended.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"}, {"client", "chrome-multimodal"}, {"iil", "iil"}});

  search_terms_args.lens_overlay_suggest_inputs->set_encoded_request_id(
      "vsrid");
  search_terms_args.lens_overlay_suggest_inputs->set_search_session_id(
      "gsessionid");
  search_terms_args.lens_overlay_suggest_inputs
      ->set_encoded_visual_search_interaction_log_data("vsint");

  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // No additional query params are appended for empty Lens suggest inputs
  // because send_gsession_vsrid_vit_for_lens_suggest and
  // send_vsint_for_lens_suggest are false.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"}, {"client", "chrome-multimodal"}, {"iil", "iil"}});

  search_terms_args.lens_overlay_suggest_inputs
      ->set_send_gsession_vsrid_vit_for_lens_suggest(true);
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // Appended gsessionid and vsrids.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"client", "chrome-multimodal"},
            {"iil", "iil"},
            {"vsrid", "vsrid"},
            {"gsessionid", "gsessionid"}});

  search_terms_args.lens_overlay_suggest_inputs
      ->set_contextual_visual_input_type("vit");
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // Appended vit.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"client", "chrome-multimodal"},
            {"iil", "iil"},
            {"vit", "vit"},
            {"vsrid", "vsrid"},
            {"gsessionid", "gsessionid"}});

  search_terms_args.lens_overlay_suggest_inputs
      ->set_send_vsint_for_lens_suggest(true);
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // Appended vsint.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"client", "chrome-multimodal"},
            {"iil", "iil"},
            {"vsint", "vsint"},
            {"vit", "vit"},
            {"vsrid", "vsrid"},
            {"gsessionid", "gsessionid"}});
}

TEST_F(
    RemoteSuggestionsServiceTest,
    LensOverlaySuggestInputsAppendedQueryParamsForComposeSearchboxIfSignals) {
  // Set up a Google search provider.
  auto google_template_url = CreateGoogleTemplateURL();

  TemplateURLRef::SearchTermsArgs search_terms_args(u"query");
  search_terms_args.page_classification =
      metrics::OmniboxEventProto::NTP_COMPOSEBOX;
  search_terms_args.lens_overlay_suggest_inputs =
      std::make_optional<lens::proto::LensOverlaySuggestInputs>();

  search_terms_args.lens_overlay_suggest_inputs->set_encoded_request_id(
      "vsrid");
  search_terms_args.lens_overlay_suggest_inputs->set_search_session_id(
      "gsessionid");
  GURL endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // No additional query params are appended for empty Lens suggest inputs
  // because send_gsession_vsrid_for_contextual_suggest is false.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"}, {"client", "chrome-contextual"}, {"gs_ps", "1"}});

  search_terms_args.lens_overlay_suggest_inputs
      ->set_send_gsession_vsrid_for_contextual_suggest(true);
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // Appended gsessionid and vsrids.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"client", "chrome-contextual"},
            {"gs_ps", "1"},
            {"vsrid", "vsrid"},
            {"gsessionid", "gsessionid"}});

  search_terms_args.lens_overlay_suggest_inputs
      ->set_contextual_visual_input_type("vit");
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // Appended vit.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"client", "chrome-contextual"},
            {"gs_ps", "1"},
            {"vit", "vit"},
            {"vsrid", "vsrid"},
            {"gsessionid", "gsessionid"}});

  search_terms_args.input_state.image_gen_upload_active = true;
  search_terms_args.input_state.active_tool =
      omnibox::ToolMode::TOOL_MODE_IMAGE_GEN;
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // When image_gen_upload_active is true, client=chrome-contextual is omitted,
  // but vsrid, gsessionid, vit, gs_ps, and azm=7 (IMAGE_GEN_UPLOAD) are sent.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"gs_ps", "1"},
            {"vit", "vit"},
            {"vsrid", "vsrid"},
            {"gsessionid", "gsessionid"},
            {"azm", "7"}});

  search_terms_args.input_state.image_gen_upload_active = false;
  search_terms_args.input_state.active_tool =
      omnibox::ToolMode::TOOL_MODE_CANVAS;
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // When active_tool is TOOL_MODE_CANVAS, client=chrome-contextual is omitted,
  // but vsrid, gsessionid, vit, gs_ps, and azm=2 (CANVAS) are sent.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"gs_ps", "1"},
            {"vit", "vit"},
            {"vsrid", "vsrid"},
            {"gsessionid", "gsessionid"},
            {"azm", "2"}});

  search_terms_args.input_state.active_tool =
      omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH;
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // When active_tool is TOOL_MODE_DEEP_SEARCH, client=chrome-contextual is
  // omitted, but vsrid, gsessionid, vit, gs_ps, and azm=1 (DEEP_SEARCH) are
  // sent.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"gs_ps", "1"},
            {"vit", "vit"},
            {"vsrid", "vsrid"},
            {"gsessionid", "gsessionid"},
            {"azm", "1"}});
}

TEST_F(
    RemoteSuggestionsServiceTest,
    LensOverlaySuggestInputsAppendedQueryParamsForRealboxSearchboxIfSignals) {
  // Set up a Google search provider.
  auto google_template_url = CreateGoogleTemplateURL();

  TemplateURLRef::SearchTermsArgs search_terms_args(u"query");
  search_terms_args.page_classification =
      metrics::OmniboxEventProto::NTP_REALBOX;
  search_terms_args.lens_overlay_suggest_inputs =
      std::make_optional<lens::proto::LensOverlaySuggestInputs>();

  search_terms_args.lens_overlay_suggest_inputs->set_encoded_request_id(
      "vsrid");
  search_terms_args.lens_overlay_suggest_inputs->set_search_session_id(
      "gsessionid");
  GURL endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // No additional query params are appended for empty Lens suggest inputs
  // because send_gsession_vsrid_for_contextual_suggest is false.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"}, {"client", "chrome-contextual"}, {"gs_ps", "1"}});

  search_terms_args.lens_overlay_suggest_inputs
      ->set_send_gsession_vsrid_for_contextual_suggest(true);
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // Appended gsessionid and vsrids.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"client", "chrome-contextual"},
            {"gs_ps", "1"},
            {"vsrid", "vsrid"},
            {"gsessionid", "gsessionid"}});

  search_terms_args.lens_overlay_suggest_inputs
      ->set_contextual_visual_input_type("vit");
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // Appended vit.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"client", "chrome-contextual"},
            {"gs_ps", "1"},
            {"vit", "vit"},
            {"vsrid", "vsrid"},
            {"gsessionid", "gsessionid"}});
}

TEST_F(RemoteSuggestionsServiceTest,
       LensOverlaySuggestInputsAppendedNothingForOtherPageClassifications) {
  // Set up a Google search provider.
  auto google_template_url = CreateGoogleTemplateURL();

  TemplateURLRef::SearchTermsArgs search_terms_args(u"query");
  search_terms_args.page_classification =
      metrics::OmniboxEventProto::NTP_ZPS_PREFETCH;
  search_terms_args.lens_overlay_suggest_inputs =
      std::make_optional<lens::proto::LensOverlaySuggestInputs>();
  search_terms_args.lens_overlay_suggest_inputs->set_encoded_image_signals(
      "iil");
  search_terms_args.lens_overlay_suggest_inputs->set_encoded_request_id(
      "vsrid");
  search_terms_args.lens_overlay_suggest_inputs->set_search_session_id(
      "gsessionid");
  search_terms_args.lens_overlay_suggest_inputs
      ->set_encoded_visual_search_interaction_log_data("vsint");
  search_terms_args.lens_overlay_suggest_inputs
      ->set_contextual_visual_input_type("vit");
  search_terms_args.lens_overlay_suggest_inputs
      ->set_send_gsession_vsrid_for_contextual_suggest(true);
  search_terms_args.lens_overlay_suggest_inputs
      ->set_send_vsint_for_lens_suggest(true);
  search_terms_args.lens_overlay_suggest_inputs
      ->set_send_gsession_vsrid_vit_for_lens_suggest(true);

  GURL endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // Nothing appended.
  CheckUrl(endpoint_url, "https://www.google.com/suggest", {{"q", "query"}});
}

TEST_F(RemoteSuggestionsServiceTest,
       LensOverlaySuggestInputsAppendedNothingForNonGoogleSearch) {
  // Set up a non-Google search provider.
  TemplateURLData template_url_data;
  template_url_data.SetURL("https://www.example.com/search?q={searchTerms}");
  template_url_data.suggestions_url =
      "https://www.example.com/suggest?q={searchTerms}";
  TemplateURL template_url(template_url_data);

  TemplateURLRef::SearchTermsArgs search_terms_args(u"query");
  lens::proto::LensOverlaySuggestInputs lens_overlay_suggest_inputs;
  lens_overlay_suggest_inputs.set_encoded_image_signals("xyz");
  lens_overlay_suggest_inputs.set_encoded_request_id("vsrid");
  lens_overlay_suggest_inputs.set_search_session_id("gsessionid");
  lens_overlay_suggest_inputs.set_encoded_visual_search_interaction_log_data(
      "vsint");
  lens_overlay_suggest_inputs.set_contextual_visual_input_type("vit");
  lens_overlay_suggest_inputs.set_send_gsession_vsrid_for_contextual_suggest(
      true);
  lens_overlay_suggest_inputs.set_send_vsint_for_lens_suggest(true);
  lens_overlay_suggest_inputs.set_send_gsession_vsrid_vit_for_lens_suggest(
      true);
  search_terms_args.lens_overlay_suggest_inputs = lens_overlay_suggest_inputs;

  search_terms_args.page_classification =
      metrics::OmniboxEventProto::NTP_REALBOX;

  GURL endpoint_url = RemoteSuggestionsService::EndpointUrl(
      template_url, search_terms_args, SearchTermsData());

  // No additional query params is appended for the realbox entry point.
  CheckUrl(endpoint_url, "https://www.example.com/suggest", {{"q", "query"}});

  // No additional query params is appended for the multimodal searchbox entry
  // point for non-Google template URL.
  search_terms_args.page_classification =
      metrics::OmniboxEventProto::LENS_SIDE_PANEL_SEARCHBOX;
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      template_url, search_terms_args, SearchTermsData());
  CheckUrl(endpoint_url, "https://www.example.com/suggest", {{"q", "query"}});

  // No additional query params is appended for the non-multimodal searchbox
  // entry point for non-Google template URL.
  search_terms_args.page_classification =
      metrics::OmniboxEventProto::SEARCH_SIDE_PANEL_SEARCHBOX;
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      template_url, search_terms_args, SearchTermsData());
  CheckUrl(endpoint_url, "https://www.example.com/suggest", {{"q", "query"}});

  // No additional query params is appended for the contextual searchbox entry
  // point for non-Google template URL.
  search_terms_args.page_classification =
      metrics::OmniboxEventProto::CONTEXTUAL_SEARCHBOX;
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      template_url, search_terms_args, SearchTermsData());
  CheckUrl(endpoint_url, "https://www.example.com/suggest", {{"q", "query"}});
}

TEST_F(
    RemoteSuggestionsServiceTest,
    LensOverlaySuggestInputsAppendedQueryParamsForContextualSearchboxWithPageTitleAndUrl) {
  // Set up a Google search provider.
  auto google_template_url = CreateGoogleTemplateURL();

  TemplateURLRef::SearchTermsArgs search_terms_args(u"query");
  search_terms_args.page_classification =
      metrics::OmniboxEventProto::CONTEXTUAL_SEARCHBOX;
  search_terms_args.lens_overlay_suggest_inputs =
      std::make_optional<lens::proto::LensOverlaySuggestInputs>();

  search_terms_args.lens_overlay_suggest_inputs->set_send_page_title_and_url(
      true);
  search_terms_args.lens_overlay_suggest_inputs->set_page_title("Page Title");
  search_terms_args.lens_overlay_suggest_inputs->set_page_url(
      "https://page.url");

  GURL endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());

  // Verify pageTitle and url are appended.
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"},
            {"client", "chrome-contextual"},
            {"gs_ps", "1"},
            {"pageTitle", "Page+Title"},
            {"url", "https%3A%2F%2Fpage.url"}});
}

TEST_F(RemoteSuggestionsServiceTest, LensOverlaySuggestPath) {
  const std::string& test_url = base::StringPrintf(
      "https://www.google.com/%s?q={searchTerms}&client=chrome-multimodal",
      TemplateURLService::kLensOverlaySuggestPathPlaceholder);
  auto google_template_url = CreateGoogleTemplateURL(test_url, test_url);

  TemplateURLRef::SearchTermsArgs search_terms_args(u"query");
  search_terms_args.request_source =
      SearchTermsData::RequestSource::LENS_OVERLAY;
  search_terms_args.page_classification =
      metrics::OmniboxEventProto::LENS_SIDE_PANEL_SEARCHBOX;
  SearchTermsData search_terms_data;

  {
    omnibox_feature_configs::ScopedConfigForTesting<
        omnibox_feature_configs::SuggestPathClientConfig>
        scoped_config;
    base::test::ScopedFeatureList features;
    features.InitAndDisableFeature(
        omnibox_feature_configs::SuggestPathClientConfig::
            kUseShortSuggestPathV1);
    scoped_config.Reset();

    GURL url = RemoteSuggestionsService::EndpointUrl(
        *google_template_url, search_terms_args, search_terms_data);
    EXPECT_TRUE(base::EndsWith(url.path(), "search"));
    EXPECT_FALSE(base::EndsWith(url.path(), "s"));
  }

  {
    omnibox_feature_configs::ScopedConfigForTesting<
        omnibox_feature_configs::SuggestPathClientConfig>
        scoped_config;
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeatureWithParameters(
        omnibox_feature_configs::SuggestPathClientConfig::
            kUseShortSuggestPathV1,
        {{"OmniboxSuggestPathClient", ""}});
    scoped_config.Reset();

    GURL url = RemoteSuggestionsService::EndpointUrl(
        *google_template_url, search_terms_args, search_terms_data);
    EXPECT_TRUE(base::EndsWith(url.path(), "s"));
    EXPECT_FALSE(base::EndsWith(url.path(), "search"));
  }

  {
    omnibox_feature_configs::ScopedConfigForTesting<
        omnibox_feature_configs::SuggestPathClientConfig>
        scoped_config;
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeatureWithParameters(
        omnibox_feature_configs::SuggestPathClientConfig::
            kUseShortSuggestPathV1,
        {{"OmniboxSuggestPathClient", "chrome,chrome-multimodal"}});
    scoped_config.Reset();

    GURL url = RemoteSuggestionsService::EndpointUrl(
        *google_template_url, search_terms_args, search_terms_data);
    EXPECT_TRUE(base::EndsWith(url.path(), "s"));
    EXPECT_FALSE(base::EndsWith(url.path(), "search"));
  }

  {
    omnibox_feature_configs::ScopedConfigForTesting<
        omnibox_feature_configs::SuggestPathClientConfig>
        scoped_config;
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeatureWithParameters(
        omnibox_feature_configs::SuggestPathClientConfig::
            kUseShortSuggestPathV1,
        {{"OmniboxSuggestPathClient", "chrome,chrome-omni"}});
    scoped_config.Reset();

    GURL url = RemoteSuggestionsService::EndpointUrl(
        *google_template_url, search_terms_args, search_terms_data);
    EXPECT_TRUE(base::EndsWith(url.path(), "search"));
    EXPECT_FALSE(base::EndsWith(url.path(), "s"));
  }
}

TEST_F(RemoteSuggestionsServiceTest, QueryBuilderStatsQueryParams) {
  // Set up a Google search provider.
  auto google_template_url = CreateGoogleTemplateURL();

  TemplateURLRef::SearchTermsArgs search_terms_args(u"query");

  // By default, input_method is 0, so no qbi parameters are appended.
  GURL endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());
  CheckUrl(endpoint_url, "https://www.google.com/suggest", {{"q", "query"}});

  // When input_method is set, qbi.m and qbi.l are appended.
  search_terms_args.input_method = 11;  // SMART_COMPOSE
  endpoint_url = RemoteSuggestionsService::EndpointUrl(
      *google_template_url, search_terms_args, SearchTermsData());
  CheckUrl(endpoint_url, "https://www.google.com/suggest",
           {{"q", "query"}, {"qbi.m", "11"}, {"qbi.l", "5"}});
}

TEST_F(RemoteSuggestionsServiceTest, StripClientDataHeaderOnNonGoogleRedirect) {
  variations::VariationsIdsProvider::GetInstance()->ForceVariationIdsForTesting(
      {"1"}, {});

  RemoteSuggestionsService service(
      /*document_suggestions_service_=*/nullptr,
      /*enterprise_search_aggregator_suggestions_service_=*/nullptr,
      GetUrlLoaderFactory());

  TemplateURLRef::SearchTermsArgs search_terms_args;
  search_terms_args.current_page_url = "https://www.google.com/";
  auto loader = service.StartSuggestionsRequest(
      RemoteRequestType::kSearch, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());
  base::RunLoop().RunUntilIdle();

  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  auto* pending_request = test_url_loader_factory_.GetPendingRequest(0);
  ASSERT_TRUE(pending_request);
  EXPECT_TRUE(variations::HasVariationsHeader(pending_request->request));

  net::RedirectInfo redirect_info;
  redirect_info.new_url = GURL("https://example.com/");
  pending_request->client->OnReceiveRedirect(
      redirect_info, network::mojom::URLResponseHead::New());
  base::RunLoop().RunUntilIdle();

  const auto& follow_redirects =
      pending_request->test_url_loader->follow_redirect_params();
  ASSERT_EQ(follow_redirects.size(), 1u);
  EXPECT_THAT(follow_redirects[0].headers_update_params.removed_headers,
              testing::Contains(variations::kClientDataHeader));
}

TEST_F(RemoteSuggestionsServiceTest, RequestPriority_DefaultDisabled) {
  base::test::ScopedFeatureList features;
  features.InitAndDisableFeature(omnibox::kOmniboxSuggestRequestPriority);

  RemoteSuggestionsService service(
      /*document_suggestions_service_=*/nullptr,
      /*enterprise_search_aggregator_suggestions_service_=*/nullptr,
      GetUrlLoaderFactory());
  TemplateURLRef::SearchTermsArgs search_terms_args;
  search_terms_args.current_page_url = "https://www.google.com/";

  auto search_loader = service.StartSuggestionsRequest(
      RemoteRequestType::kSearch, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());
  auto warmup_loader = service.StartSuggestionsRequest(
      RemoteRequestType::kSearchWarmup, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());
  auto zps_loader = service.StartZeroPrefixSuggestionsRequest(
      RemoteRequestType::kZeroSuggest, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());
  auto zps_prefetch_loader = service.StartZeroPrefixSuggestionsRequest(
      RemoteRequestType::kZeroSuggestPrefetch, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return test_url_loader_factory_.pending_requests()->size() == 4u;
  }));

  for (int i = 0; i < 4; ++i) {
    EXPECT_EQ(test_url_loader_factory_.GetPendingRequest(i)->request.priority,
              net::IDLE);
  }
}

TEST_F(RemoteSuggestionsServiceTest, RequestPriority_HighestInteractiveOnly) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(omnibox::kOmniboxSuggestRequestPriority);

  RemoteSuggestionsService service(
      /*document_suggestions_service_=*/nullptr,
      /*enterprise_search_aggregator_suggestions_service_=*/nullptr,
      GetUrlLoaderFactory());
  TemplateURLRef::SearchTermsArgs search_terms_args;
  search_terms_args.current_page_url = "https://www.google.com/";

  auto search_loader = service.StartSuggestionsRequest(
      RemoteRequestType::kSearch, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());
  auto warmup_loader = service.StartSuggestionsRequest(
      RemoteRequestType::kSearchWarmup, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());
  auto images_loader = service.StartSuggestionsRequest(
      RemoteRequestType::kImages, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());
  auto zps_loader = service.StartZeroPrefixSuggestionsRequest(
      RemoteRequestType::kZeroSuggest, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());
  auto zps_prefetch_loader = service.StartZeroPrefixSuggestionsRequest(
      RemoteRequestType::kZeroSuggestPrefetch, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());
  auto deletion_loader = service.StartDeletionRequest(
      "https://www.google.com/complete/deleteitems?delq=test",
      /*is_off_the_record=*/false, base::DoNothing());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return test_url_loader_factory_.pending_requests()->size() == 6u;
  }));

  EXPECT_EQ(test_url_loader_factory_.GetPendingRequest(0)->request.priority,
            net::HIGHEST);
  EXPECT_EQ(test_url_loader_factory_.GetPendingRequest(1)->request.priority,
            net::IDLE);
  EXPECT_EQ(test_url_loader_factory_.GetPendingRequest(2)->request.priority,
            net::IDLE);
  EXPECT_EQ(test_url_loader_factory_.GetPendingRequest(3)->request.priority,
            net::HIGHEST);
  EXPECT_EQ(test_url_loader_factory_.GetPendingRequest(4)->request.priority,
            net::IDLE);
  EXPECT_EQ(test_url_loader_factory_.GetPendingRequest(5)->request.priority,
            net::IDLE);
}

TEST_F(RemoteSuggestionsServiceTest, RequestPriority_ExplicitAndInvalidParams) {
  RemoteSuggestionsService service(
      /*document_suggestions_service_=*/nullptr,
      /*enterprise_search_aggregator_suggestions_service_=*/nullptr,
      GetUrlLoaderFactory());
  TemplateURLRef::SearchTermsArgs search_terms_args;
  search_terms_args.current_page_url = "https://www.google.com/";

  for (const std::string& param_value : {"highest", "invalid"}) {
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeatureWithParameters(
        omnibox::kOmniboxSuggestRequestPriority,
        {{omnibox::kOmniboxSuggestRequestPriorityLevel.name, param_value}});

    test_url_loader_factory_.pending_requests()->clear();
    auto loader = service.StartSuggestionsRequest(
        RemoteRequestType::kSearch, /*is_off_the_record=*/false,
        template_url_service().GetDefaultSearchProvider(), search_terms_args,
        template_url_service().search_terms_data(), base::DoNothing());
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return test_url_loader_factory_.pending_requests()->size() == 1u;
    }));
    EXPECT_EQ(test_url_loader_factory_.GetPendingRequest(0)->request.priority,
              net::HIGHEST);
  }
}

TEST_F(RemoteSuggestionsServiceTest, RequestPriority_MediumInteractiveOnly) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeatureWithParameters(
      omnibox::kOmniboxSuggestRequestPriority,
      {{omnibox::kOmniboxSuggestRequestPriorityLevel.name, "medium"}});

  RemoteSuggestionsService service(
      /*document_suggestions_service_=*/nullptr,
      /*enterprise_search_aggregator_suggestions_service_=*/nullptr,
      GetUrlLoaderFactory());
  TemplateURLRef::SearchTermsArgs search_terms_args;
  search_terms_args.current_page_url = "https://www.google.com/";

  auto search_loader = service.StartSuggestionsRequest(
      RemoteRequestType::kSearch, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());
  auto warmup_loader = service.StartSuggestionsRequest(
      RemoteRequestType::kSearchWarmup, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());
  auto images_loader = service.StartSuggestionsRequest(
      RemoteRequestType::kImages, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());
  auto zps_loader = service.StartZeroPrefixSuggestionsRequest(
      RemoteRequestType::kZeroSuggest, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());
  auto zps_prefetch_loader = service.StartZeroPrefixSuggestionsRequest(
      RemoteRequestType::kZeroSuggestPrefetch, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return test_url_loader_factory_.pending_requests()->size() == 5u;
  }));

  EXPECT_EQ(test_url_loader_factory_.GetPendingRequest(0)->request.priority,
            net::MEDIUM);
  EXPECT_EQ(test_url_loader_factory_.GetPendingRequest(1)->request.priority,
            net::IDLE);
  EXPECT_EQ(test_url_loader_factory_.GetPendingRequest(2)->request.priority,
            net::IDLE);
  EXPECT_EQ(test_url_loader_factory_.GetPendingRequest(3)->request.priority,
            net::MEDIUM);
  EXPECT_EQ(test_url_loader_factory_.GetPendingRequest(4)->request.priority,
            net::IDLE);
}

TEST_F(RemoteSuggestionsServiceTest,
       RequestPriority_NonInteractiveDoesNotActivateTrial) {
  base::test::ScopedFeatureList scoped_field_trial_list;
  scoped_field_trial_list.InitWithEmptyFeatureAndFieldTrialLists();

  constexpr char kTrialName[] = "OmniboxSuggestRequestPriorityTestTrial";
  base::FieldTrial* trial =
      base::FieldTrialList::CreateFieldTrial(kTrialName, "Enabled");
  ASSERT_TRUE(trial);
  auto feature_list = std::make_unique<base::FeatureList>();
  feature_list->RegisterFieldTrialOverride(
      omnibox::kOmniboxSuggestRequestPriority.name,
      base::FeatureList::OVERRIDE_ENABLE_FEATURE, trial);
  base::test::ScopedFeatureList features;
  features.InitWithFeatureList(std::move(feature_list));
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(kTrialName));

  RemoteSuggestionsService service(
      /*document_suggestions_service_=*/nullptr,
      /*enterprise_search_aggregator_suggestions_service_=*/nullptr,
      GetUrlLoaderFactory());
  TemplateURLRef::SearchTermsArgs search_terms_args;
  search_terms_args.current_page_url = "https://www.google.com/";

  auto warmup_loader = service.StartSuggestionsRequest(
      RemoteRequestType::kSearchWarmup, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());
  auto images_loader = service.StartSuggestionsRequest(
      RemoteRequestType::kImages, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());
  auto zps_prefetch_loader = service.StartZeroPrefixSuggestionsRequest(
      RemoteRequestType::kZeroSuggestPrefetch, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return test_url_loader_factory_.pending_requests()->size() == 3u;
  }));

  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(kTrialName));

  auto search_loader = service.StartSuggestionsRequest(
      RemoteRequestType::kSearch, /*is_off_the_record=*/false,
      template_url_service().GetDefaultSearchProvider(), search_terms_args,
      template_url_service().search_terms_data(), base::DoNothing());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return test_url_loader_factory_.pending_requests()->size() == 4u;
  }));

  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(kTrialName));
}
