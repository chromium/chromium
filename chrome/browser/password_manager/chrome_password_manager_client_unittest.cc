// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/chrome_password_manager_client.h"

#include <stdint.h>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/actor/ui/test_support/mock_event_dispatcher.h"
#include "chrome/browser/autofill/mock_manual_filling_view.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/keyboard_accessory/test_utils/android/mock_address_accessory_controller.h"
#include "chrome/browser/password_manager/factories/password_manager_settings_service_factory.h"
#include "chrome/browser/password_manager/factories/profile_password_store_factory.h"
#include "chrome/browser/password_manager/mock_chrome_password_change_service.h"
#include "chrome/browser/password_manager/password_change_delegate_mock.h"
#include "chrome/browser/password_manager/password_change_service_factory.h"
#include "chrome/browser/ssl/stateful_ssl_host_state_delegate_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/autofill/chrome_autofill_client.h"
#include "chrome/browser/ui/passwords/password_cross_domain_confirmation_popup_controller_impl.h"
#include "chrome/common/actor_webui.mojom.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/affiliations/core/browser/match_type.h"
#include "components/autofill/content/browser/autofill_test_util.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/content/browser/content_autofill_driver.h"
#include "components/autofill/content/common/mojom/autofill_agent.mojom.h"
#include "components/autofill/content/common/mojom/autofill_driver.mojom.h"
#include "components/autofill/core/browser/foundations/test_autofill_manager_waiter.h"
#include "components/autofill/core/browser/logging/log_manager.h"
#include "components/autofill/core/browser/logging/log_receiver.h"
#include "components/autofill/core/browser/logging/log_router.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_type.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_data_test_api.h"
#include "components/autofill/core/common/password_generation_util.h"
#include "components/autofill/core/common/signatures.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_pattern.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/device_reauth/mock_device_auth_availability_checker.h"
#include "components/device_reauth/mock_device_authenticator.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/password_manager/content/browser/bad_message.h"
#include "components/password_manager/content/browser/content_password_manager_driver.h"
#include "components/password_manager/content/browser/password_manager_log_router_factory.h"
#include "components/password_manager/core/browser/credential_cache.h"
#include "components/password_manager/core/browser/credentials_filter.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/mock_password_manager_settings_service.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_manager.h"
#include "components/password_manager/core/browser/password_manager_test_utils.h"
#include "components/password_manager/core/browser/password_store/mock_password_store_interface.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/password_store_consumer.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/password_suggestion_generator.h"
#include "components/password_manager/core/common/browser_assisted_login_type.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/safe_browsing/buildflags.h"
#include "components/security_interstitials/content/stateful_ssl_host_state_delegate.h"
#include "components/sessions/content/content_record_password_state.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/ssl_host_state_delegate.h"
#include "content/public/browser/ssl_status.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/buildflags/buildflags.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "net/base/net_errors.h"
#include "net/cert/x509_certificate.h"
#include "net/test/cert_test_util.h"
#include "net/test/test_data_directory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/signin/dice_tab_helper.h"
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "extensions/common/constants.h"
#endif

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
#include "chrome/browser/enterprise/connectors/reporting/reporting_event_router_factory.h"
#include "components/enterprise/common/proto/synced/browser_events.pb.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/enterprise/connectors/core/reporting_event_router.h"
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(FULL_SAFE_BROWSING)
#include "components/safe_browsing/content/browser/password_protection/mock_password_protection_service.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "base/i18n/rtl.h"
#include "chrome/browser/autofill/mock_manual_filling_view.h"
#include "chrome/browser/keyboard_accessory/android/manual_filling_controller_impl.h"
#include "chrome/browser/keyboard_accessory/android/password_accessory_controller_impl.h"
#include "chrome/browser/keyboard_accessory/test_utils/android/mock_address_accessory_controller.h"
#include "chrome/browser/keyboard_accessory/test_utils/android/mock_manual_filling_controller.h"
#include "chrome/browser/keyboard_accessory/test_utils/android/mock_password_accessory_controller.h"
#include "chrome/browser/keyboard_accessory/test_utils/android/mock_payment_method_accessory_controller.h"
#include "chrome/browser/password_manager/android/grouped_affiliations/acknowledge_grouped_credential_sheet_controller_test_helper.h"
#include "chrome/browser/password_manager/android/password_generation_controller.h"
#include "chrome/browser/password_manager/chrome_webauthn_credentials_delegate.h"
#include "chrome/browser/password_manager/chrome_webauthn_credentials_delegate_factory.h"
#include "chrome/browser/password_manager/factories/account_password_store_factory.h"
#include "chrome/browser/touch_to_fill/password_manager/touch_to_fill_password_manager_controller.h"
#include "chrome/browser/touch_to_fill/password_manager/touch_to_fill_password_manager_delegate.h"
#include "components/password_manager/content/browser/mock_keyboard_replacing_surface_visibility_controller.h"
#include "components/password_manager/core/browser/leak_detection_dialog_utils.h"
#include "components/password_manager/core/browser/passkey_credential.h"
#include "components/ukm/test_ukm_recorder.h"
#include "components/webauthn/android/cred_man_support.h"
#include "components/webauthn/android/webauthn_cred_man_delegate.h"
#include "content/public/browser/visibility.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "ui/android/view_android.h"
#else
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/mock_hats_service.h"
#include "chrome/browser/ui/passwords/password_cross_domain_confirmation_popup_view.h"
#include "components/trusted_vault/trusted_vault_client.h"
#endif  // BUILDFLAG(IS_ANDROID)

using ::autofill::CalculateFormSignature;
using ::autofill::ContentAutofillClient;
using ::autofill::ContentAutofillDriver;
using ::autofill::FieldRendererId;
using ::autofill::FormControlType;
using ::autofill::FormData;
using ::autofill::FormFieldData;
using ::autofill::mojom::FocusedFieldType;
using ::autofill::test::CreateFormDataForRenderFrameHost;
using ::autofill::test::CreateTestFormField;
using ::content::BrowserContext;
using ::content::WebContents;
using ::password_manager::ContentPasswordManagerDriver;
using ::password_manager::PasswordForm;
using ::password_manager::PasswordManagerClient;
using ::password_manager::PasswordManagerSetting;
using ::password_manager::PasswordStoreConsumer;
using ::sessions::GetPasswordStateFromNavigation;
using ::sessions::SerializedNavigationEntry;
using ::testing::_;
using ::testing::Eq;
using ::testing::Key;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::SaveArg;
using ::testing::StrictMock;
using ::testing::UnorderedElementsAre;

#if BUILDFLAG(IS_ANDROID)
using ::device_reauth::BiometricStatus;
using ::password_manager::CredentialCache;
using ::password_manager::MockPasswordStoreInterface;
#endif

namespace {

#if BUILDFLAG(IS_ANDROID)
FormData MakePasswordFormData() {
  FormData form_data;
  form_data.set_url(GURL("https://www.example.com/"));
  form_data.set_action(GURL("https://www.example.com/"));
  form_data.set_name(u"form-name");

  FormFieldData field;
  field.set_name(u"password-element");
  field.set_id_attribute(field.name());
  field.set_name_attribute(field.name());
  field.set_form_control_type(autofill::FormControlType::kInputPassword);
  field.set_renderer_id(FieldRendererId(123));
  form_data.set_fields({field});

  return form_data;
}

PasswordForm MakePasswordForm() {
  PasswordForm form;
  form.url = GURL("https://www.example.com/");
  form.action = GURL("https://www.example.com/");
  form.password_element = u"password-element";
  form.submit_element = u"signIn";
  form.signon_realm = "https://www.example.com/";
  form.in_store = PasswordForm::Store::kProfileStore;
  form.match_type = affiliations::MatchType::kExact;
  return form;
}
#endif

// TODO(crbug.com/40412780): Get rid of the mocked client in the client's own
// test.
class MockChromePasswordManagerClient : public ChromePasswordManagerClient {
 public:
  static MockChromePasswordManagerClient* CreateForWebContentsAndGet(
      content::WebContents* contents) {
    auto* client = new MockChromePasswordManagerClient(contents);
    contents->SetUserData(UserDataKey(), base::WrapUnique(client));
    return client;
  }

  MOCK_METHOD(net::CertStatus, GetMainFrameCertStatus, (), (const, override));

  MockChromePasswordManagerClient(const MockChromePasswordManagerClient&) =
      delete;
  MockChromePasswordManagerClient& operator=(
      const MockChromePasswordManagerClient&) = delete;

#if BUILDFLAG(FULL_SAFE_BROWSING)
  safe_browsing::PasswordProtectionService* GetPasswordProtectionService()
      const override {
    return password_protection_service_.get();
  }

  safe_browsing::MockPasswordProtectionService* password_protection_service() {
    return password_protection_service_.get();
  }
#endif

 private:
  explicit MockChromePasswordManagerClient(content::WebContents* web_contents)
      : ChromePasswordManagerClient(web_contents) {
#if BUILDFLAG(FULL_SAFE_BROWSING)
    password_protection_service_ =
        std::make_unique<safe_browsing::MockPasswordProtectionService>();
#endif
  }

#if BUILDFLAG(FULL_SAFE_BROWSING)
  std::unique_ptr<safe_browsing::MockPasswordProtectionService>
      password_protection_service_;
#endif
};

class DummyLogReceiver : public autofill::LogReceiver {
 public:
  DummyLogReceiver() = default;

  DummyLogReceiver(const DummyLogReceiver&) = delete;
  DummyLogReceiver& operator=(const DummyLogReceiver&) = delete;

  void LogEntry(const base::DictValue& entry) override {}
};

class FakePasswordAutofillAgent
    : public autofill::mojom::PasswordAutofillAgent {
 public:
  void BindReceiver(mojo::ScopedInterfaceEndpointHandle handle) {
    receiver_.Bind(
        mojo::PendingAssociatedReceiver<autofill::mojom::PasswordAutofillAgent>(
            std::move(handle)));
  }

  bool called_set_logging_state() { return called_set_logging_state_; }

  bool logging_state_active() { return logging_state_active_; }

  void reset_data() {
    called_set_logging_state_ = false;
    logging_state_active_ = false;
  }

 private:
  // autofill::mojom::PasswordAutofillAgent:
  void ApplyFillDataOnParsingCompletion(
      const autofill::PasswordFormFillData& form_data) override {}

  void FillPasswordSuggestion(
      const std::u16string& username,
      const std::u16string& password,
      base::OnceCallback<void(bool)> success_callback) override {}

  void FillPasswordSuggestionById(
      autofill::FieldRendererId username_element_id,
      autofill::FieldRendererId password_element_id,
      const std::u16string& username,
      const std::u16string& password,
      autofill::AutofillSuggestionTriggerSource suggestion_source) override {}

  void PreviewPasswordSuggestionById(
      autofill::FieldRendererId username_element_id,
      autofill::FieldRendererId password_element_id,
      const std::u16string& username,
      const std::u16string& password) override {}

  void InformNoSavedCredentials(
      bool should_show_popup_without_passwords) override {}

  void FillIntoFocusedField(bool is_password,
                            const std::u16string& credential) override {}
  void PreviewField(autofill::FieldRendererId field_id,
                    const std::u16string& value) override {}
  void FillField(autofill::FieldRendererId field_id,
                 const std::u16string& value,
                 autofill::FieldPropertiesMask field_properties,
                 base::OnceCallback<void(bool)> success_callback) override {}
  void FillChangePasswordForm(
      FieldRendererId password_element_id,
      FieldRendererId new_password_element_id,
      FieldRendererId confirm_password_element_id,
      const std::u16string& old_password,
      const std::u16string& new_password,
      FillChangePasswordFormCallback callback) override {}
  void AnnotateFieldsWithParsingResult(
      const autofill::ParsingResult& parsing_result) override {}
  void CheckViewAreaVisible(FieldRendererId field_id,
                            CheckViewAreaVisibleCallback callback) override {}
  void SetLoggingState(bool active) override {
    called_set_logging_state_ = true;
    logging_state_active_ = active;
  }

#if BUILDFLAG(IS_ANDROID)
  void TriggerFormSubmission() override {}
#endif

  // Records whether SetLoggingState() gets called.
  bool called_set_logging_state_ = false;
  // Records data received via SetLoggingState() call.
  bool logging_state_active_ = false;

  mojo::AssociatedReceiver<autofill::mojom::PasswordAutofillAgent> receiver_{
      this};
};

#if BUILDFLAG(IS_ANDROID)

class MockPasswordAccessoryControllerImpl
    : public PasswordAccessoryControllerImpl {
 public:
  MockPasswordAccessoryControllerImpl(
      content::WebContents* web_contents,
      password_manager::CredentialCache* credential_cache,
      base::WeakPtr<ManualFillingController> mf_controller,
      password_manager::PasswordManagerClient* password_client,
      PasswordDriverSupplierForFocusedFrame driver_supplier)
      : PasswordAccessoryControllerImpl(
            web_contents,
            credential_cache,
            mf_controller,
            password_client,
            driver_supplier,
            /*grouped_credential_sheet_controller=*/nullptr,
            /*password_manager_error_message_helper_bridge=*/nullptr) {}

  MOCK_METHOD(void,
              RefreshSuggestionsForField,
              (autofill::mojom::FocusedFieldType, bool),
              (override));
  MOCK_METHOD(void,
              UpdateCredManReentryUi,
              (autofill::mojom::FocusedFieldType),
              (override));
};

#endif

std::unique_ptr<KeyedService> CreateTestSyncService(
    content::BrowserContext* context) {
  return std::make_unique<syncer::TestSyncService>();
}

scoped_refptr<net::X509Certificate> LoadTestCert() {
  return net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
}

std::unique_ptr<KeyedService> CreateMockChromePasswordChangeService(
    content::BrowserContext* context) {
  return std::make_unique<MockChromePasswordChangeService>();
}

#if BUILDFLAG(IS_ANDROID)
class MockTouchToFillPasswordManagerController
    : public TouchToFillPasswordManagerController {
 public:
  MockTouchToFillPasswordManagerController(
      Profile* profile,
      base::WeakPtr<
          password_manager::KeyboardReplacingSurfaceVisibilityController>
          visibility_controller)
      : TouchToFillPasswordManagerController(profile,
                                             visibility_controller,
                                             nullptr) {}

  MOCK_METHOD(void,
              InitData,
              (std::vector<TouchToFillPasswordManagerView::Credential>,
               base::WeakPtr<password_manager::ContentPasswordManagerDriver>),
              (override));

  MOCK_METHOD(bool,
              Show,
              (std::unique_ptr<TouchToFillPasswordManagerDelegate>,
               webauthn::WebAuthnCredManDelegate*),
              (override));
};
#endif  // BUILDFLAG_IS_ANDROID)

}  // namespace

class ChromePasswordManagerClientTest : public ChromeRenderViewHostTestHarness {
 public:
  ChromePasswordManagerClientTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
  ~ChromePasswordManagerClientTest() override = default;

  void SetUp() override;
  void TearDown() override;

  void SetupBasicTestSync() {
    SyncServiceFactory::GetInstance()->SetTestingFactoryAndUse(
        profile(), base::BindRepeating(&CreateTestSyncService));
  }

  void SetupSettingsServiceFactory() {
    PasswordManagerSettingsServiceFactory::GetInstance()->SetTestingFactory(
        profile(), base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
          return std::make_unique<
              NiceMock<password_manager::MockPasswordManagerSettingsService>>();
        }));
  }

  void SetupMockChromePasswordChangeService() {
    PasswordChangeServiceFactory::GetInstance()->SetTestingFactoryAndUse(
        profile(), base::BindRepeating(&CreateMockChromePasswordChangeService));
  }

 protected:
  ChromePasswordManagerClient* GetClient();

  std::unique_ptr<password_manager::ContentPasswordManagerDriver>
  CreateContentPasswordManagerDriver(content::RenderFrameHost* rfh);

  password_manager::MockPasswordManagerSettingsService& settings_service() {
    return static_cast<password_manager::MockPasswordManagerSettingsService&>(
        *PasswordManagerSettingsServiceFactory::GetForProfile(profile()));
  }
  syncer::TestSyncService* sync_service() {
    return static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetInstance()->GetForProfile(profile()));
  }
  MockChromePasswordChangeService* password_change_service() {
    return static_cast<MockChromePasswordChangeService*>(
        PasswordChangeServiceFactory::GetInstance()->GetForProfile(profile()));
  }

  // If autofill::mojom::PasswordAutofillAgent::SetLoggingState() got called,
  // copies its argument into `activation_flag` and returns true. Otherwise
  // returns false.
  bool WasLoggingActivationMessageSent(bool* activation_flag);

  FormData CreateLoginFormData();
  FormData CreateLoginFormDataForFrame(content::RenderFrameHost* rfh);
  void AllowCertErrorForHost(const std::string& host);

  FakePasswordAutofillAgent fake_agent_;

 private:
  autofill::test::AutofillUnitTestEnvironment autofill_environment_{
      {.disable_server_communication = true}};
#if BUILDFLAG(IS_ANDROID)
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting>
      window_android_ = ui::WindowAndroid::CreateForTesting();
#endif  // BUILDFLAG(IS_ANDROID)
};

void ChromePasswordManagerClientTest::SetUp() {
  ChromeRenderViewHostTestHarness::SetUp();

#if BUILDFLAG(IS_ANDROID)
  window_android_.get()->get()->AddChild(web_contents()->GetNativeView());
#endif  // BUILDFLAG(IS_ANDROID)
  ProfilePasswordStoreFactory::GetInstance()->SetTestingFactory(
      GetBrowserContext(),
      base::BindRepeating(&password_manager::BuildPasswordStoreInterface<
                          content::BrowserContext,
                          password_manager::MockPasswordStoreInterface>));

  blink::AssociatedInterfaceProvider* remote_interfaces =
      web_contents()->GetPrimaryMainFrame()->GetRemoteAssociatedInterfaces();
  remote_interfaces->OverrideBinderForTesting(
      autofill::mojom::PasswordAutofillAgent::Name_,
      base::BindRepeating(&FakePasswordAutofillAgent::BindReceiver,
                          base::Unretained(&fake_agent_)));

  // In order for the `PasswordFeatureManager` to be initialized correctly
  // the testing sync service must be set up before the client.
  SetupBasicTestSync();
  // `ChromePasswordManagerClient` observes `AutofillManager`s, so
  // `ChromeAutofillClient` needs to be set up, too.
  autofill::ChromeAutofillClient::CreateForWebContents(web_contents());
  ChromePasswordManagerClient::CreateForWebContents(web_contents());

  SetupSettingsServiceFactory();
  SetupMockChromePasswordChangeService();
}

void ChromePasswordManagerClientTest::TearDown() {
  ChromeRenderViewHostTestHarness::TearDown();
}

ChromePasswordManagerClient* ChromePasswordManagerClientTest::GetClient() {
  return ChromePasswordManagerClient::FromWebContents(web_contents());
}

std::unique_ptr<password_manager::ContentPasswordManagerDriver>
ChromePasswordManagerClientTest::CreateContentPasswordManagerDriver(
    content::RenderFrameHost* rfh) {
  return std::make_unique<password_manager::ContentPasswordManagerDriver>(
      rfh, GetClient());
}

