// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/content/browser/content_password_manager_driver.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "components/autofill/content/common/mojom/autofill_agent.mojom.h"
#include "components/autofill/core/browser/logging/stub_log_manager.h"
#include "components/autofill/core/common/aliases.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/password_form_fill_data.h"
#include "components/autofill/core/common/signatures.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/password_manager/content/browser/form_meta_data.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/mock_password_form_cache.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_form_cache.h"
#include "components/password_manager/core/browser/password_form_filling.h"
#include "components/password_manager/core/browser/password_manager_driver.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/stub_password_manager_client.h"
#include "components/safe_browsing/buildflags.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/ssl_status.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_tester.h"
#include "content/test/test_render_frame_host.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/system/functions.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/common/features.h"
#include "url/gurl.h"
#include "url/origin.h"

using autofill::ParsingResult;
using autofill::PasswordFormFillData;
using base::ASCIIToUTF16;
using testing::_;
using testing::ElementsAre;
using testing::NiceMock;
using testing::Return;

namespace password_manager {

namespace {

class MockLogManager : public autofill::StubLogManager {
 public:
  MOCK_METHOD(bool, IsLoggingActive, (), (const, override));
};

class MockPasswordManagerClient : public StubPasswordManagerClient {
 public:
  MockPasswordManagerClient() = default;
  MockPasswordManagerClient(const MockPasswordManagerClient&) = delete;
  MockPasswordManagerClient& operator=(const MockPasswordManagerClient&) =
      delete;
  ~MockPasswordManagerClient() override = default;

  MOCK_METHOD(autofill::LogManager*, GetCurrentLogManager, (), (override));
  MOCK_METHOD(PasswordManager*, GetPasswordManager, (), (const, override));
  MOCK_METHOD(bool, IsFillingEnabled, (const url::Origin&), (const, override));
  MOCK_METHOD(url::Origin, GetLastCommittedOrigin, (), (const, override));
#if BUILDFLAG(SAFE_BROWSING_DB_LOCAL)
  MOCK_METHOD(void,
              CheckSafeBrowsingReputation,
              (const GURL&, const GURL&),
              (override));
#endif
};

class FakePasswordAutofillAgent
    : public autofill::mojom::PasswordAutofillAgent {
 public:
  void BindPendingReceiver(mojo::ScopedInterfaceEndpointHandle handle) {
    receiver_.Bind(
        mojo::PendingAssociatedReceiver<autofill::mojom::PasswordAutofillAgent>(
            std::move(handle)));
  }

  void FlushForTesting() {
    ASSERT_TRUE(receiver_.is_bound());
    receiver_.FlushForTesting();
  }

  bool is_bound() const { return receiver_.is_bound(); }

  void ResetReceiverForTesting() { receiver_.reset(); }

  bool called_set_logging_state() { return called_set_logging_state_; }

  bool logging_state_active() { return logging_state_active_; }

  void reset_data() {
    called_set_logging_state_ = false;
    logging_state_active_ = false;
  }

  // autofill::mojom::PasswordAutofillAgent:
  MOCK_METHOD(void,
              ApplyFillDataOnParsingCompletion,
              (const PasswordFormFillData&),
              (override));
  MOCK_METHOD(void,
              FillPasswordSuggestion,
              (const std::u16string&,
               const std::u16string&,
               base::OnceCallback<void(bool)>),
              (override));
  MOCK_METHOD(void,
              FillPasswordSuggestionById,
              (autofill::FieldRendererId,
               autofill::FieldRendererId,
               const std::u16string&,
               const std::u16string&,
               autofill::AutofillSuggestionTriggerSource),
              (override));
  MOCK_METHOD(void,
              PreviewPasswordSuggestionById,
              (autofill::FieldRendererId,
               autofill::FieldRendererId,
               const std::u16string&,
               const std::u16string&),
              (override));
  MOCK_METHOD(void, InformNoSavedCredentials, (bool), (override));
  MOCK_METHOD(void,
              FillIntoFocusedField,
              (bool, const std::u16string&),
              (override));
  MOCK_METHOD(void,
              PreviewField,
              (autofill::FieldRendererId, const std::u16string&),
              (override));
  MOCK_METHOD(void,
              FillField,
              (autofill::FieldRendererId,
               const std::u16string&,
               autofill::FieldPropertiesMask,
               bool,
               base::OnceCallback<void(bool)>),
              (override));
  MOCK_METHOD(void,
              FillChangePasswordForm,
              (autofill::FieldRendererId,
               autofill::FieldRendererId,
               autofill::FieldRendererId,
               const std::u16string&,
               const std::u16string&,
               FillChangePasswordFormCallback),
              (override));
#if BUILDFLAG(IS_ANDROID)
  MOCK_METHOD(void, TriggerFormSubmission, (), (override));
#endif
  MOCK_METHOD(void,
              AnnotateFieldsWithParsingResult,
              (const ParsingResult&),
              (override));
  MOCK_METHOD(void,
              CheckViewAreaVisible,
              (autofill::FieldRendererId, CheckViewAreaVisibleCallback),
              (override));

 private:
  void SetLoggingState(bool active) override {
    called_set_logging_state_ = true;
    logging_state_active_ = active;
  }

  // Records whether SetLoggingState() gets called.
  bool called_set_logging_state_ = false;
  // Records data received via SetLoggingState() call.
  bool logging_state_active_ = false;

  mojo::AssociatedReceiver<autofill::mojom::PasswordAutofillAgent> receiver_{
      this};
};

class FakePasswordGenerationAgent
    : public autofill::mojom::PasswordGenerationAgent {
 public:
  void BindPendingReceiver(mojo::ScopedInterfaceEndpointHandle handle) {
    receiver_.Bind(
        mojo::PendingAssociatedReceiver<
            autofill::mojom::PasswordGenerationAgent>(std::move(handle)));
  }

  // autofill::mojom::PasswordGenerationAgent:
  MOCK_METHOD(void,
              GeneratedPasswordAccepted,
              (const std::u16string&),
              (override));
  MOCK_METHOD(void, GeneratedPasswordRejected, (), (override));
  MOCK_METHOD(void,
              TriggeredGeneratePassword,
              (TriggeredGeneratePasswordCallback),
              (override));
  MOCK_METHOD(void,
              FoundFormEligibleForGeneration,
              (const autofill::PasswordFormGenerationData&),
              (override));
  MOCK_METHOD(void, FocusNextFieldAfterPasswords, (), (override));

 private:
  mojo::AssociatedReceiver<autofill::mojom::PasswordGenerationAgent> receiver_{
      this};
};

class MockPasswordManager : public PasswordManager {
 public:
  explicit MockPasswordManager(PasswordManagerClient* client)
      : PasswordManager(client) {}
  ~MockPasswordManager() override = default;

