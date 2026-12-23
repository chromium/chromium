// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/passwords/manage_passwords_ui_controller.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/with_feature_override.h"
#include "build/build_config.h"
#include "chrome/browser/optimization_guide/mock_optimization_guide_keyed_service.h"
#include "chrome/browser/password_manager/mock_chrome_password_change_service.h"
#include "chrome/browser/password_manager/password_change_delegate.h"
#include "chrome/browser/password_manager/password_change_delegate_mock.h"
#include "chrome/browser/password_manager/password_change_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/autofill/bubble_manager.h"
#include "chrome/browser/ui/autofill/bubble_manager_impl.h"
#include "chrome/browser/ui/autofill/mock_bubble_manager.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/hats/mock_trust_safety_sentiment_service.h"
#include "chrome/browser/ui/hats/trust_safety_sentiment_service_factory.h"
#include "chrome/browser/ui/page_action/test_support/mock_page_action_controller.h"
#include "chrome/browser/ui/passwords/credential_leak_dialog_controller.h"
#include "chrome/browser/ui/passwords/credential_manager_dialog_controller.h"
#include "chrome/browser/ui/passwords/password_dialog_prompts.h"
#include "chrome/browser/ui/passwords/passwords_model_delegate.h"
#include "chrome/browser/ui/tab_dialogs.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/ui/views/location_bar/location_bar_bubble_delegate_view.h"
#include "chrome/browser/ui/views/passwords/manage_passwords_page_action_controller.h"
#include "chrome/browser/ui/views/passwords/password_bubble_view_base.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/affiliations/core/browser/match_type.h"
#include "components/affiliations/core/browser/mock_affiliation_service.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/metrics/profile_metrics_service.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/leak_detection_dialog_utils.h"
#include "components/password_manager/core/browser/mock_password_form_manager_for_ui.h"
#include "components/password_manager/core/browser/move_password_to_account_store_helper.h"
#include "components/password_manager/core/browser/password_bubble_experiment.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_form_metrics_recorder.h"
#include "components/password_manager/core/browser/password_manager_client.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_store/actionable_error.h"
#include "components/password_manager/core/browser/password_store/interactions_stats.h"
#include "components/password_manager/core/browser/password_store/mock_password_store_interface.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/stub_password_manager_client.h"
#include "components/password_manager/core/browser/undo_password_change_controller.h"
#include "components/password_manager/core/common/password_manager_features.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/password_manager/core/common/password_manager_ui.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/sync/test/test_sync_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_utils.h"
#include "google_apis/gaia/gaia_id.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/actions/actions.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
#include "components/device_reauth/mock_device_authenticator.h"
#endif

using password_manager::MockPasswordFormManagerForUI;
using password_manager::MockPasswordStoreInterface;
using password_manager::PasswordForm;
using ReauthSucceeded =
    password_manager::PasswordManagerClient::ReauthSucceeded;
using InsecureType = password_manager::InsecureType;
using password_manager::InsecurityMetadata;
using password_manager::PasswordForm;
using password_manager::PasswordString;
using password_manager::StoredCredential;
using ::testing::_;
using ::testing::AtLeast;
using ::testing::AtMost;
using ::testing::Contains;
using ::testing::DoAll;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Exactly;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::Pointee;
using ::testing::Return;
using ::testing::ReturnRef;
using ::testing::SaveArg;

namespace views {
class Widget;
}
namespace {

MATCHER_P3(MatchesLoginAndURL,
           username,
           password,
           url,
           "matches username, password and url") {
  return arg.username_value == username && arg.password_value == password &&
         arg.url == url;
}

// A random URL.
constexpr char kExampleUrl[] = "http://example.com";
constexpr char16_t kExampleUsername[] = u"Bob";
constexpr char16_t kExamplePassword[] = u"pass";

constexpr char kExampleRpId[] = "example.com";

// Number of dismissals that for sure suppresses the bubble.
constexpr int kGreatDissmisalCount = 10;

class CredentialManagementDialogPromptMock : public AccountChooserPrompt,
                                             public AutoSigninFirstRunPrompt {
 public:
  MOCK_METHOD(void, ShowAccountChooser, (), (override));
  MOCK_METHOD(void, ShowAutoSigninPrompt, (), (override));
  MOCK_METHOD(void, ControllerGone, (), (override));
};

class PasswordLeakDialogMock : public CredentialLeakPrompt {
 public:
  MOCK_METHOD(bool, ShowCredentialLeakPrompt, (), (override));
  MOCK_METHOD(views::Widget*, GetWidgetForTesting, (), (override));
};

class TestPasswordManagerClient
    : public password_manager::StubPasswordManagerClient {
 public:
  TestPasswordManagerClient()
      : mock_profile_store_(new MockPasswordStoreInterface()) {
    sync_service_.GetUserSettings()->SetSelectedTypes(
        /*sync_everything=*/false,
        /*types=*/{syncer::UserSelectableType::kPasswords});
  }

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
  MOCK_METHOD(std::unique_ptr<device_reauth::DeviceAuthenticator>,
              GetDeviceAuthenticator,
              (),
              (override));
#endif

  MOCK_METHOD(void,
              StartTrustedVaultKeyRetrieval,
              (trusted_vault::TrustedVaultUserActionTriggerForUMA),
              (override));
  MOCK_METHOD(void, StartSyncPassphraseDecryption, (), (override));

  void SetAccountPasswordStore(
      scoped_refptr<MockPasswordStoreInterface> store) {
    mock_account_store_ = std::move(store);
  }

  MockPasswordStoreInterface* GetProfilePasswordStore() const override {
    return mock_profile_store_.get();
  }

  MockPasswordStoreInterface* GetAccountPasswordStore() const override {
    return mock_account_store_.get();
  }

  const syncer::SyncService* GetSyncService() const override {
    return &sync_service_;
  }

  syncer::TestSyncService& sync_service() { return sync_service_; }

 private:
  syncer::TestSyncService sync_service_;
  scoped_refptr<MockPasswordStoreInterface> mock_profile_store_;
  scoped_refptr<MockPasswordStoreInterface> mock_account_store_;
};

// This subclass is used to disable some code paths which are not essential for
// testing.
class TestManagePasswordsUIController : public ManagePasswordsUIController {
 public:
  TestManagePasswordsUIController(
      tabs::TabInterface& tab,
      content::WebContents* contents,
      password_manager::PasswordManagerClient* client);

  bool opened_automatic_bubble() const { return opened_automatic_bubble_; }

  page_actions::MockPageActionController& page_action_controller() {
    return page_action_controller_;
  }

  MOCK_METHOD(std::unique_ptr<AccountChooserPrompt>,
              CreateAccountChooser,
              (CredentialManagerDialogController*),
              (override));
  MOCK_METHOD(std::unique_ptr<AutoSigninFirstRunPrompt>,
              CreateAutoSigninPrompt,
              (CredentialManagerDialogController*),
              (override));
  MOCK_METHOD(std::unique_ptr<CredentialLeakPrompt>,
              CreateCredentialLeakPrompt,
              (CredentialLeakDialogController*),
              (override));
  MOCK_METHOD(bool, HasBrowserWindow, (), (override, const));
  MOCK_METHOD(void, OnUpdateBubbleAndIconVisibility, (), ());
  MOCK_METHOD(
      std::unique_ptr<password_manager::MovePasswordToAccountStoreHelper>,
      CreateMovePasswordToAccountStoreHelper,
      (const password_manager::PasswordForm& form,
       password_manager::metrics_util::MoveToAccountStoreTrigger trigger,
       base::OnceCallback<void()>),
      (override));

  using ManagePasswordsUIController::OnPasswordAutofilled;

  void OnPasswordAutofilled(
      const std::vector<password_manager::PasswordForm>& password_forms,
      const url::Origin& origin,
      const std::vector<password_manager::PasswordForm>& federated_matches) {
    ManagePasswordsUIController::OnPasswordAutofilled(
        password_manager::FromPasswordForms(password_forms), origin,
        password_manager::FromPasswordForms(federated_matches));
  }

 private:
  void UpdateBubbleAndIconVisibility() override;
  void HideBubble(bool initiated_by_bubble_manager) override;

  bool opened_automatic_bubble_ = false;

  page_actions::MockPageActionController page_action_controller_;
  ManagePasswordsPageActionController manage_passwords_page_action_controller_;
  std::unique_ptr<actions::ActionItem> passwords_action_item_;
  base::WeakPtrFactory<TestManagePasswordsUIController> test_weak_ptr_factory_{
      this};
};

TestManagePasswordsUIController::TestManagePasswordsUIController(
    tabs::TabInterface& tab,
    content::WebContents* contents,
    password_manager::PasswordManagerClient* client)
    : ManagePasswordsUIController(tab, contents),
      manage_passwords_page_action_controller_(tab, page_action_controller_) {
  passwords_action_item_ = actions::ActionItem::Builder()
                               .SetActionId(kActionShowPasswordsBubbleOrPage)
                               .Build();
  set_client(client);
}

void TestManagePasswordsUIController::UpdateBubbleAndIconVisibility() {
  ManagePasswordsUIController::UpdateBubbleAndIconVisibility();
  opened_automatic_bubble_ = IsAutomaticallyOpeningBubble();
  OnUpdateBubbleAndIconVisibility();
  // Manually invoke this because `OnUpdateBubbleAndIconVisibility()` skips it
  // due to the lack of a browser.
  base::WeakPtr<TestManagePasswordsUIController> weak_this =
      test_weak_ptr_factory_.GetWeakPtr();
  UpdatePasswordIconAndBubbleState(&manage_passwords_page_action_controller_,
                                   passwords_action_item_.get());
  if (weak_this && opened_automatic_bubble_) {
    OnBubbleShown();
  }
}

void TestManagePasswordsUIController::HideBubble(
    bool initiated_by_bubble_manager) {
  opened_automatic_bubble_ = false;
  if (std::exchange(opened_automatic_bubble_, false) &&
      !web_contents()->IsBeingDestroyed()) {
    OnBubbleHidden();
  }
}

password_manager::PasswordForm CreateInsecureCredential(PasswordForm form) {
  form.password_issues.insert(
      {InsecureType::kLeaked,
       InsecurityMetadata(
           base::Time(), password_manager::IsMuted(false),
           password_manager::TriggerBackendNotification(false))});
  return form;
}

class TestMockPasswordFormManagerForUI
    : public testing::StrictMock<
          password_manager::MockPasswordFormManagerForUI> {
 public:
  std::vector<password_manager::StoredCredential> stored_best;
};

std::unique_ptr<MockPasswordFormManagerForUI> CreateFormManagerWithBestMatches(
    const std::vector<PasswordForm>& best_matches,
    const PasswordForm* password_form,
    bool is_blocklisted = false) {
  auto form_manager = std::make_unique<TestMockPasswordFormManagerForUI>();
  form_manager->stored_best = password_manager::FromPasswordForms(best_matches);
  EXPECT_CALL(*form_manager, GetBestMatches())
      .WillRepeatedly(Return(
          base::span<const StoredCredential>(form_manager->stored_best)));
  EXPECT_CALL(*form_manager, GetFederatedMatches())
      .Times(AtMost(2))
      .WillRepeatedly(
          Return(base::span<const password_manager::StoredCredential>()));
  EXPECT_CALL(*form_manager, IsFetchCompleted()).WillRepeatedly(Return(true));
  EXPECT_CALL(*form_manager, IsPasswordUpdate()).WillRepeatedly(Return(false));
  EXPECT_CALL(*form_manager, GetURL())
      .Times(AtMost(2))
      .WillRepeatedly(ReturnRef(password_form->url));
  EXPECT_CALL(*form_manager, IsBlocklisted())
      .Times(AtMost(1))
      .WillOnce(Return(is_blocklisted));
  EXPECT_CALL(*form_manager, GetInteractionsStats())
      .Times(AtMost(1))
      .WillOnce(
          Return(base::span<const password_manager::InteractionsStats>()));
  EXPECT_CALL(*form_manager, GetInsecureCredentials())
      .Times(AtMost(1))
      .WillOnce(Return(base::span<const password_manager::StoredCredential>()));
  EXPECT_CALL(*form_manager, GetPendingCredentials())
      .WillRepeatedly(ReturnRef(*password_form));
  EXPECT_CALL(*form_manager, GetMetricsRecorder())
      .WillRepeatedly(Return(nullptr));
  return form_manager;
}

password_manager::PasswordForm CreatePasswordForm(
    const std::string& url,
    const std::u16string& username,
    std::u16string password) {
  PasswordForm password_form;
  password_form.url = GURL(url);
  password_form.signon_realm = GURL(url).GetWithEmptyPath().spec();
  password_form.username_value = username;
  password_form.password_value = PasswordString(std::move(password));
  return password_form;
}

}  // namespace

class ManagePasswordsUIControllerTest : public ChromeRenderViewHostTestHarness {
 public:
  ManagePasswordsUIControllerTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override;
  void TearDown() override;

  TestPasswordManagerClient& client() { return client_; }
  PasswordForm& test_local_form() { return test_local_form_; }
  PasswordForm& test_federated_form() { return test_federated_form_; }
  PasswordForm& submitted_form() { return submitted_form_; }
  CredentialManagementDialogPromptMock& dialog_prompt() {
    return dialog_prompt_;
  }

  TestManagePasswordsUIController* controller() {
    return static_cast<TestManagePasswordsUIController*>(
        ManagePasswordsUIController::FromWebContents(web_contents()));
  }
  void ResetController() { controller_.reset(); }
  tabs::MockTabInterface& mock_tab() { return mock_tab_; }

  void WaitForPasswordStore();

  std::vector<StoredCredential> insecure_storage_;

 private:
  TestPasswordManagerClient client_;
  tabs::MockTabInterface mock_tab_;
  std::unique_ptr<::testing::NiceMock<TestManagePasswordsUIController>>
      controller_;

  PasswordForm test_local_form_;
  PasswordForm test_federated_form_;
  PasswordForm submitted_form_;
  CredentialManagementDialogPromptMock dialog_prompt_;
};

void ManagePasswordsUIControllerTest::SetUp() {
  ChromeRenderViewHostTestHarness::SetUp();

  // Create the test UIController here so that it's bound to
  // |test_web_contents_|, and will be retrieved correctly via
  // ManagePasswordsUIController::FromWebContents in |controller()|.
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                       &mock_tab_);
  controller_ =
      std::make_unique<::testing::NiceMock<TestManagePasswordsUIController>>(
          mock_tab_, web_contents(), &client_);

  test_local_form_.url = GURL("http://example.com/login");
  test_local_form_.signon_realm =
      test_local_form_.url.DeprecatedGetOriginAsURL().spec();
  test_local_form_.username_value = u"username";
  test_local_form_.username_element = u"username_element";
  test_local_form_.password_value = PasswordString(u"12345");
  test_local_form_.password_element = u"password_element";
  test_local_form_.match_type = affiliations::MatchType::kExact;

  test_federated_form_.url = GURL("http://example.com/login");
  test_federated_form_.signon_realm =
      test_federated_form_.url.DeprecatedGetOriginAsURL().spec();
  test_federated_form_.username_value = u"username";
  test_federated_form_.federation_origin =
      url::SchemeHostPort(GURL("https://federation.test/"));
  test_federated_form_.match_type = affiliations::MatchType::kExact;

  submitted_form_ = test_local_form_;
  submitted_form_.username_value = u"submitted_username";
  submitted_form_.password_value = PasswordString(u"pass12345");

  // We need to be on a "webby" URL for most tests.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             GURL(kExampleUrl));
}

void ManagePasswordsUIControllerTest::TearDown() {
  // Ensures that the PasswordManagerClient outlives the controller, which is
  // the case outside of tests.
  controller_.reset();
  DeleteContents();
  ChromeRenderViewHostTestHarness::TearDown();
}

void ManagePasswordsUIControllerTest::WaitForPasswordStore() {
  task_environment()->RunUntilIdle();
}

TEST_F(ManagePasswordsUIControllerTest, DefaultState) {
  EXPECT_TRUE(controller()->GetOrigin().opaque());

  EXPECT_EQ(password_manager::ui::INACTIVE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, PasswordAutofilled) {
  std::vector<PasswordForm> forms = {test_local_form()};
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasswordAutofilled(
      forms, url::Origin::Create(forms.front().url), {});

  EXPECT_EQ(url::Origin::Create(test_local_form().url),
            controller()->GetOrigin());
  ASSERT_EQ(1u, controller()->GetCurrentForms().size());
  EXPECT_EQ(test_local_form().username_value,
            controller()->GetCurrentForms()[0]->username_value);

  // Controller should store a separate copy of the form as it doesn't own it.
  EXPECT_NE(&test_local_form(), controller()->GetCurrentForms()[0].get());

  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, PasswordSubmitted) {
  std::vector<PasswordForm> best_matches;
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  EXPECT_TRUE(controller()->opened_automatic_bubble());
  EXPECT_EQ(url::Origin::Create(test_local_form().url),
            controller()->GetOrigin());

  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, BlocklistedFormPasswordSubmitted) {
  std::vector<PasswordForm> best_matches;
  auto test_form_manager = CreateFormManagerWithBestMatches(
      best_matches, &submitted_form(), /*is_blocklisted=*/true);
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  EXPECT_FALSE(controller()->opened_automatic_bubble());

  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, PasswordSubmittedBubbleSuppressed) {
  std::vector<PasswordForm> best_matches;
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  std::vector<password_manager::InteractionsStats> stats(1);
  stats[0].origin_domain = submitted_form().url.DeprecatedGetOriginAsURL();
  stats[0].username_value = submitted_form().username_value;
  stats[0].dismissal_count = kGreatDissmisalCount;
  EXPECT_CALL(*test_form_manager, GetInteractionsStats)
      .WillRepeatedly(Return(stats));
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  EXPECT_FALSE(controller()->opened_automatic_bubble());
  ASSERT_TRUE(controller()->GetCurrentInteractionStats());
  EXPECT_EQ(stats[0], *controller()->GetCurrentInteractionStats());

  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, PasswordSubmittedBubbleNotSuppressed) {
  std::vector<PasswordForm> best_matches;
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  std::vector<password_manager::InteractionsStats> stats(1);
  stats[0].origin_domain = submitted_form().url.DeprecatedGetOriginAsURL();
  stats[0].username_value = u"not my username";
  stats[0].dismissal_count = kGreatDissmisalCount;
  EXPECT_CALL(*test_form_manager, GetInteractionsStats)
      .WillRepeatedly(Return(stats));
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  EXPECT_TRUE(controller()->opened_automatic_bubble());
  EXPECT_FALSE(controller()->GetCurrentInteractionStats());

  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, PasswordSubmittedBubbleCancelled) {
  // Test on the real controller.
  tabs::MockTabInterface local_mock_tab;
  std::unique_ptr<content::WebContents> web_content(CreateTestWebContents());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_content.get(),
                                                             GURL(kExampleUrl));
  tabs::TabLookupFromWebContents::CreateForWebContents(web_content.get(),
                                                       &local_mock_tab);
  auto owned_controller = std::make_unique<ManagePasswordsUIController>(
      local_mock_tab, web_content.get());
  ManagePasswordsUIController* controller =
      ManagePasswordsUIController::FromWebContents(web_content.get());
  controller->set_client(&client());

  std::vector<PasswordForm> best_matches;
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  // The bubble is ready to open but the tab is inactive. Therefore, we don't
  // call UpdateIconAndBubbleState here.
  controller->OnPasswordSubmitted(std::move(test_form_manager));
  EXPECT_TRUE(controller->IsAutomaticallyOpeningBubble());

  // The tab navigated in background. Because the controller's state has changed
  // the bubble shouldn't pop up anymore.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_content.get(), GURL("http://google.com"));
  EXPECT_FALSE(controller->IsAutomaticallyOpeningBubble());
}

TEST_F(ManagePasswordsUIControllerTest, PasswordSaved) {
  auto* mock_sentiment_service_ = static_cast<MockTrustSafetySentimentService*>(
      TrustSafetySentimentServiceFactory::GetInstance()
          ->SetTestingFactoryAndUse(
              profile(),
              base::BindRepeating(&BuildMockTrustSafetySentimentService)));
  EXPECT_CALL(*mock_sentiment_service_, SavedPassword());

  std::vector<PasswordForm> best_matches;
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  EXPECT_CALL(*test_form_manager, Save());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));

  base::HistogramTester histogram_tester;
  controller()->SavePassword(submitted_form().username_value,
                             submitted_form().password_value);
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
  histogram_tester.ExpectTotalCount(
      "PasswordManager.PasswordChangeRecoveryFlow", 0);
  histogram_tester.ExpectTotalCount(
      "PasswordManager.SaveWithTrustedVaultError.Outcome", 0);
}