bool ChromePasswordManagerClientTest::WasLoggingActivationMessageSent(
    bool* activation_flag) {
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

FormData ChromePasswordManagerClientTest::CreateLoginFormData() {
  return CreateLoginFormDataForFrame(main_rfh());
}

void ChromePasswordManagerClientTest::AllowCertErrorForHost(
    const std::string& host) {
  content::SSLHostStateDelegate* ssl_delegate =
      profile()->GetSSLHostStateDelegate();
  ASSERT_TRUE(ssl_delegate);
  scoped_refptr<net::X509Certificate> cert = LoadTestCert();
  ASSERT_TRUE(cert);
  ssl_delegate->AllowCert(host, *cert, net::ERR_CERT_AUTHORITY_INVALID,
                          main_rfh()->GetStoragePartition());
}

FormData ChromePasswordManagerClientTest::CreateLoginFormDataForFrame(
    content::RenderFrameHost* rfh) {
  FormData form = CreateFormDataForRenderFrameHost(
      *rfh, {CreateTestFormField("Username", "username", "",
                                 FormControlType::kInputText),
             CreateTestFormField("Password", "password", "",
                                 FormControlType::kInputPassword)});
  form.set_name(u"login");
  return form;
}

TEST_F(ChromePasswordManagerClientTest, LogEntryNotifyRenderer) {
  bool logging_active = true;
  // Ensure the existence of a driver, which will send the IPCs we listen for
  // below.
  NavigateAndCommit(GURL("about:blank"));

  // Initially, the logging should be off, so no IPC messages.
  EXPECT_TRUE(!WasLoggingActivationMessageSent(&logging_active) ||
              !logging_active)
      << "logging_active=" << logging_active;

  DummyLogReceiver log_receiver;
  autofill::LogRouter* log_router =
      password_manager::PasswordManagerLogRouterFactory::GetForBrowserContext(
          profile());
  log_router->RegisterReceiver(&log_receiver);

  // Now that the log router has a receiver, create the log manager, which
  // should notify upon construction that logging is now available.
  autofill::LogManager* log_manager = GetClient()->GetCurrentLogManager();
  EXPECT_TRUE(log_manager && log_manager->IsLoggingActive());

  EXPECT_TRUE(WasLoggingActivationMessageSent(&logging_active));
  EXPECT_TRUE(logging_active);

  log_router->UnregisterReceiver(&log_receiver);
  EXPECT_TRUE(WasLoggingActivationMessageSent(&logging_active));
  EXPECT_FALSE(logging_active);
}

TEST_F(ChromePasswordManagerClientTest,
       SavingPasswordsTrueDeterminedByService) {
  // Test that saving passwords depends on querying the settings service.
  ChromePasswordManagerClient* client = GetClient();
  ON_CALL(settings_service(),
          IsSettingEnabled(PasswordManagerSetting::kOfferToSavePasswords))
      .WillByDefault(Return(true));
  const GURL kUrlOn("https://accounts.google.com");
  EXPECT_TRUE(client->IsSavingAndFillingEnabled(url::Origin::Create(kUrlOn)));
}

TEST_F(ChromePasswordManagerClientTest,
       SavingPasswordsFalseDeterminedByService) {
  // Test that saving passwords depends on querying the settings service.
  ChromePasswordManagerClient* client = GetClient();
  EXPECT_CALL(settings_service(),
              IsSettingEnabled(PasswordManagerSetting::kOfferToSavePasswords))
      .WillOnce(Return(false));
  const GURL kUrlOn("https://accounts.google.com");
  EXPECT_FALSE(client->IsSavingAndFillingEnabled(url::Origin::Create(kUrlOn)));
}

TEST_F(ChromePasswordManagerClientTest, SavingAndFillingEnabledConditionsTest) {
  std::unique_ptr<WebContents> test_web_contents(
      content::WebContentsTester::CreateTestWebContents(
          web_contents()->GetBrowserContext(), nullptr));
  autofill::ChromeAutofillClient::CreateForWebContents(test_web_contents.get());
  MockChromePasswordManagerClient* client =
      MockChromePasswordManagerClient::CreateForWebContentsAndGet(
          test_web_contents.get());
  ON_CALL(*client, GetMainFrameCertStatus()).WillByDefault(Return(0));
  // Functionality disabled if there is an SSL error.
  EXPECT_CALL(*client, GetMainFrameCertStatus())
      .WillRepeatedly(Return(net::CERT_STATUS_AUTHORITY_INVALID));
  const GURL kUrlOn("https://accounts.google.com");
  EXPECT_FALSE(client->IsSavingAndFillingEnabled(url::Origin::Create(kUrlOn)));
  EXPECT_FALSE(client->IsFillingEnabled(url::Origin::Create(kUrlOn)));

  // Disable password saving.
  ON_CALL(settings_service(),
          IsSettingEnabled(PasswordManagerSetting::kOfferToSavePasswords))
      .WillByDefault(Return(false));

  // Functionality disabled if there are SSL errors and the manager itself is
  // disabled.
  EXPECT_FALSE(client->IsSavingAndFillingEnabled(url::Origin::Create(kUrlOn)));
  EXPECT_FALSE(client->IsFillingEnabled(url::Origin::Create(kUrlOn)));

  // Saving disabled if there are no SSL errors, but the manager itself is
  // disabled.
  EXPECT_CALL(*client, GetMainFrameCertStatus()).WillRepeatedly(Return(0));
  EXPECT_FALSE(client->IsSavingAndFillingEnabled(url::Origin::Create(kUrlOn)));
  EXPECT_TRUE(client->IsFillingEnabled(url::Origin::Create(kUrlOn)));

  // Enable password saving.
  ON_CALL(settings_service(),
          IsSettingEnabled(PasswordManagerSetting::kOfferToSavePasswords))
      .WillByDefault(Return(true));

  // Functionality enabled if there are no SSL errors and the manager is
  // enabled.
  EXPECT_CALL(*client, GetMainFrameCertStatus()).WillRepeatedly(Return(0));
  EXPECT_TRUE(client->IsSavingAndFillingEnabled(url::Origin::Create(kUrlOn)));
  EXPECT_TRUE(client->IsFillingEnabled(url::Origin::Create(kUrlOn)));
}

TEST_F(ChromePasswordManagerClientTest,
       SavingAndFillingDisabledConditionsInGuestAndIncognitoProfiles) {
  ON_CALL(settings_service(),
          IsSettingEnabled(PasswordManagerSetting::kOfferToSavePasswords))
      .WillByDefault(Return(true));
  std::unique_ptr<WebContents> incognito_web_contents(
      content::WebContentsTester::CreateTestWebContents(
          profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true), nullptr));
  autofill::ChromeAutofillClient::CreateForWebContents(
      incognito_web_contents.get());
  MockChromePasswordManagerClient* client =
      MockChromePasswordManagerClient::CreateForWebContentsAndGet(
          incognito_web_contents.get());
  EXPECT_CALL(*client, GetMainFrameCertStatus()).WillRepeatedly(Return(0));

  // Saving disabled in Incognito mode.
  const GURL kUrlOn("https://accounts.google.com");
  EXPECT_FALSE(client->IsSavingAndFillingEnabled(url::Origin::Create(kUrlOn)));
  EXPECT_TRUE(client->IsFillingEnabled(url::Origin::Create(kUrlOn)));

  // In guest mode saving, filling and manual filling are disabled.
  profile()->SetGuestSession(true);
  profile()
      ->GetPrimaryOTRProfile(/*create_if_needed=*/true)
      ->AsTestingProfile()
      ->SetGuestSession(true);
  EXPECT_FALSE(client->IsSavingAndFillingEnabled(url::Origin::Create(kUrlOn)));
  EXPECT_FALSE(client->IsFillingEnabled(url::Origin::Create(kUrlOn)));
}

TEST_F(ChromePasswordManagerClientTest, OnFedCmFederatedLogin) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      password_manager::features::kPreventPasswordManagerOnFederatedLogin);

  base::HistogramTester histogram_tester;

  // Call with success = false. Should not record histogram.
  static_cast<content::WebContentsObserver*>(GetClient())
      ->OnFedCmFederatedLogin(false);
  histogram_tester.ExpectTotalCount(
      "PasswordManager.FederatedLogin.SavePromptPrevented", 0);

  // Call with success = true. Should record histogram (false because no
  // submitted manager).
  static_cast<content::WebContentsObserver*>(GetClient())
      ->OnFedCmFederatedLogin(true);
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.FederatedLogin.SavePromptPrevented", false, 1);
}

TEST_F(ChromePasswordManagerClientTest, OnNonPasswordLoginDetectedDelegation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      password_manager::features::kPreventPasswordManagerOnFederatedLogin);

  base::HistogramTester histogram_tester;

  // Create a popup WebContents.
  std::unique_ptr<content::WebContents> popup_web_contents(
      content::WebContentsTester::CreateTestWebContents(
          web_contents()->GetBrowserContext(), nullptr));
  autofill::ChromeAutofillClient::CreateForWebContents(
      popup_web_contents.get());
  ChromePasswordManagerClient::CreateForWebContents(popup_web_contents.get());

  // Set the main WebContents as the opener of the popup.
  content::WebContentsTester::For(popup_web_contents.get())
      ->SetOpener(web_contents());

  // Trigger non-password login detection on the popup.
  ChromePasswordManagerClient::NotifyNonFedCmFederatedLogin(
      popup_web_contents.get());

  // The notification should have been delegated to the main WebContents'
  // PasswordManager, which records the histogram.
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.FederatedLogin.SavePromptPrevented", false, 1);
}

TEST_F(ChromePasswordManagerClientTest,
       NotifyNonFedCmFederatedLoginRecordsMetricAndDelegates) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      password_manager::features::kPreventPasswordManagerOnFederatedLogin);

  base::HistogramTester histogram_tester;
  ChromePasswordManagerClient::NotifyNonFedCmFederatedLogin(web_contents());

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.BrowserAssistedLogin.Type",
      password_manager::metrics_util::BrowserAssistedLoginType::kNonFedCmOAuth,
      1);
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.FederatedLogin.SavePromptPrevented", false, 1);

  // Also verify null-safe behavior when no ChromePasswordManagerClient is
  // attached to the WebContents.
  std::unique_ptr<content::WebContents> bare_web_contents(
      content::WebContentsTester::CreateTestWebContents(
          web_contents()->GetBrowserContext(), nullptr));
  ChromePasswordManagerClient::NotifyNonFedCmFederatedLogin(
      bare_web_contents.get());
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.BrowserAssistedLogin.Type",
      password_manager::metrics_util::BrowserAssistedLoginType::kNonFedCmOAuth,
      2);
}

TEST_F(ChromePasswordManagerClientTest, OnNonPasswordLoginDetectedOpenerCycle) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      password_manager::features::kPreventPasswordManagerOnFederatedLogin);

  base::HistogramTester histogram_tester;

  // Create two WebContents.
  std::unique_ptr<content::WebContents> web_contents_a(
      content::WebContentsTester::CreateTestWebContents(
          web_contents()->GetBrowserContext(), nullptr));
  autofill::ChromeAutofillClient::CreateForWebContents(web_contents_a.get());
  ChromePasswordManagerClient::CreateForWebContents(web_contents_a.get());

  std::unique_ptr<content::WebContents> web_contents_b(
      content::WebContentsTester::CreateTestWebContents(
          web_contents()->GetBrowserContext(), nullptr));
  autofill::ChromeAutofillClient::CreateForWebContents(web_contents_b.get());
  ChromePasswordManagerClient::CreateForWebContents(web_contents_b.get());

  // Set up a cycle in the opener relationship: A -> B -> A.
  content::WebContentsTester::For(web_contents_a.get())
      ->SetOpener(web_contents_b.get());
  content::WebContentsTester::For(web_contents_b.get())
      ->SetOpener(web_contents_a.get());

  // Trigger non-password login detection on A.
  // With the recursion removed, this will directly invoke the PasswordManager
  // on B and return immediately, without causing infinite recursion or hanging.
  ChromePasswordManagerClient::NotifyNonFedCmFederatedLogin(
      web_contents_a.get());

  // B's PasswordManager should have handled the notification and recorded the
  // histogram. A's PasswordManager is not called.
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.FederatedLogin.SavePromptPrevented", false, 1);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
// Test for the PasswordManagerBlocklist policy.
TEST_F(ChromePasswordManagerClientTest, PasswordManagerBlocklistPolicy) {
  // Make sure saving passwords is enabled.
  ON_CALL(settings_service(),
          IsSettingEnabled(PasswordManagerSetting::kOfferToSavePasswords))
      .WillByDefault(Return(true));
  // Check that the blocklist is initially empty.
  EXPECT_TRUE(profile()
                  ->GetTestingPrefService()
                  ->GetList(password_manager::prefs::kPasswordManagerBlocklist)
                  .empty());
  // Add a URL to the blocklist.
  {
    base::ListValue blocked_list;
    blocked_list.Append("https://example.com");
    profile()->GetTestingPrefService()->SetList(
        password_manager::prefs::kPasswordManagerBlocklist,
        std::move(blocked_list));
  }

  // Verify the URL was added.
  EXPECT_FALSE(profile()
                   ->GetTestingPrefService()
                   ->GetList(password_manager::prefs::kPasswordManagerBlocklist)
                   .empty());
  // Expect the password manager to be disallowed for the URL
  // and thus saving passwords should be disallowed.
  EXPECT_FALSE(GetClient()->IsSavingAndFillingEnabled(
      url::Origin::Create(GURL("https://example.com"))));
  // Clear the blocklist pref.
  profile()->GetTestingPrefService()->ClearPref(
      password_manager::prefs::kPasswordManagerBlocklist);
  // Verify blocklist is empty.
  EXPECT_TRUE(profile()
                  ->GetTestingPrefService()
                  ->GetList(password_manager::prefs::kPasswordManagerBlocklist)
                  .empty());
  // Password manager and saving passwords should be allowed again
  EXPECT_TRUE(GetClient()->IsSavingAndFillingEnabled(
      url::Origin::Create(GURL("https://example.com"))));
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

TEST_F(ChromePasswordManagerClientTest,
       PasswordManagerReceivesAutofillPredictions) {
  constexpr char kUrl[] = "https://www.foo.com/login.html";

  NavigateAndCommit(GURL(kUrl));
  ContentAutofillDriver* autofill_driver =
      ContentAutofillDriver::GetForRenderFrameHost(main_rfh());
  ASSERT_TRUE(autofill_driver);

  FormData form = CreateLoginFormData();
  {
    autofill::TestAutofillManagerWaiter waiter(
        autofill_driver->GetAutofillManager(),
        {autofill::AutofillManagerEvent::kFormsSeen});
    autofill_driver->renderer_events().FormsSeen(/*updated_forms=*/{form},
                                                 /*removed_forms=*/{});
    ASSERT_TRUE(waiter.Wait(/*num_expected_relevant_events=*/1));
  }

  // Simulate that the field types have been determined, since server
  // communication is turned off.
  using Observer = autofill::AutofillManager::Observer;
  autofill_driver->GetAutofillManager().NotifyObservers(
      &Observer::OnFieldTypesDetermined, form.global_id(),
      Observer::FieldTypeSource::kAutofillServer);

  ContentPasswordManagerDriver* password_driver =
      ContentPasswordManagerDriver::GetForRenderFrameHost(main_rfh());
  password_manager::DriverId driver_id = password_driver->GetId();

  EXPECT_THAT(static_cast<const password_manager::PasswordManager*>(
                  GetClient()->GetPasswordManager())
                  ->GetServerPredictionsForTesting(),
              UnorderedElementsAre(
                  Key(testing::Pair(CalculateFormSignature(form), driver_id))));
}

TEST_F(ChromePasswordManagerClientTest,
       PasswordManagerReceivesPasswordFormClassifierPredictions) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {password_manager::features::kPasswordFormClientsideClassifier,
       password_manager::features::
           kApplyClientsideModelPredictionsForPasswordTypes},
      /*disabled_features=*/{});
  constexpr char kUrl[] = "https://www.foo.com/login.html";

  NavigateAndCommit(GURL(kUrl));
  ContentAutofillDriver* autofill_driver =
      ContentAutofillDriver::GetForRenderFrameHost(main_rfh());
  ASSERT_TRUE(autofill_driver);

  ContentPasswordManagerDriver* password_driver =
      ContentPasswordManagerDriver::GetForRenderFrameHost(main_rfh());
  ASSERT_TRUE(password_driver);

  FormData form = CreateLoginFormData();
  {
    autofill::TestAutofillManagerWaiter waiter(
        autofill_driver->GetAutofillManager(),
        {autofill::AutofillManagerEvent::kFormsSeen});
    autofill_driver->renderer_events().FormsSeen(/*updated_forms=*/{form},
                                                 /*removed_forms=*/{});
    ASSERT_TRUE(waiter.Wait(/*num_expected_relevant_events=*/1));
  }

  // Simulate that the field types have been determined.
  using Observer = autofill::AutofillManager::Observer;
  autofill_driver->GetAutofillManager().NotifyObservers(
      &Observer::OnFieldTypesDetermined, form.global_id(),
      Observer::FieldTypeSource::kHeuristicsOrAutocomplete);

  auto received_predictions =
      static_cast<const password_manager::PasswordManager*>(
          GetClient()->GetPasswordManager())
          ->GetClassifierModelPredictionsForTesting();
  // Check that predictions are available for the form.
  auto form_key = std::make_pair(password_driver->GetId(), form.renderer_id());
  ASSERT_THAT(received_predictions, UnorderedElementsAre(Key(form_key)));
  // Check that predictions are available for all form fields.
  EXPECT_THAT(received_predictions[form_key],
              UnorderedElementsAre(Key(form.fields()[0].renderer_id()),
                                   Key(form.fields()[1].renderer_id())));
}

TEST_F(ChromePasswordManagerClientTest,
       PasswordManagerReceivesAutofillPredictionsFromMultipleFrames) {
  constexpr char kUrl1[] = "https://www.foo.com/login.html";
  constexpr char kUrl2[] = "https://www.foo.com/otp.html";

  NavigateAndCommit(GURL(kUrl1));
  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(main_rfh())
          ->AppendChild(std::string("child"));
  child_rfh = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL(kUrl2), child_rfh);
  ContentAutofillClient* autofill_client =
      ContentAutofillClient::FromWebContents(web_contents());
  ASSERT_TRUE(autofill_client);
  ContentAutofillDriver* main_driver =
      ContentAutofillDriver::GetForRenderFrameHost(main_rfh());
  ContentAutofillDriver* child_driver =
      ContentAutofillDriver::GetForRenderFrameHost(child_rfh);
  ASSERT_TRUE(main_driver);
  ASSERT_TRUE(child_driver);

  FormData main_form = CreateFormDataForRenderFrameHost(
      *main_rfh(), {CreateTestFormField("Username", "username", "",
                                        FormControlType::kInputText),
                    CreateTestFormField("Password", "password", "",
                                        FormControlType::kInputPassword)});
  FormData child_form = CreateFormDataForRenderFrameHost(
      *child_rfh,
      {CreateTestFormField("OTP", "OTP", "", FormControlType::kInputText)});

  // Ensure that the child frame is picked up as a child frame of `main_form`.
  {
    autofill::FrameTokenWithPredecessor child_frame_information;
    child_frame_information.token = child_form.host_frame();
    main_form.set_child_frames({child_frame_information});
  }

  {
    autofill::TestAutofillManagerWaiter waiter(
        main_driver->GetAutofillManager(),
        {autofill::AutofillManagerEvent::kFormsSeen});
    main_driver->renderer_events().FormsSeen(/*updated_forms=*/{main_form},
                                             /*removed_forms=*/{});
    child_driver->renderer_events().FormsSeen(/*updated_forms=*/{child_form},
                                              /*removed_forms=*/{});
    ASSERT_TRUE(waiter.Wait(/*num_expected_relevant_events=*/2));
  }

  // Simulate that the field types have been determined, since server
  // communication is turned off.
  using Observer = autofill::AutofillManager::Observer;
  main_driver->GetAutofillManager().NotifyObservers(
      &Observer::OnFieldTypesDetermined, main_form.global_id(),
      Observer::FieldTypeSource::kAutofillServer);

  // Even though `OnFieldTypesDetermined` was only called for a single form (the
  // browser form that is the result of merging both forms), password manager
  // receives predictions for both the main and the child form.
  ContentPasswordManagerDriver* main_password_driver =
      ContentPasswordManagerDriver::GetForRenderFrameHost(main_rfh());
  ContentPasswordManagerDriver* child_password_driver =
      ContentPasswordManagerDriver::GetForRenderFrameHost(child_rfh);
  password_manager::DriverId main_driver_id = main_password_driver->GetId();
  password_manager::DriverId child_driver_id = child_password_driver->GetId();

  EXPECT_THAT(
      static_cast<const password_manager::PasswordManager*>(
          GetClient()->GetPasswordManager())
          ->GetServerPredictionsForTesting(),
      UnorderedElementsAre(
          Key(testing::Pair(CalculateFormSignature(main_form), main_driver_id)),
          Key(testing::Pair(CalculateFormSignature(child_form),
                            child_driver_id))));
}

