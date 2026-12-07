// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/containers/span.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_timeouts.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/browser/password_manager/password_manager_test_base.h"
#include "chrome/browser/password_manager/password_manager_test_util.h"
#include "chrome/browser/password_manager/passwords_navigation_observer.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/trusted_vault/trusted_vault_encryption_keys_tab_helper.h"
#include "chrome/browser/ui/autofill/autofill_popup_controller_impl.h"
#include "chrome/browser/ui/autofill/autofill_popup_controller_impl_test_api.h"
#include "chrome/browser/ui/autofill/autofill_suggestion_controller.h"
#include "chrome/browser/ui/autofill/chrome_autofill_client.h"
#include "chrome/browser/ui/autofill/chrome_autofill_client_test_api.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/autofill/content/browser/content_autofill_driver.h"
#include "components/autofill/core/browser/foundations/autofill_manager.h"
#include "components/autofill/core/browser/metrics/autofill_metrics.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_type.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/password_form_cache.h"
#include "components/password_manager/core/browser/password_form_manager.h"
#include "components/password_manager/core/browser/password_manager_interface.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_store/actionable_error.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/password_suggestion_generator.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync/test/test_sync_user_settings.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/hit_test_region_observer.h"
#include "google_apis/gaia/gaia_urls.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "components/user_manager/user_names.h"  // nogncheck
#endif

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"  // nogncheck
#endif

namespace password_manager {
namespace {

using autofill::Suggestion;
using autofill::SuggestionType;
using ::testing::AllOf;
using ::testing::AssertionFailure;
using ::testing::AssertionResult;
using ::testing::AssertionSuccess;
using ::testing::Contains;
using ::testing::Field;
using ::testing::IsEmpty;

constexpr char kExternalDomain[] = "example.com";
constexpr char kPasswordFormPath[] = "/password/password_form.html";
constexpr char kSignupFormPath[] = "/password/signup_form_new_password.html";

std::string_view GetTestUserEmail() {
#if BUILDFLAG(IS_CHROMEOS)
  return user_manager::kStubUserEmail;
#else
  return "testuser@gmail.com";
#endif
}

// Waits for all `PasswordFormManager`s on `web_contents` to finish their store
// fetches for `expected_path` (including any `HttpPasswordStoreMigrator` HSTS
// query to the network service), so `InformNoSavedCredentials()` / fill data
// has been sent to the renderer before simulated clicks.
[[nodiscard]] AssertionResult WaitForFormManagersFetchCompleted(
    content::WebContents* web_contents,
    std::string_view expected_path) {
  ChromePasswordManagerClient* client =
      ChromePasswordManagerClient::FromWebContents(web_contents);
  if (!client || !client->GetPasswordManager()) {
    return AssertionFailure() << "PasswordManager unavailable";
  }
  const PasswordFormCache* form_cache =
      client->GetPasswordManager()->GetPasswordFormCache();
  if (!form_cache) {
    return AssertionFailure() << "PasswordFormCache unavailable";
  }
  if (!base::test::RunUntil([&]() {
        base::span<const std::unique_ptr<PasswordFormManager>> managers =
            form_cache->GetFormManagers();
        return !managers.empty() &&
               std::ranges::any_of(managers,
                                   [&](const auto& manager) {
                                     return manager->GetURL().path() ==
                                            expected_path;
                                   }) &&
               std::ranges::all_of(managers,
                                   &PasswordFormManager::IsFetchCompleted);
      })) {
    return AssertionFailure()
           << "Timed out waiting for PasswordFormManagers on " << expected_path
           << " to finish fetching";
  }
  return AssertionSuccess();
}

// Waits strictly for `OnAfterAskForValuesToFill()` on `expected_field_id`
// initiated after construction, without matching stale in-flight events or
// unrelated fields.
class AskForValuesToFillWaiter : public autofill::AutofillManager::Observer {
 public:
  AskForValuesToFillWaiter(autofill::AutofillManager& manager,
                           std::string_view expected_field_id)
      : expected_field_id_(base::UTF8ToUTF16(expected_field_id)) {
    observation_.Observe(&manager);
  }

