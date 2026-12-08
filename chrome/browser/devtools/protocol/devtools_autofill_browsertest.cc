// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>

#include "base/check_deref.h"
#include "base/containers/to_vector.h"
#include "base/functional/callback.h"
#include "base/i18n/language_tag.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/types/pass_key.h"
#include "build/build_config.h"
#include "chrome/browser/autofill/autofill_uitest_util.h"
#include "chrome/browser/devtools/protocol/devtools_protocol_test_support.h"
#include "chrome/browser/profiles/profile.h"
#include "components/autofill/content/browser/content_autofill_driver.h"
#include "components/autofill/content/browser/test_autofill_client_injector.h"
#include "components/autofill/content/browser/test_autofill_driver_injector.h"
#include "components/autofill/content/browser/test_autofill_manager_injector.h"
#include "components/autofill/content/browser/test_content_autofill_client.h"
#include "components/autofill/content/common/mojom/autofill_driver.mojom.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_i18n_api.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#include "components/autofill/core/browser/field_type_util.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/mock_autofill_manager.h"
#include "components/autofill/core/browser/foundations/mock_autofill_manager_observer.h"
#include "components/autofill/core/browser/foundations/test_autofill_manager_waiter.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/ui/addresses/autofill_address_util.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_data_test_api.h"
#include "components/autofill/core/common/unique_ids.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "content/public/test/render_frame_host_test_support.h"
#include "content/public/test/test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "testing/gmock/include/gmock/gmock.h"

using testing::_;
using testing::Eq;
using testing::Not;
using testing::ResultOf;

namespace autofill {
namespace {

// Asserts that a filled field sent to devtools has `attribute` set with
// `expected_value`.
auto FilledFieldHasAttributeWithValue(const std::string& attribute,
                                      const std::string& expected_value) {
  return ResultOf(
      [&](const base::Value& filled_field) {
        const std::string* value =
            filled_field.GetDict().FindStringByDottedPath(attribute);
        return value ? *value : "";
      },
      Eq(expected_value));
}

// Returns the all `FieldType`s used to build a UI representation of an address.
// These values are the same as the ones used in the settings page and edit
// dialog, furthermore, they depend on a profile's `country_code`.
std::set<FieldType> GetExpectedFieldTypesToBuildAddressUiForCountryCode(
    const std::string& country_code) {
  std::set<FieldType> expected_address_ui_field_types;

  // These types are not part of `AutofillAddressUIComponent`.
  expected_address_ui_field_types.insert(FieldType::ADDRESS_HOME_COUNTRY);
  expected_address_ui_field_types.insert(FieldType::PHONE_HOME_WHOLE_NUMBER);
  expected_address_ui_field_types.insert(FieldType::EMAIL_ADDRESS);

  std::vector<std::vector<AutofillAddressUIComponent>> components;
  GetAddressComponents(country_code, base::i18n::GetKnownLanguageTag("en-US"),
                       /*include_literals=*/false, &components, nullptr);
  for (const std::vector<AutofillAddressUIComponent>& line : components) {
    for (const AutofillAddressUIComponent& component : line) {
      expected_address_ui_field_types.insert(component.field);
    }
  }

  return expected_address_ui_field_types;
}

auto FilledFieldHasAttributeWithValue16(const std::string& attribute,
                                        const std::u16string& expected_value) {
  return FilledFieldHasAttributeWithValue(attribute,
                                          base::UTF16ToUTF8(expected_value));
}

std::string GetProfileInfoFromAddressField(const AutofillProfile profile,
                                           const base::Value& address_field) {
  return base::UTF16ToUTF8(profile.GetInfo(
      TypeNameToFieldType(
          *address_field.GetDict().FindStringByDottedPath("name")),
      base::i18n::GetKnownLanguageTag("en-US")));
}

// Adds waiting capabilities to BrowserAutofillManager.
class TestAutofillManager : public BrowserAutofillManager {
 public:
  explicit TestAutofillManager(ContentAutofillDriver* driver)
      : BrowserAutofillManager(driver) {}

  static TestAutofillManager& GetForRenderFrameHost(
      content::RenderFrameHost* rfh) {
    return static_cast<TestAutofillManager&>(
        ContentAutofillDriver::GetForRenderFrameHost(rfh)
            ->GetAutofillManager());
  }

  [[nodiscard]] testing::AssertionResult WaitForFormsSeen(
      size_t num_awaited_calls) {
    return forms_seen_.Wait(num_awaited_calls);
  }

  const FormStructure* WaitForFormWithNFields(int n) {
    return WaitForMatchingForm(this, base::BindRepeating(
                                         [](int n, const FormStructure& form) {
                                           return form.fields().size() ==
                                                  static_cast<size_t>(n);
                                         },
                                         n));
  }

 private:
  TestAutofillManagerWaiter forms_seen_{*this,
                                        {AutofillManagerEvent::kFormsSeen}};
};

// A `ContentAutofillDriver` that doesn't ask the renderers to extract forms.
// Instead, tests decide when the form extraction is finished.
class MockAutofillDriver : public ContentAutofillDriver {
 public:
  using ContentAutofillDriver::ContentAutofillDriver;

  static MockAutofillDriver& GetForRenderFrameHost(
      content::RenderFrameHost* rfh) {
    return static_cast<MockAutofillDriver&>(
        CHECK_DEREF(ContentAutofillDriver::GetForRenderFrameHost(rfh)));
  }

  MOCK_METHOD(void,
              TriggerFormExtractionInAllFrames,
              (bool force,
               base::OnceCallback<void(bool success)>
                   form_extraction_finished_callback),
              (override));
};

class DevToolsAutofillTestBase : public DevToolsProtocolTestBase {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    DevToolsProtocolTestBase::SetUpCommandLine(command_line);
#if BUILDFLAG(IS_ANDROID)
    // Explicitly enable site isolation so that out-of-process iframe (OOPIF)
    // targets are created on Android (where site isolation is disabled by
    // default), matching desktop behavior for OOPIF tests.
    command_line->AppendSwitch(::switches::kSitePerProcess);
#endif
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
  }

  content::RenderFrameHost* main_frame() {
    return web_contents()->GetPrimaryMainFrame();
  }

  std::string EvaluateAndGetValue(const std::string& expression,
                                  const std::string& unique_context_id,
                                  const std::string& session_id) {
    base::DictValue params;
    params.Set("expression", expression);
    if (!unique_context_id.empty()) {
      params.Set("uniqueContextId", unique_context_id);
    }
    const base::DictValue* result = SendSessionCommand(
        "Runtime.evaluate", std::move(params), session_id, /*wait=*/true);
    return *result->FindStringByDottedPath("result.value");
  }

  int GetBackendNodeIdByIdAttribute(const std::string& id_attribute) {
    return GetBackendNodeIdByIdAttribute(id_attribute, "", "");
  }