TEST_F(ChromePasswordManagerClientTest,
       PasswordManagerDoesNotReceiveAutofillPredictionsFromOpaqueOriginFrame) {
  constexpr char kUrl1[] = "https://www.foo.com/login.html";
  constexpr char kUrl2[] = "data:text/html,<html></html>";

  NavigateAndCommit(GURL(kUrl1));
  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(main_rfh())
          ->AppendChild(std::string("child"));
  child_rfh = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL(kUrl2), child_rfh);
  ContentAutofillDriver* main_driver =
      ContentAutofillDriver::GetForRenderFrameHost(main_rfh());
  ContentAutofillDriver* child_driver =
      ContentAutofillDriver::GetForRenderFrameHost(child_rfh);
  ASSERT_TRUE(main_driver);
  ASSERT_TRUE(child_driver);

  FormData main_form = CreateFormDataForRenderFrameHost(
      *main_rfh(), {CreateTestFormField("Username", "username", "",
                                        FormControlType::kInputText),
                    CreateTestFormField("Password", "password", "",
                                        FormControlType::kInputPassword)});
  FormData child_form = CreateFormDataForRenderFrameHost(
      *child_rfh,
      {CreateTestFormField("OTP", "OTP", "", FormControlType::kInputText)});

  // Ensure that the child frame is picked up as a child frame of `main_form`.
  {
    autofill::FrameTokenWithPredecessor child_frame_information;
    child_frame_information.token = child_form.host_frame();
    main_form.set_child_frames({child_frame_information});
  }

  {
    autofill::TestAutofillManagerWaiter waiter(
        main_driver->GetAutofillManager(),
        {autofill::AutofillManagerEvent::kFormsSeen});
    main_driver->renderer_events().FormsSeen(/*updated_forms=*/{main_form},
                                             /*removed_forms=*/{});
    child_driver->renderer_events().FormsSeen(/*updated_forms=*/{child_form},
                                              /*removed_forms=*/{});
    ASSERT_TRUE(waiter.Wait(/*num_expected_relevant_events=*/2));
  }

  // Simulate that the field types have been determined, since server
  // communication is turned off.
  using Observer = autofill::AutofillManager::Observer;
  main_driver->GetAutofillManager().NotifyObservers(
      &Observer::OnFieldTypesDetermined, main_form.global_id(),
      Observer::FieldTypeSource::kAutofillServer);

  ContentPasswordManagerDriver* main_password_driver =
      ContentPasswordManagerDriver::GetForRenderFrameHost(main_rfh());
  password_manager::DriverId main_driver_id = main_password_driver->GetId();

  // Since the child frame is a data URL (opaque origin), predictions should NOT
  // be propagated for it. Thus, only the main form's predictions are received.
  EXPECT_THAT(static_cast<const password_manager::PasswordManager*>(
                  GetClient()->GetPasswordManager())
                  ->GetServerPredictionsForTesting(),
              UnorderedElementsAre(Key(testing::Pair(
                  CalculateFormSignature(main_form), main_driver_id))));
}

TEST_F(ChromePasswordManagerClientTest,
       GetPasswordManagerDelegateReturnsAutofillManagerForOnlyFrame) {
  NavigateAndCommit(GURL("https://www.foo.com/login.html"));
  auto* driver =
      ContentPasswordManagerDriver::GetForRenderFrameHost(main_rfh());
  ASSERT_TRUE(driver);

  autofill::FieldGlobalId field_id =
      CreateLoginFormData().fields()[0].global_id();

  EXPECT_EQ(driver->GetPasswordAutofillManager(),
            GetClient()->GetAutofillDelegate(field_id));
}

TEST_F(ChromePasswordManagerClientTest,
       GetPasswordManagerDelegateReturnsAutofillManagerForSubFrame) {
  // Create the main frame with decoy data. Should not affect the expectation.
  NavigateAndCommit(GURL("https://www.foo.com/login.html"));
  ASSERT_TRUE(ContentPasswordManagerDriver::GetForRenderFrameHost(main_rfh()));
  CreateLoginFormData();

  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  ContentPasswordManagerDriver* sub_frame_driver =
      ContentPasswordManagerDriver::GetForRenderFrameHost(subframe);
  autofill::FieldGlobalId field_id =
      CreateLoginFormDataForFrame(subframe).fields()[0].global_id();

  EXPECT_EQ(sub_frame_driver->GetPasswordAutofillManager(),
            GetClient()->GetAutofillDelegate(field_id));
}

TEST_F(ChromePasswordManagerClientTest, AutoSignInEnabledDeterminedByService) {
#if BUILDFLAG(IS_ANDROID)
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP() << "This test should not run on automotive.";
  }
#endif

  // Test that auto sign in being allowed depends on querying the settings
  // service.
  ChromePasswordManagerClient* client = GetClient();
  ON_CALL(settings_service(),
          IsSettingEnabled(PasswordManagerSetting::kAutoSignIn))
      .WillByDefault(Return(true));
  EXPECT_TRUE(client->IsAutoSignInEnabled());
}

TEST_F(ChromePasswordManagerClientTest,
       AutoSignInDisableddDeterminedByService) {
#if BUILDFLAG(IS_ANDROID)
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP() << "This test should not run on automotive.";
  }
#endif
  // Test that auto sign in being disallowed depends on querying the settings
  // service.
  ChromePasswordManagerClient* client = GetClient();
  ON_CALL(settings_service(),
          IsSettingEnabled(PasswordManagerSetting::kAutoSignIn))
      .WillByDefault(Return(false));
  EXPECT_FALSE(client->IsAutoSignInEnabled());
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(ChromePasswordManagerClientTest, AutoSignInDisabledOnAutomotive) {
  if (!base::android::device_info::is_automotive()) {
    GTEST_SKIP() << "This test should only run on automotive.";
  }
  EXPECT_FALSE(GetClient()->IsAutoSignInEnabled());
}
#endif

class ChromePasswordManagerClientAutomatedTest
    : public ChromePasswordManagerClientTest,
      public testing::WithParamInterface<bool> {
 public:
  ChromePasswordManagerClientAutomatedTest() {
    if (GetParam()) {
      base::CommandLine::ForCurrentProcess()->AppendSwitch(
          switches::kEnableAutomation);
    }
  }
};

INSTANTIATE_TEST_SUITE_P(AutomatedTestPasswordHandling,
                         ChromePasswordManagerClientAutomatedTest,
                         testing::Bool());

TEST_P(ChromePasswordManagerClientAutomatedTest, SavingDependsOnAutomation) {
  // Test that saving passwords UI is disabled for automated tests,
  // and enabled for non-automated tests.
  ChromePasswordManagerClient* client = GetClient();
  // If saving isn't allowed it shouldn't be due to the setting, so make
  // sure that is enabled.
  ON_CALL(settings_service(),
          IsSettingEnabled(PasswordManagerSetting::kOfferToSavePasswords))
      .WillByDefault(Return(true));
  const GURL kUrlOn("https://accounts.google.com");
  EXPECT_NE(client->IsSavingAndFillingEnabled(url::Origin::Create(kUrlOn)),
            GetParam());
}

// Check that password manager is disabled on about:blank pages.
// See https://crbug.com/40088741.
TEST_F(ChromePasswordManagerClientTest, SavingAndFillingDisabledForAboutBlank) {
  const GURL kUrl(url::kAboutBlankURL);
  NavigateAndCommit(kUrl);
  EXPECT_TRUE(GetClient()->GetLastCommittedOrigin().opaque());
  EXPECT_FALSE(
      GetClient()->IsSavingAndFillingEnabled(url::Origin::Create(kUrl)));
  EXPECT_FALSE(GetClient()->IsFillingEnabled(url::Origin::Create(kUrl)));
}

TEST_F(ChromePasswordManagerClientTest, OpaqueOriginFillingFeatureGated) {
  // Use a data URL which results in an opaque origin.
  const GURL kDataUrl("data:text/html,<html></html>");
  NavigateAndCommit(kDataUrl);
  ASSERT_TRUE(GetClient()->GetLastCommittedOrigin().opaque());

  // By default, the feature is enabled, so filling is disabled for opaque
  // origins.
  EXPECT_FALSE(
      GetClient()->IsFillingEnabled(GetClient()->GetLastCommittedOrigin()));

  // Disable the feature.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      password_manager::features::kPasswordBlockOpaqueOrigins);

  // When the feature is disabled, filling should be enabled for data URLs
  // (since the scheme is web-safe and it's not a disallowed URL).
  // Without URL, it should still return false even if feature is disabled
  // because we cannot verify the scheme of the opaque origin.
  EXPECT_FALSE(
      GetClient()->IsFillingEnabled(GetClient()->GetLastCommittedOrigin()));

  // With URL, it should return true.
  EXPECT_TRUE(
      GetClient()->IsFillingEnabled(GetClient()->GetLastCommittedOrigin(),
                                    GetClient()->GetLastCommittedURL()));
}

// Tests that filling and saving are blocked on HTTPS pages (and same-origin
// blob: documents) after running content with certificate errors.
TEST_F(ChromePasswordManagerClientTest,
       FillingBlockedAfterContentWithCertErrors) {
  ON_CALL(settings_service(),
          IsSettingEnabled(PasswordManagerSetting::kOfferToSavePasswords))
      .WillByDefault(Return(true));
  const GURL kUrl("https://example.com");
  const url::Origin kOrigin = url::Origin::Create(kUrl);
  NavigateAndCommit(kUrl);

  EXPECT_TRUE(GetClient()->IsFillingEnabled(kOrigin));
  EXPECT_TRUE(GetClient()->IsSavingAndFillingEnabled(kOrigin));

  controller().GetLastCommittedEntry()->GetSSL().content_status |=
      content::SSLStatus::RAN_CONTENT_WITH_CERT_ERRORS;
  EXPECT_FALSE(GetClient()->IsFillingEnabled(kOrigin));
  EXPECT_FALSE(GetClient()->IsSavingAndFillingEnabled(kOrigin));

  profile()->GetSSLHostStateDelegate()->HostRanInsecureContent(
      "example.com", content::SSLHostStateDelegate::CERT_ERRORS_CONTENT);
  NavigateAndCommit(GURL("blob:https://example.com/123"));
  ASSERT_EQ(0, controller().GetLastCommittedEntry()->GetSSL().content_status);
  EXPECT_FALSE(GetClient()->IsFillingEnabled(kOrigin));
}

// Tests that filling and saving are blocked on same-origin `blob:` documents
// (and subframes embedded in them) when the main-frame host had a TLS
// certificate allow exception granted in this session, and remain blocked in
// the same session even after the exception is revoked.
TEST_F(ChromePasswordManagerClientTest,
       FillingBlockedOnBlobWithCertAllowException) {
  ON_CALL(settings_service(),
          IsSettingEnabled(PasswordManagerSetting::kOfferToSavePasswords))
      .WillByDefault(Return(true));

  const GURL kUrl("https://example.com");
  const url::Origin kOrigin = url::Origin::Create(kUrl);
  const url::Origin kOtherOrigin =
      url::Origin::Create(GURL("https://other.com"));
  NavigateAndCommit(kUrl);

  EXPECT_TRUE(GetClient()->IsFillingEnabled(kOrigin));
  EXPECT_TRUE(GetClient()->IsSavingAndFillingEnabled(kOrigin));

  AllowCertErrorForHost("example.com");

  NavigateAndCommit(GURL("blob:https://example.com/123"));
  ASSERT_EQ(0u, controller().GetLastCommittedEntry()->GetSSL().cert_status);
  ASSERT_EQ(0, controller().GetLastCommittedEntry()->GetSSL().content_status);
  EXPECT_FALSE(GetClient()->IsFillingEnabled(kOrigin));
  EXPECT_FALSE(GetClient()->IsSavingAndFillingEnabled(kOrigin));
  EXPECT_FALSE(GetClient()->IsFillingEnabled(kOtherOrigin));

  content::SSLHostStateDelegate* ssl_delegate =
      profile()->GetSSLHostStateDelegate();
  ASSERT_TRUE(ssl_delegate);
  ssl_delegate->RevokeUserAllowExceptions("example.com");
  ASSERT_FALSE(ssl_delegate->HasAllowException(
      "example.com", main_rfh()->GetStoragePartition()));

  // Filling and saving must remain blocked for the rest of the session on both
  // the `blob:` document and clean HTTPS entries for that host.
  EXPECT_FALSE(GetClient()->IsFillingEnabled(kOrigin));
  EXPECT_FALSE(GetClient()->IsSavingAndFillingEnabled(kOrigin));

  NavigateAndCommit(kUrl);
  EXPECT_FALSE(GetClient()->IsFillingEnabled(kOrigin));
  EXPECT_FALSE(GetClient()->IsSavingAndFillingEnabled(kOrigin));
}

// Tests that filling is blocked for a cryptographic subframe origin whose host
// had a TLS certificate allow exception (even on a clean main frame and after
// the exception is revoked in the same session).
TEST_F(ChromePasswordManagerClientTest,
       FillingBlockedForSubframeOriginWithCertAllowException) {
  const GURL kMainUrl("https://good.com");
  const url::Origin kMainOrigin = url::Origin::Create(kMainUrl);
  const url::Origin kBadSubframeOrigin =
      url::Origin::Create(GURL("https://bad.com"));
  NavigateAndCommit(kMainUrl);

  AllowCertErrorForHost("bad.com");

  EXPECT_TRUE(GetClient()->IsFillingEnabled(kMainOrigin));
  EXPECT_FALSE(GetClient()->IsFillingEnabled(kBadSubframeOrigin));

  content::SSLHostStateDelegate* ssl_delegate =
      profile()->GetSSLHostStateDelegate();
  ASSERT_TRUE(ssl_delegate);
  ssl_delegate->RevokeUserAllowExceptions("bad.com");
  ASSERT_FALSE(ssl_delegate->HasAllowException(
      "bad.com", main_rfh()->GetStoragePartition()));

  EXPECT_TRUE(GetClient()->IsFillingEnabled(kMainOrigin));
  EXPECT_FALSE(GetClient()->IsFillingEnabled(kBadSubframeOrigin));
}

// Tests that HTTPS-First Mode HTTP allowlist entries do not block filling.
TEST_F(ChromePasswordManagerClientTest, FillingUnaffectedByHttpAllowlist) {
  const GURL kHttpsUrl("https://example.com");
  const url::Origin kHttpsOrigin = url::Origin::Create(kHttpsUrl);
  NavigateAndCommit(kHttpsUrl);

  content::SSLHostStateDelegate* ssl_delegate =
      profile()->GetSSLHostStateDelegate();
  ASSERT_TRUE(ssl_delegate);
  ssl_delegate->AllowHttpForHost("example.com",
                                 main_rfh()->GetStoragePartition());
  EXPECT_TRUE(GetClient()->IsFillingEnabled(kHttpsOrigin));
}

// Tests that plain-HTTP pages are unaffected by an HTTPS certificate allow
// exception, while HTTPS subframes on those pages are still blocked.
TEST_F(ChromePasswordManagerClientTest,
       FillingUnaffectedOnPlainHttpWithCertAllowException) {
  const GURL kHttpsUrl("https://example.com");
  const url::Origin kHttpsOrigin = url::Origin::Create(kHttpsUrl);
  const GURL kHttpUrl("http://example.com");
  const url::Origin kHttpOrigin = url::Origin::Create(kHttpUrl);
  NavigateAndCommit(kHttpUrl);

  AllowCertErrorForHost("example.com");
  EXPECT_TRUE(GetClient()->IsFillingEnabled(kHttpOrigin));
  EXPECT_FALSE(GetClient()->IsFillingEnabled(kHttpsOrigin));
}

// Tests that a denied certificate policy query (e.g. a certificate error where
// the user does not proceed) does not block filling on subsequent valid HTTPS
// navigations.
TEST_F(ChromePasswordManagerClientTest, FillingNotBlockedAfterDeniedCertQuery) {
  const GURL kUrl("https://example.com");
  const url::Origin kOrigin = url::Origin::Create(kUrl);
  NavigateAndCommit(kUrl);

  content::SSLHostStateDelegate* ssl_delegate =
      profile()->GetSSLHostStateDelegate();
  ASSERT_TRUE(ssl_delegate);
  scoped_refptr<net::X509Certificate> cert = LoadTestCert();
  ASSERT_TRUE(cert);
  ASSERT_EQ(content::SSLHostStateDelegate::DENIED,
            ssl_delegate->QueryPolicy("example.com", *cert,
                                      net::ERR_CERT_AUTHORITY_INVALID,
                                      main_rfh()->GetStoragePartition()));

  EXPECT_TRUE(GetClient()->IsFillingEnabled(kOrigin));
}

// Tests that a persisted certificate allow exception blocks filling even when
// the in-memory session record is empty (e.g. after a browser restart), and
// that revoking an unhonored persisted exception re-enables filling.
TEST_F(ChromePasswordManagerClientTest,
       FillingBlockedWithPersistedCertAllowException) {
  const GURL kUrl("https://example.com");
  const url::Origin kOrigin = url::Origin::Create(kUrl);
  NavigateAndCommit(kUrl);

  // Persist an exception via a separate delegate sharing the profile's
  // HostContentSettingsMap, simulating a browser restart where the persisted
  // exception remains but the profile delegate's session record is empty.
  scoped_refptr<net::X509Certificate> cert = LoadTestCert();
  ASSERT_TRUE(cert);
  StatefulSSLHostStateDelegate(
      profile(), HostContentSettingsMapFactory::GetForProfile(profile()))
      .AllowCert("example.com", *cert, net::ERR_CERT_AUTHORITY_INVALID,
                 main_rfh()->GetStoragePartition());

  StatefulSSLHostStateDelegate* ssl_delegate =
      StatefulSSLHostStateDelegateFactory::GetForProfile(profile());
  ASSERT_TRUE(ssl_delegate);
  ASSERT_FALSE(ssl_delegate->HadCertAllowExceptionInSession(
      "example.com", main_rfh()->GetStoragePartition()));
  ASSERT_TRUE(ssl_delegate->HasCertAllowException(
      "example.com", main_rfh()->GetStoragePartition()));

  NavigateAndCommit(GURL("blob:https://example.com/123"));
  EXPECT_FALSE(GetClient()->IsFillingEnabled(kOrigin));

  // Revoking an unhonored persisted exception re-enables filling.
  ssl_delegate->RevokeUserAllowExceptions("example.com");
  EXPECT_TRUE(GetClient()->IsFillingEnabled(kOrigin));
}

// Tests that filling remains enabled on a `blob:` document with a certificate
// allow exception when `kPasswordBlockCertErrorExceptions` is disabled.
TEST_F(ChromePasswordManagerClientTest,
       FillingAllowedWithCertAllowExceptionWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      password_manager::features::kPasswordBlockCertErrorExceptions);

  const GURL kUrl("https://example.com");
  NavigateAndCommit(kUrl);
  AllowCertErrorForHost("example.com");

  NavigateAndCommit(GURL("blob:https://example.com/123"));
  EXPECT_TRUE(GetClient()->IsFillingEnabled(url::Origin::Create(kUrl)));
}

// Tests that filling remains enabled after running content with certificate
// errors when `kPasswordBlockInsecureContent` is disabled.
TEST_F(ChromePasswordManagerClientTest,
       FillingAllowedAfterCertErrorsWhenBlockInsecureContentDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      password_manager::features::kPasswordBlockInsecureContent);

  const GURL kUrl("https://example.com");
  NavigateAndCommit(kUrl);
  controller().GetLastCommittedEntry()->GetSSL().content_status |=
      content::SSLStatus::RAN_CONTENT_WITH_CERT_ERRORS;
  EXPECT_TRUE(GetClient()->IsFillingEnabled(url::Origin::Create(kUrl)));
}

// Tests that mixed content blocks filling on HTTPS origins only when allowed by
// a user site setting (not plain-HTTP pages, policy, or unset mixed content).
TEST_F(ChromePasswordManagerClientTest,
       FillingBlockedAfterUserAllowedMixedContent) {
  const GURL kUrl("https://example.com");
  const url::Origin kOrigin = url::Origin::Create(kUrl);
  NavigateAndCommit(kUrl);

  // Mixed content without a site setting (e.g. local-network WebSockets) keeps
  // filling enabled.
  controller().GetLastCommittedEntry()->GetSSL().content_status |=
      content::SSLStatus::RAN_INSECURE_CONTENT;
  EXPECT_TRUE(GetClient()->IsFillingEnabled(kOrigin));

  // User site setting allowing insecure content blocks filling on HTTPS.
  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetContentSettingCustomScope(
          ContentSettingsPattern::FromString("[*.]example.com"),
          ContentSettingsPattern::Wildcard(), ContentSettingsType::MIXEDSCRIPT,
          CONTENT_SETTING_ALLOW);
  EXPECT_FALSE(GetClient()->IsFillingEnabled(kOrigin));

  // `SSLManager` also sets `RAN_INSECURE_CONTENT` on plain-HTTP pages for a
  // host that previously ran mixed content; plain-HTTP pages remain unaffected.
  const GURL kHttpUrl("http://example.com");
  NavigateAndCommit(kHttpUrl);
  controller().GetLastCommittedEntry()->GetSSL().content_status |=
      content::SSLStatus::RAN_INSECURE_CONTENT;
  EXPECT_TRUE(GetClient()->IsFillingEnabled(url::Origin::Create(kHttpUrl)));

  // Enterprise policy overrides the user site setting and keeps filling on.
  NavigateAndCommit(kUrl);
  int& content_status =
      controller().GetLastCommittedEntry()->GetSSL().content_status;
  content_status |= content::SSLStatus::RAN_INSECURE_CONTENT;
  profile()->GetTestingPrefService()->SetManagedPref(
      prefs::kManagedInsecureContentAllowedForUrls,
      base::ListValue().Append(kUrl.spec()));
  EXPECT_TRUE(GetClient()->IsFillingEnabled(kOrigin));

  // Content with certificate errors is still blocked even under policy.
  content_status |= content::SSLStatus::RAN_CONTENT_WITH_CERT_ERRORS;
  EXPECT_FALSE(GetClient()->IsFillingEnabled(kOrigin));
}

