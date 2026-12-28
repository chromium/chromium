// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/chrome_password_change_service.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/containers/flat_set.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "chrome/browser/optimization_guide/mock_optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/affiliations/core/browser/affiliation_service.h"
#include "components/affiliations/core/browser/affiliation_utils.h"
#include "components/affiliations/core/browser/mock_affiliation_service.h"
#include "components/autofill/core/browser/logging/log_router.h"
#include "components/metrics/enabled_state_provider.h"
#include "components/metrics/metrics_state_manager.h"
#include "components/metrics/test/test_enabled_state_provider.h"
#include "components/optimization_guide/core/feature_registry/enterprise_policy_registry.h"
#include "components/optimization_guide/core/feature_registry/feature_keys.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/leak_detection_dialog_utils.h"
#include "components/password_manager/core/browser/mock_password_feature_manager.h"
#include "components/password_manager/core/browser/mock_password_manager_settings_service.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/variations/service/test_variations_service.h"
#include "components/variations/variations_switches.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/password_manager/password_change/features.h"
#include "chrome/browser/password_manager/password_change/mock_password_change_actuator.h"
#include "chrome/browser/password_manager/password_change/password_change_actuator.h"
#include "chrome/browser/password_manager/password_change_delegate_impl.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/passwords/password_change_ui_controller.h"
#include "chrome/browser/ui/passwords/password_change_ui_delegate.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/tabs/public/tab_interface.h"
#endif

namespace {

struct TestCase {
  using TupleT = std::tuple<bool, bool, bool>;

  explicit TestCase(TupleT configuration)
      : is_generation_available(std::get<0>(configuration)),
        is_saving_allowed(std::get<1>(configuration)),
        is_disabled_by_policy(std::get<2>(configuration)) {}

  bool expected_outcome() const {
#if BUILDFLAG(IS_ANDROID)
    return false;
#else
    return is_generation_available & is_saving_allowed & !is_disabled_by_policy;
#endif  // BUILDFLAG(IS_ANDROID)
  }

  const bool is_generation_available;
  const bool is_saving_allowed;
  const bool is_disabled_by_policy;
};

#if !BUILDFLAG(IS_ANDROID)
password_manager::PasswordForm CreateTestForm(const GURL& url,
                                              bool is_signup_form) {
  password_manager::PasswordForm form;
  form.url = url;
  form.signon_realm = url.spec();
  form.username_element_renderer_id = autofill::FieldRendererId(1);

  autofill::FormFieldData username_field;
  username_field.set_renderer_id(form.username_element_renderer_id);
  username_field.set_is_focusable(true);

  autofill::FormFieldData password_field;
  if (is_signup_form) {
    form.new_password_element_renderer_id = autofill::FieldRendererId(2);
    password_field.set_renderer_id(form.new_password_element_renderer_id);
  } else {
    form.password_element_renderer_id = autofill::FieldRendererId(3);
    password_field.set_renderer_id(form.password_element_renderer_id);
  }
  password_field.set_form_control_type(
      autofill::FormControlType::kInputPassword);
  password_field.set_is_focusable(true);

  form.form_data.set_fields({username_field, password_field});
  return form;
}

// Creates details as they are after a successful affiliation fetch, which
// returns a match even if no change password URL is known.
password_manager::LeakedPasswordDetails CreateLeakDetails(
    password_manager::PasswordForm form,
    GURL change_password_url = GURL()) {
  return password_manager::LeakedPasswordDetails(
      /*leak_type=*/0, std::move(form), /*in_account_store=*/false,
      affiliations::AffiliationService::ChangePasswordUrlMatch(
          std::move(change_password_url)));
}

class FakePasswordChangeUIController : public PasswordChangeUIController {
 public:
  explicit FakePasswordChangeUIController(PasswordChangeUIDelegate* ui_delegate)
      : PasswordChangeUIController(ui_delegate, /*tab_interface=*/nullptr) {}
  void UpdateState(PasswordChangeUIDelegate::State) override {}
};
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace

class ChromePasswordChangeServiceBase {
 public:
  ChromePasswordChangeServiceBase() {
    prefs()->registry()->RegisterIntegerPref(
        optimization_guide::prefs::GetSettingEnabledPrefName(
            optimization_guide::UserVisibleFeatureKey::
                kPasswordChangeSubmission),
        /*default_value=*/0);
    prefs()->registry()->RegisterIntegerPref(
        optimization_guide::prefs::
            kAutomatedPasswordChangeEnterprisePolicyAllowed,
        /*default_value=*/0);
    prefs()->registry()->RegisterIntegerPref(
        password_manager::prefs::kTotalPasswordsAvailableForAccount,
        /*default_value=*/1);
    prefs()->registry()->RegisterIntegerPref(
        password_manager::prefs::kTotalPasswordsAvailableForProfile,
        /*default_value=*/0);
    prefs()->registry()->RegisterTimePref(
        password_manager::prefs::kLastNegativePasswordChangeTimestamp,
        /*default_value=*/base::Time());
    prefs()->registry()->RegisterBooleanPref(
        password_manager::prefs::kAutomatedPasswordChangeEnabled,
        /*default_value=*/true);
    prefs()->registry()->RegisterBooleanPref(
        password_manager::prefs::
            kPasswordChangeWithPrivateInferenceNoticeAgreement,
        /*default_value=*/false);
    auto feature_manager = std::make_unique<
        testing::StrictMock<password_manager::MockPasswordFeatureManager>>();
    feature_manager_ = feature_manager.get();
    change_service_ = std::make_unique<ChromePasswordChangeService>(
        &prefs_, &mock_affiliation_service_, &mock_optimization_service_,
        &settings_service_, std::move(feature_manager), &log_router_);
  }

