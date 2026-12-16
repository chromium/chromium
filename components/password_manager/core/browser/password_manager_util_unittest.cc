// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/password_manager_util.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/types/optional_ref.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/affiliations/core/browser/affiliation_utils.h"
#include "components/affiliations/core/browser/match_type.h"
#include "components/autofill/core/browser/data_model/payments/credit_card.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_hiding_reason.h"
#include "components/autofill/core/browser/suggestions/suggestion_type.h"
#include "components/autofill/core/browser/ui/mock_autofill_suggestion_delegate.h"
#include "components/autofill/core/browser/ui/payments/card_unmask_prompt_options.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/password_generation_util.h"
#include "components/device_reauth/mock_device_auth_availability_checker.h"
#include "components/device_reauth/mock_device_authenticator.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/mock_password_feature_manager.h"
#include "components/password_manager/core/browser/mock_password_form_manager_for_ui.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_manager_test_utils.h"
#include "components/password_manager/core/browser/password_store/actionable_error.h"
#include "components/password_manager/core/browser/password_store/mock_password_store_interface.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/stub_password_manager_client.h"
#include "components/password_manager/core/browser/stub_password_manager_driver.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/test/test_sync_service.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "base/strings/string_number_conversions.h"
#endif

namespace password_manager_util {
namespace {

using ::affiliations::Facet;
using ::affiliations::FacetURI;
using ::affiliations::GroupedFacets;
using ::autofill::password_generation::PasswordGenerationType;
using ::device_reauth::MockDeviceAuthenticator;
using ::password_manager::ActionableError;
using ::password_manager::PasswordForm;
using ::password_manager::PasswordString;
using ::password_manager::StoredCredential;
using ::password_manager::UnorderedPasswordFormElementsAre;
using ::testing::_;
using ::testing::ByMove;
using ::testing::DoAll;
using ::testing::Not;
using ::testing::Return;

constexpr char kTestAndroidRealm[] = "android://hash@com.example.beta.android";
constexpr char kTestFederationURL[] = "https://google.com/";
constexpr char kTestProxyOrigin[] = "http://proxy.com/";
constexpr char kTestProxySignonRealm[] = "proxy.com/realm";
constexpr char kTestURL[] = "https://example.com/login/";
constexpr char16_t kTestUsername[] = u"Username";
constexpr char16_t kTestPassword[] = u"12345";

class MockPasswordManagerClient
    : public password_manager::StubPasswordManagerClient {
 public:
  MockPasswordManagerClient() = default;
  ~MockPasswordManagerClient() override = default;

  MOCK_METHOD(void, GeneratePassword, (PasswordGenerationType), (override));
  MOCK_METHOD(PrefService*, GetPrefs, (), (const, override));
  MOCK_METHOD(PrefService*, GetLocalStatePrefs, (), (const, override));
  MOCK_METHOD(std::unique_ptr<device_reauth::DeviceAuthenticator>,
              GetDeviceAuthenticator,
              (),
              (override));
  MOCK_METHOD(std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker>,
              GetDeviceAuthAvailabilityChecker,
              (),
              (override));
  MOCK_METHOD(password_manager::PasswordStoreInterface*,
              GetProfilePasswordStore,
              (),
              (const, override));
  MOCK_METHOD(password_manager::PasswordStoreInterface*,
              GetAccountPasswordStore,
              (),
              (const, override));
  MOCK_METHOD(syncer::SyncService*, GetSyncService, (), (const, override));
  MOCK_METHOD(const GURL&, GetLastCommittedURL, (), (const, override));
  MOCK_METHOD(bool, IsOffTheRecord, (), (const, override));
};

class TestPasswordManagerDriver
    : public password_manager::StubPasswordManagerDriver {
 public:
  TestPasswordManagerDriver(const GURL& url, const url::Origin& origin)
      : url_(url), origin_(origin) {}

  const GURL& GetLastCommittedURL() const override { return url_; }
  const url::Origin& GetLastCommittedOrigin() const override { return origin_; }

 private:
  GURL url_;
  url::Origin origin_;
};

PasswordForm GetTestAndroidCredential() {
  PasswordForm form;
  form.scheme = PasswordForm::Scheme::kHtml;
  form.url = GURL(kTestAndroidRealm);
  form.signon_realm = kTestAndroidRealm;
  form.username_value = kTestUsername;
  form.password_value = PasswordString(kTestPassword);
  return form;
}

PasswordForm GetTestCredential() {
  PasswordForm form;
  form.scheme = PasswordForm::Scheme::kHtml;
  form.url = GURL(kTestURL);
  form.signon_realm = form.url.DeprecatedGetOriginAsURL().spec();
  form.username_value = kTestUsername;
  form.password_value = PasswordString(kTestPassword);
  form.match_type = affiliations::MatchType::kExact;
  return form;
}

PasswordForm GetTestProxyCredential() {
  PasswordForm form;
  form.scheme = PasswordForm::Scheme::kBasic;
  form.url = GURL(kTestProxyOrigin);
  form.signon_realm = kTestProxySignonRealm;
  form.username_value = kTestUsername;
  form.password_value = PasswordString(kTestPassword);
  return form;
}

StoredCredential MakeStoredCredential(
    std::u16string username,
    std::u16string password,
    PasswordForm::Store store,
    affiliations::MatchType match_type = affiliations::MatchType::kExact) {
  StoredCredential credential;
  credential.username_value = std::move(username);
  credential.password_value = PasswordString(std::move(password));
  credential.in_store = store;
  credential.match_type = match_type;
  return credential;
}

template <typename... Args>
std::vector<StoredCredential> MakeMatches(Args&&... args) {
  std::vector<StoredCredential> matches;
  matches.reserve(sizeof...(args));
  (matches.push_back(std::forward<Args>(args)), ...);
  return matches;
}

struct SameOriginFrameUrlTestCase {
  std::string_view name;
  std::string_view frame_url;
  // When set, the frame's origin is derived from `inherited_origin_url`
  // instead of `frame_url` (e.g., `about:blank` / `about:srcdoc` inheriting an
  // origin).
  std::optional<std::string_view> inherited_origin_url = std::nullopt;
  bool expect_opaque_origin = false;
  std::string_view expected_effective_url;
};

class MockFillingPasswordManagerClient
    : public password_manager::StubPasswordManagerClient {
 public:
  using password_manager::StubPasswordManagerClient::IsFillingEnabled;
  MOCK_METHOD(bool,
              IsFillingEnabled,
              (const url::Origin&, base::optional_ref<const GURL>),
              (const, override));
  MOCK_METHOD(url::Origin, GetLastCommittedOrigin, (), (const, override));
};

}  // namespace

class PasswordManagerUtilTest : public testing::Test {
 public:
  PasswordManagerUtilTest() {
    authenticator_ = std::make_unique<device_reauth::MockDeviceAuthenticator>();
    pref_service_.registry()->RegisterBooleanPref(
        password_manager::prefs::kCredentialsEnableService, true);
    pref_service_.registry()->RegisterBooleanPref(
        password_manager::prefs::kCredentialsEnableAutosignin, true);
#if BUILDFLAG(IS_ANDROID)
    pref_service_.registry()->RegisterBooleanPref(
        password_manager::prefs::kOfferToSavePasswordsEnabledGMS, true);
    pref_service_.registry()->RegisterBooleanPref(
        password_manager::prefs::kAutoSignInEnabledGMS, true);
#endif
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
    pref_service_.registry()->RegisterBooleanPref(
        password_manager::prefs::kHadBiometricsAvailable, false);
    pref_service_.registry()->RegisterBooleanPref(
        password_manager::prefs::kBiometricAuthenticationBeforeFilling, false);
    ON_CALL(mock_client_, GetLocalStatePrefs())
        .WillByDefault(Return(&pref_service_));
    ON_CALL(*authenticator_.get(), CanAuthenticateWithBiometrics)
        .WillByDefault(Return(true));
#endif
    ON_CALL(mock_client_, GetPrefs).WillByDefault(Return(&pref_service_));
    ON_CALL(mock_client_, GetSyncService).WillByDefault(Return(&sync_service_));
  }

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
  void SetBiometricAuthenticationBeforeFilling(bool available) {
    pref_service_.SetBoolean(
        password_manager::prefs::kBiometricAuthenticationBeforeFilling,
        available);
  }
#endif

  void EnableSyncForTestAccount() {
    sync_service_.GetUserSettings()->SetSelectedTypes(
        /*sync_everything=*/false, {syncer::UserSelectableType::kPasswords});
  }

  void DisableSyncFeature() {
    sync_service_.GetUserSettings()->SetSelectedTypes(
        /*sync_everything=*/false, /*types=*/{});
  }

  PrefService* pref_service() { return &pref_service_; }