  MOCK_METHOD(void,
              OnPasswordFormsParsed,
              (PasswordManagerDriver * driver,
               const std::vector<autofill::FormData>&),
              (override));
  MOCK_METHOD(void,
              OnPasswordFormsRendered,
              (PasswordManagerDriver * driver,
               const std::vector<autofill::FormData>&),
              (override));
  MOCK_METHOD(void,
              OnPasswordFormSubmitted,
              (PasswordManagerDriver * driver, const autofill::FormData&),
              (override));
  MOCK_METHOD(void,
              OnPasswordFormCleared,
              (PasswordManagerDriver * driver, const autofill::FormData&),
              (override));
  MOCK_METHOD(void,
              OnUserModifiedNonPasswordField,
              (PasswordManagerDriver * driver,
               autofill::FieldRendererId renderer_id,
               const std::u16string& value,
               bool autocomplete_attribute_has_username,
               bool is_likely_otp),
              (override));
  MOCK_METHOD(PasswordFormCache*, GetPasswordFormCache, (), (override));
  MOCK_METHOD(void,
              OnGeneratedPasswordAccepted,
              (PasswordManagerDriver*,
               const autofill::FormData&,
               autofill::FieldRendererId,
               const PasswordString&),
              (override));
};

PasswordFormFillData GetTestPasswordFormFillData() {
  // Create the current form on the page.
  PasswordForm form_on_page;
  form_on_page.url = GURL("https://foo.com/");
  form_on_page.action = GURL("https://foo.com/login");
  form_on_page.signon_realm = "https://foo.com/";
  form_on_page.scheme = PasswordForm::Scheme::kHtml;
  form_on_page.form_data.set_host_frame(autofill::LocalFrameToken(
      base::UnguessableToken::CreateForTesting(98765, 43210)));

  // Create an exact match in the database.
  StoredCredential preferred_match;
  preferred_match.url = GURL("https://foo.com/");
  preferred_match.username_value = u"test@gmail.com";
  preferred_match.password_value = password_manager::PasswordString(u"test");
  preferred_match.signon_realm = "https://foo.com/";
  preferred_match.scheme = PasswordForm::Scheme::kHtml;
  preferred_match.match_type = affiliations::MatchType::kExact;

  std::vector<StoredCredential> matches;
  StoredCredential non_preferred_match;
  non_preferred_match.url = GURL("https://foo.com/");
  non_preferred_match.username_value = u"test1@gmail.com";
  non_preferred_match.password_value =
      password_manager::PasswordString(u"test1");
  non_preferred_match.signon_realm = "https://foo.com/";
  non_preferred_match.scheme = PasswordForm::Scheme::kHtml;
  non_preferred_match.match_type = affiliations::MatchType::kPSL;
  matches.push_back(std::move(non_preferred_match));

  url::Origin page_origin = url::Origin::Create(GURL("https://foo.com/"));

  return CreatePasswordFormFillData(form_on_page, matches, &preferred_match,
                                    page_origin, /*wait_for_username=*/true,
                                    /*suggestion_banned_fields=*/{});
}

MATCHER(WerePasswordsCleared, "Passwords not cleared") {
  if (!arg.preferred_login.password_value.empty()) {
    return false;
  }

  for (auto& credentials : arg.additional_logins) {
    if (!credentials.password_value.empty()) {
      return false;
    }
  }
  return true;
}

void BindFakePasswordAutofillAgent(content::RenderFrameHost* rfh,
                                   FakePasswordAutofillAgent& agent) {
  rfh->GetRemoteAssociatedInterfaces()->OverrideBinderForTesting(
      autofill::mojom::PasswordAutofillAgent::Name_,
      base::BindRepeating(&FakePasswordAutofillAgent::BindPendingReceiver,
                          base::Unretained(&agent)));
}

}  // namespace

class ContentPasswordManagerDriverTest
    : public content::RenderViewHostTestHarness,
      public testing::WithParamInterface<bool> {
 public:
  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    ON_CALL(password_manager_client_, GetCurrentLogManager())
        .WillByDefault(Return(&log_manager_));
    ON_CALL(password_manager_client_, IsFillingEnabled)
        .WillByDefault(Return(true));
    ON_CALL(password_manager_client_, GetLastCommittedOrigin())
        .WillByDefault([this] { return main_rfh()->GetLastCommittedOrigin(); });

    BindFakePasswordAutofillAgent(web_contents()->GetPrimaryMainFrame(),
                                  fake_agent_);
    web_contents()
        ->GetPrimaryMainFrame()
        ->GetRemoteAssociatedInterfaces()
        ->OverrideBinderForTesting(
            autofill::mojom::PasswordGenerationAgent::Name_,
            base::BindRepeating(
                &FakePasswordGenerationAgent::BindPendingReceiver,
                base::Unretained(&fake_generation_agent_)));
  }

  bool WasLoggingActivationMessageSent(bool* activation_flag) {
    base::RunLoop().RunUntilIdle();
    if (!fake_agent_.called_set_logging_state()) {
      return false;
    }

    if (activation_flag) {
      *activation_flag = fake_agent_.logging_state_active();
    }
    fake_agent_.reset_data();
    return true;
  }

  // Appends a child iframe to `parent_rfh`, commits a navigation to `url` in
  // it, and routes its `PasswordAutofillAgent` requests to `agent`.
  content::RenderFrameHost* AppendChildFrame(
      content::RenderFrameHost* parent_rfh,
      const GURL& url,
      FakePasswordAutofillAgent& agent,
      bool credentialless = false) {
    content::RenderFrameHostTester* tester =
        content::RenderFrameHostTester::For(parent_rfh);
    content::RenderFrameHost* child_rfh =
        credentialless ? tester->AppendCredentiallessChild("credentialless")
                       : tester->AppendChild("subframe");
    auto navigation =
        content::NavigationSimulator::CreateRendererInitiated(url, child_rfh);
    navigation->Commit();
    child_rfh = navigation->GetFinalRenderFrameHost();
    BindFakePasswordAutofillAgent(child_rfh, agent);
    return child_rfh;
  }

  // Navigates to `https://a.test/`, creates a driver bound to `agent`, and
  // navigates cross-site to `https://b.test/` so the returned RFH enters
  // BFCache and becomes inactive.
  std::pair<content::RenderFrameHostWrapper,
            std::unique_ptr<ContentPasswordManagerDriver>>
  CreateBackForwardCachedDriver(FakePasswordAutofillAgent& agent) {
    NavigateAndCommit(GURL("https://a.test/"));
    content::RenderFrameHostWrapper old_rfh(main_rfh());
    BindFakePasswordAutofillAgent(old_rfh.get(), agent);
    auto driver = std::make_unique<ContentPasswordManagerDriver>(
        old_rfh.get(), &password_manager_client_);

    NavigateAndCommit(GURL("https://b.test/"));
    EXPECT_TRUE(old_rfh);
    EXPECT_EQ(old_rfh->GetLifecycleState(),
              content::RenderFrameHost::LifecycleState::kInBackForwardCache);
    EXPECT_FALSE(old_rfh->IsActive());
    return {std::move(old_rfh), std::move(driver)};
  }

 protected:
  NiceMock<MockLogManager> log_manager_;
  NiceMock<MockPasswordManagerClient> password_manager_client_;
  FakePasswordAutofillAgent fake_agent_;
  FakePasswordGenerationAgent fake_generation_agent_;
};