  ~ChromePasswordChangeServiceBase() = default;

  MockOptimizationGuideKeyedService& mock_optimization_service() {
    return mock_optimization_service_;
  }
  password_manager::MockPasswordManagerSettingsService& settings_service() {
    return settings_service_;
  }

  password_manager::PasswordChangeServiceInterface* change_service() {
    return change_service_.get();
  }

  password_manager::MockPasswordFeatureManager* feature_manager() {
    return feature_manager_;
  }

  TestingPrefServiceSimple* prefs() { return &prefs_; }

  void AdvanceClock(base::TimeDelta delta) {
    task_environment_.AdvanceClock(delta);
  }

 private:
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  autofill::LogRouter log_router_;
  TestingPrefServiceSimple prefs_;
  testing::StrictMock<affiliations::MockAffiliationService>
      mock_affiliation_service_;
  testing::StrictMock<MockOptimizationGuideKeyedService>
      mock_optimization_service_;
  testing::StrictMock<password_manager::MockPasswordManagerSettingsService>
      settings_service_;
  std::unique_ptr<ChromePasswordChangeService> change_service_;
  raw_ptr<password_manager::MockPasswordFeatureManager> feature_manager_;
};

class ChromePasswordChangeServiceTest : public testing::Test,
                                        public ChromePasswordChangeServiceBase {
 public:
  ChromePasswordChangeServiceTest() {
    variations::TestVariationsService::RegisterPrefs(prefs()->registry());
    metrics_state_manager_ = metrics::MetricsStateManager::Create(
        prefs(), &enabled_state_provider_, std::wstring(), base::FilePath());
    variations_service_ = std::make_unique<variations::TestVariationsService>(
        prefs(), metrics_state_manager_.get());
  }

  void SetUp() override {
    TestingBrowserProcess::GetGlobal()->SetVariationsService(
        variations_service_.get());
  }

  void TearDown() override {
    TestingBrowserProcess::GetGlobal()->SetVariationsService(nullptr);
  }

 private:
  metrics::TestEnabledStateProvider enabled_state_provider_{/*consent=*/false,
                                                            /*enabled=*/false};
  std::unique_ptr<metrics::MetricsStateManager> metrics_state_manager_;
  std::unique_ptr<variations::TestVariationsService> variations_service_;
};

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromePasswordChangeServiceTest, PasswordChangeSupportedForURL) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      variations::switches::kVariationsOverrideCountry, "us");

  base::HistogramTester histogram_tester;
  GURL url("https://test.com/");
  EXPECT_CALL(settings_service(), IsSettingEnabled)
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*feature_manager(), IsGenerationEnabled)
      .WillOnce(testing::Return(true));
  password_manager::PasswordForm form =
      CreateTestForm(url, /*is_signup_form=*/false);
  EXPECT_TRUE(change_service()->IsPasswordChangeSupported(
      CreateLeakDetails(form, GURL("https://test.com/password/")),
      /*is_non_password_login_detected=*/false));
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordChangeAvailability",
      PasswordChangeAvailability::kAvailable, 1);
}

TEST_F(ChromePasswordChangeServiceTest,
       PasswordChangeNotSupportedForNonPasswordLogin) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      variations::switches::kVariationsOverrideCountry, "us");

  base::HistogramTester histogram_tester;
  GURL url("https://test.com/");
  EXPECT_CALL(settings_service(), IsSettingEnabled)
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*feature_manager(), IsGenerationEnabled)
      .WillOnce(testing::Return(true));

  password_manager::PasswordForm form =
      CreateTestForm(url, /*is_signup_form=*/false);
  EXPECT_FALSE(change_service()->IsPasswordChangeSupported(
      CreateLeakDetails(form, GURL("https://test.com/password/")),
      /*is_non_password_login_detected=*/true));

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordChangeAvailability",
      PasswordChangeAvailability::kNonPasswordLogin, 1);
}