 protected:
  MockPasswordManagerClient mock_client_;
  std::unique_ptr<device_reauth::MockDeviceAuthenticator> authenticator_;
  TestingPrefServiceSimple pref_service_;
  syncer::TestSyncService sync_service_;
};

TEST(PasswordManagerUtil, GetSignonRealmWithProtocolExcluded) {
  PasswordForm http_form;
  http_form.url = GURL("http://www.google.com/page-1/");
  http_form.signon_realm = "http://www.google.com/";
  EXPECT_EQ(GetSignonRealmWithProtocolExcluded(http_form), "www.google.com/");

  PasswordForm https_form;
  https_form.url = GURL("https://www.google.com/page-1/");
  https_form.signon_realm = "https://www.google.com/";
  EXPECT_EQ(GetSignonRealmWithProtocolExcluded(https_form), "www.google.com/");

  PasswordForm federated_form;
  federated_form.url = GURL("http://localhost:8000/");
  federated_form.signon_realm =
      "federation://localhost/accounts.federation.com";
  EXPECT_EQ(GetSignonRealmWithProtocolExcluded(federated_form),
            "localhost/accounts.federation.com");
}

TEST(PasswordManagerUtil, GetMatchType_Android) {
  PasswordForm form = GetTestAndroidCredential();
  form.match_type = affiliations::MatchType::kAffiliated;

  EXPECT_EQ(GetLoginMatchType::kAffiliated, GetMatchType(form));
}

TEST(PasswordManagerUtil, GetMatchType_Web) {
  PasswordForm form = GetTestCredential();

  form.match_type = affiliations::MatchType::kExact;
  EXPECT_EQ(GetLoginMatchType::kExact, GetMatchType(form));

  form.match_type =
      affiliations::MatchType::kPSL | affiliations::MatchType::kAffiliated;
  EXPECT_EQ(GetLoginMatchType::kAffiliated, GetMatchType(form));

  form.match_type = affiliations::MatchType::kAffiliated;
  EXPECT_EQ(GetLoginMatchType::kAffiliated, GetMatchType(form));

  form.match_type = affiliations::MatchType::kPSL;
  EXPECT_EQ(GetLoginMatchType::kPSL, GetMatchType(form));

  form.match_type = affiliations::MatchType::kGrouped;
  EXPECT_EQ(GetLoginMatchType::kGrouped, GetMatchType(form));
}

TEST(PasswordManagerUtil, FindBestMatches) {
  const base::Time kNow = base::Time::Now();
  const base::Time kYesterday = kNow - base::Days(1);
  const base::Time k2DaysAgo = kNow - base::Days(2);
  const int kNotFound = -1;
  struct TestMatch {
    affiliations::MatchType match_type;
    base::Time date_last_used;
    std::u16string username;
    std::string signon_realm = kTestURL;
  };
  struct TestCase {
    const char* description;
    std::vector<TestMatch> matches;
    int expected_preferred_match_index;
    std::map<std::string, size_t> expected_best_matches_indices;
  } test_cases[] = {
      {"Empty matches", {}, kNotFound, {}},
      {"1 exact match",
       {{.match_type = affiliations::MatchType::kExact,
         .date_last_used = kNow,
         .username = u"u"}},
       /*expected_preferred_match_index=*/0,
       {{"u", 0}}},
      {"1 psl match",
       {{.match_type = affiliations::MatchType::kPSL,
         .date_last_used = kNow,
         .username = u"u"}},
       /*expected_preferred_match_index=*/0,
       {{"u", 0}}},
      {"2 matches with the same username",
       {{.match_type = affiliations::MatchType::kExact,
         .date_last_used = kNow,
         .username = u"u"},
        {.match_type = affiliations::MatchType::kExact,
         .date_last_used = kYesterday,
         .username = u"u"}},
       /*expected_preferred_match_index=*/0,
       {{"u", 0}}},
      {"2 matches with different usernames, most recently used taken",
       {{.match_type = affiliations::MatchType::kExact,
         .date_last_used = kNow,
         .username = u"u1"},
        {.match_type = affiliations::MatchType::kExact,
         .date_last_used = kYesterday,
         .username = u"u2"}},
       /*expected_preferred_match_index=*/0,
       {{"u1", 0}, {"u2", 1}}},
      {"2 matches with different usernames, exact match taken",
       {{.match_type = affiliations::MatchType::kExact,
         .date_last_used = kYesterday,
         .username = u"u1"},
        {.match_type = affiliations::MatchType::kPSL,
         .date_last_used = kNow,
         .username = u"u2"}},
       /*expected_preferred_match_index=*/0,
       {{"u1", 0}, {"u2", 1}}},
      {"8 matches, 3 usernames",
       {{.match_type = affiliations::MatchType::kExact,
         .date_last_used = kYesterday,
         .username = u"u2"},
        {.match_type = affiliations::MatchType::kPSL,
         .date_last_used = kYesterday,
         .username = u"u3"},
        {.match_type = affiliations::MatchType::kPSL,
         .date_last_used = kYesterday,
         .username = u"u1"},
        {.match_type = affiliations::MatchType::kExact,
         .date_last_used = k2DaysAgo,
         .username = u"u3"},
        {.match_type = affiliations::MatchType::kPSL,
         .date_last_used = kNow,
         .username = u"u1"},
        {.match_type = affiliations::MatchType::kExact,
         .date_last_used = kNow,
         .username = u"u2"},
        {.match_type = affiliations::MatchType::kPSL,
         .date_last_used = kYesterday,
         .username = u"u3"},
        {.match_type = affiliations::MatchType::kExact,
         .date_last_used = k2DaysAgo,
         .username = u"u1"}},
       /*expected_preferred_match_index=*/5,
       {{"u1", 7}, {"u2", 5}, {"u3", 3}}},
      {"Affiliated Android app and exact matches, exact match taken",
       {{.match_type = affiliations::MatchType::kAffiliated,
         .date_last_used = kNow,
         .username = u"uAndroid",
         .signon_realm = kTestAndroidRealm},
        {.match_type = affiliations::MatchType::kExact,
         .date_last_used = kYesterday,
         .username = u"uExact"}},
       /*expected_preferred_match_index=*/1,
       {{"uExact", 1}, {"uAndroid", 0}}},
      {"Affiliated Android app and affiliated website matches, most recently "
       "used taken",
       {{.match_type = affiliations::MatchType::kAffiliated,
         .date_last_used = kYesterday,
         .username = u"uAffiliatedAndroid",
         .signon_realm = kTestAndroidRealm},
        {.match_type = affiliations::MatchType::kAffiliated,
         .date_last_used = kNow,
         .username = u"uAffiliatedWebsite"}},
       /*expected_preferred_match_index=*/1,
       {{"uAffiliatedWebsite", 1}, {"uAffiliatedAndroid", 0}}},
  };

  for (const TestCase& test_case : test_cases) {
    SCOPED_TRACE(testing::Message("Test description: ")
                 << test_case.description);
    // Convert TestMatch to StoredCredential.
    std::vector<StoredCredential> matches;
    for (const TestMatch& match : test_case.matches) {
      StoredCredential cred;
      cred.match_type = match.match_type;
      cred.signon_realm = match.signon_realm;
      cred.date_last_used = match.date_last_used;
      cred.username_value = match.username;
      matches.push_back(std::move(cred));
    }

    // TODO(crbug.com/343879843) Copy is needed as FindBestMatches mutates its
    // parameter. This is okay for FormFetcher logic, but not good for a
    // standalone function. To be fixed with moving FindBestMatches into
    // FormFetcher.
    auto copy_matches =
        base::ToVector(matches, &password_manager::CloneStoredCredential);

    std::vector<StoredCredential> best_matches = FindBestMatches(copy_matches);

    const StoredCredential* preferred_match = nullptr;
    if (!best_matches.empty()) {
      preferred_match = &best_matches[0];
    }

    if (test_case.expected_preferred_match_index == kNotFound) {
      // Case of empty |matches|.
      EXPECT_FALSE(preferred_match);
      EXPECT_TRUE(best_matches.empty());
    } else {
      // Check |preferred_match|.
      EXPECT_EQ(matches[test_case.expected_preferred_match_index],
                *preferred_match);
      // Check best matches.
      ASSERT_EQ(test_case.expected_best_matches_indices.size(),
                best_matches.size());

      for (const StoredCredential& match : best_matches) {
        std::string username = base::UTF16ToUTF8(match.username_value);
        ASSERT_NE(test_case.expected_best_matches_indices.end(),
                  test_case.expected_best_matches_indices.find(username));
        size_t expected_index =
            test_case.expected_best_matches_indices.at(username);
        size_t actual_index = std::distance(
            matches.begin(),
            std::ranges::find_if(matches, [&match](const auto& non_federated) {
              return non_federated == match;
            }));
        EXPECT_EQ(expected_index, actual_index);
      }
    }
  }
}

TEST(PasswordManagerUtil, FindBestMatchesInProfileAndAccountStores) {
  const std::u16string kUsername1 = u"Username1";
  const std::u16string kPassword1 = u"Password1";
  const std::u16string kUsername2 = u"Username2";
  const std::u16string kPassword2 = u"Password2";

  StoredCredential form;
  form.match_type = affiliations::MatchType::kExact;
  form.date_last_used = base::Time::Now();

  // Add the same credentials in account and profile stores.
  StoredCredential account_form1(password_manager::CloneStoredCredential(form));
  account_form1.username_value = kUsername1;
  account_form1.password_value = PasswordString(std::u16string(kPassword1));
  account_form1.in_store = PasswordForm::Store::kAccountStore;

  StoredCredential profile_form1(
      password_manager::CloneStoredCredential(account_form1));
  profile_form1.in_store = PasswordForm::Store::kProfileStore;

  // Add the credentials for the same username in account and profile stores but
  // with different passwords.
  StoredCredential account_form2(password_manager::CloneStoredCredential(form));
  account_form2.username_value = kUsername2;
  account_form2.password_value = PasswordString(std::u16string(kPassword1));
  account_form2.in_store = PasswordForm::Store::kAccountStore;

  StoredCredential profile_form2(
      password_manager::CloneStoredCredential(account_form2));
  profile_form2.password_value = PasswordString(std::u16string(kPassword2));
  profile_form2.in_store = PasswordForm::Store::kProfileStore;

  PasswordForm expected_account_form1 =
      password_manager::ToPasswordForm(account_form1);
  expected_account_form1.in_store =
      password_manager::PasswordForm::Store::kProfileStore |
      password_manager::PasswordForm::Store::kAccountStore;

  PasswordForm expected_account_form2 =
      password_manager::ToPasswordForm(account_form2);
  PasswordForm expected_profile_form1 =
      password_manager::ToPasswordForm(profile_form1);
  PasswordForm expected_profile_form2 =
      password_manager::ToPasswordForm(profile_form2);

  std::vector<StoredCredential> matches;
  matches.push_back(std::move(account_form1));
  matches.push_back(std::move(profile_form1));
  matches.push_back(std::move(account_form2));
  matches.push_back(std::move(profile_form2));

  std::vector<StoredCredential> best_matches = FindBestMatches(matches);
  EXPECT_EQ(best_matches.size(), 3U);
  EXPECT_THAT(best_matches,
              testing::Contains(password_manager::EqStoredCredential(
                  expected_account_form1)));
  EXPECT_THAT(best_matches,
              testing::Contains(password_manager::EqStoredCredential(
                  expected_account_form2)));
  EXPECT_THAT(best_matches,
              Not(testing::Contains(password_manager::EqStoredCredential(
                  expected_profile_form1))));
  EXPECT_THAT(best_matches,
              testing::Contains(password_manager::EqStoredCredential(
                  expected_profile_form2)));
}

TEST(PasswordManagerUtil, GetMatchForUpdating_MatchUsername) {
  StoredCredential stored =
      password_manager::FromPasswordForm(GetTestCredential());
  stored.match_type = affiliations::MatchType::kExact;
  PasswordForm parsed = GetTestCredential();
  parsed.password_value = PasswordString(u"new_password");

  EXPECT_EQ(&stored, GetMatchForUpdating(parsed, {&stored}));
}

TEST(PasswordManagerUtil, GetMatchForUpdating_RejectUnknownUsername) {
  StoredCredential stored =
      password_manager::FromPasswordForm(GetTestCredential());
  stored.match_type = affiliations::MatchType::kExact;
  PasswordForm parsed = GetTestCredential();
  parsed.username_value = u"other_username";

  EXPECT_EQ(nullptr, GetMatchForUpdating(parsed, {&stored}));
}

TEST(PasswordManagerUtil, GetMatchForUpdating_FederatedCredential) {
  StoredCredential stored =
      password_manager::FromPasswordForm(GetTestCredential());
  stored.match_type = affiliations::MatchType::kExact;
  PasswordForm parsed = GetTestCredential();
  parsed.password_value = PasswordString(std::u16string());
  parsed.federation_origin = url::SchemeHostPort(GURL(kTestFederationURL));

  EXPECT_EQ(nullptr, GetMatchForUpdating(parsed, {&stored}));
}

TEST(PasswordManagerUtil, GetMatchForUpdating_MatchUsernamePSL) {
  StoredCredential stored =
      password_manager::FromPasswordForm(GetTestCredential());
  stored.match_type = affiliations::MatchType::kPSL;
  PasswordForm parsed = GetTestCredential();

  EXPECT_EQ(&stored, GetMatchForUpdating(parsed, {&stored}));
}

TEST(PasswordManagerUtil, GetMatchForUpdating_MatchUsernamePSLAnotherPassword) {
  StoredCredential stored =
      password_manager::FromPasswordForm(GetTestCredential());
  stored.match_type = affiliations::MatchType::kPSL;
  PasswordForm parsed = GetTestCredential();
  parsed.password_value = PasswordString(u"new_password");

  EXPECT_EQ(nullptr, GetMatchForUpdating(parsed, {&stored}));
}

TEST(PasswordManagerUtil,
     GetMatchForUpdating_PasswordChangeCredentialPSLAnotherPassword) {
  StoredCredential stored =
      password_manager::FromPasswordForm(GetTestCredential());
  stored.match_type = affiliations::MatchType::kPSL;
  PasswordForm parsed = GetTestCredential();
  parsed.password_value = PasswordString(u"new_password");
  parsed.type = PasswordForm::Type::kChangeSubmission;

  EXPECT_EQ(&stored, GetMatchForUpdating(parsed, {&stored}));
}

TEST(PasswordManagerUtil,
     GetMatchForUpdating_PasswordChangeCredentialGroupedAnotherPassword) {
  StoredCredential stored =
      password_manager::FromPasswordForm(GetTestCredential());
  stored.match_type = affiliations::MatchType::kGrouped;
  PasswordForm parsed = GetTestCredential();
  parsed.password_value = PasswordString(u"new_password");
  parsed.type = PasswordForm::Type::kChangeSubmission;

  EXPECT_EQ(nullptr, GetMatchForUpdating(parsed, {&stored}));
}

TEST(PasswordManagerUtil,
     GetMatchForUpdating_MatchUsernamePSLNewPasswordKnown) {
  StoredCredential stored =
      password_manager::FromPasswordForm(GetTestCredential());
  stored.match_type = affiliations::MatchType::kPSL;
  PasswordForm parsed = GetTestCredential();
  parsed.new_password_value = parsed.password_value;
  parsed.password_value.clear();

  EXPECT_EQ(&stored, GetMatchForUpdating(parsed, {&stored}));
}

TEST(PasswordManagerUtil,
     GetMatchForUpdating_MatchUsernamePSLNewPasswordUnknown) {
  StoredCredential stored =
      password_manager::FromPasswordForm(GetTestCredential());
  stored.match_type = affiliations::MatchType::kPSL;
  PasswordForm parsed = GetTestCredential();
  parsed.new_password_value = PasswordString(u"new_password");
  parsed.password_value.clear();

  EXPECT_EQ(nullptr, GetMatchForUpdating(parsed, {&stored}));
}

TEST(PasswordManagerUtil, GetMatchForUpdating_EmptyUsernameFindByPassword) {
  StoredCredential stored =
      password_manager::FromPasswordForm(GetTestCredential());
  PasswordForm parsed = GetTestCredential();
  parsed.username_value.clear();

  EXPECT_EQ(&stored, GetMatchForUpdating(parsed, {&stored}));
}

TEST(PasswordManagerUtil, GetMatchForUpdating_EmptyUsernameFindByPasswordPSL) {
  StoredCredential stored =
      password_manager::FromPasswordForm(GetTestCredential());
  stored.match_type = affiliations::MatchType::kPSL;
  PasswordForm parsed = GetTestCredential();
  parsed.username_value.clear();

  EXPECT_EQ(&stored, GetMatchForUpdating(parsed, {&stored}));
}

TEST(PasswordManagerUtil, GetMatchForUpdating_EmptyUsernameCMAPI) {
  StoredCredential stored =
      password_manager::FromPasswordForm(GetTestCredential());
  PasswordForm parsed = GetTestCredential();
  parsed.username_value.clear();
  parsed.type = PasswordForm::Type::kApi;

  // In case of the Credential Management API we know for sure that the site
  // meant empty username. Don't try any other heuristics.
  EXPECT_EQ(nullptr, GetMatchForUpdating(parsed, {&stored}));
}

TEST(PasswordManagerUtil, GetMatchForUpdating_EmptyUsernamePickFirst) {
  StoredCredential stored1 =
      password_manager::FromPasswordForm(GetTestCredential());
  stored1.username_value = u"Adam";
  stored1.password_value = PasswordString(u"Adam_password");
  StoredCredential stored2 =
      password_manager::FromPasswordForm(GetTestCredential());
  stored2.username_value = u"Ben";
  stored2.password_value = PasswordString(u"Ben_password");
  StoredCredential stored3 =
      password_manager::FromPasswordForm(GetTestCredential());
  stored3.username_value = u"Cindy";
  stored3.password_value = PasswordString(u"Cindy_password");

  PasswordForm parsed = GetTestCredential();
  parsed.username_value.clear();

  // The first credential is picked (arbitrarily).
  EXPECT_EQ(&stored3,
            GetMatchForUpdating(parsed, {&stored3, &stored2, &stored1}));
}

TEST(PasswordManagerUtil,
     GetMatchForUpdating_EmptyUsernamePreferMatchingPasswordAndRank) {
  const base::Time kNow = base::Time::Now();
  const base::Time kYesterday = kNow - base::Days(1);

  StoredCredential stored1 =
      password_manager::FromPasswordForm(GetTestCredential());
  stored1.username_value = u"MyUsername";
  stored1.password_value = PasswordString(u"MyPassword2");
  stored1.date_last_used = kYesterday;
  stored1.match_type = affiliations::MatchType::kExact;

  StoredCredential stored2 =
      password_manager::FromPasswordForm(GetTestCredential());
  stored2.username_value = u"";
  stored2.password_value = PasswordString(u"MyPassword1");
  stored2.date_last_used = kYesterday;
  stored2.match_type = affiliations::MatchType::kExact;

  StoredCredential stored3 =
      password_manager::FromPasswordForm(GetTestCredential());
  stored3.username_value = u"OtherUsername";
  stored3.password_value = PasswordString(u"MyPassword2");
  stored3.date_last_used = kNow;
  stored3.match_type = affiliations::MatchType::kExact;

  PasswordForm parsed = GetTestCredential();
  parsed.username_value.clear();
  parsed.password_value = PasswordString(u"MyPassword2");

  // stored3 has same match type as stored1 but is newer.
  EXPECT_EQ(&stored3,
            GetMatchForUpdating(parsed, {&stored1, &stored2, &stored3}));

  // Now, let's test MatchType ranking.
  // stored1: MatchType::kExact, DateLastUsed: Yesterday
  // stored3: MatchType::kPSL, DateLastUsed: Now
  // Even though stored3 is newer, stored1 is exact and should be preferred.
  stored3.match_type = affiliations::MatchType::kPSL;
  EXPECT_EQ(&stored1,
            GetMatchForUpdating(parsed, {&stored1, &stored2, &stored3}));
}

TEST(PasswordManagerUtil,
     GetMatchForUpdating_EmptyUsernameManualInputNewPassword) {
  StoredCredential stored =
      password_manager::FromPasswordForm(GetTestCredential());
  stored.username_value = u"Adam";
  stored.password_value = PasswordString(u"Adam_password");

  PasswordForm parsed = GetTestCredential();
  parsed.username_value.clear();

  EXPECT_EQ(nullptr,
            GetMatchForUpdating(parsed, {&stored},
                                /* username_updated_in_bubble */ true));
}

TEST(PasswordManagerUtil, MakeNormalizedBlocklistedForm_Android) {
  PasswordForm blocklisted_credential = MakeNormalizedBlocklistedForm(
      password_manager::PasswordFormDigest(GetTestAndroidCredential()));
  EXPECT_TRUE(blocklisted_credential.blocked_by_user);
  EXPECT_EQ(PasswordForm::Scheme::kHtml, blocklisted_credential.scheme);
  EXPECT_EQ(kTestAndroidRealm, blocklisted_credential.signon_realm);
  EXPECT_EQ(GURL(kTestAndroidRealm), blocklisted_credential.url);
}

TEST(PasswordManagerUtil, MakeNormalizedBlocklistedForm_Html) {
  PasswordForm blocklisted_credential = MakeNormalizedBlocklistedForm(
      password_manager::PasswordFormDigest(GetTestCredential()));
  EXPECT_TRUE(blocklisted_credential.blocked_by_user);
  EXPECT_EQ(PasswordForm::Scheme::kHtml, blocklisted_credential.scheme);
  EXPECT_EQ(GURL(kTestURL).DeprecatedGetOriginAsURL().spec(),
            blocklisted_credential.signon_realm);
  EXPECT_EQ(GURL(kTestURL).DeprecatedGetOriginAsURL(),
            blocklisted_credential.url);
}

TEST(PasswordManagerUtil, MakeNormalizedBlocklistedForm_Proxy) {
  PasswordForm blocklisted_credential = MakeNormalizedBlocklistedForm(
      password_manager::PasswordFormDigest(GetTestProxyCredential()));
  EXPECT_TRUE(blocklisted_credential.blocked_by_user);
  EXPECT_EQ(PasswordForm::Scheme::kBasic, blocklisted_credential.scheme);
  EXPECT_EQ(kTestProxySignonRealm, blocklisted_credential.signon_realm);
  EXPECT_EQ(GURL(kTestProxyOrigin), blocklisted_credential.url);
}

TEST(PasswordManagerUtil, ManualGeneration) {
  MockPasswordManagerClient mock_client;

  EXPECT_CALL(mock_client, GeneratePassword(PasswordGenerationType::kManual));

  UserTriggeredManualGenerationFromContextMenu(&mock_client, nullptr);
}

TEST(PasswordManagerUtil, AvoidOverlappingAutofillMenuAndManualGeneration) {
  base::test::TaskEnvironment task_environment;
  password_manager::StubPasswordManagerClient stub_password_client;
  autofill::TestAutofillClient test_autofill_client;
  testing::NiceMock<autofill::MockAutofillSuggestionDelegate> mock_delegate;
  ON_CALL(mock_delegate, GetMainFillingProduct)
      .WillByDefault(testing::Return(autofill::FillingProduct::kPassword));

  test_autofill_client.ShowAutofillSuggestions(
      autofill::AutofillClient::PopupOpenArgs(), mock_delegate.GetWeakPtr());
  test_autofill_client.ShowAutofillFieldIphForFeature(
      autofill::FormFieldData(),
      autofill::AutofillClient::IphFeature::kAutofillAi);

  ASSERT_TRUE(test_autofill_client.IsShowingAutofillPopup());
  ASSERT_TRUE(test_autofill_client.IsShowingAutofillAiIph());

  UserTriggeredManualGenerationFromContextMenu(&stub_password_client,
                                               &test_autofill_client);
  EXPECT_EQ(test_autofill_client.popup_hiding_reason(),
            autofill::SuggestionHidingReason::
                kOverlappingWithPasswordGenerationPopup);
  EXPECT_FALSE(test_autofill_client.IsShowingAutofillAiIph());
}

TEST(PasswordManagerUtil, StripAuthAndParams) {
  GURL url = GURL("https://login:password@example.com/login/?param=value#ref");
  EXPECT_EQ(GURL("https://example.com/login/"), StripAuthAndParams(url));
}

TEST(PasswordManagerUtil, ConstructGURLWithScheme) {
  std::vector<std::pair<std::string, GURL>> test_cases = {
      {"example.com", GURL("https://example.com")},
      {"127.0.0.1", GURL("http://127.0.0.1")},
      {"file:///Test/example.html", GURL("file:///Test/example.html")},
      {"https://www.example.com", GURL("https://www.example.com")},
      {"example", GURL("https://example")}};
  for (const auto& test_case : test_cases) {
    EXPECT_EQ(test_case.second, ConstructGURLWithScheme(test_case.first));
  }
}

TEST(PasswordManagerUtil, GetSignonRealm) {
  std::vector<std::pair<GURL, std::string>> test_cases = {
      {GURL("http://example.com/"), "http://example.com/"},
      {GURL("http://example.com/signup"), "http://example.com/"},
      {GURL("https://google.com/auth?a=1#b"), "https://google.com/"},
      {GURL("https://username:password@google.com/"), "https://google.com/"}};
  for (const auto& test_case : test_cases) {
    EXPECT_EQ(test_case.second, GetSignonRealm(test_case.first));
  }
}

TEST(PasswordManagerUtil, FindLoginWithChangedPassword) {
  PasswordForm submitted_form;
  submitted_form.username_value = u"username";
  submitted_form.password_value = PasswordString(u"password");
  PasswordForm backup_password_match(submitted_form);
  backup_password_match.SetPasswordBackupNote(u"backup_password");
  backup_password_match.type =
      password_manager::PasswordForm::Type::kChangeSubmission;
  auto form_manager = std::make_unique<
      testing::StrictMock<password_manager::MockPasswordFormManagerForUI>>();
  EXPECT_CALL(*form_manager, GetBestMatches())
      .WillOnce(testing::Return(password_manager::FromPasswordForms(
          std::vector<PasswordForm>{backup_password_match})));
  EXPECT_CALL(*form_manager, GetPendingCredentials())
      .WillOnce(testing::ReturnRef(submitted_form));

  EXPECT_EQ(*FindChangedPasswordLoginWithBackup(*form_manager.get()),
            backup_password_match);
}

TEST_F(PasswordManagerUtilTest, IsAbleToSavePasswords_Syncing) {
  EnableSyncForTestAccount();

  scoped_refptr<password_manager::MockPasswordStoreInterface> account_store(
      new password_manager::MockPasswordStoreInterface);
  scoped_refptr<password_manager::MockPasswordStoreInterface> profile_store(
      new password_manager::MockPasswordStoreInterface);
  EXPECT_CALL(mock_client_, GetAccountPasswordStore)
      .WillRepeatedly(testing::Return(account_store.get()));
  EXPECT_CALL(mock_client_, GetProfilePasswordStore)
      .WillRepeatedly(testing::Return(profile_store.get()));

  password_manager::MockPasswordStoreInterface* used_store =
      profile_store.get();
  password_manager::MockPasswordStoreInterface* unused_store =
      account_store.get();
#if BUILDFLAG(IS_ANDROID)
  // On Android, users with ConsentLevel::kSync save to the account store
  // instead of the profile store. See go/upm-local-passwords for context
  // (sorry, Googlers only).
  std::swap(used_store, unused_store);
#endif
  EXPECT_CALL(*used_store, GetError)
      .WillOnce(Return(password_manager::ActionableError::kNoError));
  EXPECT_CALL(*unused_store, GetError).Times(0);

  EXPECT_TRUE(IsAbleToSavePasswords(&mock_client_));

  EXPECT_CALL(*used_store, GetError)
      .WillOnce(Return(password_manager::ActionableError::kInactionable));

  EXPECT_FALSE(IsAbleToSavePasswords(&mock_client_));
}

TEST_F(PasswordManagerUtilTest, IsAbleToSavePasswords_NotSyncing) {
  DisableSyncFeature();

  scoped_refptr<password_manager::MockPasswordStoreInterface> account_store(
      new password_manager::MockPasswordStoreInterface);
  scoped_refptr<password_manager::MockPasswordStoreInterface> profile_store(
      new password_manager::MockPasswordStoreInterface);
  EXPECT_CALL(mock_client_, GetAccountPasswordStore)
      .WillRepeatedly(testing::Return(account_store.get()));
  EXPECT_CALL(mock_client_, GetProfilePasswordStore)
      .WillRepeatedly(testing::Return(profile_store.get()));

  EXPECT_CALL(*profile_store, GetError)
      .WillOnce(Return(password_manager::ActionableError::kNoError));
  EXPECT_CALL(*account_store, GetError).Times(0);

  EXPECT_TRUE(IsAbleToSavePasswords(&mock_client_));

  EXPECT_CALL(*profile_store, GetError)
      .WillOnce(Return(password_manager::ActionableError::kInactionable));

  EXPECT_FALSE(IsAbleToSavePasswords(&mock_client_));
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
struct RecoverableErrorPreventsFromSavingTestCase {
  std::string name;
  // It might be that the credential is updated in both stores. In this case
  // `password_store_for_saving` will be the enum value with both bits set (the
  // account and the profile store bits). This approach replicates the
  // behavior of `GetPasswordStoreForSaving()`.
  PasswordForm::Store password_store_for_saving;
  password_manager::ActionableError profile_store_error;
  password_manager::ActionableError account_store_error;
  std::optional<password_manager::ActionableError> expected_error;
};

class PasswordManagerUtilRecoverableErrorPreventsFromSavingTestBase
    : public testing::Test {
 protected:
  PasswordManagerUtilRecoverableErrorPreventsFromSavingTestBase() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {password_manager::features::kPasswordSaveInContextErrorResolution,
         password_manager::features::
             kPasswordSaveInContextPassphraseErrorResolution},
        /*disabled_features=*/{});
    ON_CALL(client_, GetSyncService())
        .WillByDefault(testing::Return(&sync_service_));
    mock_profile_store_ =
        base::MakeRefCounted<password_manager::MockPasswordStoreInterface>();
    mock_account_store_ =
        base::MakeRefCounted<password_manager::MockPasswordStoreInterface>();
    EXPECT_CALL(client_, GetProfilePasswordStore())
        .WillRepeatedly(Return(mock_profile_store_.get()));
    EXPECT_CALL(client_, GetAccountPasswordStore())
        .WillRepeatedly(Return(mock_account_store_.get()));
    EnableSyncForTestAccount();
  }
  ~PasswordManagerUtilRecoverableErrorPreventsFromSavingTestBase() override =
      default;