  [[nodiscard]] AssertionResult WaitWithTimeout(base::TimeDelta timeout) {
    if (!observed_ && !aborted_) {
      base::OneShotTimer timer;
      timer.Start(FROM_HERE, timeout, run_loop_.QuitClosure());
      run_loop_.Run();
    }
    if (observed_) {
      return AssertionSuccess();
    }
    if (aborted_) {
      return AssertionFailure()
             << "AutofillManager reset or pending deletion while waiting for "
                "field "
             << expected_field_id_;
    }
    return AssertionFailure()
           << "Timed out waiting for OnAfterAskForValuesToFill() on field "
           << expected_field_id_ << " (OnBeforeAskForValuesToFill matched="
           << target_field_.has_value() << ")";
  }

  // autofill::AutofillManager::Observer:
  void OnBeforeAskForValuesToFill(
      autofill::AutofillManager& manager,
      autofill::FormGlobalId form,
      autofill::FieldGlobalId field,
      const autofill::FormData& form_data) override {
    if (const autofill::FormFieldData* form_field =
            form_data.FindFieldByGlobalId(field);
        form_field && form_field->id_attribute() == expected_field_id_) {
      target_field_ = field;
    }
  }
  void OnAfterAskForValuesToFill(autofill::AutofillManager& manager,
                                 autofill::FormGlobalId form,
                                 autofill::FieldGlobalId field) override {
    if (target_field_ == field) {
      observed_ = true;
      run_loop_.Quit();
    }
  }
  void OnAutofillManagerStateChanged(
      autofill::AutofillManager& manager,
      autofill::AutofillManager::LifecycleState previous,
      autofill::AutofillManager::LifecycleState new_state) override {
    if (new_state ==
            autofill::AutofillManager::LifecycleState::kPendingDeletion ||
        new_state == autofill::AutofillManager::LifecycleState::kPendingReset) {
      observation_.Reset();
      aborted_ = true;
      run_loop_.Quit();
    }
  }

 private:
  const std::u16string expected_field_id_;
  std::optional<autofill::FieldGlobalId> target_field_;
  bool observed_ = false;
  bool aborted_ = false;
  base::RunLoop run_loop_;
  base::ScopedObservation<autofill::AutofillManager,
                          autofill::AutofillManager::Observer>
      observation_{this};
};

class TrustedVaultUnlockSigninInteractiveUiTest
    : public PasswordManagerBrowserTestBase,
      public testing::WithParamInterface<bool> {
 public:
  TrustedVaultUnlockSigninInteractiveUiTest() {
    std::vector<base::test::FeatureRef> disabled_features;
#if BUILDFLAG(IS_MAC)
    // TODO(crbug.com/585197086): Remove once the macOS 26 `NSStatusItem`
    // startup deadlock in sequential 20x flake-endorser runs is resolved.
    disabled_features.push_back(omnibox::kOmniboxEverywhere);
#endif
    feature_list_.InitWithFeatures(
        {features::kPasswordSignInInContextErrorResolution}, disabled_features);
  }

  ~TrustedVaultUnlockSigninInteractiveUiTest() override = default;

  bool IsUnoTest() const { return GetParam(); }

  void SetUpOnMainThread() override {
    PasswordManagerBrowserTestBase::SetUpOnMainThread();
    PasswordFormManager::set_wait_for_server_predictions_for_filling(false);

    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(GetProfile());
    const signin::ConsentLevel consent_level =
        IsUnoTest() ? signin::ConsentLevel::kSignin
                    : signin::ConsentLevel::kSync;
#if BUILDFLAG(IS_CHROMEOS)
    // ChromeOS tests may already have a session stub account in
    // `IdentityManager`; reuse it when present while `TestSyncService` drives
    // UNO vs legacy Sync mode.
    if (!identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
      signin::MakePrimaryAccountAvailable(identity_manager, GetTestUserEmail(),
                                          consent_level);
    }
#else
    signin::MakePrimaryAccountAvailable(identity_manager, GetTestUserEmail(),
                                        consent_level);
#endif
    CoreAccountInfo account_info =
        identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
    GetSyncService().SetSignedIn(consent_level, account_info);
    GetSyncService().GetUserSettings()->SetSelectedTypes(
        /*sync_everything=*/!IsUnoTest(),
        {syncer::UserSelectableType::kPasswords});

    ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  }

  void TearDownOnMainThread() override {
    PasswordFormManager::set_wait_for_server_predictions_for_filling(true);
    PasswordManagerBrowserTestBase::TearDownOnMainThread();
  }

  autofill::ChromeAutofillClient& GetAutofillClient() {
    return CHECK_DEREF(
        autofill::ChromeAutofillClientTestApi::FromWebContents(WebContents()));
  }

  syncer::TestSyncService& GetSyncService() {
    return CHECK_DEREF(static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetForProfile(GetProfile())));
  }