TEST_F(ChromePasswordChangeServiceTest,
       PasswordChangeNotSupportedForInvisiblePasswordField) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      variations::switches::kVariationsOverrideCountry, "us");

  base::HistogramTester histogram_tester;
  GURL url("https://test.com/");
  EXPECT_CALL(settings_service(), IsSettingEnabled)
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*feature_manager(), IsGenerationEnabled)
      .WillOnce(testing::Return(true));

  password_manager::PasswordForm form =
      CreateTestForm(url, /*is_signup_form=*/false);

  autofill::FormFieldData password_field;
  password_field.set_renderer_id(form.password_element_renderer_id);
  password_field.set_form_control_type(
      autofill::FormControlType::kInputPassword);
  password_field.set_is_focusable(false);
  form.form_data.set_fields({password_field});

  EXPECT_FALSE(change_service()->IsPasswordChangeSupported(
      CreateLeakDetails(form, GURL("https://test.com/password/")),
      /*is_non_password_login_detected=*/false));
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordChangeAvailability",
      PasswordChangeAvailability::kInvisiblePasswordField, 1);
}

TEST_F(ChromePasswordChangeServiceTest,
       PasswordChangeNotSupportedForSignupForm) {
  base::HistogramTester histogram_tester;
  GURL url("https://test.com/");
  EXPECT_CALL(settings_service(), IsSettingEnabled)
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*feature_manager(), IsGenerationEnabled)
      .WillOnce(testing::Return(true));
  EXPECT_FALSE(change_service()->IsPasswordChangeSupported(
      CreateLeakDetails(CreateTestForm(url, /*is_signup_form=*/true)),
      /*is_non_password_login_detected=*/false));
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordChangeAvailability",
      PasswordChangeAvailability::kSignupForm, 1);
}

TEST_F(ChromePasswordChangeServiceTest, NoChangePasswordUrl) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      variations::switches::kVariationsOverrideCountry, "us");

  base::HistogramTester histogram_tester;
  GURL url("https://test.com/");
  EXPECT_CALL(settings_service(), IsSettingEnabled)
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*feature_manager(), IsGenerationEnabled)
      .WillOnce(testing::Return(true));
  EXPECT_FALSE(change_service()->IsPasswordChangeSupported(
      CreateLeakDetails(CreateTestForm(url, /*is_signup_form=*/false)),
      /*is_non_password_login_detected=*/false));
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordChangeAvailability",
      PasswordChangeAvailability::kNotSupportedSite, 1);
}

TEST_F(ChromePasswordChangeServiceTest,
       PasswordChangeNotSupportedWhenAffiliationFetchFailed) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(settings_service(), IsSettingEnabled)
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*feature_manager(), IsGenerationEnabled)
      .WillOnce(testing::Return(true));

  // No `change_password_url_match` means that the affiliation fetch failed or
  // was skipped.
  password_manager::LeakedPasswordDetails details(
      /*leak_type=*/0,
      CreateTestForm(GURL("https://test.com/"), /*is_signup_form=*/false),
      /*in_account_store=*/false, /*change_password_url_match=*/std::nullopt);

  EXPECT_FALSE(change_service()->IsPasswordChangeSupported(
      details, /*is_non_password_login_detected=*/false));
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordChangeAvailability",
      PasswordChangeAvailability::kNotSupportedSite, 1);
  histogram_tester.ExpectUniqueSample(
      ChromePasswordChangeService::kHasPasswordChangeUrlHistogram, false, 1);
}

TEST_F(ChromePasswordChangeServiceTest, DifferentCountry) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      variations::switches::kVariationsOverrideCountry, "in");

  base::HistogramTester histogram_tester;
  GURL url("https://test.com/");
  EXPECT_CALL(settings_service(), IsSettingEnabled)
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*feature_manager(), IsGenerationEnabled)
      .WillOnce(testing::Return(true));
  password_manager::PasswordForm form =
      CreateTestForm(url, /*is_signup_form=*/false);
  EXPECT_TRUE(change_service()->IsPasswordChangeSupported(
      CreateLeakDetails(form, GURL("https://test.com/password/")),
      /*is_non_password_login_detected=*/false));
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordChangeAvailability",
      PasswordChangeAvailability::kAvailable, 1);
}

TEST_F(ChromePasswordChangeServiceTest, DifferentLanguage) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      variations::switches::kVariationsOverrideCountry, "us");

  base::HistogramTester histogram_tester;
  GURL url("https://test.com/");
  EXPECT_CALL(settings_service(), IsSettingEnabled)
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*feature_manager(), IsGenerationEnabled)
      .WillOnce(testing::Return(true));
  password_manager::PasswordForm form =
      CreateTestForm(url, /*is_signup_form=*/false);
  EXPECT_TRUE(change_service()->IsPasswordChangeSupported(
      CreateLeakDetails(form, GURL("https://test.com/password/")),
      /*is_non_password_login_detected=*/false));
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordChangeAvailability",
      PasswordChangeAvailability::kAvailable, 1);
}

TEST_F(ChromePasswordChangeServiceTest,
       PasswordChangeSupportedForDifferentDomainWithRuntimeOverride) {
  base::HistogramTester histogram_tester;
  change_service()->AddChangePasswordUrlOverride(
      GURL("https://account.otherdomain.org/new_password/"));

  password_manager::LeakedPasswordDetails details =
      CreateLeakDetails(CreateTestForm(GURL("https://login.example.com/"),
                                       /*is_signup_form=*/false));

  EXPECT_TRUE(change_service()->IsPasswordChangeSupported(
      details, /*is_non_password_login_detected=*/false));
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordChangeAvailability",
      PasswordChangeAvailability::kAvailable, 1);
}