  void EnableSyncForTestAccount() {
    sync_service_.GetUserSettings()->SetSelectedTypes(
        /*sync_everything=*/false,
        /*types=*/{syncer::UserSelectableType::kPasswords});
  }

  std::unique_ptr<
      testing::NiceMock<password_manager::MockPasswordFormManagerForUI>>
  CreateFormManagerForStore(PasswordForm::Store store_for_saving) {
    auto form_manager = std::make_unique<
        testing::NiceMock<password_manager::MockPasswordFormManagerForUI>>();
    EXPECT_CALL(*form_manager, GetPasswordStoreForSaving)
        .WillRepeatedly(Return(store_for_saving));
    EXPECT_CALL(*form_manager, GetPendingCredentials())
        .WillRepeatedly(testing::ReturnRef(dummy_form_));
    return form_manager;
  }

  base::test::ScopedFeatureList feature_list_;
  syncer::TestSyncService sync_service_;
  MockPasswordManagerClient client_;
  scoped_refptr<password_manager::MockPasswordStoreInterface>
      mock_profile_store_;
  scoped_refptr<password_manager::MockPasswordStoreInterface>
      mock_account_store_;
  PasswordForm dummy_form_;
};

class PasswordManagerUtilRecoverableErrorPreventsFromSavingTest
    : public PasswordManagerUtilRecoverableErrorPreventsFromSavingTestBase,
      public testing::WithParamInterface<
          RecoverableErrorPreventsFromSavingTestCase> {};