TEST_F(ChromePasswordManagerClientTest, NoFillingOnInvalidUrls) {
  GURL kEmpty;
  ASSERT_FALSE(kEmpty.is_valid());

  EXPECT_FALSE(
      GetClient()->IsFillingEnabled(url::Origin::Create(kEmpty), kEmpty));

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      password_manager::features::kPasswordBlockOpaqueOrigins);
  EXPECT_FALSE(
      GetClient()->IsFillingEnabled(url::Origin::Create(kEmpty), kEmpty));
}

TEST_F(ChromePasswordManagerClientTest,
       IsFillingAndSavingOnGooglePasswordPage) {
  PasswordManagerClient* client = GetClient();
  EXPECT_FALSE(client->IsSavingAndFillingEnabled(
      url::Origin::Create(GURL("https://passwords.google.com/path?query=1"))));
  EXPECT_FALSE(client->IsFillingEnabled(
      url::Origin::Create(GURL("https://passwords.google.com/path?query=1"))));
}

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
// Test that authentication is not possible if the `checker` is `nullptr`.
TEST_F(ChromePasswordManagerClientTest, CanUseBiometricAuthNoChecker) {
  EXPECT_FALSE(GetClient()->IsReauthBeforeFillingRequired(
      /*checker=*/nullptr));
}

// Test that authentication is not possible if the `authenticator` is `nullptr`.
TEST_F(ChromePasswordManagerClientTest,
       CanUseBiometricAuthNoChecker_LegacyAuthenticator) {
  EXPECT_FALSE(GetClient()->IsReauthBeforeFillingRequiredLegacy(
      /*authenticator=*/nullptr));
}

// Test that authentication is not possible if the device doesn't have
// necessary hardware for biometric authentication.
TEST_F(ChromePasswordManagerClientTest, CanUseBiometricAuthNoBiometrics) {
  device_reauth::MockDeviceAuthAvailabilityChecker checker;
  // Both prefs are registered by the `PasswordManager`.
  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      password_manager::prefs::kHadBiometricsAvailable, false);
  profile()->GetTestingPrefService()->SetBoolean(
      password_manager::prefs::kBiometricAuthenticationBeforeFilling, true);
  EXPECT_FALSE(GetClient()->IsReauthBeforeFillingRequired(&checker));
}

TEST_F(ChromePasswordManagerClientTest,
       CanUseBiometricAuthNoBiometrics_LegacyAuthenticator) {
  device_reauth::MockDeviceAuthenticator authenticator;
  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      password_manager::prefs::kHadBiometricsAvailable, false);
  profile()->GetTestingPrefService()->SetBoolean(
      password_manager::prefs::kBiometricAuthenticationBeforeFilling, true);
  EXPECT_FALSE(
      GetClient()->IsReauthBeforeFillingRequiredLegacy(&authenticator));
}

// Test that authentication is not possible if the user didn't configure the
// corresponding setting.
TEST_F(ChromePasswordManagerClientTest, CanUseBiometricAuthSettingDisabled) {
  device_reauth::MockDeviceAuthAvailabilityChecker checker;
  // Both prefs are registered by the `PasswordManager`.
  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      password_manager::prefs::kHadBiometricsAvailable, true);
  profile()->GetTestingPrefService()->SetBoolean(
      password_manager::prefs::kBiometricAuthenticationBeforeFilling, false);
  EXPECT_FALSE(GetClient()->IsReauthBeforeFillingRequired(&checker));
}

TEST_F(ChromePasswordManagerClientTest,
       CanUseBiometricAuthSettingDisabled_LegacyAuthenticator) {
  device_reauth::MockDeviceAuthenticator authenticator;
  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      password_manager::prefs::kHadBiometricsAvailable, true);
  profile()->GetTestingPrefService()->SetBoolean(
      password_manager::prefs::kBiometricAuthenticationBeforeFilling, false);
  EXPECT_FALSE(
      GetClient()->IsReauthBeforeFillingRequiredLegacy(&authenticator));
}

// Test that authentication is possible if both the biometric authentication
// hardware is available and the user configured the corresponding setting.
TEST_F(ChromePasswordManagerClientTest, CanUseBiometricAuthSettingEnabled) {
  device_reauth::MockDeviceAuthAvailabilityChecker checker;
  // Both prefs are registered by the `PasswordManager`.
  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      password_manager::prefs::kHadBiometricsAvailable, true);
  profile()->GetTestingPrefService()->SetBoolean(
      password_manager::prefs::kBiometricAuthenticationBeforeFilling, true);
  EXPECT_TRUE(GetClient()->IsReauthBeforeFillingRequired(&checker));
}

TEST_F(ChromePasswordManagerClientTest,
       CanUseBiometricAuthSettingEnabled_LegacyAuthenticator) {
  device_reauth::MockDeviceAuthenticator authenticator;
  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      password_manager::prefs::kHadBiometricsAvailable, true);
  profile()->GetTestingPrefService()->SetBoolean(
      password_manager::prefs::kBiometricAuthenticationBeforeFilling, true);
  EXPECT_TRUE(GetClient()->IsReauthBeforeFillingRequiredLegacy(&authenticator));
}
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_ANDROID)
// Authentication is always available for automotive and the `checker` is always
// available.
TEST_F(ChromePasswordManagerClientTest, CanUseBiometricAuthAndroidAutomotive) {
  if (!base::android::device_info::is_automotive()) {
    GTEST_SKIP();
  }
  device_reauth::MockDeviceAuthAvailabilityChecker checker;
  EXPECT_TRUE(GetClient()->IsReauthBeforeFillingRequired(&checker));
}

TEST_F(ChromePasswordManagerClientTest,
       CanUseBiometricAuthAndroidAutomotive_LegacyAuthenticator) {
  if (!base::android::device_info::is_automotive()) {
    GTEST_SKIP();
  }
  device_reauth::MockDeviceAuthenticator authenticator;
  EXPECT_TRUE(GetClient()->IsReauthBeforeFillingRequiredLegacy(&authenticator));
}

// Test that authentication is not possible if the `checker` is `nullptr`.
TEST_F(ChromePasswordManagerClientTest,
       CanUseBiometricAuthAndroidNonAutomotive) {
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP();
  }
  EXPECT_FALSE(GetClient()->IsReauthBeforeFillingRequired(/*checker=*/nullptr));
}

// Test that authentication is not possible if the `authenticator` is `nullptr`.
TEST_F(ChromePasswordManagerClientTest,
       CanUseBiometricAuthAndroidNonAutomotive_LegacyAuthenticator) {
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP();
  }
  EXPECT_FALSE(GetClient()->IsReauthBeforeFillingRequiredLegacy(
      /*authenticator=*/nullptr));
}

// Test that authentication is not possible if the `kBiometricTouchToFill`
// feature is not enabled.
TEST_F(ChromePasswordManagerClientTest,
       CanUseBiometricAuthAndroidFeatureIsDisabled) {
  // Authentication is always available for automotive.
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP();
  }
  device_reauth::MockDeviceAuthAvailabilityChecker checker;
  ON_CALL(checker, GetBiometricAvailabilityStatus)
      .WillByDefault(Return(BiometricStatus::kBiometricsAvailable));
  EXPECT_FALSE(GetClient()->IsReauthBeforeFillingRequired(&checker));
}

TEST_F(ChromePasswordManagerClientTest,
       CanUseBiometricAuthAndroidFeatureIsDisabled_LegacyAuthenticator) {
  // Authentication is always available for automotive.
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP();
  }
  device_reauth::MockDeviceAuthenticator authenticator;
  ON_CALL(authenticator, GetBiometricAvailabilityStatus)
      .WillByDefault(Return(BiometricStatus::kBiometricsAvailable));
  EXPECT_FALSE(
      GetClient()->IsReauthBeforeFillingRequiredLegacy(&authenticator));
}

// Test that authentication is not possible if the
// `GetBiometricAvailabilityStatus` returns `kUnavailable` when
// `kBiometricTouchToFill` is enabled.
TEST_F(ChromePasswordManagerClientTest,
       CanUseBiometricAuthAndroidAuthDisabled) {
  // Authentication is always available for automotive.
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP();
  }
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList enabled_features(
      password_manager::features::kBiometricTouchToFill);
  device_reauth::MockDeviceAuthAvailabilityChecker checker;
  ON_CALL(checker, GetBiometricAvailabilityStatus)
      .WillByDefault(Return(BiometricStatus::kUnavailable));
  EXPECT_FALSE(GetClient()->IsReauthBeforeFillingRequired(&checker));
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.BiometricAuthPwdFillAndroid."
      "CanAuthenticateWithBiometricOrScreenLock",
      false, 1);
}

TEST_F(ChromePasswordManagerClientTest,
       CanUseBiometricAuthAndroidAuthDisabled_LegacyAuthenticator) {
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP();
  }
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList enabled_features(
      password_manager::features::kBiometricTouchToFill);
  device_reauth::MockDeviceAuthenticator authenticator;
  ON_CALL(authenticator, GetBiometricAvailabilityStatus)
      .WillByDefault(Return(BiometricStatus::kUnavailable));
  EXPECT_FALSE(
      GetClient()->IsReauthBeforeFillingRequiredLegacy(&authenticator));
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.BiometricAuthPwdFillAndroid."
      "CanAuthenticateWithBiometricOrScreenLock",
      false, 1);
}

// Test that authentication is not possible if the
// `GetBiometricAvailabilityStatus` returns `kBiometricsAvailable`, but the
// `kBiometricReauthBeforePwdFilling` pref is set to false when
// `kBiometricTouchToFill` is enabled.
TEST_F(ChromePasswordManagerClientTest,
       CanUseBiometricAuthAndroidPrefDisabled) {
  // Authentication is always available for automotive.
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP();
  }
  base::test::ScopedFeatureList enabled_features(
      password_manager::features::kBiometricTouchToFill);
  device_reauth::MockDeviceAuthAvailabilityChecker checker;
  ON_CALL(checker, GetBiometricAvailabilityStatus)
      .WillByDefault(Return(BiometricStatus::kBiometricsAvailable));
  EXPECT_FALSE(GetClient()->IsReauthBeforeFillingRequired(&checker));
}

TEST_F(ChromePasswordManagerClientTest,
       CanUseBiometricAuthAndroidPrefDisabled_LegacyAuthenticator) {
  // Authentication is always available for automotive.
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP();
  }
  base::test::ScopedFeatureList enabled_features(
      password_manager::features::kBiometricTouchToFill);
  device_reauth::MockDeviceAuthenticator authenticator;
  ON_CALL(authenticator, GetBiometricAvailabilityStatus)
      .WillByDefault(Return(BiometricStatus::kBiometricsAvailable));
  EXPECT_FALSE(
      GetClient()->IsReauthBeforeFillingRequiredLegacy(&authenticator));
}

// Test that authentication is possible if the `GetBiometricAvailabilityStatus`
// returns `kOnlyLskfAvailable` and the `kBiometricReauthBeforePwdFilling`
// pref is set to true when `kBiometricTouchToFill` is enabled.
TEST_F(ChromePasswordManagerClientTest, CanUseBiometricAuthAndroidAuthEnabled) {
  // Authentication is always available for automotive.
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP();
  }

  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList enabled_features(
      password_manager::features::kBiometricTouchToFill);
  device_reauth::MockDeviceAuthAvailabilityChecker checker;
  profile()->GetTestingPrefService()->SetBoolean(
      password_manager::prefs::kBiometricAuthenticationBeforeFilling, true);
  ON_CALL(checker, GetBiometricAvailabilityStatus)
      .WillByDefault(Return(BiometricStatus::kOnlyLskfAvailable));
  EXPECT_TRUE(GetClient()->IsReauthBeforeFillingRequired(&checker));
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.BiometricAuthPwdFillAndroid."
      "CanAuthenticateWithBiometricOrScreenLock",
      true, 1);
}

TEST_F(ChromePasswordManagerClientTest,
       CanUseBiometricAuthAndroidAuthEnabled_LegacyAuthenticator) {
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP();
  }

  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList enabled_features(
      password_manager::features::kBiometricTouchToFill);
  device_reauth::MockDeviceAuthenticator authenticator;
  profile()->GetTestingPrefService()->SetBoolean(
      password_manager::prefs::kBiometricAuthenticationBeforeFilling, true);
  ON_CALL(authenticator, GetBiometricAvailabilityStatus)
      .WillByDefault(Return(BiometricStatus::kOnlyLskfAvailable));
  EXPECT_TRUE(GetClient()->IsReauthBeforeFillingRequiredLegacy(&authenticator));
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.BiometricAuthPwdFillAndroid."
      "CanAuthenticateWithBiometricOrScreenLock",
      true, 1);
}

// Test that authentication is possible if the `GetBiometricAvailabilityStatus`
// returns `kBiometricsAvailable` on auto regardless of the pref and flag value.
TEST_F(ChromePasswordManagerClientTest,
       CanUseBiometricAuthAndroidAlwaysTrueOnAutomotive) {
  // Authentication is always available for automotive.
  if (!base::android::device_info::is_automotive()) {
    GTEST_SKIP();
  }
  device_reauth::MockDeviceAuthAvailabilityChecker checker;
  ON_CALL(checker, GetBiometricAvailabilityStatus)
      .WillByDefault(Return(BiometricStatus::kBiometricsAvailable));
  EXPECT_TRUE(GetClient()->IsReauthBeforeFillingRequired(&checker));
}

TEST_F(ChromePasswordManagerClientTest,
       CanUseBiometricAuthAndroidAlwaysTrueOnAutomotive_LegacyAuthenticator) {
  // Authentication is always available for automotive.
  if (!base::android::device_info::is_automotive()) {
    GTEST_SKIP();
  }
  device_reauth::MockDeviceAuthenticator authenticator;
  ON_CALL(authenticator, GetBiometricAvailabilityStatus)
      .WillByDefault(Return(BiometricStatus::kBiometricsAvailable));
  EXPECT_TRUE(GetClient()->IsReauthBeforeFillingRequiredLegacy(&authenticator));
}

#else
// Test that authentication is not possible on other platforms.
TEST_F(ChromePasswordManagerClientTest, CanUseBiometricAuth) {
  device_reauth::MockDeviceAuthAvailabilityChecker checker;
  EXPECT_FALSE(GetClient()->IsReauthBeforeFillingRequired(&checker));
}

TEST_F(ChromePasswordManagerClientTest,
       CanUseBiometricAuth_LegacyAuthenticator) {
  device_reauth::MockDeviceAuthenticator authenticator;
  EXPECT_FALSE(
      GetClient()->IsReauthBeforeFillingRequiredLegacy(&authenticator));
}
#endif  // BUILDFLAG(IS_ANDROID)

namespace {

struct SchemeTestCase {
  const char* scheme;
  bool password_manager_works;
};
const SchemeTestCase kSchemeTestCases[] = {
    {url::kHttpScheme, true},
    {url::kHttpsScheme, true},
    {url::kDataScheme, false},

    {"invalid-scheme-i-just-made-up", false},
    {content::kChromeDevToolsScheme, false},
    {content::kChromeUIScheme, false},
    {url::kMailToScheme, false},
};

// Parameterized test that takes a URL scheme as a parameter. Every scheme
// requires a separate test because NavigateAndCommit can be called only once.
class ChromePasswordManagerClientSchemeTest
    : public ChromePasswordManagerClientTest,
      public ::testing::WithParamInterface<const char*> {
 public:
  void SetUp() override {
    ChromePasswordManagerClientTest::SetUp();
    ProfilePasswordStoreFactory::GetInstance()->SetTestingFactory(
        GetBrowserContext(),
        base::BindRepeating(&password_manager::BuildPasswordStoreInterface<
                            content::BrowserContext,
                            password_manager::MockPasswordStoreInterface>));
  }

  static std::vector<const char*> GetSchemes() {
    std::vector<const char*> result;
    for (const SchemeTestCase& test_case : kSchemeTestCases) {
      result.push_back(test_case.scheme);
    }
    return result;
  }
};

TEST_P(ChromePasswordManagerClientSchemeTest,
       SavingAndFillingOnDifferentSchemes) {
  const GURL url(base::StringPrintf("%s://example.org", GetParam()));
  VLOG(0) << url.possibly_invalid_spec();
  NavigateAndCommit(url);
  EXPECT_EQ(url::Origin::Create(url).GetURL(),
            GetClient()->GetLastCommittedOrigin().GetURL());

  auto* it = std::ranges::find_if(kSchemeTestCases, [](auto test_case) {
    return strcmp(test_case.scheme, GetParam()) == 0;
  });
  // If saving isn't allowed it shouldn't be due to the setting, so make
  // sure that is enabled.
  ON_CALL(settings_service(),
          IsSettingEnabled(PasswordManagerSetting::kOfferToSavePasswords))
      .WillByDefault(Return(true));
  ASSERT_FALSE(it == std::end(kSchemeTestCases));
  EXPECT_EQ(it->password_manager_works,
            GetClient()->IsSavingAndFillingEnabled(url::Origin::Create(url)));
  EXPECT_EQ(it->password_manager_works,
            GetClient()->IsFillingEnabled(url::Origin::Create(url)));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ChromePasswordManagerClientSchemeTest,
    ::testing::ValuesIn(ChromePasswordManagerClientSchemeTest::GetSchemes()));

}  // namespace

TEST_F(ChromePasswordManagerClientTest, GetLastCommittedEntryURL_Empty) {
  EXPECT_TRUE(GetClient()->GetLastCommittedOrigin().opaque());
}

TEST_F(ChromePasswordManagerClientTest, GetLastCommittedEntryURL) {
  GURL kUrl(
      "https://accounts.google.com/ServiceLogin?continue="
      "https://passwords.google.com/settings");
  NavigateAndCommit(kUrl);
  EXPECT_EQ(url::Origin::Create(kUrl), GetClient()->GetLastCommittedOrigin());
}

TEST_F(ChromePasswordManagerClientTest, WebUINoLogging) {
  // Make sure that logging is active.
  autofill::LogRouter* log_router =
      password_manager::PasswordManagerLogRouterFactory::GetForBrowserContext(
          profile());
  DummyLogReceiver log_receiver;
  log_router->RegisterReceiver(&log_receiver);

  // But then navigate to a WebUI, there the logging should not be active.
  NavigateAndCommit(GURL("chrome://password-manager-internals/"));

  autofill::LogManager* log_manager = GetClient()->GetCurrentLogManager();
  EXPECT_FALSE(log_manager && log_manager->IsLoggingActive());

  log_router->UnregisterReceiver(&log_receiver);
}

// State transition: Unannotated
TEST_F(ChromePasswordManagerClientTest, AnnotateNavigationEntryUnannotated) {
  NavigateAndCommit(GURL("about:blank"));

  EXPECT_EQ(
      SerializedNavigationEntry::PASSWORD_STATE_UNKNOWN,
      GetPasswordStateFromNavigation(controller().GetLastCommittedEntry()));
}

// State transition: unknown->false
TEST_F(ChromePasswordManagerClientTest, AnnotateNavigationEntryToFalse) {
  NavigateAndCommit(GURL("about:blank"));

  GetClient()->AnnotateNavigationEntry(false);
  EXPECT_EQ(
      SerializedNavigationEntry::NO_PASSWORD_FIELD,
      GetPasswordStateFromNavigation(controller().GetLastCommittedEntry()));
}