TEST_F(ChromePasswordChangeServiceTest,
       PasswordChangeNotSupportedForInvalidUrlWithRuntimeOverride) {
  change_service()->AddChangePasswordUrlOverride(
      GURL("https://account.otherdomain.org/new_password/"));

  password_manager::LeakedPasswordDetails details =
      CreateLeakDetails(CreateTestForm(GURL(), /*is_signup_form=*/false));

  EXPECT_FALSE(change_service()->IsPasswordChangeSupported(
      details, /*is_non_password_login_detected=*/false));
}

TEST_F(ChromePasswordChangeServiceTest,
       PasswordChangeNotSupportedForNonHttpUrlWithRuntimeOverride) {
  change_service()->AddChangePasswordUrlOverride(
      GURL("https://account.otherdomain.org/new_password/"));

  password_manager::LeakedPasswordDetails details = CreateLeakDetails(
      CreateTestForm(GURL("chrome://settings/"), /*is_signup_form=*/false));

  EXPECT_FALSE(change_service()->IsPasswordChangeSupported(
      details, /*is_non_password_login_detected=*/false));
}

TEST_F(ChromePasswordChangeServiceTest,
       NonHttpRuntimeOverrideDoesNotEnablePasswordChange) {
  EXPECT_CALL(*feature_manager(), IsGenerationEnabled)
      .WillOnce(testing::Return(false));
  change_service()->AddChangePasswordUrlOverride(GURL("chrome://settings/"));

  EXPECT_FALSE(change_service()->IsPasswordChangeAvailable());
}

TEST_F(ChromePasswordChangeServiceTest, RuntimeOverrideReplacesPrevious) {
  auto* service = static_cast<ChromePasswordChangeService*>(change_service());
  service->AddChangePasswordUrlOverride(GURL("https://first.example/password"));
  service->AddChangePasswordUrlOverride(
      GURL("https://second.example/password"));
  password_manager::LeakedPasswordDetails details =
      CreateLeakDetails(CreateTestForm(GURL("https://login.other.com/"),
                                       /*is_signup_form=*/false));

  service->PopulateChangePasswordUrlForTesting(details);

  ASSERT_TRUE(details.change_password_url_match.has_value());
  EXPECT_EQ(details.change_password_url_match->change_password_url,
            GURL("https://second.example/password"));
}

TEST_F(ChromePasswordChangeServiceTest,
       InvalidRuntimeOverrideDoesNotClearPrevious) {
  auto* service = static_cast<ChromePasswordChangeService*>(change_service());
  service->AddChangePasswordUrlOverride(GURL("https://first.example/password"));
  service->AddChangePasswordUrlOverride(GURL());
  password_manager::LeakedPasswordDetails details =
      CreateLeakDetails(CreateTestForm(GURL("https://login.other.com/"),
                                       /*is_signup_form=*/false));

  service->PopulateChangePasswordUrlForTesting(details);

  ASSERT_TRUE(details.change_password_url_match.has_value());
  EXPECT_EQ(details.change_password_url_match->change_password_url,
            GURL("https://first.example/password"));
}

TEST_F(ChromePasswordChangeServiceTest,
       NonHttpRuntimeOverrideDoesNotReplacePrevious) {
  auto* service = static_cast<ChromePasswordChangeService*>(change_service());
  service->AddChangePasswordUrlOverride(GURL("https://first.example/password"));
  service->AddChangePasswordUrlOverride(GURL("javascript:alert(1)"));
  service->AddChangePasswordUrlOverride(GURL("localhost:8080/change"));
  password_manager::LeakedPasswordDetails details =
      CreateLeakDetails(CreateTestForm(GURL("https://login.other.com/"),
                                       /*is_signup_form=*/false));

  service->PopulateChangePasswordUrlForTesting(details);

  ASSERT_TRUE(details.change_password_url_match.has_value());
  EXPECT_EQ(details.change_password_url_match->change_password_url,
            GURL("https://first.example/password"));
}

TEST_F(ChromePasswordChangeServiceTest,
       PasswordChangeSupportedIfRuntimeOverrideProvided) {
  GURL url("https://test.com/");
  EXPECT_CALL(*feature_manager(), IsGenerationEnabled)
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(settings_service(), IsSettingEnabled)
      .WillRepeatedly(testing::Return(true));

  EXPECT_FALSE(change_service()->IsPasswordChangeSupported(
      CreateLeakDetails(CreateTestForm(url, /*is_signup_form=*/false)),
      /*is_non_password_login_detected=*/false));

  ChromePasswordChangeService* service =
      static_cast<ChromePasswordChangeService*>(change_service());
  service->AddChangePasswordUrlOverride(GURL("https://test.com/new_password/"));

  EXPECT_TRUE(change_service()->IsPasswordChangeSupported(
      CreateLeakDetails(CreateTestForm(url, /*is_signup_form=*/false)),
      /*is_non_password_login_detected=*/false));
}