  int GetBackendNodeIdByIdAttribute(const std::string& id_attribute,
                                    const std::string& unique_context_id) {
    return GetBackendNodeIdByIdAttribute(id_attribute, unique_context_id, "");
  }

  int GetBackendNodeIdByIdAttribute(const std::string& id_attribute,
                                    const std::string& unique_context_id,
                                    const std::string& session_id) {
    std::string object_id;
    {
      base::DictValue params;
      params.Set("expression", base::StrCat({"document.getElementById('",
                                             id_attribute, "')"}));
      if (!unique_context_id.empty()) {
        params.Set("uniqueContextId", unique_context_id);
      }
      const base::DictValue* result = SendSessionCommand(
          "Runtime.evaluate", std::move(params), session_id, /*wait=*/true);
      object_id = *result->FindStringByDottedPath("result.objectId");
    }

    base::DictValue params;
    params.Set("objectId", object_id);
    const base::DictValue* result = SendSessionCommand(
        "DOM.describeNode", std::move(params), session_id, /*wait=*/true);
    return *result->FindIntByDottedPath("node.backendNodeId");
  }

  std::string GetOOPIFTargetId() {
    base::DictValue params;
    params.Set("discover", true);
    SendCommandSync("Target.setDiscoverTargets", std::move(params));
    std::string frame_target_id;
    while (true) {
      base::DictValue result;
      result = WaitForNotification("Target.targetCreated", true);
      if (*result.FindStringByDottedPath("targetInfo.type") == "iframe") {
        frame_target_id =
            std::string(*result.FindStringByDottedPath("targetInfo.targetId"));
        break;
      }
    }
    return frame_target_id;
  }

  std::string AttachToTarget(const std::string& target_id) {
    base::DictValue params;
    params.Set("targetId", target_id);
    params.Set("flatten", true);
    SendCommandSync("Target.attachToTarget", std::move(params));
    return CHECK_DEREF(CHECK_DEREF(result()).FindString("sessionId"));
  }

  base::DictValue GetTestCreditCard() {
    base::DictValue card;
    card.Set("number", "4444444444444444");
    card.Set("name", "John Smith");
    card.Set("expiryMonth", "01");
    card.Set("expiryYear", "2030");
    card.Set("cvc", "123");
    return card;
  }

  AutofillProfile CreateTestProfile() {
    AutofillProfile profile = test::GetFullProfile();
    AddTestProfile(
        Profile::FromBrowserContext(web_contents()->GetBrowserContext()),
        profile);
    return profile;
  }

  FormGlobalId form_id() {
    return {LocalFrameToken(*main_frame()->GetFrameToken()),
            FormRendererId(123)};
  }

  base::DictValue GetFilledOutForm(const std::string& unique_context_id) {
    return GetFilledOutForm(unique_context_id, "");
  }

  base::DictValue GetFilledOutForm(const std::string& unique_context_id,
                                   const std::string& session_id) {
    base::DictValue card;
    card.Set("number",
             EvaluateAndGetValue(
                 "document.getElementById('CREDIT_CARD_NUMBER').value",
                 unique_context_id, session_id));
    card.Set("name",
             EvaluateAndGetValue(
                 "document.getElementById('CREDIT_CARD_NAME_FULL').value",
                 unique_context_id, session_id));
    card.Set("expiryMonth",
             EvaluateAndGetValue(
                 "document.getElementById('CREDIT_CARD_EXP_MONTH').value",
                 unique_context_id, session_id));
    card.Set(
        "expiryYear",
        EvaluateAndGetValue(
            "document.getElementById('CREDIT_CARD_EXP_4_DIGIT_YEAR').value",
            unique_context_id, session_id));
    // CVC is not filled out in the form.
    card.Set("cvc", "123");
    return card;
  }

 private:
  test::AutofillBrowserTestEnvironment autofill_test_environment_;
};

class DevToolsAutofillTest : public DevToolsAutofillTestBase {
 public:
  TestAutofillManager& main_autofill_manager() {
    return TestAutofillManager::GetForRenderFrameHost(main_frame());
  }

 private:
  TestAutofillManagerInjector<TestAutofillManager> autofill_manager_injector_;
};

// Lets tests decide when the form extraction that `Autofill.trigger` waits for
// is finished. The param determines if the RenderFrameHost of a detached frame
// is left in pending deletion, rather than being deleted.
class DevToolsAutofillFormExtractionTest
    : public DevToolsAutofillTestBase,
      public testing::WithParamInterface<bool> {
 public:
  bool leave_in_pending_deletion() const { return GetParam(); }

 private:
  TestAutofillDriverInjector<testing::NiceMock<MockAutofillDriver>>
      autofill_driver_injector_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         DevToolsAutofillFormExtractionTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "PendingDeletion" : "Deleted";
                         });

// Simulates AndroidAutofillManager by inheriting directly from AutofillManager
// (rather than BrowserAutofillManager) and parsing forms so AutofillHandler
// finds cached fields before dispatching.
class PlatformAutofillManager : public testing::NiceMock<MockAutofillManager> {
 public:
  explicit PlatformAutofillManager(ContentAutofillDriver* driver)
      : testing::NiceMock<MockAutofillManager>(driver) {
    ON_CALL(*this, ShouldParseForms()).WillByDefault(testing::Return(true));
  }

  static PlatformAutofillManager& GetForRenderFrameHost(
      content::RenderFrameHost* rfh) {
    return static_cast<PlatformAutofillManager&>(
        CHECK_DEREF(ContentAutofillDriver::GetForRenderFrameHost(rfh))
            .GetAutofillManager());
  }

  [[nodiscard]] testing::AssertionResult WaitForFormsSeen(
      size_t num_awaited_calls) {
    return forms_seen_.Wait(num_awaited_calls);
  }

 private:
  TestAutofillManagerWaiter forms_seen_{*this,
                                        {AutofillManagerEvent::kFormsSeen}};
};

class PlatformAutofillTestClient : public TestContentAutofillClient {
 public:
  using TestContentAutofillClient::TestContentAutofillClient;

  bool UsesPlatformAutofill() const override { return true; }

  std::unique_ptr<AutofillManager> CreateManager(
      base::PassKey<ContentAutofillDriver> pass_key,
      ContentAutofillDriver& driver) override {
    return std::make_unique<PlatformAutofillManager>(&driver);
  }
};

class DevToolsAutofillPlatformAutofillTest : public DevToolsAutofillTestBase {
 public:
  PlatformAutofillManager& main_autofill_manager() {
    return PlatformAutofillManager::GetForRenderFrameHost(main_frame());
  }

 private:
  TestAutofillClientInjector<PlatformAutofillTestClient>
      autofill_client_injector_;
};