// State transition: false->true
TEST_F(ChromePasswordManagerClientTest, AnnotateNavigationEntryToTrue) {
  NavigateAndCommit(GURL("about:blank"));

  GetClient()->AnnotateNavigationEntry(false);
  GetClient()->AnnotateNavigationEntry(true);
  EXPECT_EQ(
      SerializedNavigationEntry::HAS_PASSWORD_FIELD,
      GetPasswordStateFromNavigation(controller().GetLastCommittedEntry()));
}

// State transition: true->false (retains true)
TEST_F(ChromePasswordManagerClientTest, AnnotateNavigationEntryTrueToFalse) {
  NavigateAndCommit(GURL("about:blank"));

  GetClient()->AnnotateNavigationEntry(true);
  GetClient()->AnnotateNavigationEntry(false);
  EXPECT_EQ(
      SerializedNavigationEntry::HAS_PASSWORD_FIELD,
      GetPasswordStateFromNavigation(controller().GetLastCommittedEntry()));
}

TEST_F(ChromePasswordManagerClientTest, CanShowBubbleOnURL) {
  struct TestCase {
    const char* scheme;
    bool can_show_bubble;
  } kTestCases[] = {
      {url::kHttpScheme, true},
      {url::kHttpsScheme, true},
      {url::kDataScheme, true},
      {url::kBlobScheme, true},
      {url::kFileSystemScheme, true},

      {"invalid-scheme-i-just-made-up", false},
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
      {extensions::kExtensionScheme, false},
#endif
      {url::kAboutScheme, false},
      {content::kChromeDevToolsScheme, false},
      {content::kChromeUIScheme, false},
      {url::kJavaScriptScheme, false},
      {url::kMailToScheme, false},
      {content::kViewSourceScheme, false},
  };

  for (const TestCase& test_case : kTestCases) {
    // CanShowBubbleOnURL currently only depends on the scheme.
    GURL url(base::StringPrintf("%s://example.org", test_case.scheme));
    SCOPED_TRACE(url.possibly_invalid_spec());
    EXPECT_EQ(test_case.can_show_bubble,
              ChromePasswordManagerClient::CanShowBubbleOnURL(url));
  }
}

#if !BUILDFLAG(IS_ANDROID)
// Test that the hats service is called with the expected params.
TEST_F(ChromePasswordManagerClientTest, TriggerPersonalizationAndTrustSurvey) {
  MockHatsService* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));
  EXPECT_CALL(*mock_hats_service, CanShowAnySurvey)
      .WillRepeatedly(Return(true));

  constexpr std::string_view kFillingAssistance = "Automatically filled";
  EXPECT_CALL(
      *mock_hats_service,
      LaunchDelayedSurveyForWebContents(
          kHatsSurveyTriggerAutofillPersonalizationAndTrustPasswordFilled, _, _,
          _,
          SurveyStringData{
              {"Filling assistance", std::string(kFillingAssistance)}},
          _, _, _, _, _));

  GetClient()->TriggerPersonalizationAndTrustSurvey(kFillingAssistance);
}

TEST_F(
    ChromePasswordManagerClientTest,
    TriggerPersonalizationAndTrustSurvey_EmptyFillingAssistance_DoNotCallHats) {
  MockHatsService* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  EXPECT_CALL(*mock_hats_service, LaunchDelayedSurveyForWebContents).Times(0);

  GetClient()->TriggerPersonalizationAndTrustSurvey("");
}
#endif

#if BUILDFLAG(FULL_SAFE_BROWSING)
TEST_F(ChromePasswordManagerClientTest,
       VerifyMaybeStartPasswordFieldOnFocusRequestCalled) {
  std::unique_ptr<WebContents> test_web_contents(
      content::WebContentsTester::CreateTestWebContents(
          web_contents()->GetBrowserContext(), nullptr));
  autofill::ChromeAutofillClient::CreateForWebContents(test_web_contents.get());
  MockChromePasswordManagerClient* client =
      MockChromePasswordManagerClient::CreateForWebContentsAndGet(
          test_web_contents.get());
  ON_CALL(*client, GetMainFrameCertStatus()).WillByDefault(Return(0));
  EXPECT_CALL(*client->password_protection_service(),
              MaybeStartPasswordFieldOnFocusRequest)
      .Times(1);
  PasswordManagerClient* mojom_client = client;
  mojom_client->CheckSafeBrowsingReputation(GURL("http://foo.com/submit"),
                                            GURL("http://foo.com/iframe.html"));
}
#endif

TEST_F(ChromePasswordManagerClientTest, MissingUIDelegate) {
  // Checks that the saving fallback methods don't crash if there is no UI
  // delegate. It can happen on ChromeOS login form, for example.
  GURL kUrl("https://example.com/");
  NavigateAndCommit(kUrl);
  PasswordManagerClient* client = GetClient();
  client->ShowManualFallbackForSaving(nullptr, false, false);
  client->HideManualFallbackForSaving();
}

TEST_F(ChromePasswordManagerClientTest, GetActionableError) {
  password_manager::MockPasswordStoreInterface* mock_profile_store =
      static_cast<password_manager::MockPasswordStoreInterface*>(
          GetClient()->GetProfilePasswordStore());
  EXPECT_CALL(*mock_profile_store, GetError)
      .WillRepeatedly(
          Return(password_manager::ActionableError::kTrustedVaultKeyNeeded));
  EXPECT_EQ(password_manager::ActionableError::kTrustedVaultKeyNeeded,
            GetClient()->GetActionableError());

  EXPECT_CALL(*mock_profile_store, GetError)
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  EXPECT_EQ(password_manager::ActionableError::kNoError,
            GetClient()->GetActionableError());
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromePasswordManagerClientTest,
       StartTrustedVaultKeyRetrievalWithoutBrowserDoesNotCrash) {
  base::HistogramTester histogram_tester;
  GetClient()->StartTrustedVaultKeyRetrieval(
      trusted_vault::TrustedVaultUserActionTriggerForUMA::
          kPasswordAutofillDropdown);
  histogram_tester.ExpectTotalCount("Sync.TrustedVaultKeyRetrievalTrigger", 0);
}

TEST_F(ChromePasswordManagerClientTest,
       StartTrustedVaultKeyRetrievalInIncognitoDoesNotRetrieve) {
  std::unique_ptr<content::WebContents> incognito_web_contents(
      content::WebContentsTester::CreateTestWebContents(
          profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true), nullptr));
  autofill::ChromeAutofillClient::CreateForWebContents(
      incognito_web_contents.get());
  ChromePasswordManagerClient::CreateForWebContents(
      incognito_web_contents.get());
  ChromePasswordManagerClient* client =
      ChromePasswordManagerClient::FromWebContents(
          incognito_web_contents.get());
  ASSERT_NE(nullptr, client);

  base::HistogramTester histogram_tester;
  client->StartTrustedVaultKeyRetrieval(
      trusted_vault::TrustedVaultUserActionTriggerForUMA::
          kPasswordAutofillDropdown);
  histogram_tester.ExpectTotalCount("Sync.TrustedVaultKeyRetrievalTrigger", 0);
}

TEST_F(ChromePasswordManagerClientTest,
       StartSyncPassphraseDecryptionWithoutBrowserDoesNotCrash) {
  GetClient()->StartSyncPassphraseDecryption();
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
// Tests that `OnSuggestionsShown()` logs `kShownAlone` for an unlock-only
// popup.
TEST_F(ChromePasswordManagerClientTest,
       OnSuggestionsShown_TrustedVaultPromoShownAlone) {
  NavigateAndCommit(GURL("https://www.foo.com/login.html"));
  ContentAutofillDriver* autofill_driver =
      ContentAutofillDriver::GetForRenderFrameHost(main_rfh());
  ASSERT_TRUE(autofill_driver);

  base::HistogramTester histogram_tester;
  autofill_driver->GetAutofillManager().NotifyObservers(
      &autofill::AutofillManager::Observer::OnSuggestionsShown,
      std::vector<autofill::Suggestion>{autofill::Suggestion(
          autofill::SuggestionType::kPendingStateTrustedVaultError)});
  histogram_tester.ExpectUniqueSample(
      password_manager::kTrustedVaultPromoHistogramName,
      password_manager::FillingReauthPromoShown::kShownAlone, 1);
}

// Tests that `OnSuggestionsShown()` ignores structural and footer items when
// logging `TrustedVaultPromo`.
TEST_F(ChromePasswordManagerClientTest,
       OnSuggestionsShown_TrustedVaultPromoIgnoresNonBodyItems) {
  NavigateAndCommit(GURL("https://www.foo.com/login.html"));
  ContentAutofillDriver* autofill_driver =
      ContentAutofillDriver::GetForRenderFrameHost(main_rfh());
  ASSERT_TRUE(autofill_driver);

  base::HistogramTester histogram_tester;
  autofill_driver->GetAutofillManager().NotifyObservers(
      &autofill::AutofillManager::Observer::OnSuggestionsShown,
      std::vector<autofill::Suggestion>{
          autofill::Suggestion(autofill::SuggestionType::kTitle),
          autofill::Suggestion(autofill::SuggestionType::kSeparator),
          autofill::Suggestion(
              autofill::SuggestionType::kPendingStateTrustedVaultError),
          autofill::Suggestion(autofill::SuggestionType::kManageAddress)});
  histogram_tester.ExpectUniqueSample(
      password_manager::kTrustedVaultPromoHistogramName,
      password_manager::FillingReauthPromoShown::kShownAlone, 1);
}

// Tests that `OnSuggestionsShown()` logs `kShownWithOtherSuggestions` when
// paired with a body suggestion.
TEST_F(ChromePasswordManagerClientTest,
       OnSuggestionsShown_TrustedVaultPromoShownWithOtherSuggestions) {
  NavigateAndCommit(GURL("https://www.foo.com/login.html"));
  ContentAutofillDriver* autofill_driver =
      ContentAutofillDriver::GetForRenderFrameHost(main_rfh());
  ASSERT_TRUE(autofill_driver);

  base::HistogramTester histogram_tester;
  autofill_driver->GetAutofillManager().NotifyObservers(
      &autofill::AutofillManager::Observer::OnSuggestionsShown,
      std::vector<autofill::Suggestion>{
          autofill::Suggestion(autofill::SuggestionType::kAddressEntry),
          autofill::Suggestion(autofill::SuggestionType::kSeparator),
          autofill::Suggestion(
              autofill::SuggestionType::kPendingStateTrustedVaultError),
          autofill::Suggestion(autofill::SuggestionType::kManageAddress)});
  histogram_tester.ExpectUniqueSample(
      password_manager::kTrustedVaultPromoHistogramName,
      password_manager::FillingReauthPromoShown::kShownWithOtherSuggestions, 1);
}

// Tests that `OnSuggestionsShown()` does not log `TrustedVaultPromo` when the
// unlock suggestion is absent.
TEST_F(ChromePasswordManagerClientTest,
       OnSuggestionsShown_TrustedVaultPromoNotRecordedWithoutUnlockItem) {
  NavigateAndCommit(GURL("https://www.foo.com/login.html"));
  ContentAutofillDriver* autofill_driver =
      ContentAutofillDriver::GetForRenderFrameHost(main_rfh());
  ASSERT_TRUE(autofill_driver);

  base::HistogramTester histogram_tester;
  autofill_driver->GetAutofillManager().NotifyObservers(
      &autofill::AutofillManager::Observer::OnSuggestionsShown,
      std::vector<autofill::Suggestion>{
          autofill::Suggestion(autofill::SuggestionType::kAddressEntry)});
  histogram_tester.ExpectTotalCount(
      password_manager::kTrustedVaultPromoHistogramName, 0);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
TEST_F(ChromePasswordManagerClientTest, IsPageEligibleForInlineQrCodeSignin) {
  EXPECT_FALSE(GetClient()->IsPageEligibleForInlineQrCodeSignin());

  DiceTabHelper::CreateForWebContents(web_contents());
  DiceTabHelper* dice_tab_helper =
      DiceTabHelper::FromWebContents(web_contents());
  const GURL kSigninUrl("https://accounts.google.com/signin/chrome/sync");

  dice_tab_helper->InitializeSigninFlow(
      kSigninUrl, signin_metrics::AccessPoint::kSettings,
      signin_metrics::Reason::kSigninPrimaryAccount,
      signin_metrics::PromoAction::PROMO_ACTION_NO_SIGNIN_PROMO, GURL(),
      /*record_signin_started_metrics=*/false, base::DoNothing(),
      base::DoNothing(), base::DoNothing());
  EXPECT_TRUE(GetClient()->IsPageEligibleForInlineQrCodeSignin());

  dice_tab_helper->InitializeSigninFlow(
      kSigninUrl, signin_metrics::AccessPoint::kSettings,
      signin_metrics::Reason::kReauthentication,
      signin_metrics::PromoAction::PROMO_ACTION_NO_SIGNIN_PROMO, GURL(),
      /*record_signin_started_metrics=*/false, base::DoNothing(),
      base::DoNothing(), base::DoNothing());
  EXPECT_FALSE(GetClient()->IsPageEligibleForInlineQrCodeSignin());

  dice_tab_helper->InitializeSigninFlow(
      kSigninUrl, signin_metrics::AccessPoint::kSettings,
      signin_metrics::Reason::kAddSecondaryAccount,
      signin_metrics::PromoAction::PROMO_ACTION_NO_SIGNIN_PROMO, GURL(),
      /*record_signin_started_metrics=*/false, base::DoNothing(),
      base::DoNothing(), base::DoNothing());
  EXPECT_FALSE(GetClient()->IsPageEligibleForInlineQrCodeSignin());
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_ANDROID)
class ChromePasswordManagerClientAndroidTest
    : public ChromePasswordManagerClientTest {
 protected:
  void SetUp() override;

  void CreateManualFillingController(content::WebContents* web_contents);
  void SetUpGenerationPreconditions(const GURL& url);
  MockPasswordAccessoryControllerImpl* SetUpMockPwdAccessoryForClientUse(
      password_manager::PasswordManagerDriver* driver);

  ManualFillingControllerImpl* controller() {
    return ManualFillingControllerImpl::FromWebContents(web_contents());
  }

  MockManualFillingView* view() {
    return static_cast<MockManualFillingView*>(controller()->view());
  }

  void AdvanceClock(const base::TimeDelta& delta) {
    task_environment()->AdvanceClock(delta);
  }

  MockTouchToFillPasswordManagerController*
  MakeMockTouchToFillPasswordManagerController() {
    visibility_controller_ = std::make_unique<
        password_manager::MockKeyboardReplacingSurfaceVisibilityController>();
    auto owned_ttf_controller =
        std::make_unique<MockTouchToFillPasswordManagerController>(
            profile(), visibility_controller_->AsWeakPtr());
    auto* ttf_controller = owned_ttf_controller.get();
    GetClient()->SetTouchToFillPasswordManagerControllerForTesting(
        std::move(owned_ttf_controller));
    return ttf_controller;
  }

  autofill::PasswordSuggestionRequest GetFocusedFieldSuggestionRequest(
      const FormData& form) {
    auto get_field_id = [&form](size_t i) {
      return autofill::FieldGlobalId{
          .frame_token = form.host_frame(),
          .renderer_id = i < form.fields().size()
                             ? form.fields()[i].renderer_id()
                             : autofill::FieldRendererId()};
    };
    return autofill::PasswordSuggestionRequest(
        autofill::TriggeringField(form.fields()[0].global_id(),
                                  autofill::AutofillSuggestionTriggerSource::
                                      kPasswordManagerProcessedFocusedField,
                                  base::i18n::LEFT_TO_RIGHT, u"",
                                  /*show_webauthn_credentials=*/true,
                                  /*show_identity_credentials=*/false,
                                  gfx::RectF()),
        form,
        /*username_field_id=*/get_field_id(0),
        /*password_field_id=*/get_field_id(1));
  }

 private:
  NiceMock<MockPasswordAccessoryController> mock_pwd_controller_;
  NiceMock<MockAddressAccessoryController> mock_address_controller_;
  NiceMock<MockPaymentMethodAccessoryController>
      mock_payment_method_controller_;
  std::unique_ptr<
      password_manager::MockKeyboardReplacingSurfaceVisibilityController>
      visibility_controller_;
};

void ChromePasswordManagerClientAndroidTest::SetUp() {
  ChromePasswordManagerClientTest::SetUp();
  ProfilePasswordStoreFactory::GetInstance()->SetTestingFactory(
      GetBrowserContext(),
      base::BindRepeating(
          &password_manager::BuildPasswordStoreInterface<
              content::BrowserContext, MockPasswordStoreInterface>));
  AccountPasswordStoreFactory::GetInstance()->SetTestingFactory(
      GetBrowserContext(),
      base::BindRepeating(
          &password_manager::BuildPasswordStoreInterface<
              content::BrowserContext, MockPasswordStoreInterface>));
  PasswordManagerSettingsServiceFactory::GetInstance()->SetTestingFactory(
      GetBrowserContext(),
      base::BindRepeating([](content::BrowserContext* context)
                              -> std::unique_ptr<KeyedService> {
        return std::make_unique<
            NiceMock<password_manager::MockPasswordManagerSettingsService>>();
      }));
}

void ChromePasswordManagerClientAndroidTest::CreateManualFillingController(
    content::WebContents* web_contents) {
  ManualFillingControllerImpl::CreateForWebContentsForTesting(
      web_contents, mock_pwd_controller_.AsWeakPtr(),
      mock_address_controller_.AsWeakPtr(),
      mock_payment_method_controller_.AsWeakPtr(),
      std::make_unique<NiceMock<MockManualFillingView>>());
}

void ChromePasswordManagerClientAndroidTest::SetUpGenerationPreconditions(
    const GURL& url) {
  // Navigate to the url of the form.
  NavigateAndCommit(url);

  // Make sure saving passwords is enabled.
  ON_CALL(settings_service(),
          IsSettingEnabled(PasswordManagerSetting::kOfferToSavePasswords))
      .WillByDefault(Return(true));

  // Password sync needs to be enabled for generation
  sync_service()->SetIsUsingExplicitPassphrase(false);
  sync_service()->GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false,
      /*types=*/{syncer::UserSelectableType::kPasswords});

  // Make sure the main frame is focused, so that a focus event on the password
  // field later is considered valid.
  FocusWebContentsOnMainFrame();
}

MockPasswordAccessoryControllerImpl*
ChromePasswordManagerClientAndroidTest::SetUpMockPwdAccessoryForClientUse(
    password_manager::PasswordManagerDriver* driver) {
  // Make a driver supplier, since the password accessory needs one
  base::RepeatingCallback<password_manager::PasswordManagerDriver*(
      content::WebContents*)>
      driver_supplier =
          base::BindLambdaForTesting([=](WebContents*) { return driver; });

  NiceMock<MockManualFillingController> mock_mf_controller;
  std::unique_ptr<MockPasswordAccessoryControllerImpl> mock_pwd_controller =
      std::make_unique<MockPasswordAccessoryControllerImpl>(
          web_contents(), GetClient()->GetCredentialCacheForTesting(),
          mock_mf_controller.AsWeakPtr(), GetClient(),
          std::move(driver_supplier));
  MockPasswordAccessoryControllerImpl* weak_mock_pwd_controller =
      mock_pwd_controller.get();

  // Tie the mock accessory to the `WebContents` so that the client uses is.
  web_contents()->SetUserData(weak_mock_pwd_controller->UserDataKey(),
                              std::move(mock_pwd_controller));

  return weak_mock_pwd_controller;
}

TEST_F(ChromePasswordManagerClientAndroidTest,
       FocusedInputChangedNoFrameFillableField) {
  CreateManualFillingController(web_contents());
  ASSERT_FALSE(web_contents()->GetFocusedFrame());

  ChromePasswordManagerClient* client = GetClient();

  std::unique_ptr<password_manager::ContentPasswordManagerDriver> driver =
      CreateContentPasswordManagerDriver(main_rfh());
  client->FocusedInputChanged(driver.get(), FieldRendererId(123),
                              FocusedFieldType::kFillablePasswordField);

  PasswordGenerationController* pwd_generation_controller =
      PasswordGenerationController::GetIfExisting(web_contents());
  EXPECT_FALSE(pwd_generation_controller);
}

TEST_F(ChromePasswordManagerClientAndroidTest,
       FocusedInputChangedNoFrameNoField) {
  CreateManualFillingController(web_contents());
  std::unique_ptr<password_manager::ContentPasswordManagerDriver> driver =
      CreateContentPasswordManagerDriver(main_rfh());

  // Simulate that an element was focused before as far as the generation
  // controller is concerned.
  PasswordGenerationController* pwd_generation_controller =
      PasswordGenerationController::GetOrCreate(web_contents());
  pwd_generation_controller->FocusedInputChanged(
      /*is_field_eligible_for_generation=*/true, driver->AsWeakPtrImpl());

  ChromePasswordManagerClient* client = GetClient();

  ASSERT_FALSE(web_contents()->GetFocusedFrame());
  ASSERT_TRUE(pwd_generation_controller->GetActiveFrameDriver());
  client->FocusedInputChanged(driver.get(), FieldRendererId(123),
                              FocusedFieldType::kUnknown);

  // Check that the event was processed by the generation controller and that
  // the active frame driver was unset.
  EXPECT_FALSE(pwd_generation_controller->GetActiveFrameDriver());
}

TEST_F(ChromePasswordManagerClientAndroidTest, FocusedInputChangedWrongFrame) {
  ChromePasswordManagerClient* client = GetClient();

  // Set up the main frame.
  NavigateAndCommit(GURL("https://example.com"));
  FocusWebContentsOnMainFrame();
  CreateManualFillingController(web_contents());

  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  std::unique_ptr<password_manager::ContentPasswordManagerDriver> driver =
      CreateContentPasswordManagerDriver(subframe);
  client->FocusedInputChanged(driver.get(), FieldRendererId(123),
                              FocusedFieldType::kFillablePasswordField);

  EXPECT_EQ(ManualFillingControllerImpl::FromWebContents(web_contents())
                ->GetLastFocusedFieldId(),
            autofill::FieldGlobalId());

  PasswordGenerationController* pwd_generation_controller =
      PasswordGenerationController::GetIfExisting(web_contents());

  // Check that no generation controller was created, since this event should be
  // rejected and not passed on to a generation controller.
  EXPECT_FALSE(pwd_generation_controller);
}

TEST_F(ChromePasswordManagerClientAndroidTest, FocusedInputChangedGoodFrame) {
  ChromePasswordManagerClient* client = GetClient();
  CreateManualFillingController(web_contents());

  std::unique_ptr<password_manager::ContentPasswordManagerDriver> driver =
      CreateContentPasswordManagerDriver(main_rfh());
  FocusWebContentsOnMainFrame();
  client->FocusedInputChanged(driver.get(), FieldRendererId(123),
                              FocusedFieldType::kFillablePasswordField);

  EXPECT_EQ(ManualFillingControllerImpl::FromWebContents(web_contents())
                ->GetLastFocusedFieldId(),
            autofill::FieldGlobalId(
                autofill::LocalFrameToken(main_rfh()->GetFrameToken().value()),
                FieldRendererId(123)));

  PasswordGenerationController* pwd_generation_controller =
      PasswordGenerationController::GetIfExisting(web_contents());
  EXPECT_TRUE(pwd_generation_controller);
}

TEST_F(ChromePasswordManagerClientAndroidTest,
       FocusedInputChangedFormsNotFetchedMessagesFeature) {
  FormData observed_form_data = MakePasswordFormData();
  SetUpGenerationPreconditions(observed_form_data.url());

  std::unique_ptr<password_manager::ContentPasswordManagerDriver> driver =
      CreateContentPasswordManagerDriver(main_rfh());

  // Since the test uses a mock store, the consumer won't be called
  // back with results, which simulates the password forms not being fetched
  // before the field is focused.
  driver->GetPasswordManager()->OnPasswordFormsParsed(driver.get(),
                                                      {observed_form_data});

  MockPasswordAccessoryControllerImpl* weak_mock_pwd_controller =
      SetUpMockPwdAccessoryForClientUse(driver.get());

  EXPECT_CALL(*weak_mock_pwd_controller,
              RefreshSuggestionsForField(
                  FocusedFieldType::kFillablePasswordField,
                  /*is_field_eligible_for_manual_generation=*/true));
  GetClient()->FocusedInputChanged(driver.get(),
                                   observed_form_data.fields()[0].renderer_id(),
                                   FocusedFieldType::kFillablePasswordField);
}

// https://crbug.com/346331137: Broken after M4 rollout.
TEST_F(ChromePasswordManagerClientAndroidTest,
       DISABLED_FocusedInputChangedFormsFetchedSplitStores) {
  FormData observed_form_data = MakePasswordFormData();
  SetUpGenerationPreconditions(observed_form_data.url());

  std::unique_ptr<password_manager::ContentPasswordManagerDriver> driver =
      CreateContentPasswordManagerDriver(main_rfh());

  // Simulate credential fetching from the stores.
  MockPasswordStoreInterface* mock_account_store =
      static_cast<MockPasswordStoreInterface*>(
          GetClient()->GetAccountPasswordStore());
  base::WeakPtr<PasswordStoreConsumer> store_consumer;
  EXPECT_CALL(*mock_account_store, GetError)
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  EXPECT_CALL(*mock_account_store, GetLogins(_, _))
      .WillOnce(SaveArg<1>(&store_consumer));

  MockPasswordStoreInterface* mock_profile_store =
      static_cast<MockPasswordStoreInterface*>(
          GetClient()->GetProfilePasswordStore());
  // The consumer for both stores is the same.
  EXPECT_CALL(*mock_profile_store, GetLogins(_, _));

  driver->GetPasswordManager()->OnPasswordFormsParsed(driver.get(),
                                                      {observed_form_data});

  std::vector<PasswordForm> account_store_forms = {MakePasswordForm()};
  store_consumer->OnGetPasswordStoreResultsOrErrorFrom(
      mock_account_store, FromPasswordForms(std::move(account_store_forms)));

  std::vector<PasswordForm> profile_store_forms = {MakePasswordForm()};
  store_consumer->OnGetPasswordStoreResultsOrErrorFrom(
      mock_profile_store, FromPasswordForms(std::move(profile_store_forms)));

  MockPasswordAccessoryControllerImpl* weak_mock_pwd_controller =
      SetUpMockPwdAccessoryForClientUse(driver.get());
  EXPECT_CALL(*weak_mock_pwd_controller,
              RefreshSuggestionsForField(
                  FocusedFieldType::kFillablePasswordField,
                  /*is_field_eligible_for_manual_generation=*/true));
  GetClient()->FocusedInputChanged(driver.get(),
                                   observed_form_data.fields()[0].renderer_id(),
                                   FocusedFieldType::kFillablePasswordField);
}

// https://crbug.com/346331137: Broken after M4 rollout.
TEST_F(ChromePasswordManagerClientAndroidTest,
       DISABLED_FocusedInputChangedFormsFetchedSingleStore) {
  FormData observed_form_data = MakePasswordFormData();
  SetUpGenerationPreconditions(observed_form_data.url());

  std::unique_ptr<password_manager::ContentPasswordManagerDriver> driver =
      CreateContentPasswordManagerDriver(main_rfh());

  // Simulate credential fetching from the store.
  base::WeakPtr<PasswordStoreConsumer> store_consumer;
  MockPasswordStoreInterface* mock_profile_store =
      static_cast<MockPasswordStoreInterface*>(
          GetClient()->GetProfilePasswordStore());

  EXPECT_CALL(*mock_profile_store, GetError)
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));
  EXPECT_CALL(*mock_profile_store, GetLogins(_, _))
      .WillOnce(SaveArg<1>(&store_consumer));
  driver->GetPasswordManager()->OnPasswordFormsParsed(driver.get(),
                                                      {observed_form_data});

  std::vector<PasswordForm> forms = {MakePasswordForm()};
  store_consumer->OnGetPasswordStoreResultsOrErrorFrom(
      mock_profile_store, FromPasswordForms(std::move(forms)));

  MockPasswordAccessoryControllerImpl* weak_mock_pwd_controller =
      SetUpMockPwdAccessoryForClientUse(driver.get());
  EXPECT_CALL(*weak_mock_pwd_controller,
              RefreshSuggestionsForField(
                  FocusedFieldType::kFillablePasswordField,
                  /*is_field_eligible_for_manual_generation=*/true));
  GetClient()->FocusedInputChanged(driver.get(),
                                   observed_form_data.fields()[0].renderer_id(),
                                   FocusedFieldType::kFillablePasswordField);
}