struct ErrorResolutionTestParam {
  const char* test_name;
  password_manager::ActionableError triggering_error;
  base::test::FeatureRef feature_to_enable;
  base::test::FeatureRef feature_to_disable;
  const char* expected_histogram;
  const char* unexpected_histogram;  // To verify no cross-talk.
};

class ManagePasswordsUIControllerErrorResolutionTest
    : public ManagePasswordsUIControllerTest,
      public testing::WithParamInterface<ErrorResolutionTestParam> {
 protected:
  ManagePasswordsUIControllerErrorResolutionTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{GetParam().feature_to_enable},
        /*disabled_features=*/{GetParam().feature_to_disable});
  }

  MockPasswordFormManagerForUI& SetUpPendingPasswordBlockedByError(
      bool expect_save = false,
      testing::Cardinality expected_ui_updates = AtLeast(1)) {
    std::vector<PasswordForm> best_matches;
    auto test_form_manager =
        CreateFormManagerWithBestMatches(best_matches, &submitted_form());
    MockPasswordFormManagerForUI* raw_form_manager = test_form_manager.get();
    EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility())
        .Times(expected_ui_updates);
    EXPECT_CALL(*test_form_manager,
                GetPasswordStoreForSaving(Eq(submitted_form())))
        .WillRepeatedly(
            Return(password_manager::PasswordForm::Store::kProfileStore));
    EXPECT_CALL(*test_form_manager, Save()).Times(expect_save ? 1 : 0);
    // Simulate the recoverable error state that prevents saving the password.
    EXPECT_CALL(*client().GetProfilePasswordStore(), GetError())
        .WillRepeatedly(Return(GetParam().triggering_error));

    controller()->OnPasswordSubmitted(std::move(test_form_manager));
    EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
              controller()->GetState());
    EXPECT_EQ(GetParam().triggering_error,
              controller()->GetRecoverableErrorBlockingSaving());

    // This method is being called when the user presses the "Continue" button
    // on the password saving bubble.
    controller()->SavePasswordAfterErrorResolution(
        submitted_form().username_value, submitted_form().password_value);
    EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
              controller()->GetState());
    return *raw_form_manager;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// If the user started the error resolution flow, we must automatically save the
// password after the error is fixed.
TEST_P(ManagePasswordsUIControllerErrorResolutionTest,
       PasswordSavedAfterErrorResolution) {
  base::HistogramTester histogram_tester;
  SetUpPendingPasswordBlockedByError(
      /*expect_save=*/true, /*expected_ui_updates=*/Exactly(2));

  // Simulate the situation when `OnErrorStateChanged()` is being called but the
  // error state didn't change. In this case the password should remain in the
  // pending state.
  controller()->OnErrorStateChanged(client().GetProfilePasswordStore(),
                                    GetParam().triggering_error);
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
  histogram_tester.ExpectTotalCount(GetParam().expected_histogram, 0);

  // Simulate the situation when `OnErrorStateChanged()` is being called and the
  // blocking error has been fixed. In this case the password should be stored.
  EXPECT_CALL(*client().GetProfilePasswordStore(), GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  controller()->OnErrorStateChanged(
      client().GetProfilePasswordStore(),
      password_manager::ActionableError::kNoError);
  WaitForPasswordStore();
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
  EXPECT_FALSE(controller()->IsShowingBubble());
  histogram_tester.ExpectUniqueSample(
      GetParam().expected_histogram,
      password_manager::metrics_util::SaveWithTrustedVaultErrorOutcome::
          kSavedSuccessfully,
      1);

  // Subsequent `Cleanup()` on tab destruction must not log a second outcome.
  DeleteContents();
  histogram_tester.ExpectUniqueSample(
      GetParam().expected_histogram,
      password_manager::metrics_util::SaveWithTrustedVaultErrorOutcome::
          kSavedSuccessfully,
      1);
  histogram_tester.ExpectTotalCount(GetParam().unexpected_histogram, 0);
}

TEST_P(ManagePasswordsUIControllerErrorResolutionTest,
       PasswordSavedWithEditsAfterErrorResolution) {
  const std::u16string kEditedUsername = u"edited_username";
  const password_manager::PasswordString kEditedPassword(u"edited_password");

  PasswordForm pending_form = submitted_form();
  std::unique_ptr<MockPasswordFormManagerForUI> test_form_manager =
      CreateFormManagerWithBestMatches({}, &pending_form);
  EXPECT_CALL(*test_form_manager, GetPasswordStoreForSaving(_))
      .WillRepeatedly(
          Return(password_manager::PasswordForm::Store::kProfileStore));
  EXPECT_CALL(*test_form_manager, OnUpdateUsernameFromPrompt(kEditedUsername))
      .WillOnce(SaveArg<0>(&pending_form.username_value));
  EXPECT_CALL(*test_form_manager, OnUpdatePasswordFromPrompt(kEditedPassword))
      .WillOnce(SaveArg<0>(&pending_form.password_value));
  EXPECT_CALL(*test_form_manager, Save());

  EXPECT_CALL(*client().GetProfilePasswordStore(), GetError())
      .WillRepeatedly(Return(GetParam().triggering_error));

  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  controller()->SavePasswordAfterErrorResolution(kEditedUsername,
                                                 kEditedPassword);

  EXPECT_CALL(*client().GetProfilePasswordStore(), GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  controller()->OnErrorStateChanged(
      client().GetProfilePasswordStore(),
      password_manager::ActionableError::kNoError);
  WaitForPasswordStore();
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
}

// If the blocking error was already resolved by the time the user clicks
// "Continue", `SavePasswordAfterErrorResolution()` saves the password
// immediately.
TEST_P(ManagePasswordsUIControllerErrorResolutionTest,
       PasswordSavedImmediatelyWhenErrorAlreadyResolved) {
  std::vector<PasswordForm> best_matches;
  std::unique_ptr<MockPasswordFormManagerForUI> test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility()).Times(2);
  EXPECT_CALL(*test_form_manager,
              GetPasswordStoreForSaving(Eq(submitted_form())))
      .WillRepeatedly(
          Return(password_manager::PasswordForm::Store::kProfileStore));
  EXPECT_CALL(*test_form_manager, Save());
  EXPECT_CALL(*client().GetProfilePasswordStore(), GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  EXPECT_CALL(client(), StartTrustedVaultKeyRetrieval).Times(0);
  EXPECT_CALL(client(), StartSyncPassphraseDecryption).Times(0);

  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());

  controller()->SavePasswordAfterErrorResolution(
      submitted_form().username_value, submitted_form().password_value);
  controller()->StartErrorResolutionFlow(
      password_manager::ActionableError::kNoError);
  WaitForPasswordStore();
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
  EXPECT_FALSE(controller()->IsShowingBubble());
}

// If the user did not start the resolution flow (did not click the "Continue"
// button on the bubble), but the error has been resolved elsewhere (e.g. via
// the profile menu notification, or in a different browser window) - we must
// not automatically save the password. The UI should remain in
// `PENDING_PASSWORD_STATE` and `Save()` must not be called.
TEST_P(ManagePasswordsUIControllerErrorResolutionTest,
       PasswordBubbleClosedAfterErrorResolutionElsewhere) {
  base::HistogramTester histogram_tester;

  std::vector<PasswordForm> best_matches;
  std::unique_ptr<MockPasswordFormManagerForUI> test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  EXPECT_CALL(*test_form_manager,
              GetPasswordStoreForSaving(Eq(submitted_form())))
      .WillRepeatedly(
          Return(password_manager::PasswordForm::Store::kProfileStore));
  // `Save()` should NOT be called.
  EXPECT_CALL(*test_form_manager, Save()).Times(0);

  EXPECT_CALL(*client().GetProfilePasswordStore(), GetError())
      .WillRepeatedly(Return(GetParam().triggering_error));

  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());

  // Simulating the situation when the user doesn't click the "Continue" button.
  // In this case we do NOT call `SavePasswordAfterErrorResolution()` here.

  // Simulating that the error is fixed (e.g., this could happen if the user
  // fixes the error via some different UI flow - not related to the password
  // bubble).
  EXPECT_CALL(*client().GetProfilePasswordStore(), GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  controller()->OnErrorStateChanged(
      client().GetProfilePasswordStore(),
      password_manager::ActionableError::kNoError);

  // We expect the pending state in this case.
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
  DeleteContents();
  histogram_tester.ExpectTotalCount(GetParam().expected_histogram, 0);
  histogram_tester.ExpectTotalCount(GetParam().unexpected_histogram, 0);
}

TEST_P(ManagePasswordsUIControllerErrorResolutionTest,
       OnErrorStateChangedIgnoresNonRelevantStore) {
  base::HistogramTester histogram_tester;
  // 2 UI updates are expected:
  // 1) On password submission (showing the pending bubble / key icon).
  // 2) On error resolution save completion (updating icon to the saved state).
  SetUpPendingPasswordBlockedByError(
      /*expect_save=*/true, /*expected_ui_updates=*/Exactly(2));
  auto account_store = base::MakeRefCounted<MockPasswordStoreInterface>();
  client().SetAccountPasswordStore(account_store);

  // Error resolution from a non-relevant store (account store when saving to
  // profile store) must be ignored and the credential must remain pending.
  controller()->OnErrorStateChanged(
      account_store.get(), password_manager::ActionableError::kNoError);
  WaitForPasswordStore();
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
  histogram_tester.ExpectTotalCount(GetParam().expected_histogram, 0);

  // Error resolution from the relevant store (profile store) triggers
  // automatic saving.
  EXPECT_CALL(*client().GetProfilePasswordStore(), GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  controller()->OnErrorStateChanged(
      client().GetProfilePasswordStore(),
      password_manager::ActionableError::kNoError);
  WaitForPasswordStore();
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
  histogram_tester.ExpectUniqueSample(
      GetParam().expected_histogram,
      password_manager::metrics_util::SaveWithTrustedVaultErrorOutcome::
          kSavedSuccessfully,
      1);
  histogram_tester.ExpectTotalCount(GetParam().unexpected_histogram, 0);
}

TEST_P(ManagePasswordsUIControllerErrorResolutionTest,
       SaveBubbleNotHiddenOnErrorStateChanged) {
  auto test_form_manager =
      CreateFormManagerWithBestMatches(/*best_matches=*/{}, &submitted_form());
  EXPECT_CALL(*test_form_manager, GetPasswordStoreForSaving(_))
      .WillRepeatedly(
          Return(password_manager::PasswordForm::Store::kProfileStore));
  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  ASSERT_TRUE(controller()->opened_automatic_bubble());

  controller()->OnErrorStateChanged(client().GetProfilePasswordStore(),
                                    GetParam().triggering_error);
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
  EXPECT_TRUE(controller()->opened_automatic_bubble());
}

TEST_P(ManagePasswordsUIControllerErrorResolutionTest,
       PasswordNotSavedIfUserSignsOutAfterStartingErrorResolution) {
  base::HistogramTester histogram_tester;
  SetUpPendingPasswordBlockedByError();

  // User signs out instead of unlocking.
  client().sync_service().SetSignedOut();

  // The store reports that error cleared (e.g. sync error became `kNone`).
  EXPECT_CALL(*client().GetProfilePasswordStore(), GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  controller()->OnErrorStateChanged(
      client().GetProfilePasswordStore(),
      password_manager::ActionableError::kNoError);

  // Must remain in pending state and not automatically saved.
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
  histogram_tester.ExpectUniqueSample(
      GetParam().expected_histogram,
      password_manager::metrics_util::SaveWithTrustedVaultErrorOutcome::
          kErrorResolutionAbandoned,
      1);
  histogram_tester.ExpectTotalCount(GetParam().unexpected_histogram, 0);
}

TEST_P(ManagePasswordsUIControllerErrorResolutionTest,
       PasswordNotSavedIfUserDisablesPasswordSyncAfterStartingErrorResolution) {
  base::HistogramTester histogram_tester;
  SetUpPendingPasswordBlockedByError();

  // User turns off password sync in settings instead of unlocking.
  client().sync_service().GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, /*types=*/{});

  EXPECT_CALL(*client().GetProfilePasswordStore(), GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  controller()->OnErrorStateChanged(
      client().GetProfilePasswordStore(),
      password_manager::ActionableError::kNoError);

  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
  histogram_tester.ExpectUniqueSample(
      GetParam().expected_histogram,
      password_manager::metrics_util::SaveWithTrustedVaultErrorOutcome::
          kErrorResolutionAbandoned,
      1);
  histogram_tester.ExpectTotalCount(GetParam().unexpected_histogram, 0);
}

TEST_P(ManagePasswordsUIControllerErrorResolutionTest,
       PasswordNotSavedIfUserSwitchesAccountAfterStartingErrorResolution) {
  base::HistogramTester histogram_tester;
  SetUpPendingPasswordBlockedByError();

  // User switches account instead of unlocking.
  CoreAccountInfo other_account;
  other_account.email = "other@bar.com";
  other_account.gaia = GaiaId("other-gaia-id");
  other_account.account_id = CoreAccountId::FromGaiaId(other_account.gaia);
  client().sync_service().SetSignedIn(signin::ConsentLevel::kSignin,
                                      other_account);

  EXPECT_CALL(*client().GetProfilePasswordStore(), GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  controller()->OnErrorStateChanged(
      client().GetProfilePasswordStore(),
      password_manager::ActionableError::kNoError);

  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
  histogram_tester.ExpectUniqueSample(
      GetParam().expected_histogram,
      password_manager::metrics_util::SaveWithTrustedVaultErrorOutcome::
          kErrorResolutionAbandoned,
      1);
  histogram_tester.ExpectTotalCount(GetParam().unexpected_histogram, 0);
}

TEST_P(ManagePasswordsUIControllerErrorResolutionTest,
       SavePasswordAfterErrorResolutionImmediateSaveDoesNotLogOutcome) {
  base::HistogramTester histogram_tester;

  std::vector<PasswordForm> best_matches;
  std::unique_ptr<MockPasswordFormManagerForUI> test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility()).Times(2);
  EXPECT_CALL(*test_form_manager,
              GetPasswordStoreForSaving(Eq(submitted_form())))
      .WillRepeatedly(
          Return(password_manager::PasswordForm::Store::kProfileStore));
  EXPECT_CALL(*test_form_manager, Save());
  EXPECT_CALL(*client().GetProfilePasswordStore(), GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));

  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());

  // If the blocking error was already resolved (`kNoError`) before
  // `SavePasswordAfterErrorResolution()` is called,
  // `pending_auto_save_error_` is never set, the password is saved
  // immediately, and no error-resolution outcome is logged.
  controller()->SavePasswordAfterErrorResolution(
      submitted_form().username_value, submitted_form().password_value);
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
  histogram_tester.ExpectTotalCount(GetParam().expected_histogram, 0);
  histogram_tester.ExpectTotalCount(GetParam().unexpected_histogram, 0);
}

TEST_P(ManagePasswordsUIControllerErrorResolutionTest,
       PendingSaveSurvivesOtherStoreErrorAndLogsSavedOnce) {
  base::HistogramTester histogram_tester;
  SetUpPendingPasswordBlockedByError(/*expect_save=*/true);

  // An intermediate store error other than `kNoError` keeps the save pending
  // without logging an outcome.
  controller()->OnErrorStateChanged(
      client().GetProfilePasswordStore(),
      password_manager::ActionableError::kSignInNeeded);
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
  histogram_tester.ExpectTotalCount(GetParam().expected_histogram, 0);

  // When the error later clears to `kNoError`, the password is saved and
  // `kSavedSuccessfully` is logged once.
  EXPECT_CALL(*client().GetProfilePasswordStore(), GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  controller()->OnErrorStateChanged(
      client().GetProfilePasswordStore(),
      password_manager::ActionableError::kNoError);
  WaitForPasswordStore();
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
  histogram_tester.ExpectUniqueSample(
      GetParam().expected_histogram,
      password_manager::metrics_util::SaveWithTrustedVaultErrorOutcome::
          kSavedSuccessfully,
      1);
  histogram_tester.ExpectTotalCount(GetParam().unexpected_histogram, 0);
}

TEST_P(ManagePasswordsUIControllerErrorResolutionTest,
       ErrorResolutionOutcomeNeverForThisSite) {
  base::HistogramTester histogram_tester;
  MockPasswordFormManagerForUI& test_form_manager =
      SetUpPendingPasswordBlockedByError();
  EXPECT_CALL(test_form_manager, OnNeverClicked());

  controller()->NeverSavePassword();
  EXPECT_EQ(password_manager::ui::INACTIVE_STATE, controller()->GetState());
  histogram_tester.ExpectUniqueSample(
      GetParam().expected_histogram,
      password_manager::metrics_util::SaveWithTrustedVaultErrorOutcome::
          kNeverForThisSite,
      1);

  // Subsequent error resolution or tab destruction must not save or log a
  // second outcome.
  EXPECT_CALL(*client().GetProfilePasswordStore(), GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  controller()->OnErrorStateChanged(
      client().GetProfilePasswordStore(),
      password_manager::ActionableError::kNoError);
  DeleteContents();
  histogram_tester.ExpectUniqueSample(
      GetParam().expected_histogram,
      password_manager::metrics_util::SaveWithTrustedVaultErrorOutcome::
          kNeverForThisSite,
      1);
  histogram_tester.ExpectTotalCount(GetParam().unexpected_histogram, 0);
}

TEST_P(ManagePasswordsUIControllerErrorResolutionTest,
       ErrorResolutionOutcomeTabDestroyedOnCleanup) {
  base::HistogramTester histogram_tester;
  SetUpPendingPasswordBlockedByError();

  DeleteContents();
  histogram_tester.ExpectUniqueSample(
      GetParam().expected_histogram,
      password_manager::metrics_util::SaveWithTrustedVaultErrorOutcome::
          kTabDestroyed,
      1);
  histogram_tester.ExpectTotalCount(GetParam().unexpected_histogram, 0);
}

TEST_P(ManagePasswordsUIControllerErrorResolutionTest,
       ErrorResolutionOutcomeAbandonedOnNavigation) {
  base::HistogramTester histogram_tester;
  SetUpPendingPasswordBlockedByError();

  controller()->OnBubbleHidden();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             GURL(kExampleUrl));
  histogram_tester.ExpectUniqueSample(
      GetParam().expected_histogram,
      password_manager::metrics_util::SaveWithTrustedVaultErrorOutcome::
          kErrorResolutionAbandoned,
      1);
  histogram_tester.ExpectTotalCount(GetParam().unexpected_histogram, 0);
}

TEST_P(ManagePasswordsUIControllerErrorResolutionTest,
       ErrorResolutionOutcomeAbandonedOnNewPasswordSubmitted) {
  base::HistogramTester histogram_tester;
  SetUpPendingPasswordBlockedByError();

  std::vector<PasswordForm> best_matches;
  std::unique_ptr<MockPasswordFormManagerForUI> second_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  controller()->OnPasswordSubmitted(std::move(second_form_manager));
  histogram_tester.ExpectUniqueSample(
      GetParam().expected_histogram,
      password_manager::metrics_util::SaveWithTrustedVaultErrorOutcome::
          kErrorResolutionAbandoned,
      1);
  histogram_tester.ExpectTotalCount(GetParam().unexpected_histogram, 0);
}

TEST_P(ManagePasswordsUIControllerErrorResolutionTest,
       ErrorResolutionOutcomeAbandonedOnManualFallbackForSaving) {
  base::HistogramTester histogram_tester;
  SetUpPendingPasswordBlockedByError();

  std::vector<PasswordForm> best_matches;
  std::unique_ptr<MockPasswordFormManagerForUI> fallback_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  EXPECT_CALL(*fallback_form_manager,
              GetPasswordStoreForSaving(Eq(submitted_form())))
      .WillRepeatedly(
          Return(password_manager::PasswordForm::Store::kProfileStore));
  EXPECT_CALL(*fallback_form_manager, Save()).Times(0);

  controller()->OnShowManualFallbackForSaving(std::move(fallback_form_manager),
                                              /*has_generated_password=*/false,
                                              /*is_update=*/false);
  histogram_tester.ExpectUniqueSample(
      GetParam().expected_histogram,
      password_manager::metrics_util::SaveWithTrustedVaultErrorOutcome::
          kErrorResolutionAbandoned,
      1);

  // When the blocking error later resolves, the unsubmitted manual fallback
  // form must not be auto-saved and no second outcome is logged.
  EXPECT_CALL(*client().GetProfilePasswordStore(), GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  controller()->OnErrorStateChanged(
      client().GetProfilePasswordStore(),
      password_manager::ActionableError::kNoError);
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
  histogram_tester.ExpectUniqueSample(
      GetParam().expected_histogram,
      password_manager::metrics_util::SaveWithTrustedVaultErrorOutcome::
          kErrorResolutionAbandoned,
      1);
  histogram_tester.ExpectTotalCount(GetParam().unexpected_histogram, 0);
}

TEST_P(ManagePasswordsUIControllerErrorResolutionTest,
       GetRecoverableErrorBlockingSaving) {
  // Returns `std::nullopt` when there is no form manager.
  EXPECT_EQ(controller()->GetRecoverableErrorBlockingSaving(), std::nullopt);

  auto test_form_manager =
      CreateFormManagerWithBestMatches(/*best_matches=*/{}, &submitted_form());
  EXPECT_CALL(*test_form_manager,
              GetPasswordStoreForSaving(Eq(submitted_form())))
      .WillRepeatedly(
          Return(password_manager::PasswordForm::Store::kProfileStore));
  EXPECT_CALL(*client().GetProfilePasswordStore(), GetError())
      .WillRepeatedly(Return(GetParam().triggering_error));

  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  EXPECT_EQ(controller()->GetRecoverableErrorBlockingSaving(),
            GetParam().triggering_error);

  // Unrecoverable errors return `std::nullopt`.
  EXPECT_CALL(*client().GetProfilePasswordStore(), GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kInactionable));
  EXPECT_EQ(controller()->GetRecoverableErrorBlockingSaving(), std::nullopt);

  // `kNoError` returns `std::nullopt`.
  EXPECT_CALL(*client().GetProfilePasswordStore(), GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  EXPECT_EQ(controller()->GetRecoverableErrorBlockingSaving(), std::nullopt);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ManagePasswordsUIControllerErrorResolutionTest,
    testing::Values(
        ErrorResolutionTestParam{
            .test_name = "TrustedVaultError",
            .triggering_error =
                password_manager::ActionableError::kTrustedVaultKeyNeeded,
            .feature_to_enable = password_manager::features::
                kPasswordSaveInContextErrorResolution,
            .feature_to_disable = password_manager::features::
                kPasswordSaveInContextPassphraseErrorResolution,
            .expected_histogram =
                "PasswordManager.SaveWithTrustedVaultError.Outcome",
            .unexpected_histogram =
                "PasswordManager.SaveWithCustomPassphraseError.Outcome",
        },
        ErrorResolutionTestParam{
            .test_name = "CustomPassphraseError",
            .triggering_error =
                password_manager::ActionableError::kNeedsPassphrase,
            .feature_to_enable = password_manager::features::
                kPasswordSaveInContextPassphraseErrorResolution,
            .feature_to_disable = password_manager::features::
                kPasswordSaveInContextErrorResolution,
            .expected_histogram =
                "PasswordManager.SaveWithCustomPassphraseError.Outcome",
            .unexpected_histogram =
                "PasswordManager.SaveWithTrustedVaultError.Outcome",
        }),
    [](const testing::TestParamInfo<ErrorResolutionTestParam>& info) {
      return info.param.test_name;
    });

TEST_F(ManagePasswordsUIControllerTest,
       StartErrorResolutionFlowDelegatesToClient) {
  EXPECT_CALL(client(), StartTrustedVaultKeyRetrieval(
                            trusted_vault::TrustedVaultUserActionTriggerForUMA::
                                kPasswordSavePrompt));
  controller()->StartErrorResolutionFlow(
      password_manager::ActionableError::kTrustedVaultKeyNeeded);
  testing::Mock::VerifyAndClearExpectations(&client());

  EXPECT_CALL(client(), StartSyncPassphraseDecryption());
  controller()->StartErrorResolutionFlow(
      password_manager::ActionableError::kNeedsPassphrase);
  testing::Mock::VerifyAndClearExpectations(&client());

  EXPECT_CALL(client(), StartTrustedVaultKeyRetrieval).Times(0);
  EXPECT_CALL(client(), StartSyncPassphraseDecryption).Times(0);
  controller()->StartErrorResolutionFlow(
      password_manager::ActionableError::kNoError);
}

TEST_F(ManagePasswordsUIControllerTest,
       ImmediateSaveWithBothErrorResolutionFeaturesEnabledDoesNotLogOutcome) {
  base::test::ScopedFeatureList both_features;
  both_features.InitWithFeatures(
      /*enabled_features=*/
      {password_manager::features::kPasswordSaveInContextErrorResolution,
       password_manager::features::
           kPasswordSaveInContextPassphraseErrorResolution},
      /*disabled_features=*/{});

  base::HistogramTester histogram_tester;
  std::vector<PasswordForm> best_matches;
  std::unique_ptr<MockPasswordFormManagerForUI> test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility()).Times(2);
  EXPECT_CALL(*test_form_manager,
              GetPasswordStoreForSaving(Eq(submitted_form())))
      .WillRepeatedly(
          Return(password_manager::PasswordForm::Store::kProfileStore));
  EXPECT_CALL(*test_form_manager, Save());
  EXPECT_CALL(*client().GetProfilePasswordStore(), GetError())
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));

  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  controller()->SavePasswordAfterErrorResolution(
      submitted_form().username_value, submitted_form().password_value);
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
  histogram_tester.ExpectTotalCount(
      "PasswordManager.SaveWithTrustedVaultError.Outcome", 0);
  histogram_tester.ExpectTotalCount(
      "PasswordManager.SaveWithCustomPassphraseError.Outcome", 0);
}