TEST_P(PasswordManagerUtilRecoverableErrorPreventsFromSavingTest,
       GetRecoverableErrorBlockingPasswordSaving) {
  const RecoverableErrorPreventsFromSavingTestCase& test_case = GetParam();
  std::unique_ptr<
      testing::NiceMock<password_manager::MockPasswordFormManagerForUI>>
      form_manager =
          CreateFormManagerForStore(test_case.password_store_for_saving);

  EXPECT_CALL(*mock_profile_store_, GetError())
      .WillRepeatedly(Return(test_case.profile_store_error));
  EXPECT_CALL(*mock_account_store_, GetError())
      .WillRepeatedly(Return(test_case.account_store_error));

  EXPECT_EQ(
      GetRecoverableErrorBlockingPasswordSaving(&client_, form_manager.get()),
      test_case.expected_error);
  EXPECT_EQ(IsSavingBlockedByTrustedVaultError(&client_, form_manager.get()),
            test_case.expected_error ==
                password_manager::ActionableError::kTrustedVaultKeyNeeded);
}

const RecoverableErrorPreventsFromSavingTestCase
    kRecoverableErrorPreventsFromSavingTestCases[] = {
        {"NoError", PasswordForm::Store::kProfileStore,
         password_manager::ActionableError::kNoError,
         password_manager::ActionableError::kNoError, std::nullopt},
        {"InactionableError", PasswordForm::Store::kProfileStore,
         password_manager::ActionableError::kInactionable,
         password_manager::ActionableError::kNoError, std::nullopt},
        {"ProfileStoreBlockedByTrustedVault",
         PasswordForm::Store::kProfileStore,
         password_manager::ActionableError::kTrustedVaultKeyNeeded,
         password_manager::ActionableError::kNoError,
         password_manager::ActionableError::kTrustedVaultKeyNeeded},
        {"AccountStoreBlockedByTrustedVault",
         PasswordForm::Store::kAccountStore,
         password_manager::ActionableError::kNoError,
         password_manager::ActionableError::kTrustedVaultKeyNeeded,
         password_manager::ActionableError::kTrustedVaultKeyNeeded},
        {"BothStoresBlockedByTrustedVault",
         PasswordForm::Store::kProfileStore |
             PasswordForm::Store::kAccountStore,
         password_manager::ActionableError::kTrustedVaultKeyNeeded,
         password_manager::ActionableError::kTrustedVaultKeyNeeded,
         password_manager::ActionableError::kTrustedVaultKeyNeeded},
        {"TrustedVaultAndInactionableError",
         PasswordForm::Store::kProfileStore |
             PasswordForm::Store::kAccountStore,
         password_manager::ActionableError::kTrustedVaultKeyNeeded,
         password_manager::ActionableError::kInactionable, std::nullopt},
        {"ProfileStoreBlockedByPassphrase", PasswordForm::Store::kProfileStore,
         password_manager::ActionableError::kNeedsPassphrase,
         password_manager::ActionableError::kNoError,
         password_manager::ActionableError::kNeedsPassphrase},
        {"AccountStoreBlockedByPassphrase", PasswordForm::Store::kAccountStore,
         password_manager::ActionableError::kNoError,
         password_manager::ActionableError::kNeedsPassphrase,
         password_manager::ActionableError::kNeedsPassphrase},
        {"BothStoresBlockedByPassphrase",
         PasswordForm::Store::kProfileStore |
             PasswordForm::Store::kAccountStore,
         password_manager::ActionableError::kNeedsPassphrase,
         password_manager::ActionableError::kNeedsPassphrase,
         password_manager::ActionableError::kNeedsPassphrase},
        {"PassphraseAndInactionableError",
         PasswordForm::Store::kProfileStore |
             PasswordForm::Store::kAccountStore,
         password_manager::ActionableError::kNeedsPassphrase,
         password_manager::ActionableError::kInactionable, std::nullopt},
};