TEST_F(ChromePasswordManagerClientAndroidTest,
       FocusedInputChangeUpdatesCredManReentryUi) {
  FocusWebContentsOnMainFrame();
  std::unique_ptr<password_manager::ContentPasswordManagerDriver> driver =
      CreateContentPasswordManagerDriver(main_rfh());
  MockPasswordAccessoryControllerImpl* weak_mock_pwd_controller =
      SetUpMockPwdAccessoryForClientUse(driver.get());

  EXPECT_CALL(*weak_mock_pwd_controller, UpdateCredManReentryUi);

  GetClient()->FocusedInputChanged(driver.get(), FieldRendererId(123),
                                   FocusedFieldType::kFillablePasswordField);
}

TEST_F(ChromePasswordManagerClientAndroidTest,
       SameDocumentNavigationDoesNotClearCache) {
  auto origin = url::Origin::Create(GURL("https://example.com"));
  std::vector<PasswordForm> forms = {MakePasswordForm()};
  GetClient()
      ->GetCredentialCacheForTesting()
      ->SaveCredentialsAndBlocklistedForOrigin(
          forms, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
          origin);

  // Check that a navigation within the same document does not clear the cache.
  content::MockNavigationHandle handle(web_contents());
  handle.set_is_same_document(true);
  handle.set_has_committed(true);
  handle.set_render_frame_host(main_rfh());
  static_cast<content::WebContentsObserver*>(GetClient())
      ->DidFinishNavigation(&handle);

  EXPECT_FALSE(GetClient()
                   ->GetCredentialCacheForTesting()
                   ->GetCredentialStore(origin)
                   .GetCredentials()
                   .empty());

  // Check that a navigation to a different origin clears the cache.
  NavigateAndCommit(GURL("https://example.org"));
  EXPECT_TRUE(GetClient()
                  ->GetCredentialCacheForTesting()
                  ->GetCredentialStore(origin)
                  .GetCredentials()
                  .empty());
}

TEST_F(ChromePasswordManagerClientAndroidTest, HideFillingUIOnNavigatingAway) {
  CreateManualFillingController(web_contents());
  // Navigate to a URL with a bubble/popup.
  GURL kUrl1("https://example.com/");
  NavigateAndCommit(kUrl1);
  EXPECT_TRUE(ChromePasswordManagerClient::CanShowBubbleOnURL(kUrl1));

  // Navigating away should call Hide.
  EXPECT_CALL(*view(), Hide());
  GURL kUrl2("https://accounts.google.com");
  NavigateAndCommit(kUrl2);
}

TEST_F(ChromePasswordManagerClientAndroidTest,
       FormSubmissionTrackingAfterTouchToLogin_NotStarted) {
  // As tracking is not started yet, no metric reports are expected.
  base::HistogramTester uma_recorder;
  GetClient()->NotifyOnSuccessfulLogin(u"username");
  uma_recorder.ExpectTotalCount(
      "PasswordManager.TouchToFill.TimeToSuccessfulLogin", 0);
  uma_recorder.ExpectTotalCount(
      "PasswordManager.TouchToFill.SuccessfulSubmissionWasObserved", 0);
}

TEST_F(ChromePasswordManagerClientAndroidTest,
       FormSubmissionTrackingAfterTouchToLogin_Resetted) {
  // Tracking started, but was reset before a successful login (e.g. a user
  // manually edited a field).
  base::HistogramTester uma_recorder;
  GetClient()->StartSubmissionTrackingAfterTouchToFill(u"username");
  GetClient()->ResetSubmissionTrackingAfterTouchToFill();
  GetClient()->NotifyOnSuccessfulLogin(u"username");
  uma_recorder.ExpectTotalCount(
      "PasswordManager.TouchToFill.TimeToSuccessfulLogin", 0);
  uma_recorder.ExpectUniqueSample(
      "PasswordManager.TouchToFill.SuccessfulSubmissionWasObserved", false, 1);
}

TEST_F(ChromePasswordManagerClientAndroidTest,
       FormSubmissionTrackingAfterTouchToLogin_AnotherUsername) {
  // Tracking started but a successful login was observed for a wrong
  // username.
  base::HistogramTester uma_recorder;
  GetClient()->StartSubmissionTrackingAfterTouchToFill(u"username");
  GetClient()->NotifyOnSuccessfulLogin(u"another_username");
  uma_recorder.ExpectTotalCount(
      "PasswordManager.TouchToFill.TimeToSuccessfulLogin", 0);
  uma_recorder.ExpectUniqueSample(
      "PasswordManager.TouchToFill.SuccessfulSubmissionWasObserved", false, 1);
}

TEST_F(ChromePasswordManagerClientAndroidTest,
       FormSubmissionTrackingAfterTouchToLogin_StaleTracking) {
  // Tracking started too long ago, ignore a successful login.
  base::HistogramTester uma_recorder;
  GetClient()->StartSubmissionTrackingAfterTouchToFill(u"username");
  AdvanceClock(base::Minutes(2));
  GetClient()->NotifyOnSuccessfulLogin(u"username");
  uma_recorder.ExpectTotalCount(
      "PasswordManager.TouchToFill.TimeToSuccessfulLogin", 0);
  uma_recorder.ExpectUniqueSample(
      "PasswordManager.TouchToFill.SuccessfulSubmissionWasObserved", false, 1);
}

TEST_F(ChromePasswordManagerClientAndroidTest,
       FormSubmissionTrackingAfterTouchToLogin_Succeeded) {
  // Tracking started and a successful login was observed for the correct
  // username recently, expect a metric report.
  base::HistogramTester uma_recorder;
  GetClient()->StartSubmissionTrackingAfterTouchToFill(u"username");
  GetClient()->NotifyOnSuccessfulLogin(u"username");
  uma_recorder.ExpectTotalCount(
      "PasswordManager.TouchToFill.TimeToSuccessfulLogin", 1);
  uma_recorder.ExpectUniqueSample(
      "PasswordManager.TouchToFill.SuccessfulSubmissionWasObserved", true, 1);
  // Should be reported only once.
  GetClient()->NotifyOnSuccessfulLogin(u"username");
  uma_recorder.ExpectTotalCount(
      "PasswordManager.TouchToFill.TimeToSuccessfulLogin", 1);
  uma_recorder.ExpectUniqueSample(
      "PasswordManager.TouchToFill.SuccessfulSubmissionWasObserved", true, 1);
}

TEST_F(ChromePasswordManagerClientAndroidTest,
       RefreshPasswordManagerSettingsIfNeededUPMFeatureEnabled) {
  EXPECT_CALL(settings_service(), RequestSettingsFromBackend);
  GetClient()->RefreshPasswordManagerSettingsIfNeeded();
}

TEST_F(ChromePasswordManagerClientAndroidTest,
       MarkSharedCredentialsAsNotified) {
  GURL kURL = GURL("https://example.com");
  auto origin = url::Origin::Create(kURL);
  auto not_shared = MakePasswordForm();
  not_shared.username_value = u"not_shared";

  auto shared_and_notified = MakePasswordForm();
  shared_and_notified.username_value = u"shared_and_notified";
  shared_and_notified.type = PasswordForm::Type::kReceivedViaSharing;
  shared_and_notified.sharing_notification_displayed = true;

  auto shared_not_notified_profile = MakePasswordForm();
  shared_not_notified_profile.username_value = u"shared_not_notified_profile";
  shared_not_notified_profile.type = PasswordForm::Type::kReceivedViaSharing;
  shared_not_notified_profile.sharing_notification_displayed = false;
  shared_not_notified_profile.in_store = PasswordForm::Store::kProfileStore;

  auto shared_not_notified_account = MakePasswordForm();
  shared_not_notified_account.username_value = u"shared_not_notified_account";
  shared_not_notified_account.type = PasswordForm::Type::kReceivedViaSharing;
  shared_not_notified_account.sharing_notification_displayed = false;
  shared_not_notified_account.in_store = PasswordForm::Store::kAccountStore;

  std::vector<PasswordForm> forms = {not_shared, shared_and_notified,
                                     shared_not_notified_profile,
                                     shared_not_notified_account};
  GetClient()
      ->GetCredentialCacheForTesting()
      ->SaveCredentialsAndBlocklistedForOrigin(
          forms, CredentialCache::IsOriginBlocklisted(false), std::nullopt,
          origin);

  MockPasswordStoreInterface* profile_store =
      static_cast<MockPasswordStoreInterface*>(
          GetClient()->GetProfilePasswordStore());

  MockPasswordStoreInterface* account_store =
      static_cast<MockPasswordStoreInterface*>(
          GetClient()->GetAccountPasswordStore());

  shared_not_notified_profile.sharing_notification_displayed = true;
  shared_not_notified_account.sharing_notification_displayed = true;
  EXPECT_CALL(*profile_store, UpdateLogin(password_manager::EqStoredCredential(
                                              shared_not_notified_profile),
                                          _));
  EXPECT_CALL(*account_store, UpdateLogin(password_manager::EqStoredCredential(
                                              shared_not_notified_account),
                                          _));
  GetClient()->MarkSharedCredentialsAsNotified(origin);
}

#endif  //  BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID)

class FakePasswordCrossDomainConfirmationPopupView
    : public PasswordCrossDomainConfirmationPopupView {
 public:
  explicit FakePasswordCrossDomainConfirmationPopupView(
      base::OnceClosure confirmation_callback)
      : confirmation_callback_(std::move(confirmation_callback)) {}

  void Confirm() { std::move(confirmation_callback_).Run(); }

  MOCK_METHOD(void, Hide, (), (override));
  MOCK_METHOD(bool, OverlapsWithPictureInPictureWindow, (), (const, override));

  base::WeakPtr<PasswordCrossDomainConfirmationPopupView> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  base::OnceClosure confirmation_callback_;
  base::WeakPtrFactory<FakePasswordCrossDomainConfirmationPopupView>
      weak_ptr_factory_{this};
};

TEST_F(ChromePasswordManagerClientTest, ShowCrossDomainConfirmationPopup) {
// This simple method of the web contents repositioning doesn't work on Mac.
// The screen coordinates calculation testing is skipped on this platform, but
// the logic is completely platform independent and is being tested on others.
#if !BUILDFLAG(IS_MAC)
  web_contents()->GetNativeView()->SetBounds(gfx::Rect(100, 100, 1000, 1000));
#endif  // !BUILDFLAG(IS_MAC)

  // Controller requests the focused frame, this call makes sure there is one.
  FocusWebContentsOnMainFrame();

  base::MockRepeatingCallback<
      std::unique_ptr<PasswordCrossDomainConfirmationPopupControllerImpl>()>
      popup_factory;
  auto controller =
      std::make_unique<PasswordCrossDomainConfirmationPopupControllerImpl>(
          web_contents());
  base::MockOnceClosure accepted_callback;
  auto view = std::make_unique<FakePasswordCrossDomainConfirmationPopupView>(
      accepted_callback.Get());
  controller->set_view_factory_for_testing(base::BindRepeating(
      [](FakePasswordCrossDomainConfirmationPopupView* view,
         base::WeakPtr<autofill::AutofillPopupViewDelegate> delegate,
         const GURL& domain, const std::u16string& password_origin,
         base::OnceClosure confirmation_callback,
         base::OnceClosure cancel_callback) { return view->GetWeakPtr(); },
      base::Unretained(view.get())));

  EXPECT_CALL(popup_factory, Run)
      .WillOnce(testing::Return(std::move(controller)));
  GetClient()->set_cross_domain_confirmation_popup_factory_for_testing(
      popup_factory.Get());

  GetClient()->ShowCrossDomainConfirmationPopup(
      gfx::RectF(100, 100), base::i18n::TextDirection::LEFT_TO_RIGHT,
      GURL("https://google.com"), u"google.de", /*show_warning_text=*/false,
      accepted_callback.Get());

  EXPECT_CALL(accepted_callback, Run);
  view->Confirm();
}

class DropFullscreenWebContentsDelegate : public content::WebContentsDelegate {
 public:
  explicit DropFullscreenWebContentsDelegate(base::OnceClosure on_exit)
      : on_exit_(std::move(on_exit)) {}

  content::FullscreenState GetFullscreenState(
      const content::WebContents* web_contents) const override {
    content::FullscreenState state;
    state.target_mode = content::FullscreenMode::kContent;
    return state;
  }

  void ExitFullscreenModeForTab(content::WebContents* web_contents) override {
    if (on_exit_) {
      std::move(on_exit_).Run();
    }
  }

 private:
  base::OnceClosure on_exit_;
};

