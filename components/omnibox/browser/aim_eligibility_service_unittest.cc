// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/browser/aim_eligibility_service.h"

#include <memory>
#include <string>
#include <utility>

#include "base/base64.h"
#include "base/i18n/language_tag.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/host_override.h"
#include "components/country_codes/country_codes.h"
#include "components/google/core/common/search_host_override.h"
#include "components/omnibox/browser/aim_eligibility_service_features.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#include "components/omnibox/common/input_state.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/search/search.h"
#include "components/search_engines/search_engines_test_environment.h"
#include "components/search_engines/template_url_service.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/variations/pref_names.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/base/load_flags.h"
#include "net/base/url_util.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/aim_eligibility_client_request.pb.h"
#include "third_party/omnibox_proto/aim_eligibility_response.pb.h"
#include "third_party/omnibox_proto/input_type.pb.h"
#include "third_party/omnibox_proto/input_type_config.pb.h"
#include "third_party/omnibox_proto/input_type_rule.pb.h"
#include "third_party/omnibox_proto/model_config.pb.h"
#include "third_party/omnibox_proto/model_mode.pb.h"
#include "third_party/omnibox_proto/rule_set.pb.h"
#include "third_party/omnibox_proto/searchbox_config.pb.h"
#include "third_party/omnibox_proto/tool_config.pb.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"
#include "url/gurl.h"

using testing::ReturnRef;

namespace content {
class WebContents;
}  // namespace content

class AimEligibilityServiceFriend {
 public:
  static void UpdateMostRecentResponse(
      AimEligibilityService* service,
      const omnibox::AimEligibilityResponse& response) {
    service->UpdateMostRecentResponse(
        response, AimEligibilityService::EligibilityResponseSource::kUser,
        AimEligibilityService::AuthenticationMethod::kNone);
  }
};

namespace {
// A mock AimEligibilityService that provides a mock response for member
// functions to use.
class MockAimEligibilityServiceForInterception : public AimEligibilityService {
 public:
  MockAimEligibilityServiceForInterception(
      PrefService& pref_service,
      TemplateURLService* template_url_service,
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      Configuration configuration = {},
      signin::IdentityManager* identity_manager = nullptr)
      : AimEligibilityService(pref_service,
                              template_url_service,
                              std::move(url_loader_factory),
                              identity_manager,
                              base::i18n::GetKnownLanguageTag("en-US"),
                              std::move(configuration)) {
    ON_CALL(*this, GetLocaleImpl())
        .WillByDefault(
            testing::Return(base::i18n::GetKnownLanguageTag("en-US")));
  }
  ~MockAimEligibilityServiceForInterception() override = default;

  MOCK_METHOD(base::i18n::LanguageTag, GetLocaleImpl, (), (const, override));

  variations::VariationsService* GetVariationsService() const override {
    return nullptr;
  }

  void SetAimEligibilityResponse(omnibox::AimEligibilityResponse response) {
    AimEligibilityServiceFriend::UpdateMostRecentResponse(this, response);
  }
};

omnibox::AimEligibilityResponse::QueryParam CreateQueryParam(
    const std::string& key,
    const std::string& value) {
  omnibox::AimEligibilityResponse::QueryParam param;
  param.set_key(key);
  param.set_value(value);
  return param;
}

constexpr char kResponsePrefName[] =
    "aim_eligibility_service.aim_eligibility_response";
constexpr char kManualOverridePrefName[] =
    "aim_eligibility_service.aim_eligibility_manual_override";
constexpr char kManualOverrideTimestampPrefName[] =
    "aim_eligibility_service.aim_eligibility_manual_override_timestamp";

std::string EncodeResponse(const omnibox::AimEligibilityResponse& response) {
  std::string response_string;
  response.SerializeToString(&response_string);
  return base::Base64Encode(response_string);
}

AimEligibilityService::Configuration OffTheRecordConfiguration() {
  AimEligibilityService::Configuration configuration;
  configuration.is_off_the_record = true;
  return configuration;
}

// Returns an off-the-record overlay of `regular_prefs`, as Incognito uses.
std::unique_ptr<PrefService> CreateIncognitoPrefs(
    sync_preferences::TestingPrefServiceSyncable& regular_prefs) {
  return regular_prefs.CreateIncognitoPrefService(
      /*incognito_extension_pref_store=*/nullptr,
      /*persistent_pref_names=*/{});
}

}  // namespace

class AimEligibilityServiceTest : public testing::Test {
 public:
  explicit AimEligibilityServiceTest() {}

  void SetUp() override {
    AimEligibilityService::RegisterProfilePrefs(
        search_engines_test_environment_.pref_service().registry());
    CreateService();
  }

  void CreateService(
      const AimEligibilityService::Configuration& configuration = {},
      signin::IdentityManager* identity_manager = nullptr) {
    aim_eligibility_service_ =
        std::make_unique<MockAimEligibilityServiceForInterception>(
            search_engines_test_environment_.pref_service(),
            search_engines_test_environment_.template_url_service(),
            test_url_loader_factory_.GetSafeWeakWrapper(), configuration,
            identity_manager);
  }

  void TearDown() override { aim_eligibility_service_ = nullptr; }

 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  search_engines::SearchEnginesTestEnvironment search_engines_test_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  signin::IdentityTestEnvironment identity_test_env_{&test_url_loader_factory_};
  std::unique_ptr<MockAimEligibilityServiceForInterception>
      aim_eligibility_service_;
};

TEST_F(AimEligibilityServiceTest, UrlInterceptRules_Match) {
  omnibox::AimEligibilityResponse response;
  omnibox::AimEligibilityResponse::AimDetectionUrlRule rule;

  rule.mutable_required_params()->Add(CreateQueryParam("a", "1"));
  rule.mutable_required_params()->Add(CreateQueryParam("b", "2"));
  response.mutable_aim_detection_url_rule()->Add(std::move(rule));

  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));

  GURL url("https://google.com?a=1&b=2");

  EXPECT_TRUE(aim_eligibility_service_->HasAimUrlParams(url));
}

TEST_F(AimEligibilityServiceTest, UrlInterceptRules_MissingParam) {
  omnibox::AimEligibilityResponse response;
  omnibox::AimEligibilityResponse::AimDetectionUrlRule rule;

  rule.mutable_required_params()->Add(CreateQueryParam("a", "1"));
  rule.mutable_required_params()->Add(CreateQueryParam("b", "2"));
  response.mutable_aim_detection_url_rule()->Add(std::move(rule));

  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));

  GURL url("https://google.com?a=1");

  EXPECT_FALSE(aim_eligibility_service_->HasAimUrlParams(url));
}

TEST_F(AimEligibilityServiceTest, UrlInterceptRules_NoParams) {
  omnibox::AimEligibilityResponse response;
  omnibox::AimEligibilityResponse::AimDetectionUrlRule rule;

  rule.mutable_required_params()->Add(CreateQueryParam("a", "1"));
  rule.mutable_required_params()->Add(CreateQueryParam("b", "2"));
  response.mutable_aim_detection_url_rule()->Add(std::move(rule));

  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));

  GURL url("https://google.com");

  EXPECT_FALSE(aim_eligibility_service_->HasAimUrlParams(url));
}

TEST_F(AimEligibilityServiceTest, UrlInterceptRules_MultipleRules) {
  omnibox::AimEligibilityResponse response;

  omnibox::AimEligibilityResponse::AimDetectionUrlRule rule1;
  rule1.mutable_required_params()->Add(CreateQueryParam("a", "1"));
  rule1.mutable_required_params()->Add(CreateQueryParam("b", "2"));
  response.mutable_aim_detection_url_rule()->Add(std::move(rule1));

  omnibox::AimEligibilityResponse::AimDetectionUrlRule rule2;
  rule2.mutable_required_params()->Add(CreateQueryParam("c", "1"));
  response.mutable_aim_detection_url_rule()->Add(std::move(rule2));

  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));

  GURL url("https://google.com?c=1");

  EXPECT_TRUE(aim_eligibility_service_->HasAimUrlParams(url));
}

TEST_F(AimEligibilityServiceTest, UrlInterceptRules_NoRules) {
  omnibox::AimEligibilityResponse response;
  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));

  GURL url("https://google.com?c=1");

  EXPECT_FALSE(aim_eligibility_service_->HasAimUrlParams(url));
}

TEST_F(AimEligibilityServiceTest, IsAimUrl) {
  omnibox::AimEligibilityResponse response;

  omnibox::AimEligibilityResponse::AimDetectionUrlRule rule;
  rule.mutable_required_params()->Add(CreateQueryParam("a", "1"));
  rule.mutable_required_params()->Add(CreateQueryParam("b", "2"));
  response.mutable_aim_detection_url_rule()->Add(std::move(rule));

  response.mutable_interception_allowed_hosts()->Add("google.com");
  response.mutable_interception_allowed_hosts()->Add("example.com");

  response.mutable_interception_allowed_paths()->Add("/search");
  response.mutable_interception_allowed_paths()->Add("/search_dev");

  // Add a "no cobrowse" param to make sure this IsAimUrl is not affected by it.
  response.mutable_no_cobrowse_params()->Add(CreateQueryParam("ncb", "1"));

  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));

  // Matches all criteria
  EXPECT_TRUE(aim_eligibility_service_->IsAimUrl(
      GURL("https://google.com/search?a=1&b=2"), std::nullopt));

  // Matches all criteria, second host and path
  EXPECT_TRUE(aim_eligibility_service_->IsAimUrl(
      GURL("https://example.com/search_dev?a=1&b=2"), std::nullopt));

  // Missing param
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(
      GURL("https://google.com/search?a=1"), std::nullopt));

  // Invalid host
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(
      GURL("https://host.google.com/search?a=1&b=2"), std::nullopt));

  // Invalid path
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(
      GURL("https://google.com/feature?a=1&b=2"), std::nullopt));

  // Check that the host override works correctly with and without ports
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(
      GURL("https://goo.gl/feature?a=1&b=2"),
      contextual_tasks::HostOverride::FromString("goo.gl")));
  EXPECT_TRUE(aim_eligibility_service_->IsAimUrl(
      GURL("https://goo.gl/search?a=1&b=2"),
      contextual_tasks::HostOverride::FromString("goo.gl")));
  EXPECT_TRUE(aim_eligibility_service_->IsAimUrl(
      GURL("https://goo.gl:8888/search?a=1&b=2"),
      contextual_tasks::HostOverride::FromString("goo.gl:8888")));
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(
      GURL("https://goo.gl:9999/search?a=1&b=2"),
      contextual_tasks::HostOverride::FromString("goo.gl:8888")));
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(
      GURL("https://goo.gl/search?a=1&b=2"),
      contextual_tasks::HostOverride::FromString("goo.gl:8888")));

  // g.ai and www.g.ai are recognized as AIM URLs without requiring query
  // params or specific paths, only over HTTPS.
  EXPECT_TRUE(
      aim_eligibility_service_->IsAimUrl(GURL("https://g.ai/"), std::nullopt));
  EXPECT_TRUE(aim_eligibility_service_->IsAimUrl(GURL("https://www.g.ai/"),
                                                 std::nullopt));
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(GURL("http://g.ai/path"),
                                                  std::nullopt));
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(GURL("http://www.g.ai/path"),
                                                  std::nullopt));
  EXPECT_FALSE(
      aim_eligibility_service_->IsAimUrl(GURL("chrome://g.ai/"), std::nullopt));
  EXPECT_FALSE(
      aim_eligibility_service_->IsAimUrl(GURL("file://g.ai/"), std::nullopt));
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(
      GURL("chrome://google.com/search?a=1&b=2"), std::nullopt));
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(GURL(), std::nullopt));
}