IN_PROC_BROWSER_TEST_F(DevToolsAutofillTest, SetAddresses) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url(
      embedded_test_server()->GetURL("/autofill_creditcard_form.html"));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
  Attach();

  EXPECT_TRUE(main_autofill_manager().WaitForFormsSeen(1));

  base::DictValue address_1_fields;
  address_1_fields.Set("name", "ADDRESS_HOME_LINE1");
  address_1_fields.Set("value", "Erika-mann");
  base::DictValue address_1;
  base::ListValue fields;
  fields.Append(std::move(address_1_fields));
  address_1.Set("fields", std::move(fields));

  base::DictValue address_2_fields;
  address_2_fields.Set("name", "ADDRESS_HOME_LINE2");
  address_2_fields.Set("value", "Faria lima");
  base::DictValue address_2;
  base::ListValue fields_2;
  fields_2.Append(std::move(address_2_fields));
  address_2.Set("fields", std::move(fields_2));

  base::ListValue test_addresses;
  test_addresses.Append(std::move(address_1));
  test_addresses.Append(std::move(address_2));

  base::DictValue params;
  params.Set("addresses", std::move(test_addresses));

  SendCommandSync("Autofill.setAddresses", std::move(params));

  base::span<const AutofillProfile> res =
      main_autofill_manager().client().GetTestAddresses();
  ASSERT_EQ(res.size(), 2u);
  ASSERT_EQ(res[0].GetAddress().GetRawInfo(FieldType::ADDRESS_HOME_LINE1),
            u"Erika-mann");
  ASSERT_EQ(res[1].GetAddress().GetRawInfo(FieldType::ADDRESS_HOME_LINE2),
            u"Faria lima");
}

// Tests that `Autofill.setAddresses` skips the address types that the profile
// can't store, like `Autofill.trigger` does, and fails for other types.
IN_PROC_BROWSER_TEST_F(DevToolsAutofillTest, SetAddressesWithUnsupportedTypes) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_test_server()->GetURL("/autofill_creditcard_form.html")));
  Attach();

  EXPECT_TRUE(main_autofill_manager().WaitForFormsSeen(1));

  auto set_us_address_with_field = [&](std::string_view name,
                                       std::string_view value) {
    base::DictValue params;
    params.Set(
        "addresses",
        base::ListValue().Append(base::DictValue().Set(
            "fields",
            base::ListValue()
                .Append(base::DictValue()
                            .Set("name", "ADDRESS_HOME_COUNTRY")
                            .Set("value", "US"))
                .Append(base::DictValue()
                            .Set("name", "ADDRESS_HOME_CITY")
                            .Set("value", "Mountain View"))
                .Append(
                    base::DictValue().Set("name", name).Set("value", value)))));
    SendCommandSync("Autofill.setAddresses", std::move(params));
  };

  // The US address model has no landmark, and the parts of a phone number can't
  // be set at all.
  for (std::string_view name :
       {"ADDRESS_HOME_LANDMARK", "PHONE_HOME_COUNTRY_CODE"}) {
    SCOPED_TRACE(name);
    set_us_address_with_field(name, "1");
    ASSERT_TRUE(result()) << *error()->FindStr("message");
    base::span<const AutofillProfile> test_addresses =
        main_autofill_manager().client().GetTestAddresses();
    ASSERT_EQ(test_addresses.size(), 1u);
    EXPECT_EQ(test_addresses[0].GetRawInfo(ADDRESS_HOME_CITY),
              u"Mountain View");
  }

  // Non-address types fail, and leave the test addresses unchanged.
  set_us_address_with_field("LOYALTY_MEMBERSHIP_ID", "1234567890");
  ASSERT_TRUE(error());
  EXPECT_EQ(error()->FindStr("message"), "Invalid address fields");
  EXPECT_EQ(main_autofill_manager().client().GetTestAddresses().size(), 1u);
}

IN_PROC_BROWSER_TEST_F(DevToolsAutofillTest, TriggerCreditCardInIframe) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url(embedded_test_server()->GetURL(
      "/autofill_creditcard_form_in_iframe.html"));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
  Attach();

  EXPECT_TRUE(main_autofill_manager().WaitForFormsSeen(1));

  std::string frame_id;
  {
    const base::DictValue* result = SendCommandSync("Page.getFrameTree");
    const base::ListValue* frames =
        result->FindListByDottedPath("frameTree.childFrames");
    const base::DictValue* frame_dict = frames->front().GetIfDict();
    frame_id = *frame_dict->FindStringByDottedPath("frame.id");
  }

  std::string unique_context_id;
  {
    base::DictValue command_params;
    SendCommandSync("Runtime.enable");
    base::DictValue params;
    for (int context_count = 1; true; context_count++) {
      params = WaitForNotification("Runtime.executionContextCreated", true);
      if (*params.FindStringByDottedPath("context.auxData.frameId") ==
          frame_id) {
        unique_context_id = *params.FindStringByDottedPath("context.uniqueId");
        break;
      }
      ASSERT_LT(context_count, 2);
    }
  }

  int backend_node_id =
      GetBackendNodeIdByIdAttribute("CREDIT_CARD_NUMBER", unique_context_id);

  {
    base::DictValue params;
    params.Set("fieldId", backend_node_id);
    params.Set("card", GetTestCreditCard());
    params.Set("frameId", "wrong");
    SendCommandSync("Autofill.trigger", std::move(params));
    EXPECT_EQ(*error()->FindString("message"), "Frame not found");
  }

  {
    base::DictValue params;
    params.Set("fieldId", backend_node_id);
    params.Set("card", GetTestCreditCard());
    params.Set("frameId", frame_id);
    SendCommandSync("Autofill.trigger", std::move(params));
    ASSERT_TRUE(result());
    EXPECT_EQ(*result(), base::DictValue());
  }

  EXPECT_EQ(GetFilledOutForm(unique_context_id), GetTestCreditCard());
}

IN_PROC_BROWSER_TEST_F(DevToolsAutofillTest, TriggerCreditCardInOOPIFIframe) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL(
      "a.com", "/autofill_creditcard_form_in_oopif.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
  Attach();

  EXPECT_TRUE(main_autofill_manager().WaitForFormWithNFields(4));

  std::string frame_target_id = GetOOPIFTargetId();
  std::string session_id = AttachToTarget(frame_target_id);

  int backend_node_id =
      GetBackendNodeIdByIdAttribute("CREDIT_CARD_NUMBER", "", session_id);

  base::DictValue params;
  params.Set("fieldId", backend_node_id);
  params.Set("frameId", frame_target_id);
  params.Set("card", GetTestCreditCard());
  SendSessionCommand("Autofill.trigger", std::move(params), session_id,
                     /*wait=*/true);
  ASSERT_TRUE(result());
  EXPECT_EQ(*result(), base::DictValue());
  EXPECT_EQ(GetFilledOutForm("", session_id), GetTestCreditCard());
}

