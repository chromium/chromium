// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>

#include "base/base64url.h"
#include "base/rand_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/password_manager/factories/profile_password_store_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/views/webauthn/authenticator_gpm_pin_sheet_view.h"
#include "chrome/browser/ui/views/webauthn/combined_selector_sheet_view.h"
#include "chrome/browser/ui/views/webauthn/combined_selector_views.h"
#include "chrome/browser/webauthn/enclave_authenticator_browsertest_base.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "chrome/test/interaction/webcontents_interaction_test_util.h"
#include "components/affiliations/core/browser/match_type.h"
#include "components/network_session_configurator/common/network_switches.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/sync/protocol/webauthn_credential_specifics.pb.h"
#include "components/webauthn/core/browser/passkey_model.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "device/fido/public/features.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/view_utils.h"
#include "ui/views/views_switches.h"
#include "ui/views/window/dialog_client_view.h"

// These tests are disabled under MSAN. The enclave subprocess is written in
// Rust and FFI from Rust to C++ doesn't work in Chromium at this time
// (crbug.com/40240570).
#if !defined(MEMORY_SANITIZER)

namespace {

using DeepQuery = WebContentsInteractionTestUtil::DeepQuery;

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTabId);

const char kHostname[] = "www.example.com";
const char kPagePath[] = "/webauthn/get-immediate.html";
const char kUsername[] = "username";
const char kPassword[] = "password";
const char kUser1[] = "user1";
const char kUser2[] = "user2";

const DeepQuery kGetImmediateButton{"#get-immediate-button"};
const DeepQuery kGetImmediateUvRequiredButton{
    "#get-immediate-uv-required-button"};
const DeepQuery kGetImmediateUvDiscouragedButton{
    "#get-immediate-uv-discouraged-button"};
const DeepQuery kGetImmediatePasswordOnlyButton{
    "#get-immediate-password-only-button"};
const DeepQuery kSuccess{"#success-message"};
const DeepQuery kError{"#error-message"};
const DeepQuery kMessage{"#message-container"};

}  // namespace

using Fixture = InteractiveBrowserTestMixin<EnclaveAuthenticatorTestBase>;
class WebAuthnImmediateGetTest : public Fixture {
 public:
  WebAuthnImmediateGetTest() = default;

  ~WebAuthnImmediateGetTest() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    Fixture::SetUpCommandLine(command_line);
    command_line->AppendSwitch(
        views::switches::kDisableInputEventActivationProtectionForTesting);
  }

 protected:
  GURL GetHttpsURL(const std::string& hostname = kHostname,
                   const std::string& relative_url = kPagePath) {
    return https_server_.GetURL(hostname, relative_url);
  }

  auto WaitForElementWithText(const ui::ElementIdentifier& element_id,
                              WebContentsInteractionTestUtil::DeepQuery element,
                              const std::string& expected_substring) {
    DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kElementWithText);
    WebContentsInteractionTestUtil::StateChange state_change;
    state_change.event = kElementWithText;
    state_change.where = element;
    state_change.type = StateChange::Type::kExistsAndConditionTrue;
    state_change.test_function =
        base::StringPrintf("(el) => { return el.innerText.includes('%s'); }",
                           expected_substring.c_str());
    return WaitForStateChange(element_id, state_change);
  }

  auto GetStepsUntilButtonClick(
      const DeepQuery& button_to_click = kGetImmediateButton) {
    return Steps(InstrumentTab(kTabId),
                 NavigateWebContents(kTabId, GetHttpsURL()),
                 WaitForWebContentsReady(kTabId, GetHttpsURL()),
                 ClickElement(kTabId, button_to_click));
  }

  auto GetNotAllowedSteps() {
    return Steps(GetStepsUntilButtonClick(),
                 WaitForElementVisible(kTabId, kError),
                 WaitForElementWithText(kTabId, kMessage, "NotAllowedError"));
  }

  void AddPassword(const std::string& username, const std::string& password) {
    password_manager::PasswordForm form;
    form.username_value = base::ASCIIToUTF16(username);
    form.password_value =
        password_manager::PasswordString(base::ASCIIToUTF16(password));
    form.signon_realm = GetHttpsURL().DeprecatedGetOriginAsURL().spec();
    form.url = GetHttpsURL().DeprecatedGetOriginAsURL();
    form.match_type = affiliations::MatchType::kExact;

    scoped_refptr<password_manager::PasswordStoreInterface> password_store =
        ProfilePasswordStoreFactory::GetForProfile(
            browser()->GetProfile(), ServiceAccessType::IMPLICIT_ACCESS);
    password_store->AddLogin(password_manager::FromPasswordForm(form));
  }

};