TEST_F(AimEligibilityServiceTest, IsAimHost_HostOverrideWithPort) {
  contextual_tasks::HostOverride override_with_port{"localhost.corp.google.com",
                                                    8888};
  EXPECT_TRUE(aim_eligibility_service_->IsAimHost(
      GURL("https://localhost.corp.google.com:8888/search"),
      override_with_port));
  EXPECT_FALSE(aim_eligibility_service_->IsAimHost(
      GURL("https://localhost.corp.google.com:9999/search"),
      override_with_port));
  EXPECT_FALSE(aim_eligibility_service_->IsAimHost(
      GURL("https://localhost.corp.google.com/search"), override_with_port));

  contextual_tasks::HostOverride override_no_port{"localhost.corp.google.com",
                                                  std::nullopt};
  EXPECT_TRUE(aim_eligibility_service_->IsAimHost(
      GURL("https://localhost.corp.google.com/search"), override_no_port));
  EXPECT_FALSE(aim_eligibility_service_->IsAimHost(
      GURL("https://localhost.corp.google.com:8888/search"), override_no_port));
}

// Checks that the Google search host override is an AIM host only while the
// override is on.
TEST_F(AimEligibilityServiceTest, IsAimHost_GoogleSearchHostOverride) {
  omnibox::AimEligibilityResponse response;
  omnibox::AimEligibilityResponse::AimDetectionUrlRule rule;
  rule.mutable_required_params()->Add(CreateQueryParam("udm", "50"));
  response.mutable_aim_detection_url_rule()->Add(std::move(rule));
  response.mutable_interception_allowed_hosts()->Add("www.google.com");
  response.mutable_interception_allowed_paths()->Add("/search");
  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));

  const GURL aim_url("https://alt.google.com/search?udm=50");
  EXPECT_FALSE(aim_eligibility_service_->IsAimHost(aim_url, std::nullopt));
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(aim_url, std::nullopt));

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      google_util::kGoogleSearchHostOverride,
      {{google_util::kGoogleSearchHostOverrideHostname.name,
        "alt.google.com"}});
  EXPECT_TRUE(aim_eligibility_service_->IsAimHost(aim_url, std::nullopt));
  EXPECT_TRUE(aim_eligibility_service_->IsAimUrl(aim_url, std::nullopt));
  // The path and params rules still apply on the override host.
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(
      GURL("https://alt.google.com/search?udm=1"), std::nullopt));
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(
      GURL("https://alt.google.com/other?udm=50"), std::nullopt));
  // Other hosts are unaffected.
  EXPECT_FALSE(aim_eligibility_service_->IsAimHost(
      GURL("https://other.google.com/search?udm=50"), std::nullopt));

  // The override host is rejected when the server allowlist is empty.
  omnibox::AimEligibilityResponse empty_hosts_response;
  omnibox::AimEligibilityResponse::AimDetectionUrlRule empty_hosts_rule;
  empty_hosts_rule.mutable_required_params()->Add(
      CreateQueryParam("udm", "50"));
  empty_hosts_response.mutable_aim_detection_url_rule()->Add(
      std::move(empty_hosts_rule));
  empty_hosts_response.mutable_interception_allowed_paths()->Add("/search");
  aim_eligibility_service_->SetAimEligibilityResponse(
      std::move(empty_hosts_response));
  EXPECT_FALSE(aim_eligibility_service_->IsAimHost(aim_url, std::nullopt));
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(aim_url, std::nullopt));

  // The override host is rejected when the server allowlist omits
  // www.google.com.
  omnibox::AimEligibilityResponse other_host_response;
  omnibox::AimEligibilityResponse::AimDetectionUrlRule other_host_rule;
  other_host_rule.mutable_required_params()->Add(CreateQueryParam("udm", "50"));
  other_host_response.mutable_aim_detection_url_rule()->Add(
      std::move(other_host_rule));
  other_host_response.mutable_interception_allowed_hosts()->Add(
      "other.google.com");
  other_host_response.mutable_interception_allowed_paths()->Add("/search");
  aim_eligibility_service_->SetAimEligibilityResponse(
      std::move(other_host_response));
  EXPECT_FALSE(aim_eligibility_service_->IsAimHost(aim_url, std::nullopt));
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(aim_url, std::nullopt));
}

TEST_F(AimEligibilityServiceTest, IsAimUrl_HostWildcard) {
  omnibox::AimEligibilityResponse response;

  omnibox::AimEligibilityResponse::AimDetectionUrlRule rule;
  rule.mutable_required_params()->Add(CreateQueryParam("a", "1"));
  rule.mutable_required_params()->Add(CreateQueryParam("b", "2"));
  response.mutable_aim_detection_url_rule()->Add(std::move(rule));

  response.mutable_interception_allowed_hosts()->Add("google.com");
  response.mutable_interception_allowed_hosts()->Add("*.google.com");

  response.mutable_interception_allowed_paths()->Add("/search");

  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));

  // No subdomain for wildcard
  EXPECT_TRUE(aim_eligibility_service_->IsAimUrl(
      GURL("https://google.com/search?a=1&b=2"), std::nullopt));

  // Valid subdomain
  EXPECT_TRUE(aim_eligibility_service_->IsAimUrl(
      GURL("https://prod.google.com/search?a=1&b=2"), std::nullopt));

  // Invalid host
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(
      GURL("https://google.example.com/search?a=1&b=2"), std::nullopt));
}

TEST_F(AimEligibilityServiceTest, IsAimUrl_SecurityNearDomains) {
  omnibox::AimEligibilityResponse response;

  omnibox::AimEligibilityResponse::AimDetectionUrlRule rule;
  rule.mutable_required_params()->Add(CreateQueryParam("udm", "50"));
  response.mutable_aim_detection_url_rule()->Add(std::move(rule));

  response.mutable_interception_allowed_hosts()->Add("www.google.com");
  response.mutable_interception_allowed_hosts()->Add("google.com");

  response.mutable_interception_allowed_paths()->Add("/search");

  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));

  // Legitimate domains match.
  EXPECT_TRUE(aim_eligibility_service_->IsAimUrl(
      GURL("https://www.google.com/search?udm=50"), std::nullopt));
  EXPECT_TRUE(aim_eligibility_service_->IsAimUrl(
      GURL("https://google.com/search?udm=50"), std::nullopt));
  EXPECT_TRUE(aim_eligibility_service_->IsAimUrl(
      GURL("https://WWW.GOOGLE.COM/search?udm=50"), std::nullopt));

  // Attacker-controlled near-domains and similar strings MUST NOT match.
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(
      GURL("https://www0google.com/search?udm=50"), std::nullopt));
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(
      GURL("https://wwwagoogle.com/search?udm=50"), std::nullopt));
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(
      GURL("https://www-google.com/search?udm=50"), std::nullopt));
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(
      GURL("https://google0com/search?udm=50"), std::nullopt));
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(
      GURL("https://googleicom/search?udm=50"), std::nullopt));
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(
      GURL("https://fakegoogle.com/search?udm=50"), std::nullopt));
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(
      GURL("https://google.com.evil.com/search?udm=50"), std::nullopt));
  EXPECT_FALSE(aim_eligibility_service_->IsAimUrl(
      GURL("https://notgoogle.com/search?udm=50"), std::nullopt));
}

TEST_F(AimEligibilityServiceTest, HasNoCobrowseParams_ExactMatch) {
  omnibox::AimEligibilityResponse response;
  response.mutable_no_cobrowse_params()->Add(CreateQueryParam("ncb", "1"));

  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));

  GURL url("https://google.com?ncb=1");

  EXPECT_TRUE(aim_eligibility_service_->HasNoCobrowseParams(url));
}

// Checking for no-cobrowse params should be a "contains" check rather than an
// exact match.
TEST_F(AimEligibilityServiceTest, HasNoCobrowseParams_Contains) {
  omnibox::AimEligibilityResponse response;
  response.mutable_no_cobrowse_params()->Add(
      CreateQueryParam("deb", "nocobrowse1"));

  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));

  GURL url("https://google.com?deb=debug0nocobrowse1other0");

  EXPECT_TRUE(aim_eligibility_service_->HasNoCobrowseParams(url));
}

// Check `false` is returned if the params aren't present.
TEST_F(AimEligibilityServiceTest, HasNoCobrowseParams_None) {
  omnibox::AimEligibilityResponse response;
  response.mutable_no_cobrowse_params()->Add(
      CreateQueryParam("deb", "nocobrowse1"));

  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));

  GURL url("https://google.com?deb=0");

  EXPECT_FALSE(aim_eligibility_service_->HasNoCobrowseParams(url));
}

TEST_F(AimEligibilityServiceTest, ClientLocaleParam) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kAimServerEligibilityIncludeClientLocale,
      {{"mode", "get_with_locale"}});

  // Set the locale.
  EXPECT_CALL(*aim_eligibility_service_, GetLocaleImpl())
      .WillRepeatedly(
          testing::Return(base::i18n::GetKnownLanguageTag("es-419")));

  // Trigger the request.
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();

  // Verify that the request URL contains the client_locale query param.
  const network::ResourceRequest* request =
      &test_url_loader_factory_.GetPendingRequest(0)->request;
  EXPECT_TRUE(request);
  std::string value;
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(request->url, "client_locale", &value));
  EXPECT_EQ(value, "es-419");
}

TEST_F(AimEligibilityServiceTest, ClientCountryParam_Enabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      omnibox::kAimServerEligibilityIncludeClientCountry);

  // Trigger the request.
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();

  // Verify that the request URL contains the client_country query param falling
  // back to country_codes.
  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;
  std::string value;
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(request.url, "client_country", &value));
  std::string expected_country{
      country_codes::GetCurrentCountryID().CountryCode()};
  // Check if this environment has a CountryCode() defined as "zz", since that
  // country code should be capitalized. All other country codes are lowercase.
  if (base::EqualsCaseInsensitiveASCII(expected_country, "zz")) {
    EXPECT_EQ(value, "ZZ");
  } else {
    EXPECT_EQ(value, base::ToLowerASCII(expected_country));
  }
}