  // `FakePasswordStoreBackend::OnSyncServiceInitialized()` is unimplemented, so
  // mirror `PasswordStoreBuiltInBackend::OnStateChanged()` by setting the error
  // on both the store and `TestSyncService`.
  void SetSimulatedTrustedVaultError() {
    CHECK_DEREF(GetDefaultPasswordStore(GetProfile()))
        .SetError(ActionableError::kTrustedVaultKeyNeeded);
    GetSyncService().SetTrustedVaultKeyRequired(true);
    GetSyncService().FireStateChanged();
  }

  [[nodiscard]] AssertionResult NavigateToForm(
      std::string_view path = kPasswordFormPath) {
    last_clicked_field_id_.clear();
    PasswordsNavigationObserver observer(WebContents());
    observer.SetPathToWaitFor(std::string(path));
    observer.set_wait_for_password_forms_parsed(true);
    GURL url = https_test_server().GetURL(kExternalDomain, path);
    if (!ui_test_utils::NavigateToURL(browser(), url)) {
      return AssertionFailure() << "Failed to navigate to " << url;
    }
    if (!observer.Wait()) {
      return AssertionFailure()
             << "PasswordsNavigationObserver failed for " << url;
    }
    // Wait for `PasswordFormManager`'s async store read (including any
    // `HttpPasswordStoreMigrator` HSTS query), end Blink paint holding, and
    // synchronize hit-test data so simulated clicks after load are not dropped.
    WaitForPasswordStore();
    if (AssertionResult fetch_result =
            WaitForFormManagersFetchCompleted(WebContents(), path);
        !fetch_result) {
      return fetch_result;
    }
    content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(WebContents());
    content::WaitForHitTestData(WebContents()->GetPrimaryMainFrame());
    return AssertionSuccess();
  }

  [[nodiscard]] AssertionResult PrepareElementForClick(
      std::string_view field_id) {
    // Allow blur to dismiss any previously opened popup before focusing a new
    // field so stale suggestions cannot leak across clicks.
    autofill::test_api(GetAutofillClient()).SetKeepPopupOpen(false);
    WebContents()->Focus();
    content::RenderWidgetHostView* rwhv =
        WebContents()->GetRenderWidgetHostView();
    if (!rwhv) {
      return AssertionFailure() << "RenderWidgetHostView unavailable";
    }
    rwhv->Focus();
    if (!content::ExecJs(
            WebContents(),
            content::JsReplace(
                "if (document.activeElement) { document.activeElement.blur(); }"
                "document.getElementById($1)"
                ".scrollIntoView({block: 'center'});",
                field_id))) {
      return AssertionFailure() << "Failed to blur/scroll element " << field_id;
    }
    content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(WebContents());
    content::MainThreadFrameObserver(rwhv->GetRenderWidgetHost()).Wait();
    content::WaitForHitTestData(WebContents()->GetPrimaryMainFrame());

    // `AutofillAgent::ShouldThrottleAskForValuesToFill()` suppresses duplicate
    // `AskForValuesToFill()` queries on the same field within 100ms (see
    // `autofill_flow_test_util.cc`). Wait out the throttle window only when
    // re-clicking the same field (e.g., immediately after tab close and
    // unlock).
    if (last_clicked_field_id_ == field_id) {
      base::RunLoop throttle_loop;
      base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE, throttle_loop.QuitClosure(), base::Milliseconds(150));
      throttle_loop.Run();
    }
    if (!rwhv->HasFocus() || WebContents()->GetFocusedFrame() !=
                                 WebContents()->GetPrimaryMainFrame()) {
      return AssertionFailure()
             << "Primary main frame lost focus before clicking " << field_id;
    }
    return AssertionSuccess();
  }