IN_PROC_BROWSER_TEST_F(DevToolsAutofillTest, TriggerCreditCardAcrossOOPIFs) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL(
      "a.com", "/autofill_creditcard_form_in_oopif.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
  Attach();

  EXPECT_TRUE(main_autofill_manager().WaitForFormWithNFields(4));

  std::string frame_target_id = GetOOPIFTargetId();
  std::string session_id = AttachToTarget(frame_target_id);

  int backend_node_id =
      GetBackendNodeIdByIdAttribute("CREDIT_CARD_NUMBER", "", session_id);

  base::DictValue params;
  params.Set("fieldId", backend_node_id);
  params.Set("frameId", frame_target_id);
  params.Set("card", GetTestCreditCard());
  SendSessionCommand("Autofill.trigger", std::move(params), session_id,
                     /*wait=*/true);
  ASSERT_TRUE(result());
  EXPECT_EQ(*result(), base::DictValue());
  EXPECT_EQ(GetFilledOutForm("", session_id), GetTestCreditCard());
}

IN_PROC_BROWSER_TEST_F(DevToolsAutofillTest, EnableAfterDisable) {
  Attach();
  ASSERT_TRUE(SendCommandSync("Autofill.enable"));
  ASSERT_TRUE(SendCommandSync("Autofill.disable"));
  ASSERT_TRUE(SendCommandSync("Autofill.enable"));
  ASSERT_TRUE(SendCommandSync("Autofill.disable"));
}

IN_PROC_BROWSER_TEST_F(DevToolsAutofillTest, AddressFormFilled) {
  Attach();
  // Create a profile to read information from and send to devtools.
  AutofillProfile profile = CreateTestProfile();

  // TODO(crbug.com/40227496): Get rid of FormFieldData.
  FormData form;
  form.set_host_frame(form_id().frame_token);
  form.set_renderer_id(form_id().renderer_id);
  std::vector<FormFieldData> fields;
  fields.push_back(test::CreateTestFormField(
      /*label=*/"", "name_1", /*value=*/"", FormControlType::kInputText));
  fields.back().set_id_attribute(u"id_1");
  fields.back().set_host_frame(form.host_frame());
  fields.push_back(test::CreateTestFormField(
      /*label=*/"", "name_2", /*value=*/"", FormControlType::kInputText));
  fields.back().set_id_attribute(u"id_2");
  fields.back().set_host_frame(form.host_frame());
  form.set_fields(std::move(fields));

  // The parsed form is queried by
  // AutofillHandler::OnFillOrPreviewForm() to obtain the type
  // predictions.
  auto form_structure = std::make_unique<FormStructure>(form);
  form_structure->field(0)->set_server_predictions(
      {test::CreateFieldPrediction(NAME_FULL)});
  form_structure->field(0)->SetHtmlType(HtmlFieldType::kName,
                                        HtmlFieldMode::kShipping);
  form_structure->field(1)->set_server_predictions(
      {test::CreateFieldPrediction(NAME_FULL)});
  form_structure->field(1)->SetHtmlType(HtmlFieldType::kUnspecified,
                                        HtmlFieldMode::kShipping);

  const std::vector<FormFieldData> filled_fields_by_autofill = {
      {form.fields()[0], form.fields()[1]}};

  test_api(main_autofill_manager())
      .AddSeenFormStructure(std::move(form_structure));

  // Enable events and emit event about form being filled.
  SendCommandSync("Autofill.enable");
  main_autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnFillOrPreviewForm, form_id(),
      filled_fields_by_autofill[0].global_id(), mojom::ActionPersistence::kFill,
      base::MakeFlatSet<FieldGlobalId>(filled_fields_by_autofill, {},
                                       &FormFieldData::global_id),
      base::flat_map<FieldGlobalId, DenseSet<FieldFillingSkipReason>>{},
      &profile);

  base::DictValue notification = WaitForNotification(
      "Autofill.addressFormFilled", /*allow_existing=*/true);

  std::set<FieldType> field_types_added_to_address_ui;
  for (const base::Value& address_line :
       *notification.FindListByDottedPath("addressUi.addressFields")) {
    for (const base::Value& address_field :
         *address_line.GetDict().FindListByDottedPath("fields")) {
      // Test that the profile address values sent to devtools match what we
      // have in `profile`.
      EXPECT_EQ(GetProfileInfoFromAddressField(profile, address_field),
                *address_field.GetDict().FindStringByDottedPath("value"));
      field_types_added_to_address_ui.insert(TypeNameToFieldType(
          *address_field.GetDict().FindStringByDottedPath("name")));
    }
  }

  // Assert the expected values used to build the address UI were sent to
  // devtools.
  ASSERT_EQ(field_types_added_to_address_ui,
            GetExpectedFieldTypesToBuildAddressUiForCountryCode(
                base::UTF16ToUTF8(profile.GetRawInfo(ADDRESS_HOME_COUNTRY))));
  // Assert that the filled fields sent to devtools match exactly the ones
  // filled by autofill.
  const base::ListValue* filled_fields =
      notification.FindListByDottedPath("filledFields");
  ASSERT_EQ(filled_fields->size(), filled_fields_by_autofill.size());
  for (size_t i = 0; i < filled_fields->size(); ++i) {
    const FormStructure& fs =
        CHECK_DEREF(main_autofill_manager().FindCachedFormById(form_id()));
    const base::Value& ff = (*filled_fields)[i];
    const FormFieldData& ffd = filled_fields_by_autofill[i];
    const AutofillField* af = fs.GetFieldById(ffd.global_id());

    std::vector<std::string_view> field_type_strings = base::ToVector(
        af->Type().GetTypes(), &FieldTypeToDeveloperRepresentationString);
    std::erase(field_type_strings, "");

    EXPECT_THAT(ff,
                FilledFieldHasAttributeWithValue16("id", af->id_attribute()));
    EXPECT_THAT(
        ff, FilledFieldHasAttributeWithValue(
                "autofillType", base::JoinString(field_type_strings, ", ")));
    EXPECT_THAT(ff,
                FilledFieldHasAttributeWithValue16(
                    "value",
                    profile.GetInfo(af->Type().GetAddressType(),
                                    base::i18n::GetKnownLanguageTag("en-US"))));
    EXPECT_THAT(ff, FilledFieldHasAttributeWithValue16(
                        "frameId",
                        base::UTF8ToUTF16(
                            main_frame()->GetDevToolsFrameToken().ToString())));
    EXPECT_THAT(
        ff, FilledFieldHasAttributeWithValue(
                "htmlType",
                std::string(FormControlTypeToString(af->form_control_type()))));
    EXPECT_THAT(
        ff, FilledFieldHasAttributeWithValue16("name", af->name_attribute()));
    EXPECT_EQ(*ff.GetDict().FindIntByDottedPath("fieldId"),
              (int)(ffd.renderer_id().value()));
  }

  // The first filled field uses autocomplete attribute as filling strategy.
  EXPECT_EQ(*filled_fields->front().GetDict().FindStringByDottedPath(
                "fillingStrategy"),
            "autocompleteAttribute");
  // The second one used autofill internals, either local heuristics or server
  // predictions.
  EXPECT_EQ(*filled_fields->back().GetDict().FindStringByDottedPath(
                "fillingStrategy"),
            "autofillInferred");
}