TEST_F(AimEligibilityServiceTest, ClientCountryParam_Disabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      omnibox::kAimServerEligibilityIncludeClientCountry);

  // Trigger the request.
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();

  // Verify that the request URL does NOT contain the client_country query
  // param.
  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;
  std::string value;
  EXPECT_FALSE(
      net::GetValueForKeyInQuery(request.url, "client_country", &value));
}

TEST_F(AimEligibilityServiceTest, UdmParamAppended) {
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();

  const network::ResourceRequest* request =
      &test_url_loader_factory_.GetPendingRequest(0)->request;
  EXPECT_TRUE(request);
  std::string value;
  EXPECT_TRUE(net::GetValueForKeyInQuery(request->url, "udm", &value));
  EXPECT_EQ(value, "50");
}

TEST_F(AimEligibilityServiceTest, RequestMode_Disabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      omnibox::kAimServerEligibilityIncludeClientLocale);

  EXPECT_EQ(AimEligibilityService::GetServerEligibilityRequestMode(),
            AimEligibilityService::ServerEligibilityRequestMode::kLegacyGet);

  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();

  const network::ResourceRequest* request =
      &test_url_loader_factory_.GetPendingRequest(0)->request;
  EXPECT_TRUE(request);
  EXPECT_EQ(request->method, "GET");
  std::string value;
  // Legacy GET (disabled) should NOT have client_locale.
  EXPECT_FALSE(
      net::GetValueForKeyInQuery(request->url, "client_locale", &value));
}

TEST_F(AimEligibilityServiceTest, RequestMode_GetWithLocale) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kAimServerEligibilityIncludeClientLocale,
      {{"mode", "get_with_locale"}});

  EXPECT_CALL(*aim_eligibility_service_, GetLocaleImpl())
      .WillRepeatedly(
          testing::Return(base::i18n::GetKnownLanguageTag("es-419")));

  EXPECT_EQ(
      AimEligibilityService::GetServerEligibilityRequestMode(),
      AimEligibilityService::ServerEligibilityRequestMode::kGetWithLocale);

  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();

  const network::ResourceRequest* request =
      &test_url_loader_factory_.GetPendingRequest(0)->request;
  EXPECT_TRUE(request);
  EXPECT_EQ(request->method, "GET");
  std::string value;
  // GET with Locale SHOULD have client_locale.
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(request->url, "client_locale", &value));
  EXPECT_EQ(value, "es-419");
}

TEST_F(AimEligibilityServiceTest, RequestMode_EnabledDefault) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      omnibox::kAimServerEligibilityIncludeClientLocale);

  EXPECT_CALL(*aim_eligibility_service_, GetLocaleImpl())
      .WillRepeatedly(
          testing::Return(base::i18n::GetKnownLanguageTag("es-419")));

  // Default when enabled without params is now GetWithLocale.
  EXPECT_EQ(
      AimEligibilityService::GetServerEligibilityRequestMode(),
      AimEligibilityService::ServerEligibilityRequestMode::kGetWithLocale);

  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();

  const network::ResourceRequest* request =
      &test_url_loader_factory_.GetPendingRequest(0)->request;
  EXPECT_TRUE(request);
  EXPECT_EQ(request->method, "GET");
  std::string value;
  // GET with Locale SHOULD have client_locale.
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(request->url, "client_locale", &value));
  EXPECT_EQ(value, "es-419");
}

TEST_F(AimEligibilityServiceTest, RequestMode_PostWithProto) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kAimServerEligibilityIncludeClientLocale,
      {{"mode", "post_with_proto"}});

  EXPECT_CALL(*aim_eligibility_service_, GetLocaleImpl())
      .WillRepeatedly(
          testing::Return(base::i18n::GetKnownLanguageTag("es-419")));

  EXPECT_EQ(
      AimEligibilityService::GetServerEligibilityRequestMode(),
      AimEligibilityService::ServerEligibilityRequestMode::kPostWithProto);

  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();

  const network::ResourceRequest* request =
      &test_url_loader_factory_.GetPendingRequest(0)->request;
  EXPECT_TRUE(request);
  EXPECT_EQ(request->method, "POST");
  std::string value;
  // POST with Proto should NOT have client_locale in query params.
  EXPECT_FALSE(
      net::GetValueForKeyInQuery(request->url, "client_locale", &value));

  // Verify body contains proto.
  std::string body = network::GetUploadData(*request);
  omnibox::AimEligibilityClientRequest client_request;
  EXPECT_TRUE(client_request.ParseFromString(body));
  EXPECT_EQ(client_request.client_locale(), "es-419");
}

TEST_F(AimEligibilityServiceTest, IsCobrowseEligible) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({omnibox::kAimCoBrowseEligibilityCheckEnabled,
                                 contextual_tasks::kContextualTasks},
                                {});

  omnibox::AimEligibilityResponse response;
  response.set_is_cobrowse_eligible(true);
  response.set_is_eligible(true);
  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));
  EXPECT_TRUE(aim_eligibility_service_->IsCobrowseEligible());
  EXPECT_TRUE(aim_eligibility_service_->IsCobrowseServerEligible());

  omnibox::AimEligibilityResponse response2;
  response2.set_is_cobrowse_eligible(false);
  response.set_is_eligible(true);
  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response2));
  EXPECT_FALSE(aim_eligibility_service_->IsCobrowseEligible());
  EXPECT_FALSE(aim_eligibility_service_->IsCobrowseServerEligible());
}

TEST_F(AimEligibilityServiceTest, FetchEligibility) {
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->FetchEligibility(
      AimEligibilityService::RequestSource::kAimUrlNavigation);

  EXPECT_EQ(test_url_loader_factory_.NumPending(), 1);
}

TEST_F(AimEligibilityServiceTest, ManualOverrideBlocksAutomaticRequests) {
  // Initial state: No override. Automatic request should go through.
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->FetchEligibility(
      AimEligibilityService::RequestSource::kAimUrlNavigation);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 1);

  // Clean up pending request.
  test_url_loader_factory_.pending_requests()->clear();

  // Set manual override.
  omnibox::AimEligibilityResponse response;
  response.set_is_eligible(true);
  std::string response_string;
  response.SerializeToString(&response_string);
  std::string encoded_response = base::Base64Encode(response_string);
  EXPECT_TRUE(aim_eligibility_service_->SetEligibilityResponseForDebugging(
      encoded_response));

  // Automatic request should now be blocked.
  aim_eligibility_service_->FetchEligibility(
      AimEligibilityService::RequestSource::kAimUrlNavigation);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);

  // Re-create the service to simulate a browser restart.
  CreateService();

  // Automatic request should still be blocked after "restart".
  aim_eligibility_service_->FetchEligibility(
      AimEligibilityService::RequestSource::kAimUrlNavigation);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);

  // Manual request (kUser) should still go through.
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 1);

  // After starting a manual request, the override should be cleared in memory
  // and in prefs, so automatic requests go through now and after a restart.
  EXPECT_FALSE(search_engines_test_environment_.pref_service().GetBoolean(
      kManualOverridePrefName));
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->FetchEligibility(
      AimEligibilityService::RequestSource::kAimUrlNavigation);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 1);

  CreateService();
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->FetchEligibility(
      AimEligibilityService::RequestSource::kAimUrlNavigation);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 1);
}

TEST_F(AimEligibilityServiceTest, ManualOverrideExpires) {
  // Set manual override.
  omnibox::AimEligibilityResponse response;
  response.set_is_eligible(true);
  std::string response_string;
  response.SerializeToString(&response_string);
  std::string encoded_response = base::Base64Encode(response_string);
  EXPECT_TRUE(aim_eligibility_service_->SetEligibilityResponseForDebugging(
      encoded_response));

  // Automatic request should now be blocked.
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->FetchEligibility(
      AimEligibilityService::RequestSource::kAimUrlNavigation);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);

  // Fast forward time by 23 hours. Should still be blocked.
  task_environment_.FastForwardBy(base::Hours(23));
  aim_eligibility_service_->FetchEligibility(
      AimEligibilityService::RequestSource::kAimUrlNavigation);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);

  // Fast forward time by another 2 hours (total 25 hours, > 24 hours).
  // The override should expire, clear prefs, and allow requests across restart.
  task_environment_.FastForwardBy(base::Hours(2));
  aim_eligibility_service_->FetchEligibility(
      AimEligibilityService::RequestSource::kAimUrlNavigation);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 1);
  EXPECT_FALSE(search_engines_test_environment_.pref_service().GetBoolean(
      kManualOverridePrefName));

  CreateService();
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->FetchEligibility(
      AimEligibilityService::RequestSource::kAimUrlNavigation);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 1);
}

TEST_F(AimEligibilityServiceTest, ExpiredManualOverrideClearedOnRestart) {
  omnibox::AimEligibilityResponse response;
  response.set_is_eligible(true);
  EXPECT_TRUE(aim_eligibility_service_->SetEligibilityResponseForDebugging(
      EncodeResponse(response)));
  ASSERT_TRUE(search_engines_test_environment_.pref_service().GetBoolean(
      kManualOverridePrefName));

  // Fast forward past expiry and restart so the constructor handles expiry.
  task_environment_.FastForwardBy(base::Hours(25));
  CreateService();

  EXPECT_FALSE(search_engines_test_environment_.pref_service().GetBoolean(
      kManualOverridePrefName));
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->FetchEligibility(
      AimEligibilityService::RequestSource::kAimUrlNavigation);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 1);
}

TEST_F(AimEligibilityServiceTest, IsCobrowseEligible_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({contextual_tasks::kContextualTasks},
                                {omnibox::kAimCoBrowseEligibilityCheckEnabled,
                                 omnibox::kAimServerEligibilityEnabled});

  omnibox::AimEligibilityResponse response;
  response.set_is_cobrowse_eligible(false);
  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));

  // Should be true regardless of response if feature is disabled.
  EXPECT_TRUE(aim_eligibility_service_->IsCobrowseEligible());
  EXPECT_TRUE(aim_eligibility_service_->IsCobrowseServerEligible());
}

TEST_F(AimEligibilityServiceTest, IsCobrowseEligible_ContextualTasksDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({omnibox::kAimCoBrowseEligibilityCheckEnabled},
                                {contextual_tasks::kContextualTasks});

  omnibox::AimEligibilityResponse response;
  response.set_is_cobrowse_eligible(true);
  response.set_is_eligible(true);
  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));
  EXPECT_FALSE(aim_eligibility_service_->IsCobrowseEligible());
  EXPECT_TRUE(aim_eligibility_service_->IsCobrowseServerEligible());
}