TEST_F(ManagePasswordsUIControllerTest, BackupPasswordSaved) {
  using UkmEntry = ukm::builders::PasswordManager_ChangeRecovery;
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  auto* mock_sentiment_service_ = static_cast<MockTrustSafetySentimentService*>(
      TrustSafetySentimentServiceFactory::GetInstance()
          ->SetTestingFactoryAndUse(
              profile(),
              base::BindRepeating(&BuildMockTrustSafetySentimentService)));
  EXPECT_CALL(*mock_sentiment_service_, SavedPassword());
  const std::u16string backup_password = u"backup";
  PasswordForm submitted_form;
  submitted_form.username_value = kExampleUsername;
  submitted_form.password_value =
      PasswordString(std::u16string(backup_password));
  PasswordForm stored_matching_form;
  stored_matching_form.username_value = kExampleUsername;
  stored_matching_form.password_value = PasswordString(kExamplePassword);
  stored_matching_form.SetPasswordBackupNote(backup_password);
  stored_matching_form.type =
      password_manager::PasswordForm::Type::kChangeSubmission;
  auto test_form_manager = CreateFormManagerWithBestMatches(
      /*best_matches=*/{stored_matching_form}, &submitted_form);

  EXPECT_CALL(*test_form_manager, Save());
  controller()->OnUpdatePasswordSubmitted(std::move(test_form_manager));
  controller()->SavePassword(submitted_form.username_value,
                             submitted_form.password_value);
  // Advance the clock to trigger the delayed survey task and wait until it
  // actually launches.
  task_environment()->AdvanceClock(base::Seconds(2));
  task_environment()->RunUntilIdle();

  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordChangeRecoveryFlow",
      password_manager::metrics_util::PasswordChangeRecoveryFlowState::
          kPrimaryPasswordUpdated,
      1);
  auto ukm_entries = test_ukm_recorder.GetEntriesByName(UkmEntry::kEntryName);
  EXPECT_EQ(1u, ukm_entries.size());
  ukm::TestUkmRecorder::ExpectEntryMetric(
      ukm_entries[0], UkmEntry::kPasswordChangeRecoveryFlowName,
      static_cast<int>(
          password_manager::metrics_util::PasswordChangeRecoveryFlowState::
              kPrimaryPasswordUpdated));
}

TEST_F(ManagePasswordsUIControllerTest, PhishedPasswordUpdated) {
  auto* mock_sentiment_service = static_cast<MockTrustSafetySentimentService*>(
      TrustSafetySentimentServiceFactory::GetInstance()
          ->SetTestingFactoryAndUse(
              profile(),
              base::BindRepeating(&BuildMockTrustSafetySentimentService)));

  submitted_form().password_issues.insert(
      {InsecureType::kPhished, InsecurityMetadata()});
  std::vector<PasswordForm> best_matches;
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  EXPECT_CALL(*test_form_manager, Save());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  EXPECT_CALL(*mock_sentiment_service, PhishedPasswordUpdateFinished());
  controller()->SavePassword(submitted_form().username_value,
                             submitted_form().password_value);
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, PasswordSavedUKMRecording) {
  using UkmEntry = ukm::builders::PasswordForm;
  const struct {
    // Whether to simulate editing the username or picking a different password.
    bool edit_username;
    bool change_password;
    // The UMA sample expected for PasswordManager.EditsInSaveBubble.
    base::HistogramBase::Sample32 expected_uma_sample;
  } kTests[] = {
      {false, false, 0}, {true, false, 1}, {false, true, 2}, {true, true, 3}};

  for (const auto& test : kTests) {
    SCOPED_TRACE(testing::Message()
                 << "edit_username = " << test.edit_username
                 << ", change_password = " << test.change_password);
    base::HistogramTester histogram_tester;
    ukm::TestAutoSetUkmRecorder test_ukm_recorder;

    // Setup metrics recorder.
    ukm::SourceId source_id = test_ukm_recorder.GetNewSourceID();
    auto recorder =
        base::MakeRefCounted<password_manager::PasswordFormMetricsRecorder>(
            true /*is_main_frame_secure*/, source_id, /*pref_service=*/nullptr,
            client().GetProfileMetricsService());

    // Exercise controller.
    std::vector<PasswordForm> best_matches;
    auto test_form_manager =
        CreateFormManagerWithBestMatches(best_matches, &submitted_form());
    EXPECT_CALL(*test_form_manager, GetMetricsRecorder)
        .WillRepeatedly(Return(recorder.get()));
    EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
    EXPECT_CALL(*test_form_manager,
                OnUpdateUsernameFromPrompt(std::u16string(u"other_username")))
        .Times(test.edit_username);
    EXPECT_CALL(*test_form_manager,
                OnUpdatePasswordFromPrompt(PasswordString(u"other_pwd")))
        .Times(test.change_password);
    EXPECT_CALL(*test_form_manager, Save());
    controller()->OnPasswordSubmitted(std::move(test_form_manager));

    controller()->SavePassword(
        test.edit_username ? u"other_username"
                           : submitted_form().username_value,
        test.change_password ? PasswordString(u"other_pwd")
                             : submitted_form().password_value);
    EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());

    // Fake navigation so that the old form manager gets destroyed and
    // reports its metrics. Need to close the bubble, otherwise the bubble
    // state is retained on navigation, and the PasswordFormManager is not
    // destroyed.
    EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
    controller()->OnBubbleHidden();
    EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(), GURL(kExampleUrl));

    recorder = nullptr;
    ASSERT_TRUE(testing::Mock::VerifyAndClearExpectations(controller()));

    // Verify metrics.
    const auto& entries =
        test_ukm_recorder.GetEntriesByName(UkmEntry::kEntryName);
    EXPECT_EQ(1u, entries.size());
    for (const ukm::mojom::UkmEntry* entry : entries) {
      EXPECT_EQ(source_id, entry->source_id);

      if (test.edit_username) {
        test_ukm_recorder.ExpectEntryMetric(
            entry, UkmEntry::kUser_Action_EditedUsernameInBubbleName, 1u);
      } else {
        EXPECT_FALSE(test_ukm_recorder.EntryHasMetric(
            entry, UkmEntry::kUser_Action_EditedUsernameInBubbleName));
      }

      if (test.change_password) {
        test_ukm_recorder.ExpectEntryMetric(
            entry, UkmEntry::kUser_Action_SelectedDifferentPasswordInBubbleName,
            1u);
      } else {
        EXPECT_FALSE(test_ukm_recorder.EntryHasMetric(
            entry,
            UkmEntry::kUser_Action_SelectedDifferentPasswordInBubbleName));
      }
    }

    histogram_tester.ExpectUniqueSample("PasswordManager.EditsInSaveBubble",
                                        test.expected_uma_sample, 1);
  }
}

TEST_F(ManagePasswordsUIControllerTest, PasswordBlocklisted) {
  std::vector<PasswordForm> best_matches;
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());

  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  EXPECT_CALL(*test_form_manager, OnNeverClicked());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));

  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->NeverSavePassword();
  EXPECT_EQ(password_manager::ui::INACTIVE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest,
       PasswordBlocklistedWithExistingCredentials) {
  std::vector<PasswordForm> best_matches = {test_local_form()};
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  EXPECT_CALL(*test_form_manager, OnNeverClicked());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));

  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->NeverSavePassword();
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, NormalNavigations) {
  std::vector<PasswordForm> best_matches = {test_local_form()};
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());

  // Fake-navigate. We expect the bubble's state to persist so a user reasonably
  // has been able to interact with the bubble. This happens on
  // `accounts.google.com`, for instance.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             GURL(kExampleUrl));
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, NormalNavigationsClosedBubble) {
  std::vector<PasswordForm> best_matches;
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  EXPECT_CALL(*test_form_manager, Save());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  controller()->SavePassword(submitted_form().username_value,
                             submitted_form().password_value);
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnBubbleHidden();
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());

  // Fake-navigate. There is no bubble, reset the state.
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             GURL(kExampleUrl));
  EXPECT_EQ(password_manager::ui::INACTIVE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, PasswordSubmittedToNonWebbyURL) {
  // Navigate to a non-webby URL, then see what happens!
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("chrome://sign-in"));

  std::vector<PasswordForm> best_matches;
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  EXPECT_TRUE(controller()->GetOrigin().opaque());

  EXPECT_EQ(password_manager::ui::INACTIVE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest,
       OnBiometricAuthTransitionWhenStateInactive) {
  EXPECT_EQ(password_manager::ui::INACTIVE_STATE, controller()->GetState());
  controller()->OnBiometricAuthenticationForFilling(profile()->GetPrefs());
  ASSERT_EQ(password_manager::ui::INACTIVE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, BlocklistedElsewhere) {
  std::vector<PasswordForm> forms;
  forms.push_back(test_local_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasswordAutofilled(
      forms, url::Origin::Create(forms.front().url), {});

  test_local_form().blocked_by_user = true;
  password_manager::PasswordStoreChange change(
      password_manager::PasswordStoreChange::ADD,
      password_manager::FromPasswordForm(test_local_form()));
  password_manager::PasswordStoreChangeList list(1, change);
  controller()->OnLoginsChanged(/*unused source store:*/ nullptr, list);

  EXPECT_EQ(url::Origin::Create(test_local_form().url),
            controller()->GetOrigin());

  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, AutomaticPasswordSave) {
  std::vector<PasswordForm> best_matches;
  std::unique_ptr<MockPasswordFormManagerForUI> test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  EXPECT_CALL(*test_form_manager,
              GetPasswordStoreForSaving(Eq(submitted_form())))
      .WillOnce(Return(password_manager::PasswordForm::Store::kAccountStore));
  controller()->OnAutomaticPasswordSave(std::move(test_form_manager),
                                        /*is_update_confirmation=*/false);
  EXPECT_EQ(password_manager::ui::SAVE_CONFIRMATION_STATE,
            controller()->GetState());

  // The form is saved in the account store so the `in_store` field should
  // reflect that.
  PasswordForm expected_form = submitted_form();
  expected_form.in_store = password_manager::PasswordForm::Store::kAccountStore;
  ASSERT_EQ(controller()->GetCurrentForms().size(), 1u);
  EXPECT_EQ(*(controller()->GetCurrentForms()[0]), expected_form);
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnBubbleHidden();
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, ChooseCredentialLocal) {
  std::vector<std::unique_ptr<PasswordForm>> local_credentials;
  local_credentials.emplace_back(new PasswordForm(test_local_form()));
  url::Origin origin = url::Origin::Create(GURL(kExampleUrl));
  CredentialManagerDialogController* dialog_controller = nullptr;
  auto prompt = std::make_unique<CredentialManagementDialogPromptMock>();
  auto* prompt_ptr = prompt.get();
  EXPECT_CALL(*controller(), CreateAccountChooser(_))
      .WillOnce(
          DoAll(SaveArg<0>(&dialog_controller), Return(std::move(prompt))));
  EXPECT_CALL(*prompt_ptr, ShowAccountChooser());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  EXPECT_CALL(*controller(), HasBrowserWindow()).WillOnce(Return(true));
  base::MockCallback<ManagePasswordsState::CredentialsCallback> choose_callback;
  EXPECT_TRUE(controller()->OnChooseCredentials(std::move(local_credentials),
                                                origin, choose_callback.Get()));
  EXPECT_EQ(password_manager::ui::CREDENTIAL_REQUEST_STATE,
            controller()->GetState());
  EXPECT_EQ(origin, controller()->GetOrigin());
  EXPECT_THAT(controller()->GetCurrentForms(),
              ElementsAre(Pointee(test_local_form())));
  ASSERT_THAT(dialog_controller->GetLocalForms(),
              ElementsAre(Pointee(test_local_form())));

  EXPECT_CALL(*prompt_ptr, ControllerGone());
  EXPECT_CALL(choose_callback, Run(Pointee(test_local_form())));
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  dialog_controller->OnChooseCredentials(
      *dialog_controller->GetLocalForms()[0],
      password_manager::CredentialType::CREDENTIAL_TYPE_PASSWORD);
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
}

// Regression test for crbug.com/598941584: verifies that if the credentials
// callback synchronously destroys `ManagePasswordsUIController` (for example,
// via showing the auto sign-in first-run dialog closing the tab),
// `ChooseCredential()` exits cleanly without touching freed state or updating
// the bubble/icon.
TEST_F(ManagePasswordsUIControllerTest,
       ChooseCredentialControllerDestroyedInCallback) {
  // Open the account chooser with a callback that destroys the controller.
  std::vector<std::unique_ptr<PasswordForm>> local_credentials;
  local_credentials.push_back(
      std::make_unique<PasswordForm>(test_local_form()));
  url::Origin origin = url::Origin::Create(GURL(kExampleUrl));
  CredentialManagerDialogController* dialog_controller = nullptr;
  auto prompt = std::make_unique<CredentialManagementDialogPromptMock>();
  auto* prompt_ptr = prompt.get();
  EXPECT_CALL(*controller(), CreateAccountChooser(_))
      .WillOnce(
          DoAll(SaveArg<0>(&dialog_controller), Return(std::move(prompt))));
  EXPECT_CALL(*prompt_ptr, ShowAccountChooser());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  EXPECT_CALL(*controller(), HasBrowserWindow()).WillOnce(Return(true));
  bool callback_ran = false;
  ASSERT_TRUE(controller()->OnChooseCredentials(
      std::move(local_credentials), origin,
      base::BindLambdaForTesting([&](const PasswordForm* form) {
        callback_ran = true;
        EXPECT_THAT(form, Pointee(test_local_form()));
        ResetController();
      })));

  // Accept the credential: post-callback UI updates must be skipped after
  // synchronous controller destruction.
  EXPECT_CALL(*prompt_ptr, ControllerGone());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility()).Times(0);
  dialog_controller->OnChooseCredentials(
      *dialog_controller->GetLocalForms()[0],
      password_manager::CredentialType::CREDENTIAL_TYPE_PASSWORD);
  EXPECT_TRUE(callback_ran);
  EXPECT_EQ(controller(), nullptr);
}

// Regression test for crbug.com/598941584: verifies that if the credentials
// callback destroys `WebContents` (running `Cleanup()` and clearing
// `web_contents()` while the controller instance is still alive),
// `ChooseCredential()` bails out before calling
// `UpdateBubbleAndIconVisibility()`.
TEST_F(ManagePasswordsUIControllerTest,
       ChooseCredentialWebContentsDestroyedInCallback) {
  // Open the account chooser with a callback that tears down `WebContents`.
  std::vector<std::unique_ptr<PasswordForm>> local_credentials;
  local_credentials.push_back(
      std::make_unique<PasswordForm>(test_local_form()));
  url::Origin origin = url::Origin::Create(GURL(kExampleUrl));
  CredentialManagerDialogController* dialog_controller = nullptr;
  auto prompt = std::make_unique<CredentialManagementDialogPromptMock>();
  auto* prompt_ptr = prompt.get();
  EXPECT_CALL(*controller(), CreateAccountChooser(_))
      .WillOnce(
          DoAll(SaveArg<0>(&dialog_controller), Return(std::move(prompt))));
  EXPECT_CALL(*prompt_ptr, ShowAccountChooser());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  EXPECT_CALL(*controller(), HasBrowserWindow()).WillOnce(Return(true));
  TestManagePasswordsUIController* const ui_controller = controller();
  ASSERT_TRUE(ui_controller->OnChooseCredentials(
      std::move(local_credentials), origin,
      base::BindLambdaForTesting(
          [&](const PasswordForm* form) { DeleteContents(); })));

  // Accept the credential: once `web_contents()` is cleared, no post-callback
  // UI update may run.
  EXPECT_CALL(*prompt_ptr, ControllerGone());
  EXPECT_CALL(*ui_controller, OnUpdateBubbleAndIconVisibility()).Times(0);
  dialog_controller->OnChooseCredentials(
      *dialog_controller->GetLocalForms()[0],
      password_manager::CredentialType::CREDENTIAL_TYPE_PASSWORD);
  EXPECT_EQ(ui_controller->web_contents(), nullptr);
}

// Verifies that if the credentials callback synchronously navigates and moves
// `passwords_data_` out of `CREDENTIAL_REQUEST_STATE` (into `INACTIVE_STATE`),
// `ChooseCredential()` skips `TransitionToState(MANAGE_STATE)` instead of
// hitting `CHECK_NE(INACTIVE_STATE, state_)` or overwriting the new state.
TEST_F(ManagePasswordsUIControllerTest,
       ChooseCredentialStateChangedInCallback) {
  // Open the account chooser with a callback that commits a navigation.
  std::vector<std::unique_ptr<PasswordForm>> local_credentials;
  local_credentials.push_back(
      std::make_unique<PasswordForm>(test_local_form()));
  url::Origin origin = url::Origin::Create(GURL(kExampleUrl));
  CredentialManagerDialogController* dialog_controller = nullptr;
  auto prompt = std::make_unique<CredentialManagementDialogPromptMock>();
  auto* prompt_ptr = prompt.get();
  EXPECT_CALL(*controller(), CreateAccountChooser(_))
      .WillOnce(
          DoAll(SaveArg<0>(&dialog_controller), Return(std::move(prompt))));
  EXPECT_CALL(*prompt_ptr, ShowAccountChooser());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  EXPECT_CALL(*controller(), HasBrowserWindow()).WillOnce(Return(true));
  ASSERT_TRUE(controller()->OnChooseCredentials(
      std::move(local_credentials), origin,
      base::BindLambdaForTesting([&](const PasswordForm* form) {
        content::NavigationSimulator::NavigateAndCommitFromBrowser(
            web_contents(), GURL("http://other.example.com"));
      })));

  // Accept the credential: `PrimaryPageChanged()` triggers one UI update and
  // sets `INACTIVE_STATE`; `ChooseCredential()` must not trigger a second
  // update or transition back to `MANAGE_STATE`.
  EXPECT_CALL(*prompt_ptr, ControllerGone());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  dialog_controller->OnChooseCredentials(
      *dialog_controller->GetLocalForms()[0],
      password_manager::CredentialType::CREDENTIAL_TYPE_PASSWORD);
  EXPECT_EQ(controller()->GetState(), password_manager::ui::INACTIVE_STATE);
}

// Verifies that if activating the account chooser dialog synchronously
// destroys `ManagePasswordsUIController`, `OnChooseCredentials()` skips
// `UpdateBubbleAndIconVisibility()` and still returns `true` so callers do not
// fall back to touching freed tab-owned state.
TEST_F(ManagePasswordsUIControllerTest,
       OnChooseCredentialsControllerDestroyedWhileShowingDialog) {
  std::vector<std::unique_ptr<PasswordForm>> local_credentials;
  local_credentials.push_back(
      std::make_unique<PasswordForm>(test_local_form()));
  url::Origin origin = url::Origin::Create(GURL(kExampleUrl));
  auto prompt = std::make_unique<CredentialManagementDialogPromptMock>();
  auto* prompt_ptr = prompt.get();
  EXPECT_CALL(*controller(), CreateAccountChooser(_))
      .WillOnce(Return(std::move(prompt)));
  // Simulate synchronous tab destruction during modal widget activation.
  EXPECT_CALL(*prompt_ptr, ShowAccountChooser()).WillOnce([this]() {
    ResetController();
  });
  EXPECT_CALL(*prompt_ptr, ControllerGone());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility()).Times(0);
  EXPECT_CALL(*controller(), HasBrowserWindow()).WillOnce(Return(true));

  base::MockCallback<ManagePasswordsState::CredentialsCallback> choose_callback;
  EXPECT_TRUE(controller()->OnChooseCredentials(std::move(local_credentials),
                                                origin, choose_callback.Get()));
  EXPECT_EQ(controller(), nullptr);
}