TEST_F(
    ChromePasswordManagerClientTest,
    AutomaticGenerationAvailable_WebContentsDestroyedWhileExitingFullscreen) {
  const GURL kUrl("https://www.example.com/");
  NavigateAndCommit(kUrl);
  FocusWebContentsOnMainFrame();
  ON_CALL(settings_service(),
          IsSettingEnabled(PasswordManagerSetting::kOfferToSavePasswords))
      .WillByDefault(Return(true));

  mojo::AssociatedRemote<autofill::mojom::PasswordGenerationDriver>
      generation_driver;
  ChromePasswordManagerClient::BindPasswordGenerationDriver(
      generation_driver.BindNewEndpointAndPassDedicatedReceiver(), main_rfh());

  bool exit_fullscreen_called = false;
  DropFullscreenWebContentsDelegate delegate(base::BindLambdaForTesting([&]() {
    exit_fullscreen_called = true;
    DeleteContents();
  }));
  web_contents()->SetDelegate(&delegate);

  FormData form = CreateLoginFormData();
  autofill::password_generation::PasswordGenerationUIData ui_data(
      gfx::RectF(100, 20), /*max_length=*/20, u"password",
      form.fields()[1].renderer_id(),
      /*is_generation_element_password_type=*/true, base::i18n::TextDirection(),
      form, /*input_field_empty=*/false);

  generation_driver->AutomaticGenerationAvailable(ui_data);
  generation_driver.FlushForTesting();

  EXPECT_TRUE(exit_fullscreen_called);
  EXPECT_FALSE(web_contents());
}

TEST_F(ChromePasswordManagerClientTest,
       AutomaticGenerationAvailable_SubframeDetachedWhileExitingFullscreen) {
  const GURL kMainUrl("https://www.example.com/");
  const GURL kSubframeUrl("https://www.example.com/subframe.html");
  NavigateAndCommit(kMainUrl);
  content::RenderFrameHost* subframe =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          kSubframeUrl, content::RenderFrameHostTester::For(main_rfh())
                            ->AppendChild("subframe"));
  FocusWebContentsOnFrame(subframe);
  ON_CALL(settings_service(),
          IsSettingEnabled(PasswordManagerSetting::kOfferToSavePasswords))
      .WillByDefault(Return(true));

  mojo::AssociatedRemote<autofill::mojom::PasswordGenerationDriver>
      generation_driver;
  ChromePasswordManagerClient::BindPasswordGenerationDriver(
      generation_driver.BindNewEndpointAndPassDedicatedReceiver(), subframe);

  bool exit_fullscreen_called = false;
  DropFullscreenWebContentsDelegate delegate(base::BindLambdaForTesting([&]() {
    exit_fullscreen_called = true;
    content::RenderFrameHostTester::For(subframe)->Detach();
  }));
  web_contents()->SetDelegate(&delegate);

  FormData form = CreateLoginFormDataForFrame(subframe);
  autofill::password_generation::PasswordGenerationUIData ui_data(
      gfx::RectF(100, 20), /*max_length=*/20, u"password",
      form.fields()[1].renderer_id(),
      /*is_generation_element_password_type=*/true, base::i18n::TextDirection(),
      form, /*input_field_empty=*/false);

  generation_driver->AutomaticGenerationAvailable(ui_data);
  generation_driver.FlushForTesting();

  EXPECT_TRUE(exit_fullscreen_called);
  ASSERT_TRUE(web_contents());
  EXPECT_FALSE(GetClient()->generation_popup_controller());
  web_contents()->SetDelegate(nullptr);
}
#endif  //  !BUILDFLAG(IS_ANDROID)

// Verifies that binding `PasswordGenerationDriver` from a PDF renderer process
// closes the pipe, keeping `CHECK(driver)` in generation handlers safe.
TEST_F(ChromePasswordManagerClientTest,
       BindPasswordGenerationDriverIgnoredInPdfProcess) {
  auto simulator = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://www.example.com/test.pdf"), web_contents());
  simulator->ReadyToCommit();
  static_cast<content::MockRenderProcessHost*>(
      simulator->GetFinalRenderFrameHost()->GetProcess())
      ->SetIsPdf(true);
  simulator->Commit();

  mojo::AssociatedRemote<autofill::mojom::PasswordGenerationDriver>
      generation_driver;
  ChromePasswordManagerClient::BindPasswordGenerationDriver(
      generation_driver.BindNewEndpointAndPassDedicatedReceiver(), main_rfh());
  generation_driver.FlushForTesting();

  EXPECT_FALSE(generation_driver.is_connected());
}

class ChromePasswordManagerClientPresaveTest
    : public ChromePasswordManagerClientTest {
 protected:
  void SetUp() override {
    ChromePasswordManagerClientTest::SetUp();
    ON_CALL(settings_service(),
            IsSettingEnabled(PasswordManagerSetting::kOfferToSavePasswords))
        .WillByDefault(Return(true));
  }

  password_manager::MockPasswordStoreInterface& profile_store() {
    return *static_cast<password_manager::MockPasswordStoreInterface*>(
        GetClient()->GetProfilePasswordStore());
  }

  FormData ParseSignUpForm(content::RenderFrameHost* rfh,
                           std::u16string username) {
    return ParseSignUpForm(rfh, CreateLoginFormDataForFrame(rfh),
                           std::move(username));
  }

  FormData ParseSignUpForm(content::RenderFrameHost* rfh,
                           std::u16string username,
                           autofill::FormRendererId id) {
    FormData form = CreateLoginFormDataForFrame(rfh);
    form.set_renderer_id(id);
    return ParseSignUpForm(rfh, std::move(form), std::move(username));
  }

  mojo::AssociatedRemote<autofill::mojom::PasswordGenerationDriver>
  BindGenerationDriver(content::RenderFrameHost* rfh) {
    mojo::AssociatedRemote<autofill::mojom::PasswordGenerationDriver> remote;
    ChromePasswordManagerClient::BindPasswordGenerationDriver(
        remote.BindNewEndpointAndPassDedicatedReceiver(), rfh);
    return remote;
  }

  void AcceptGeneration(content::RenderFrameHost* rfh,
                        const FormData& form,
                        std::u16string password) {
    ContentPasswordManagerDriver::GetForRenderFrameHost(rfh)
        ->GeneratedPasswordAccepted(
            form, form.fields()[1].renderer_id(),
            password_manager::PasswordString(std::move(password)));
  }

 private:
  FormData ParseSignUpForm(content::RenderFrameHost* rfh,
                           FormData form,
                           std::u16string username) {
    test_api(form).field(0).set_value(std::move(username));
    test_api(form).field(1).set_autocomplete_attribute("new-password");
    GetClient()->GetPasswordManager()->OnPasswordFormsParsed(
        ContentPasswordManagerDriver::GetForRenderFrameHost(rfh), {form});
    return form;
  }
};

TEST_F(ChromePasswordManagerClientPresaveTest, RejectedWithoutAcceptance) {
  NavigateAndCommit(GURL("https://www.example.com/"));
  FormData form = ParseSignUpForm(main_rfh(), u"mallory");
  auto generation_driver = BindGenerationDriver(main_rfh());

  // Offering generation alone does not authorize presaving.
  GetClient()->GetPasswordManager()->SetGenerationElementAndTypeForForm(
      ContentPasswordManagerDriver::GetForRenderFrameHost(main_rfh()),
      form.renderer_id(), form.fields()[1].renderer_id(),
      autofill::password_generation::PasswordGenerationType::kAutomatic);

  EXPECT_CALL(profile_store(), AddLogin).Times(0);
  generation_driver->PresaveGeneratedPassword(form, u"AttackerPassword!123");
  generation_driver.FlushForTesting();
}

TEST_F(ChromePasswordManagerClientPresaveTest, AcceptedEditedAndRevoked) {
  NavigateAndCommit(GURL("https://www.example.com/"));
  FormData form = ParseSignUpForm(main_rfh(), u"alice");
  auto generation_driver = BindGenerationDriver(main_rfh());

  AcceptGeneration(main_rfh(), form, u"GeneratedPass!123");

  EXPECT_CALL(profile_store(), AddLogin);
  generation_driver->PresaveGeneratedPassword(form, u"GeneratedPass!123");
  generation_driver.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&profile_store());

  EXPECT_CALL(profile_store(), UpdateLoginWithPrimaryKey);
  generation_driver->PresaveGeneratedPassword(form, u"EditedPass!456");
  generation_driver.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&profile_store());

  EXPECT_CALL(profile_store(), RemoveLogin);
  generation_driver->PasswordNoLongerGenerated(form);
  generation_driver.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&profile_store());

  EXPECT_CALL(profile_store(), AddLogin).Times(0);
  generation_driver->PresaveGeneratedPassword(form, u"AfterRollback!789");
  generation_driver.FlushForTesting();
}

TEST_F(ChromePasswordManagerClientPresaveTest, EmptyPasswordReportsBadMessage) {
  NavigateAndCommit(GURL("https://www.example.com/"));
  FormData form = ParseSignUpForm(main_rfh(), u"alice");
  auto generation_driver = BindGenerationDriver(main_rfh());
  AcceptGeneration(main_rfh(), form, u"GeneratedPass!123");

  base::HistogramTester histogram_tester;
  EXPECT_CALL(profile_store(), AddLogin).Times(0);
  generation_driver->PresaveGeneratedPassword(form, u"");
  generation_driver.FlushForTesting();

  histogram_tester.ExpectUniqueSample(
      "Stability.BadMessageTerminated.PasswordManager",
      password_manager::BadMessageReason::
          CPMD_BAD_ORIGIN_NO_GENERATED_PASSWORD_TO_PRESAVE,
      1);
}

TEST_F(ChromePasswordManagerClientPresaveTest,
       RejectedForUnacceptedSiblingForm) {
  NavigateAndCommit(GURL("https://www.example.com/"));
  FormData accepted_form = ParseSignUpForm(main_rfh(), u"alice");
  FormData sibling_form = ParseSignUpForm(main_rfh(), u"mallory");
  auto generation_driver = BindGenerationDriver(main_rfh());

  AcceptGeneration(main_rfh(), accepted_form, u"GeneratedPass!123");

  EXPECT_CALL(profile_store(), AddLogin).Times(0);
  generation_driver->PresaveGeneratedPassword(sibling_form,
                                              u"AttackerOtherForm!123");
  generation_driver.FlushForTesting();
}

TEST_F(ChromePasswordManagerClientPresaveTest, RevokedAfterNavigation) {
  NavigateAndCommit(GURL("https://www.example.com/signup"));
  FormData form = ParseSignUpForm(main_rfh(), u"alice");
  AcceptGeneration(main_rfh(), form, u"GeneratedPass!123");

  // Navigate and parse a form with the same FormRendererId.
  NavigateAndCommit(GURL("https://www.example.com/other"));
  FormData after_nav =
      ParseSignUpForm(main_rfh(), u"alice", form.renderer_id());
  auto generation_driver = BindGenerationDriver(main_rfh());

  EXPECT_CALL(profile_store(), AddLogin).Times(0);
  generation_driver->PresaveGeneratedPassword(after_nav, u"AfterNavPass!123");
  generation_driver.FlushForTesting();
}

TEST_F(ChromePasswordManagerClientPresaveTest, CrossFrameRejected) {
  NavigateAndCommit(GURL("https://www.example.com/"));
  content::RenderFrameHost* subframe =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://www.example.com/subframe.html"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("subframe"));

  FormData subframe_form = ParseSignUpForm(subframe, u"alice");
  FormData main_form =
      ParseSignUpForm(main_rfh(), u"mallory", subframe_form.renderer_id());
  AcceptGeneration(subframe, subframe_form, u"GeneratedPass!123");

  // Presaving from the main frame with the same FormRendererId is rejected.
  auto main_remote = BindGenerationDriver(main_rfh());
  EXPECT_CALL(profile_store(), AddLogin).Times(0);
  main_remote->PresaveGeneratedPassword(main_form, u"CrossFramePass!123");
  main_remote.FlushForTesting();
}

TEST_F(ChromePasswordManagerClientPresaveTest, RevokedAfterSubframeNavigation) {
  NavigateAndCommit(GURL("https://www.example.com/"));
  content::RenderFrameHost* subframe =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://www.example.com/subframe1.html"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("subframe"));

  FormData subframe_form = ParseSignUpForm(subframe, u"alice");
  AcceptGeneration(subframe, subframe_form, u"GeneratedPass!123");

  // Positive control: presaving in the accepted subframe succeeds before nav.
  auto subframe_remote = BindGenerationDriver(subframe);
  EXPECT_CALL(profile_store(), AddLogin);
  subframe_remote->PresaveGeneratedPassword(subframe_form,
                                            u"GeneratedPass!123");
  subframe_remote.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&profile_store());

  // Cross-document navigation in the subframe invalidates its authorization.
  subframe = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://www.example.com/subframe2.html"), subframe);
  FormData after_nav =
      ParseSignUpForm(subframe, u"alice", subframe_form.renderer_id());
  auto after_nav_remote = BindGenerationDriver(subframe);
  EXPECT_CALL(profile_store(), AddLogin).Times(0);
  after_nav_remote->PresaveGeneratedPassword(after_nav,
                                             u"AfterSubframeNav!123");
  after_nav_remote.FlushForTesting();
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(ChromePasswordManagerClientTest,
       ShowAndAcceptCrossDomainConfirmationPopup) {
  AcknowledgeGroupedCredentialSheetControllerTestHelper helper;
  GetClient()->set_cross_domain_confirmation_popup_factory_for_testing(
      base::BindRepeating(
          &AcknowledgeGroupedCredentialSheetControllerTestHelper::
              CreateController,
          base::Unretained(&helper)));

  base::MockOnceClosure accepted_callback;
  // Need to store the returned controller to dismiss the sheet.
  std::unique_ptr<
      password_manager::PasswordCrossDomainConfirmationPopupController>
      controller = GetClient()->ShowCrossDomainConfirmationPopup(
          gfx::RectF(100, 100), base::i18n::TextDirection::LEFT_TO_RIGHT,
          GURL("https://google.com"), u"google.de", /*show_warning_text=*/true,
          accepted_callback.Get());
  EXPECT_CALL(accepted_callback, Run);
  helper.DismissSheet(
      AcknowledgeGroupedCredentialSheetBridge::DismissReason::kAccept);
}

TEST_F(ChromePasswordManagerClientTest,
       ShowAndDeclineCrossDomainConfirmationPopup) {
  AcknowledgeGroupedCredentialSheetControllerTestHelper helper;
  GetClient()->set_cross_domain_confirmation_popup_factory_for_testing(
      base::BindRepeating(
          &AcknowledgeGroupedCredentialSheetControllerTestHelper::
              CreateController,
          base::Unretained(&helper)));

  base::MockOnceClosure accepted_callback;
  // Need to store the returned controller to dismiss the sheet.
  std::unique_ptr<
      password_manager::PasswordCrossDomainConfirmationPopupController>
      controller = GetClient()->ShowCrossDomainConfirmationPopup(
          gfx::RectF(100, 100), base::i18n::TextDirection::LEFT_TO_RIGHT,
          GURL("https://google.com"), u"google.de", /*show_warning_text=*/true,
          accepted_callback.Get());
  EXPECT_CALL(accepted_callback, Run).Times(0);
  helper.DismissSheet(
      AcknowledgeGroupedCredentialSheetBridge::DismissReason::kBack);
}
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
TEST_F(ChromePasswordManagerClientAndroidTest,
       DelaySuggestionsSheetWhenPasskeysPending) {
  webauthn::WebAuthnCredManDelegate::override_cred_man_support_for_testing(
      webauthn::CredManSupport::DISABLED);
  base::test::ScopedFeatureList features(
      password_manager::features::
          kDelaySuggestionsOnAutofocusWaitingForPasskeys);
  CreateManualFillingController(web_contents());

  auto* ttf_controller = MakeMockTouchToFillPasswordManagerController();

  EXPECT_CALL(*ttf_controller, InitData).Times(0);
  EXPECT_CALL(*ttf_controller, Show).Times(0);

  constexpr char kUrl[] = "https://www.foo.com/login.html";
  NavigateAndCommit(GURL(kUrl));
  ContentAutofillDriver* autofill_driver =
      ContentAutofillDriver::GetForRenderFrameHost(main_rfh());
  ASSERT_TRUE(autofill_driver);

  std::vector<FormFieldData> fields = {CreateTestFormField(
      "Username:", "username", "", FormControlType::kInputText, "webauthn")};
  FormData form =
      CreateFormDataForRenderFrameHost(*main_rfh(), std::move(fields));
  {
    autofill::TestAutofillManagerWaiter waiter(
        autofill_driver->GetAutofillManager(),
        {autofill::AutofillManagerEvent::kFormsSeen});
    autofill_driver->renderer_events().FormsSeen(/*updated_forms=*/{form},
                                                 /*removed_forms=*/{});
    ASSERT_TRUE(waiter.Wait(/*num_expected_relevant_events=*/1));
  }

  GetClient()->ShowKeyboardReplacingSurface(
      ContentPasswordManagerDriver::GetForRenderFrameHost(main_rfh()),
      GetFocusedFieldSuggestionRequest(form));

  base::RunLoop().RunUntilIdle();

  std::vector<TouchToFillPasswordManagerView::Credential> credentials{};
  EXPECT_CALL(*ttf_controller, InitData(Eq(credentials), _));
  EXPECT_CALL(*ttf_controller, Show).WillOnce(Return(true));

  // Simulate an empty passkey list being provided.
  ChromeWebAuthnCredentialsDelegateFactory::GetFactory(web_contents())
      ->GetDelegateForFrame(main_rfh())
      ->OnCredentialsReceived(
          std::vector<password_manager::PasskeyCredential>(),
          ChromeWebAuthnCredentialsDelegate::SecurityKeyOrHybridFlowAvailable(
              true));
}

TEST_F(ChromePasswordManagerClientAndroidTest,
       DelaySuggestionsSheetWhenPasskeysPendingTimeOut) {
  webauthn::WebAuthnCredManDelegate::override_cred_man_support_for_testing(
      webauthn::CredManSupport::DISABLED);
  base::test::ScopedFeatureList features(
      password_manager::features::
          kDelaySuggestionsOnAutofocusWaitingForPasskeys);
  CreateManualFillingController(web_contents());

  auto* ttf_controller = MakeMockTouchToFillPasswordManagerController();
  EXPECT_CALL(*ttf_controller, InitData).Times(0);
  EXPECT_CALL(*ttf_controller, Show).Times(0);

  constexpr char kUrl[] = "https://www.foo.com/login.html";
  NavigateAndCommit(GURL(kUrl));
  ContentAutofillDriver* autofill_driver =
      ContentAutofillDriver::GetForRenderFrameHost(main_rfh());
  ASSERT_TRUE(autofill_driver);

  std::vector<FormFieldData> fields = {CreateTestFormField(
      "Username:", "username", "", FormControlType::kInputText, "webauthn")};
  FormData form =
      CreateFormDataForRenderFrameHost(*main_rfh(), std::move(fields));
  {
    autofill::TestAutofillManagerWaiter waiter(
        autofill_driver->GetAutofillManager(),
        {autofill::AutofillManagerEvent::kFormsSeen});
    autofill_driver->renderer_events().FormsSeen(/*updated_forms=*/{form},
                                                 /*removed_forms=*/{});
    ASSERT_TRUE(waiter.Wait(/*num_expected_relevant_events=*/1));
  }

  GetClient()->ShowKeyboardReplacingSurface(
      ContentPasswordManagerDriver::GetForRenderFrameHost(main_rfh()),
      GetFocusedFieldSuggestionRequest(form));

  base::RunLoop().RunUntilIdle();

  base::RunLoop waiter;
  std::vector<TouchToFillPasswordManagerView::Credential> credentials{};
  EXPECT_CALL(*ttf_controller, InitData(Eq(credentials), _));
  EXPECT_CALL(*ttf_controller, Show)
      .WillOnce([&waiter](std::unique_ptr<TouchToFillPasswordManagerDelegate>,
                          webauthn::WebAuthnCredManDelegate*) {
        waiter.Quit();
        return true;
      });

  // Simulate a timeout.
  AdvanceClock(base::Seconds(5));
  waiter.Run();

  EXPECT_CALL(*ttf_controller, InitData).Times(0);
  EXPECT_CALL(*ttf_controller, Show).Times(0);

  // Simulate an empty passkey list being provided. Nothing should happen
  // because the timer has already expired.
  ChromeWebAuthnCredentialsDelegateFactory::GetFactory(web_contents())
      ->GetDelegateForFrame(main_rfh())
      ->OnCredentialsReceived(
          std::vector<password_manager::PasskeyCredential>(),
          ChromeWebAuthnCredentialsDelegate::SecurityKeyOrHybridFlowAvailable(
              true));
}