class ContentPasswordManagerDriverBackForwardCacheTest
    : public ContentPasswordManagerDriverTest {
 public:
  ContentPasswordManagerDriverBackForwardCacheTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        content::GetDefaultEnabledBackForwardCacheFeaturesForTesting(),
        content::GetDefaultDisabledBackForwardCacheFeaturesForTesting());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class ContentPasswordManagerDriverKillSwitchDisabledTest
    : public ContentPasswordManagerDriverTest {
 public:
  ContentPasswordManagerDriverKillSwitchDisabledTest() {
    scoped_feature_list_.InitAndDisableFeature(
        features::kPasswordCheckFillingEnabledBeforeFill);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_P(ContentPasswordManagerDriverTest, SendLoggingStateInCtor) {
  const bool should_allow_logging = GetParam();
  EXPECT_CALL(log_manager_, IsLoggingActive())
      .WillRepeatedly(Return(should_allow_logging));
  std::unique_ptr<ContentPasswordManagerDriver> driver(
      new ContentPasswordManagerDriver(main_rfh(), &password_manager_client_));

  if (should_allow_logging) {
    bool logging_activated = false;
    EXPECT_TRUE(WasLoggingActivationMessageSent(&logging_activated));
    EXPECT_TRUE(logging_activated);
  } else {
    bool logging_activated = true;
    EXPECT_TRUE(WasLoggingActivationMessageSent(&logging_activated));
    EXPECT_FALSE(logging_activated);
  }
}

TEST_P(ContentPasswordManagerDriverTest, SendLoggingStateAfterLogManagerReady) {
  const bool should_allow_logging = GetParam();
  EXPECT_CALL(password_manager_client_, GetCurrentLogManager())
      .WillOnce(Return(nullptr));
  std::unique_ptr<ContentPasswordManagerDriver> driver(
      new ContentPasswordManagerDriver(main_rfh(), &password_manager_client_));
  // Because log manager is not ready yet, should have no logging state sent.
  EXPECT_FALSE(WasLoggingActivationMessageSent(nullptr));

  // Log manager is ready, send logging state actually.
  EXPECT_CALL(password_manager_client_, GetCurrentLogManager())
      .WillOnce(Return(&log_manager_));
  EXPECT_CALL(log_manager_, IsLoggingActive())
      .WillRepeatedly(Return(should_allow_logging));
  driver->SendLoggingAvailability();
  bool logging_activated = false;
  EXPECT_TRUE(WasLoggingActivationMessageSent(&logging_activated));
  EXPECT_EQ(should_allow_logging, logging_activated);
}

TEST_F(ContentPasswordManagerDriverTest, ClearPasswordsOnAutofill) {
  std::unique_ptr<ContentPasswordManagerDriver> driver(
      new ContentPasswordManagerDriver(main_rfh(), &password_manager_client_));

  PasswordFormFillData fill_data = GetTestPasswordFormFillData();
  fill_data.wait_for_username = true;
  EXPECT_CALL(fake_agent_,
              ApplyFillDataOnParsingCompletion(WerePasswordsCleared()));
  driver->PropagateFillDataOnParsingCompletion(fill_data);
  base::RunLoop().RunUntilIdle();
}

TEST_F(ContentPasswordManagerDriverTest,
       PropagateFillDataFiltersGroupedCredentialsForRenderer) {
  ContentPasswordManagerDriver driver(main_rfh(), &password_manager_client_);

  auto propagate_and_receive =
      [&](const PasswordFormFillData& fill_data) -> PasswordFormFillData {
    base::test::TestFuture<PasswordFormFillData> future;
    EXPECT_CALL(fake_agent_, ApplyFillDataOnParsingCompletion)
        .WillOnce(base::test::InvokeFuture(future));
    driver.PropagateFillDataOnParsingCompletion(fill_data);
    return future.Take();
  };

  auto make_base_fill_data = []() {
    PasswordFormFillData fill_data;
    fill_data.form_renderer_id = autofill::FormRendererId(42);
    fill_data.url = GURL("https://site.example/login");
    fill_data.username_element_renderer_id = autofill::FieldRendererId(10);
    fill_data.password_element_renderer_id = autofill::FieldRendererId(20);
    fill_data.wait_for_username = false;
    return fill_data;
  };

  auto make_grouped_login = [](std::u16string username, std::string realm) {
    autofill::PasswordAndMetadata login;
    login.username_value = std::move(username);
    login.password_value = u"grouped_password";
    login.realm = std::move(realm);
    login.is_grouped_affiliation = true;
    return login;
  };

  // Case 1: Only grouped credentials exist. Even with
  // `wait_for_username` == false, the renderer receives empty credentials,
  // `wait_for_username` == true, and `has_omitted_credentials` == true while
  // preserving form/field renderer IDs.
  {
    PasswordFormFillData fill_data = make_base_fill_data();
    fill_data.preferred_login =
        make_grouped_login(u"grouped_user", "https://grouped.example/");
    fill_data.additional_logins.push_back(make_grouped_login(
        u"grouped_user_2", "https://grouped-other.example/"));

    PasswordFormFillData received_fill_data = propagate_and_receive(fill_data);

    EXPECT_EQ(received_fill_data.preferred_login,
              autofill::PasswordAndMetadata());
    EXPECT_TRUE(received_fill_data.additional_logins.empty());
    EXPECT_TRUE(received_fill_data.wait_for_username);
    EXPECT_TRUE(received_fill_data.has_omitted_credentials);
    EXPECT_EQ(received_fill_data.form_renderer_id,
              autofill::FormRendererId(42));
    EXPECT_EQ(received_fill_data.username_element_renderer_id,
              autofill::FieldRendererId(10));
    EXPECT_EQ(received_fill_data.password_element_renderer_id,
              autofill::FieldRendererId(20));
  }

  // Case 2: Exact preferred login with PSL and grouped additional logins. Only
  // the grouped additional login is omitted before crossing Mojo IPC.
  {
    PasswordFormFillData fill_data = make_base_fill_data();
    fill_data.preferred_login.username_value = u"local_user@example.com";
    fill_data.preferred_login.password_value = u"local_password";

    autofill::PasswordAndMetadata psl_login;
    psl_login.username_value = u"psl_user@example.com";
    psl_login.password_value = u"psl_password";
    psl_login.realm = "https://sub.site.example/";
    fill_data.additional_logins.push_back(std::move(psl_login));
    fill_data.additional_logins.push_back(
        make_grouped_login(u"grouped_user", "https://grouped.example/"));

    PasswordFormFillData received_fill_data = propagate_and_receive(fill_data);

    EXPECT_FALSE(received_fill_data.wait_for_username);
    EXPECT_TRUE(received_fill_data.has_omitted_credentials);
    EXPECT_EQ(received_fill_data.preferred_login.username_value,
              u"local_user@example.com");
    EXPECT_EQ(received_fill_data.preferred_login.password_value,
              u"local_password");
    ASSERT_EQ(received_fill_data.additional_logins.size(), 1u);
    EXPECT_EQ(received_fill_data.additional_logins[0].username_value,
              u"psl_user@example.com");
    EXPECT_EQ(received_fill_data.additional_logins[0].realm,
              "https://sub.site.example/");
    EXPECT_TRUE(received_fill_data.additional_logins[0].password_value.empty());
    EXPECT_FALSE(
        received_fill_data.additional_logins[0].is_grouped_affiliation);
  }
}

TEST_F(ContentPasswordManagerDriverTest,
       GeneratedPasswordIsSerializedToRenderer) {
  ContentPasswordManagerDriver driver(main_rfh(), &password_manager_client_);
  const PasswordString password(u"generated_password");
  base::test::TestFuture<void> password_accepted;

  EXPECT_CALL(fake_generation_agent_,
              GeneratedPasswordAccepted(std::u16string(u"generated_password")))
      .WillOnce([&password_accepted](const std::u16string&) {
        password_accepted.SetValue();
      });
  driver.GeneratedPasswordAccepted(password);
  ASSERT_TRUE(password_accepted.Wait());

  EXPECT_EQ(password, u"generated_password");
}

TEST_F(ContentPasswordManagerDriverTest,
       ChangePasswordFormPasswordsAreSerializedToRenderer) {
  const GURL url("https://example.com");
  NavigateAndCommit(url);
  ContentPasswordManagerDriver driver(main_rfh(), &password_manager_client_);
  const PasswordString old_password(u"old_password");
  const PasswordString new_password(u"new_password");
  const autofill::FieldRendererId old_password_id(1);
  const autofill::FieldRendererId new_password_id(2);
  const autofill::FieldRendererId confirmation_id(3);
  base::HistogramTester histogram_tester;
  base::test::TestFuture<const std::optional<autofill::FormData>&> future;

  EXPECT_CALL(password_manager_client_,
              IsFillingEnabled(url::Origin::Create(url)))
      .WillOnce(Return(true));
  EXPECT_CALL(fake_agent_, FillChangePasswordForm(
                               old_password_id, new_password_id,
                               confirmation_id, std::u16string(u"old_password"),
                               std::u16string(u"new_password"), _))
      .WillOnce(base::test::RunOnceCallback<5>(std::nullopt));
  driver.FillChangePasswordForm(old_password_id, new_password_id,
                                confirmation_id, old_password, new_password,
                                future.GetCallback());

  EXPECT_FALSE(future.Get());
  EXPECT_EQ(old_password, u"old_password");
  EXPECT_EQ(new_password, u"new_password");
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.DriverFillCheckResult.FillChangePasswordForm",
      ContentPasswordManagerDriver::DriverFillCheckResult::kAllowed, 1);
}

TEST_F(ContentPasswordManagerDriverTest,
       FillSuggestionPasswordIsSerializedToRenderer) {
  NavigateAndCommit(GURL("https://example.com"));
  ContentPasswordManagerDriver driver(main_rfh(), &password_manager_client_);
  const PasswordString password(u"secret_password");
  base::test::TestFuture<bool> suggestion_filled;

  EXPECT_CALL(fake_agent_,
              FillPasswordSuggestion(std::u16string(u"username"),
                                     std::u16string(u"secret_password"), _))
      .WillOnce(base::test::RunOnceCallback<2>(true));
  driver.FillSuggestion(u"username", password, suggestion_filled.GetCallback());
  EXPECT_TRUE(suggestion_filled.Get());
}

TEST_F(ContentPasswordManagerDriverTest,
       FillSuggestionByIdPasswordIsSerializedToRenderer) {
  NavigateAndCommit(GURL("https://example.com"));
  ContentPasswordManagerDriver driver(main_rfh(), &password_manager_client_);
  const PasswordString password(u"secret_password");
  const autofill::FieldRendererId username_id(1);
  const autofill::FieldRendererId password_id(2);
  base::test::TestFuture<void> suggestion_filled;

  EXPECT_CALL(
      fake_agent_,
      FillPasswordSuggestionById(
          username_id, password_id, std::u16string(u"username"),
          std::u16string(u"secret_password"),
          autofill::AutofillSuggestionTriggerSource::kManualFallbackPasswords))
      .WillOnce([&suggestion_filled] { suggestion_filled.SetValue(); });
  driver.FillSuggestionById(
      username_id, password_id, u"username", password,
      autofill::AutofillSuggestionTriggerSource::kManualFallbackPasswords);
  ASSERT_TRUE(suggestion_filled.Wait());
}

TEST_F(ContentPasswordManagerDriverTest,
       ChangePasswordFormNotSerializedWhenFillingDisabled) {
  const GURL url("https://example.com");
  NavigateAndCommit(url);
  ContentPasswordManagerDriver driver(main_rfh(), &password_manager_client_);
  const PasswordString old_password(u"old_password");
  const PasswordString new_password(u"new_password");
  base::HistogramTester histogram_tester;
  base::test::TestFuture<const std::optional<autofill::FormData>&> future;

  EXPECT_CALL(password_manager_client_,
              IsFillingEnabled(url::Origin::Create(url)))
      .WillOnce(Return(false));
  EXPECT_CALL(fake_agent_, FillChangePasswordForm).Times(0);

  driver.FillChangePasswordForm(autofill::FieldRendererId(1),
                                autofill::FieldRendererId(2),
                                autofill::FieldRendererId(3), old_password,
                                new_password, future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(future.Get());
  // Flush Mojo so that a message sent in error would reach the fake agent.
  fake_agent_.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.DriverFillCheckResult.FillChangePasswordForm",
      ContentPasswordManagerDriver::DriverFillCheckResult::kTargetFrameDisabled,
      1);
}

TEST_F(ContentPasswordManagerDriverTest,
       ChangePasswordFormSerializedInSubframeWhenBothFramesFillingEnabled) {
  const GURL main_url("https://example.com");
  const GURL subframe_url("https://accounts.example.com");
  NavigateAndCommit(main_url);

  FakePasswordAutofillAgent child_fake_agent;
  content::RenderFrameHost* child_rfh =
      AppendChildFrame(main_rfh(), subframe_url, child_fake_agent);

  ContentPasswordManagerDriver driver(child_rfh, &password_manager_client_);
  base::HistogramTester histogram_tester;
  EXPECT_CALL(password_manager_client_,
              IsFillingEnabled(url::Origin::Create(subframe_url)))
      .WillOnce(Return(true));
  EXPECT_CALL(password_manager_client_,
              IsFillingEnabled(url::Origin::Create(main_url)))
      .WillOnce(Return(true));
  EXPECT_CALL(child_fake_agent,
              FillChangePasswordForm(
                  autofill::FieldRendererId(1), autofill::FieldRendererId(2),
                  autofill::FieldRendererId(3), std::u16string(u"old_password"),
                  std::u16string(u"new_password"), _))
      .WillOnce(base::test::RunOnceCallback<5>(std::nullopt));

  base::test::TestFuture<const std::optional<autofill::FormData>&> future;
  driver.FillChangePasswordForm(
      autofill::FieldRendererId(1), autofill::FieldRendererId(2),
      autofill::FieldRendererId(3), PasswordString(u"old_password"),
      PasswordString(u"new_password"), future.GetCallback());

  EXPECT_FALSE(future.Get());
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.DriverFillCheckResult.FillChangePasswordForm",
      ContentPasswordManagerDriver::DriverFillCheckResult::kAllowed, 1);
}