INSTANTIATE_TEST_SUITE_P(
    All,
    PasswordManagerUtilRecoverableErrorPreventsFromSavingTest,
    testing::ValuesIn(kRecoverableErrorPreventsFromSavingTestCases),
    [](const testing::TestParamInfo<RecoverableErrorPreventsFromSavingTestCase>&
           info) { return info.param.name; });

TEST_F(PasswordManagerUtilRecoverableErrorPreventsFromSavingTestBase,
       PasswordSyncDisabled) {
  sync_service_.GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, /*types=*/{});
  std::unique_ptr<
      testing::NiceMock<password_manager::MockPasswordFormManagerForUI>>
      form_manager =
          CreateFormManagerForStore(PasswordForm::Store::kProfileStore);

  EXPECT_CALL(*mock_profile_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kTrustedVaultKeyNeeded));
  EXPECT_FALSE(
      IsSavingBlockedByTrustedVaultError(&client_, form_manager.get()));
  EXPECT_EQ(
      GetRecoverableErrorBlockingPasswordSaving(&client_, form_manager.get()),
      std::nullopt);

  EXPECT_CALL(*mock_profile_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kNeedsPassphrase));
  EXPECT_FALSE(
      IsSavingBlockedByTrustedVaultError(&client_, form_manager.get()));
  EXPECT_EQ(
      GetRecoverableErrorBlockingPasswordSaving(&client_, form_manager.get()),
      std::nullopt);
}

TEST_F(PasswordManagerUtilRecoverableErrorPreventsFromSavingTestBase,
       LocalPasswordUpdate) {
  testing::NiceMock<password_manager::MockPasswordFormManagerForUI>
      form_manager;
  EXPECT_CALL(form_manager, IsPasswordUpdate()).WillRepeatedly(Return(true));
  EXPECT_CALL(form_manager,
              IsUpdateAffectingPasswordsStoredInTheGoogleAccount())
      .WillRepeatedly(Return(false));

  EXPECT_FALSE(IsSavingBlockedByTrustedVaultError(&client_, &form_manager));
  EXPECT_EQ(GetRecoverableErrorBlockingPasswordSaving(&client_, &form_manager),
            std::nullopt);
}

TEST_F(PasswordManagerUtilRecoverableErrorPreventsFromSavingTestBase,
       NullFormManager) {
  EXPECT_FALSE(
      IsSavingBlockedByTrustedVaultError(&client_, /*form_manager=*/nullptr));
  EXPECT_EQ(GetRecoverableErrorBlockingPasswordSaving(&client_,
                                                      /*form_manager=*/nullptr),
            std::nullopt);
}

TEST_F(PasswordManagerUtilRecoverableErrorPreventsFromSavingTestBase,
       TrustedVaultFeatureDisabled) {
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitAndDisableFeature(
      password_manager::features::kPasswordSaveInContextErrorResolution);

  std::unique_ptr<
      testing::NiceMock<password_manager::MockPasswordFormManagerForUI>>
      single_store_form_manager =
          CreateFormManagerForStore(PasswordForm::Store::kProfileStore);
  EXPECT_CALL(*mock_profile_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kTrustedVaultKeyNeeded));
  EXPECT_FALSE(IsSavingBlockedByTrustedVaultError(
      &client_, single_store_form_manager.get()));
  EXPECT_EQ(GetRecoverableErrorBlockingPasswordSaving(
                &client_, single_store_form_manager.get()),
            std::nullopt);

  EXPECT_CALL(*mock_profile_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kNeedsPassphrase));
  EXPECT_EQ(GetRecoverableErrorBlockingPasswordSaving(
                &client_, single_store_form_manager.get()),
            password_manager::ActionableError::kNeedsPassphrase);

  std::unique_ptr<
      testing::NiceMock<password_manager::MockPasswordFormManagerForUI>>
      both_stores_form_manager =
          CreateFormManagerForStore(PasswordForm::Store::kProfileStore |
                                    PasswordForm::Store::kAccountStore);
  EXPECT_CALL(*mock_profile_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kTrustedVaultKeyNeeded));
  EXPECT_CALL(*mock_account_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kNeedsPassphrase));
  EXPECT_EQ(GetRecoverableErrorBlockingPasswordSaving(
                &client_, both_stores_form_manager.get()),
            std::nullopt);
}

TEST_F(PasswordManagerUtilRecoverableErrorPreventsFromSavingTestBase,
       PassphraseFeatureDisabled) {
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitAndDisableFeature(
      password_manager::features::
          kPasswordSaveInContextPassphraseErrorResolution);

  std::unique_ptr<
      testing::NiceMock<password_manager::MockPasswordFormManagerForUI>>
      single_store_form_manager =
          CreateFormManagerForStore(PasswordForm::Store::kProfileStore);
  EXPECT_CALL(*mock_profile_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kNeedsPassphrase));
  EXPECT_EQ(GetRecoverableErrorBlockingPasswordSaving(
                &client_, single_store_form_manager.get()),
            std::nullopt);

  EXPECT_CALL(*mock_profile_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kTrustedVaultKeyNeeded));
  EXPECT_TRUE(IsSavingBlockedByTrustedVaultError(
      &client_, single_store_form_manager.get()));
  EXPECT_EQ(GetRecoverableErrorBlockingPasswordSaving(
                &client_, single_store_form_manager.get()),
            password_manager::ActionableError::kTrustedVaultKeyNeeded);

  std::unique_ptr<
      testing::NiceMock<password_manager::MockPasswordFormManagerForUI>>
      both_stores_form_manager =
          CreateFormManagerForStore(PasswordForm::Store::kProfileStore |
                                    PasswordForm::Store::kAccountStore);
  EXPECT_CALL(*mock_profile_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kNeedsPassphrase));
  EXPECT_CALL(*mock_account_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kTrustedVaultKeyNeeded));
  EXPECT_FALSE(IsSavingBlockedByTrustedVaultError(
      &client_, both_stores_form_manager.get()));
  EXPECT_EQ(GetRecoverableErrorBlockingPasswordSaving(
                &client_, both_stores_form_manager.get()),
            std::nullopt);
}