// This test guards the assumption that autofill events in iframes are routed to
// the main frame on the browser side. It's implicitly assumed in tests that
// make direct `AutofillManager::Observer` calls on `main_autofill_manager()`
// while testing iframes.
IN_PROC_BROWSER_TEST_F(DevToolsAutofillTest, AutofillInOOPIFs) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL(
      "a.com", "/autofill_address_multi_form_in_oopif.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));

  EXPECT_TRUE(main_autofill_manager().WaitForFormWithNFields(10));
  ASSERT_EQ(test_api(main_autofill_manager()).form_structures().size(), 1u);

  FormData form =
      test_api(main_autofill_manager()).form_structures().front()->ToFormData();

  MockAutofillManagerObserver observer;
  main_autofill_manager().AddObserver(&observer);

  base::RunLoop run_loop;
  const FormFieldData& observed_field = form.fields()[0];
  // Expect the `AskForValuesToFill()` call below to be routed to the main
  // frame `AutofillManager`.
  EXPECT_CALL(observer,
              OnBeforeAskForValuesToFill(
                  _, form.global_id(), observed_field.global_id(),
                  testing::Property(&FormData::fields,
                                    testing::SizeIs(form.fields().size()))))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));

  main_autofill_manager().driver().RendererShouldTriggerSuggestions(
      observed_field.global_id(),
      AutofillSuggestionTriggerSource::kFormControlElementClicked);
  std::move(run_loop).Run();

  main_autofill_manager().RemoveObserver(&observer);
}

// Tests that only the handler associated with the root frame (page) handles
// AutofillManager events (for cross-iframe filling, the filling events from all
// frames are routed to the root AutofillManager and others don't emit them).
// It also tests that only relevant elements (those from forms which have at
// least one field autofilled, others are ignored) are sent to the frontend.
IN_PROC_BROWSER_TEST_F(DevToolsAutofillTest, AddressFormFilledInOOPIFs) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL(
      "a.com", "/autofill_address_multi_form_in_oopif.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));

  Attach();

  EXPECT_TRUE(main_autofill_manager().WaitForFormWithNFields(10));
  ASSERT_EQ(test_api(main_autofill_manager()).form_structures().size(), 1u);

  std::string frame_target_id = GetOOPIFTargetId();
  std::string session_id = AttachToTarget(frame_target_id);

  SendCommandSync("Autofill.enable");
  SendSessionCommand("Autofill.enable", base::DictValue(), session_id, true);

  AutofillProfile profile = CreateTestProfile();
  FormData form =
      test_api(main_autofill_manager()).form_structures().front()->ToFormData();
  base::flat_set<FieldGlobalId> filled_fields_by_autofill{
      {form.fields()[0].global_id(), form.fields()[1].global_id()}};
  main_autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnFillOrPreviewForm, form.global_id(),
      *filled_fields_by_autofill.begin(), mojom::ActionPersistence::kFill,
      filled_fields_by_autofill,
      base::flat_map<FieldGlobalId, DenseSet<FieldFillingSkipReason>>{},
      &profile);

  base::DictValue notification = WaitForNotification(
      "Autofill.addressFormFilled", /*allow_existing=*/true);
  EXPECT_EQ(notification.FindListByDottedPath("filledFields")->size(), 6u);
  EXPECT_FALSE(HasExistingNotification("Autofill.addressFormFilled"))
      << "The other handler should not handle `OnFillOrPreviewForm`";
}

IN_PROC_BROWSER_TEST_F(DevToolsAutofillTest,
                       AutofillManagerEventsAfterNavigation) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());

  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_test_server()->GetURL("a.com", "/autofill_test_form.html")));
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
  EXPECT_TRUE(main_autofill_manager().WaitForFormWithNFields(9));

  Attach();
  SendCommandSync("Autofill.enable");

  AutofillProfile profile_a = CreateTestProfile();
  FormData form_a =
      test_api(main_autofill_manager()).form_structures().front()->ToFormData();
  const base::flat_set<FieldGlobalId> filled_fields_by_autofill_a = {
      {form_a.fields()[0].global_id(), form_a.fields()[1].global_id()}};
  main_autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnFillOrPreviewForm, form_a.global_id(),
      *filled_fields_by_autofill_a.begin(), mojom::ActionPersistence::kFill,
      filled_fields_by_autofill_a,
      base::flat_map<FieldGlobalId, DenseSet<FieldFillingSkipReason>>{},
      &profile_a);

  WaitForNotification("Autofill.addressFormFilled", /*allow_existing=*/true);

  // Navigating from "a.com" to "b.com".
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_test_server()->GetURL("b.com", "/autofill_test_form.html")));
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
  EXPECT_TRUE(main_autofill_manager().WaitForFormWithNFields(9));

  AutofillProfile profile_b = CreateTestProfile();
  FormData form_b =
      test_api(main_autofill_manager()).form_structures().front()->ToFormData();
  const base::flat_set<FieldGlobalId> filled_fields_by_autofill_b = {
      {form_b.fields()[0].global_id(), form_b.fields()[1].global_id()}};
  main_autofill_manager().NotifyObservers(
      &AutofillManager::Observer::OnFillOrPreviewForm, form_b.global_id(),
      *filled_fields_by_autofill_b.begin(), mojom::ActionPersistence::kFill,
      filled_fields_by_autofill_b,
      base::flat_map<FieldGlobalId, DenseSet<FieldFillingSkipReason>>{},
      &profile_b);
  WaitForNotification("Autofill.addressFormFilled", /*allow_existing=*/true);
}