IN_PROC_BROWSER_TEST_F(WebAuthnImmediateGetTest,
                       ImmediateMediationNotAllowedNoCredentials) {
  RunTestSequence(GetNotAllowedSteps());
}

IN_PROC_BROWSER_TEST_F(WebAuthnImmediateGetTest,
                       ImmediateMediationNotAllowedIncognito) {
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  ui_test_utils::BrowserActivationWaiter(incognito_browser).WaitForActivation();
  RunTestSequenceInContext(
      BrowserElements::From(incognito_browser)->GetContext(),
      GetNotAllowedSteps());
}

IN_PROC_BROWSER_TEST_F(WebAuthnImmediateGetTest,
                       ImmediateMediationPasswordOnly) {
  AddPassword(kUsername, kPassword);
  RunTestSequence(
      GetStepsUntilButtonClick(kGetImmediatePasswordOnlyButton),
      WaitForShow(CombinedSelectorSheetView::kCombinedSelectorSheetViewId),
      PressButton(views::DialogClientView::kOkButtonElementId),
      WaitForElementVisible(kTabId, kSuccess));
}

IN_PROC_BROWSER_TEST_F(WebAuthnImmediateGetTest,
                       ImmediateMediationPasswordOnlyNotAllowed) {
  RunTestSequence(GetStepsUntilButtonClick(kGetImmediatePasswordOnlyButton),
                  WaitForElementVisible(kTabId, kError),
                  WaitForElementWithText(kTabId, kMessage, "NotAllowedError"));
}

class WebAuthnImmediateGetWithBootstrappedEnclaveTest
    : public WebAuthnImmediateGetTest {
 protected:
  void SetUpOnMainThread() override {
    WebAuthnImmediateGetTest::SetUpOnMainThread();
    SimulateSuccessfulGpmPinCreation("123456");
  }

  void AddPasskey(const std::string& username,
                  base::span<const uint8_t> credential_id) {
    sync_pb::WebauthnCredentialSpecifics passkey;
    CHECK(passkey.ParseFromArray(kTestProtobuf, sizeof(kTestProtobuf)));
    passkey.set_user_name(username);
    passkey.set_user_display_name(username);
    passkey.set_user_id(base::RandBytesAsString(16));
    passkey.set_credential_id(
        std::string(credential_id.begin(), credential_id.end()));
    passkey.set_sync_id(base::RandBytesAsString(16));
    passkey_model().AddNewPasskeyForTesting(passkey);
  }

  auto SelectPasskeyInCombinedSelectorSheet(const std::string& username) {
    return Steps(
        NameDescendantView(
            CombinedSelectorSheetView::kCombinedSelectorSheetViewId,
            "SelectedPasskey",
            base::BindRepeating(
                [](const std::string& username, const views::View* view) {
                  if (!views::IsViewClass<views::RadioButton>(view)) {
                    return false;
                  }
                  // CombinedSelectorRadioButton sets its accessible name.
                  const std::u16string& name =
                      view->GetViewAccessibility().GetCachedName();
                  return name.contains(base::ASCIIToUTF16(username));
                },
                username)),
        CheckView("SelectedPasskey",
                  [](views::View* view) {
                    ui::AXNodeData data;
                    view->GetViewAccessibility().GetAccessibleNodeData(&data);
                    return data.GetIntAttribute(
                               ax::mojom::IntAttribute::kPosInSet) > 0 &&
                           data.GetIntAttribute(
                               ax::mojom::IntAttribute::kSetSize) > 0;
                  }),
        PressButton("SelectedPasskey"));
  }
};

// TODO(crbug.com/422074323): Re-enable this test suite in ChromeOS.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_WebAuthnImmediateGetWithBootstrappedEnclaveTest \
  DISABLED_WebAuthnImmediateGetWithBootstrappedEnclaveTest

class DISABLED_WebAuthnImmediateGetWithBootstrappedEnclaveTest
    : public WebAuthnImmediateGetWithBootstrappedEnclaveTest {};