TEST_F(PasswordManagerUtilRecoverableErrorPreventsFromSavingTestBase,
       MixedTrustedVaultAndPassphraseErrorsTriggersDcheck) {
  std::unique_ptr<
      testing::NiceMock<password_manager::MockPasswordFormManagerForUI>>
      form_manager =
          CreateFormManagerForStore(PasswordForm::Store::kProfileStore |
                                    PasswordForm::Store::kAccountStore);
  EXPECT_CALL(*mock_profile_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kTrustedVaultKeyNeeded));
  EXPECT_CALL(*mock_account_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kNeedsPassphrase));

  EXPECT_DCHECK_DEATH(
      GetRecoverableErrorBlockingPasswordSaving(&client_, form_manager.get()));
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
class ShouldShowTrustedVaultErrorInAutofillTest : public testing::Test {
 protected:
  ShouldShowTrustedVaultErrorInAutofillTest() {
    feature_list_.InitAndEnableFeature(
        password_manager::features::kPasswordSignInInContextErrorResolution);
    ON_CALL(client_, GetLastCommittedURL)
        .WillByDefault(testing::ReturnRef(test_url_));
    ON_CALL(client_, IsOffTheRecord).WillByDefault(Return(false));
    ON_CALL(client_, GetSyncService())
        .WillByDefault(testing::Return(&sync_service_));
    mock_profile_store_ =
        base::MakeRefCounted<password_manager::MockPasswordStoreInterface>();
    mock_account_store_ =
        base::MakeRefCounted<password_manager::MockPasswordStoreInterface>();
    ON_CALL(client_, GetProfilePasswordStore())
        .WillByDefault(Return(mock_profile_store_.get()));
    ON_CALL(client_, GetAccountPasswordStore())
        .WillByDefault(Return(mock_account_store_.get()));
  }

  base::test::ScopedFeatureList feature_list_;
  GURL test_url_{"https://example.com/login"};
  syncer::TestSyncService sync_service_;
  MockPasswordManagerClient client_;
  scoped_refptr<password_manager::MockPasswordStoreInterface>
      mock_profile_store_;
  scoped_refptr<password_manager::MockPasswordStoreInterface>
      mock_account_store_;
};

TEST_F(ShouldShowTrustedVaultErrorInAutofillTest, FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      password_manager::features::kPasswordSignInInContextErrorResolution);

  EXPECT_CALL(*mock_account_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kTrustedVaultKeyNeeded));
  EXPECT_FALSE(ShouldShowTrustedVaultErrorInAutofill(&client_));
}

TEST_F(ShouldShowTrustedVaultErrorInAutofillTest, NullClient) {
  EXPECT_FALSE(ShouldShowTrustedVaultErrorInAutofill(nullptr));
}

TEST_F(ShouldShowTrustedVaultErrorInAutofillTest, OffTheRecord) {
  EXPECT_CALL(client_, IsOffTheRecord).WillRepeatedly(Return(true));
  EXPECT_CALL(*mock_account_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kTrustedVaultKeyNeeded));
  EXPECT_FALSE(ShouldShowTrustedVaultErrorInAutofill(&client_));
}

TEST_F(ShouldShowTrustedVaultErrorInAutofillTest, ExcludedUrls) {
  EXPECT_CALL(*mock_account_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kTrustedVaultKeyNeeded));

  for (const char* url_str :
       {"https://accounts.google.com/signin", "https://passwords.google.com/",
        "https://www.google.com/", "chrome://password-manager"}) {
    test_url_ = GURL(url_str);
    EXPECT_FALSE(ShouldShowTrustedVaultErrorInAutofill(&client_))
        << "Failed for URL: " << url_str;
  }
}

TEST_F(ShouldShowTrustedVaultErrorInAutofillTest,
       SuppressedOnEmbeddedGoogleSubframe) {
  EXPECT_CALL(*mock_account_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kTrustedVaultKeyNeeded));

  TestPasswordManagerDriver driver(
      GURL("https://accounts.google.com/signin"),
      url::Origin::Create(GURL("https://accounts.google.com")));
  EXPECT_FALSE(ShouldShowTrustedVaultErrorInAutofill(&client_, &driver));
}

TEST_F(ShouldShowTrustedVaultErrorInAutofillTest,
       SuppressedOnOpaqueSubframeOrigin) {
  EXPECT_CALL(*mock_account_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kTrustedVaultKeyNeeded));

  TestPasswordManagerDriver driver(GURL("about:blank"), url::Origin());
  EXPECT_FALSE(ShouldShowTrustedVaultErrorInAutofill(&client_, &driver));
}

TEST_F(ShouldShowTrustedVaultErrorInAutofillTest,
       AllowedOnSameOriginAboutBlankSubframe) {
  EXPECT_CALL(*mock_account_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kTrustedVaultKeyNeeded));

  TestPasswordManagerDriver driver(
      GURL("about:blank"), url::Origin::Create(GURL("https://example.com")));
  EXPECT_TRUE(ShouldShowTrustedVaultErrorInAutofill(&client_, &driver));
}

TEST_F(ShouldShowTrustedVaultErrorInAutofillTest, AccountStoreError) {
  EXPECT_CALL(*mock_account_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kTrustedVaultKeyNeeded));
  EXPECT_CALL(*mock_profile_store_, GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  EXPECT_TRUE(ShouldShowTrustedVaultErrorInAutofill(&client_));
}

TEST_F(ShouldShowTrustedVaultErrorInAutofillTest, ProfileStoreError) {
  EXPECT_CALL(*mock_account_store_, GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  EXPECT_CALL(*mock_profile_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kTrustedVaultKeyNeeded));
  EXPECT_TRUE(ShouldShowTrustedVaultErrorInAutofill(&client_));
}