TEST_F(ContentPasswordManagerDriverTest,
       ChangePasswordFormNotSerializedInSubframeWhenMainFrameFillingDisabled) {
  const GURL main_url("https://example.com");
  const GURL subframe_url("https://accounts.example.com");
  NavigateAndCommit(main_url);

  FakePasswordAutofillAgent child_fake_agent;
  content::RenderFrameHost* child_rfh =
      AppendChildFrame(main_rfh(), subframe_url, child_fake_agent);

  ContentPasswordManagerDriver driver(child_rfh, &password_manager_client_);
  base::HistogramTester histogram_tester;
  EXPECT_CALL(password_manager_client_,
              IsFillingEnabled(url::Origin::Create(subframe_url)))
      .WillOnce(Return(true));
  EXPECT_CALL(password_manager_client_,
              IsFillingEnabled(url::Origin::Create(main_url)))
      .WillOnce(Return(false));
  EXPECT_CALL(child_fake_agent, FillChangePasswordForm).Times(0);

  base::test::TestFuture<const std::optional<autofill::FormData>&> future;
  driver.FillChangePasswordForm(
      autofill::FieldRendererId(1), autofill::FieldRendererId(2),
      autofill::FieldRendererId(3), PasswordString(u"old_password"),
      PasswordString(u"new_password"), future.GetCallback());

  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(future.Get());
  // Flush Mojo so that a message sent in error would reach the fake agent.
  child_fake_agent.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.DriverFillCheckResult.FillChangePasswordForm",
      ContentPasswordManagerDriver::DriverFillCheckResult::kMainFrameDisabled,
      1);
}

TEST_F(
    ContentPasswordManagerDriverTest,
    ChangePasswordFormNotSerializedWhenIntermediateCrossOriginAncestorDisabled) {
  const GURL main_url("https://a.test");
  const GURL middle_url("https://b.test");
  const GURL leaf_url("https://c.test");
  NavigateAndCommit(main_url);

  FakePasswordAutofillAgent middle_fake_agent;
  content::RenderFrameHost* middle_rfh =
      AppendChildFrame(main_rfh(), middle_url, middle_fake_agent);
  FakePasswordAutofillAgent leaf_fake_agent;
  content::RenderFrameHost* leaf_rfh =
      AppendChildFrame(middle_rfh, leaf_url, leaf_fake_agent);

  ContentPasswordManagerDriver driver(leaf_rfh, &password_manager_client_);
  base::HistogramTester histogram_tester;
  EXPECT_CALL(password_manager_client_,
              IsFillingEnabled(url::Origin::Create(leaf_url)))
      .WillOnce(Return(true));
  EXPECT_CALL(password_manager_client_,
              IsFillingEnabled(url::Origin::Create(main_url)))
      .WillOnce(Return(true));
  EXPECT_CALL(password_manager_client_,
              IsFillingEnabled(url::Origin::Create(middle_url)))
      .WillOnce(Return(false));
  EXPECT_CALL(leaf_fake_agent, FillChangePasswordForm).Times(0);

  base::test::TestFuture<const std::optional<autofill::FormData>&> future;
  driver.FillChangePasswordForm(
      autofill::FieldRendererId(1), autofill::FieldRendererId(2),
      autofill::FieldRendererId(3), PasswordString(u"old_password"),
      PasswordString(u"new_password"), future.GetCallback());

  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(future.Get());
  leaf_fake_agent.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.DriverFillCheckResult.FillChangePasswordForm",
      ContentPasswordManagerDriver::DriverFillCheckResult::
          kIntermediateAncestorDisabled,
      1);
}

TEST_F(
    ContentPasswordManagerDriverTest,
    ChangePasswordFormNotSerializedWhenSameOriginLeafHasDisabledCrossOriginParent) {
  const GURL main_url("https://a.test");
  const GURL middle_url("https://b.test");
  const GURL leaf_url("https://a.test/change");
  NavigateAndCommit(main_url);

  FakePasswordAutofillAgent middle_fake_agent;
  content::RenderFrameHost* middle_rfh =
      AppendChildFrame(main_rfh(), middle_url, middle_fake_agent);
  FakePasswordAutofillAgent leaf_fake_agent;
  content::RenderFrameHost* leaf_rfh =
      AppendChildFrame(middle_rfh, leaf_url, leaf_fake_agent);

  ContentPasswordManagerDriver driver(leaf_rfh, &password_manager_client_);
  base::HistogramTester histogram_tester;
  EXPECT_CALL(password_manager_client_,
              IsFillingEnabled(url::Origin::Create(leaf_url)))
      .WillOnce(Return(true));
  EXPECT_CALL(password_manager_client_,
              IsFillingEnabled(url::Origin::Create(middle_url)))
      .WillOnce(Return(false));
  EXPECT_CALL(leaf_fake_agent, FillChangePasswordForm).Times(0);

  base::test::TestFuture<const std::optional<autofill::FormData>&> future;
  driver.FillChangePasswordForm(
      autofill::FieldRendererId(1), autofill::FieldRendererId(2),
      autofill::FieldRendererId(3), PasswordString(u"old_password"),
      PasswordString(u"new_password"), future.GetCallback());

  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(future.Get());
  leaf_fake_agent.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.DriverFillCheckResult.FillChangePasswordForm",
      ContentPasswordManagerDriver::DriverFillCheckResult::
          kIntermediateAncestorDisabled,
      1);
}