TEST_F(ManagePasswordsUIControllerTest, ChooseCredentialLocalButFederated) {
  std::vector<std::unique_ptr<PasswordForm>> local_credentials;
  local_credentials.emplace_back(new PasswordForm(test_federated_form()));
  url::Origin origin = url::Origin::Create(GURL(kExampleUrl));
  CredentialManagerDialogController* dialog_controller = nullptr;
  auto prompt = std::make_unique<CredentialManagementDialogPromptMock>();
  auto* prompt_ptr = prompt.get();
  EXPECT_CALL(*controller(), CreateAccountChooser(_))
      .WillOnce(
          DoAll(SaveArg<0>(&dialog_controller), Return(std::move(prompt))));
  EXPECT_CALL(*prompt_ptr, ShowAccountChooser());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  EXPECT_CALL(*controller(), HasBrowserWindow()).WillOnce(Return(true));
  base::MockCallback<ManagePasswordsState::CredentialsCallback> choose_callback;
  EXPECT_TRUE(controller()->OnChooseCredentials(std::move(local_credentials),
                                                origin, choose_callback.Get()));
  EXPECT_EQ(password_manager::ui::CREDENTIAL_REQUEST_STATE,
            controller()->GetState());
  EXPECT_EQ(origin, controller()->GetOrigin());
  EXPECT_THAT(controller()->GetCurrentForms(),
              ElementsAre(Pointee(test_federated_form())));
  ASSERT_THAT(dialog_controller->GetLocalForms(),
              ElementsAre(Pointee(test_federated_form())));

  EXPECT_CALL(*prompt_ptr, ControllerGone());
  EXPECT_CALL(choose_callback, Run(Pointee(test_federated_form())));
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  dialog_controller->OnChooseCredentials(
      *dialog_controller->GetLocalForms()[0],
      password_manager::CredentialType::CREDENTIAL_TYPE_PASSWORD);
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, ChooseCredentialCancel) {
  std::vector<std::unique_ptr<PasswordForm>> local_credentials;
  local_credentials.emplace_back(new PasswordForm(test_local_form()));
  url::Origin origin = url::Origin::Create(GURL(kExampleUrl));
  CredentialManagerDialogController* dialog_controller = nullptr;
  auto prompt = std::make_unique<CredentialManagementDialogPromptMock>();
  auto* prompt_ptr = prompt.get();
  EXPECT_CALL(*controller(), CreateAccountChooser(_))
      .WillOnce(
          DoAll(SaveArg<0>(&dialog_controller), Return(std::move(prompt))));
  EXPECT_CALL(*prompt_ptr, ShowAccountChooser());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  EXPECT_CALL(*controller(), HasBrowserWindow()).WillOnce(Return(true));
  base::MockCallback<ManagePasswordsState::CredentialsCallback> choose_callback;
  EXPECT_TRUE(controller()->OnChooseCredentials(std::move(local_credentials),
                                                origin, choose_callback.Get()));
  EXPECT_EQ(password_manager::ui::CREDENTIAL_REQUEST_STATE,
            controller()->GetState());
  EXPECT_EQ(origin, controller()->GetOrigin());

  EXPECT_CALL(*prompt_ptr, ControllerGone()).Times(0);
  EXPECT_CALL(choose_callback, Run(nullptr));
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  dialog_controller->OnCloseDialog();
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, ChooseCredentialPrefetch) {
  std::vector<std::unique_ptr<PasswordForm>> local_credentials;
  local_credentials.emplace_back(new PasswordForm(test_local_form()));
  url::Origin origin = url::Origin::Create(GURL(kExampleUrl));

  // Simulate requesting a credential during prefetch. The tab has no associated
  // browser. Nothing should happen.
  EXPECT_CALL(*controller(), HasBrowserWindow()).WillOnce(Return(false));
  base::MockCallback<ManagePasswordsState::CredentialsCallback> choose_callback;
  EXPECT_FALSE(controller()->OnChooseCredentials(
      std::move(local_credentials), origin, choose_callback.Get()));
  EXPECT_EQ(password_manager::ui::INACTIVE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, ChooseCredentialPSL) {
  test_local_form().match_type = affiliations::MatchType::kPSL;
  std::vector<std::unique_ptr<PasswordForm>> local_credentials;
  local_credentials.emplace_back(new PasswordForm(test_local_form()));
  url::Origin origin = url::Origin::Create(GURL(kExampleUrl));
  CredentialManagerDialogController* dialog_controller = nullptr;
  auto prompt = std::make_unique<CredentialManagementDialogPromptMock>();
  auto* prompt_ptr = prompt.get();
  EXPECT_CALL(*controller(), CreateAccountChooser(_))
      .WillOnce(
          DoAll(SaveArg<0>(&dialog_controller), Return(std::move(prompt))));
  EXPECT_CALL(*prompt_ptr, ShowAccountChooser());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  EXPECT_CALL(*controller(), HasBrowserWindow()).WillOnce(Return(true));
  base::MockCallback<ManagePasswordsState::CredentialsCallback> choose_callback;
  EXPECT_TRUE(controller()->OnChooseCredentials(std::move(local_credentials),
                                                origin, choose_callback.Get()));
  EXPECT_EQ(password_manager::ui::CREDENTIAL_REQUEST_STATE,
            controller()->GetState());
  EXPECT_EQ(origin, controller()->GetOrigin());
  EXPECT_THAT(controller()->GetCurrentForms(), IsEmpty());
  ASSERT_THAT(dialog_controller->GetLocalForms(),
              ElementsAre(Pointee(test_local_form())));

  EXPECT_CALL(*prompt_ptr, ControllerGone());
  EXPECT_CALL(choose_callback, Run(Pointee(test_local_form())));
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  dialog_controller->OnChooseCredentials(
      *dialog_controller->GetLocalForms()[0],
      password_manager::CredentialType::CREDENTIAL_TYPE_PASSWORD);
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
  EXPECT_THAT(controller()->GetCurrentForms(), IsEmpty());
}

// Regression test for crbug.com/585087930.
TEST_F(ManagePasswordsUIControllerTest,
       MoveToAccountBubbleClosesAccountChooser) {
  std::vector<std::unique_ptr<PasswordForm>> local_credentials;
  local_credentials.push_back(
      std::make_unique<PasswordForm>(test_local_form()));
  auto prompt = std::make_unique<CredentialManagementDialogPromptMock>();
  auto* prompt_ptr = prompt.get();
  EXPECT_CALL(*controller(), CreateAccountChooser(_))
      .WillOnce(Return(std::move(prompt)));
  EXPECT_CALL(*prompt_ptr, ShowAccountChooser());
  EXPECT_CALL(*controller(), HasBrowserWindow()).WillOnce(Return(true));
  base::MockCallback<ManagePasswordsState::CredentialsCallback> choose_callback;
  ASSERT_TRUE(controller()->OnChooseCredentials(
      std::move(local_credentials), url::Origin::Create(GURL(kExampleUrl)),
      choose_callback.Get()));

  // A successful login with a profile store password while the account chooser
  // is open closes the chooser and resolves its request without a credential.
  // A chooser that stayed open could still be accepted, which crashed.
  EXPECT_CALL(*prompt_ptr, ControllerGone());
  EXPECT_CALL(choose_callback, Run(nullptr));
  controller()->OnShowMoveToAccountBubble(
      CreateFormManagerWithBestMatches({test_local_form()}, &submitted_form()));
  EXPECT_EQ(nullptr, controller()->dialog_controller());
  EXPECT_EQ(password_manager::ui::MOVE_CREDENTIAL_AFTER_LOG_IN_STATE,
            controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, AutoSignin) {
  std::vector<std::unique_ptr<PasswordForm>> local_credentials;
  local_credentials.emplace_back(new PasswordForm(test_local_form()));
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnAutoSignin(std::move(local_credentials),
                             url::Origin::Create(test_local_form().url));
  EXPECT_EQ(url::Origin::Create(test_local_form().url),
            controller()->GetOrigin());
  ASSERT_FALSE(controller()->GetCurrentForms().empty());
  EXPECT_EQ(test_local_form(), *controller()->GetCurrentForms()[0]);
  EXPECT_EQ(password_manager::ui::AUTO_SIGNIN_STATE, controller()->GetState());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnBubbleHidden();
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, AutoSigninFirstRun) {
  auto prompt = std::make_unique<CredentialManagementDialogPromptMock>();
  auto* prompt_ptr = prompt.get();
  EXPECT_CALL(*controller(), CreateAutoSigninPrompt(_))
      .WillOnce(Return(std::move(prompt)));
  EXPECT_CALL(*prompt_ptr, ShowAutoSigninPrompt());
  controller()->OnPromptEnableAutoSignin();

  EXPECT_EQ(password_manager::ui::INACTIVE_STATE, controller()->GetState());
  EXPECT_CALL(*prompt_ptr, ControllerGone());
}

TEST_F(ManagePasswordsUIControllerTest, AutoSigninFirstRunAfterAutofill) {
  // Setup the managed state first.
  const PasswordForm* test_form_ptr = &test_local_form();
  std::vector<PasswordForm> forms = {*test_form_ptr};
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasswordAutofilled(
      forms, url::Origin::Create(test_form_ptr->url), {});
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());

  // Pop up the autosignin promo. The state should stay intact.
  auto prompt = std::make_unique<CredentialManagementDialogPromptMock>();
  auto* prompt_ptr = prompt.get();
  EXPECT_CALL(*controller(), CreateAutoSigninPrompt(_))
      .WillOnce(Return(std::move(prompt)));
  EXPECT_CALL(*prompt_ptr, ShowAutoSigninPrompt());
  controller()->OnPromptEnableAutoSignin();

  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
  EXPECT_EQ(url::Origin::Create(test_form_ptr->url), controller()->GetOrigin());
  EXPECT_THAT(controller()->GetCurrentForms(),
              ElementsAre(Pointee(*test_form_ptr)));
  EXPECT_CALL(*prompt_ptr, ControllerGone());
}

TEST_F(ManagePasswordsUIControllerTest, AutoSigninFirstRunAfterNavigation) {
  // Pop up the autosignin promo.
  auto prompt = std::make_unique<CredentialManagementDialogPromptMock>();
  auto* prompt_ptr = prompt.get();
  EXPECT_CALL(*controller(), CreateAutoSigninPrompt(_))
      .WillOnce(Return(std::move(prompt)));
  EXPECT_CALL(*prompt_ptr, ShowAutoSigninPrompt());
  controller()->OnPromptEnableAutoSignin();

  // The dialog should survive any navigation.
  EXPECT_CALL(*prompt_ptr, ControllerGone()).Times(0);
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             GURL(kExampleUrl));
  ASSERT_TRUE(testing::Mock::VerifyAndClearExpectations(prompt_ptr));
  EXPECT_CALL(*prompt_ptr, ControllerGone());
}

TEST_F(ManagePasswordsUIControllerTest, AutofillDuringAutoSignin) {
  std::vector<std::unique_ptr<PasswordForm>> local_credentials;
  local_credentials.emplace_back(new PasswordForm(test_local_form()));
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnAutoSignin(std::move(local_credentials),
                             url::Origin::Create(test_local_form().url));
  EXPECT_EQ(password_manager::ui::AUTO_SIGNIN_STATE, controller()->GetState());
  std::vector<PasswordForm> forms;
  forms.push_back(test_local_form());
  controller()->OnPasswordAutofilled(
      forms, url::Origin::Create(forms.front().url), {});

  EXPECT_EQ(password_manager::ui::AUTO_SIGNIN_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, ActiveOnPSLMatched) {
  std::vector<PasswordForm> forms;
  PasswordForm psl_matched_test_form(test_local_form());
  psl_matched_test_form.match_type = affiliations::MatchType::kPSL;
  forms.push_back(psl_matched_test_form);
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasswordAutofilled(
      forms, url::Origin::Create(forms.front().url), {});

  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, UpdatePasswordSubmitted) {
  std::vector<PasswordForm> best_matches = {test_local_form()};
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnUpdatePasswordSubmitted(std::move(test_form_manager));
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_UPDATE_STATE,
            controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, PasswordUpdated) {
  std::vector<PasswordForm> best_matches = {test_local_form()};
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  EXPECT_CALL(*test_form_manager, Save());
  controller()->OnUpdatePasswordSubmitted(std::move(test_form_manager));

  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_UPDATE_STATE,
            controller()->GetState());
  base::HistogramTester histogram_tester;
  controller()->SavePassword(submitted_form().username_value,
                             submitted_form().password_value);
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnBubbleHidden();
}

TEST_F(ManagePasswordsUIControllerTest, SavePendingStatePasswordAutofilled) {
  // Set the bubble state to PENDING_PASSWORD_STATE.
  std::vector<PasswordForm> best_matches;
  std::unique_ptr<MockPasswordFormManagerForUI> test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());

  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  ASSERT_EQ(controller()->GetState(),
            password_manager::ui::PENDING_PASSWORD_STATE);

  // Autofill happens.
  std::vector<PasswordForm> forms = {test_local_form()};
  controller()->OnPasswordAutofilled(
      forms, url::Origin::Create(forms.front().url), {});

  // State shouldn't change.
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, UpdatePendingStatePasswordAutofilled) {
  // Set the bubble state to PENDING_PASSWORD_UPDATE_STATE.
  std::vector<PasswordForm> best_matches;
  std::unique_ptr<MockPasswordFormManagerForUI> test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());

  best_matches.push_back(test_local_form());
  controller()->OnUpdatePasswordSubmitted(std::move(test_form_manager));
  ASSERT_EQ(controller()->GetState(),
            password_manager::ui::PENDING_PASSWORD_UPDATE_STATE);

  // Autofill happens.
  std::vector<PasswordForm> forms = {test_local_form()};
  controller()->OnPasswordAutofilled(
      forms, url::Origin::Create(forms.front().url), {});

  // State shouldn't change.
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_UPDATE_STATE,
            controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, ConfirmationStatePasswordAutofilled) {
  // Set the bubble state to SAVE_CONFIRMATION_STATE.
  std::vector<PasswordForm> best_matches;
  std::unique_ptr<MockPasswordFormManagerForUI> test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());

  // The exact store doesn't matter here.
  EXPECT_CALL(*test_form_manager,
              GetPasswordStoreForSaving(Eq(submitted_form())))
      .WillOnce(Return(password_manager::PasswordForm::Store::kAccountStore));
  controller()->OnAutomaticPasswordSave(std::move(test_form_manager),
                                        /*is_update_confirmation=*/false);
  ASSERT_EQ(controller()->GetState(),
            password_manager::ui::SAVE_CONFIRMATION_STATE);

  // Autofill happens.
  std::vector<PasswordForm> forms = {test_local_form()};
  controller()->OnPasswordAutofilled(
      forms, url::Origin::Create(forms.front().url), {});

  // State shouldn't change.
  EXPECT_EQ(password_manager::ui::SAVE_CONFIRMATION_STATE,
            controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, OpenBubbleTwice) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      password_manager::features::kCredentialManagementUnifiedUi);
  {
    // Open the autosignin bubble.
    std::vector<std::unique_ptr<PasswordForm>> local_credentials;
    local_credentials.emplace_back(new PasswordForm(test_local_form()));
    controller()->OnAutoSignin(std::move(local_credentials),
                               url::Origin::Create(test_local_form().url));
  }
  EXPECT_EQ(password_manager::ui::AUTO_SIGNIN_STATE, controller()->GetState());
  // The delegate used by the bubble for communicating with the controller.
  base::WeakPtr<PasswordsModelDelegate> proxy_delegate =
      controller()->GetModelDelegateProxy();

  {
    // Open the bubble again.
    std::vector<std::unique_ptr<PasswordForm>> local_credentials;
    local_credentials.emplace_back(new PasswordForm(test_local_form()));
    controller()->OnAutoSignin(std::move(local_credentials),
                               url::Origin::Create(test_local_form().url));
  }
  EXPECT_EQ(password_manager::ui::AUTO_SIGNIN_STATE, controller()->GetState());
  // Check the delegate is destroyed. Thus, the first bubble has no way to
  // mess up with the controller's state.
  EXPECT_FALSE(proxy_delegate);
}