TEST_F(AimEligibilityServiceTest, ParsingResponse) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {omnibox::kAimEnabled, omnibox::kAimServerEligibilityEnabled,
       contextual_tasks::kContextualTasks},
      {});

  omnibox::AimEligibilityResponse response;
  response.set_is_eligible(true);
  response.set_is_cobrowse_eligible(true);

  std::string response_string;
  response.SerializeToString(&response_string);
  std::string encoded_response = base::Base64Encode(response_string);

  EXPECT_TRUE(aim_eligibility_service_->SetEligibilityResponseForDebugging(
      encoded_response));
  EXPECT_TRUE(aim_eligibility_service_->IsAimEligible());
  EXPECT_TRUE(aim_eligibility_service_->IsCobrowseEligible());
}

TEST_F(AimEligibilityServiceTest, FullVersionListHeader) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      omnibox::kAimServerEligibilitySendFullVersionListEnabled);

  AimEligibilityService::Configuration config;
  config.full_version_list = "Test Brand List";
  CreateService(config);

  // Trigger a request.
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();

  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;

  std::optional<std::string> header_value =
      request.headers.GetHeader("Sec-CH-UA-Full-Version-List");
  EXPECT_TRUE(header_value.has_value());
  EXPECT_EQ(*header_value, "Test Brand List");
}

TEST_F(AimEligibilityServiceTest, FullVersionListHeader_Disabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      omnibox::kAimServerEligibilitySendFullVersionListEnabled);

  AimEligibilityService::Configuration config;
  config.full_version_list = "Test Brand List";
  CreateService(config);

  // Trigger a request.
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();

  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;

  EXPECT_FALSE(request.headers.HasHeader("Sec-CH-UA-Full-Version-List"));
}

TEST_F(AimEligibilityServiceTest, CoBrowseUserAgentSuffix) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      omnibox::kAimServerEligibilitySendCoBrowseUserAgentSuffixEnabled);

  AimEligibilityService::Configuration config;
  config.user_agent_with_cobrowse_suffix = "UA with Suffix";
  CreateService(config);

  // 1. Trigger a request with source kAimUrlNavigation. Header SHOULD be
  // present.
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->FetchEligibility(
      AimEligibilityService::RequestSource::kAimUrlNavigation);

  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;

  std::optional<std::string> ua_value = request.headers.GetHeader("User-Agent");
  EXPECT_TRUE(ua_value.has_value());
  EXPECT_EQ(*ua_value, "UA with Suffix");

  // 2. Trigger a request with another source (e.g. kUser). Header SHOULD also
  // be present.
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();

  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  const network::ResourceRequest& request2 =
      test_url_loader_factory_.GetPendingRequest(0)->request;

  std::optional<std::string> ua_value2 =
      request2.headers.GetHeader("User-Agent");
  EXPECT_TRUE(ua_value2.has_value());
  EXPECT_EQ(*ua_value2, "UA with Suffix");
}

TEST_F(AimEligibilityServiceTest, SearchCapabilitiesHeader) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      omnibox::kAimServerEligibilitySendSearchCapabilitiesHeaderEnabled);

  AimEligibilityService::Configuration config;
  config.search_capabilities_version = "1";
  CreateService(config);

  // Trigger a request.
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();

  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;

  std::optional<std::string> header_value = request.headers.GetHeader(
      contextual_tasks::kContextualTasksSearchCapabilitiesHeaderName);
  EXPECT_TRUE(header_value.has_value());
  EXPECT_EQ(*header_value, "1");
}

TEST_F(AimEligibilityServiceTest, SearchCapabilitiesHeader_Disabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      omnibox::kAimServerEligibilitySendSearchCapabilitiesHeaderEnabled);

  AimEligibilityService::Configuration config;
  config.search_capabilities_version = "1";
  CreateService(config);

  // Trigger a request.
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();

  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;

  EXPECT_FALSE(request.headers.HasHeader(
      contextual_tasks::kContextualTasksSearchCapabilitiesHeaderName));
}

TEST_F(AimEligibilityServiceTest, SearchCapabilitiesHeader_Empty) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      omnibox::kAimServerEligibilitySendSearchCapabilitiesHeaderEnabled);

  AimEligibilityService::Configuration config;
  config.search_capabilities_version = "";
  CreateService(config);

  // Trigger a request.
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();

  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;

  EXPECT_FALSE(request.headers.HasHeader(
      contextual_tasks::kContextualTasksSearchCapabilitiesHeaderName));
}

TEST_F(AimEligibilityServiceTest, SearchCapabilitiesHeader_CustomVersion) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      omnibox::kAimServerEligibilitySendSearchCapabilitiesHeaderEnabled);

  AimEligibilityService::Configuration config;
  config.search_capabilities_version = "2.0";
  CreateService(config);

  // Trigger a request.
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();

  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;

  std::optional<std::string> header_value = request.headers.GetHeader(
      contextual_tasks::kContextualTasksSearchCapabilitiesHeaderName);
  EXPECT_TRUE(header_value.has_value());
  EXPECT_EQ(*header_value, "2.0");
}

TEST_F(AimEligibilityServiceTest, IsFuseboxEligible_FeatureEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      omnibox::kAimFuseboxEligibilityCheckEnabled);

  omnibox::AimEligibilityResponse response;
  response.set_is_eligible(true);
  response.set_is_fusebox_eligible(true);
  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));
  EXPECT_TRUE(aim_eligibility_service_->IsFuseboxEligible());

  omnibox::AimEligibilityResponse response2;
  response2.set_is_eligible(true);
  response2.set_is_fusebox_eligible(false);
  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response2));
  EXPECT_FALSE(aim_eligibility_service_->IsFuseboxEligible());
}

TEST_F(AimEligibilityServiceTest, IsFuseboxEligible_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({},
                                {omnibox::kAimFuseboxEligibilityCheckEnabled,
                                 omnibox::kAimServerEligibilityEnabled});

  omnibox::AimEligibilityResponse response;
  response.set_is_eligible(true);
  response.set_is_fusebox_eligible(false);
  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));

  // Should be true regardless of response if feature is disabled.
  EXPECT_TRUE(aim_eligibility_service_->IsFuseboxEligible());
}

TEST_F(AimEligibilityServiceTest, IsCsbEligible) {
  omnibox::AimEligibilityResponse response;
  response.set_is_eligible(true);
  response.set_is_contextual_searchbox_eligible(true);
  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));
  EXPECT_TRUE(aim_eligibility_service_->IsCsbEligible());

  omnibox::AimEligibilityResponse response2;
  response2.set_is_eligible(true);
  response2.set_is_contextual_searchbox_eligible(false);
  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response2));
  EXPECT_FALSE(aim_eligibility_service_->IsCsbEligible());

  // If field is not filled, fall back to IsFuseboxEligible().
  omnibox::AimEligibilityResponse response3;
  response3.set_is_eligible(true);
  response3.set_is_fusebox_eligible(true);
  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response3));
  EXPECT_TRUE(aim_eligibility_service_->IsCsbEligible());

  omnibox::AimEligibilityResponse response4;
  response4.set_is_eligible(true);
  response4.set_is_fusebox_eligible(false);
  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response4));
  EXPECT_FALSE(aim_eligibility_service_->IsCsbEligible());
}

// Tests that tool eligibility reads `tool_key`, which is all the server sends
// once it clears the deprecated `tool` field.
TEST_F(AimEligibilityServiceTest, ToolEligibilityReadsToolKey) {
  omnibox::AimEligibilityResponse response;
  response.set_is_eligible(true);
  response.mutable_searchbox_config()->add_tool_configs()->set_tool_key(
      omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));

  EXPECT_TRUE(aim_eligibility_service_->IsDeepSearchEligible());
  EXPECT_FALSE(aim_eligibility_service_->IsCanvasEligible());
}

// Tests that responses without keys get them from the deprecated fields, also
// when loaded from prefs.
TEST_F(AimEligibilityServiceTest, FillsMissingKeys) {
  omnibox::AimEligibilityResponse response;
  response.set_is_eligible(true);
  response.mutable_searchbox_config()->add_tool_configs()->set_tool(
      omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));
  const omnibox::SearchboxConfig* config =
      aim_eligibility_service_->GetSearchboxConfig();
  ASSERT_EQ(config->tool_configs_size(), 1);
  EXPECT_EQ(config->tool_configs(0).tool_key(),
            omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);

  // Re-create the service to load the response from prefs.
  CreateService();
  config = aim_eligibility_service_->GetSearchboxConfig();
  ASSERT_EQ(config->tool_configs_size(), 1);
  EXPECT_EQ(config->tool_configs(0).tool_key(),
            omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
}

TEST_F(AimEligibilityServiceTest, LogsFuseboxEligibilityHistogram) {
  base::HistogramTester histogram_tester;
  omnibox::AimEligibilityResponse response;
  response.set_is_eligible(true);
  response.set_is_fusebox_eligible(true);

  // Trigger the request.
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();

  // Respond to the pending request.
  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;

  std::string response_string;
  response.SerializeToString(&response_string);
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      request.url.spec(), response_string, net::HTTP_OK);

  // Verify histograms.
  histogram_tester.ExpectUniqueSample(
      "Omnibox.AimEligibility.EligibilityResponse.User.is_fusebox_eligible",
      true, 1);
  histogram_tester.ExpectUniqueSample(
      "Omnibox.AimEligibility.EligibilityResponse.is_fusebox_eligible", true,
      1);
}

TEST_F(AimEligibilityServiceTest,
       RefreshesOnCookieChangeWhenOAuthDisabledAndPrimaryAccountValid) {
  identity_test_env_.SetCookieAccounts({});
  test_url_loader_factory_.pending_requests()->clear();

  CreateService(AimEligibilityService::Configuration{},
                identity_test_env_.identity_manager());
  task_environment_.FastForwardBy(
      omnibox::kAimEligibilityServiceDebounceDelay.Get());

  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  omnibox::AimEligibilityResponse startup_response;
  startup_response.set_is_eligible(true);
  std::string startup_response_str;
  startup_response.SerializeToString(&startup_response_str);
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      test_url_loader_factory_.GetPendingRequest(0)->request.url.spec(),
      startup_response_str, net::HTTP_OK);

  AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
      "test@gmail.com", signin::ConsentLevel::kSignin);
  task_environment_.FastForwardBy(
      omnibox::kAimEligibilityServiceDebounceDelay.Get());
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);

  identity_test_env_.SetCookieAccounts(
      {{std::string(account_info.GetEmail()), account_info.GetGaiaId()}});
  task_environment_.FastForwardBy(
      omnibox::kAimEligibilityServiceDebounceDelay.Get());
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 1);
}