TEST_F(ContentPasswordManagerDriverTest,
       ChangePasswordFormSerializedWhenAllCrossOriginAncestorsEnabled) {
  const GURL main_url("https://a.test");
  const GURL middle_url("https://b.test");
  const GURL leaf_url("https://c.test");
  NavigateAndCommit(main_url);

  FakePasswordAutofillAgent middle_fake_agent;
  content::RenderFrameHost* middle_rfh =
      AppendChildFrame(main_rfh(), middle_url, middle_fake_agent);
  FakePasswordAutofillAgent leaf_fake_agent;
  content::RenderFrameHost* leaf_rfh =
      AppendChildFrame(middle_rfh, leaf_url, leaf_fake_agent);

  ContentPasswordManagerDriver driver(leaf_rfh, &password_manager_client_);
  base::HistogramTester histogram_tester;
  EXPECT_CALL(password_manager_client_,
              IsFillingEnabled(url::Origin::Create(leaf_url)))
      .WillOnce(Return(true));
  EXPECT_CALL(password_manager_client_,
              IsFillingEnabled(url::Origin::Create(main_url)))
      .WillOnce(Return(true));
  EXPECT_CALL(password_manager_client_,
              IsFillingEnabled(url::Origin::Create(middle_url)))
      .WillOnce(Return(true));
  EXPECT_CALL(leaf_fake_agent,
              FillChangePasswordForm(
                  autofill::FieldRendererId(1), autofill::FieldRendererId(2),
                  autofill::FieldRendererId(3), std::u16string(u"old_password"),
                  std::u16string(u"new_password"), _))
      .WillOnce(base::test::RunOnceCallback<5>(std::nullopt));

  base::test::TestFuture<const std::optional<autofill::FormData>&> future;
  driver.FillChangePasswordForm(
      autofill::FieldRendererId(1), autofill::FieldRendererId(2),
      autofill::FieldRendererId(3), PasswordString(u"old_password"),
      PasswordString(u"new_password"), future.GetCallback());

  EXPECT_FALSE(future.Get());
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.DriverFillCheckResult.FillChangePasswordForm",
      ContentPasswordManagerDriver::DriverFillCheckResult::kAllowed, 1);
}

TEST_F(ContentPasswordManagerDriverBackForwardCacheTest,
       ChangePasswordFormNotSerializedWhenFrameInactive) {
  FakePasswordAutofillAgent old_fake_agent;
  auto [old_rfh, driver] = CreateBackForwardCachedDriver(old_fake_agent);
  ASSERT_TRUE(old_rfh);
  ASSERT_FALSE(old_rfh->IsActive());

  base::HistogramTester histogram_tester;
  base::test::TestFuture<const std::optional<autofill::FormData>&> future;
  EXPECT_CALL(password_manager_client_, IsFillingEnabled).Times(0);
  EXPECT_CALL(old_fake_agent, FillChangePasswordForm).Times(0);

  driver->FillChangePasswordForm(
      autofill::FieldRendererId(1), autofill::FieldRendererId(2),
      autofill::FieldRendererId(3), PasswordString(u"old_password"),
      PasswordString(u"new_password"), future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(future.Get());
  // Flush Mojo so that a message sent in error would reach the fake agent.
  old_fake_agent.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.DriverFillCheckResult.FillChangePasswordForm",
      ContentPasswordManagerDriver::DriverFillCheckResult::kFrameInactive, 1);
}

TEST_F(ContentPasswordManagerDriverTest,
       ChangePasswordFormNotSerializedWhenFramePendingCommit) {
  NavigateAndCommit(GURL("https://a.test/"));
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://b.test/"), web_contents());
  navigation->ReadyToCommit();
  content::RenderFrameHost* pending_rfh = navigation->GetFinalRenderFrameHost();
  ASSERT_EQ(pending_rfh->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kPendingCommit);
  ASSERT_FALSE(pending_rfh->IsActive());

  FakePasswordAutofillAgent pending_fake_agent;
  BindFakePasswordAutofillAgent(pending_rfh, pending_fake_agent);
  ContentPasswordManagerDriver driver(pending_rfh, &password_manager_client_);

  base::HistogramTester histogram_tester;
  base::test::TestFuture<const std::optional<autofill::FormData>&> future;
  EXPECT_CALL(password_manager_client_, IsFillingEnabled).Times(0);
  EXPECT_CALL(pending_fake_agent, FillChangePasswordForm).Times(0);

  driver.FillChangePasswordForm(
      autofill::FieldRendererId(1), autofill::FieldRendererId(2),
      autofill::FieldRendererId(3), PasswordString(u"old_password"),
      PasswordString(u"new_password"), future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(future.Get());
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.DriverFillCheckResult.FillChangePasswordForm",
      ContentPasswordManagerDriver::DriverFillCheckResult::kFrameInactive, 1);
}

// The driver has no bound agent for frames that
// `IsRenderFrameHostSupported()` rejects, such as credentialless iframes. The
// callback must still run so that callers do not wait for a reply forever.
TEST_F(ContentPasswordManagerDriverTest,
       ChangePasswordFormCallbackRunsForUnsupportedFrame) {
  NavigateAndCommit(GURL("https://example.com"));
  FakePasswordAutofillAgent credentialless_fake_agent;
  content::RenderFrameHost* credentialless_rfh =
      AppendChildFrame(main_rfh(), GURL("https://example.com/credentialless"),
                       credentialless_fake_agent, /*credentialless=*/true);
  ContentPasswordManagerDriver driver(credentialless_rfh,
                                      &password_manager_client_);
  ASSERT_FALSE(driver.IsRenderFrameHostSupported());

  base::HistogramTester histogram_tester;
  base::test::TestFuture<const std::optional<autofill::FormData>&> future;
  EXPECT_CALL(password_manager_client_, IsFillingEnabled).Times(0);
  EXPECT_CALL(credentialless_fake_agent, FillChangePasswordForm).Times(0);

  driver.FillChangePasswordForm(
      autofill::FieldRendererId(1), autofill::FieldRendererId(2),
      autofill::FieldRendererId(3), PasswordString(u"old_password"),
      PasswordString(u"new_password"), future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(future.Get());
  // Flush Mojo so that a message sent in error would reach the fake agent.
  credentialless_fake_agent.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.DriverFillCheckResult.FillChangePasswordForm",
      ContentPasswordManagerDriver::DriverFillCheckResult::kAgentUnavailable,
      1);
}

TEST_F(ContentPasswordManagerDriverTest,
       ChangePasswordFormCallbackRunsWhenAgentDisconnected) {
  NavigateAndCommit(GURL("https://example.com"));
  ContentPasswordManagerDriver driver(main_rfh(), &password_manager_client_);
  ASSERT_TRUE(base::test::RunUntil([&] { return fake_agent_.is_bound(); }));
  fake_agent_.ResetReceiverForTesting();
  // Wait for `driver`'s `PasswordAutofillAgent` remote to observe the
  // disconnect before triggering `FillChangePasswordForm()`.
  base::test::TestFuture<bool> disconnect_observed;
  driver.CheckViewAreaVisible(autofill::FieldRendererId(1),
                              mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                                  disconnect_observed.GetCallback(), false));
  ASSERT_FALSE(disconnect_observed.Get());

  base::HistogramTester histogram_tester;
  base::test::TestFuture<const std::optional<autofill::FormData>&> future;
  EXPECT_CALL(password_manager_client_, IsFillingEnabled).Times(0);
  EXPECT_CALL(fake_agent_, FillChangePasswordForm).Times(0);

  driver.FillChangePasswordForm(
      autofill::FieldRendererId(1), autofill::FieldRendererId(2),
      autofill::FieldRendererId(3), PasswordString(u"old_password"),
      PasswordString(u"new_password"), future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(future.Get());
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.DriverFillCheckResult.FillChangePasswordForm",
      ContentPasswordManagerDriver::DriverFillCheckResult::kAgentUnavailable,
      1);
}