TEST_F(ManagePasswordsUIControllerTest, ManualFallbackForSaving_UseFallback) {
  using UkmEntry = ukm::builders::PasswordForm;
  for (bool is_update : {false, true}) {
    SCOPED_TRACE(testing::Message("is_update = ") << is_update);
    base::HistogramTester histogram_tester;
    ukm::TestAutoSetUkmRecorder test_ukm_recorder;

    // Setup metrics recorder.
    ukm::SourceId source_id = test_ukm_recorder.GetNewSourceID();
    auto recorder =
        base::MakeRefCounted<password_manager::PasswordFormMetricsRecorder>(
            true /*is_main_frame_secure*/, source_id, /*pref_service=*/nullptr,
            client().GetProfileMetricsService());
    std::vector<PasswordForm> matches = {test_local_form()};
    if (is_update) {
      matches.push_back(test_local_form());
    }
    auto test_form_manager =
        CreateFormManagerWithBestMatches(matches, &submitted_form());
    EXPECT_CALL(*test_form_manager, GetMetricsRecorder)
        .WillRepeatedly(Return(recorder.get()));
    EXPECT_CALL(*test_form_manager, Save());

    EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility()).Times(3);
    controller()->OnShowManualFallbackForSaving(
        std::move(test_form_manager), false /* has_generated_password */,
        is_update);
    EXPECT_EQ(is_update ? password_manager::ui::PENDING_PASSWORD_UPDATE_STATE
                        : password_manager::ui::PENDING_PASSWORD_STATE,
              controller()->GetState());
    EXPECT_FALSE(controller()->opened_automatic_bubble());

    // A user clicks on omnibox icon, opens the bubble and press Save/Update.
    controller()->SavePassword(submitted_form().username_value,
                               submitted_form().password_value);

    // Fake navigation so that the old form manager gets destroyed and
    // reports its metrics. Need to close the bubble, otherwise the bubble
    // state is retained on navigation, and the PasswordFormManager is not
    // destroyed.
    controller()->OnBubbleHidden();
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(), GURL(kExampleUrl));

    recorder = nullptr;
    EXPECT_TRUE(testing::Mock::VerifyAndClearExpectations(controller()));

    // Verify metrics.
    const auto& entries =
        test_ukm_recorder.GetEntriesByName(UkmEntry::kEntryName);
    ASSERT_EQ(1u, entries.size());
    auto* entry = entries[0].get();
    EXPECT_EQ(source_id, entry->source_id);

    test_ukm_recorder.ExpectEntryMetric(
        entry, UkmEntry::kUser_Action_TriggeredManualFallbackForSavingName, 1u);
  }
}

// Verifies that after OnHideManualFallbackForSaving, the password manager icon
// goes into a state that allows managing existing passwords, if these existed
// before the manual fallback.
TEST_F(ManagePasswordsUIControllerTest,
       ManualFallbackForSaving_HideFallback_WithPreexistingPasswords) {
  for (bool is_update : {false, true}) {
    SCOPED_TRACE(testing::Message("is_update = ") << is_update);
    // Create password form manager with stored passwords.
    std::vector<PasswordForm> matches = {test_local_form()};
    auto test_form_manager =
        CreateFormManagerWithBestMatches(matches, &submitted_form());

    EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
    controller()->OnShowManualFallbackForSaving(
        std::move(test_form_manager), false /* has_generated_password */,
        is_update);
    EXPECT_EQ(is_update ? password_manager::ui::PENDING_PASSWORD_UPDATE_STATE
                        : password_manager::ui::PENDING_PASSWORD_STATE,
              controller()->GetState());
    testing::Mock::VerifyAndClearExpectations(controller());
    EXPECT_FALSE(controller()->opened_automatic_bubble());

    // A user clears the password field. It hides the fallback.
    EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
    controller()->OnHideManualFallbackForSaving();
    testing::Mock::VerifyAndClearExpectations(controller());

    EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
  }
}

// Verify that after OnHideManualFallbackForSaving, the password manager icon
// goes away if no passwords were persisted before the manual fallback.
TEST_F(ManagePasswordsUIControllerTest,
       ManualFallbackForSaving_HideFallback_WithoutPreexistingPasswords) {
  // Create password form manager without stored passwords.
  std::vector<PasswordForm> matches;
  auto test_form_manager =
      CreateFormManagerWithBestMatches(matches, &submitted_form());

  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnShowManualFallbackForSaving(
      std::move(test_form_manager), false /* has_generated_password */,
      false /* is_update */);
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
  testing::Mock::VerifyAndClearExpectations(controller());
  EXPECT_FALSE(controller()->opened_automatic_bubble());

  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnHideManualFallbackForSaving();
  testing::Mock::VerifyAndClearExpectations(controller());

  EXPECT_EQ(password_manager::ui::INACTIVE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest,
       ManualFallbackForSaving_HideFallback_Timeout) {
  for (bool enforce_navigation : {false, true}) {
    SCOPED_TRACE(testing::Message("enforce_navigation = ")
                 << enforce_navigation);
    ManagePasswordsUIController::set_save_fallback_timeout_in_seconds(0);

    std::vector<PasswordForm> matches;
    auto test_form_manager =
        CreateFormManagerWithBestMatches(matches, &submitted_form());

    EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
    controller()->OnShowManualFallbackForSaving(
        std::move(test_form_manager), false /* has_generated_password */,
        false /* is_update */);
    EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
              controller()->GetState());
    testing::Mock::VerifyAndClearExpectations(controller());
    if (enforce_navigation) {
      // Fake-navigate. The fallback should persist.
      content::NavigationSimulator::NavigateAndCommitFromBrowser(
          web_contents(), GURL(kExampleUrl));
      EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
                controller()->GetState());
    }

    // As the timeout is zero, the fallback will be hidden right after show.
    // Visibility update confirms that hiding event happened.
    EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
    content::RunAllTasksUntilIdle();

    EXPECT_FALSE(controller()->opened_automatic_bubble());
    EXPECT_EQ(password_manager::ui::INACTIVE_STATE, controller()->GetState());
    testing::Mock::VerifyAndClearExpectations(controller());
  }
}

TEST_F(ManagePasswordsUIControllerTest,
       ManualFallbackForSaving_OpenBubbleBlocksFallbackHiding) {
  for (bool user_saved_password : {false, true}) {
    SCOPED_TRACE(testing::Message("user_saved_password = ")
                 << user_saved_password);

    ManagePasswordsUIController::set_save_fallback_timeout_in_seconds(0);
    std::vector<PasswordForm> matches;
    auto test_form_manager =
        CreateFormManagerWithBestMatches(matches, &submitted_form());

    EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
    EXPECT_CALL(*test_form_manager, Save()).Times(user_saved_password);
    controller()->OnShowManualFallbackForSaving(
        std::move(test_form_manager), false /* has_generated_password */,
        false /* is_update */);
    EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
              controller()->GetState());
    testing::Mock::VerifyAndClearExpectations(controller());

    // A user opens the bubble.
    controller()->OnBubbleShown();

    // Fallback hiding is triggered by timeout but blocked because of open
    // bubble.
    content::RunAllTasksUntilIdle();
    EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
              controller()->GetState());

    if (user_saved_password) {
      controller()->SavePassword(submitted_form().username_value,
                                 submitted_form().password_value);
      EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
    } else {
      // A user closed the bubble. The fallback should be hidden after
      // navigation.
      controller()->OnBubbleHidden();
      EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
      content::NavigationSimulator::NavigateAndCommitFromBrowser(
          web_contents(), GURL(kExampleUrl));
      EXPECT_EQ(password_manager::ui::INACTIVE_STATE, controller()->GetState());
    }
    testing::Mock::VerifyAndClearExpectations(controller());
  }
}

TEST_F(ManagePasswordsUIControllerTest,
       ManualFallbackForSavingFollowedByAutomaticBubble) {
  std::vector<PasswordForm> matches;
  auto test_form_manager =
      CreateFormManagerWithBestMatches(matches, &submitted_form());
  PasswordForm pending = test_local_form();
  pending.username_value = u"manual_username";
  pending.password_value = PasswordString(u"manual_pass1234");
  EXPECT_CALL(*test_form_manager, GetPendingCredentials())
      .WillRepeatedly(ReturnRef(pending));

  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnShowManualFallbackForSaving(
      std::move(test_form_manager), false /* has_generated_password */,
      false /* is_update */);
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
  testing::Mock::VerifyAndClearExpectations(controller());

  // A user opens the bubble.
  controller()->OnBubbleShown();

  // Automatic form submission detected.
  submitted_form().username_value = u"new_username";
  submitted_form().password_value = PasswordString(u"12345");
  test_form_manager =
      CreateFormManagerWithBestMatches(matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));

  // It should update the bubble already open.
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
  EXPECT_EQ(u"new_username", controller()->GetPendingPassword().username_value);
  EXPECT_EQ(u"12345", controller()->GetPendingPassword().password_value);
}

TEST_F(ManagePasswordsUIControllerTest,
       ManualFallbackForSaving_HideAutomaticBubble) {
  // Open the automatic bubble first.
  std::vector<PasswordForm> best_matches;
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  ASSERT_TRUE(controller()->opened_automatic_bubble());
  EXPECT_EQ(url::Origin::Create(test_local_form().url),
            controller()->GetOrigin());

  // User navigates to another origin and types into a password form.
  test_local_form().url = GURL("http://nonexample.com/login");
  test_local_form().signon_realm = "http://nonexample.com/";
  test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &test_local_form());
  PasswordForm pending = test_local_form();
  pending.username_value = u"manual_username";
  pending.password_value = PasswordString(u"manual_pass1234");
  EXPECT_CALL(*test_form_manager, GetPendingCredentials())
      .WillRepeatedly(ReturnRef(pending));
  controller()->OnShowManualFallbackForSaving(
      std::move(test_form_manager), false /* has_generated_password */,
      false /* is_update */);
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());

  // The automatic bubble is gone. The controller is managing the new origin.
  EXPECT_FALSE(controller()->opened_automatic_bubble());
  EXPECT_EQ(url::Origin::Create(test_local_form().url),
            controller()->GetOrigin());
}

TEST_F(ManagePasswordsUIControllerTest,
       ManualFallbackForSaving_GeneratedPassword) {
  for (bool user_closed_bubble : {false, true}) {
    SCOPED_TRACE(testing::Message("user_closed_bubble = ")
                 << user_closed_bubble);
    std::vector<PasswordForm> matches = {test_local_form()};
    auto test_form_manager =
        CreateFormManagerWithBestMatches(matches, &submitted_form());
    EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
    controller()->OnShowManualFallbackForSaving(
        std::move(test_form_manager), true /* has_generated_password */, false);
    EXPECT_EQ(password_manager::ui::SAVE_CONFIRMATION_STATE,
              controller()->GetState());
    EXPECT_FALSE(controller()->opened_automatic_bubble());

    EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
    if (user_closed_bubble) {
      // A user opens the confirmation bubble and presses OK.
      controller()->OnBubbleHidden();
    } else {
      // The user removes the generated password. It hides the fallback.
      controller()->OnHideManualFallbackForSaving();
    }
    EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
    testing::Mock::VerifyAndClearExpectations(controller());
  }
}

TEST_F(ManagePasswordsUIControllerTest,
       PasswordDetails_OnShowPasswordIsInitialBubbleCredential) {
  std::unique_ptr<base::AutoReset<bool>> bypass_user_auth =
      controller()->BypassUserAuthtForTesting();
  password_manager::PasswordForm form;
  form.username_value = u"user";
  form.password_value = PasswordString(u"passw0rd");
  controller()->OnOpenPasswordDetailsBubble(form);

  EXPECT_EQ(
      controller()->GetManagePasswordsSingleCredentialDetailsModeCredential(),
      form);
  EXPECT_EQ(controller()->GetState(), password_manager::ui::MANAGE_STATE);
}

TEST_F(ManagePasswordsUIControllerTest,
       PasswordDetails_BubbleIsInactiveAfterClosingPasswordDetails) {
  std::unique_ptr<base::AutoReset<bool>> bypass_user_auth =
      controller()->BypassUserAuthtForTesting();
  password_manager::PasswordForm details_form;
  details_form.username_value = u"user";
  details_form.password_value = PasswordString(u"passw0rd");
  controller()->OnOpenPasswordDetailsBubble(details_form);
  ASSERT_EQ(
      controller()->GetManagePasswordsSingleCredentialDetailsModeCredential(),
      details_form);

  controller()->OnBubbleHidden();

  EXPECT_EQ(
      controller()->GetManagePasswordsSingleCredentialDetailsModeCredential(),
      std::nullopt);
  EXPECT_EQ(controller()->GetState(), password_manager::ui::INACTIVE_STATE);
}

TEST_F(ManagePasswordsUIControllerTest,
       PasswordDetails_BubbleSwitchesToListAfterClosingPasswordDetails) {
  std::unique_ptr<base::AutoReset<bool>> bypass_user_auth =
      controller()->BypassUserAuthtForTesting();
  std::vector<std::unique_ptr<PasswordForm>> local_credentials;
  local_credentials.emplace_back(new PasswordForm(test_local_form()));
  controller()->OnAutoSignin(std::move(local_credentials),
                             url::Origin::Create(test_local_form().url));
  ASSERT_FALSE(controller()->GetCurrentForms().empty());

  password_manager::PasswordForm details_form;
  details_form.username_value = u"user";
  details_form.password_value = PasswordString(u"passw0rd");
  controller()->OnOpenPasswordDetailsBubble(details_form);
  ASSERT_EQ(
      controller()->GetManagePasswordsSingleCredentialDetailsModeCredential(),
      details_form);

  controller()->OnBubbleHidden();

  EXPECT_EQ(
      controller()->GetManagePasswordsSingleCredentialDetailsModeCredential(),
      std::nullopt);
  EXPECT_EQ(controller()->GetState(), password_manager::ui::MANAGE_STATE);
}

// The following test is being run on platforms that support device
// authentication, as on others the callback is stubbed to return `true`.
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
TEST_F(ManagePasswordsUIControllerTest, PasswordDetails_IsntShownIfAuthFailed) {
  auto mock_authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*mock_authenticator, AuthenticateWithMessage)
      .WillOnce([](const std::u16string&,
                   device_reauth::DeviceAuthenticator::AuthenticateCallback
                       callback) { std::move(callback).Run(false); });
  EXPECT_CALL(client(), GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(mock_authenticator))));

  password_manager::PasswordForm form;
  form.username_value = u"user";
  form.password_value = PasswordString(u"passw0rd");
  controller()->OnOpenPasswordDetailsBubble(form);

  EXPECT_EQ(
      controller()->GetManagePasswordsSingleCredentialDetailsModeCredential(),
      std::nullopt);
  EXPECT_EQ(controller()->GetState(), password_manager::ui::INACTIVE_STATE);
}

// Verifies that completing device authentication after
// `ManagePasswordsUIController` is destroyed is a no-op.
TEST_F(ManagePasswordsUIControllerTest,
       PasswordDetails_CallbackIgnoredAfterControllerDestroyed) {
  auto mock_authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  device_reauth::DeviceAuthenticator::AuthenticateCallback auth_callback;
  EXPECT_CALL(*mock_authenticator, AuthenticateWithMessage)
      .WillOnce(MoveArg<1>(&auth_callback));
  EXPECT_CALL(client(), GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(mock_authenticator))));

  controller()->OnOpenPasswordDetailsBubble(test_local_form());
  ResetController();
  DeleteContents();

  ASSERT_TRUE(auth_callback);
  std::move(auth_callback).Run(/*auth_succeeded=*/true);
}

// Verifies that `Cleanup()` invalidates the pending password-details auth
// callback so a late completion is ignored.
TEST_F(ManagePasswordsUIControllerTest,
       PasswordDetails_CleanupIgnoresLateCallback) {
  auto mock_authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  device_reauth::DeviceAuthenticator::AuthenticateCallback auth_callback;
  EXPECT_CALL(*mock_authenticator, AuthenticateWithMessage)
      .WillOnce(MoveArg<1>(&auth_callback));
  EXPECT_CALL(client(), GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(mock_authenticator))));

  TestManagePasswordsUIController* const ui_controller = controller();
  ui_controller->OnOpenPasswordDetailsBubble(test_local_form());

  EXPECT_CALL(*ui_controller, OnUpdateBubbleAndIconVisibility()).Times(0);
  DeleteContents();

  ASSERT_TRUE(auth_callback);
  std::move(auth_callback).Run(/*auth_succeeded=*/true);
  EXPECT_EQ(
      ui_controller->GetManagePasswordsSingleCredentialDetailsModeCredential(),
      std::nullopt);
}

// Verifies that bubble detachment (`weak_ptr_factory_.InvalidateWeakPtrs()`)
// neither drops a pending password-details auth callback nor prevents
// `OnReauthCompleted()` from resetting `biometric_authenticator_`.
TEST_F(ManagePasswordsUIControllerTest,
       PasswordDetails_AuthCallbackAndResetSurviveBubbleDetachment) {
  auto mock_authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  device_reauth::DeviceAuthenticator::AuthenticateCallback auth_callback;
  EXPECT_CALL(*mock_authenticator, AuthenticateWithMessage)
      .WillOnce(MoveArg<1>(&auth_callback));
  EXPECT_CALL(*mock_authenticator, Cancel()).Times(0);
  EXPECT_CALL(client(), GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(mock_authenticator))));

  controller()->OnOpenPasswordDetailsBubble(test_local_form());

  base::WeakPtr<PasswordsModelDelegate> bubble_delegate =
      controller()->GetModelDelegateProxy();
  ASSERT_TRUE(bubble_delegate);
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility()).Times(2);
  controller()->OnPasskeySaved(/*gpm_pin_created=*/false, kExampleRpId);
  EXPECT_FALSE(bubble_delegate);

  ASSERT_TRUE(auth_callback);
  std::move(auth_callback).Run(/*auth_succeeded=*/true);
  EXPECT_EQ(
      controller()->GetManagePasswordsSingleCredentialDetailsModeCredential(),
      test_local_form());
  EXPECT_EQ(controller()->GetState(), password_manager::ui::MANAGE_STATE);

  // If `OnReauthCompleted()` had been dropped, `PrimaryPageChanged()` would
  // cancel the still-retained `biometric_authenticator_`.
  static_cast<content::WebContentsObserver*>(controller())
      ->PrimaryPageChanged(web_contents()->GetPrimaryPage());
}
#endif

TEST_F(ManagePasswordsUIControllerTest, AutofillDuringSignInPromo) {
  std::vector<PasswordForm> matches;
  auto test_form_manager =
      CreateFormManagerWithBestMatches(matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  EXPECT_CALL(*test_form_manager, Save());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));

  controller()->SavePassword(submitted_form().username_value,
                             submitted_form().password_value);
  // The state is 'Managed' but the bubble may still be on the screen showing
  // the sign-in promo.
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
  // The controller shouldn't force close the bubble if an autofill happened.
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility()).Times(0);
  std::vector<PasswordForm> forms;
  forms.push_back(test_local_form());
  controller()->OnPasswordAutofilled(
      forms, url::Origin::Create(forms.front().url), {});

  // Once the bubble is closed the controller is reacting again.
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnBubbleHidden();
}