TEST_F(ChromePasswordChangeServiceTest,
       PasswordChangeNotSupportedIfNoSavedPasswords) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      variations::switches::kVariationsOverrideCountry, "us");
  base::HistogramTester histogram_tester;

  GURL url("https://test.com/");
  prefs()->SetInteger(
      password_manager::prefs::kTotalPasswordsAvailableForAccount, 0);
  EXPECT_CALL(settings_service(), IsSettingEnabled)
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*feature_manager(), IsGenerationEnabled)
      .WillOnce(testing::Return(true));

  EXPECT_FALSE(change_service()->IsPasswordChangeSupported(
      CreateLeakDetails(CreateTestForm(url, /*is_signup_form=*/false)),
      /*is_non_password_login_detected=*/false));
}

TEST_F(ChromePasswordChangeServiceTest, PasswordChangeThrottledAfterFailure) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      variations::switches::kVariationsOverrideCountry, "us");

  base::HistogramTester histogram_tester;
  GURL url("https://test.com/");
  EXPECT_CALL(settings_service(), IsSettingEnabled)
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(*feature_manager(), IsGenerationEnabled)
      .WillRepeatedly(testing::Return(true));
  password_manager::PasswordForm form =
      CreateTestForm(url, /*is_signup_form=*/false);
  EXPECT_TRUE(change_service()->IsPasswordChangeSupported(
      CreateLeakDetails(form, GURL("https://test.com/password/")),
      /*is_non_password_login_detected=*/false));
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordChangeAvailability",
      PasswordChangeAvailability::kAvailable, 1);

  prefs()->SetTime(
      password_manager::prefs::kLastNegativePasswordChangeTimestamp,
      base::Time::Now());
  EXPECT_FALSE(change_service()->IsPasswordChangeSupported(
      CreateLeakDetails(CreateTestForm(url, /*is_signup_form=*/false)),
      /*is_non_password_login_detected=*/false));

  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "PasswordManager.PasswordChangeAvailability"),
              testing::ElementsAre(
                  base::Bucket(PasswordChangeAvailability::kAvailable, 1),
                  base::Bucket(PasswordChangeAvailability::kThrottled, 1)));

  AdvanceClock(base::Days(14) + base::Seconds(1));

  EXPECT_TRUE(change_service()->IsPasswordChangeSupported(
      CreateLeakDetails(form, GURL("https://test.com/password/")),
      /*is_non_password_login_detected=*/false));
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "PasswordManager.PasswordChangeAvailability"),
              testing::ElementsAre(
                  base::Bucket(PasswordChangeAvailability::kAvailable, 2),
                  base::Bucket(PasswordChangeAvailability::kThrottled, 1)));
}

TEST_F(ChromePasswordChangeServiceTest, PasswordChangeDisabledByUserPref) {
  base::HistogramTester histogram_tester;
  GURL url("https://test.com/");

  prefs()->SetBoolean(password_manager::prefs::kAutomatedPasswordChangeEnabled,
                      false);

  EXPECT_CALL(settings_service(), IsSettingEnabled)
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*feature_manager(), IsGenerationEnabled)
      .WillOnce(testing::Return(true));

  password_manager::PasswordForm form =
      CreateTestForm(url, /*is_signup_form=*/false);

  EXPECT_FALSE(change_service()->IsPasswordChangeSupported(
      CreateLeakDetails(form, GURL("https://test.com/password/")),
      /*is_non_password_login_detected=*/false));

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordChangeAvailability",
      PasswordChangeAvailability::kDisabledByUser, 1);
}

TEST_F(ChromePasswordChangeServiceTest,
       PasswordChangeDisabledByUserPrefIgnoredWhenFeatureDisabled) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      password_change::features::kPasswordChangeWithPrivateInferenceLoginCheck);
  GURL url("https://test.com/");

  prefs()->SetBoolean(password_manager::prefs::kAutomatedPasswordChangeEnabled,
                      false);

  EXPECT_CALL(settings_service(), IsSettingEnabled)
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*feature_manager(), IsGenerationEnabled)
      .WillOnce(testing::Return(true));

  password_manager::PasswordForm form =
      CreateTestForm(url, /*is_signup_form=*/false);

  EXPECT_TRUE(change_service()->IsPasswordChangeSupported(
      CreateLeakDetails(form, GURL("https://test.com/password/")),
      /*is_non_password_login_detected=*/false));

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordChangeAvailability",
      PasswordChangeAvailability::kAvailable, 1);
}

TEST_F(ChromePasswordChangeServiceTest,
       UserIsNotActiveWhenPrivateInferenceDisabledAndOnlyPiPrefSet) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      password_change::features::kPasswordChangeWithPrivateInferenceLoginCheck);
  prefs()->SetBoolean(password_manager::prefs::
                          kPasswordChangeWithPrivateInferenceNoticeAgreement,
                      true);

  EXPECT_CALL(*feature_manager(), IsGenerationEnabled).Times(0);
  EXPECT_CALL(settings_service(), IsSettingEnabled).Times(0);
  EXPECT_FALSE(static_cast<ChromePasswordChangeService*>(change_service())
                   ->UserIsActivePasswordChangeUser());
}