IN_PROC_BROWSER_TEST_F(DevToolsAutofillTest, TriggerAddressAutofill) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL url =
      embedded_test_server()->GetURL("/autofill_address_enabled.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  Attach();
  SendCommandSync("Autofill.enable");

  EXPECT_TRUE(main_autofill_manager().WaitForFormsSeen(1));

  int backend_node_id = GetBackendNodeIdByIdAttribute("street-address");

  auto address_fields = base::ListValue()
                            .Append(base::DictValue()
                                        .Set("name", "ADDRESS_HOME_LINE1")
                                        .Set("value", "123 Main Street"))
                            .Append(base::DictValue()
                                        .Set("name", "ADDRESS_HOME_CITY")
                                        .Set("value", "New York"))
                            .Append(base::DictValue()
                                        .Set("name", "ADDRESS_HOME_STATE")
                                        .Set("value", "NY"))
                            .Append(base::DictValue()
                                        .Set("name", "ADDRESS_HOME_ZIP")
                                        .Set("value", "10001"))
                            .Append(base::DictValue()
                                        .Set("name", "ADDRESS_HOME_COUNTRY")
                                        .Set("value", "US"));

  auto address = base::DictValue().Set("fields", std::move(address_fields));

  base::DictValue params;
  params.Set("fieldId", backend_node_id);
  params.Set("address", std::move(address));

  SendCommandSync("Autofill.trigger", std::move(params));

  if (error()) {
    FAIL() << "Autofill trigger failed with error: "
           << *error()->FindString("message");
  } else {
    // Verify the field was filled
    content::EvalJsResult street_address = content::EvalJs(
        web_contents(), "document.getElementById('street-address').value");
    EXPECT_EQ("123 Main Street", street_address.ExtractString());
    content::EvalJsResult city = content::EvalJs(
        web_contents(), "document.getElementById('city').value");
    EXPECT_EQ("New York", city.ExtractString());
    content::EvalJsResult zip = content::EvalJs(
        web_contents(), "document.getElementById('postal-code').value");
    EXPECT_EQ("10001", zip.ExtractString());
    content::EvalJsResult state = content::EvalJs(
        web_contents(), "document.getElementById('state').value");
    EXPECT_EQ("NY", state.ExtractString());
    content::EvalJsResult country = content::EvalJs(
        web_contents(), "document.getElementById('country').value");
    EXPECT_EQ(base::FeatureList::IsEnabled(
                  autofill::features::kAutofillDisallowCountryCodeFilling)
                  ? "United States"
                  : "US",
              country.ExtractString());
  }
}

// Tests that `Autofill.trigger` only responds once the renderer has applied the
// fill, so that clients can read the filled values as soon as it returns. The
// renderer reports the filled form to the browser while applying the fill, so
// the browser must have received that report when the command responds.
IN_PROC_BROWSER_TEST_F(DevToolsAutofillTest,
                       TriggerRespondsAfterFillIsApplied) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url(
      embedded_test_server()->GetURL("/autofill_creditcard_form.html"));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  Attach();

  EXPECT_TRUE(main_autofill_manager().WaitForFormsSeen(1));

  base::DictValue params;
  params.Set("fieldId", GetBackendNodeIdByIdAttribute("CREDIT_CARD_NUMBER"));
  params.Set("card", GetTestCreditCard());

  testing::NiceMock<MockAutofillManagerObserver> observer;
  base::ScopedObservation<AutofillManager, AutofillManager::Observer>
      observation(&observer);
  observation.Observe(&main_autofill_manager());
  EXPECT_CALL(observer, OnBeforeDidAutofillForm(_, _))
      .Times(testing::AtLeast(1));

  SendCommandSync("Autofill.trigger", std::move(params));
  ASSERT_TRUE(result());
  testing::Mock::VerifyAndClearExpectations(&observer);

  EXPECT_EQ(GetFilledOutForm(""), GetTestCreditCard());
}

IN_PROC_BROWSER_TEST_F(DevToolsAutofillTest, TriggerWithInvalidFieldId) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url(
      embedded_test_server()->GetURL("/autofill_creditcard_form.html"));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  Attach();
  SendCommandSync("Autofill.enable");

  EXPECT_TRUE(main_autofill_manager().WaitForFormsSeen(1));

  base::DictValue params;
  params.Set("fieldId", 99999);  // Invalid field ID
  params.Set("card", GetTestCreditCard());

  SendCommandSync("Autofill.trigger", std::move(params));

  EXPECT_TRUE(error());
  EXPECT_EQ(*error()->FindString("message"), "Field not found");
}

IN_PROC_BROWSER_TEST_F(DevToolsAutofillTest,
                       TriggerAddressWithUnsupportedFieldType) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL url =
      embedded_test_server()->GetURL("/autofill_address_enabled.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  Attach();
  SendCommandSync("Autofill.enable");

  EXPECT_TRUE(main_autofill_manager().WaitForFormsSeen(1));

  int backend_node_id = GetBackendNodeIdByIdAttribute("street-address");

  // Use an invalid/unsupported field type
  auto address_fields =
      base::ListValue().Append(base::DictValue()
                                   .Set("name", "INVALID_FIELD_TYPE")
                                   .Set("value", "123 Main Street"));

  auto address = base::DictValue().Set("fields", std::move(address_fields));

  base::DictValue params;
  params.Set("fieldId", backend_node_id);
  params.Set("address", std::move(address));

  SendCommandSync("Autofill.trigger", std::move(params));

  EXPECT_TRUE(error());
  EXPECT_EQ(*error()->FindString("message"),
            "Unsupported field type: INVALID_FIELD_TYPE");

  address_fields =
      base::ListValue().Append(base::DictValue()
                                   .Set("name", "LOYALTY_MEMBERSHIP_ID")
                                   .Set("value", "1234567890"));

  address = base::DictValue().Set("fields", std::move(address_fields));

  params.Set("fieldId", backend_node_id);
  params.Set("address", std::move(address));

  SendCommandSync("Autofill.trigger", std::move(params));

  EXPECT_TRUE(error());
  EXPECT_EQ(*error()->FindString("message"),
            "Unsupported field type: LOYALTY_MEMBERSHIP_ID");
}

// Tests that `Autofill.trigger` skips the address types that the profile can't
// store, like the parts of a phone number, instead of crashing the browser.
IN_PROC_BROWSER_TEST_F(DevToolsAutofillTest,
                       TriggerAddressWithUnsettableTypes) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL url =
      embedded_test_server()->GetURL("/autofill_address_enabled.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  Attach();

  EXPECT_TRUE(main_autofill_manager().WaitForFormsSeen(1));

  const int backend_node_id = GetBackendNodeIdByIdAttribute("street-address");
  auto trigger_with_address_field = [&](std::string_view name,
                                        std::string_view value) {
    base::DictValue params;
    params.Set("fieldId", backend_node_id);
    params.Set(
        "address",
        base::DictValue().Set(
            "fields",
            base::ListValue().Append(
                base::DictValue().Set("name", name).Set("value", value))));
    SendCommandSync("Autofill.trigger", std::move(params));
  };

  // Without a country, `Autofill.trigger` uses the legacy address model.
  const AutofillProfile autofill_profile(
      i18n_model_definition::kLegacyHierarchyCountryCode);
  for (FieldType type : FieldTypeSet::all()) {
    if (!IsAddressType(type) || autofill_profile.IsSettableType(type)) {
      continue;
    }
    const std::string name = FieldTypeToString(type);
    SCOPED_TRACE(name);
    trigger_with_address_field(name, "1");
    EXPECT_TRUE(result()) << *error()->FindStr("message");
  }

  // The browser is still alive, and fills the whole phone number.
  trigger_with_address_field("PHONE_HOME_WHOLE_NUMBER", "+16505551234");
  ASSERT_TRUE(result()) << *error()->FindStr("message");
  EXPECT_THAT(content::EvalJs(web_contents(),
                              "document.getElementById('phone').value"
                              ".replace(/\\D/g, '')")
                  .ExtractString(),
              testing::EndsWith("6505551234"));
}