TEST_F(AimEligibilityServiceTest, GetLhsRailConfig) {
  EXPECT_EQ(aim_eligibility_service_->GetLhsRailConfig(), nullptr);

  omnibox::AimEligibilityResponse response;
  omnibox::LhsRailConfig* lhs_config = response.mutable_lhs_rail_config();
  auto* item = lhs_config->add_lhs_items();
  item->set_icon_svg("<svg></svg>");
  item->set_name("New chat");
  item->mutable_click_action()->set_client_action(
      omnibox::LhsRailConfig::ClickAction::CLIENT_ACTION_FOCUS_REALBOX_AIM);
  item->mutable_click_action()->mutable_link()->set_relative_url(
      "/search?udm=50");

  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));

  const omnibox::LhsRailConfig* actual_config =
      aim_eligibility_service_->GetLhsRailConfig();
  ASSERT_NE(actual_config, nullptr);
  ASSERT_EQ(actual_config->lhs_items_size(), 1);
  EXPECT_EQ(actual_config->lhs_items(0).icon_svg(), "<svg></svg>");
  EXPECT_EQ(actual_config->lhs_items(0).name(), "New chat");
  EXPECT_EQ(
      actual_config->lhs_items(0).click_action().client_action(),
      omnibox::LhsRailConfig::ClickAction::CLIENT_ACTION_FOCUS_REALBOX_AIM);
  EXPECT_EQ(actual_config->lhs_items(0).click_action().link().relative_url(),
            "/search?udm=50");
}

TEST_F(AimEligibilityServiceTest, SaveCookies_RegularProfileDefaultEnabled) {
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();

  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;

  EXPECT_EQ(request.credentials_mode,
            network::mojom::CredentialsMode::kInclude);
  EXPECT_TRUE(request.site_for_cookies.IsEquivalent(
      net::SiteForCookies::FromUrl(request.url)));
  EXPECT_EQ(request.load_flags, net::LOAD_NORMAL);
  EXPECT_TRUE(request.SavesCookies());
}

TEST_F(AimEligibilityServiceTest, SaveCookies_OffTheRecordDisablesSaving) {
  AimEligibilityService::Configuration config;
  config.is_off_the_record = true;
  CreateService(config);

  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();

  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;

  EXPECT_EQ(request.credentials_mode,
            network::mojom::CredentialsMode::kInclude);
  EXPECT_EQ(request.load_flags, net::LOAD_DO_NOT_SAVE_COOKIES);
  EXPECT_FALSE(request.SavesCookies());
}

TEST_F(AimEligibilityServiceTest, SaveCookies_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      omnibox::kAimServerEligibilitySaveCookiesEnabled);

  CreateService();

  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();

  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;

  EXPECT_EQ(request.credentials_mode,
            network::mojom::CredentialsMode::kInclude);
  EXPECT_EQ(request.load_flags, net::LOAD_DO_NOT_SAVE_COOKIES);
  EXPECT_FALSE(request.SavesCookies());
}

TEST_F(AimEligibilityServiceTest, SaveCookies_OAuthModeAndFallback) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kAimEligibilityServiceIdentityImprovements,
      {{"oauth_enabled", "true"}});

  identity_test_env_.MakePrimaryAccountAvailable("test@gmail.com",
                                                 signin::ConsentLevel::kSignin);
  identity_test_env_.SetCookieAccounts({});
  test_url_loader_factory_.pending_requests()->clear();

  CreateService(AimEligibilityService::Configuration{},
                identity_test_env_.identity_manager());
  task_environment_.FastForwardBy(
      omnibox::kAimEligibilityServiceDebounceDelay.Get());

  // 1. OAuth token issued: credentials omitted and cookies not saved.
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "test_token", base::Time::Max());
  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  const network::ResourceRequest& oauth_request =
      test_url_loader_factory_.GetPendingRequest(0)->request;
  EXPECT_EQ(oauth_request.credentials_mode,
            network::mojom::CredentialsMode::kOmit);
  EXPECT_EQ(oauth_request.load_flags, net::LOAD_DO_NOT_SAVE_COOKIES);
  EXPECT_FALSE(oauth_request.SavesCookies());

  // 2. OAuth token fetch fails: falls back to cookie mode and allows saving.
  test_url_loader_factory_.pending_requests()->clear();
  aim_eligibility_service_->StartServerEligibilityRequestForDebugging();
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromServiceUnavailable("unavailable"));
  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  const network::ResourceRequest& fallback_request =
      test_url_loader_factory_.GetPendingRequest(0)->request;
  EXPECT_EQ(fallback_request.credentials_mode,
            network::mojom::CredentialsMode::kInclude);
  EXPECT_EQ(fallback_request.load_flags, net::LOAD_NORMAL);
  EXPECT_TRUE(fallback_request.SavesCookies());
}

TEST_F(AimEligibilityServiceTest, GetAllowedToolsAndInputs) {
  EXPECT_TRUE(aim_eligibility_service_->GetAllowedTools().empty());
  EXPECT_TRUE(aim_eligibility_service_->GetAllowedInputs().empty());

  constexpr omnibox::ToolKey kUnknownToolKey = 999;
  constexpr omnibox::ToolKey kOverrideToolKey = 1000;
  omnibox::AimEligibilityResponse response;
  response.set_is_eligible(true);
  auto* config = response.mutable_searchbox_config();
  // Legacy `tool` is backfilled into `tool_key` by FillMissingKeys().
  config->add_tool_configs()->set_tool(
      omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  config->add_tool_configs()->set_tool_key(
      omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  config->add_tool_configs()->set_tool_key(kUnknownToolKey);
  // When both `tool` and `tool_key` are populated, `tool_key` takes precedence.
  auto* both = config->add_tool_configs();
  both->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  both->set_tool_key(kOverrideToolKey);
  // Unspecified (0) and negative tool keys are skipped.
  config->add_tool_configs();
  config->add_tool_configs()->set_tool_key(-1);
  config->add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  config->add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_FILE);
  aim_eligibility_service_->SetAimEligibilityResponse(std::move(response));

  EXPECT_THAT(aim_eligibility_service_->GetAllowedTools(),
              testing::ElementsAre(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH,
                                   omnibox::ToolMode::TOOL_MODE_IMAGE_GEN,
                                   kUnknownToolKey, kOverrideToolKey));
  EXPECT_THAT(aim_eligibility_service_->GetAllowedInputs(),
              testing::ElementsAre(omnibox::InputType::INPUT_TYPE_LENS_IMAGE,
                                   omnibox::InputType::INPUT_TYPE_LENS_FILE));
}

TEST_F(AimEligibilityServiceTest, NotifiesOnFirstResponseEvenIfDefault) {
  int notification_count = 0;
  bool observed_eligible = false;
  auto subscription =
      aim_eligibility_service_->RegisterEligibilityChangedCallback(
          base::BindLambdaForTesting([&]() {
            ++notification_count;
            observed_eligible =
                aim_eligibility_service_->GetMostRecentResponse().is_eligible();
          }));

  // An empty first response still notifies so observers stop waiting.
  aim_eligibility_service_->SetAimEligibilityResponse({});
  EXPECT_EQ(notification_count, 1);
  EXPECT_FALSE(observed_eligible);

  // An unchanged response does not notify again.
  aim_eligibility_service_->SetAimEligibilityResponse({});
  EXPECT_EQ(notification_count, 1);

  // A subsequent differing response notifies with updated state visible.
  omnibox::AimEligibilityResponse eligible_response;
  eligible_response.set_is_eligible(true);
  aim_eligibility_service_->SetAimEligibilityResponse(eligible_response);
  EXPECT_EQ(notification_count, 2);
  EXPECT_TRUE(observed_eligible);
}

TEST_F(AimEligibilityServiceTest,
       DoesNotRenotifyWhenFillMissingKeysMatchesPreviousResponse) {
  int notification_count = 0;
  auto subscription =
      aim_eligibility_service_->RegisterEligibilityChangedCallback(
          base::BindLambdaForTesting([&]() { ++notification_count; }));

  // Set only the deprecated `tool` enum so `FillMissingKeys()` populates
  // `tool_key` in memory.
  omnibox::AimEligibilityResponse response;
  response.set_is_eligible(true);
  response.mutable_searchbox_config()->add_tool_configs()->set_tool(
      omnibox::ToolMode::TOOL_MODE_GEMINI_PRO);

  aim_eligibility_service_->SetAimEligibilityResponse(response);
  EXPECT_EQ(notification_count, 1);

  // Setting the same response again should not trigger a duplicate callback.
  aim_eligibility_service_->SetAimEligibilityResponse(response);
  EXPECT_EQ(notification_count, 1);

  // A differing response should notify.
  response.mutable_searchbox_config()->add_tool_configs()->set_tool(
      omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  aim_eligibility_service_->SetAimEligibilityResponse(response);
  EXPECT_EQ(notification_count, 2);
}

TEST_F(AimEligibilityServiceTest, PersistsResponseAcrossRestart) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {omnibox::kAimEnabled, omnibox::kAimServerEligibilityEnabled}, {});
  CreateService();

  omnibox::AimEligibilityResponse response;
  response.set_is_eligible(true);
  response.mutable_searchbox_config()->add_tool_configs()->set_tool(
      omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  aim_eligibility_service_->SetAimEligibilityResponse(response);

  // A new service, as after a restart, restores the response from prefs.
  CreateService();
  EXPECT_TRUE(aim_eligibility_service_->IsAimEligible());
  EXPECT_EQ(aim_eligibility_service_->GetMostRecentResponseSource(),
            AimEligibilityService::EligibilityResponseSource::kPrefs);

  int notification_count = 0;
  auto subscription =
      aim_eligibility_service_->RegisterEligibilityChangedCallback(
          base::BindLambdaForTesting([&]() { ++notification_count; }));

  // An identical refresh matching the pref-loaded response does not notify or
  // rewrite the pref (even if raw fields differ only by explicit `tool_key`
  // already filled by `FillMissingKeys()`).
  const std::string saved_pref =
      search_engines_test_environment_.pref_service().GetString(
          kResponsePrefName);
  omnibox::AimEligibilityResponse key_equivalent_response = response;
  key_equivalent_response.mutable_searchbox_config()
      ->mutable_tool_configs(0)
      ->set_tool_key(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  ASSERT_NE(EncodeResponse(key_equivalent_response), saved_pref);
  aim_eligibility_service_->SetAimEligibilityResponse(key_equivalent_response);
  EXPECT_EQ(notification_count, 0);
  EXPECT_EQ(search_engines_test_environment_.pref_service().GetString(
                kResponsePrefName),
            saved_pref);

  // A differing refresh notifies.
  response.set_is_eligible(false);
  aim_eligibility_service_->SetAimEligibilityResponse(response);
  EXPECT_EQ(notification_count, 1);
}

TEST_F(AimEligibilityServiceTest, OffTheRecord_IgnoresRegularProfileState) {
  aim_eligibility_service_.reset();
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {omnibox::kAimEnabled, omnibox::kAimServerEligibilityEnabled,
       omnibox::kAimEligibilityIsolateOffTheRecordPrefs},
      {});
  sync_preferences::TestingPrefServiceSyncable& regular_prefs =
      search_engines_test_environment_.pref_service();
  omnibox::AimEligibilityResponse response;
  response.set_is_eligible(true);
  regular_prefs.SetString(kResponsePrefName, EncodeResponse(response));
  regular_prefs.SetBoolean(kManualOverridePrefName, true);
  regular_prefs.SetTime(kManualOverrideTimestampPrefName, base::Time::Now());

  std::unique_ptr<PrefService> incognito_prefs =
      CreateIncognitoPrefs(regular_prefs);
  ASSERT_TRUE(incognito_prefs->GetBoolean(kManualOverridePrefName));
  MockAimEligibilityServiceForInterception otr_service(
      *incognito_prefs, search_engines_test_environment_.template_url_service(),
      test_url_loader_factory_.GetSafeWeakWrapper(),
      OffTheRecordConfiguration());
  int notification_count = 0;
  auto subscription = otr_service.RegisterEligibilityChangedCallback(
      base::BindLambdaForTesting([&]() { ++notification_count; }));

  // The cached response and manual override are not used.
  EXPECT_FALSE(otr_service.IsAimEligible());
  EXPECT_EQ(otr_service.GetMostRecentResponseSource(),
            AimEligibilityService::EligibilityResponseSource::kDefault);
  test_url_loader_factory_.pending_requests()->clear();
  otr_service.FetchEligibility(
      AimEligibilityService::RequestSource::kAimUrlNavigation);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 1);

  // Later regular profile updates are not observed.
  response.set_is_fusebox_eligible(true);
  regular_prefs.SetString(kResponsePrefName, EncodeResponse(response));
  ASSERT_EQ(incognito_prefs->GetString(kResponsePrefName),
            EncodeResponse(response));
  EXPECT_EQ(notification_count, 0);
  EXPECT_FALSE(otr_service.IsAimEligible());
}