#endif  // !BUILDFLAG(IS_ANDROID)

class ChromePasswordChangeServiceAvailabilityTest
    : public testing::TestWithParam<TestCase>,
      public ChromePasswordChangeServiceBase {
 public:
  ChromePasswordChangeServiceAvailabilityTest() {
    if (GetParam().is_disabled_by_policy) {
      constexpr int kPolicyDisabled = std::to_underlying(
          optimization_guide::EnterprisePolicyValue::kDisable);
      prefs()->SetInteger(optimization_guide::prefs::
                              kAutomatedPasswordChangeEnterprisePolicyAllowed,
                          kPolicyDisabled);
    }
  }
};

TEST_P(ChromePasswordChangeServiceAvailabilityTest, TestWithNoOverride) {
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_CALL(*feature_manager(), IsGenerationEnabled)
      .WillOnce(testing::Return(GetParam().is_generation_available));
  if (GetParam().is_generation_available) {
    EXPECT_CALL(
        settings_service(),
        IsSettingEnabled(
            password_manager::PasswordManagerSetting::kOfferToSavePasswords))
        .WillOnce(testing::Return(GetParam().is_saving_allowed));
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  EXPECT_EQ(change_service()->IsPasswordChangeAvailable(),
            GetParam().expected_outcome());
}

TEST_P(ChromePasswordChangeServiceAvailabilityTest,
       TestWithRuntimeUrlOverride) {
  change_service()->AddChangePasswordUrlOverride(
      GURL("https://test.com/new_password/"));

  EXPECT_CALL(*feature_manager(), IsGenerationEnabled).Times(0);
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_TRUE(change_service()->IsPasswordChangeAvailable());
#else
  EXPECT_FALSE(change_service()->IsPasswordChangeAvailable());
#endif  // !BUILDFLAG(IS_ANDROID)
}

TEST_P(ChromePasswordChangeServiceAvailabilityTest,
       UserEnrollmentIntoPasswordChangeServiceyWithPrefOff) {
  EXPECT_CALL(*feature_manager(), IsGenerationEnabled).Times(0);
  EXPECT_CALL(settings_service(), IsSettingEnabled).Times(0);
  // Always false because pref is not set.
  EXPECT_FALSE(static_cast<ChromePasswordChangeService*>(change_service())
                   ->UserIsActivePasswordChangeUser());
}

TEST_P(ChromePasswordChangeServiceAvailabilityTest,
       UserEnrollmentIntoPasswordChangeServiceWithPrefOn) {
  prefs()->SetInteger(
      optimization_guide::prefs::GetSettingEnabledPrefName(
          optimization_guide::UserVisibleFeatureKey::kPasswordChangeSubmission),
      1);
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_CALL(*feature_manager(), IsGenerationEnabled)
      .WillOnce(testing::Return(GetParam().is_generation_available));
  if (GetParam().is_generation_available) {
    EXPECT_CALL(
        settings_service(),
        IsSettingEnabled(
            password_manager::PasswordManagerSetting::kOfferToSavePasswords))
        .WillOnce(testing::Return(GetParam().is_saving_allowed));
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(static_cast<ChromePasswordChangeService*>(change_service())
                ->UserIsActivePasswordChangeUser(),
            GetParam().expected_outcome());
}

TEST_P(ChromePasswordChangeServiceAvailabilityTest,
       UserEnrollmentIntoPasswordChangeServiceWithPrivateInferencePrefOn) {
#if !BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList feature_list(
      password_change::features::kPasswordChangeWithPrivateInferenceLoginCheck);
#endif  // !BUILDFLAG(IS_ANDROID)
  prefs()->SetBoolean(password_manager::prefs::
                          kPasswordChangeWithPrivateInferenceNoticeAgreement,
                      true);
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_CALL(*feature_manager(), IsGenerationEnabled)
      .WillOnce(testing::Return(GetParam().is_generation_available));
  if (GetParam().is_generation_available) {
    EXPECT_CALL(
        settings_service(),
        IsSettingEnabled(
            password_manager::PasswordManagerSetting::kOfferToSavePasswords))
        .WillOnce(testing::Return(GetParam().is_saving_allowed));
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(static_cast<ChromePasswordChangeService*>(change_service())
                ->UserIsActivePasswordChangeUser(),
            GetParam().expected_outcome());
}

INSTANTIATE_TEST_SUITE_P(
    Availability,
    ChromePasswordChangeServiceAvailabilityTest,
    testing::ConvertGenerator<TestCase::TupleT>(
        testing::Combine(testing::Bool(), testing::Bool(), testing::Bool())),
    [](const ::testing::TestParamInfo<TestCase>& info) {
      std::string test_name;
      test_name +=
          info.param.is_generation_available ? "GenerationOn" : "GenerationOff";
      test_name += info.param.is_saving_allowed ? "SavingOn" : "SavingOff";
      test_name += info.param.is_disabled_by_policy ? "DisabledByPolicy" : "";
      return test_name;
    });

#if !BUILDFLAG(IS_ANDROID)
class ChromePasswordChangeServiceGlicEnabledTest
    : public testing::Test,
      public ChromePasswordChangeServiceBase {
 public:
  ChromePasswordChangeServiceGlicEnabledTest() {
    feature_list_.InitAndEnableFeature(
        password_change::features::kPasswordChangeWithGlic);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(ChromePasswordChangeServiceGlicEnabledTest,
       PasswordChangeSupportedWithoutChangePasswordUrl) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      variations::switches::kVariationsOverrideCountry, "us");

  base::HistogramTester histogram_tester;
  GURL url("https://test.com/");
  EXPECT_CALL(settings_service(), IsSettingEnabled)
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*feature_manager(), IsGenerationEnabled)
      .WillOnce(testing::Return(true));

  password_manager::PasswordForm form =
      CreateTestForm(url, /*is_signup_form=*/false);
  EXPECT_TRUE(change_service()->IsPasswordChangeSupported(
      CreateLeakDetails(form), /*is_non_password_login_detected=*/false));

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordChangeAvailability",
      PasswordChangeAvailability::kAvailable, 1);
  histogram_tester.ExpectUniqueSample(
      ChromePasswordChangeService::kHasPasswordChangeUrlHistogram, false, 1);
}