TEST_F(ChromePasswordManagerClientAndroidTest,
       DelaySuggestionsSheetWhenPasskeysTimerCancelledWhenFocusLost) {
  webauthn::WebAuthnCredManDelegate::override_cred_man_support_for_testing(
      webauthn::CredManSupport::DISABLED);
  base::test::ScopedFeatureList features(
      password_manager::features::
          kDelaySuggestionsOnAutofocusWaitingForPasskeys);
  CreateManualFillingController(web_contents());

  auto* ttf_controller = MakeMockTouchToFillPasswordManagerController();
  EXPECT_CALL(*ttf_controller, InitData).Times(0);
  EXPECT_CALL(*ttf_controller, Show).Times(0);

  constexpr char kUrl[] = "https://www.foo.com/login.html";
  NavigateAndCommit(GURL(kUrl));
  FocusWebContentsOnMainFrame();
  ContentAutofillDriver* autofill_driver =
      ContentAutofillDriver::GetForRenderFrameHost(main_rfh());
  ASSERT_TRUE(autofill_driver);

  std::vector<FormFieldData> fields = {CreateTestFormField(
      "Username:", "username", "", FormControlType::kInputText, "webauthn")};
  FormData form =
      CreateFormDataForRenderFrameHost(*main_rfh(), std::move(fields));
  {
    autofill::TestAutofillManagerWaiter waiter(
        autofill_driver->GetAutofillManager(),
        {autofill::AutofillManagerEvent::kFormsSeen});
    autofill_driver->renderer_events().FormsSeen(/*updated_forms=*/{form},
                                                 /*removed_forms=*/{});
    ASSERT_TRUE(waiter.Wait(/*num_expected_relevant_events=*/1));
  }

  auto* driver =
      ContentPasswordManagerDriver::GetForRenderFrameHost(main_rfh());
  SetUpMockPwdAccessoryForClientUse(driver);
  GetClient()->ShowKeyboardReplacingSurface(
      driver, GetFocusedFieldSuggestionRequest(form));

  GetClient()->FocusedInputChanged(driver, FieldRendererId(123),
                                   FocusedFieldType::kFillablePasswordField);

  // Simulate a timeout. The timer should be cancelled so TTF methods should not
  // be called.
  AdvanceClock(base::Seconds(5));
  base::RunLoop().RunUntilIdle();
}

// Regression test for the passkeys timer when the focus moves to another frame
// before the original frame's blur event arrives: the late blur comes from a
// frame that is no longer focused, but it must still cancel the pending
// Touch-To-Fill sheet for the field that started the timer.
TEST_F(ChromePasswordManagerClientAndroidTest,
       DelaySuggestionsSheetPasskeysTimerCancelledByBlurFromUnfocusedFrame) {
  webauthn::WebAuthnCredManDelegate::override_cred_man_support_for_testing(
      webauthn::CredManSupport::DISABLED);
  base::test::ScopedFeatureList features(
      password_manager::features::
          kDelaySuggestionsOnAutofocusWaitingForPasskeys);
  CreateManualFillingController(web_contents());

  auto* ttf_controller = MakeMockTouchToFillPasswordManagerController();
  EXPECT_CALL(*ttf_controller, InitData).Times(0);
  EXPECT_CALL(*ttf_controller, Show).Times(0);

  constexpr char kUrl[] = "https://www.foo.com/login.html";
  NavigateAndCommit(GURL(kUrl));
  FocusWebContentsOnMainFrame();
  ContentAutofillDriver* autofill_driver =
      ContentAutofillDriver::GetForRenderFrameHost(main_rfh());
  ASSERT_TRUE(autofill_driver);

  std::vector<FormFieldData> fields = {CreateTestFormField(
      "Username:", "username", "", FormControlType::kInputText, "webauthn")};
  FormData form =
      CreateFormDataForRenderFrameHost(*main_rfh(), std::move(fields));
  {
    autofill::TestAutofillManagerWaiter waiter(
        autofill_driver->GetAutofillManager(),
        {autofill::AutofillManagerEvent::kFormsSeen});
    autofill_driver->renderer_events().FormsSeen(/*updated_forms=*/{form},
                                                 /*removed_forms=*/{});
    ASSERT_TRUE(waiter.Wait(/*num_expected_relevant_events=*/1));
  }

  // Frame A (main frame): autofocused field starts the passkeys timer.
  auto* main_driver =
      ContentPasswordManagerDriver::GetForRenderFrameHost(main_rfh());
  SetUpMockPwdAccessoryForClientUse(main_driver);
  GetClient()->ShowKeyboardReplacingSurface(
      main_driver, GetFocusedFieldSuggestionRequest(form));

  // Frame B takes browser-side focus (e.g. the user tapped non-editable
  // content in it), so it never sends a FocusedInputChanged of its own.
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  FocusWebContentsOnFrame(subframe);

  // Frame A's blur arrives late, from a frame that is no longer focused.
  GetClient()->FocusedInputChanged(main_driver, FieldRendererId(123),
                                   FocusedFieldType::kUnknown);

  // Simulate a timeout. The timer must have been cancelled, so TTF methods
  // must not be called.
  AdvanceClock(base::Seconds(5));
  base::RunLoop().RunUntilIdle();
}

TEST_F(ChromePasswordManagerClientAndroidTest,
       DoNotShowKeyboardReplacingSurfaceForInactiveFrame) {
  webauthn::WebAuthnCredManDelegate::override_cred_man_support_for_testing(
      webauthn::CredManSupport::DISABLED);
  CreateManualFillingController(web_contents());

  auto* ttf_controller = MakeMockTouchToFillPasswordManagerController();
  EXPECT_CALL(*ttf_controller, InitData).Times(0);
  EXPECT_CALL(*ttf_controller, Show).Times(0);

  constexpr char kUrl[] = "https://www.foo.com/login.html";
  NavigateAndCommit(GURL(kUrl));

  content::RenderFrameHostWrapper old_rfh(main_rfh());
  ContentAutofillDriver* autofill_driver =
      ContentAutofillDriver::GetForRenderFrameHost(old_rfh.get());
  ASSERT_TRUE(autofill_driver);

  std::vector<FormFieldData> fields = {CreateTestFormField(
      "Username:", "username", "", FormControlType::kInputText, "webauthn")};
  FormData form =
      CreateFormDataForRenderFrameHost(*old_rfh.get(), std::move(fields));
  {
    autofill::TestAutofillManagerWaiter waiter(
        autofill_driver->GetAutofillManager(),
        {autofill::AutofillManagerEvent::kFormsSeen});
    autofill_driver->renderer_events().FormsSeen(/*updated_forms=*/{form},
                                                 /*removed_forms=*/{});
    ASSERT_TRUE(waiter.Wait(/*num_expected_relevant_events=*/1));
  }

  auto* old_driver =
      ContentPasswordManagerDriver::GetForRenderFrameHost(old_rfh.get());

  GetClient()->ShowKeyboardReplacingSurface(
      old_driver, GetFocusedFieldSuggestionRequest(form));

  // Navigate to another site so old_rfh becomes inactive.
  NavigateAndCommit(GURL("https://www.bar.com/page2.html"));
  ASSERT_FALSE(old_rfh.get()->IsActive());

  // Passkeys arrive for the old driver/frame after page navigation.
  ChromeWebAuthnCredentialsDelegateFactory::GetFactory(web_contents())
      ->GetDelegateForFrame(old_rfh.get())
      ->OnCredentialsReceived(
          std::vector<password_manager::PasskeyCredential>(),
          ChromeWebAuthnCredentialsDelegate::SecurityKeyOrHybridFlowAvailable(
              true));
}

TEST_F(ChromePasswordManagerClientAndroidTest,
       DoNotShowKeyboardReplacingSurfaceWhenCannotBeShownOnDeferredArrival) {
  webauthn::WebAuthnCredManDelegate::override_cred_man_support_for_testing(
      webauthn::CredManSupport::DISABLED);
  base::test::ScopedFeatureList features(
      password_manager::features::
          kDelaySuggestionsOnAutofocusWaitingForPasskeys);
  CreateManualFillingController(web_contents());

  auto visibility_controller = std::make_unique<
      password_manager::MockKeyboardReplacingSurfaceVisibilityController>();
  EXPECT_CALL(*visibility_controller, CanBeShown())
      .WillOnce(Return(true))
      .WillRepeatedly(Return(false));
  password_manager::MockKeyboardReplacingSurfaceVisibilityController*
      raw_visibility_controller = visibility_controller.get();
  GetClient()->SetKeyboardReplacingSurfaceVisibilityControllerForTesting(
      std::move(visibility_controller));

  auto owned_ttf_controller =
      std::make_unique<MockTouchToFillPasswordManagerController>(
          profile(), raw_visibility_controller->AsWeakPtr());
  MockTouchToFillPasswordManagerController* ttf_controller =
      owned_ttf_controller.get();
  GetClient()->SetTouchToFillPasswordManagerControllerForTesting(
      std::move(owned_ttf_controller));

  // TTF controller InitData and Show should not be called because CanBeShown()
  // returns false when passkeys arrive.
  EXPECT_CALL(*ttf_controller, InitData).Times(0);
  EXPECT_CALL(*ttf_controller, Show).Times(0);

  constexpr char kUrl[] = "https://www.foo.com/login.html";
  NavigateAndCommit(GURL(kUrl));
  ContentAutofillDriver* autofill_driver =
      ContentAutofillDriver::GetForRenderFrameHost(main_rfh());
  EXPECT_TRUE(autofill_driver);

  std::vector<FormFieldData> fields = {CreateTestFormField(
      "Username:", "username", "", FormControlType::kInputText, "webauthn")};
  FormData form =
      CreateFormDataForRenderFrameHost(*main_rfh(), std::move(fields));
  {
    autofill::TestAutofillManagerWaiter waiter(
        autofill_driver->GetAutofillManager(),
        {autofill::AutofillManagerEvent::kFormsSeen});
    autofill_driver->renderer_events().FormsSeen(/*updated_forms=*/{form},
                                                 /*removed_forms=*/{});
    EXPECT_TRUE(waiter.Wait(/*num_expected_relevant_events=*/1));
  }

  GetClient()->ShowKeyboardReplacingSurface(
      ContentPasswordManagerDriver::GetForRenderFrameHost(main_rfh()),
      GetFocusedFieldSuggestionRequest(form));

  // Passkeys arrive after the surface can no longer be shown.
  ChromeWebAuthnCredentialsDelegateFactory::GetFactory(web_contents())
      ->GetDelegateForFrame(main_rfh())
      ->OnCredentialsReceived(
          /*credentials=*/{},
          ChromeWebAuthnCredentialsDelegate::SecurityKeyOrHybridFlowAvailable(
              true));
}

TEST_F(ChromePasswordManagerClientAndroidTest,
       NotifyUserCredentialsWereLeakedWithNullWindowDoesNotCrash) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;

  web_contents()->WasShown();
  ASSERT_EQ(web_contents()->GetVisibility(), content::Visibility::VISIBLE);
  // Detach from the parent view so there is no top-level WindowAndroid.
  web_contents()->GetNativeView()->RemoveFromParent();
  ASSERT_EQ(web_contents()->GetTopLevelNativeWindow(), nullptr);

  PasswordForm form = MakePasswordForm();
  password_manager::CredentialLeakType leak_type =
      password_manager::CreateLeakType(password_manager::IsSaved(true),
                                       password_manager::IsReused(true),
                                       password_manager::IsSyncing(true));
  GetClient()->NotifyUserCredentialsWereLeaked(
      password_manager::LeakedPasswordDetails(leak_type, std::move(form),
                                              /*in_account_store=*/false));

  histogram_tester.ExpectTotalCount(
      "PasswordManager.LeakDetection.DialogDismissalReason", 0);
  EXPECT_TRUE(
      test_ukm_recorder
          .GetEntriesByName(
              ukm::builders::PasswordManager_LeakWarningDialog::kEntryName)
          .empty());
}

#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
namespace {

using EventInitiatorInfo = ::chrome::cros::reporting::proto::EventInitiatorInfo;

constexpr char kLoginUrl[] = "https://www.example.com/login";
constexpr char kConversationId[] = "conversation-id";

class MockReportingEventRouter
    : public enterprise_connectors::ReportingEventRouter {
 public:
  MockReportingEventRouter()
      : ReportingEventRouter(/*reporting_client=*/nullptr) {}
  ~MockReportingEventRouter() override = default;

  MOCK_METHOD(void,
              OnLoginEvent,
              (const GURL& url,
               bool is_federated,
               const url::SchemeHostPort& federated_origin,
               const std::u16string& username,
               const std::optional<EventInitiatorInfo>& initiator),
              (override));
};

}  // namespace

// Tests that enterprise login events are attributed to the entity acting on
// the tab. Members are declared so that `policy_checker_` and `mock_tab_`
// outlive the profile, whose `ActorKeyedService` refers to both.
class ChromePasswordManagerClientEnterpriseLoginTest
    : public ChromePasswordManagerClientTest {
 public:
  ChromePasswordManagerClientEnterpriseLoginTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{enterprise_connectors::
                                  kEnterpriseGlicActorAttribution},
        /*disabled_features=*/{
            enterprise_connectors::kEnterpriseExtensionActorAttribution,
            enterprise_connectors::kEventReportingCdpAttribution});
  }

  void SetUp() override {
    ChromePasswordManagerClientTest::SetUp();

    enterprise_connectors::ReportingEventRouterFactory::GetInstance()
        ->SetTestingFactory(
            profile(),
            base::BindRepeating([](content::BrowserContext* context)
                                    -> std::unique_ptr<KeyedService> {
              return std::make_unique<NiceMock<MockReportingEventRouter>>();
            }));
    actor::ActorKeyedServiceFactory::GetInstance()->SetTestingFactory(
        profile(), base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
          return std::make_unique<actor::ActorKeyedServiceFake>(
              Profile::FromBrowserContext(context));
        }));

    ON_CALL(mock_tab_, GetProfile).WillByDefault(Return(profile()));
    tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                         &mock_tab_);
    actor::ActorKeyedService::Get(profile())->GetSurfaceRegistry().OnTabCreated(
        mock_tab_);
  }

  MockReportingEventRouter& router() {
    return *static_cast<MockReportingEventRouter*>(
        enterprise_connectors::ReportingEventRouterFactory::
            GetForBrowserContext(profile()));
  }

  // Starts a Gemini in Chrome task that acts on `web_contents()`.
  actor::TaskId StartGlicTask() {
    actor::ActorKeyedService* actor_service =
        actor::ActorKeyedService::Get(profile());
    actor::TaskId task_id = actor_service->CreateTaskForTesting(
        actor::ui::NewMockUiEventDispatcher(),
        actor::TaskSourceInfo(
            actor::TaskSourceInfo::Client::kGlic,
            actor::TaskSourceInfo::Conversation{
                actor::TaskSourceInfo::Conversation::Provider::kGemini,
                kConversationId}),
        &policy_checker_);
    actor_service->GetTask(task_id)->AddActorSurface(
        actor::ActorSurfaceHandle::From(mock_tab_.GetHandle()),
        /*stop_task_on_detach=*/true, base::DoNothing());
    return task_id;
  }

  void ReportLogin() {
    GetClient()->MaybeReportEnterpriseLoginEvent(
        GURL(kLoginUrl), /*is_federated=*/false, url::SchemeHostPort(),
        u"username");
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  actor::MockPolicyChecker policy_checker_{
      actor::EnterprisePolicyChecker::UrlBlockReason::kNotBlocked};
  tabs::MockTabInterface mock_tab_;
};

TEST_F(ChromePasswordManagerClientEnterpriseLoginTest,
       AttributesLoginToActingGlicTask) {
  actor::TaskId task_id = StartGlicTask();

  std::optional<EventInitiatorInfo> initiator;
  EXPECT_CALL(router(), OnLoginEvent(GURL(kLoginUrl), false, _,
                                     std::u16string(u"username"), _))
      .WillOnce(SaveArg<4>(&initiator));
  ReportLogin();

  ASSERT_TRUE(initiator.has_value());
  ASSERT_TRUE(initiator->has_browser_agent_info());
  EXPECT_EQ(::chrome::cros::reporting::proto::BrowserAgentInfo::
                AGENT_TYPE_GEMINI_IN_CHROME,
            initiator->browser_agent_info().agent_type());
  EXPECT_EQ(base::NumberToString(task_id.value()),
            initiator->browser_agent_info().task_id());
  EXPECT_EQ(kConversationId, initiator->browser_agent_info().conversation_id());
}

TEST_F(ChromePasswordManagerClientEnterpriseLoginTest,
       NoInitiatorWithoutActingTask) {
  EXPECT_CALL(router(),
              OnLoginEvent(GURL(kLoginUrl), false, _,
                           std::u16string(u"username"), Eq(std::nullopt)));
  ReportLogin();
}

TEST_F(ChromePasswordManagerClientEnterpriseLoginTest,
       NoInitiatorWhenAttributionDisabled) {
  base::test::ScopedFeatureList disabled;
  disabled.InitAndDisableFeature(
      enterprise_connectors::kEnterpriseGlicActorAttribution);
  StartGlicTask();

  EXPECT_CALL(router(),
              OnLoginEvent(GURL(kLoginUrl), false, _,
                           std::u16string(u"username"), Eq(std::nullopt)));
  ReportLogin();
}
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

class ChromePasswordManagerClientActorTaskTest
    : public ChromePasswordManagerClientTest {
 public:
  void SetUp() override {
    ChromePasswordManagerClientTest::SetUp();

    actor::ActorKeyedServiceFactory::GetInstance()->SetTestingFactory(
        profile(), base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
          return std::make_unique<actor::ActorKeyedServiceFake>(
              Profile::FromBrowserContext(context));
        }));

    ON_CALL(mock_tab_, GetProfile).WillByDefault(Return(profile()));
    tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                         &mock_tab_);
    actor::ActorKeyedService::Get(profile())->GetSurfaceRegistry().OnTabCreated(
        mock_tab_);
  }

  actor::TaskId StartActorTask() {
    actor::ActorKeyedService* actor_service =
        actor::ActorKeyedService::Get(profile());
    actor::TaskId task_id = actor_service->CreateTaskForTesting(
        actor::ui::NewMockUiEventDispatcher(),
        actor::TaskSourceInfo(actor::TaskSourceInfo::Client::kGlic,
                              /*id=*/std::nullopt),
        &policy_checker_);
    actor_service->GetTask(task_id)->AddActorSurface(
        actor::ActorSurfaceHandle::From(mock_tab_.GetHandle()),
        /*stop_task_on_detach=*/true, base::DoNothing());
    return task_id;
  }

 private:
  actor::MockPolicyChecker policy_checker_{
      actor::EnterprisePolicyChecker::UrlBlockReason::kNotBlocked};
  tabs::MockTabInterface mock_tab_;
};

// Tests that `HasActorTaskOnTab()` remains true while an actor task is
// interrupted or paused, and returns false once the task is stopped.
TEST_F(ChromePasswordManagerClientActorTaskTest,
       HasActorTaskOnTabPersistsWhileInterruptedOrPaused) {
  EXPECT_FALSE(GetClient()->IsActorTaskActive());
  EXPECT_FALSE(GetClient()->HasActorTaskOnTab());

  actor::TaskId task_id = StartActorTask();
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(profile());
  actor::ActorTask* task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);

  EXPECT_TRUE(GetClient()->IsActorTaskActive());
  EXPECT_TRUE(GetClient()->HasActorTaskOnTab());

  task->Interrupt(/*retain_user_control=*/true);
  EXPECT_FALSE(GetClient()->IsActorTaskActive());
  EXPECT_TRUE(GetClient()->HasActorTaskOnTab());

  task->Pause(/*from_actor=*/false);
  EXPECT_FALSE(GetClient()->IsActorTaskActive());
  EXPECT_TRUE(GetClient()->HasActorTaskOnTab());

  actor_service->StopTask(task_id,
                          actor::ActorTask::StoppedReason::kTaskComplete);
  EXPECT_FALSE(GetClient()->IsActorTaskActive());
  EXPECT_FALSE(GetClient()->HasActorTaskOnTab());
}