TEST_F(AimEligibilityServiceTest, OffTheRecord_KeepsStateInMemory) {
  aim_eligibility_service_.reset();
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {omnibox::kAimEnabled, omnibox::kAimServerEligibilityEnabled,
       omnibox::kAimEligibilityIsolateOffTheRecordPrefs},
      {});
  std::unique_ptr<PrefService> incognito_prefs =
      CreateIncognitoPrefs(search_engines_test_environment_.pref_service());
  MockAimEligibilityServiceForInterception otr_service(
      *incognito_prefs, search_engines_test_environment_.template_url_service(),
      test_url_loader_factory_.GetSafeWeakWrapper(),
      OffTheRecordConfiguration());
  int notification_count = 0;
  bool observed_eligible = false;
  auto subscription = otr_service.RegisterEligibilityChangedCallback(
      base::BindLambdaForTesting([&]() {
        ++notification_count;
        observed_eligible = otr_service.IsAimEligible();
      }));

  // A debug override updates eligibility and blocks automatic requests.
  omnibox::AimEligibilityResponse response;
  response.set_is_eligible(true);
  EXPECT_TRUE(
      otr_service.SetEligibilityResponseForDebugging(EncodeResponse(response)));
  EXPECT_EQ(notification_count, 1);
  EXPECT_TRUE(observed_eligible);
  EXPECT_TRUE(otr_service.IsAimEligible());
  test_url_loader_factory_.pending_requests()->clear();
  otr_service.FetchEligibility(
      AimEligibilityService::RequestSource::kAimUrlNavigation);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);

  // An unchanged response does not notify again.
  otr_service.SetAimEligibilityResponse(response);
  EXPECT_EQ(notification_count, 1);

  // A differing response notifies with the updated in-memory state.
  response.set_is_eligible(false);
  otr_service.SetAimEligibilityResponse(response);
  EXPECT_EQ(notification_count, 2);
  EXPECT_FALSE(observed_eligible);
  EXPECT_FALSE(otr_service.IsAimEligible());

  // A manual request clears the override.
  otr_service.StartServerEligibilityRequestForDebugging();
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 1);
  test_url_loader_factory_.pending_requests()->clear();
  otr_service.FetchEligibility(
      AimEligibilityService::RequestSource::kAimUrlNavigation);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 1);

  // Nothing was written. The overlay reads through, so this also covers the
  // regular profile's prefs.
  EXPECT_FALSE(incognito_prefs->HasPrefPath(kResponsePrefName));
  EXPECT_FALSE(incognito_prefs->HasPrefPath(kManualOverridePrefName));
  EXPECT_FALSE(incognito_prefs->HasPrefPath(kManualOverrideTimestampPrefName));
}

TEST_F(AimEligibilityServiceTest, OffTheRecord_InheritsAndObservesPolicyPrefs) {
  aim_eligibility_service_.reset();
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {omnibox::kAimEnabled, omnibox::kAimServerEligibilityEnabled,
       omnibox::kAimEligibilityIsolateOffTheRecordPrefs},
      {});
  sync_preferences::TestingPrefServiceSyncable& regular_prefs =
      search_engines_test_environment_.pref_service();
  std::unique_ptr<PrefService> incognito_prefs =
      CreateIncognitoPrefs(regular_prefs);
  MockAimEligibilityServiceForInterception otr_service(
      *incognito_prefs, search_engines_test_environment_.template_url_service(),
      test_url_loader_factory_.GetSafeWeakWrapper(),
      OffTheRecordConfiguration());

  omnibox::AimEligibilityResponse response;
  response.set_is_eligible(true);
  otr_service.SetAimEligibilityResponse(response);
  ASSERT_TRUE(otr_service.IsAimEligible());
  ASSERT_TRUE(otr_service.IsAimAllowedByFeatureAndPolicy());
  ASSERT_TRUE(otr_service.IsAimAllowedByThirdPartyPolicy());

  int notification_count = 0;
  auto subscription = otr_service.RegisterEligibilityChangedCallback(
      base::BindLambdaForTesting([&]() { ++notification_count; }));

  // Policy changes on the regular profile propagate to off-the-record via
  // `pref_service_` and fire observer callbacks.
  regular_prefs.SetInteger(omnibox::kAIModeSettings, 1);
  EXPECT_EQ(notification_count, 1);
  EXPECT_FALSE(otr_service.IsAimAllowedByFeatureAndPolicy());
  EXPECT_FALSE(otr_service.IsAimEligible());

  regular_prefs.SetInteger(omnibox::kThirdPartyAiChatSettings, 1);
  EXPECT_EQ(notification_count, 2);
  EXPECT_FALSE(otr_service.IsAimAllowedByThirdPartyPolicy());
}

TEST_F(AimEligibilityServiceTest,
       OffTheRecord_ServerResponseLogsChangesAgainstInMemoryState) {
  aim_eligibility_service_.reset();
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {omnibox::kAimEnabled, omnibox::kAimServerEligibilityEnabled,
       omnibox::kAimEligibilityIsolateOffTheRecordPrefs},
      {});
  sync_preferences::TestingPrefServiceSyncable& regular_prefs =
      search_engines_test_environment_.pref_service();
  omnibox::AimEligibilityResponse cached_regular_response;
  cached_regular_response.set_is_eligible(true);
  const std::string original_regular_pref =
      EncodeResponse(cached_regular_response);
  regular_prefs.SetString(kResponsePrefName, original_regular_pref);

  std::unique_ptr<PrefService> incognito_prefs =
      CreateIncognitoPrefs(regular_prefs);
  MockAimEligibilityServiceForInterception otr_service(
      *incognito_prefs, search_engines_test_environment_.template_url_service(),
      test_url_loader_factory_.GetSafeWeakWrapper(),
      OffTheRecordConfiguration());
  int notification_count = 0;
  auto subscription = otr_service.RegisterEligibilityChangedCallback(
      base::BindLambdaForTesting([&]() { ++notification_count; }));

  base::HistogramTester histogram_tester;
  omnibox::AimEligibilityResponse server_response;
  server_response.set_is_eligible(true);
  std::string serialized_response;
  server_response.SerializeToString(&serialized_response);

  // First OTR server response compares against OTR's default false state, not
  // the regular profile's cached pref.
  test_url_loader_factory_.pending_requests()->clear();
  otr_service.FetchEligibility(
      AimEligibilityService::RequestSource::kAimUrlNavigation);
  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      test_url_loader_factory_.GetPendingRequest(0)->request.url.spec(),
      serialized_response, net::HTTP_OK);

  EXPECT_EQ(otr_service.GetMostRecentResponseSource(),
            AimEligibilityService::EligibilityResponseSource::kServer);
  EXPECT_TRUE(otr_service.IsAimEligible());
  EXPECT_EQ(notification_count, 1);
  histogram_tester.ExpectBucketCount(
      "Omnibox.AimEligibility.EligibilityResponseChange.is_eligible", true, 1);
  histogram_tester.ExpectBucketCount(
      "Omnibox.AimEligibility.EligibilityResponseChange.is_eligible", false, 0);
  EXPECT_EQ(regular_prefs.GetString(kResponsePrefName), original_regular_pref);

  // A second identical OTR server response compares against OTR's in-memory
  // true state and does not re-notify.
  test_url_loader_factory_.pending_requests()->clear();
  otr_service.FetchEligibility(
      AimEligibilityService::RequestSource::kAimUrlNavigation);
  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      test_url_loader_factory_.GetPendingRequest(0)->request.url.spec(),
      serialized_response, net::HTTP_OK);

  EXPECT_EQ(notification_count, 1);
  histogram_tester.ExpectBucketCount(
      "Omnibox.AimEligibility.EligibilityResponseChange.is_eligible", true, 1);
  histogram_tester.ExpectBucketCount(
      "Omnibox.AimEligibility.EligibilityResponseChange.is_eligible", false, 1);
}