TEST_F(ShouldShowTrustedVaultErrorInAutofillTest, SyncServiceError) {
  EXPECT_CALL(*mock_account_store_, GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  EXPECT_CALL(*mock_profile_store_, GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  sync_service_.GetUserSettings()->SetTrustedVaultKeyRequired(true);
  EXPECT_TRUE(ShouldShowTrustedVaultErrorInAutofill(&client_));
}

TEST_F(ShouldShowTrustedVaultErrorInAutofillTest, NoError) {
  EXPECT_CALL(*mock_account_store_, GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  EXPECT_CALL(*mock_profile_store_, GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  EXPECT_FALSE(ShouldShowTrustedVaultErrorInAutofill(&client_));
}

TEST_F(ShouldShowTrustedVaultErrorInAutofillTest, PasswordSyncDisabled) {
  // Disable password sync.
  sync_service_.GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, /*types=*/{});

  EXPECT_CALL(*mock_account_store_, GetError())
      .WillRepeatedly(
          Return(password_manager::ActionableError::kTrustedVaultKeyNeeded));
  EXPECT_FALSE(ShouldShowTrustedVaultErrorInAutofill(&client_));
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_WIN) && !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_LINUX) && \
    !BUILDFLAG(IS_CHROMEOS)
TEST(ShouldShowTrustedVaultErrorInAutofillTest, DisabledOnNonDesktopPlatforms) {
  MockPasswordManagerClient client;
  EXPECT_FALSE(ShouldShowTrustedVaultErrorInAutofill(&client));
}
#endif

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
class PasswordManagerUtilTrustedVaultErrorTest
    : public PasswordManagerUtilTest {
 protected:
  PasswordManagerUtilTrustedVaultErrorTest() {
    feature_list_.InitAndEnableFeature(
        password_manager::features::kPasswordSaveInContextErrorResolution);
#if BUILDFLAG(IS_ANDROID)
    base::android::device_info::set_gms_version_code_for_test(
        base::NumberToString(
            password_manager::features::
                kPasswordSaveInContextErrorResolutionMinGmsVersion.Get()));
#endif
  }

  ~PasswordManagerUtilTrustedVaultErrorTest() override {
#if BUILDFLAG(IS_ANDROID)
    base::android::device_info::set_gms_version_code_for_test(
        base::NumberToString(
            password_manager::features::kMinGmsVersionForInFlowZuulRecovery));
#endif
  }

  base::test::ScopedFeatureList feature_list_;
};

#if BUILDFLAG(IS_ANDROID)
TEST_F(PasswordManagerUtilTrustedVaultErrorTest,
       IsSavingBlockedByTrustedVaultError_GmsCoreVersionCheck) {
  EnableSyncForTestAccount();

  auto account_store =
      base::MakeRefCounted<password_manager::MockPasswordStoreInterface>();
  EXPECT_CALL(mock_client_, GetAccountPasswordStore)
      .WillRepeatedly(Return(account_store.get()));
  EXPECT_CALL(*account_store, GetError)
      .WillRepeatedly(Return(ActionableError::kTrustedVaultKeyNeeded));

  // Minimum supported version should succeed.
  base::android::device_info::set_gms_version_code_for_test(
      base::NumberToString(
          password_manager::features::
              kPasswordSaveInContextErrorResolutionMinGmsVersion.Get()));
  EXPECT_TRUE(IsSavingBlockedByTrustedVaultError(&mock_client_, nullptr));
  EXPECT_EQ(GetRecoverableErrorBlockingPasswordSaving(&mock_client_, nullptr),
            ActionableError::kTrustedVaultKeyNeeded);

  // Higher version should succeed.
  base::android::device_info::set_gms_version_code_for_test(
      base::NumberToString(
          password_manager::features::
              kPasswordSaveInContextErrorResolutionMinGmsVersion.Get() +
          1000));
  EXPECT_TRUE(IsSavingBlockedByTrustedVaultError(&mock_client_, nullptr));
  EXPECT_EQ(GetRecoverableErrorBlockingPasswordSaving(&mock_client_, nullptr),
            ActionableError::kTrustedVaultKeyNeeded);

  // Lower version should fail.
  base::android::device_info::set_gms_version_code_for_test(
      base::NumberToString(
          password_manager::features::
              kPasswordSaveInContextErrorResolutionMinGmsVersion.Get() -
          1));
  EXPECT_FALSE(IsSavingBlockedByTrustedVaultError(&mock_client_, nullptr));
  EXPECT_EQ(GetRecoverableErrorBlockingPasswordSaving(&mock_client_, nullptr),
            std::nullopt);

  // Invalid / non-integer version should fail.
  base::android::device_info::set_gms_version_code_for_test("invalid");
  EXPECT_FALSE(IsSavingBlockedByTrustedVaultError(&mock_client_, nullptr));
  EXPECT_EQ(GetRecoverableErrorBlockingPasswordSaving(&mock_client_, nullptr),
            std::nullopt);
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(PasswordManagerUtilTrustedVaultErrorTest,
       IsSavingBlockedByTrustedVaultError) {
  EnableSyncForTestAccount();

  auto account_store =
      base::MakeRefCounted<password_manager::MockPasswordStoreInterface>();
  EXPECT_CALL(mock_client_, GetAccountPasswordStore)
      .WillRepeatedly(Return(account_store.get()));

  EXPECT_CALL(*account_store, GetError)
      .WillOnce(Return(ActionableError::kTrustedVaultKeyNeeded));
  EXPECT_TRUE(IsSavingBlockedByTrustedVaultError(&mock_client_, nullptr));

  EXPECT_CALL(*account_store, GetError)
      .WillOnce(Return(ActionableError::kSignInNeeded));
  EXPECT_FALSE(IsSavingBlockedByTrustedVaultError(&mock_client_, nullptr));
}

TEST_F(PasswordManagerUtilTrustedVaultErrorTest,
       GetRecoverableErrorBlockingPasswordSaving) {
  EnableSyncForTestAccount();

  auto account_store =
      base::MakeRefCounted<password_manager::MockPasswordStoreInterface>();
  EXPECT_CALL(mock_client_, GetAccountPasswordStore)
      .WillRepeatedly(Return(account_store.get()));

  EXPECT_CALL(*account_store, GetError)
      .WillOnce(Return(ActionableError::kTrustedVaultKeyNeeded));
  EXPECT_EQ(GetRecoverableErrorBlockingPasswordSaving(&mock_client_, nullptr),
            ActionableError::kTrustedVaultKeyNeeded);

  EXPECT_CALL(*account_store, GetError)
      .WillOnce(Return(ActionableError::kSignInNeeded));
  EXPECT_EQ(GetRecoverableErrorBlockingPasswordSaving(&mock_client_, nullptr),
            std::nullopt);

  EXPECT_CALL(*account_store, GetError)
      .WillOnce(Return(ActionableError::kInactionable));
  EXPECT_EQ(GetRecoverableErrorBlockingPasswordSaving(&mock_client_, nullptr),
            std::nullopt);
}

TEST_F(PasswordManagerUtilTrustedVaultErrorTest,
       IsSavingBlockedByTrustedVaultErrorForLocalPasswordUpdate) {
  password_manager::MockPasswordFormManagerForUI form_manager;
  EXPECT_CALL(form_manager, IsPasswordUpdate()).WillRepeatedly(Return(true));
  EXPECT_CALL(form_manager,
              IsUpdateAffectingPasswordsStoredInTheGoogleAccount())
      .WillRepeatedly(Return(false));

  EXPECT_FALSE(
      IsSavingBlockedByTrustedVaultError(&mock_client_, &form_manager));
  EXPECT_EQ(
      GetRecoverableErrorBlockingPasswordSaving(&mock_client_, &form_manager),
      std::nullopt);
}

TEST_F(PasswordManagerUtilTrustedVaultErrorTest,
       IsSavingBlockedByTrustedVaultErrorForMatchingPasswordLocalEdit) {
  EnableSyncForTestAccount();
  auto account_store =
      base::MakeRefCounted<password_manager::MockPasswordStoreInterface>();
  EXPECT_CALL(mock_client_, GetAccountPasswordStore)
      .WillRepeatedly(Return(account_store.get()));
  EXPECT_CALL(*account_store, GetError)
      .WillRepeatedly(Return(ActionableError::kTrustedVaultKeyNeeded));

  PasswordForm pending;
  pending.username_value = kTestUsername;
  pending.password_value = PasswordString(kTestPassword);
  pending.match_type = affiliations::MatchType::kExact;

  std::vector<StoredCredential> matches = MakeMatches(MakeStoredCredential(
      kTestUsername, kTestPassword, PasswordForm::Store::kProfileStore));

  testing::NiceMock<password_manager::MockPasswordFormManagerForUI>
      form_manager;
  ON_CALL(form_manager, GetPendingCredentials())
      .WillByDefault(testing::ReturnRef(pending));
  ON_CALL(form_manager, GetBestMatches()).WillByDefault([&matches]() {
    return base::span<const StoredCredential>(matches);
  });

  EXPECT_FALSE(
      IsSavingBlockedByTrustedVaultError(&mock_client_, &form_manager));
  EXPECT_EQ(
      GetRecoverableErrorBlockingPasswordSaving(&mock_client_, &form_manager),
      std::nullopt);

  // Adding an account-store credential with the same password blocks saving
  // even when the username is cleared.
  pending.username_value.clear();
  matches =
      MakeMatches(MakeStoredCredential(u"", kTestPassword,
                                       PasswordForm::Store::kProfileStore),
                  MakeStoredCredential(kTestUsername, kTestPassword,
                                       PasswordForm::Store::kAccountStore));

  EXPECT_TRUE(IsSavingBlockedByTrustedVaultError(&mock_client_, &form_manager));
  EXPECT_EQ(
      GetRecoverableErrorBlockingPasswordSaving(&mock_client_, &form_manager),
      ActionableError::kTrustedVaultKeyNeeded);
}
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_IOS)
class PasswordManagerUtilRecoverableErrorTest : public PasswordManagerUtilTest {
 private:
  base::test::ScopedFeatureList feature_list_{
      password_manager::features::kPasswordSaveInContextErrorResolution};
};

TEST_F(PasswordManagerUtilRecoverableErrorTest,
       IsSavingBlockedByRecoverableError) {
  EnableSyncForTestAccount();

  auto account_store =
      base::MakeRefCounted<password_manager::MockPasswordStoreInterface>();
  EXPECT_CALL(mock_client_, GetAccountPasswordStore)
      .WillRepeatedly(Return(account_store.get()));

  EXPECT_CALL(*account_store, GetError)
      .WillOnce(Return(ActionableError::kTrustedVaultKeyNeeded));
  EXPECT_TRUE(IsSavingBlockedByRecoverableError(&mock_client_, nullptr));

  EXPECT_CALL(*account_store, GetError)
      .WillOnce(Return(ActionableError::kSignInNeeded));
  EXPECT_TRUE(IsSavingBlockedByRecoverableError(&mock_client_, nullptr));

  EXPECT_CALL(*account_store, GetError)
      .WillOnce(Return(ActionableError::kNeedsPassphrase));
  EXPECT_TRUE(IsSavingBlockedByRecoverableError(&mock_client_, nullptr));

  EXPECT_CALL(*account_store, GetError)
      .WillOnce(Return(ActionableError::kKeychainError));
  EXPECT_FALSE(IsSavingBlockedByRecoverableError(&mock_client_, nullptr));
}

TEST_F(PasswordManagerUtilRecoverableErrorTest,
       IsSavingBlockedByRecoverableErrorForLocalPasswordUpdate) {
  password_manager::MockPasswordFormManagerForUI form_manager;
  EXPECT_CALL(form_manager, IsPasswordUpdate()).WillOnce(Return(true));
  EXPECT_CALL(form_manager,
              IsUpdateAffectingPasswordsStoredInTheGoogleAccount())
      .WillOnce(Return(false));

  EXPECT_FALSE(IsSavingBlockedByRecoverableError(&mock_client_, &form_manager));
}
#endif  // BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
TEST(PasswordManagerUtilBiometricPromoTest,
     ShouldShowPromoWithKillswitchEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      password_manager::features::kDeviceReauthRefactor);

  TestingPrefServiceSimple prefs;
  prefs.registry()->RegisterBooleanPref(
      password_manager::prefs::kBiometricAuthenticationBeforeFilling, false);

  MockPasswordManagerClient client;
  EXPECT_CALL(client, GetPrefs).WillOnce(Return(&prefs));

  auto checker =
      std::make_unique<device_reauth::MockDeviceAuthAvailabilityChecker>();
  EXPECT_CALL(*checker, CanAuthenticateWithBiometrics).WillOnce(Return(true));
  EXPECT_CALL(client, GetDeviceAuthAvailabilityChecker)
      .WillOnce(Return(ByMove(std::move(checker))));

  EXPECT_TRUE(ShouldShowBiometricAuthenticationBeforeFillingPromo(&client));
}

TEST(PasswordManagerUtilBiometricPromoTest,
     ShouldShowPromoWithKillswitchDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      password_manager::features::kDeviceReauthRefactor);

  TestingPrefServiceSimple prefs;
  prefs.registry()->RegisterBooleanPref(
      password_manager::prefs::kBiometricAuthenticationBeforeFilling, false);

  MockPasswordManagerClient client;
  EXPECT_CALL(client, GetPrefs).WillOnce(Return(&prefs));

  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*authenticator, CanAuthenticateWithBiometrics)
      .WillOnce(Return(true));
  EXPECT_CALL(client, GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(authenticator))));

  EXPECT_TRUE(ShouldShowBiometricAuthenticationBeforeFillingPromo(&client));
}
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)

class IsLocalPasswordUpdateTest : public testing::Test {
 protected:
  IsLocalPasswordUpdateTest() {
    pending_.username_value = kTestUsername;
    pending_.password_value = PasswordString(kTestPassword);
    ON_CALL(form_manager_, GetPendingCredentials())
        .WillByDefault(testing::ReturnRef(pending_));
    ON_CALL(form_manager_, GetBestMatches()).WillByDefault([this]() {
      return base::span<const StoredCredential>(matches_);
    });
  }