  [[nodiscard]] AssertionResult ClickFieldAndWaitForAutofillQuery(
      std::string_view field_id) {
    autofill::ContentAutofillDriver* autofill_driver =
        autofill::ContentAutofillDriver::GetForRenderFrameHost(
            WebContents()->GetPrimaryMainFrame());
    if (!autofill_driver) {
      return AssertionFailure() << "ContentAutofillDriver unavailable";
    }
    if (AssertionResult prep = PrepareElementForClick(field_id); !prep) {
      return prep;
    }
    // Keep any shown popup open until inspected or the next click blurs it.
    autofill::test_api(GetAutofillClient()).SetKeepPopupOpen(true);

    AskForValuesToFillWaiter waiter(autofill_driver->GetAutofillManager(),
                                    field_id);
    content::SimulateMouseClickOrTapElementWithId(WebContents(), field_id);
    last_clicked_field_id_ = std::string(field_id);
    if (AssertionResult wait =
            waiter.WaitWithTimeout(TestTimeouts::action_timeout());
        !wait) {
      return wait;
    }

    // Flush the posted `ShowAutofillSuggestions()` task on the UI thread.
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
    return AssertionSuccess();
  }

  [[nodiscard]] AssertionResult FocusFieldAndShowSuggestions(
      std::string_view field_id) {
    if (AssertionResult click = ClickFieldAndWaitForAutofillQuery(field_id);
        !click) {
      return click;
    }
    if (GetAutofillClient().GetAutofillSuggestions().empty()) {
      return AssertionFailure()
             << "Expected non-empty Autofill suggestions on " << field_id;
    }
    return AssertionSuccess();
  }

  std::optional<Suggestion> FindUnlockSuggestion() {
    base::span<const Suggestion> suggestions =
        GetAutofillClient().GetAutofillSuggestions();
    auto it = std::ranges::find(suggestions,
                                SuggestionType::kPendingStateTrustedVaultError,
                                &Suggestion::type);
    return it != suggestions.end() ? std::optional(*it) : std::nullopt;
  }

  [[nodiscard]] AssertionResult AcceptUnlockSuggestion() {
    base::WeakPtr<autofill::AutofillSuggestionController> controller =
        autofill::test_api(GetAutofillClient()).suggestion_controller();
    if (!controller) {
      return AssertionFailure() << "AutofillSuggestionController unavailable";
    }

    autofill::test_api(
        *static_cast<autofill::AutofillPopupControllerImpl*>(controller.get()))
        .DisableThreshold(true);

    const std::vector<Suggestion>& suggestions = controller->GetSuggestions();
    auto it = std::ranges::find(suggestions,
                                SuggestionType::kPendingStateTrustedVaultError,
                                &Suggestion::type);
    if (it == suggestions.end()) {
      return AssertionFailure() << "Unlock suggestion not found in controller";
    }

    controller->AcceptSuggestion(
        static_cast<int>(std::distance(suggestions.begin(), it)),
        autofill::AutofillMetrics::SuggestionAcceptedMethod::kTap,
        /*was_obscured=*/false);
    return AssertionSuccess();
  }