TEST_F(AimEligibilityServiceTest, OffTheRecord_KillSwitchRestoresPrefFallback) {
  aim_eligibility_service_.reset();
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {omnibox::kAimEnabled, omnibox::kAimServerEligibilityEnabled},
      {omnibox::kAimEligibilityIsolateOffTheRecordPrefs});
  sync_preferences::TestingPrefServiceSyncable& regular_prefs =
      search_engines_test_environment_.pref_service();
  omnibox::AimEligibilityResponse response;
  response.set_is_eligible(true);
  regular_prefs.SetString(kResponsePrefName, EncodeResponse(response));
  regular_prefs.SetBoolean(kManualOverridePrefName, true);
  regular_prefs.SetTime(kManualOverrideTimestampPrefName, base::Time::Now());

  std::unique_ptr<PrefService> incognito_prefs =
      CreateIncognitoPrefs(regular_prefs);
  MockAimEligibilityServiceForInterception otr_service(
      *incognito_prefs, search_engines_test_environment_.template_url_service(),
      test_url_loader_factory_.GetSafeWeakWrapper(),
      OffTheRecordConfiguration());

  EXPECT_TRUE(otr_service.IsAimEligible());
  EXPECT_EQ(otr_service.GetMostRecentResponseSource(),
            AimEligibilityService::EligibilityResponseSource::kPrefs);
  test_url_loader_factory_.pending_requests()->clear();
  otr_service.FetchEligibility(
      AimEligibilityService::RequestSource::kAimUrlNavigation);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);

  // Live `kResponsePrefName` observation is also restored on kill-switch
  // rollback.
  int notification_count = 0;
  auto subscription = otr_service.RegisterEligibilityChangedCallback(
      base::BindLambdaForTesting([&]() { ++notification_count; }));
  response.set_is_fusebox_eligible(true);
  regular_prefs.SetString(kResponsePrefName, EncodeResponse(response));
  EXPECT_EQ(notification_count, 1);

  // Live manual-override pref reads are also restored (clearing the pref after
  // construction immediately re-enables automatic fetches).
  regular_prefs.SetBoolean(kManualOverridePrefName, false);
  test_url_loader_factory_.pending_requests()->clear();
  otr_service.FetchEligibility(
      AimEligibilityService::RequestSource::kAimUrlNavigation);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 1);
}

TEST_F(AimEligibilityServiceTest,
       NotifiesOnFirstDefaultResponseWhenEmptyPrefExists) {
  aim_eligibility_service_.reset();
  sync_preferences::TestingPrefServiceSyncable& prefs =
      search_engines_test_environment_.pref_service();
  // Simulate a prior run that persisted an empty default proto (`""`).
  prefs.SetString(kResponsePrefName, "");

  MockAimEligibilityServiceForInterception service(
      prefs, search_engines_test_environment_.template_url_service(),
      test_url_loader_factory_.GetSafeWeakWrapper());
  EXPECT_EQ(service.GetMostRecentResponseSource(),
            AimEligibilityService::EligibilityResponseSource::kDefault);

  int notification_count = 0;
  auto subscription = service.RegisterEligibilityChangedCallback(
      base::BindLambdaForTesting([&]() { ++notification_count; }));

  // First response equals the default proto (`""` == existing pref), so
  // `PrefChangeRegistrar` will not fire, yet observers must still be notified.
  service.SetAimEligibilityResponse(omnibox::AimEligibilityResponse());
  EXPECT_EQ(notification_count, 1);
  EXPECT_EQ(service.GetMostRecentResponseSource(),
            AimEligibilityService::EligibilityResponseSource::kUser);

  // A subsequent identical default response does not re-notify.
  service.SetAimEligibilityResponse(omnibox::AimEligibilityResponse());
  EXPECT_EQ(notification_count, 1);
}

TEST_F(AimEligibilityServiceTest,
       SkipsPrefReadsWithoutTemplateUrlServiceOrWhenDisabled) {
  TestingPrefServiceSimple unregistered_prefs;
  MockAimEligibilityServiceForInterception null_turl_service(
      unregistered_prefs, /*template_url_service=*/nullptr,
      test_url_loader_factory_.GetSafeWeakWrapper());
  EXPECT_EQ(null_turl_service.GetMostRecentResponseSource(),
            AimEligibilityService::EligibilityResponseSource::kDefault);

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(omnibox::kAimEnabled);
  MockAimEligibilityServiceForInterception disabled_service(
      unregistered_prefs,
      search_engines_test_environment_.template_url_service(),
      test_url_loader_factory_.GetSafeWeakWrapper());
  EXPECT_FALSE(disabled_service.IsAimEligible());
}