TEST_F(ManagePasswordsUIControllerTest, SaveBubbleAfterLeakCheck) {
  std::vector<PasswordForm> matches;
  auto test_form_manager =
      CreateFormManagerWithBestMatches(matches, &submitted_form());
  MockPasswordFormManagerForUI* form_manager_ptr = test_form_manager.get();
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  EXPECT_TRUE(controller()->opened_automatic_bubble());

  // Leak detection dialog hides the bubble.
  auto dialog_prompt = std::make_unique<PasswordLeakDialogMock>();
  CredentialLeakDialogController* dialog_controller = nullptr;
  EXPECT_CALL(*dialog_prompt, ShowCredentialLeakPrompt).WillOnce(Return(true));
  EXPECT_CALL(*controller(), CreateCredentialLeakPrompt)
      .WillOnce(DoAll(SaveArg<0>(&dialog_controller),
                      Return(std::move(dialog_prompt))));
  controller()->OnCredentialLeak(password_manager::LeakedPasswordDetails(
      password_manager::CreateLeakType(password_manager::IsSaved(false),
                                       password_manager::IsReused(false),
                                       password_manager::IsSyncing(false)),
      CreatePasswordForm(kExampleUrl, kExampleUsername, kExamplePassword),
      /*in_account_store=*/false));
  // The bubble is gone.
  EXPECT_FALSE(controller()->opened_automatic_bubble());

  // After closing the lead check dialog, the blocklisting will be checked again
  // to decide whether to reopen the save prompt.
  EXPECT_CALL(*form_manager_ptr, IsBlocklisted()).WillOnce(Return(false));
  EXPECT_CALL(*form_manager_ptr, GetInteractionsStats())
      .WillOnce(
          Return(base::span<const password_manager::InteractionsStats>()));

  // Close the dialog.
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  dialog_controller->OnAcceptDialog();

  // The save bubble is back.
  EXPECT_TRUE(controller()->opened_automatic_bubble());
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest,
       NoSaveBubbleAfterLeakCheckForBlocklistedWebsites) {
  std::vector<PasswordForm> matches;
  auto test_form_manager = CreateFormManagerWithBestMatches(
      matches, &submitted_form(), /*is_blocklisted=*/true);
  MockPasswordFormManagerForUI* form_manager_ptr = test_form_manager.get();
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  EXPECT_FALSE(controller()->opened_automatic_bubble());

  // Leak detection dialog hides the bubble.
  auto dialog_prompt = std::make_unique<PasswordLeakDialogMock>();
  CredentialLeakDialogController* dialog_controller = nullptr;
  EXPECT_CALL(*dialog_prompt, ShowCredentialLeakPrompt).WillOnce(Return(true));
  EXPECT_CALL(*controller(), CreateCredentialLeakPrompt)
      .WillOnce(DoAll(SaveArg<0>(&dialog_controller),
                      Return(std::move(dialog_prompt))));
  controller()->OnCredentialLeak(password_manager::LeakedPasswordDetails(
      password_manager::CreateLeakType(password_manager::IsSaved(false),
                                       password_manager::IsReused(false),
                                       password_manager::IsSyncing(false)),
      CreatePasswordForm(kExampleUrl, kExampleUsername, kExamplePassword),
      /*in_account_store=*/false));
  // The bubble is gone.
  EXPECT_FALSE(controller()->opened_automatic_bubble());

  // After closing the lead check dialog, the blocklisting will be checked again
  // to decide whether to reopen the save prompt.
  EXPECT_CALL(*form_manager_ptr, IsBlocklisted()).WillOnce(Return(true));

  // Close the dialog.
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  dialog_controller->OnAcceptDialog();

  // The save bubble should not be opened because the website is blocklisted.
  EXPECT_FALSE(controller()->opened_automatic_bubble());
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, UpdateBubbleAfterLeakCheck) {
  std::vector<PasswordForm> matches = {test_local_form()};
  auto test_form_manager =
      CreateFormManagerWithBestMatches(matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnUpdatePasswordSubmitted(std::move(test_form_manager));
  EXPECT_TRUE(controller()->opened_automatic_bubble());

  // Leak detection dialog hides the bubble.
  auto dialog_prompt = std::make_unique<PasswordLeakDialogMock>();
  auto* dialog_prompt_ptr = dialog_prompt.get();
  CredentialLeakDialogController* dialog_controller = nullptr;
  EXPECT_CALL(*controller(), CreateCredentialLeakPrompt)
      .WillOnce(DoAll(SaveArg<0>(&dialog_controller),
                      Return(std::move(dialog_prompt))));
  EXPECT_CALL(*dialog_prompt_ptr, ShowCredentialLeakPrompt)
      .WillOnce(Return(true));
  controller()->OnCredentialLeak(password_manager::LeakedPasswordDetails(
      password_manager::CreateLeakType(password_manager::IsSaved(true),
                                       password_manager::IsReused(false),
                                       password_manager::IsSyncing(false)),
      CreatePasswordForm(kExampleUrl, kExampleUsername, kExamplePassword),
      /*in_account_store=*/false));
  // The bubble is gone.
  EXPECT_FALSE(controller()->opened_automatic_bubble());

  // Close the dialog.
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  dialog_controller->OnAcceptDialog();

  // The update bubble is back.
  EXPECT_TRUE(controller()->opened_automatic_bubble());
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_UPDATE_STATE,
            controller()->GetState());
}

// If the leaked password is the backup password of the login credentials, we
// should not offer password change and instead, we will show the old leak
// warning dialogue.
TEST_F(ManagePasswordsUIControllerTest,
       PasswordChangeDialogueIsSupressedForBackupPassword) {
  std::vector<PasswordForm> matches = {test_local_form()};
  auto test_form_manager =
      CreateFormManagerWithBestMatches(matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnUpdatePasswordSubmitted(std::move(test_form_manager));
  EXPECT_TRUE(controller()->opened_automatic_bubble());

  // Leak detection dialog hides the bubble.
  auto dialog_prompt = std::make_unique<PasswordLeakDialogMock>();
  auto* dialog_prompt_ptr = dialog_prompt.get();
  CredentialLeakDialogController* dialog_controller = nullptr;
  EXPECT_CALL(*controller(), CreateCredentialLeakPrompt)
      .WillOnce(DoAll(SaveArg<0>(&dialog_controller),
                      Return(std::move(dialog_prompt))));
  EXPECT_CALL(*dialog_prompt_ptr, ShowCredentialLeakPrompt)
      .WillOnce(Return(true));
  controller()->OnCredentialLeak(password_manager::LeakedPasswordDetails(
      password_manager::CreateLeakType(
          password_manager::IsSaved(true), password_manager::IsReused(false),
          password_manager::IsSyncing(false),
          password_manager::HasChangePasswordUrl(true),
          password_manager::IsSavedAsBackup(true)),
      CreatePasswordForm(kExampleUrl, kExampleUsername, kExamplePassword),
      /*in_account_store=*/false));
  // The bubble is gone.
  EXPECT_FALSE(controller()->opened_automatic_bubble());

  // Close the dialog.
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  dialog_controller->OnAcceptDialog();

  // The update bubble is back.
  EXPECT_TRUE(controller()->opened_automatic_bubble());
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_UPDATE_STATE,
            controller()->GetState());
}

// Verifies that if `ShowCredentialLeakPrompt()` returns false (e.g. another
// tab-modal UI is blocking the tab), `ManagePasswordsUIController` clears
// `dialog_controller_` without calling `OnLeakDialogHidden()` (so it neither
// re-triggers `UpdateBubbleAndIconVisibility()` nor wedges subsequent prompts).
TEST_F(ManagePasswordsUIControllerTest,
       SuppressedLeakPromptClearsDialogControllerWithoutUpdatingBubble) {
  std::vector<PasswordForm> matches = {test_local_form()};
  auto test_form_manager =
      CreateFormManagerWithBestMatches(matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnUpdatePasswordSubmitted(std::move(test_form_manager));
  EXPECT_TRUE(controller()->opened_automatic_bubble());

  // First leak prompt is suppressed when `ShowCredentialLeakPrompt()` returns
  // false; the bubble was hidden before showing and must not be re-triggered by
  // `OnLeakDialogHidden()`.
  auto suppressed_prompt = std::make_unique<PasswordLeakDialogMock>();
  EXPECT_CALL(*suppressed_prompt, ShowCredentialLeakPrompt)
      .WillOnce(Return(false));
  EXPECT_CALL(*controller(), CreateCredentialLeakPrompt)
      .WillOnce(Return(std::move(suppressed_prompt)));
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility()).Times(0);
  controller()->OnCredentialLeak(password_manager::LeakedPasswordDetails(
      password_manager::CreateLeakType(password_manager::IsSaved(true),
                                       password_manager::IsReused(false),
                                       password_manager::IsSyncing(false)),
      CreatePasswordForm(kExampleUrl, kExampleUsername, kExamplePassword),
      /*in_account_store=*/false));
  EXPECT_FALSE(controller()->opened_automatic_bubble());

  // Because `dialog_controller_` was cleared on suppression, a subsequent leak
  // prompt can be created and shown normally.
  auto shown_prompt = std::make_unique<PasswordLeakDialogMock>();
  EXPECT_CALL(*shown_prompt, ShowCredentialLeakPrompt).WillOnce(Return(true));
  EXPECT_CALL(*controller(), CreateCredentialLeakPrompt)
      .WillOnce(Return(std::move(shown_prompt)));
  controller()->OnCredentialLeak(password_manager::LeakedPasswordDetails(
      password_manager::CreateLeakType(password_manager::IsSaved(true),
                                       password_manager::IsReused(false),
                                       password_manager::IsSyncing(false)),
      CreatePasswordForm(kExampleUrl, kExampleUsername, kExamplePassword),
      /*in_account_store=*/false));
}

TEST_F(ManagePasswordsUIControllerTest, OpenBubbleForMovableForm) {
  base::HistogramTester histogram_tester;

  std::vector<PasswordForm> matches = {test_local_form()};
  auto test_form_manager =
      CreateFormManagerWithBestMatches(matches, &submitted_form());

  // A submitted form triggers the move dialog.
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility()).Times(2);
  controller()->OnShowMoveToAccountBubble(std::move(test_form_manager));
  EXPECT_TRUE(controller()->opened_automatic_bubble());
  EXPECT_EQ(password_manager::ui::MOVE_CREDENTIAL_AFTER_LOG_IN_STATE,
            controller()->GetState());

  // A user confirms the move which closes the dialog.
  EXPECT_CALL(*controller(),
              CreateMovePasswordToAccountStoreHelper(
                  controller()->GetPendingPassword(),
                  password_manager::metrics_util::MoveToAccountStoreTrigger::
                      kSuccessfulLoginWithProfileStorePassword,
                  _));
  controller()->MovePasswordToAccountStore();
  EXPECT_FALSE(controller()->opened_automatic_bubble());
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.AccountStorage.MoveToAccountStoreFlowOffered",
      password_manager::metrics_util::MoveToAccountStoreTrigger::
          kSuccessfulLoginWithProfileStorePassword,
      1);
}

TEST_F(ManagePasswordsUIControllerTest, OpenMoveBubbleFromManagementBubble) {
  const PasswordForm* test_form_ptr = &test_local_form();
  std::vector<PasswordForm> forms = {*test_form_ptr};
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasswordAutofilled(
      forms, url::Origin::Create(test_form_ptr->url), {});
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());

  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility()).Times(2);
  controller()->ShowMovePasswordBubble(test_local_form());
  EXPECT_FALSE(controller()->opened_automatic_bubble());
  EXPECT_EQ(password_manager::ui::MOVE_CREDENTIAL_FROM_MANAGE_BUBBLE_STATE,
            controller()->GetState());

  EXPECT_CALL(*controller(),
              CreateMovePasswordToAccountStoreHelper(
                  controller()->GetPendingPassword(),
                  password_manager::metrics_util::MoveToAccountStoreTrigger::
                      kExplicitlyTriggeredInPasswordsManagementBubble,
                  _));

  // A user confirms the move which closes the dialog.
  controller()->MovePasswordToAccountStore();
  EXPECT_FALSE(controller()->opened_automatic_bubble());
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, CloseMoveBubble) {
  const PasswordForm* test_form_ptr = &test_local_form();
  std::vector<PasswordForm> forms = {*test_form_ptr};
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasswordAutofilled(
      forms, url::Origin::Create(test_form_ptr->url), {});
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());

  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility()).Times(2);
  controller()->ShowMovePasswordBubble(test_local_form());
  EXPECT_FALSE(controller()->opened_automatic_bubble());
  EXPECT_EQ(password_manager::ui::MOVE_CREDENTIAL_FROM_MANAGE_BUBBLE_STATE,
            controller()->GetState());

  // A user closes the dialog.
  controller()->OnBubbleHidden();
  EXPECT_FALSE(controller()->opened_automatic_bubble());
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, OpenSafeStateBubble) {
  profile()->GetPrefs()->SetDouble(
      password_manager::prefs::kLastTimePasswordCheckCompleted,
      (base::Time::Now() - base::Minutes(1)).InSecondsFSinceUnixEpoch());
  submitted_form() = test_local_form();
  submitted_form().password_value = PasswordString(u"new_password");

  std::vector<PasswordForm> best_matches = {test_local_form()};
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  MockPasswordFormManagerForUI* test_form_manager_raw = test_form_manager.get();
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));

  EXPECT_CALL(*test_form_manager_raw, Save());
  PasswordForm credential = CreateInsecureCredential(test_local_form());
  // Pretend that the current credential was insecure but with the updated
  // password not anymore.
  insecure_storage_ = password_manager::FromPasswordForms(
      std::vector<PasswordForm>{credential});
  EXPECT_CALL(*test_form_manager_raw, GetInsecureCredentials())
      .WillOnce(Return(base::span<const StoredCredential>(insecure_storage_)));
  base::WeakPtr<password_manager::PasswordStoreConsumer> post_save_helper;

  EXPECT_CALL(*client().GetProfilePasswordStore(), GetAutofillableLogins)
      .WillOnce(testing::WithArg<0>(
          [&post_save_helper](auto consumer) { post_save_helper = consumer; }));
  controller()->SavePassword(submitted_form().username_value,
                             submitted_form().password_value);
  // The bubble gets hidden after the user clicks on save.
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnBubbleHidden();

  std::vector<PasswordForm> results;
  results.push_back(submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  post_save_helper->OnGetPasswordStoreResultsOrErrorFrom(
      client().GetProfilePasswordStore(),
      password_manager::FromPasswordForms(std::move(results)));
  WaitForPasswordStore();

  EXPECT_TRUE(controller()->opened_automatic_bubble());
  EXPECT_EQ(password_manager::ui::PASSWORD_UPDATED_SAFE_STATE,
            controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, OpenMoreToFixBubble) {
  profile()->GetPrefs()->SetDouble(
      password_manager::prefs::kLastTimePasswordCheckCompleted,
      (base::Time::Now() - base::Minutes(1)).InSecondsFSinceUnixEpoch());
  submitted_form() = test_local_form();
  submitted_form().password_value = PasswordString(u"new_password");

  std::vector<PasswordForm> best_matches = {test_local_form()};
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  MockPasswordFormManagerForUI* test_form_manager_raw = test_form_manager.get();
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));

  EXPECT_CALL(*test_form_manager_raw, Save());
  // Pretend that the current credential was insecure.
  PasswordForm credential = CreateInsecureCredential(test_local_form());
  insecure_storage_ = password_manager::FromPasswordForms(
      std::vector<PasswordForm>{credential});
  EXPECT_CALL(*test_form_manager_raw, GetInsecureCredentials())
      .WillOnce(Return(base::span<const StoredCredential>(insecure_storage_)));

  base::WeakPtr<password_manager::PasswordStoreConsumer> post_save_helper;

  EXPECT_CALL(*client().GetProfilePasswordStore(), GetAutofillableLogins)
      .WillOnce(testing::WithArg<0>(
          [&post_save_helper](auto consumer) { post_save_helper = consumer; }));
  controller()->SavePassword(submitted_form().username_value,
                             submitted_form().password_value);
  // There are more insecure credentials to fix.
  std::vector<PasswordForm> expected_forms = {test_local_form(),
                                              submitted_form()};
  expected_forms.at(0).username_value = u"another username";
  expected_forms.at(0).password_issues.insert(
      {InsecureType::kLeaked, InsecurityMetadata()});
  expected_forms.at(1).password_issues.clear();
  // The bubble gets hidden after the user clicks on save.
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnBubbleHidden();
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  post_save_helper->OnGetPasswordStoreResultsOrErrorFrom(
      client().GetProfilePasswordStore(),
      password_manager::FromPasswordForms(expected_forms));
  WaitForPasswordStore();

  EXPECT_TRUE(controller()->opened_automatic_bubble());
  EXPECT_EQ(password_manager::ui::PASSWORD_UPDATED_MORE_TO_FIX,
            controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, NoMoreToFixBubbleIfPromoStillOpen) {
  profile()->GetPrefs()->SetDouble(
      password_manager::prefs::kLastTimePasswordCheckCompleted,
      (base::Time::Now() - base::Minutes(1)).InSecondsFSinceUnixEpoch());
  submitted_form() = test_local_form();
  submitted_form().password_value = PasswordString(u"new_password");

  std::vector<PasswordForm> best_matches = {test_local_form()};
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  MockPasswordFormManagerForUI* test_form_manager_raw = test_form_manager.get();
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));

  EXPECT_CALL(*test_form_manager_raw, Save());
  PasswordForm credential = CreateInsecureCredential(test_local_form());
  // Pretend that the current credential was insecure.
  insecure_storage_ = password_manager::FromPasswordForms(
      std::vector<PasswordForm>{credential});
  EXPECT_CALL(*test_form_manager_raw, GetInsecureCredentials())
      .WillOnce(Return(base::span<const StoredCredential>(insecure_storage_)));
  controller()->SavePassword(submitted_form().username_value,
                             submitted_form().password_value);
  // The sign-in promo bubble stays open, the warning isn't shown.
  WaitForPasswordStore();

  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, UsernameAdded) {
  std::vector<PasswordForm> best_matches;
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  MockPasswordFormManagerForUI* test_form_manager_raw = test_form_manager.get();
  // The exact store doesn't matter here.
  // This will be called twice, because both `OnAutomaticPasswordSave` and
  // `OnAddUsernameSaveClicked` call `OnSubmittedGeneratedPassword`.
  EXPECT_CALL(*test_form_manager,
              GetPasswordStoreForSaving(Eq(submitted_form())))
      .Times(2)
      .WillRepeatedly(
          Return(password_manager::PasswordForm::Store::kAccountStore));
  controller()->OnAutomaticPasswordSave(std::move(test_form_manager),
                                        /*is_update_confirmation=*/false);

  EXPECT_CALL(*test_form_manager_raw, Save());
  EXPECT_CALL(*test_form_manager_raw,
              OnUpdateUsernameFromPrompt(Eq(kExampleUsername)));
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnAddUsernameSaveClicked(kExampleUsername, submitted_form());

  EXPECT_TRUE(controller()->opened_automatic_bubble());
  EXPECT_EQ(password_manager::ui::SAVE_CONFIRMATION_STATE,
            controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, IsDeviceAuthenticatorObtained) {
  base::MockCallback<base::OnceCallback<void(bool)>> result_callback;
#if !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_WIN) && !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(result_callback, Run(/*success=*/true));
#else
  auto mock_authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();

  EXPECT_CALL(*mock_authenticator, AuthenticateWithMessage);

  EXPECT_CALL(client(), GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(mock_authenticator))));
#endif
  controller()->AuthenticateUserWithMessage(
      /*message=*/u"Do you want to enable this feature", result_callback.Get());
}

TEST_F(ManagePasswordsUIControllerTest, PasskeySavedWithoutGpmPinCreation) {
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasskeySaved(/*gpm_pin_created=*/false, kExampleRpId);
  EXPECT_EQ(controller()->PasskeyRpId(), kExampleRpId);
  EXPECT_TRUE(controller()->opened_automatic_bubble());
  EXPECT_EQ(password_manager::ui::PASSKEY_SAVED_CONFIRMATION_STATE,
            controller()->GetState());
  EXPECT_FALSE(controller()->GpmPinCreatedDuringRecentPasskeyCreation());
}

TEST_F(ManagePasswordsUIControllerTest, PasskeySavedWithGpmPinCreation) {
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasskeySaved(/*gpm_pin_created=*/true, kExampleRpId);
  EXPECT_EQ(controller()->PasskeyRpId(), kExampleRpId);
  EXPECT_TRUE(controller()->opened_automatic_bubble());
  EXPECT_EQ(password_manager::ui::PASSKEY_SAVED_CONFIRMATION_STATE,
            controller()->GetState());
  EXPECT_TRUE(controller()->GpmPinCreatedDuringRecentPasskeyCreation());
}

TEST_F(ManagePasswordsUIControllerTest, InvalidPasskeyDeleted) {
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasskeyDeleted();
  EXPECT_TRUE(controller()->opened_automatic_bubble());
  EXPECT_EQ(password_manager::ui::PASSKEY_DELETED_CONFIRMATION_STATE,
            controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, OpenPasskeyUpdatedBubble) {
  std::string rp_id = "touhou.example.com";
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasskeyUpdated(rp_id);
  EXPECT_TRUE(controller()->opened_automatic_bubble());
  EXPECT_EQ(controller()->PasskeyRpId(), rp_id);
  EXPECT_EQ(password_manager::ui::PASSKEY_UPDATED_CONFIRMATION_STATE,
            controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, OpenPasskeyNotAcceptedBubble) {
  std::string rp_id = "touhou.example.com";
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnPasskeyNotAccepted(rp_id);
  EXPECT_EQ(controller()->PasskeyRpId(), rp_id);
  EXPECT_TRUE(controller()->opened_automatic_bubble());
  EXPECT_EQ(password_manager::ui::PASSKEY_NOT_ACCEPTED_STATE,
            controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, PasswordChangeFinishedSuccessfully) {
  PasswordChangeServiceFactory::GetInstance()->SetTestingFactory(
      profile(),
      base::BindLambdaForTesting([](content::BrowserContext* context)
                                     -> std::unique_ptr<KeyedService> {
        return std::make_unique<MockChromePasswordChangeService>();
      }));

  auto* password_change_service = static_cast<MockChromePasswordChangeService*>(
      PasswordChangeServiceFactory::GetForProfile(profile()));

  // Assuming, the password form was just submitted and this is a new password.
  std::vector<PasswordForm> best_matches;
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  ASSERT_EQ(controller()->GetState(),
            password_manager::ui::PENDING_PASSWORD_STATE);

  // Emulate password change flow has started.
  PasswordChangeDelegateMock mock_delegate;
  EXPECT_CALL(*password_change_service, GetPasswordChangeDelegate)
      .WillOnce(Return(&mock_delegate));
  ASSERT_EQ(controller()->GetState(), password_manager::ui::INACTIVE_STATE);

  // Password change flow has finished successfully. The state should change to
  // `MANAGE_STATE`.
  controller()->OnPasswordChangeFinishedSuccessfully();
  EXPECT_CALL(*password_change_service, GetPasswordChangeDelegate)
      .WillOnce(Return(nullptr));
  ASSERT_EQ(controller()->GetState(), password_manager::ui::MANAGE_STATE);
}

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
TEST_F(ManagePasswordsUIControllerTest,
       ShouldShowBiometricAuthenticationForFillingPromo) {
  std::vector<PasswordForm> best_matches;
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));

  profile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kHasUserInteractedWithBiometricAuthPromo, false);
  profile()->GetPrefs()->SetInteger(
      password_manager::prefs::kBiometricAuthBeforeFillingPromoShownCounter, 0);
  profile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kBiometricAuthenticationBeforeFilling, false);

  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnBiometricAuthenticationForFilling(profile()->GetPrefs());
  EXPECT_EQ(1, profile()->GetPrefs()->GetInteger(
                   password_manager::prefs::
                       kBiometricAuthBeforeFillingPromoShownCounter));
  EXPECT_EQ(password_manager::ui::BIOMETRIC_AUTHENTICATION_FOR_FILLING_STATE,
            controller()->GetState());
}