TEST_F(ChromePasswordChangeServiceGlicEnabledTest,
       PasswordChangeNotSupportedWhenAffiliationFetchFailed) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(settings_service(), IsSettingEnabled)
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*feature_manager(), IsGenerationEnabled)
      .WillOnce(testing::Return(true));

  // No `change_password_url_match` means that the affiliation fetch failed or
  // was skipped.
  password_manager::LeakedPasswordDetails details(
      /*leak_type=*/0,
      CreateTestForm(GURL("https://test.com/"), /*is_signup_form=*/false),
      /*in_account_store=*/false, /*change_password_url_match=*/std::nullopt);

  EXPECT_FALSE(change_service()->IsPasswordChangeSupported(
      details, /*is_non_password_login_detected=*/false));
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordChangeAvailability",
      PasswordChangeAvailability::kNotSupportedSite, 1);
  histogram_tester.ExpectUniqueSample(
      ChromePasswordChangeService::kHasPasswordChangeUrlHistogram, false, 1);
}

TEST_F(ChromePasswordChangeServiceGlicEnabledTest,
       PopulateChangePasswordUrlKeepsAffiliationsAndEPSL) {
  using ChangePasswordUrlMatch =
      affiliations::AffiliationService::ChangePasswordUrlMatch;
  const GURL url("https://sub1.example.com/login");
  const std::vector<affiliations::FacetURI> affiliations = {
      affiliations::FacetURI::FromCanonicalSpec("https://affiliated.org")};
  const base::flat_set<std::string> psl_extensions = {"example.com"};

  // A successful affiliation fetch that found no change password URL.
  password_manager::LeakedPasswordDetails details(
      /*leak_type=*/0, CreateTestForm(url, /*is_signup_form=*/false),
      /*in_account_store=*/false,
      ChangePasswordUrlMatch(GURL(), affiliations, psl_extensions));

  static_cast<ChromePasswordChangeService*>(change_service())
      ->PopulateChangePasswordUrlForTesting(details);

  // The URL falls back to the credential's URL; the rest is kept.
  EXPECT_EQ(details.change_password_url_match,
            ChangePasswordUrlMatch(url, affiliations, psl_extensions));
}

TEST_F(ChromePasswordChangeServiceGlicEnabledTest,
       PopulateChangePasswordUrlPrefersUrlOverrideOverFetchedUrl) {
  using ChangePasswordUrlMatch =
      affiliations::AffiliationService::ChangePasswordUrlMatch;
  const GURL override_url("https://example.com/override_url");
  const std::vector<affiliations::FacetURI> affiliations = {
      affiliations::FacetURI::FromCanonicalSpec("https://affiliated.org")};
  const base::flat_set<std::string> psl_extensions = {"example.org"};
  auto* service = static_cast<ChromePasswordChangeService*>(change_service());
  service->AddChangePasswordUrlOverride(override_url);

  password_manager::LeakedPasswordDetails details(
      /*leak_type=*/0,
      CreateTestForm(GURL("https://sub1.example.com/login"),
                     /*is_signup_form=*/false),
      /*in_account_store=*/false,
      ChangePasswordUrlMatch(GURL("https://sub1.example.com/password"),
                             affiliations, psl_extensions));

  service->PopulateChangePasswordUrlForTesting(details);

  EXPECT_EQ(details.change_password_url_match,
            ChangePasswordUrlMatch(override_url, affiliations, psl_extensions));
}