IN_PROC_BROWSER_TEST_F(DevToolsAutofillTest, TriggerAddressAutofillInIframe) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url(embedded_test_server()->GetURL(
      "/autofill_address_multi_form_in_oopif.html"));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
  Attach();

  EXPECT_TRUE(main_autofill_manager().WaitForFormsSeen(1));

  std::string frame_id;
  {
    const base::DictValue* result = SendCommandSync("Page.getFrameTree");
    const base::ListValue* frames =
        result->FindListByDottedPath("frameTree.childFrames");
    const base::DictValue* frame_dict = frames->front().GetIfDict();
    frame_id = *frame_dict->FindStringByDottedPath("frame.id");
  }

  std::string unique_context_id;
  {
    base::DictValue command_params;
    SendCommandSync("Runtime.enable");
    base::DictValue params;
    for (int context_count = 1; true; context_count++) {
      params = WaitForNotification("Runtime.executionContextCreated", true);
      if (*params.FindStringByDottedPath("context.auxData.frameId") ==
          frame_id) {
        unique_context_id = *params.FindStringByDottedPath("context.uniqueId");
        break;
      }
      ASSERT_LT(context_count, 2);
    }
  }

  int backend_node_id =
      GetBackendNodeIdByIdAttribute("street-address", unique_context_id);

  // Use valid address field types
  auto address_fields = base::ListValue()
                            .Append(base::DictValue()
                                        .Set("name", "ADDRESS_HOME_LINE1")
                                        .Set("value", "123 Main Street"))
                            .Append(base::DictValue()
                                        .Set("name", "ADDRESS_HOME_CITY")
                                        .Set("value", "New York"));

  auto address = base::DictValue().Set("fields", std::move(address_fields));

  base::DictValue params;
  params.Set("fieldId", backend_node_id);
  params.Set("address", std::move(address));
  params.Set("frameId", frame_id);

  SendCommandSync("Autofill.trigger", std::move(params));

  if (error()) {
    FAIL() << "Autofill trigger failed with error: "
           << *error()->FindString("message");
  } else {
    // Verify the fields were filled in the iframe
    content::EvalJsResult street_address =
        content::EvalJs(web_contents(),
                        "document.querySelector('iframe').contentDocument."
                        "getElementById('street-address').value");
    EXPECT_EQ("123 Main Street", street_address.ExtractString());

    content::EvalJsResult city =
        content::EvalJs(web_contents(),
                        "document.querySelector('iframe').contentDocument."
                        "getElementById('city').value");
    EXPECT_EQ("New York", city.ExtractString());
  }
}

IN_PROC_BROWSER_TEST_F(DevToolsAutofillTest, TriggerWithBothCardAndAddress) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url(
      embedded_test_server()->GetURL("/autofill_creditcard_form.html"));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
  Attach();

  EXPECT_TRUE(main_autofill_manager().WaitForFormsSeen(1));

  int backend_node_id = GetBackendNodeIdByIdAttribute("CREDIT_CARD_NUMBER");

  auto address_fields = base::ListValue()
                            .Append(base::DictValue()
                                        .Set("name", "ADDRESS_HOME_LINE1")
                                        .Set("value", "123 Main Street"))
                            .Append(base::DictValue()
                                        .Set("name", "ADDRESS_HOME_COUNTRY")
                                        .Set("value", "US"));

  base::DictValue params;
  params.Set("fieldId", backend_node_id);
  params.Set("card", GetTestCreditCard());
  params.Set("address",
             base::DictValue().Set("fields", std::move(address_fields)));

  SendCommandSync("Autofill.trigger", std::move(params));

  EXPECT_TRUE(error());
  EXPECT_EQ(*error()->FindString("message"),
            "Card and address cannot both be provided");
}

IN_PROC_BROWSER_TEST_F(DevToolsAutofillTest, TriggerWithNeitherCardNorAddress) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url(
      embedded_test_server()->GetURL("/autofill_creditcard_form.html"));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
  Attach();

  EXPECT_TRUE(main_autofill_manager().WaitForFormsSeen(1));

  int backend_node_id = GetBackendNodeIdByIdAttribute("CREDIT_CARD_NUMBER");

  base::DictValue params;
  params.Set("fieldId", backend_node_id);
  // Neither card nor address provided

  SendCommandSync("Autofill.trigger", std::move(params));

  EXPECT_TRUE(error());
  EXPECT_EQ(*error()->FindString("message"),
            "Either card or address must be provided");
}

// Tests that `Autofill.trigger` fails gracefully if the frame it targets is
// detached while the form extraction is still in progress, no matter if the
// RenderFrameHost of the frame is already gone when the form extraction
// finishes. Regression test for crbug.com/592082919.
IN_PROC_BROWSER_TEST_P(DevToolsAutofillFormExtractionTest,
                       TriggerInFrameDetachedDuringFormExtraction) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(), embedded_test_server()->GetURL(
                          "a.com", "/autofill_creditcard_form_in_oopif.html")));
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
  Attach();

  content::RenderFrameHostWrapper iframe(
      content::ChildFrameAt(main_frame(), 0));
  ASSERT_TRUE(iframe);
  if (leave_in_pending_deletion()) {
    content::LeaveInPendingDeletionState(iframe.get());
  }

  // `Autofill.trigger` first waits for the form extraction to finish. Forced
  // form extractions have other triggers and don't matter here.
  MockAutofillDriver& iframe_driver =
      MockAutofillDriver::GetForRenderFrameHost(iframe.get());
  base::OnceCallback<void(bool)> form_extraction_finished;
  EXPECT_CALL(iframe_driver,
              TriggerFormExtractionInAllFrames(/*force=*/true, _))
      .Times(testing::AnyNumber());
  EXPECT_CALL(iframe_driver,
              TriggerFormExtractionInAllFrames(/*force=*/false, _))
      .WillOnce(MoveArg<1>(&form_extraction_finished));
  base::DictValue params;
  params.Set("fieldId", 1);
  params.Set("frameId", iframe->GetDevToolsFrameToken().ToString());
  params.Set("card", GetTestCreditCard());
  const int responses_before_trigger = received_responses_count();
  SendCommandAsync("Autofill.trigger", std::move(params));
  ASSERT_TRUE(form_extraction_finished);
  EXPECT_EQ(received_responses_count(), responses_before_trigger);

  // Detach the frame before the form extraction finishes.
  ASSERT_TRUE(content::ExecJs(main_frame(),
                              "document.querySelector('iframe').remove();"));
  if (leave_in_pending_deletion()) {
    // The RenderFrameHost only stays around until its unload timer fires, so
    // the message loop must not run before the form extraction finishes.
    ASSERT_FALSE(iframe.IsDestroyed());
    ASSERT_TRUE(iframe->IsInLifecycleState(
        content::RenderFrameHost::LifecycleState::kPendingDeletion));
  } else {
    ASSERT_TRUE(iframe.WaitUntilRenderFrameDeleted());
    ASSERT_TRUE(iframe.IsDestroyed());
  }

  std::move(form_extraction_finished).Run(/*success=*/true);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return received_responses_count() == responses_before_trigger + 1;
  }));
  ASSERT_TRUE(error());
  EXPECT_EQ(error()->FindStr("message"), "Frame was detached or navigated");
}