// Test if BiometricAuthForFilling promo is not shown if user interacted with
// the promo earlier.
TEST_F(ManagePasswordsUIControllerTest,
       ShouldNotShowBiometricAuthenticationForFillingPromoUserInteracted) {
  profile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kHasUserInteractedWithBiometricAuthPromo, true);
  profile()->GetPrefs()->SetInteger(
      password_manager::prefs::kBiometricAuthBeforeFillingPromoShownCounter, 1);
  profile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kBiometricAuthenticationBeforeFilling, false);

  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility()).Times(0);
  controller()->OnBiometricAuthenticationForFilling(profile()->GetPrefs());
  EXPECT_EQ(1, profile()->GetPrefs()->GetInteger(
                   password_manager::prefs::
                       kBiometricAuthBeforeFillingPromoShownCounter));
}

// Test if BiometricAuthForFilling promo is not shown if User turned on the
// feature manually in settings.
TEST_F(ManagePasswordsUIControllerTest,
       ShouldNotShowBiometricAuthenticationForFillingPromoUserTurnedOnManualy) {
  profile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kHasUserInteractedWithBiometricAuthPromo, false);
  profile()->GetPrefs()->SetInteger(
      password_manager::prefs::kBiometricAuthBeforeFillingPromoShownCounter, 0);
  profile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kBiometricAuthenticationBeforeFilling, true);

  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility()).Times(0);
  controller()->OnBiometricAuthenticationForFilling(profile()->GetPrefs());
  EXPECT_EQ(0, profile()->GetPrefs()->GetInteger(
                   password_manager::prefs::
                       kBiometricAuthBeforeFillingPromoShownCounter));
}

// Test if BiometricAuthForFilling promo is not shown if User turned on the
// feature through promo.
TEST_F(
    ManagePasswordsUIControllerTest,
    ShouldNotShowBiometricAuthenticationForFillingPromoUserTurnedOnViaPromo) {
  profile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kHasUserInteractedWithBiometricAuthPromo, true);
  profile()->GetPrefs()->SetInteger(
      password_manager::prefs::kBiometricAuthBeforeFillingPromoShownCounter, 1);
  profile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kBiometricAuthenticationBeforeFilling, true);

  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility()).Times(0);
  controller()->OnBiometricAuthenticationForFilling(profile()->GetPrefs());
  EXPECT_EQ(1, profile()->GetPrefs()->GetInteger(
                   password_manager::prefs::
                       kBiometricAuthBeforeFillingPromoShownCounter));
}

// Test if BiometricAuthForFilling promo is not shown if User have seen promo
// more than
// `kMaxNumberOfTimesBiometricAuthForFillingPromoWillBeShown` times.
TEST_F(ManagePasswordsUIControllerTest,
       ShouldNotShowBiometricAuthenticationForFillingPromoCounterLimit) {
  profile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kHasUserInteractedWithBiometricAuthPromo, false);
  profile()->GetPrefs()->SetInteger(
      password_manager::prefs::kBiometricAuthBeforeFillingPromoShownCounter,
      kMaxNumberOfTimesBiometricAuthForFillingPromoWillBeShown + 1);
  profile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kBiometricAuthenticationBeforeFilling, false);

  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility()).Times(0);
  controller()->OnBiometricAuthenticationForFilling(profile()->GetPrefs());
  EXPECT_EQ(kMaxNumberOfTimesBiometricAuthForFillingPromoWillBeShown + 1,
            profile()->GetPrefs()->GetInteger(
                password_manager::prefs::
                    kBiometricAuthBeforeFillingPromoShownCounter));
}

// On one specific tab BiometricAuthForFilling promo should be shown no more
// than once.
TEST_F(ManagePasswordsUIControllerTest,
       ShouldNotShowBiometricAuthenticationForFillingPromoTwiceOnTheSameTab) {
  std::vector<PasswordForm> best_matches;
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));

  profile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kHasUserInteractedWithBiometricAuthPromo, false);
  profile()->GetPrefs()->SetInteger(
      password_manager::prefs::kBiometricAuthBeforeFillingPromoShownCounter, 0);
  profile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kBiometricAuthenticationBeforeFilling, false);

  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnBiometricAuthenticationForFilling(profile()->GetPrefs());
  EXPECT_EQ(password_manager::ui::BIOMETRIC_AUTHENTICATION_FOR_FILLING_STATE,
            controller()->GetState());

  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility()).Times(0);
  controller()->OnBiometricAuthenticationForFilling(profile()->GetPrefs());
}

TEST_F(ManagePasswordsUIControllerTest,
       BiometricAuthPromoNotShowIfThereIsAnotherDialog) {
  // Show account chooser dialog.
  std::vector<std::unique_ptr<PasswordForm>> local_credentials;
  local_credentials.emplace_back(
      std::make_unique<PasswordForm>(test_local_form()));
  url::Origin origin = url::Origin::Create(GURL(kExampleUrl));
  CredentialManagerDialogController* dialog_controller = nullptr;
  auto prompt = std::make_unique<CredentialManagementDialogPromptMock>();
  auto* prompt_ptr = prompt.get();
  EXPECT_CALL(*controller(), CreateAccountChooser(_))
      .WillOnce(
          DoAll(SaveArg<0>(&dialog_controller), Return(std::move(prompt))));
  EXPECT_CALL(*prompt_ptr, ShowAccountChooser());
  EXPECT_CALL(*controller(), HasBrowserWindow()).WillOnce(Return(true));
  base::MockCallback<ManagePasswordsState::CredentialsCallback> choose_callback;
  EXPECT_TRUE(controller()->OnChooseCredentials(std::move(local_credentials),
                                                origin, choose_callback.Get()));
  EXPECT_EQ(password_manager::ui::CREDENTIAL_REQUEST_STATE,
            controller()->GetState());

  // Now try to show promo for biometric auth before filling.
  profile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kHasUserInteractedWithBiometricAuthPromo, false);
  profile()->GetPrefs()->SetInteger(
      password_manager::prefs::kBiometricAuthBeforeFillingPromoShownCounter, 0);
  profile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kBiometricAuthenticationBeforeFilling, false);

  controller()->OnBiometricAuthenticationForFilling(profile()->GetPrefs());
  EXPECT_EQ(0, profile()->GetPrefs()->GetInteger(
                   password_manager::prefs::
                       kBiometricAuthBeforeFillingPromoShownCounter));

  // Verify that account chooser is still shown.
  EXPECT_EQ(password_manager::ui::CREDENTIAL_REQUEST_STATE,
            controller()->GetState());

  // Choose a credential to verify that there is no crash.
  EXPECT_CALL(choose_callback, Run(Pointee(test_local_form())));
  dialog_controller->OnChooseCredentials(
      *dialog_controller->GetLocalForms()[0],
      password_manager::CredentialType::CREDENTIAL_TYPE_PASSWORD);
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, BiometricActivationConfirmation) {
  std::vector<PasswordForm> best_matches;
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  controller()->ShowBiometricActivationConfirmation();
  EXPECT_EQ(password_manager::ui::BIOMETRIC_AUTHENTICATION_CONFIRMATION_STATE,
            controller()->GetState());

  // After closing buble state switches automatically to MANAGE_STATE.
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnBubbleHidden();
  EXPECT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest,
       BiometricActivationConfirmationNotShownOnTopOfAnotherDialog) {
  // Show account chooser dialog.
  std::vector<std::unique_ptr<PasswordForm>> local_credentials;
  local_credentials.emplace_back(
      std::make_unique<PasswordForm>(test_local_form()));
  url::Origin origin = url::Origin::Create(GURL(kExampleUrl));
  CredentialManagerDialogController* dialog_controller = nullptr;
  auto prompt = std::make_unique<CredentialManagementDialogPromptMock>();
  auto* prompt_ptr = prompt.get();
  EXPECT_CALL(*controller(), CreateAccountChooser(_))
      .WillOnce(
          DoAll(SaveArg<0>(&dialog_controller), Return(std::move(prompt))));
  EXPECT_CALL(*prompt_ptr, ShowAccountChooser());
  EXPECT_CALL(*controller(), HasBrowserWindow()).WillOnce(Return(true));
  base::MockCallback<ManagePasswordsState::CredentialsCallback> choose_callback;
  EXPECT_TRUE(controller()->OnChooseCredentials(std::move(local_credentials),
                                                origin, choose_callback.Get()));

  controller()->ShowBiometricActivationConfirmation();
  // Verify that account chooser is still shown.
  EXPECT_EQ(password_manager::ui::CREDENTIAL_REQUEST_STATE,
            controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest,
       AuthenticateWithMessageTwiceCancelsFirstCall) {
  auto mock_authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  auto* mock_authenticator_ptr = mock_authenticator.get();

  EXPECT_CALL(*mock_authenticator_ptr, AuthenticateWithMessage);
  EXPECT_CALL(client(), GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(mock_authenticator))));

  controller()->AuthenticateUserWithMessage(/*message=*/u"", base::DoNothing());

  auto mock_authenticator2 =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();

  EXPECT_CALL(*mock_authenticator_ptr, Cancel);
  EXPECT_CALL(*mock_authenticator2.get(), AuthenticateWithMessage);
  EXPECT_CALL(client(), GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(mock_authenticator2))));

  controller()->AuthenticateUserWithMessage(/*message=*/u"", base::DoNothing());
}

TEST_F(ManagePasswordsUIControllerTest, AuthenticationCancledOnPageChange) {
  base::MockCallback<base::OnceCallback<void(bool)>> result_callback;
  auto mock_authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  auto* mock_authenticator_ptr = mock_authenticator.get();

  EXPECT_CALL(*mock_authenticator_ptr, AuthenticateWithMessage);
  EXPECT_CALL(client(), GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(mock_authenticator))));

  controller()->AuthenticateUserWithMessage(/*message=*/u"", base::DoNothing());

  EXPECT_CALL(*mock_authenticator_ptr, Cancel);

  static_cast<content::WebContentsObserver*>(controller())
      ->PrimaryPageChanged(controller()->GetWebContents()->GetPrimaryPage());
}

TEST_F(ManagePasswordsUIControllerTest, OnBiometricAuthBeforeFillingDeclined) {
  std::vector<PasswordForm> best_matches;
  auto test_form_manager =
      CreateFormManagerWithBestMatches(best_matches, &submitted_form());
  controller()->OnPasswordSubmitted(std::move(test_form_manager));
  controller()->OnBiometricAuthenticationForFilling(profile()->GetPrefs());

  ASSERT_EQ(password_manager::ui::BIOMETRIC_AUTHENTICATION_FOR_FILLING_STATE,
            controller()->GetState());

  controller()->OnBiometricAuthBeforeFillingDeclined();
  ASSERT_EQ(password_manager::ui::MANAGE_STATE, controller()->GetState());
}

#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_MAC)
TEST_F(ManagePasswordsUIControllerTest, OnKeychainErrorShouldShowBubble) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      password_manager::features::kRestartToGainAccessToKeychain);
  profile()->GetPrefs()->SetInteger(
      password_manager::prefs::kRelaunchChromeBubbleDismissedCounter, 0);
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnKeychainError();
  EXPECT_EQ(password_manager::ui::KEYCHAIN_ERROR_STATE,
            controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest, OnKeychainErrorShouldNotShowBubble) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      password_manager::features::kRestartToGainAccessToKeychain);
  profile()->GetPrefs()->SetInteger(
      password_manager::prefs::kRelaunchChromeBubbleDismissedCounter, 4);
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility()).Times(0);
  controller()->OnKeychainError();
  EXPECT_EQ(password_manager::ui::INACTIVE_STATE, controller()->GetState());
}
#endif

TEST_F(ManagePasswordsUIControllerTest, ShowChangePasswordBubble) {
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->ShowChangePasswordBubble(kExampleUsername, kExamplePassword);
  EXPECT_EQ(controller()->PasswordChangeUsername(), kExampleUsername);
  EXPECT_EQ(controller()->PasswordChangeNewPassword(), kExamplePassword);
  EXPECT_TRUE(controller()->opened_automatic_bubble());
  EXPECT_EQ(password_manager::ui::PASSWORD_CHANGE_STATE,
            controller()->GetState());

  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnBubbleHidden();
  EXPECT_EQ(password_manager::ui::INACTIVE_STATE, controller()->GetState());
}

TEST_F(ManagePasswordsUIControllerTest,
       UpdatePasswordBubbleSuppressedDuringPasswordChange) {
  PasswordChangeServiceFactory::GetInstance()->SetTestingFactory(
      profile(),
      base::BindLambdaForTesting([](content::BrowserContext* context)
                                     -> std::unique_ptr<KeyedService> {
        return std::make_unique<MockChromePasswordChangeService>();
      }));
  auto* password_change_service = static_cast<MockChromePasswordChangeService*>(
      PasswordChangeServiceFactory::GetForProfile(profile()));

  // Emulate password change flow has started.
  PasswordChangeDelegateMock mock_delegate;
  EXPECT_CALL(*password_change_service, GetPasswordChangeDelegate)
      .WillRepeatedly(Return(&mock_delegate));
  ASSERT_EQ(controller()->GetState(), password_manager::ui::INACTIVE_STATE);

  // Simulate update password form submitted. Bubble and icon should not be
  // updated.
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility).Times(0);
  std::vector<PasswordForm> best_matches;
  controller()->OnUpdatePasswordSubmitted(
      CreateFormManagerWithBestMatches(best_matches, &submitted_form()));
  EXPECT_EQ(controller()->GetState(), password_manager::ui::INACTIVE_STATE);
}

TEST_F(ManagePasswordsUIControllerTest, AutomatedPasswordChangeOffered) {
  base::HistogramTester histogram_tester;
  PasswordChangeServiceFactory::GetInstance()->SetTestingFactory(
      profile(),
      base::BindLambdaForTesting([](content::BrowserContext* context)
                                     -> std::unique_ptr<KeyedService> {
        return std::make_unique<MockChromePasswordChangeService>();
      }));

  std::vector<PasswordForm> matches = {test_local_form()};
  auto test_form_manager =
      CreateFormManagerWithBestMatches(matches, &submitted_form());
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());
  controller()->OnUpdatePasswordSubmitted(std::move(test_form_manager));

  auto* password_change_service = static_cast<MockChromePasswordChangeService*>(
      PasswordChangeServiceFactory::GetForProfile(profile()));
  EXPECT_CALL(*password_change_service, GetPasswordChangeDelegate)
      .WillRepeatedly(Return(nullptr));
  EXPECT_CALL(*password_change_service,
              OfferPasswordChangeUi(
                  password_manager::LeakedPasswordDetails(
                      password_manager::CreateLeakType(
                          password_manager::IsSaved(true),
                          password_manager::IsReused(false),
                          password_manager::IsSyncing(false),
                          password_manager::HasChangePasswordUrl(true)),
                      CreatePasswordForm(kExampleUrl, kExampleUsername,
                                         kExamplePassword),
                      /*in_account_store=*/false),
                  web_contents()));
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility());

  // The old leak check dialog is not offered.
  EXPECT_CALL(*controller(), CreateCredentialLeakPrompt).Times(0);

  controller()->OnCredentialLeak(password_manager::LeakedPasswordDetails(
      password_manager::CreateLeakType(
          password_manager::IsSaved(true), password_manager::IsReused(false),
          password_manager::IsSyncing(false),
          password_manager::HasChangePasswordUrl(true)),
      CreatePasswordForm(kExampleUrl, kExampleUsername, kExamplePassword),
      /*in_account_store=*/false));

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordChange.UserHasPasswordSavedOnAPCLaunch", true,
      1);
}

// Verifies that a password UI state transition in a background/unrelated tab
// does not close the process-global password bubble owned by the active tab or
// clear the other tab's omnibox tooltip.
TEST_F(ManagePasswordsUIControllerTest,
       StateChangeInOtherTabDoesNotCloseActiveBubble) {
  std::optional<ChromeLayoutProvider> layout_provider;
  if (!views::LayoutProvider::Get()) {
    layout_provider.emplace();
  }
  controller()->OnPasskeyDeleted();
  std::unique_ptr<views::View> bubble(PasswordBubbleViewBase::CreateBubble(
      web_contents(), views::BubbleAnchor(),
      LocationBarBubbleDelegateView::AUTOMATIC));
  base::ScopedClosureRunner close_bubble(base::BindOnce([]() {
    if (PasswordBubbleViewBase::manage_password_bubble()) {
      PasswordBubbleViewBase::CloseCurrentBubble();
    }
  }));
  ASSERT_EQ(bubble.get(), PasswordBubbleViewBase::manage_password_bubble());

  // Simulate state updates on a second tab; another tab owning
  // `manage_password_bubble()` must neither blank out the second tab's omnibox
  // tooltip/accessible name nor have its bubble closed.
  tabs::MockTabInterface other_tab;
  std::unique_ptr<content::WebContents> other_web_contents =
      CreateTestWebContents();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      other_web_contents.get(), GURL(kExampleUrl));
  tabs::TabLookupFromWebContents::CreateForWebContents(other_web_contents.get(),
                                                       &other_tab);
  testing::NiceMock<TestManagePasswordsUIController> other_controller(
      other_tab, other_web_contents.get(), &client());

  const std::u16string expected_manage_tooltip =
      l10n_util::GetStringUTF16(IDS_PASSWORD_MANAGER_TOOLTIP_MANAGE);
  ASSERT_FALSE(expected_manage_tooltip.empty());
  EXPECT_CALL(other_controller.page_action_controller(),
              OverrideTooltip(kActionShowPasswordsBubbleOrPage,
                              expected_manage_tooltip));
  EXPECT_CALL(other_controller.page_action_controller(),
              OverrideAccessibleName(kActionShowPasswordsBubbleOrPage,
                                     expected_manage_tooltip));
  other_controller.OnPasswordAutofilled(
      {test_local_form()}, url::Origin::Create(test_local_form().url), {});
  EXPECT_EQ(bubble.get(), PasswordBubbleViewBase::manage_password_bubble());
  testing::Mock::VerifyAndClearExpectations(
      &other_controller.page_action_controller());

  other_controller.OnPasswordSubmitted(
      CreateFormManagerWithBestMatches({}, &submitted_form()));
  EXPECT_EQ(bubble.get(), PasswordBubbleViewBase::manage_password_bubble());

  // A state change on the owning tab itself still closes its bubble.
  controller()->OnPasswordSubmitted(
      CreateFormManagerWithBestMatches({}, &submitted_form()));
  EXPECT_EQ(nullptr, PasswordBubbleViewBase::manage_password_bubble());
}