  void VerifyKeyRetrievalTabOpened(
      const base::HistogramTester& histogram_tester) {
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return browser()->GetTabStripModel()->count() == 2; }));

    content::WebContents* new_tab =
        browser()->GetTabStripModel()->GetWebContentsAt(1);
    ASSERT_NE(new_tab, nullptr);
    EXPECT_EQ(new_tab, browser()->GetTabStripModel()->GetActiveWebContents());

    // Verify DOM `window.opener` is not exposed to the recovery tab.
    EXPECT_FALSE(new_tab->HasOpener());
    EXPECT_EQ(new_tab->GetOpener(), nullptr);

    // Verify URL points to Gaia encryption key retrieval.
    GURL expected_retrieval_url =
        GaiaUrls::GetInstance()->SigninChromeSyncKeysRetrievalUrl(
            /*account_index=*/0);
    EXPECT_EQ(new_tab->GetVisibleURL().host(), expected_retrieval_url.host());
    EXPECT_EQ(new_tab->GetVisibleURL().path(), expected_retrieval_url.path());

    // Verify UMA metrics.
    histogram_tester.ExpectUniqueSample(
        "PasswordManager.PasswordDropdownItemSelected",
        metrics_util::PasswordDropdownSelectedOption::kUnlockTrustedVault, 1);
    constexpr auto kExpectedTrigger = trusted_vault::
        TrustedVaultUserActionTriggerForUMA::kPasswordAutofillDropdown;
    histogram_tester.ExpectUniqueSample("Sync.TrustedVaultKeyRetrievalTrigger",
                                        kExpectedTrigger, 1);

    // Verify `TrustedVaultEncryptionKeysTabHelper` recorded the expected
    // trigger on the new tab.
    TrustedVaultEncryptionKeysTabHelper* tab_helper =
        TrustedVaultEncryptionKeysTabHelper::FromWebContents(new_tab);
    ASSERT_NE(tab_helper, nullptr);
    EXPECT_EQ(tab_helper->user_action_trigger(), kExpectedTrigger);
  }

  // Mirrors `PasswordStoreBuiltInBackend::OnStateChanged()` resolution because
  // `FakePasswordStoreBackend::OnSyncServiceInitialized()` is unimplemented.
  [[nodiscard]] AssertionResult SimulateResolutionAndUnlock(
      bool add_credentials) {
    // Close the Gaia tab opened during the retrieval interaction.
    if (browser()->GetTabStripModel()->count() > 1) {
      browser()->GetTabStripModel()->CloseWebContentsAt(
          1, TabCloseTypes::CLOSE_USER_GESTURE);
    }
    if (browser()->GetTabStripModel()->count() != 1) {
      return AssertionFailure()
             << "Expected 1 tab after closing recovery tab, got "
             << browser()->GetTabStripModel()->count();
    }
    if (!ui_test_utils::BringBrowserWindowToFront(browser())) {
      return AssertionFailure() << "Failed to bring browser window to front";
    }
    content::WaitForHitTestData(WebContents()->GetPrimaryMainFrame());

    // Clear errors on `SyncService` and store.
    GetSyncService().SetTrustedVaultKeyRequired(false);
    GetSyncService().FireStateChanged();
    TestPasswordStore& store =
        CHECK_DEREF(GetDefaultPasswordStore(GetProfile()));
    store.SetError(ActionableError::kNoError);

    if (add_credentials) {
      StoredCredential credential;
      credential.url =
          https_test_server().GetURL(kExternalDomain, kPasswordFormPath);
      credential.signon_realm =
          https_test_server().GetURL(kExternalDomain, "/").spec();
      credential.action =
          https_test_server().GetURL(kExternalDomain, "/password/done.html");
      credential.username_value = u"unlocked_alice";
      credential.password_value = PasswordString(u"unlocked_secret123");
      store.AddLogin(std::move(credential));
    }

    // Trigger `UpdateFormManagers()` through sync change callback.
    store.CallSyncEnabledOrDisabledCallbacks();
    WaitForPasswordStore();
    if (AssertionResult fetch_result =
            WaitForFormManagersFetchCompleted(WebContents(), kPasswordFormPath);
        !fetch_result) {
      return fetch_result;
    }
    // Synchronize the frame-associated `PasswordAutofillAgent` Mojo pipe so
    // updated fill data / `InformNoSavedCredentials()` is processed in the
    // renderer before re-clicking the form.
    if (!content::ExecJs(WebContents(), "true")) {
      return AssertionFailure() << "Failed to synchronize renderer frame";
    }
    return AssertionSuccess();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::string last_clicked_field_id_;
};