TEST_F(ContentPasswordManagerDriverKillSwitchDisabledTest,
       ChangePasswordFormSerializedWhenKillSwitchDisabled) {
  const GURL url("https://example.com");
  NavigateAndCommit(url);
  ContentPasswordManagerDriver driver(main_rfh(), &password_manager_client_);
  const PasswordString old_password(u"old_password");
  const PasswordString new_password(u"new_password");
  base::HistogramTester histogram_tester;
  base::test::TestFuture<const std::optional<autofill::FormData>&> future;

  EXPECT_CALL(password_manager_client_, IsFillingEnabled).Times(0);
  EXPECT_CALL(fake_agent_,
              FillChangePasswordForm(
                  autofill::FieldRendererId(1), autofill::FieldRendererId(2),
                  autofill::FieldRendererId(3), std::u16string(u"old_password"),
                  std::u16string(u"new_password"), _))
      .WillOnce(base::test::RunOnceCallback<5>(std::nullopt));

  driver.FillChangePasswordForm(autofill::FieldRendererId(1),
                                autofill::FieldRendererId(2),
                                autofill::FieldRendererId(3), old_password,
                                new_password, future.GetCallback());
  EXPECT_FALSE(future.Get());
  histogram_tester.ExpectTotalCount(
      "PasswordManager.DriverFillCheckResult.FillChangePasswordForm", 0);
}

// Running the callback for an unsupported frame does not depend on the kill
// switch: with it disabled the driver still reports `std::nullopt` instead of
// dropping the callback, and never consults `IsFillingEnabled()`.
TEST_F(ContentPasswordManagerDriverKillSwitchDisabledTest,
       ChangePasswordFormCallbackRunsForUnsupportedFrame) {
  NavigateAndCommit(GURL("https://example.com"));
  FakePasswordAutofillAgent credentialless_fake_agent;
  content::RenderFrameHost* credentialless_rfh =
      AppendChildFrame(main_rfh(), GURL("https://example.com/credentialless"),
                       credentialless_fake_agent, /*credentialless=*/true);
  ContentPasswordManagerDriver driver(credentialless_rfh,
                                      &password_manager_client_);
  ASSERT_FALSE(driver.IsRenderFrameHostSupported());

  base::HistogramTester histogram_tester;
  base::test::TestFuture<const std::optional<autofill::FormData>&> future;
  EXPECT_CALL(password_manager_client_, IsFillingEnabled).Times(0);
  EXPECT_CALL(credentialless_fake_agent, FillChangePasswordForm).Times(0);

  driver.FillChangePasswordForm(
      autofill::FieldRendererId(1), autofill::FieldRendererId(2),
      autofill::FieldRendererId(3), PasswordString(u"old_password"),
      PasswordString(u"new_password"), future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(future.Get());
  // Flush Mojo so that a message sent in error would reach the fake agent.
  credentialless_fake_agent.FlushForTesting();
  histogram_tester.ExpectTotalCount(
      "PasswordManager.DriverFillCheckResult.FillChangePasswordForm", 0);
}

TEST_F(ContentPasswordManagerDriverTest, FillFieldNotSentWhenFillingDisabled) {
  const GURL url("https://example.com");
  NavigateAndCommit(url);
  ContentPasswordManagerDriver driver(main_rfh(), &password_manager_client_);
  base::HistogramTester histogram_tester;
  base::test::TestFuture<bool> future;

  EXPECT_CALL(password_manager_client_,
              IsFillingEnabled(url::Origin::Create(url)))
      .WillOnce(Return(false));
  EXPECT_CALL(fake_agent_, FillField).Times(0);

  driver.FillField(autofill::FieldRendererId(1), u"secret",
                   autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                   autofill::IsSensitiveValue(true), future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(future.Get());
  fake_agent_.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.DriverFillCheckResult.FillField",
      ContentPasswordManagerDriver::DriverFillCheckResult::kTargetFrameDisabled,
      1);
}

TEST_F(ContentPasswordManagerDriverBackForwardCacheTest,
       FillFieldNotSentWhenFrameInactive) {
  FakePasswordAutofillAgent old_fake_agent;
  auto [old_rfh, driver] = CreateBackForwardCachedDriver(old_fake_agent);
  ASSERT_TRUE(old_rfh);
  ASSERT_FALSE(old_rfh->IsActive());

  base::HistogramTester histogram_tester;
  base::test::TestFuture<bool> future;
  EXPECT_CALL(password_manager_client_, IsFillingEnabled).Times(0);
  EXPECT_CALL(old_fake_agent, FillField).Times(0);

  driver->FillField(autofill::FieldRendererId(1), u"secret",
                    autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                    autofill::IsSensitiveValue(true), future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(future.Get());
  old_fake_agent.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.DriverFillCheckResult.FillField",
      ContentPasswordManagerDriver::DriverFillCheckResult::kFrameInactive, 1);
}

TEST_F(ContentPasswordManagerDriverTest, FillFieldSentWhenFillingEnabled) {
  const GURL url("https://example.com");
  NavigateAndCommit(url);
  ContentPasswordManagerDriver driver(main_rfh(), &password_manager_client_);
  base::HistogramTester histogram_tester;
  base::test::TestFuture<bool> future;

  EXPECT_CALL(password_manager_client_,
              IsFillingEnabled(url::Origin::Create(url)))
      .WillOnce(Return(true));
  EXPECT_CALL(
      fake_agent_,
      FillField(autofill::FieldRendererId(1), std::u16string(u"secret"),
                static_cast<autofill::FieldPropertiesMask>(
                    autofill::FieldPropertiesFlags::kAutofilledActorLogin),
                /*is_sensitive=*/true, _))
      .WillOnce(base::test::RunOnceCallback<4>(true));

  driver.FillField(autofill::FieldRendererId(1), u"secret",
                   autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                   autofill::IsSensitiveValue(true), future.GetCallback());
  EXPECT_TRUE(future.Get());
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.DriverFillCheckResult.FillField",
      ContentPasswordManagerDriver::DriverFillCheckResult::kAllowed, 1);
}

TEST_F(ContentPasswordManagerDriverTest,
       FillFieldNotSentInSubframeWhenMainFrameFillingDisabled) {
  const GURL main_url("https://example.com");
  const GURL subframe_url("https://accounts.example.com");
  NavigateAndCommit(main_url);

  FakePasswordAutofillAgent child_fake_agent;
  content::RenderFrameHost* child_rfh =
      AppendChildFrame(main_rfh(), subframe_url, child_fake_agent);

  ContentPasswordManagerDriver driver(child_rfh, &password_manager_client_);
  base::HistogramTester histogram_tester;
  EXPECT_CALL(password_manager_client_,
              IsFillingEnabled(url::Origin::Create(subframe_url)))
      .WillOnce(Return(true));
  EXPECT_CALL(password_manager_client_,
              IsFillingEnabled(url::Origin::Create(main_url)))
      .WillOnce(Return(false));
  EXPECT_CALL(child_fake_agent, FillField).Times(0);

  base::test::TestFuture<bool> future;
  driver.FillField(autofill::FieldRendererId(1), u"secret",
                   autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                   autofill::IsSensitiveValue(true), future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(future.Get());
  child_fake_agent.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.DriverFillCheckResult.FillField",
      ContentPasswordManagerDriver::DriverFillCheckResult::kMainFrameDisabled,
      1);
}

// The driver has no bound agent for frames that
// `IsRenderFrameHostSupported()` rejects, such as credentialless iframes. The
// callback must still run so that callers do not wait for a reply forever.
TEST_F(ContentPasswordManagerDriverTest,
       FillFieldCallbackRunsForUnsupportedFrame) {
  NavigateAndCommit(GURL("https://example.com"));
  FakePasswordAutofillAgent credentialless_fake_agent;
  content::RenderFrameHost* credentialless_rfh =
      AppendChildFrame(main_rfh(), GURL("https://example.com/credentialless"),
                       credentialless_fake_agent, /*credentialless=*/true);
  ContentPasswordManagerDriver driver(credentialless_rfh,
                                      &password_manager_client_);
  ASSERT_FALSE(driver.IsRenderFrameHostSupported());

  base::HistogramTester histogram_tester;
  base::test::TestFuture<bool> future;
  EXPECT_CALL(password_manager_client_, IsFillingEnabled).Times(0);
  EXPECT_CALL(credentialless_fake_agent, FillField).Times(0);

  driver.FillField(autofill::FieldRendererId(1), u"secret",
                   autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                   autofill::IsSensitiveValue(true), future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(future.Get());
  credentialless_fake_agent.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.DriverFillCheckResult.FillField",
      ContentPasswordManagerDriver::DriverFillCheckResult::kAgentUnavailable,
      1);
}