#else
#define MAYBE_WebAuthnImmediateGetWithBootstrappedEnclaveTest \
  WebAuthnImmediateGetWithBootstrappedEnclaveTest
#endif

IN_PROC_BROWSER_TEST_F(MAYBE_WebAuthnImmediateGetWithBootstrappedEnclaveTest,
                       SinglePasskeyDiscouragedUv) {
  AddTestPasskeyToModel();
  RunTestSequence(
      GetStepsUntilButtonClick(kGetImmediateButton),
      WaitForShow(CombinedSelectorSheetView::kCombinedSelectorSheetViewId),
      PressButton(views::DialogClientView::kOkButtonElementId),
      WaitForElementVisible(kTabId, kSuccess));
}

IN_PROC_BROWSER_TEST_F(MAYBE_WebAuthnImmediateGetWithBootstrappedEnclaveTest,
                       SinglePasskeyUvRequired) {
  AddTestPasskeyToModel();
  RunTestSequence(
      GetStepsUntilButtonClick(kGetImmediateUvRequiredButton),
      WaitForShow(CombinedSelectorSheetView::kCombinedSelectorSheetViewId),
      PressButton(views::DialogClientView::kOkButtonElementId),
      WaitForShow(AuthenticatorGpmPinSheetView::kGpmPinSheetViewId));
  // TODO(crbug.com/422074323): Add more steps to complete the UV flow.
}

IN_PROC_BROWSER_TEST_F(MAYBE_WebAuthnImmediateGetWithBootstrappedEnclaveTest,
                       ImmediateMediationPassword) {
  AddPassword(kUsername, kPassword);
  RunTestSequence(GetNotAllowedSteps());
}

IN_PROC_BROWSER_TEST_F(MAYBE_WebAuthnImmediateGetWithBootstrappedEnclaveTest,
                       ImmediateMediationPasswordAndPasskey) {
  AddPassword(kUsername, kPassword);
  AddTestPasskeyToModel();
  RunTestSequence(
      GetStepsUntilButtonClick(kGetImmediateButton),
      WaitForShow(CombinedSelectorSheetView::kCombinedSelectorSheetViewId),
      PressButton(views::DialogClientView::kOkButtonElementId),
      WaitForElementVisible(kTabId, kSuccess));
}

IN_PROC_BROWSER_TEST_F(MAYBE_WebAuthnImmediateGetWithBootstrappedEnclaveTest,
                       ImmediateMediationTwoPasskeys) {
  // Add a first passkey.
  auto cred_id1 = base::RandBytesAsVector(16);
  AddPasskey(kUser1, cred_id1);

  // Add a second passkey with a different credential ID.
  auto cred_id2 = base::RandBytesAsVector(16);
  AddPasskey(kUser2, cred_id2);

  ASSERT_EQ(
      passkey_model()
          .GetPasskeys(webauthn::PasskeyModel::AnyRp(),
                       webauthn::PasskeyModel::ShadowedCredentials::kInclude)
          .size(),
      2u);

  RunTestSequence(
      GetStepsUntilButtonClick(kGetImmediateButton),
      WaitForShow(CombinedSelectorSheetView::kCombinedSelectorSheetViewId),
      // Select the second passkey.
      SelectPasskeyInCombinedSelectorSheet(kUser2),
      PressButton(views::DialogClientView::kOkButtonElementId),
      WaitForElementVisible(kTabId, kSuccess),
      WaitForElementWithText(
          kTabId, kMessage,
          base::Base64UrlEncode(cred_id2,
                                base::Base64UrlEncodePolicy::OMIT_PADDING)));
}

IN_PROC_BROWSER_TEST_F(MAYBE_WebAuthnImmediateGetWithBootstrappedEnclaveTest,
                       ImmediateMediationPasswordAndPasskeySameName) {
  AddPassword(kUser1, kPassword);
  AddTestPasskeyToModel();
  RunTestSequence(
      GetStepsUntilButtonClick(kGetImmediateButton),
      WaitForShow(CombinedSelectorSheetView::kCombinedSelectorSheetViewId),
      PressButton(views::DialogClientView::kOkButtonElementId),
      WaitForElementVisible(kTabId, kSuccess));
}

#endif  // !defined(MEMORY_SANITIZER)