// Verifies the complete end-to-end user loop with
// `kPasswordSignInInContextErrorResolution`:
// 1. Simulated user state with `kNeedsTrustedVaultKeyForPasswords`.
// 2. Navigate to external domain sign-in form and focus username field.
// 3. Autofill popup shows "Unlock Google Password Manager".
// 4. Accepting opens the Gaia recovery tab without touching form inputs and
//    records UMA.
// 5. Clearing the error triggers `UpdateFormManagers()`, so refocusing shows
//    the unlocked credentials and no error suggestion.
IN_PROC_BROWSER_TEST_P(TrustedVaultUnlockSigninInteractiveUiTest,
                       CompleteUserLoop_UnlockTrustedVault) {
  base::HistogramTester histogram_tester;

  SetSimulatedTrustedVaultError();
  ASSERT_TRUE(NavigateToForm());
  ASSERT_TRUE(FocusFieldAndShowSuggestions("username_field"));

  EXPECT_EQ(GetAutofillClient().GetAutofillSuggestions().size(), 1u);
  std::optional<Suggestion> unlock_suggestion = FindUnlockSuggestion();
  ASSERT_TRUE(unlock_suggestion.has_value());
  EXPECT_EQ(unlock_suggestion->main_text.value,
            l10n_util::GetStringUTF16(
                IDS_PASSWORD_MANAGER_UNLOCK_TRUSTED_VAULT_PROMO));
  EXPECT_EQ(unlock_suggestion->icon, Suggestion::Icon::kGooglePasswordManager);
  histogram_tester.ExpectUniqueSample(kTrustedVaultPromoHistogramName,
                                      FillingReauthPromoShown::kShownAlone, 1);

  ASSERT_TRUE(AcceptUnlockSuggestion());
  ASSERT_NO_FATAL_FAILURE(VerifyKeyRetrievalTabOpened(histogram_tester));
  CheckElementValue("username_field", "");
  CheckElementValue("password_field", "");

  ASSERT_TRUE(SimulateResolutionAndUnlock(/*add_credentials=*/true));
  ASSERT_TRUE(FocusFieldAndShowSuggestions("username_field"));

  const SuggestionType expected_type =
      IsUnoTest() ? SuggestionType::kAccountStoragePasswordEntry
                  : SuggestionType::kPasswordEntry;
  EXPECT_THAT(GetAutofillClient().GetAutofillSuggestions(),
              Contains(AllOf(
                  Field(&Suggestion::type, expected_type),
                  Field(&Suggestion::main_text,
                        Field(&Suggestion::Text::value, u"unlocked_alice")))));
  EXPECT_FALSE(FindUnlockSuggestion().has_value());
  EXPECT_THAT(
      histogram_tester.GetAllSamples(kTrustedVaultPromoHistogramName),
      base::BucketsAre(base::Bucket(FillingReauthPromoShown::kShownAlone, 1),
                       base::Bucket(FillingReauthPromoShown::kNotShown, 1)));
}