class ChromePasswordChangeServiceCredentialsProviderTest
    : public ChromeRenderViewHostTestHarness {
 public:
  TestingProfile::TestingFactories GetTestingFactories() const override {
    return {TestingProfile::TestingFactory{
        actor::ActorKeyedServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<actor::ActorKeyedServiceFake>(
              Profile::FromBrowserContext(context));
        })}};
  }

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    originator_tab_ = std::make_unique<actor::TestTabState>(web_contents());
    tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                         &originator_tab_->tab);

    executor_web_contents_ = CreateTestWebContents();
    executor_tab_ =
        std::make_unique<actor::TestTabState>(executor_web_contents_.get());

    service_ = std::make_unique<ChromePasswordChangeService>(
        /*pref_service=*/nullptr, /*affiliation_service=*/nullptr,
        /*optimization_keyed_service=*/nullptr, /*settings_service=*/nullptr,
        /*feature_manager=*/nullptr, /*log_router=*/nullptr);

    password_manager::PasswordForm form =
        CreateTestForm(GURL("https://example.com/login"),
                       /*is_signup_form=*/false);
    service_->OfferPasswordChangeUi(
        CreateLeakDetails(std::move(form),
                          GURL("https://example.com/password")),
        web_contents());
    delegate_ = static_cast<PasswordChangeDelegateImpl*>(
        service_->GetPasswordChangeDelegate(web_contents()));
    ASSERT_TRUE(delegate_);
    delegate_->SetCustomUIController(
        std::make_unique<FakePasswordChangeUIController>(delegate_));
    auto actuator =
        std::make_unique<testing::NiceMock<MockPasswordChangeActuator>>();
    ON_CALL(*actuator, GetExecutorWebContents())
        .WillByDefault(testing::Return(executor_web_contents_.get()));
    delegate_->inject_actuator_for_testing(std::move(actuator));
    delegate_->OnActuationStateChanged(
        PasswordChangeActuator::State::kWaitingForChangePasswordForm);
  }

  void TearDown() override {
    delegate_ = nullptr;
    static_cast<KeyedService*>(service_.get())->Shutdown();
    service_.reset();
    web_contents()->RemoveUserData(
        tabs::TabLookupFromWebContents::UserDataKey());
    executor_tab_.reset();
    originator_tab_.reset();
    executor_web_contents_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  int32_t SurfaceIdForTab(const actor::TestTabState& tab_state) const {
    actor::ActorSurfaceHandle handle =
        actor::ActorSurfaceHandle::From(tab_state.tab.GetHandle());
    CHECK(!handle.is_null());
    return handle.raw_value();
  }

  ChromePasswordChangeService* service() { return service_.get(); }
  PasswordChangeDelegateImpl* delegate() { return delegate_.get(); }
  actor::TestTabState& originator_tab() { return *originator_tab_; }
  actor::TestTabState& executor_tab() { return *executor_tab_; }

 private:
  std::unique_ptr<ChromePasswordChangeService> service_;
  std::unique_ptr<actor::TestTabState> originator_tab_;
  std::unique_ptr<content::WebContents> executor_web_contents_;
  std::unique_ptr<actor::TestTabState> executor_tab_;
  raw_ptr<PasswordChangeDelegateImpl> delegate_ = nullptr;
};

TEST_F(ChromePasswordChangeServiceCredentialsProviderTest,
       ReturnsNullWhenGlicFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      password_change::features::kPasswordChangeWithGlic);

  EXPECT_EQ(service()->GetCredentialsProviderForActorSurface(
                SurfaceIdForTab(executor_tab())),
            nullptr);
}

TEST_F(ChromePasswordChangeServiceCredentialsProviderTest,
       ReturnsNullForOriginatorSurface) {
  base::test::ScopedFeatureList feature_list(
      password_change::features::kPasswordChangeWithGlic);

  EXPECT_EQ(service()->GetCredentialsProviderForActorSurface(
                SurfaceIdForTab(originator_tab())),
            nullptr);
}

TEST_F(ChromePasswordChangeServiceCredentialsProviderTest,
       ReturnsDelegateForExecutorSurface) {
  base::test::ScopedFeatureList feature_list(
      password_change::features::kPasswordChangeWithGlic);

  EXPECT_EQ(service()->GetCredentialsProviderForActorSurface(
                SurfaceIdForTab(executor_tab())),
            delegate());
}

TEST_F(ChromePasswordChangeServiceCredentialsProviderTest,
       ReturnsNullForUnknownSurface) {
  base::test::ScopedFeatureList feature_list(
      password_change::features::kPasswordChangeWithGlic);

  EXPECT_EQ(service()->GetCredentialsProviderForActorSurface(
                actor::ActorSurfaceHandle::CreateForTesting().raw_value()),
            nullptr);
}

TEST_F(ChromePasswordChangeServiceCredentialsProviderTest,
       ReturnsNullInTerminalState) {
  base::test::ScopedFeatureList feature_list(
      password_change::features::kPasswordChangeWithGlic);

  delegate()->OnActuationStateChanged(
      PasswordChangeActuator::State::kPasswordSuccessfullyChanged);

  EXPECT_EQ(service()->GetCredentialsProviderForActorSurface(
                SurfaceIdForTab(executor_tab())),
            nullptr);
}

#endif  // !BUILDFLAG(IS_ANDROID)