TEST_F(ContentPasswordManagerDriverKillSwitchDisabledTest,
       FillFieldSentWhenKillSwitchDisabled) {
  NavigateAndCommit(GURL("https://example.com"));
  ContentPasswordManagerDriver driver(main_rfh(), &password_manager_client_);
  base::HistogramTester histogram_tester;
  base::test::TestFuture<bool> future;

  EXPECT_CALL(password_manager_client_, IsFillingEnabled).Times(0);
  EXPECT_CALL(
      fake_agent_,
      FillField(autofill::FieldRendererId(1), std::u16string(u"secret"),
                static_cast<autofill::FieldPropertiesMask>(
                    autofill::FieldPropertiesFlags::kAutofilledActorLogin),
                /*is_sensitive=*/true, _))
      .WillOnce(base::test::RunOnceCallback<4>(true));

  driver.FillField(autofill::FieldRendererId(1), u"secret",
                   autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                   autofill::IsSensitiveValue(true), future.GetCallback());
  EXPECT_TRUE(future.Get());
  histogram_tester.ExpectTotalCount(
      "PasswordManager.DriverFillCheckResult.FillField", 0);
}

// Running the callback for an unsupported frame does not depend on the kill
// switch: with it disabled the driver still reports failure instead of
// dropping the callback, and never consults `IsFillingEnabled()`.
TEST_F(ContentPasswordManagerDriverKillSwitchDisabledTest,
       FillFieldCallbackRunsForUnsupportedFrame) {
  NavigateAndCommit(GURL("https://example.com"));
  FakePasswordAutofillAgent credentialless_fake_agent;
  content::RenderFrameHost* credentialless_rfh =
      AppendChildFrame(main_rfh(), GURL("https://example.com/credentialless"),
                       credentialless_fake_agent, /*credentialless=*/true);
  ContentPasswordManagerDriver driver(credentialless_rfh,
                                      &password_manager_client_);
  ASSERT_FALSE(driver.IsRenderFrameHostSupported());

  base::HistogramTester histogram_tester;
  base::test::TestFuture<bool> future;
  EXPECT_CALL(password_manager_client_, IsFillingEnabled).Times(0);
  EXPECT_CALL(credentialless_fake_agent, FillField).Times(0);

  driver.FillField(autofill::FieldRendererId(1), u"secret",
                   autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                   autofill::IsSensitiveValue(true), future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(future.Get());
  credentialless_fake_agent.FlushForTesting();
  histogram_tester.ExpectTotalCount(
      "PasswordManager.DriverFillCheckResult.FillField", 0);
}

TEST_F(ContentPasswordManagerDriverTest, SetFrameAndFormMetaDataOfForm) {
  NavigateAndCommit(GURL("https://username:password@hostname/path?query#hash"));

  autofill::FormData form;
  autofill::FormFieldData field;
  field.set_name(u"field_name");
  form.set_fields({field});
  autofill::FormData form2 = GetFormWithFrameAndFormMetaData(main_rfh(), form);

  EXPECT_EQ(
      form2.host_frame(),
      autofill::LocalFrameToken(
          web_contents()->GetPrimaryMainFrame()->GetFrameToken().value()));
  EXPECT_EQ(form2.url(), GURL("https://hostname/path"));
  EXPECT_EQ(form2.full_url(), GURL("https://hostname/path?query#hash"));
  EXPECT_EQ(form2.main_frame_origin(),
            web_contents()->GetPrimaryMainFrame()->GetLastCommittedOrigin());
  EXPECT_EQ(form2.main_frame_origin(),
            url::Origin::CreateFromNormalizedTuple("https", "hostname", 443));
  ASSERT_EQ(form2.fields().size(), 1u);
  EXPECT_EQ(form2.fields()[0].host_form_signature(),
            autofill::CalculateFormSignature(form2));
  EXPECT_EQ(form2.fields()[0].host_form_structural_signature(),
            autofill::CalculateStructuralFormSignature(form2));
}

INSTANTIATE_TEST_SUITE_P(All,
                         ContentPasswordManagerDriverTest,
                         testing::Bool());

class ContentPasswordManagerDriverURLTest
    : public ContentPasswordManagerDriverTest {
 public:
  void SetUp() override {
    ContentPasswordManagerDriverTest::SetUp();
    ON_CALL(password_manager_client_, GetPasswordManager())
        .WillByDefault(Return(&password_manager_));
    driver_ = std::make_unique<ContentPasswordManagerDriver>(
        main_rfh(), &password_manager_client_);
    NavigateAndCommit(
        GURL("https://username:password@hostname/path?query#hash"));
  }

  void TearDown() override {
    driver_.reset();
    ContentPasswordManagerDriverTest::TearDown();
  }

  autofill::FormData ExpectedFormData() {
    autofill::FormData expected_form;
    expected_form.set_url(GURL("https://hostname/path"));
    expected_form.set_full_url(GURL("https://hostname/path?query#hash"));
    expected_form.set_main_frame_origin(
        url::Origin::CreateFromNormalizedTuple("https", "hostname", 443));
    expected_form.set_host_frame(autofill::LocalFrameToken(
        web_contents()->GetPrimaryMainFrame()->GetFrameToken().value()));
    return expected_form;
  }

  autofill::mojom::PasswordManagerDriver* driver() {
    return static_cast<autofill::mojom::PasswordManagerDriver*>(driver_.get());
  }

 protected:
  MockPasswordManager password_manager_{&password_manager_client_};
  std::unique_ptr<ContentPasswordManagerDriver> driver_;
};

TEST_F(ContentPasswordManagerDriverURLTest, PasswordFormsParsed) {
  autofill::FormData form;
  form.set_url(GURL("http://evil.com"));
  form.set_full_url(GURL("http://evil.com/path"));

  EXPECT_CALL(password_manager_,
              OnPasswordFormsParsed(_, ElementsAre(ExpectedFormData())));

  driver()->PasswordFormsParsed({form});
}

TEST_F(ContentPasswordManagerDriverURLTest, PasswordFormsRendered) {
  autofill::FormData form;
  form.set_url(GURL("http://evil.com"));
  form.set_full_url(GURL("http://evil.com/path"));

  EXPECT_CALL(password_manager_,
              OnPasswordFormsRendered(_, ElementsAre(ExpectedFormData())));

  driver()->PasswordFormsRendered({form});
}

TEST_F(ContentPasswordManagerDriverURLTest, PasswordFormSubmitted) {
  autofill::FormData form;
  form.set_url(GURL("http://evil.com"));
  form.set_full_url(GURL("http://evil.com/path"));

  EXPECT_CALL(password_manager_,
              OnPasswordFormSubmitted(_, ExpectedFormData()));

  driver()->PasswordFormSubmitted(form);
}

TEST_F(ContentPasswordManagerDriverURLTest, PasswordFormCleared) {
  autofill::FormData form;
  form.set_url(GURL("http://evil.com"));
  form.set_full_url(GURL("http://evil.com/path"));

  EXPECT_CALL(password_manager_, OnPasswordFormCleared(_, ExpectedFormData()));

  driver()->PasswordFormCleared(form);
}

TEST_F(ContentPasswordManagerDriverURLTest, UserModifiedNonPasswordField) {
  EXPECT_CALL(password_manager_,
              OnUserModifiedNonPasswordField(
                  _, autofill::FieldRendererId(1), std::u16string(u"username"),
                  /*autocomplete_attribute_has_username=*/true,
                  /*is_likely_otp=*/false));

  driver()->UserModifiedNonPasswordField(
      autofill::FieldRendererId(1), u"username",
      /*autocomplete_attribute_has_username=*/
      true, /*is_likely_otp=*/false);
}

// Frames that are not allowed to access password data for their URL must not
// record username candidates. The renderer must not be killed, since
// legitimate renderers may send this message from such frames.
TEST_F(ContentPasswordManagerDriverURLTest,
       UserModifiedNonPasswordFieldIgnoredForInvalidURL) {
  NavigateAndCommit(GURL("data:text/html,<input>"));
  // The navigation may have swapped the RenderFrameHost, so create a driver
  // for the current one.
  driver_ = std::make_unique<ContentPasswordManagerDriver>(
      main_rfh(), &password_manager_client_);
  content::MockRenderProcessHost* process =
      static_cast<content::MockRenderProcessHost*>(main_rfh()->GetProcess());
  int bad_msg_count = process->bad_msg_count();

  EXPECT_CALL(password_manager_, OnUserModifiedNonPasswordField).Times(0);

  driver()->UserModifiedNonPasswordField(
      autofill::FieldRendererId(1), u"username",
      /*autocomplete_attribute_has_username=*/
      true, /*is_likely_otp=*/false);
  EXPECT_EQ(bad_msg_count, process->bad_msg_count());
}

TEST_F(ContentPasswordManagerDriverURLTest,
       GeneratedPasswordAcceptedForwardsProtectedPassword) {
  const PasswordString password(u"generated_password");
  const autofill::FieldRendererId generation_element_id(123);

  EXPECT_CALL(password_manager_,
              OnGeneratedPasswordAccepted(driver_.get(), ExpectedFormData(),
                                          generation_element_id, password));
  driver_->GeneratedPasswordAccepted(autofill::FormData(),
                                     generation_element_id, password);
}

TEST_F(ContentPasswordManagerDriverTest,
       PasswordAutofillDisabledOnCredentiallessIframe) {
  NavigateAndCommit(GURL("https://test.org"));

  content::RenderFrameHost* credentialless_iframe_root =
      content::RenderFrameHostTester::For(main_rfh())
          ->AppendCredentiallessChild("credentialless_iframe");

  // Navigate a credentialless iframe.
  GURL credentialless_iframe_url = GURL("https://hostname/path?query#hash");
  std::unique_ptr<content::NavigationSimulator> navigation_simulator =
      content::NavigationSimulator::CreateRendererInitiated(
          credentialless_iframe_url, credentialless_iframe_root);
  navigation_simulator->Commit();
  content::RenderFrameHost* credentialless_rfh_1 =
      navigation_simulator->GetFinalRenderFrameHost();

  // Install a the PasswordAutofillAgent mock. Verify it do not receive commands
  // from the browser side.
  FakePasswordAutofillAgent credentialless_fake_agent;
  EXPECT_CALL(credentialless_fake_agent, ApplyFillDataOnParsingCompletion)
      .Times(0);
  credentialless_rfh_1->GetRemoteAssociatedInterfaces()
      ->OverrideBinderForTesting(
          autofill::mojom::PasswordAutofillAgent::Name_,
          base::BindRepeating(&FakePasswordAutofillAgent::BindPendingReceiver,
                              base::Unretained(&credentialless_fake_agent)));

  autofill::FormData initial_form;
  autofill::FormData form_in_credentialless_iframe =
      GetFormWithFrameAndFormMetaData(credentialless_rfh_1, initial_form);

  // Verify autofill can not be triggered by browser side.
  std::unique_ptr<ContentPasswordManagerDriver> driver(
      std::make_unique<ContentPasswordManagerDriver>(
          credentialless_rfh_1, &password_manager_client_));
  driver->PropagateFillDataOnParsingCompletion(GetTestPasswordFormFillData());
  base::RunLoop().RunUntilIdle();
}

TEST_F(ContentPasswordManagerDriverTest, HasCrossOriginAncestor) {
  NavigateAndCommit(GURL("https://victim.com"));

  content::RenderFrameHost* top_rfh = main_rfh();

  content::RenderFrameHost* mid_rfh =
      content::RenderFrameHostTester::For(top_rfh)->AppendChild("middle");
  GURL mid_url("https://evil.com");
  auto mid_navigation =
      content::NavigationSimulator::CreateRendererInitiated(mid_url, mid_rfh);
  mid_navigation->Commit();
  mid_rfh = mid_navigation->GetFinalRenderFrameHost();

  content::RenderFrameHost* bot_rfh =
      content::RenderFrameHostTester::For(mid_rfh)->AppendChild("bottom");
  GURL bot_url("https://victim.com/login");
  auto bot_navigation =
      content::NavigationSimulator::CreateRendererInitiated(bot_url, bot_rfh);
  bot_navigation->Commit();
  bot_rfh = bot_navigation->GetFinalRenderFrameHost();

  ContentPasswordManagerDriver driver(bot_rfh, &password_manager_client_);
  EXPECT_TRUE(driver.HasCrossOriginAncestor());

  ContentPasswordManagerDriver top_driver(top_rfh, &password_manager_client_);
  EXPECT_FALSE(top_driver.HasCrossOriginAncestor());

  ContentPasswordManagerDriver mid_driver(mid_rfh, &password_manager_client_);
  EXPECT_TRUE(mid_driver.HasCrossOriginAncestor());
}

TEST_F(ContentPasswordManagerDriverTest, FillIntoFocusedField) {
  base::RunLoop run_loop;
  ContentPasswordManagerDriver driver(main_rfh(), &password_manager_client_);
  EXPECT_CALL(fake_agent_,
              FillIntoFocusedField(true, std::u16string(u"secret")))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));
  driver.FillIntoFocusedField(/*is_password=*/true, u"secret");
  run_loop.Run();
}