// Verifies that an automatic bubble request on the selected tab of an unfocused
// browser window (`IsActivated() == true`, `IsActive() == false`) does not
// preempt a password bubble open in the focused window, preserves the inactive
// window's omnibox tooltip, still allows explicit user actions, and does not
// wedge `BubbleManagerImpl`.
TEST_F(ManagePasswordsUIControllerTest,
       AutomaticBubbleInInactiveWindowDoesNotCloseOtherWindowBubble) {
  std::optional<ChromeLayoutProvider> layout_provider;
  if (!views::LayoutProvider::Get()) {
    layout_provider.emplace();
  }
  testing::NiceMock<MockBrowserWindowInterface> active_browser;
  testing::NiceMock<MockBrowserWindowInterface> inactive_browser;
  ON_CALL(active_browser, IsActive()).WillByDefault(Return(true));
  ON_CALL(inactive_browser, IsActive()).WillByDefault(Return(false));

  // Open a password bubble on `tab_a` in the focused browser window.
  tabs::MockTabInterface tab_a;
  std::unique_ptr<content::WebContents> web_contents_a =
      CreateTestWebContents();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents_a.get(), GURL(kExampleUrl));
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents_a.get(),
                                                       &tab_a);
  testing::NiceMock<TestManagePasswordsUIController> controller_a(
      tab_a, web_contents_a.get(), &client());
  auto open_bubble_on_tab_a = [&]() {
    // Keep `GetBrowserWindowInterface()` null during construction so
    // `~PasswordBubbleViewBase()` does not dereference `BrowserActions` on
    // `MockBrowserWindowInterface`.
    ON_CALL(tab_a, GetBrowserWindowInterface()).WillByDefault(Return(nullptr));
    controller_a.OnPasskeyDeleted();
    std::unique_ptr<views::View> view(PasswordBubbleViewBase::CreateBubble(
        web_contents_a.get(), views::BubbleAnchor(),
        LocationBarBubbleDelegateView::AUTOMATIC));
    ON_CALL(tab_a, GetBrowserWindowInterface())
        .WillByDefault(Return(&active_browser));
    return view;
  };
  std::unique_ptr<views::View> bubble = open_bubble_on_tab_a();
  base::ScopedClosureRunner close_bubble(base::BindOnce([]() {
    if (PasswordBubbleViewBase::manage_password_bubble()) {
      PasswordBubbleViewBase::CloseCurrentBubble();
    }
  }));
  ASSERT_EQ(bubble.get(), PasswordBubbleViewBase::manage_password_bubble());

  // Set up `tab_b` as the selected tab (`IsActivated() == true`) of an
  // unfocused second browser window (`inactive_browser.IsActive() == false`).
  tabs::MockTabInterface tab_b;
  base::RepeatingCallbackList<void(tabs::TabInterface*)> did_activate_callbacks;
  base::RepeatingCallbackList<void(tabs::TabInterface*)>
      will_deactivate_callbacks;
  ON_CALL(tab_b, RegisterDidActivate)
      .WillByDefault([&](tabs::TabInterface::DidActivateCallback cb) {
        return did_activate_callbacks.Add(std::move(cb));
      });
  ON_CALL(tab_b, RegisterWillDeactivate)
      .WillByDefault([&](tabs::TabInterface::WillDeactivateCallback cb) {
        return will_deactivate_callbacks.Add(std::move(cb));
      });
  ON_CALL(tab_b, IsActivated()).WillByDefault(Return(true));
  ON_CALL(tab_b, GetBrowserWindowInterface())
      .WillByDefault(Return(&inactive_browser));
  std::unique_ptr<content::WebContents> web_contents_b =
      CreateTestWebContents();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents_b.get(), GURL(kExampleUrl));
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents_b.get(),
                                                       &tab_b);
  std::unique_ptr<TabDialogs> tab_dialogs_b =
      TabDialogs::Create(tab_b, web_contents_b.get());
  autofill::BubbleManagerImpl bubble_manager_b(&tab_b);
  testing::NiceMock<TestManagePasswordsUIController> controller_b(
      tab_b, web_contents_b.get(), &client());

  // An automatic bubble state transition in the inactive window is suppressed
  // before `UpdateVisibility()` runs, keeping `tab_a`'s bubble open and
  // preserving `tab_b`'s non-empty omnibox tooltip and accessible name.
  const std::u16string expected_save_tooltip =
      l10n_util::GetStringUTF16(IDS_PASSWORD_MANAGER_TOOLTIP_SAVE);
  ASSERT_FALSE(expected_save_tooltip.empty());
  EXPECT_CALL(
      controller_b.page_action_controller(),
      OverrideTooltip(kActionShowPasswordsBubbleOrPage, expected_save_tooltip));
  EXPECT_CALL(controller_b.page_action_controller(),
              OverrideAccessibleName(kActionShowPasswordsBubbleOrPage,
                                     expected_save_tooltip));
  controller_b.OnPasswordSubmitted(
      CreateFormManagerWithBestMatches({}, &submitted_form()));
  EXPECT_FALSE(controller_b.opened_automatic_bubble());
  EXPECT_EQ(bubble.get(), PasswordBubbleViewBase::manage_password_bubble());
  testing::Mock::VerifyAndClearExpectations(
      &controller_b.page_action_controller());

  // Direct `QueueOrShowBubble(/*user_action=*/false)` also suppresses before
  // calling `RequestShowController()`.
  base::HistogramTester histogram_tester;
  controller_b.QueueOrShowBubble(/*user_action=*/false);
  histogram_tester.ExpectTotalCount("Autofill.Bubble.RequestShow", 0);
  EXPECT_EQ(bubble.get(), PasswordBubbleViewBase::manage_password_bubble());

  // If `controller_b` was queued while `tab_b` was backgrounded and is later
  // dequeued while `tab_a` owns the bubble in the focused window,
  // `ShowBubble()` suppresses it, notifies `OnBubbleHiddenByController()` so
  // `active_bubble_controller_` is cleared, and refreshes the tooltip.
  PasswordBubbleViewBase::CloseCurrentBubble();
  bubble.reset();
  ON_CALL(tab_b, IsActivated()).WillByDefault(Return(false));
  controller_b.QueueOrShowBubble(/*user_action=*/false);
  ASSERT_TRUE(bubble_manager_b.HasPendingBubbleOfSameType(
      autofill::BubbleType::kPassword));
  bubble = open_bubble_on_tab_a();
  ASSERT_EQ(bubble.get(), PasswordBubbleViewBase::manage_password_bubble());

  EXPECT_CALL(
      controller_b.page_action_controller(),
      OverrideTooltip(kActionShowPasswordsBubbleOrPage, expected_save_tooltip));
  EXPECT_CALL(controller_b.page_action_controller(),
              OverrideAccessibleName(kActionShowPasswordsBubbleOrPage,
                                     expected_save_tooltip));
  ON_CALL(tab_b, IsActivated()).WillByDefault(Return(true));
  did_activate_callbacks.Notify(&tab_b);
  EXPECT_EQ(bubble.get(), PasswordBubbleViewBase::manage_password_bubble());
  testing::Mock::VerifyAndClearExpectations(
      &controller_b.page_action_controller());

  ON_CALL(tab_b, IsActivated()).WillByDefault(Return(false));
  will_deactivate_callbacks.Notify(&tab_b);
  histogram_tester.ExpectTotalCount("Autofill.Bubble.HideDueToTabHide", 0);
  ON_CALL(tab_b, IsActivated()).WillByDefault(Return(true));
  did_activate_callbacks.Notify(&tab_b);

  // An explicit user action in the unfocused window is still allowed:
  // `ShowManagePasswordsBubble()` closes `tab_a`'s old bubble, and
  // `PasswordBubbleViewBase::ShowBubble()` then returns early in unit tests
  // because `GlobalBrowserCollection::GetInstance()->FindBrowserWithTab()`
  // returns nullptr (`CreateBubble()` is never reached).
  controller_b.QueueOrShowBubble(/*user_action=*/true);
  EXPECT_EQ(nullptr, PasswordBubbleViewBase::manage_password_bubble());
  bubble.reset();

  // Reopen `tab_a`'s bubble. Once the second window becomes active, an
  // automatic request on `controller_b` is no longer blocked and
  // `ShowManagePasswordsBubble()` closes `tab_a`'s bubble
  // (`PasswordBubbleViewBase::ShowBubble()` again returns early because
  // `FindBrowserWithTab()` returns nullptr in unit tests).
  bubble = open_bubble_on_tab_a();
  ASSERT_EQ(bubble.get(), PasswordBubbleViewBase::manage_password_bubble());
  ON_CALL(inactive_browser, IsActive()).WillByDefault(Return(true));
  controller_b.QueueOrShowBubble(/*user_action=*/false);
  EXPECT_EQ(nullptr, PasswordBubbleViewBase::manage_password_bubble());
}

namespace {

class ScopedFullscreenDelegate : public content::WebContentsDelegate {
 public:
  explicit ScopedFullscreenDelegate(content::WebContents* web_contents)
      : web_contents_(web_contents) {
    web_contents_->SetDelegate(this);
  }
  ~ScopedFullscreenDelegate() override { web_contents_->SetDelegate(nullptr); }

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
  void set_is_fullscreen(bool is_fullscreen) { is_fullscreen_ = is_fullscreen; }
#endif

  bool IsFullscreenForTabOrPending(const content::WebContents*) override {
    return is_fullscreen_;
  }

 private:
  raw_ptr<content::WebContents> web_contents_;
  bool is_fullscreen_ = true;
};

}  // namespace

TEST_F(ManagePasswordsUIControllerTest, FullscreenSuppressionAndBubbleManager) {
  ScopedFullscreenDelegate delegate(web_contents());
  testing::NiceMock<autofill::MockBubbleManager> manager;
  ui::ScopedUnownedUserData<autofill::BubbleManager> scoped(
      mock_tab().GetUnownedUserDataHost(), manager);
  TestManagePasswordsUIController& ctrl = *controller();
  EXPECT_CALL(manager, RequestShowController).Times(0);
  ctrl.OnPasswordSubmitted(
      CreateFormManagerWithBestMatches({}, &submitted_form()));
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE, ctrl.GetState());
  EXPECT_FALSE(ctrl.opened_automatic_bubble());
  ctrl.QueueOrShowBubble(true);
  EXPECT_CALL(manager, OnBubbleHiddenByController(_, true)).Times(2);
  ctrl.ShowBubble();
  ctrl.OnBubbleHidden();
}

TEST_F(ManagePasswordsUIControllerTest,
       FullscreenSuppressesOpenPasswordDetailsBubble) {
  ScopedFullscreenDelegate delegate(web_contents());
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(client(), GetDeviceAuthenticator).Times(0);
#endif
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility()).Times(0);
  controller()->OnOpenPasswordDetailsBubble(test_local_form());
  EXPECT_EQ(
      controller()->GetManagePasswordsSingleCredentialDetailsModeCredential(),
      std::nullopt);
  EXPECT_EQ(controller()->GetState(), password_manager::ui::INACTIVE_STATE);

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
  // Entering fullscreen while auth is in flight also suppresses the transition.
  testing::Mock::VerifyAndClearExpectations(&client());
  delegate.set_is_fullscreen(false);
  auto authenticator =
      std::make_unique<device_reauth::MockDeviceAuthenticator>();
  EXPECT_CALL(*authenticator, AuthenticateWithMessage)
      .WillOnce(
          [&delegate](const std::u16string&,
                      device_reauth::DeviceAuthenticator::AuthenticateCallback
                          callback) {
            delegate.set_is_fullscreen(true);
            std::move(callback).Run(true);
          });
  EXPECT_CALL(client(), GetDeviceAuthenticator)
      .WillOnce(Return(testing::ByMove(std::move(authenticator))));
  controller()->OnOpenPasswordDetailsBubble(test_local_form());
  EXPECT_EQ(
      controller()->GetManagePasswordsSingleCredentialDetailsModeCredential(),
      std::nullopt);
  EXPECT_EQ(controller()->GetState(), password_manager::ui::INACTIVE_STATE);
#endif
}

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
TEST_F(ManagePasswordsUIControllerTest,
       FullscreenSuppressesBiometricAuthenticationForFilling) {
  ScopedFullscreenDelegate delegate(web_contents());
  controller()->OnPasswordSubmitted(
      CreateFormManagerWithBestMatches({}, &submitted_form()));
  EXPECT_CALL(*controller(), OnUpdateBubbleAndIconVisibility()).Times(0);
  controller()->OnBiometricAuthenticationForFilling(profile()->GetPrefs());
  EXPECT_EQ(0, profile()->GetPrefs()->GetInteger(
                   password_manager::prefs::
                       kBiometricAuthBeforeFillingPromoShownCounter));
  EXPECT_EQ(password_manager::ui::PENDING_PASSWORD_STATE,
            controller()->GetState());
}
#endif

class ManagePasswordsUIControllerFullscreenSuppressionDisabledTest
    : public ManagePasswordsUIControllerTest {
 public:
  ManagePasswordsUIControllerFullscreenSuppressionDisabledTest() {
    feature_list_.InitAndDisableFeature(
        password_manager::features::kPasswordBubbleSuppressInFullscreen);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(ManagePasswordsUIControllerFullscreenSuppressionDisabledTest,
       AllowsBubbleInFullscreenWhenKillSwitchDisabled) {
  ScopedFullscreenDelegate delegate(web_contents());
  testing::NiceMock<autofill::MockBubbleManager> manager;
  ui::ScopedUnownedUserData<autofill::BubbleManager> scoped(
      mock_tab().GetUnownedUserDataHost(), manager);
  EXPECT_CALL(manager, RequestShowController(_, false));
  controller()->OnPasswordSubmitted(
      CreateFormManagerWithBestMatches({}, &submitted_form()));
}

// Verifies that if `BubbleManager::RequestShowController()` synchronously
// destroys `ManagePasswordsUIController`, `UpdatePasswordIconAndBubbleState()`
// and `OnPasswordSubmitted()` unwind cleanly without touching freed state.
TEST_F(ManagePasswordsUIControllerTest,
       UpdatePasswordIconAndBubbleStateControllerDestroyedInBubbleManager) {
  testing::NiceMock<autofill::MockBubbleManager> manager;
  ui::ScopedUnownedUserData<autofill::BubbleManager> scoped(
      mock_tab().GetUnownedUserDataHost(), manager);
  // Destroy the controller when `QueueOrShowBubble()` hands off to
  // `BubbleManager`.
  EXPECT_CALL(manager, RequestShowController(_, false))
      .WillOnce(
          [this](autofill::BubbleControllerBase&, bool) { ResetController(); });

  controller()->OnPasswordSubmitted(
      CreateFormManagerWithBestMatches({}, &submitted_form()));
  EXPECT_EQ(controller(), nullptr);
}

// Verifies that if closing this tab's open password bubble on a state
// transition in `UpdatePasswordIconAndBubbleState()` synchronously destroys
// `ManagePasswordsUIController` via `BubbleManager::OnBubbleHiddenByController`
// (even on the `kExplicitlyBlocklisted` path of `OnPasswordSubmitted()`), both
// frames bail out cleanly without dereferencing `this` or `web_contents()`.
// Note: `TestManagePasswordsUIController::HideBubble()` is a no-op stub, so
// `OnPasswordSubmitted()` bypasses `DestroyPopups()` and exercises
// `CloseBubbleIfOwnedByThisTab()` directly.
TEST_F(ManagePasswordsUIControllerTest,
       OnPasswordSubmittedBlocklistedControllerDestroyedClosingBubble) {
  std::optional<ChromeLayoutProvider> layout_provider;
  if (!views::LayoutProvider::Get()) {
    layout_provider.emplace();
  }
  testing::NiceMock<autofill::MockBubbleManager> manager;
  ui::ScopedUnownedUserData<autofill::BubbleManager> scoped(
      mock_tab().GetUnownedUserDataHost(), manager);

  // Open a password bubble owned by this tab in a different state so the
  // subsequent `OnPasswordSubmitted()` hits the state-change close path.
  controller()->OnPasskeyDeleted();
  std::unique_ptr<views::View> bubble(PasswordBubbleViewBase::CreateBubble(
      web_contents(), views::BubbleAnchor(),
      LocationBarBubbleDelegateView::AUTOMATIC));
  base::ScopedClosureRunner close_bubble(base::BindOnce([]() {
    if (PasswordBubbleViewBase::manage_password_bubble()) {
      PasswordBubbleViewBase::CloseCurrentBubble();
    }
  }));
  ASSERT_EQ(PasswordBubbleViewBase::manage_password_bubble(), bubble.get());

  // Simulate `BubbleManager` destroying the controller while showing the next
  // queued bubble after this tab's bubble closes.
  EXPECT_CALL(manager, OnBubbleHiddenByController(_, true))
      .WillOnce(
          [this](autofill::BubbleControllerBase&, bool) { ResetController(); });
  EXPECT_CALL(manager, RequestShowController).Times(0);

  controller()->OnPasswordSubmitted(CreateFormManagerWithBestMatches(
      {}, &submitted_form(), /*is_blocklisted=*/true));
  EXPECT_EQ(controller(), nullptr);
  EXPECT_EQ(PasswordBubbleViewBase::manage_password_bubble(), nullptr);
}

// Verifies that if closing this tab's open password bubble inside the
// `show_bubble` branch of `UpdatePasswordIconAndBubbleState()` (same state,
// re-showing) synchronously destroys `ManagePasswordsUIController`, it returns
// before invalidating weak pointers or calling `QueueOrShowBubble()`.
TEST_F(ManagePasswordsUIControllerTest,
       UpdatePasswordIconAndBubbleStateControllerDestroyedClosingBubble) {
  std::optional<ChromeLayoutProvider> layout_provider;
  if (!views::LayoutProvider::Get()) {
    layout_provider.emplace();
  }
  testing::NiceMock<autofill::MockBubbleManager> manager;
  ui::ScopedUnownedUserData<autofill::BubbleManager> scoped(
      mock_tab().GetUnownedUserDataHost(), manager);

  // Open a password bubble in `PASSKEY_DELETED_CONFIRMATION_STATE`.
  controller()->OnPasskeyDeleted();
  std::unique_ptr<views::View> bubble(PasswordBubbleViewBase::CreateBubble(
      web_contents(), views::BubbleAnchor(),
      LocationBarBubbleDelegateView::AUTOMATIC));
  base::ScopedClosureRunner close_bubble(base::BindOnce([]() {
    if (PasswordBubbleViewBase::manage_password_bubble()) {
      PasswordBubbleViewBase::CloseCurrentBubble();
    }
  }));
  ASSERT_EQ(PasswordBubbleViewBase::manage_password_bubble(), bubble.get());

  // Re-triggering the same state skips the state-change close and hits the
  // `show_bubble` `CloseBubbleIfOwnedByThisTab()` call.
  EXPECT_CALL(manager, OnBubbleHiddenByController(_, true))
      .WillOnce(
          [this](autofill::BubbleControllerBase&, bool) { ResetController(); });
  EXPECT_CALL(manager, RequestShowController).Times(0);

  controller()->OnPasskeyDeleted();
  EXPECT_EQ(controller(), nullptr);
  EXPECT_EQ(PasswordBubbleViewBase::manage_password_bubble(), nullptr);
}

// Verifies that if closing this tab's open password bubble in a direct
// `QueueOrShowBubble(/*user_action=*/true)` call synchronously destroys
// `ManagePasswordsUIController`, it returns without touching `this` or calling
// `BubbleManager::RequestShowController()`.
TEST_F(ManagePasswordsUIControllerTest,
       QueueOrShowBubbleControllerDestroyedClosingBubble) {
  std::optional<ChromeLayoutProvider> layout_provider;
  if (!views::LayoutProvider::Get()) {
    layout_provider.emplace();
  }
  testing::NiceMock<autofill::MockBubbleManager> manager;
  ui::ScopedUnownedUserData<autofill::BubbleManager> scoped(
      mock_tab().GetUnownedUserDataHost(), manager);

  // Open a password bubble owned by this tab.
  controller()->OnPasskeyDeleted();
  std::unique_ptr<views::View> bubble(PasswordBubbleViewBase::CreateBubble(
      web_contents(), views::BubbleAnchor(),
      LocationBarBubbleDelegateView::AUTOMATIC));
  base::ScopedClosureRunner close_bubble(base::BindOnce([]() {
    if (PasswordBubbleViewBase::manage_password_bubble()) {
      PasswordBubbleViewBase::CloseCurrentBubble();
    }
  }));
  ASSERT_EQ(PasswordBubbleViewBase::manage_password_bubble(), bubble.get());

  // Direct user-initiated `QueueOrShowBubble()` closes the existing bubble
  // first; destroying `this` there must short-circuit before queuing.
  EXPECT_CALL(manager, OnBubbleHiddenByController(_, true))
      .WillOnce(
          [this](autofill::BubbleControllerBase&, bool) { ResetController(); });
  EXPECT_CALL(manager, RequestShowController).Times(0);

  controller()->QueueOrShowBubble(/*user_action=*/true);
  EXPECT_EQ(controller(), nullptr);
  EXPECT_EQ(PasswordBubbleViewBase::manage_password_bubble(), nullptr);
}