  PasswordForm pending_;
  std::vector<StoredCredential> matches_;
  testing::NiceMock<password_manager::MockPasswordFormManagerForUI>
      form_manager_;
};

TEST_F(IsLocalPasswordUpdateTest, ReturnsFalseForNullFormManager) {
  EXPECT_FALSE(IsLocalPasswordUpdate(nullptr));
}

TEST_F(IsLocalPasswordUpdateTest, ReturnsTrueForLocalPasswordUpdate) {
  EXPECT_CALL(form_manager_, IsPasswordUpdate()).WillOnce(Return(true));
  EXPECT_CALL(form_manager_,
              IsUpdateAffectingPasswordsStoredInTheGoogleAccount())
      .WillOnce(Return(false));

  EXPECT_TRUE(IsLocalPasswordUpdate(&form_manager_));
}

TEST_F(IsLocalPasswordUpdateTest, ReturnsFalseForAccountPasswordUpdate) {
  EXPECT_CALL(form_manager_, IsPasswordUpdate()).WillOnce(Return(true));
  EXPECT_CALL(form_manager_,
              IsUpdateAffectingPasswordsStoredInTheGoogleAccount())
      .WillOnce(Return(true));

  EXPECT_FALSE(IsLocalPasswordUpdate(&form_manager_));
}

TEST_F(IsLocalPasswordUpdateTest, ReturnsFalseWhenNoBestMatches) {
  EXPECT_FALSE(IsLocalPasswordUpdate(&form_manager_));
}

TEST_F(IsLocalPasswordUpdateTest,
       ReturnsTrueForExactLocalMatchWithSamePassword) {
  matches_ = MakeMatches(MakeStoredCredential(
      kTestUsername, kTestPassword, PasswordForm::Store::kProfileStore));

  EXPECT_TRUE(IsLocalPasswordUpdate(&form_manager_));
}

TEST_F(IsLocalPasswordUpdateTest,
       ReturnsFalseForDualStoreMatchWithSamePassword) {
  matches_ = MakeMatches(MakeStoredCredential(
      kTestUsername, kTestPassword,
      PasswordForm::Store::kProfileStore | PasswordForm::Store::kAccountStore));

  EXPECT_FALSE(IsLocalPasswordUpdate(&form_manager_));
}

TEST_F(IsLocalPasswordUpdateTest,
       ReturnsFalseWhenExactAccountMatchHasDifferentPassword) {
  matches_ =
      MakeMatches(MakeStoredCredential(kTestUsername, kTestPassword,
                                       PasswordForm::Store::kProfileStore),
                  MakeStoredCredential(kTestUsername, u"old_password",
                                       PasswordForm::Store::kAccountStore));

  EXPECT_FALSE(IsLocalPasswordUpdate(&form_manager_));
}

TEST_F(IsLocalPasswordUpdateTest,
       ReturnsFalseForLocalPslMatchWithDifferentPassword) {
  matches_ = MakeMatches(MakeStoredCredential(
      kTestUsername, u"old_password", PasswordForm::Store::kProfileStore,
      affiliations::MatchType::kPSL));

  EXPECT_FALSE(IsLocalPasswordUpdate(&form_manager_));
}

TEST_F(IsLocalPasswordUpdateTest,
       ReturnsFalseWhenEmptyUsernameMatchesAccountCredentialByPassword) {
  pending_.username_value.clear();
  matches_ =
      MakeMatches(MakeStoredCredential(u"", kTestPassword,
                                       PasswordForm::Store::kProfileStore),
                  MakeStoredCredential(kTestUsername, kTestPassword,
                                       PasswordForm::Store::kAccountStore));

  EXPECT_FALSE(IsLocalPasswordUpdate(&form_manager_));
}

TEST_F(IsLocalPasswordUpdateTest,
       ReturnsFalseForChangeSubmissionWithPslAccountMatch) {
  pending_.type = PasswordForm::Type::kChangeSubmission;
  matches_ =
      MakeMatches(MakeStoredCredential(kTestUsername, kTestPassword,
                                       PasswordForm::Store::kProfileStore),
                  MakeStoredCredential(kTestUsername, u"old_password",
                                       PasswordForm::Store::kAccountStore,
                                       affiliations::MatchType::kPSL));

  EXPECT_FALSE(IsLocalPasswordUpdate(&form_manager_));
}

TEST_F(IsLocalPasswordUpdateTest, ReturnsFalseForFederatedCredential) {
  pending_.federation_origin = url::SchemeHostPort(GURL(kTestFederationURL));
  matches_ = MakeMatches(MakeStoredCredential(
      kTestUsername, kTestPassword, PasswordForm::Store::kProfileStore));

  EXPECT_FALSE(IsLocalPasswordUpdate(&form_manager_));
}

TEST_F(IsLocalPasswordUpdateTest, ReturnsFalseForGeneratedPassword) {
  pending_.type = PasswordForm::Type::kGenerated;
  matches_ = MakeMatches(MakeStoredCredential(
      kTestUsername, kTestPassword, PasswordForm::Store::kProfileStore));

  EXPECT_FALSE(IsLocalPasswordUpdate(&form_manager_));
}

class IsFillingEnabledForFrameUrlTest
    : public testing::TestWithParam<SameOriginFrameUrlTestCase> {};

TEST_P(IsFillingEnabledForFrameUrlTest, ChecksEffectiveUrlOnce) {
  const SameOriginFrameUrlTestCase& test_case = GetParam();
  const GURL frame_url(test_case.frame_url);
  const url::Origin origin =
      test_case.inherited_origin_url.has_value()
          ? url::Origin::Create(GURL(*test_case.inherited_origin_url))
          : url::Origin::Create(frame_url);
  ASSERT_EQ(origin.opaque(), test_case.expect_opaque_origin);

  TestPasswordManagerDriver driver(frame_url, origin);
  testing::NiceMock<MockFillingPasswordManagerClient> client;
  ON_CALL(client, GetLastCommittedOrigin()).WillByDefault(Return(origin));
  EXPECT_CALL(
      client,
      IsFillingEnabled(
          origin, testing::Optional(GURL(test_case.expected_effective_url))))
      .WillOnce(Return(true));
  EXPECT_CALL(client, IsFillingEnabled(origin, testing::Eq(std::nullopt)))
      .Times(0);

  EXPECT_TRUE(IsFillingEnabledForFrame(client, driver));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    IsFillingEnabledForFrameUrlTest,
    testing::Values(
        SameOriginFrameUrlTestCase{
            .name = "StandardHttps",
            .frame_url = "https://example.com/change-password",
            .expected_effective_url = "https://example.com/change-password",
        },
        SameOriginFrameUrlTestCase{
            .name = "AboutBlankInheritedOrigin",
            .frame_url = "about:blank",
            .inherited_origin_url = "https://example.com",
            .expected_effective_url = "https://example.com/",
        },
        SameOriginFrameUrlTestCase{
            .name = "AboutSrcdocInheritedOrigin",
            .frame_url = "about:srcdoc",
            .inherited_origin_url = "https://example.com",
            .expected_effective_url = "https://example.com/",
        },
        SameOriginFrameUrlTestCase{
            .name = "AboutBlankOpaqueOrigin",
            .frame_url = "about:blank",
            .expect_opaque_origin = true,
            .expected_effective_url = "",
        },
        SameOriginFrameUrlTestCase{
            .name = "DataUrl",
            .frame_url = "data:text/html,<input type=password>",
            .expect_opaque_origin = true,
            .expected_effective_url = "data:text/html,<input type=password>",
        }),
    [](const testing::TestParamInfo<SameOriginFrameUrlTestCase>& info) {
      return std::string(info.param.name);
    });

class CheckFillingEnabledForFrameTest : public testing::Test {
 protected:
  CheckFillingEnabledForFrameTest()
      : main_origin_(url::Origin::Create(GURL("https://example.com"))),
        subframe_url_("https://accounts.example.com/change"),
        subframe_origin_(url::Origin::Create(subframe_url_)),
        driver_(subframe_url_, subframe_origin_) {
    ON_CALL(client_, GetLastCommittedOrigin())
        .WillByDefault(Return(main_origin_));
  }

  testing::NiceMock<MockFillingPasswordManagerClient> client_;
  url::Origin main_origin_;
  GURL subframe_url_;
  url::Origin subframe_origin_;
  TestPasswordManagerDriver driver_;
};

TEST_F(CheckFillingEnabledForFrameTest, CrossOriginSubframe_BothEnabled) {
  EXPECT_CALL(client_, IsFillingEnabled(subframe_origin_,
                                        testing::Optional(subframe_url_)))
      .WillOnce(Return(true));
  EXPECT_CALL(client_,
              IsFillingEnabled(main_origin_, testing::Eq(std::nullopt)))
      .WillOnce(Return(true));
  EXPECT_EQ(CheckFillingEnabledForFrame(client_, driver_),
            FrameFillingStatus::kAllowed);
}

TEST_F(CheckFillingEnabledForFrameTest, CrossOriginSubframe_MainFrameDisabled) {
  EXPECT_CALL(client_, IsFillingEnabled(subframe_origin_,
                                        testing::Optional(subframe_url_)))
      .WillOnce(Return(true));
  EXPECT_CALL(client_,
              IsFillingEnabled(main_origin_, testing::Eq(std::nullopt)))
      .WillOnce(Return(false));
  EXPECT_EQ(CheckFillingEnabledForFrame(client_, driver_),
            FrameFillingStatus::kMainFrameDisabled);
}

TEST_F(CheckFillingEnabledForFrameTest,
       CrossOriginSubframe_SubframeDisabledShortCircuits) {
  EXPECT_CALL(client_, IsFillingEnabled(subframe_origin_,
                                        testing::Optional(subframe_url_)))
      .WillOnce(Return(false));
  EXPECT_CALL(client_, IsFillingEnabled(main_origin_, _)).Times(0);
  EXPECT_EQ(CheckFillingEnabledForFrame(client_, driver_),
            FrameFillingStatus::kTargetFrameDisabled);
}

}  // namespace password_manager_util