// Tests that `Autofill.trigger` still completes when an unrelated OOPIF
// detaches while form extraction is running across all frames. Regression test
// for crbug.com/592902897.
IN_PROC_BROWSER_TEST_F(
    DevToolsAutofillTest,
    TriggerCompletesWhenSubframeDetachesDuringFormExtraction) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(), embedded_test_server()->GetURL(
                          "a.com", "/autofill_creditcard_form.html")));
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
  Attach();
  EXPECT_TRUE(main_autofill_manager().WaitForFormsSeen(1));

  // Add a cross-origin iframe with its own active `ContentAutofillDriver`.
  const GURL oopif_url =
      embedded_test_server()->GetURL("b.com", "/autofill_test_form.html");
  ASSERT_TRUE(content::ExecJs(
      main_frame(),
      content::JsReplace("new Promise((resolve) => {"
                         "  const iframe = document.createElement('iframe');"
                         "  iframe.src = $1;"
                         "  iframe.onload = () => resolve(true);"
                         "  document.body.appendChild(iframe);"
                         "});",
                         oopif_url)));
  content::RenderFrameHost* iframe = content::ChildFrameAt(main_frame(), 0);
  ASSERT_TRUE(iframe);
  ASSERT_TRUE(iframe->IsCrossProcessSubframe());
  ASSERT_TRUE(ContentAutofillDriver::GetForRenderFrameHost(iframe));

  base::DictValue params;
  params.Set("fieldId", GetBackendNodeIdByIdAttribute("CREDIT_CARD_NUMBER"));
  params.Set("card", GetTestCreditCard());
  const int responses_before_trigger = received_responses_count();
  SendCommandAsync("Autofill.trigger", std::move(params));

  // Detach the OOPIF while form extraction is still pending in the renderer.
  ASSERT_TRUE(content::ExecJs(main_frame(),
                              "document.querySelector('iframe').remove();"));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return received_responses_count() == responses_before_trigger + 1;
  }));
  ASSERT_TRUE(result());
  EXPECT_EQ(*result(), base::DictValue());
  EXPECT_EQ(GetFilledOutForm(""), GetTestCreditCard());
}

// Tests that `Autofill.trigger` fails cleanly when the targeted OOPIF's
// renderer process exits during form extraction. Regression test for
// crbug.com/592902897.
IN_PROC_BROWSER_TEST_F(
    DevToolsAutofillTest,
    TriggerFailsWhenTargetRendererCrashesDuringFormExtraction) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(), embedded_test_server()->GetURL(
                          "a.com", "/autofill_creditcard_form_in_oopif.html")));
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
  Attach();
  EXPECT_TRUE(main_autofill_manager().WaitForFormWithNFields(4));

  content::RenderFrameHost* iframe = content::ChildFrameAt(main_frame(), 0);
  ASSERT_TRUE(iframe);
  ASSERT_TRUE(iframe->IsCrossProcessSubframe());

  std::string frame_target_id = GetOOPIFTargetId();
  std::string session_id = AttachToTarget(frame_target_id);
  int backend_node_id =
      GetBackendNodeIdByIdAttribute("CREDIT_CARD_NUMBER", "", session_id);

  base::DictValue params;
  params.Set("fieldId", backend_node_id);
  params.Set("frameId", frame_target_id);
  params.Set("card", GetTestCreditCard());
  const int responses_before_trigger = received_responses_count();
  SendCommandAsync("Autofill.trigger", std::move(params));

  // Shut down the OOPIF renderer process while form extraction is pending.
  content::ScopedAllowRendererCrashes allow_renderer_crashes(
      iframe->GetProcess());
  ASSERT_TRUE(iframe->GetProcess()->Shutdown(0));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return received_responses_count() == responses_before_trigger + 1;
  }));
  ASSERT_TRUE(error());
  EXPECT_EQ(error()->FindStr("message"), "RenderFrameHost is being destroyed");
}

IN_PROC_BROWSER_TEST_F(DevToolsAutofillPlatformAutofillTest,
                       TriggerFailsWhenUsingPlatformAutofill) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url(
      embedded_test_server()->GetURL("/autofill_creditcard_form.html"));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
  Attach();

  EXPECT_TRUE(main_autofill_manager().WaitForFormsSeen(1));

  int backend_node_id = GetBackendNodeIdByIdAttribute("CREDIT_CARD_NUMBER");

  {
    base::DictValue params;
    params.Set("fieldId", backend_node_id);
    params.Set("card", GetTestCreditCard());
    SendCommandSync("Autofill.trigger", std::move(params));
    ASSERT_TRUE(error());
    EXPECT_EQ(error()->FindStr("message"),
              "Autofill is not supported when using platform autofill");
  }

  {
    auto address_fields =
        base::ListValue().Append(base::DictValue()
                                     .Set("name", "ADDRESS_HOME_LINE1")
                                     .Set("value", "123 Main Street"));
    base::DictValue params;
    params.Set("fieldId", backend_node_id);
    params.Set("address",
               base::DictValue().Set("fields", std::move(address_fields)));
    SendCommandSync("Autofill.trigger", std::move(params));
    ASSERT_TRUE(error());
    EXPECT_EQ(error()->FindStr("message"),
              "Autofill is not supported when using platform autofill");
  }
}

IN_PROC_BROWSER_TEST_F(DevToolsAutofillPlatformAutofillTest, SetAddresses) {
  embedded_test_server()->ServeFilesFromSourceDirectory(
      "chrome/test/data/autofill");
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url(
      embedded_test_server()->GetURL("/autofill_creditcard_form.html"));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
  Attach();

  auto address_fields =
      base::ListValue().Append(base::DictValue()
                                   .Set("name", "ADDRESS_HOME_LINE1")
                                   .Set("value", "Erika-mann"));
  base::ListValue test_addresses;
  test_addresses.Append(
      base::DictValue().Set("fields", std::move(address_fields)));

  base::DictValue params;
  params.Set("addresses", std::move(test_addresses));
  SendCommandSync("Autofill.setAddresses", std::move(params));
  EXPECT_FALSE(error());

  base::span<const AutofillProfile> res =
      main_autofill_manager().client().GetTestAddresses();
  ASSERT_EQ(res.size(), 1u);
  EXPECT_EQ(res[0].GetAddress().GetRawInfo(FieldType::ADDRESS_HOME_LINE1),
            u"Erika-mann");
}

}  // namespace
}  // namespace autofill