// Verifies that resolving the trusted vault error with no saved credentials
// removes the unlock suggestion and shows no password suggestions on refocus
// for both username and password fields.
IN_PROC_BROWSER_TEST_P(TrustedVaultUnlockSigninInteractiveUiTest,
                       UnlockResolution_WithoutCredentials) {
  base::HistogramTester histogram_tester;

  SetSimulatedTrustedVaultError();
  ASSERT_TRUE(NavigateToForm());
  ASSERT_TRUE(FocusFieldAndShowSuggestions("username_field"));

  ASSERT_TRUE(FindUnlockSuggestion().has_value());
  ASSERT_TRUE(AcceptUnlockSuggestion());
  ASSERT_NO_FATAL_FAILURE(VerifyKeyRetrievalTabOpened(histogram_tester));

  ASSERT_TRUE(SimulateResolutionAndUnlock(/*add_credentials=*/false));

  ASSERT_TRUE(ClickFieldAndWaitForAutofillQuery("username_field"));
  EXPECT_THAT(GetAutofillClient().GetAutofillSuggestions(), IsEmpty());

  ASSERT_TRUE(ClickFieldAndWaitForAutofillQuery("password_field"));
  EXPECT_THAT(GetAutofillClient().GetAutofillSuggestions(), IsEmpty());
}

// Verifies password field focus and acceptance (PWM-controlled pipeline).
IN_PROC_BROWSER_TEST_P(TrustedVaultUnlockSigninInteractiveUiTest,
                       UnlockPromoShownAndAcceptedOnPasswordFieldFocus) {
  base::HistogramTester histogram_tester;

  SetSimulatedTrustedVaultError();
  ASSERT_TRUE(NavigateToForm());
  ASSERT_TRUE(FocusFieldAndShowSuggestions("password_field"));

  EXPECT_EQ(GetAutofillClient().GetAutofillSuggestions().size(), 1u);
  std::optional<Suggestion> unlock_suggestion = FindUnlockSuggestion();
  ASSERT_TRUE(unlock_suggestion.has_value());
  EXPECT_EQ(unlock_suggestion->main_text.value,
            l10n_util::GetStringUTF16(
                IDS_PASSWORD_MANAGER_UNLOCK_TRUSTED_VAULT_PROMO));
  EXPECT_EQ(unlock_suggestion->icon, Suggestion::Icon::kGooglePasswordManager);
  histogram_tester.ExpectUniqueSample(kTrustedVaultPromoHistogramName,
                                      FillingReauthPromoShown::kShownAlone, 1);

  ASSERT_TRUE(AcceptUnlockSuggestion());
  ASSERT_NO_FATAL_FAILURE(VerifyKeyRetrievalTabOpened(histogram_tester));
  CheckElementValue("username_field", "");
  CheckElementValue("password_field", "");
}

// Verifies that non-sign-in fields (unrelated text inputs, textareas) and pure
// registration forms (`new-password`) do NOT show the unlock suggestion.
IN_PROC_BROWSER_TEST_P(TrustedVaultUnlockSigninInteractiveUiTest,
                       NonSignInAndSignupForms_NoUnlockPromo) {
  SetSimulatedTrustedVaultError();
  ASSERT_TRUE(NavigateToForm());

  // Extra non-username text field in `extra_field_form` and `<textarea>`.
  ASSERT_TRUE(ClickFieldAndWaitForAutofillQuery("ef_extra"));
  EXPECT_FALSE(FindUnlockSuggestion().has_value());

  ASSERT_TRUE(ClickFieldAndWaitForAutofillQuery("field_without_completion"));
  EXPECT_FALSE(FindUnlockSuggestion().has_value());

  // Pure registration form (`autocomplete="new-password"`), verifying both
  // username (Autofill-merged) and password (PWM-controlled) fields.
  ASSERT_TRUE(NavigateToForm(kSignupFormPath));
  ASSERT_TRUE(ClickFieldAndWaitForAutofillQuery("username_field"));
  EXPECT_THAT(GetAutofillClient().GetAutofillSuggestions(), IsEmpty());

  ASSERT_TRUE(ClickFieldAndWaitForAutofillQuery("password_field"));
  EXPECT_THAT(GetAutofillClient().GetAutofillSuggestions(), IsEmpty());
}

INSTANTIATE_TEST_SUITE_P(All,
                         TrustedVaultUnlockSigninInteractiveUiTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "UNO_AccountStore"
                                             : "LegacySync_ProfileStore";
                         });

}  // namespace
}  // namespace password_manager