namespace {

omnibox::AimEligibilityResponse BuildUnsanitizedOffTheRecordResponse() {
  omnibox::AimEligibilityResponse response;
  response.set_is_eligible(true);
  response.set_is_image_generation_eligible(true);
  response.set_session_index(2);
  auto* config = response.mutable_searchbox_config();
  config->set_hint_text("Ask anything");
  config->set_personalized_hint_text("Hi Alex");
  config->set_account_check_token("tok");
  config->set_account_check_timestamp("123");
  // Mix deprecated `tool` enum entries (normalized via `FillMissingKeys()`)
  // and `tool_key`-only entries.
  config->add_tool_configs()->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  config->add_tool_configs()->set_tool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  config->add_tool_configs()->set_tool_key(
      omnibox::ToolMode::TOOL_MODE_IMAGE_GEN_UPLOAD);
  config->add_tool_configs()->set_tool_key(
      omnibox::ToolMode::TOOL_MODE_IMAGE_GEN_SELFIE);
  config->add_tool_configs()->set_tool_key(
      omnibox::ToolMode::TOOL_MODE_AIM_GEN_PROMPT);
  config->add_tool_configs()->set_tool_key(
      omnibox::ToolMode::TOOL_MODE_GEMINI_PRO);
  // Use deprecated `model` enum to verify `FillMissingKeys()` populates
  // `model_key()`.
  config->add_model_configs()->set_model(
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  config->add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  config->add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
  config->add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_DRIVE);
  auto* image_rule = config->mutable_rule_set()->add_input_type_rules();
  image_rule->set_input_type(omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  image_rule->set_max_instance(5);
  auto* drive_rule = config->mutable_rule_set()->add_input_type_rules();
  drive_rule->set_input_type(omnibox::InputType::INPUT_TYPE_DRIVE);
  drive_rule->set_max_instance(3);
  return response;
}

void ExpectSanitizedOffTheRecordState(const AimEligibilityService& service) {
  EXPECT_FALSE(service.GetMostRecentResponse().is_image_generation_eligible());
  EXPECT_FALSE(service.IsCreateImagesEligible());
  EXPECT_EQ(service.GetMostRecentResponse().session_index(), 0);
  EXPECT_EQ(service.GetSearchboxConfig()->hint_text(), "Ask anything");
  EXPECT_TRUE(service.GetSearchboxConfig()->personalized_hint_text().empty());
  EXPECT_TRUE(service.GetSearchboxConfig()->account_check_token().empty());
  EXPECT_TRUE(service.GetSearchboxConfig()->account_check_timestamp().empty());
  EXPECT_THAT(service.GetAllowedTools(),
              testing::ElementsAre(omnibox::ToolMode::TOOL_MODE_CANVAS));
  ASSERT_EQ(service.GetSearchboxConfig()->tool_configs_size(), 1);
  EXPECT_EQ(service.GetSearchboxConfig()->tool_configs(0).tool_key(),
            omnibox::ToolMode::TOOL_MODE_CANVAS);
  ASSERT_EQ(service.GetSearchboxConfig()->model_configs_size(), 1);
  EXPECT_EQ(service.GetSearchboxConfig()->model_configs(0).model_key(),
            omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  EXPECT_THAT(service.GetAllowedInputs(),
              testing::ElementsAre(omnibox::InputType::INPUT_TYPE_LENS_IMAGE,
                                   omnibox::InputType::INPUT_TYPE_BROWSER_TAB));
  ASSERT_EQ(service.GetSearchboxConfig()->input_type_configs_size(), 2);
  EXPECT_EQ(service.GetSearchboxConfig()->input_type_configs(0).input_type(),
            omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  EXPECT_EQ(service.GetSearchboxConfig()->input_type_configs(1).input_type(),
            omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
  ASSERT_EQ(service.GetSearchboxConfig()->rule_set().input_type_rules_size(),
            1);
  EXPECT_EQ(
      service.GetSearchboxConfig()->rule_set().input_type_rules(0).input_type(),
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
}

}  // namespace

TEST_F(AimEligibilityServiceTest,
       RegularProfile_PreservesToolsAndSignedInFields) {
  aim_eligibility_service_.reset();
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {omnibox::kAimEnabled, omnibox::kAimServerEligibilityEnabled,
       omnibox::kAimEligibilityIsolateOffTheRecordPrefs},
      {});

  CreateService();
  aim_eligibility_service_->SetAimEligibilityResponse(
      BuildUnsanitizedOffTheRecordResponse());
  EXPECT_TRUE(aim_eligibility_service_->IsCreateImagesEligible());
  EXPECT_TRUE(aim_eligibility_service_->GetMostRecentResponse()
                  .is_image_generation_eligible());
  EXPECT_EQ(aim_eligibility_service_->GetMostRecentResponse().session_index(),
            2);
  EXPECT_EQ(
      aim_eligibility_service_->GetSearchboxConfig()->personalized_hint_text(),
      "Hi Alex");
  EXPECT_EQ(
      aim_eligibility_service_->GetSearchboxConfig()->account_check_token(),
      "tok");
  EXPECT_EQ(
      aim_eligibility_service_->GetSearchboxConfig()->account_check_timestamp(),
      "123");
  ASSERT_EQ(aim_eligibility_service_->GetSearchboxConfig()->tool_configs_size(),
            6);
  EXPECT_EQ(aim_eligibility_service_->GetSearchboxConfig()
                ->tool_configs(0)
                .tool_key(),
            omnibox::ToolMode::TOOL_MODE_CANVAS);
  EXPECT_EQ(aim_eligibility_service_->GetSearchboxConfig()
                ->tool_configs(1)
                .tool_key(),
            omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  EXPECT_EQ(aim_eligibility_service_->GetSearchboxConfig()
                ->tool_configs(4)
                .tool_key(),
            omnibox::ToolMode::TOOL_MODE_AIM_GEN_PROMPT);
  EXPECT_EQ(aim_eligibility_service_->GetSearchboxConfig()
                ->tool_configs(5)
                .tool_key(),
            omnibox::ToolMode::TOOL_MODE_GEMINI_PRO);
  ASSERT_EQ(
      aim_eligibility_service_->GetSearchboxConfig()->model_configs_size(), 1);
  EXPECT_EQ(aim_eligibility_service_->GetSearchboxConfig()
                ->model_configs(0)
                .model_key(),
            omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  EXPECT_THAT(aim_eligibility_service_->GetAllowedInputs(),
              testing::ElementsAre(omnibox::InputType::INPUT_TYPE_LENS_IMAGE,
                                   omnibox::InputType::INPUT_TYPE_BROWSER_TAB,
                                   omnibox::InputType::INPUT_TYPE_DRIVE));
  EXPECT_EQ(aim_eligibility_service_->GetSearchboxConfig()
                ->rule_set()
                .input_type_rules_size(),
            2);
}

TEST_F(AimEligibilityServiceTest,
       OffTheRecord_SanitizesServerResponseAndPreservesRawTelemetry) {
  aim_eligibility_service_.reset();
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {omnibox::kAimEnabled, omnibox::kAimServerEligibilityEnabled,
       omnibox::kAimEligibilityIsolateOffTheRecordPrefs},
      {});

  const omnibox::AimEligibilityResponse response =
      BuildUnsanitizedOffTheRecordResponse();
  std::unique_ptr<PrefService> incognito_prefs =
      CreateIncognitoPrefs(search_engines_test_environment_.pref_service());
  MockAimEligibilityServiceForInterception otr_service(
      *incognito_prefs, search_engines_test_environment_.template_url_service(),
      test_url_loader_factory_.GetSafeWeakWrapper(),
      OffTheRecordConfiguration());

  base::HistogramTester histogram_tester;
  std::string serialized_response;
  ASSERT_TRUE(response.SerializeToString(&serialized_response));
  test_url_loader_factory_.pending_requests()->clear();
  otr_service.FetchEligibility(
      AimEligibilityService::RequestSource::kAimUrlNavigation);
  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      test_url_loader_factory_.GetPendingRequest(0)->request.url.spec(),
      serialized_response, net::HTTP_OK);

  ExpectSanitizedOffTheRecordState(otr_service);

  // Raw server telemetry logs the server value (`true`), while response-change
  // telemetry compares sanitized states (`false` -> `false`).
  histogram_tester.ExpectUniqueSample(
      "Omnibox.AimEligibility.EligibilityResponse.is_image_generation_eligible",
      true, 1);
  histogram_tester.ExpectUniqueSample(
      "Omnibox.AimEligibility.EligibilityResponseChange."
      "is_image_generation_eligible",
      false, 1);
}

TEST_F(AimEligibilityServiceTest, OffTheRecord_SanitizesDebugOverrideResponse) {
  aim_eligibility_service_.reset();
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {omnibox::kAimEnabled, omnibox::kAimServerEligibilityEnabled,
       omnibox::kAimEligibilityIsolateOffTheRecordPrefs},
      {});

  std::unique_ptr<PrefService> incognito_prefs =
      CreateIncognitoPrefs(search_engines_test_environment_.pref_service());
  MockAimEligibilityServiceForInterception otr_service(
      *incognito_prefs, search_engines_test_environment_.template_url_service(),
      test_url_loader_factory_.GetSafeWeakWrapper(),
      OffTheRecordConfiguration());

  EXPECT_TRUE(otr_service.SetEligibilityResponseForDebugging(
      EncodeResponse(BuildUnsanitizedOffTheRecordResponse())));
  ExpectSanitizedOffTheRecordState(otr_service);
}

TEST_F(AimEligibilityServiceTest,
       OffTheRecord_PreservesUnknownAndBoundaryKeys) {
  aim_eligibility_service_.reset();
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {omnibox::kAimEnabled, omnibox::kAimServerEligibilityEnabled,
       omnibox::kAimEligibilityIsolateOffTheRecordPrefs},
      {});

  std::unique_ptr<PrefService> incognito_prefs =
      CreateIncognitoPrefs(search_engines_test_environment_.pref_service());
  MockAimEligibilityServiceForInterception otr_service(
      *incognito_prefs, search_engines_test_environment_.template_url_service(),
      test_url_loader_factory_.GetSafeWeakWrapper(),
      OffTheRecordConfiguration());

  constexpr omnibox::ToolKey kUnknownToolKey = 999;
  constexpr omnibox::ModelKey kUnknownModelKey = 998;
  omnibox::AimEligibilityResponse response;
  response.set_is_eligible(true);
  auto* config = response.mutable_searchbox_config();
  config->add_tool_configs()->set_tool_key(
      omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  config->add_tool_configs()->set_tool_key(kUnknownToolKey);
  config->add_model_configs()->set_model_key(kUnknownModelKey);
  config->add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_UNSPECIFIED);
  config->add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_BROWSER_TAB);

  otr_service.SetAimEligibilityResponse(response);
  EXPECT_FALSE(otr_service.GetSearchboxConfig()->has_rule_set());
  ASSERT_EQ(otr_service.GetSearchboxConfig()->tool_configs_size(), 2);
  EXPECT_EQ(otr_service.GetSearchboxConfig()->tool_configs(0).tool_key(),
            omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_EQ(otr_service.GetSearchboxConfig()->tool_configs(1).tool_key(),
            kUnknownToolKey);
  ASSERT_EQ(otr_service.GetSearchboxConfig()->model_configs_size(), 1);
  EXPECT_EQ(otr_service.GetSearchboxConfig()->model_configs(0).model_key(),
            kUnknownModelKey);
  EXPECT_THAT(otr_service.GetAllowedInputs(),
              testing::ElementsAre(omnibox::InputType::INPUT_TYPE_UNSPECIFIED,
                                   omnibox::InputType::INPUT_TYPE_BROWSER_TAB));
}

TEST_F(AimEligibilityServiceTest,
       OffTheRecord_DoesNotRenotifyWhenOnlySanitizedFieldsChange) {
  aim_eligibility_service_.reset();
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {omnibox::kAimEnabled, omnibox::kAimServerEligibilityEnabled,
       omnibox::kAimEligibilityIsolateOffTheRecordPrefs},
      {});
  std::unique_ptr<PrefService> incognito_prefs =
      CreateIncognitoPrefs(search_engines_test_environment_.pref_service());
  MockAimEligibilityServiceForInterception otr_service(
      *incognito_prefs, search_engines_test_environment_.template_url_service(),
      test_url_loader_factory_.GetSafeWeakWrapper(),
      OffTheRecordConfiguration());
  int notification_count = 0;
  auto subscription = otr_service.RegisterEligibilityChangedCallback(
      base::BindLambdaForTesting([&]() { ++notification_count; }));

  omnibox::AimEligibilityResponse response1;
  response1.set_is_eligible(true);
  response1.set_is_image_generation_eligible(true);
  response1.set_session_index(1);
  auto* config1 = response1.mutable_searchbox_config();
  config1->set_personalized_hint_text("Hi Alex");
  config1->set_account_check_token("tok1");
  config1->add_tool_configs()->set_tool_key(
      omnibox::ToolMode::TOOL_MODE_CANVAS);
  config1->add_tool_configs()->set_tool_key(
      omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  config1->add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  config1->add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_DRIVE);
  config1->mutable_rule_set()->add_input_type_rules()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  config1->mutable_rule_set()->add_input_type_rules()->set_input_type(
      omnibox::InputType::INPUT_TYPE_DRIVE);

  otr_service.SetAimEligibilityResponse(response1);
  EXPECT_EQ(notification_count, 1);

  // Identical refresh does not re-notify.
  otr_service.SetAimEligibilityResponse(response1);
  EXPECT_EQ(notification_count, 1);

  // Refresh differing only in sanitized fields/configs does not re-notify.
  omnibox::AimEligibilityResponse response2;
  response2.set_is_eligible(true);
  response2.set_is_image_generation_eligible(false);
  response2.set_session_index(3);
  auto* config2 = response2.mutable_searchbox_config();
  config2->set_personalized_hint_text("Hi Sam");
  config2->set_account_check_token("tok2");
  config2->add_tool_configs()->set_tool_key(
      omnibox::ToolMode::TOOL_MODE_CANVAS);
  config2->add_tool_configs()->set_tool_key(
      omnibox::ToolMode::TOOL_MODE_GEMINI_PRO);
  config2->add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  config2->mutable_rule_set()->add_input_type_rules()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  otr_service.SetAimEligibilityResponse(response2);
  EXPECT_EQ(notification_count, 1);

  // Adding an allowed tool notifies.
  response2.mutable_searchbox_config()->add_tool_configs()->set_tool_key(
      omnibox::ToolMode::TOOL_MODE_DEEP_BROWSE);
  otr_service.SetAimEligibilityResponse(response2);
  EXPECT_EQ(notification_count, 2);
}

TEST_F(AimEligibilityServiceTest,
       OffTheRecord_ClearsFieldsWithoutSearchboxConfig) {
  aim_eligibility_service_.reset();
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {omnibox::kAimEnabled, omnibox::kAimServerEligibilityEnabled,
       omnibox::kAimEligibilityIsolateOffTheRecordPrefs},
      {});
  std::unique_ptr<PrefService> incognito_prefs =
      CreateIncognitoPrefs(search_engines_test_environment_.pref_service());
  MockAimEligibilityServiceForInterception otr_service(
      *incognito_prefs, search_engines_test_environment_.template_url_service(),
      test_url_loader_factory_.GetSafeWeakWrapper(),
      OffTheRecordConfiguration());

  omnibox::AimEligibilityResponse response;
  response.set_is_eligible(true);
  response.set_is_image_generation_eligible(true);
  response.set_session_index(3);
  otr_service.SetAimEligibilityResponse(response);

  EXPECT_FALSE(
      otr_service.GetMostRecentResponse().is_image_generation_eligible());
  EXPECT_EQ(otr_service.GetMostRecentResponse().session_index(), 0);
  EXPECT_FALSE(otr_service.GetMostRecentResponse().has_searchbox_config());
}

TEST_F(AimEligibilityServiceTest,
       OffTheRecord_KillSwitchStillSanitizesPrefFallback) {
  aim_eligibility_service_.reset();
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {omnibox::kAimEnabled, omnibox::kAimServerEligibilityEnabled},
      {omnibox::kAimEligibilityIsolateOffTheRecordPrefs});
  sync_preferences::TestingPrefServiceSyncable& regular_prefs =
      search_engines_test_environment_.pref_service();

  const omnibox::AimEligibilityResponse response =
      BuildUnsanitizedOffTheRecordResponse();
  regular_prefs.SetString(kResponsePrefName, EncodeResponse(response));

  std::unique_ptr<PrefService> incognito_prefs =
      CreateIncognitoPrefs(regular_prefs);
  MockAimEligibilityServiceForInterception otr_service(
      *incognito_prefs, search_engines_test_environment_.template_url_service(),
      test_url_loader_factory_.GetSafeWeakWrapper(),
      OffTheRecordConfiguration());

  EXPECT_EQ(otr_service.GetMostRecentResponseSource(),
            AimEligibilityService::EligibilityResponseSource::kPrefs);
  EXPECT_TRUE(otr_service.IsAimEligible());
  ExpectSanitizedOffTheRecordState(otr_service);

  // Delivering the same unsanitized response matches the pref-loaded
  // normalized proto and does not notify.
  int notification_count = 0;
  auto subscription = otr_service.RegisterEligibilityChangedCallback(
      base::BindLambdaForTesting([&]() { ++notification_count; }));
  otr_service.SetAimEligibilityResponse(response);
  EXPECT_EQ(notification_count, 0);
}