TEST_F(ContentPasswordManagerDriverTest, FillFieldForwardsIsSensitive) {
  NavigateAndCommit(GURL("https://example.com"));
  ContentPasswordManagerDriver driver(main_rfh(), &password_manager_client_);
  constexpr autofill::FieldRendererId kFieldId(42);

  {
    base::RunLoop run_loop;
    EXPECT_CALL(fake_agent_,
                FillField(kFieldId, std::u16string(u"secret"),
                          autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                          /*is_sensitive=*/true, _))
        .WillOnce([&](autofill::FieldRendererId, const std::u16string&,
                      autofill::FieldPropertiesMask, bool,
                      base::OnceCallback<void(bool)> callback) {
          std::move(callback).Run(true);
          run_loop.Quit();
        });
    driver.FillField(kFieldId, u"secret",
                     autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                     autofill::IsSensitiveValue(true), base::DoNothing());
    run_loop.Run();
  }

  {
    base::RunLoop run_loop;
    EXPECT_CALL(fake_agent_,
                FillField(kFieldId, std::u16string(u"alice"),
                          autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                          /*is_sensitive=*/false, _))
        .WillOnce([&](autofill::FieldRendererId, const std::u16string&,
                      autofill::FieldPropertiesMask, bool,
                      base::OnceCallback<void(bool)> callback) {
          std::move(callback).Run(true);
          run_loop.Quit();
        });
    driver.FillField(kFieldId, u"alice",
                     autofill::FieldPropertiesFlags::kAutofilledActorLogin,
                     autofill::IsSensitiveValue(false), base::DoNothing());
    run_loop.Run();
  }
}

TEST_F(ContentPasswordManagerDriverTest,
       BindPendingReceiverWhenAlreadyBoundReportsBadMessage) {
  base::MockRepeatingCallback<void(const std::string&)> bad_message_callback;
  mojo::ScopedDefaultProcessErrorHandlerForTesting error_handler(
      bad_message_callback.Get());
  // ReportBadMessage() requires an active MessageDispatchContext.
  mojo::Message dummy_message(0, 0, 0, 0, nullptr);
  mojo::internal::MessageDispatchContext context(&dummy_message);

  EXPECT_CALL(bad_message_callback,
              Run("PasswordManagerDriver is already bound."));

  ContentPasswordManagerDriver driver(main_rfh(), &password_manager_client_);

  mojo::AssociatedRemote<autofill::mojom::PasswordManagerDriver> remote1;
  driver.BindPendingReceiver(remote1.BindNewEndpointAndPassDedicatedReceiver());

  mojo::AssociatedRemote<autofill::mojom::PasswordManagerDriver> remote2;
  driver.BindPendingReceiver(remote2.BindNewEndpointAndPassDedicatedReceiver());

  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(remote1.is_connected());
  EXPECT_FALSE(remote2.is_connected());
}

}  // namespace password_manager
