// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/content/renderer/autofill_agent.h"

#include <stdint.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/autofill/content/common/mojom/autofill_agent.mojom.h"
#include "components/autofill/content/common/mojom/autofill_driver.mojom.h"
#include "components/autofill/content/renderer/autofill_agent_test_api.h"
#include "components/autofill/content/renderer/autofill_renderer_test.h"
#include "components/autofill/content/renderer/custom_form_control_script_executor.h"
#include "components/autofill/content/renderer/form_autofill_util.h"
#include "components/autofill/content/renderer/form_cache_test_api.h"
#include "components/autofill/content/renderer/test_util.h"
#include "components/autofill/core/common/aliases.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/field_data_manager.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_data_test_api.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#include "components/autofill/core/common/test_utils/autofill_form_test_util.h"
#include "components/autofill/core/common/unique_ids.h"
#include "content/public/renderer/render_frame.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_utils.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/scoped_interface_endpoint_handle.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_registry.h"
#include "third_party/blink/public/common/metrics/document_update_reason.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-shared.h"
#include "third_party/blink/public/mojom/scroll/scroll_enums.mojom-shared.h"
#include "third_party/blink/public/platform/web_runtime_features.h"
#include "third_party/blink/public/web/web_autofill_state.h"
#include "third_party/blink/public/web/web_ax_context.h"
#include "third_party/blink/public/web/web_ax_object.h"
#include "third_party/blink/public/web/web_form_control_element.h"
#include "third_party/blink/public/web/web_frame_widget.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/public/web/web_node.h"
#include "third_party/blink/public/web/web_option_element.h"
#include "third_party/blink/public/web/web_print_params.h"
#include "third_party/blink/public/web/web_select_element.h"
#include "third_party/blink/public/web/web_testing_support.h"
#include "third_party/blink/public/web/web_view.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/size_f.h"
#include "v8/include/v8.h"

namespace autofill {

namespace {

using ::base::test::RunOnceClosure;
using ::blink::WebAutofillState;
using ::blink::WebElement;
using ::blink::WebFormControlElement;
using ::blink::WebFormElement;
using ::blink::WebInputElement;
using ::blink::WebOptionElement;
using ::blink::WebSelectElement;
using ::testing::_;
using ::testing::AllOf;
using ::testing::AtMost;
using ::testing::DoAll;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Field;
using ::testing::InSequence;
using ::testing::IsEmpty;
using ::testing::MockFunction;
using ::testing::Optional;
using ::testing::Property;
using ::testing::SaveArg;
using ::testing::SizeIs;
using ::testing::TestParamInfo;
using ::testing::ValuesIn;
using ::testing::WithParamInterface;

class MockAutofillAgent : public AutofillAgent {
 public:
  using AutofillAgent::AutofillAgent;
  MOCK_METHOD(void, DidDispatchDOMContentLoadedEvent, (), (override));

  void OverriddenDidDispatchDOMContentLoadedEvent() {
    AutofillAgent::DidDispatchDOMContentLoadedEvent();
  }
};

template <typename... Args>
auto FieldsAre(Args&&... matchers) {
  return Property("FormData::fields", &FormData::fields,
                  ElementsAre(std::forward<Args>(matchers)...));
}

// Matches a `FormData` whose `FormData::fields`' `FormFieldData::id_attribute`
// match `id_attributes`.
template <typename... Args>
auto HasFieldsWithIdAttributes(Args&&... id_attributes) {
  return FieldsAre(Property("FormFieldData::id_attribute",
                            &FormFieldData::id_attribute,
                            std::u16string(id_attributes))...);
}

// Matches a `FormData` with a specific `FormData::renderer_id`.
auto HasFormId(FormRendererId expectation) {
  return Property("FormData::renderer_id", &FormData::renderer_id, expectation);
}

// Matches a `FormData` with a specific `FormData::id_attribute`.
auto HasFormIdAttribute(std::u16string id_attribute) {
  return Property("FormData::id_attribute", &FormData::id_attribute,
                  std::move(id_attribute));
}

auto HasButtonTitles(ButtonTitleList titles) {
  return Property("FormFieldData::button_titles", &FormData::button_titles,
                  std::move(titles));
}

auto HasSelectedText(std::u16string selected_text) {
  return Property("FormFieldData::selected_text", &FormFieldData::selected_text,
                  selected_text);
}

// Matches a FormData with |num| FormData::fields.
auto HasNumFields(size_t num) {
  return Property("FormData::fields", &FormData::fields, SizeIs(num));
}

// Matches a FormData with |num| FormData::child_frames.
auto HasNumChildFrames(size_t num) {
  return Property("FormData::child_frames", &FormData::child_frames,
                  SizeIs(num));
}

// Matches a container with a single element which (the element) matches all
// |element_matchers|.
auto HasSingleElementWhich(auto... element_matchers) {
  return AllOf(SizeIs(1), ElementsAre(AllOf(element_matchers...)));
}

auto HasType(FormControlType type) {
  return Property(&FormFieldData::form_control_type, type);
}

void EnablePlatformAutofillForFrame(content::RenderFrame* render_frame) {
  blink::RendererPreferences preferences =
      render_frame->GetWebView()->GetRendererPreferences();
  preferences.uses_platform_autofill = true;
  render_frame->GetWebView()->SetRendererPreferences(preferences);
}

// TODO(crbug.com/41268731): Add many more test cases.
class AutofillAgentTest : public test::AutofillRendererTest {
 public:
  FormRendererId GetFormRendererIdById(std::string_view id) {
    return form_util::GetFormRendererId(GetWebElementById(id));
  }

  FieldRendererId GetFieldRendererIdById(std::string_view id) {
    return form_util::GetFieldRendererId(GetWebElementById(id));
  }

  size_t num_extracted_forms() {
    return std::ranges::count_if(
        test_api(test_api(autofill_agent()).form_cache()).extracted_forms(),
        [](const auto& id_and_form) {
          const auto& [id, form] = id_and_form;
          return form != nullptr;
        });
  }

  void Click(std::string_view target) {
    SimulatePointClick(
        GetWebElementById(target).BoundsInWidget().CenterPoint());
    task_environment_.RunUntilIdle();
  }

  void RightClick(std::string_view target) {
    SimulatePointRightClick(
        GetWebElementById(target).BoundsInWidget().CenterPoint());
    task_environment_.RunUntilIdle();
  }

  std::vector<FormFieldData::FillData> GetFillData(
      base::span<const FormFieldData> fields) {
    return base::ToVector(fields, [](const FormFieldData& field) {
      return FormFieldData::FillData(field);
    });
  }
};

TEST_F(AutofillAgentTest, FormsSeen_Empty) {
  EXPECT_CALL(autofill_driver(), FormsSeen).Times(0);
  LoadHTML(R"(<body> </body>)");
  WaitForFormsSeen();
}

TEST_F(AutofillAgentTest, FormsSeen_NoEmpty) {
  EXPECT_CALL(autofill_driver(), FormsSeen).Times(0);
  LoadHTML(R"(<body> <form></form> </body>)");
  WaitForFormsSeen();
}

TEST_F(AutofillAgentTest, FormsSeen_NewFormUnowned) {
  EXPECT_CALL(
      autofill_driver(),
      FormsSeen(HasSingleElementWhich(HasFormId(FormRendererId(0)),
                                      HasNumFields(1), HasNumChildFrames(0)),
                SizeIs(0)));
  LoadHTML(R"(<body> <input> </body>)");
  WaitForFormsSeen();
}

TEST_F(AutofillAgentTest, FormsSeen_NewForm) {
  EXPECT_CALL(
      autofill_driver(),
      FormsSeen(HasSingleElementWhich(HasNumFields(1), HasNumChildFrames(0)),
                SizeIs(0)));
  LoadHTML(R"(<body> <form><input></form> </body>)");
  WaitForFormsSeen();
}

TEST_F(AutofillAgentTest, FormsSeen_NewIframe) {
  EXPECT_CALL(
      autofill_driver(),
      FormsSeen(HasSingleElementWhich(HasNumFields(0), HasNumChildFrames(1)),
                SizeIs(0)));
  LoadHTML(R"(<body> <form><iframe></iframe></form> </body>)");
  WaitForFormsSeen();
}

TEST_F(AutofillAgentTest, FormsSeen_UpdatedForm) {
  {
    EXPECT_CALL(
        autofill_driver(),
        FormsSeen(HasSingleElementWhich(HasNumFields(1), HasNumChildFrames(0)),
                  SizeIs(0)));
    LoadHTML(R"(<body> <form><input></form> </body>)");
    WaitForFormsSeen();
  }
  {
    EXPECT_CALL(
        autofill_driver(),
        FormsSeen(HasSingleElementWhich(HasNumFields(2), HasNumChildFrames(0)),
                  SizeIs(0)));
    ExecuteJavaScriptForTests(
        R"(document.forms[0].appendChild(document.createElement('input'));)");
    WaitForFormsSeen();
  }
}

TEST_F(AutofillAgentTest, TriggerFormExtraction) {
  EXPECT_CALL(autofill_driver(), FormsSeen);
  LoadHTML(R"(<body> <input> </body>)");
  WaitForFormsSeen();
  base::MockOnceCallback<void(bool)> mock_callback;
  EXPECT_CALL(mock_callback, Run).Times(0);
  autofill_agent().TriggerFormExtraction(/*force=*/false, mock_callback.Get());
  task_environment_.FastForwardBy(AutofillAgent::kFormsSeenThrottle / 2);
  EXPECT_CALL(mock_callback, Run(true));
  task_environment_.FastForwardBy(AutofillAgent::kFormsSeenThrottle / 2);
}

// Tests that the agent only has a custom form control script executor once
// custom form control scripts are enabled, that enabling them registers
// `mojom::CustomFormControlAgent`, and that the executor runs scripts in the
// agent's frame.
TEST_F(AutofillAgentTest, EnableCustomFormControlScripts) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillCustomFormControlScripts};
  EXPECT_FALSE(autofill_agent().custom_form_control_script_executor());
  blink::AssociatedInterfaceRegistry registry;
  autofill_agent().EnableCustomFormControlScripts(registry);
  mojo::AssociatedRemote<mojom::CustomFormControlAgent> remote;
  mojo::ScopedInterfaceEndpointHandle handle =
      remote.BindNewEndpointAndPassDedicatedReceiver().PassHandle();
  EXPECT_TRUE(
      registry.TryBindInterface(mojom::CustomFormControlAgent::Name_, &handle));
  CustomFormControlScriptExecutor* executor =
      autofill_agent().custom_form_control_script_executor();
  ASSERT_TRUE(executor);
  EXPECT_TRUE(executor->LoadScript(
      "function createCustomFormControlManager() { return {}; }"));
  EXPECT_TRUE(executor->has_manager());
}

// Tests that the agent's executor runs scripts in the page's main world: the
// script sees the page's globals, and the page sees what the script sets.
TEST_F(AutofillAgentTest, CustomFormControlScriptsRunInMainWorld) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillCustomFormControlScripts};
  blink::AssociatedInterfaceRegistry registry;
  autofill_agent().EnableCustomFormControlScripts(registry);
  LoadHTML("<script>var pageValue = 1;</script>");
  ASSERT_TRUE(
      autofill_agent().custom_form_control_script_executor()->LoadScript(R"(
        function createCustomFormControlManager() {
          document.body.scriptValue = pageValue + 1;
          return {};
        }
      )"));
  int value = 0;
  ASSERT_TRUE(
      ExecuteJavaScriptAndReturnIntValue(u"document.body.scriptValue", &value));
  EXPECT_EQ(value, 2);
}

// Tests that `ExtractFormData()` extracts standard and custom form controls.
TEST_F(AutofillAgentTest, ExtractFormData_CustomFormControls) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kAutofillCustomFormControlScripts,
       features::kAutofillCustomFormControlExtraction},
      {});
  blink::AssociatedInterfaceRegistry registry;
  autofill_agent().EnableCustomFormControlScripts(registry);
  LoadHTML(R"(<form id="f"><div id="custom"></div><input id="input"></form>)");
  ASSERT_TRUE(
      autofill_agent().custom_form_control_script_executor()->LoadScript(R"(
        function createCustomFormControlManager() {
          return {
            detectCustomFormControls: () => [{
              canonicalDomNode: document.getElementById("custom"),
              fieldType: "ADDRESS_HOME_COUNTRY",
              isActive: true,
            }],
          };
        }
      )"));
  std::optional<FormData> form = autofill_agent().ExtractFormData(
      GetDocument(), GetFormRendererIdById("f"),
      CallTimerState::CallSite::kExtractForm);
  EXPECT_THAT(form, Optional(HasFieldsWithIdAttributes(u"custom", u"input")));
}

TEST_F(AutofillAgentTest, TriggerFormExtraction_Force) {
  EXPECT_CALL(autofill_driver(), FormsSeen(SizeIs(1), _)).Times(2);
  LoadHTML(R"(<body> <input> </body>)");
  WaitForFormsSeen();
  base::MockOnceCallback<void(bool)> mock_callback;
  autofill_agent().TriggerFormExtraction(/*force=*/true, mock_callback.Get());
  task_environment_.FastForwardBy(AutofillAgent::kFormsSeenThrottle);
}

// Tests that button titles are extracted and reported to the browser.
TEST_F(AutofillAgentTest, ButtonTitlesExtractedForForm) {
  ButtonTitleInfo expected_button = {
      u"Submit", mojom::ButtonTitleType::INPUT_ELEMENT_SUBMIT_TYPE};
  EXPECT_CALL(
      autofill_driver(),
      FormsSeen(HasSingleElementWhich(HasFormIdAttribute(u"f1"),
                                      HasFieldsWithIdAttributes(u"t1", u"t2"),
                                      HasButtonTitles({expected_button})),
                IsEmpty()));
  LoadHTML(
      R"(<body>
         <form id="f1">
           <input type="text" id="t1">
           <input type="text" id="t2">
           <input type="submit" value="Submit" id="b1">
         </form>
         </body>)");
  WaitForFormsSeen();
}

// Tests that button titles are not extracted for fields that are not under a
// <form> tag.
TEST_F(AutofillAgentTest, ButtonTitlesNotExtractedForFormlessFields) {
  EXPECT_CALL(
      autofill_driver(),
      FormsSeen(HasSingleElementWhich(HasFormIdAttribute(u""),
                                      HasFieldsWithIdAttributes(u"t1", u"t2"),
                                      HasButtonTitles({})),
                IsEmpty()));
  LoadHTML(
      R"(<body>
         <input type="text" id="t1">
         <input type="text" id="t2">
         <input type="submit" id="b1">
         </body>)");
  WaitForFormsSeen();
}

// Tests that cached button titles from a previous document are cleared on
// navigation.
TEST_F(AutofillAgentTest, ButtonTitlesCacheClearedOnNavigation) {
  EXPECT_CALL(autofill_driver(), FormsSeen);
  LoadHTML(
      R"(<body>
         <form id="f1">
           <input type="text" id="t1">
           <input type="submit" value="Submit" id="b1">
         </form>
         </body>)");
  WaitForFormsSeen();
  ASSERT_THAT(*autofill_agent().button_titles_cache(), SizeIs(1));

  LoadHTML(R"(<body></body>)");
  EXPECT_THAT(*autofill_agent().button_titles_cache(), IsEmpty());
}

using AutofillAgentShadowDomTest = AutofillAgentTest;

// Tests that unassociated form control elements in a Shadow DOM tree that do
// not have a form ancestor are extracted correctly.
TEST_F(AutofillAgentShadowDomTest, UnownedUnassociatedElements) {
  EXPECT_CALL(
      autofill_driver(),
      FormsSeen(HasSingleElementWhich(HasFieldsWithIdAttributes(u"t1", u"t2")),
                IsEmpty()));
  LoadHTML(R"(<body>
    <div>
      <template shadowrootmode="open">
        <input type="text" id="t1">
      </template>
    </div>
    <input type="text" id="t2">
    </body>)");
  WaitForFormsSeen();
}

// Tests that unassociated form control elements whose closest shadow-tree
// including form ancestor is not in a shadow tree are extracted correctly.
TEST_F(AutofillAgentShadowDomTest, UnassociatedElementsOwnedByNonShadowForm) {
  EXPECT_CALL(autofill_driver(),
              FormsSeen(HasSingleElementWhich(HasFormIdAttribute(u"f1"),
                                              HasFieldsWithIdAttributes(
                                                  u"t1", u"t2", u"t3", u"t4")),
                        IsEmpty()));
  LoadHTML(
      R"(<body><form id="f1">
          <div>
            <template shadowrootmode="open">
              <input type="text" id="t1">
              <input type="text" id="t2">
            </template>
          </div>
          <div>
            <template shadowrootmode="open">
              <input type="text" id="t3">
            </template>
          </div>
          <input type="text" id="t4">
       </form></body>)");
  WaitForFormsSeen();
}

// Tests that form control elements that are placed into a slot that is a child
// of a form inside a shadow DOM are not considered to be owned by the form
// inside the shadow DOM, but are considered to be unowned. This is consistent
// with how the DOM handles these form control elements - the "elements" of the
// form "ft" are considered to be empty.
TEST_F(AutofillAgentShadowDomTest, FormControlInsideSlotWithinFormInShadowDom) {
  EXPECT_CALL(
      autofill_driver(),
      FormsSeen(HasSingleElementWhich(HasFormIdAttribute(u""),
                                      HasFieldsWithIdAttributes(u"t1", u"t2")),
                IsEmpty()));
  LoadHTML(
      R"(<body>
        <div>
          <template shadowrootmode=open>
            <form id=ft>
              <slot></slot>
            </form>
          </template>
          <input id=t1>
          <input id=t2>
        </div>
      </body>)");
  WaitForFormsSeen();
}

// Tests that a form that is inside a shadow tree and does not have a
// shadow-tree-including form ancestor is extracted correctly.
TEST_F(AutofillAgentShadowDomTest, ElementsOwnedByFormInShadowTree) {
  EXPECT_CALL(
      autofill_driver(),
      FormsSeen(HasSingleElementWhich(HasFormIdAttribute(u"f1"),
                                      HasFieldsWithIdAttributes(u"t1", u"t2")),
                IsEmpty()));
  LoadHTML(R"(<body>
    <div>
      <template shadowrootmode="open">
        <form id="f1">
          <input type="text" id="t1">
          <input type="text" id="t2">
        </form>
      </template>
    </div></body>)");
  WaitForFormsSeen();
}

// Tests that a form whose shadow-tree including descendants include another
// form element, is extracted correctly.
TEST_F(AutofillAgentShadowDomTest, NestedForms) {
  EXPECT_CALL(autofill_driver(),
              FormsSeen(HasSingleElementWhich(
                            HasFormIdAttribute(u"f1"),
                            HasFieldsWithIdAttributes(u"t1", u"t2", u"t3")),
                        IsEmpty()));
  LoadHTML(R"(<body><form id="f1">
    <div>
      <template shadowrootmode="open">
        <form id="f2">
          <input type="text" id="t1">
          <input type="text" id="t2">
        </form>
      </template>
      <input type="text" id="t3">
    </div></form></body>)");
  WaitForFormsSeen();
}

// Tests that explicit form associations are handled correctly.
TEST_F(AutofillAgentShadowDomTest, NestedFormsWithAssociation) {
  EXPECT_CALL(autofill_driver(),
              FormsSeen(HasSingleElementWhich(HasFormIdAttribute(u"f1"),
                                              HasFieldsWithIdAttributes(
                                                  u"t1", u"t2", u"t3", u"t4",
                                                  u"t5", u"t6", u"t7", u"t8")),
                        IsEmpty()));
  LoadHTML(R"(<body><form id="f1">
    <div>
      <template shadowrootmode="open">
        <form id="f2">
          <input id="t1">
          <input id="t2">
          <input id="t3" form="f3">
        </form>
        <form id=f3">
          <input id="t4">
          <input id="t5" form="f2">
        </form>
        <input id="t6" form="f2">
      </template>
      <input id="t7">
    </div></form>
    <input id="t8" form="f1">
    </body>)");
  WaitForFormsSeen();
}

// Tests that multiple nested shadow DOM forms are extracted properly.
TEST_F(AutofillAgentShadowDomTest, MultipleNestedForms) {
  EXPECT_CALL(
      autofill_driver(),
      FormsSeen(HasSingleElementWhich(HasFormIdAttribute(u"f1"),
                                      HasFieldsWithIdAttributes(
                                          u"t1", u"t2", u"t3", u"t4", u"t5")),
                IsEmpty()));
  LoadHTML(R"(<body><form id="f1">
    <div>
      <template shadowrootmode="open">
        <form id="f2">
          <input type="text" id="t1">
          <input type="text" id="t2">
        </form>
      </template>
    </div>
    <input type="text" id="t3">
    <div>
      <template shadowrootmode="open">
        <form id="f3">
          <input type="text" id="t4">
          <input type="text" id="t5">
        </form>
      </template>
    </div>
    </form></body>)");
  WaitForFormsSeen();
}

// Tests that nested shadow DOM forms are extracted properly even if the nesting
// is multiple levels deep.
TEST_F(AutofillAgentShadowDomTest, DeepNestedForms) {
  EXPECT_CALL(
      autofill_driver(),
      FormsSeen(HasSingleElementWhich(HasFormIdAttribute(u"f1"),
                                      HasFieldsWithIdAttributes(
                                          u"t1", u"t2", u"t3", u"t4", u"t5")),
                IsEmpty()));
  LoadHTML(R"(<body><form id="f1">
    <div>
      <template shadowrootmode="open">
        <form id="f2">
          <input type="text" id="t1">
          <input type="text" id="t2">
          <div>
            <template shadowrootmode="open">
              <input type="text" id="t3">
            </template>
          </div>
        </form>
        <div>
          <template shadowrootmode="open">
            <input type="text" id="t4">
            <div>
              <template shadowrootmode="open">
                <form id="f3">
                  <input type="text" id="t5">
                </form>
              </template>
            </div>
          </template>
        </div>
      </template>
    </div></form></body>)");
  WaitForFormsSeen();
}

class AutofillAgentTestExtractLabeledTextNodeValue : public AutofillAgentTest {
 public:
  using Callback =
      base::MockCallback<base::OnceCallback<void(const std::string&)>>;
};

// This test checks an empty string is bound to the input callback when
// the final checkout amount is not found.
TEST_F(AutofillAgentTestExtractLabeledTextNodeValue,
       CallbackIsCalledIfCheckoutAmountIsNotFound) {
  LoadHTML(R"(
    <body>
      <div>
        <span>I'm not a total amount keyword</span>
        <div>I'm not a total amount</div>
      </div>
    </body>)");
  Callback callback;
  EXPECT_CALL(callback, Run(Eq("")));
  autofill_agent().ExtractLabeledTextNodeValue(u"^.448.60$", u"^Total$", 4,
                                               callback.Get());
}

// This test checks the correct string representing the final checkout
// amount is bound to the input callback when it is found.
TEST_F(AutofillAgentTestExtractLabeledTextNodeValue,
       CallbackIsCalledIfCheckoutAmountIsFound) {
  LoadHTML(R"(
  <div>
    <div>
      <div>Total</div>
      <div>
        <div>
          <span>
            <span>
              <span>$56.70</span>
            </span>
          </span>
        </div>
      </div>
    </div>
  </div>)");
  Callback callback;
  EXPECT_CALL(callback, Run(Eq("$56.70")));
  autofill_agent().ExtractLabeledTextNodeValue(u"^.56.70$", u"^Total$", 6,
                                               callback.Get());
}

// This test checks if latency metrics record as failure case when
// the final checkout amount is not found.
TEST_F(AutofillAgentTestExtractLabeledTextNodeValue,
       ExtractLabeledTextNodeValueIsNotFound_Renderer_Latency_Metrics) {
  base::HistogramTester histogram_tester;
  LoadHTML(R"(
    <body>
      <div>
        <span>I'm not a total amount keyword</span>
        <div>I'm not a total amount</div>
      </div>
    </body>)");
  Callback callback;
  EXPECT_CALL(callback, Run(Eq("")));
  autofill_agent().ExtractLabeledTextNodeValue(u"^.448.60$", u"^Total$", 4,
                                               callback.Get());
  // Check the failure case records amount extraction latency spent in renderer
  // in ms
  histogram_tester.ExpectTotalCount(
      "Autofill.RendererLabeledAmountExtractionLatency.Success", 0);
  histogram_tester.ExpectTotalCount(
      "Autofill.RendererLabeledAmountExtractionLatency.Failure", 1);
}

// This test checks if latency metrics record as success case when
// the final checkout amount is found.
TEST_F(AutofillAgentTestExtractLabeledTextNodeValue,
       ExtractLabeledTextNodeValueIsFound_Renderer_Latency_Metrics) {
  base::HistogramTester histogram_tester;
  LoadHTML(R"(
  <div>
    <div>Total: <span>$56.70</span></div>
  </div>)");
  Callback callback;
  EXPECT_CALL(callback, Run(Eq("$56.70")));
  autofill_agent().ExtractLabeledTextNodeValue(u"^\\$56\\.70$", u"^Total:", 2,
                                               callback.Get());
  // Check the success case records amount extraction latency spent in renderer
  // in ms
  histogram_tester.ExpectTotalCount(
      "Autofill.RendererLabeledAmountExtractionLatency.Success", 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.RendererLabeledAmountExtractionLatency.Failure", 0);
}

class AutofillAgentTestExtractFormWithField : public AutofillAgentTest {
 public:
  using Callback = base::MockCallback<
      base::OnceCallback<void(const std::optional<FormData>&)>>;

  void LoadHTML(const char* html, bool wait_for_forms_seen = true) {
    if (wait_for_forms_seen) {
      EXPECT_CALL(autofill_driver(), FormsSeen);
    }
    AutofillAgentTest::LoadHTML(html);
    WaitForFormsSeen();
  }
};

TEST_F(AutofillAgentTestExtractFormWithField,
       CallbackIsCalledIfFormIsNotFound) {
  LoadHTML("<body>", /*wait_for_forms_seen=*/false);
  Callback callback;
  EXPECT_CALL(callback, Run(Eq(std::nullopt)));
  autofill_agent().ExtractFormWithField(FieldRendererId(123), callback.Get());
}

TEST_F(AutofillAgentTestExtractFormWithField, CallbackIsCalledForForm) {
  const auto is_text_input = HasType(FormControlType::kInputText);
  LoadHTML("<body><form id=f><input><input id=i></form>");
  Callback callback;
  EXPECT_CALL(callback,
              Run(Optional(AllOf(
                  Property(&FormData::renderer_id, GetFormRendererIdById("f")),
                  Property(&FormData::name, u"f"),
                  FieldsAre(is_text_input, is_text_input)))));
  autofill_agent().ExtractFormWithField(GetFieldRendererIdById("i"),
                                        callback.Get());
}

TEST_F(AutofillAgentTestExtractFormWithField,
       CallbackIsCalledForFormlessFields) {
  const auto is_text_area = HasType(FormControlType::kTextArea);
  LoadHTML(R"(<body><input id=i><input>)");
  Callback callback;
  EXPECT_CALL(callback, Run(Optional(_)));
  autofill_agent().ExtractFormWithField(GetFieldRendererIdById("i"),
                                        callback.Get());
}

TEST_F(AutofillAgentTestExtractFormWithField,
       CallbackIsCalledForContentEditable) {
  const auto is_content_editable = HasType(FormControlType::kContentEditable);
  LoadHTML("<body><div id=ce contenteditable></div>",
           /*wait_for_forms_seen=*/false);
  base::MockCallback<base::OnceCallback<void(const std::optional<FormData>&)>>
      callback;
  EXPECT_CALL(callback,
              Run(Optional(AllOf(
                  Property(&FormData::renderer_id, GetFormRendererIdById("ce")),
                  FieldsAre(is_content_editable)))));
  autofill_agent().ExtractFormWithField(GetFieldRendererIdById("ce"),
                                        callback.Get());
}

TEST_F(AutofillAgentTest, TriggerFormExtraction_CalledTwice) {
  EXPECT_CALL(autofill_driver(), FormsSeen);
  LoadHTML(R"(<body> <input> </body>)");
  WaitForFormsSeen();
  base::MockOnceCallback<void(bool)> mock_callback;
  autofill_agent().TriggerFormExtraction(/*force=*/false, mock_callback.Get());
  EXPECT_CALL(mock_callback, Run(false));
  autofill_agent().TriggerFormExtraction(/*force=*/false, mock_callback.Get());
  EXPECT_CALL(mock_callback, Run(true));
  task_environment_.FastForwardBy(AutofillAgent::kFormsSeenThrottle);
}

TEST_F(AutofillAgentTest, TriggerFormExtraction_AbortedOnReset) {
  EXPECT_CALL(autofill_driver(), FormsSeen);
  LoadHTML(R"(<body> <input> </body>)");
  WaitForFormsSeen();
  base::MockOnceCallback<void(bool)> mock_callback;
  autofill_agent().TriggerFormExtraction(/*force=*/false, mock_callback.Get());
  EXPECT_CALL(mock_callback, Run(false));
  LoadHTML(R"(<body></body>)");
}

// Tests that `AutofillAgent::TriggerSuggestions()` triggers
// `AutofillDriver::AskForValuesToFill()` (which will ultimately trigger
// suggestions).
TEST_F(AutofillAgentTest, TriggerSuggestions) {
  EXPECT_CALL(autofill_driver(), FormsSeen);
  LoadHTML(R"(<body><input id="input"></body>)");
  WaitForFormsSeen();
  EXPECT_CALL(
      autofill_driver(),
      AskForValuesToFill(
          _, GetFieldRendererIdById("input"), _,
          AutofillSuggestionTriggerSource::kFormControlElementClicked, _));
  autofill_agent().TriggerSuggestions(
      GetFieldRendererIdById("input"),
      AutofillSuggestionTriggerSource::kFormControlElementClicked);
}

// Tests that `AutofillAgent::TriggerSuggestions()` works for elements with a
// datalist and extracts datalist options.
TEST_F(AutofillAgentTest, TriggerSuggestionsForElementWithDatalist) {
  EXPECT_CALL(autofill_driver(), FormsSeen);
  LoadHTML(R"(<body><form>
    <input id="ff" list="fruits">
    <datalist id="fruits">
      <option value="Strawberry">
      <option value="Apple">
    </datalist>
  </form></body>)");
  WaitForFormsSeen();

  FormData form;
  EXPECT_CALL(
      autofill_driver(),
      AskForValuesToFill(
          Property(&FormData::fields,
                   ElementsAre(Property(
                       &FormFieldData::datalist_options,
                       ElementsAre(SelectOption{.value = u"Strawberry"},
                                   SelectOption{.value = u"Apple"})))),
          GetFieldRendererIdById("ff"), _,
          AutofillSuggestionTriggerSource::kFormControlElementClicked, _));
  autofill_agent().TriggerSuggestions(
      GetFieldRendererIdById("ff"),
      AutofillSuggestionTriggerSource::kFormControlElementClicked);
  task_environment_.RunUntilIdle();
}

struct AutofillAgentAcceptDataListSuggestionTestParams {
  std::string field_id;
  std::string expected_value_after_accept;
};

class AutofillAgentAcceptDataListSuggestionTest
    : public AutofillAgentTest,
      public WithParamInterface<
          AutofillAgentAcceptDataListSuggestionTestParams> {
 protected:
  void SetUp() override {
    AutofillAgentTest::SetUp();
    LoadHTML(Html());
  }

  static constexpr std::string_view Html() {
    return "<html>"
           "<input id='empty' type='email' multiple />"
           "<input id='multi_one' type='email' multiple "
           "value='one@example.com'/>"
           "<input id='multi_two' type='email' multiple"
           "  value='one@example.com,two@example.com'/>"
           "<input id='multi_trailing' type='email' multiple"
           "  value='one@example.com,two@example.com,'/>"
           "<input id='not_multi' type='email'"
           "  value='one@example.com,two@example.com,'/>"
           "<input id='not_email' type='text' multiple"
           "  value='one@example.com,two@example.com,'/>"
           "</html>";
  }
  static constexpr std::u16string_view DataListSuggestion() {
    return u"suggestion@example.com";
  }
};

INSTANTIATE_TEST_SUITE_P(
    ,
    AutofillAgentAcceptDataListSuggestionTest,
    ValuesIn(std::to_array<AutofillAgentAcceptDataListSuggestionTestParams>({
        // Empty text field; expect to populate with suggestion.
        {.field_id = "empty",
         .expected_value_after_accept = "suggestion@example.com"},
        // Single entry; expect to replace with suggestion.
        {.field_id = "multi_one",
         .expected_value_after_accept = "suggestion@example.com"},
        // Two comma-separated entries; expect to replace second with
        // suggestion.
        {.field_id = "multi_two",
         .expected_value_after_accept =
             "one@example.com,suggestion@example.com"},
        // Two comma-separated entries with trailing comma; expect to append
        // suggestion.
        {.field_id = "multi_trailing",
         .expected_value_after_accept =
             "one@example.com,two@example.com,suggestion@example.com"},
        // Do not apply this logic for a non-multiple or non-email field.
        {.field_id = "not_multi",
         .expected_value_after_accept = "suggestion@example.com"},
        {.field_id = "not_email",
         .expected_value_after_accept = "suggestion@example.com"},
    })),
    [](const TestParamInfo<
        AutofillAgentAcceptDataListSuggestionTest::ParamType>& info) {
      return info.param.field_id;
    });

// Tests that `AutofillAgent::AcceptDataListSuggestion` sets the field value
// correctly when accepting a datalist suggestion.
TEST_P(AutofillAgentAcceptDataListSuggestionTest, AcceptDataListSuggestion) {
  ASSERT_TRUE(SimulateElementClick(GetParam().field_id));

  WebInputElement input_element = GetInputElementById(GetParam().field_id);
  autofill_agent().AcceptDataListSuggestion(
      form_util::GetFieldRendererId(input_element),
      std::u16string{DataListSuggestion()});

  EXPECT_THAT(input_element,
              test::WebInputElementEq(
                  {.value = GetParam().expected_value_after_accept}));
}

// Tests that clicking on a select element triggers
// `mojom::AutofillDriver::SelectControlSelectionChanged` for that element.
TEST_F(AutofillAgentTest, SelectControlChanged) {
  LoadHTML(
      "<html>"
      "<form>"
      "<select id='color'><option value='red'>red</option><option "
      "value='blue'>blue</option></select>"
      "</form>"
      "</html>");

  std::string change_value =
      "var color = document.getElementById('color');"
      "color.selectedIndex = 1;";

  base::RunLoop run_loop;
  EXPECT_CALL(autofill_driver(),
              SelectControlSelectionChanged(
                  Property(&FormData::fields,
                           ElementsAre(test::FormFieldDescriptionEq(
                               {.name = u"color", .value = u"blue"}))),
                  _))
      .WillOnce(RunOnceClosure(run_loop.QuitClosure()));
  // The click simulation is necessary to give the frame transient user
  // activation, otherwise the select value-change event will be ignored by the
  // agent.
  ASSERT_TRUE(SimulateElementClick("color"));
  ExecuteJavaScriptForTests(change_value.c_str());
  std::move(run_loop).Run();
}

// Tests that `document.execCommand('insertText', ...)` on a focused text field
// with transient user activation does not trigger
// `mojom::AutofillDriver::TextFieldValueChanged`, whereas user input does.
TEST_F(AutofillAgentTest, TextFieldValueChangedIgnoresExecCommand) {
  LoadHTML(
      "<html>"
      "<form>"
      "<input type='email' id='email'>"
      "<button type='button' id='button'>Continue</button>"
      "</form>"
      "</html>");
  WaitForFormsSeen();

  EXPECT_CALL(autofill_driver(), TextFieldValueChanged).Times(0);

  // Give the frame transient user activation via an ordinary click.
  ASSERT_TRUE(SimulateElementClick("button"));
  ExecuteJavaScriptForTests(
      "var email = document.getElementById('email');"
      "email.focus();"
      "document.execCommand('insertText', false, 'sample@example.com');");
  task_environment_.RunUntilIdle();

  WebInputElement email_element = GetInputElementById("email");
  EXPECT_EQ(email_element.Value().Utf16(), u"sample@example.com");
  EXPECT_FALSE(autofill_agent().field_data_manager().DidUserType(
      GetFieldRendererIdById("email")));

  // Genuine user typing into the field still notifies the driver.
  base::RunLoop run_loop;
  EXPECT_CALL(
      autofill_driver(),
      TextFieldValueChanged(
          Property(&FormData::fields,
                   ElementsAre(test::FormFieldDescriptionEq(
                       {.name = u"email", .value = u"typed@example.com"}))),
          GetFieldRendererIdById("email"), _))
      .WillOnce(RunOnceClosure(run_loop.QuitClosure()));
  SimulateUserInputChangeForElement(email_element, "typed@example.com");
  std::move(run_loop).Run();
  EXPECT_TRUE(autofill_agent().field_data_manager().DidUserType(
      GetFieldRendererIdById("email")));
}

// A test fixture that sets the autofill agent's `focus_requires_scroll` config
// option to false.
class AutofillAgentTestWithoutFocusRequiresScroll : public AutofillAgentTest {
 public:
  void SetUp() override {
    AutofillAgentTest::SetUp();
    test_api(autofill_agent()).set_focus_requires_scroll(false);
  }
};

// Tests that DidChangeScrollOffset() does not cancel unrelated AutofillAgent
// callbacks such as OnTextFieldValueChanged().
TEST_F(AutofillAgentTestWithoutFocusRequiresScroll,
       DidChangeScrollOffsetDoesNotCancelOtherCallbacks) {
  LoadHTML("<form><input id=ff></form>");

  WebFormControlElement field =
      GetWebElementById("ff").DynamicTo<WebFormControlElement>();
  ASSERT_TRUE(field);
  FieldRendererId field_id = form_util::GetFieldRendererId(field);
  Focus("ff");
  test_api(autofill_agent())
      .ShowSuggestions(
          field, AutofillSuggestionTriggerSource::kFormControlElementClicked,
          /*form_cache=*/{}, /*password_request=*/std::nullopt);

  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  ExecuteJavaScriptForTests("document.getElementById('ff').value = 'a';");
  test_api(autofill_agent()).TextFieldValueChanged(field);

  EXPECT_CALL(autofill_driver(), TextFieldValueChanged(_, field_id, _));
  test_api(autofill_agent())
      .DidChangeScrollOffset(blink::mojom::ScrollType::kUser);
  task_environment_.RunUntilIdle();
}

class AutofillAgentTestHidePopupOnScroll : public AutofillAgentTest {
 public:
  void SetUp() override {
    AutofillAgentTest::SetUp();
    test_api(autofill_agent()).set_focus_requires_scroll(true);
    test_api(autofill_agent())
        .set_uses_keyboard_accessory_for_suggestions(false);
  }
};

// Tests that a scroll clamping event keeps the popup open.
TEST_F(AutofillAgentTestHidePopupOnScroll, ClampingScrollDoesNotHidePopup) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillIgnoreLayoutInducedScrollEvents};
  LoadHTML("<input id=ff>");
  Focus("ff");
  test_api(autofill_agent())
      .ShowSuggestions(
          GetFormControlElementById("ff"),
          AutofillSuggestionTriggerSource::kFormControlElementClicked,
          /*form_cache=*/{}, /*password_request=*/std::nullopt);
  ASSERT_TRUE(test_api(autofill_agent()).is_popup_possibly_visible());

  EXPECT_CALL(autofill_driver(), HidePopup).Times(0);
  test_api(autofill_agent())
      .DidChangeScrollOffset(blink::mojom::ScrollType::kClamping);

  task_environment_.RunUntilIdle();
  EXPECT_TRUE(test_api(autofill_agent()).is_popup_possibly_visible());
}

// Tests that a scroll anchoring event keeps the popup open.
TEST_F(AutofillAgentTestHidePopupOnScroll, AnchoringScrollDoesNotHidePopup) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillIgnoreLayoutInducedScrollEvents};
  LoadHTML("<input id=ff>");
  Focus("ff");
  test_api(autofill_agent())
      .ShowSuggestions(
          GetFormControlElementById("ff"),
          AutofillSuggestionTriggerSource::kFormControlElementClicked,
          /*form_cache=*/{}, /*password_request=*/std::nullopt);
  ASSERT_TRUE(test_api(autofill_agent()).is_popup_possibly_visible());

  EXPECT_CALL(autofill_driver(), HidePopup).Times(0);
  test_api(autofill_agent())
      .DidChangeScrollOffset(blink::mojom::ScrollType::kAnchoring);

  task_environment_.RunUntilIdle();
  EXPECT_TRUE(test_api(autofill_agent()).is_popup_possibly_visible());
}

// Tests that when the feature is disabled, popup is hidden on a clamping
// scroll.
TEST_F(AutofillAgentTestHidePopupOnScroll,
       ClampingScrollHidesPopupWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillIgnoreLayoutInducedScrollEvents);

  LoadHTML("<input id=ff>");
  Focus("ff");
  test_api(autofill_agent())
      .ShowSuggestions(
          GetFormControlElementById("ff"),
          AutofillSuggestionTriggerSource::kFormControlElementClicked,
          /*form_cache=*/{}, /*password_request=*/std::nullopt);
  ASSERT_TRUE(test_api(autofill_agent()).is_popup_possibly_visible());

  EXPECT_CALL(autofill_driver(), HidePopup);
  test_api(autofill_agent())
      .DidChangeScrollOffset(blink::mojom::ScrollType::kClamping);
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(test_api(autofill_agent()).is_popup_possibly_visible());
}

// Tests that a user scroll dismisses the popup.
TEST_F(AutofillAgentTestHidePopupOnScroll, UserScrollHidesPopup) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillIgnoreLayoutInducedScrollEvents};
  LoadHTML("<input id=ff>");
  Focus("ff");
  test_api(autofill_agent())
      .ShowSuggestions(
          GetFormControlElementById("ff"),
          AutofillSuggestionTriggerSource::kFormControlElementClicked,
          /*form_cache=*/{}, /*password_request=*/std::nullopt);
  ASSERT_TRUE(test_api(autofill_agent()).is_popup_possibly_visible());

  EXPECT_CALL(autofill_driver(), HidePopup);
  test_api(autofill_agent())
      .DidChangeScrollOffset(blink::mojom::ScrollType::kUser);

  task_environment_.RunUntilIdle();
  EXPECT_FALSE(test_api(autofill_agent()).is_popup_possibly_visible());
}

// Regression test for crbug.com/589800520:
//
// PrintBegin() can affect the scroll position when it applies the `@media
// print` style. PrintEnd() restores the pre-PrintBegin() scroll position.
// During the scroll restoration, no JavaScript events must be fired because
// Blink iterates `LocalFrame::saved_scroll_offsets_` during
// `RestoreScrollOffsets()`, and synchronous JS could reallocate that vector.
TEST_F(AutofillAgentTestHidePopupOnScroll,
       ScrollDoesNotTriggerSyncJsViaClearPreviewedForm) {
  // Ignore clamping scrolls during PrintBegin() so the popup stays open until
  // PrintEnd() runs blink::LocalFrame::RestoreScrollOffsets().
  base::test::ScopedFeatureList feature_list{
      features::kAutofillIgnoreLayoutInducedScrollEvents};
  // Disable both OmitBlurEventOnElementRemoval (status: "test") and
  // OmitBlurEventOnUserAgentShadowElementRemoval (status: "stable") so removing
  // a focused date-time sub-field still dispatches `blur` and exercises the
  // pre-crrev.com/c/8923186 synchronous JS hazard. Restore the defaults on
  // teardown.
  struct ScopedDisableOmitBlurEventOnElementRemoval {
    ScopedDisableOmitBlurEventOnElementRemoval() {
      blink::WebRuntimeFeatures::EnableFeatureFromString(
          "OmitBlurEventOnElementRemoval", false);
      blink::WebRuntimeFeatures::EnableFeatureFromString(
          "OmitBlurEventOnUserAgentShadowElementRemoval", false);
    }
    ScopedDisableOmitBlurEventOnElementRemoval(
        const ScopedDisableOmitBlurEventOnElementRemoval&) = delete;
    ScopedDisableOmitBlurEventOnElementRemoval& operator=(
        const ScopedDisableOmitBlurEventOnElementRemoval&) = delete;
    ~ScopedDisableOmitBlurEventOnElementRemoval() {
      blink::WebRuntimeFeatures::EnableFeatureFromString(
          "OmitBlurEventOnElementRemoval", true);
      blink::WebRuntimeFeatures::EnableFeatureFromString(
          "OmitBlurEventOnUserAgentShadowElementRemoval", true);
    }
  } omit_blur_disabled;
  GetWebFrameWidget()->SetFocus(true);
  LoadHTML(R"HTML(
    <style>
      #tall { height: 3000px; }
      @media print { #tall { height: 10px; } }
    </style>
    <form>
      <input id="t" type="text">
      <input id="ff" type="date">
    </form>
    <div id="tall"></div>
    <div id="host"></div>
  )HTML");
  GetWebFrameWidget()->Resize(gfx::Size(800, 600));

  // PrintBegin() shrinks `#tall` under `@media print`, saving the 1000px scroll
  // offset to restore in PrintEnd().
  // Setting `ff.value` marks `ff` dirty (so later changing its `value`
  // attribute defers rebuilding its shadow DOM until `SetSuggestedValue("")`
  // refreshes it).
  // `Focus("ff")` focuses an internal shadow-DOM sub-field.
  // Triggering suggestions on `t` marks a popup open without moving focus off
  // `ff`.
  // Previewing `ff` adds it to `previewed_elements_`.
  ExecuteJavaScriptForTests(
      "document.getElementById('ff').value = '2026-01-01';");
  Focus("ff");
  int is_focused = 0;
  ASSERT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"document.activeElement === document.getElementById('ff') ? 1 : 0",
      &is_focused));
  ASSERT_EQ(is_focused, 1);
  ExecuteJavaScriptForTests("window.scrollTo(0, 1000);");

  WebFormControlElement text_field = GetFormControlElementById("t");
  WebFormControlElement date_field = GetFormControlElementById("ff");
  ASSERT_TRUE(text_field && date_field);
  FieldRendererId date_field_id = form_util::GetFieldRendererId(date_field);

  autofill_agent().TriggerSuggestions(
      form_util::GetFieldRendererId(text_field),
      AutofillSuggestionTriggerSource::kOpenTextDataListChooser);
  ASSERT_TRUE(test_api(autofill_agent()).is_popup_possibly_visible());

  autofill_agent().ApplyFieldAction(mojom::FieldActionType::kReplaceAll,
                                    mojom::ActionPersistence::kPreview,
                                    date_field_id, u"2026-01-02",
                                    /*is_sensitive=*/false);
  ASSERT_EQ(date_field.SuggestedValue().Utf16(), u"2026-01-02");

  ExecuteJavaScriptForTests(R"JS(
    window.eventsDuringScroll = 0;
    const ff = document.getElementById('ff');
    // Updating the `value` attribute changes the step base on the dirty date
    // input without refreshing its shadow DOM yet. When ClearPreviewedForm()
    // later resets its suggested value, Blink rebuilds the shadow DOM, fails to
    // move focus to the new sub-field because `ff` has `visibility: hidden`,
    // and removes the still-focused old sub-field. This fires a `blur` event.
    //
    // In that `blur` listener, creating and scrolling 64 overflow:auto boxes
    // forces a reallocation of LocalFrame::saved_scroll_offsets_, crashing ASan
    // if fired synchronously during RestoreScrollOffsets().
    ff.setAttribute('value', '2026-01-03');
    ff.style.visibility = 'hidden';
    ff.addEventListener('blur', () => {
      window.eventsDuringScroll++;
      const host = document.getElementById('host');
      for (let i = 0; i < 64; ++i) {
        const s = document.createElement('div');
        s.style.cssText = 'overflow:auto;width:100px;height:100px;';
        const c = document.createElement('div');
        c.style.cssText = 'width:500px;height:500px;';
        s.appendChild(c);
        host.appendChild(s);
        s.scrollTop = 100;
        c.style.height = '10px';
      }
      host.offsetTop;
    }, true);
  )JS");

  // Enter and exit print layout mode: PrintBegin() applies `@media print`,
  // clamping scroll to 0 and saving the 1000px offset; PrintEnd() exits print
  // mode and calls RestoreScrollOffsets() to restore it, triggering
  // DidChangeScrollOffset().
  blink::WebPrintParams print_params(gfx::SizeF(800, 600));
  GetMainFrame()->PrintBegin(print_params, blink::WebNode());
  GetMainFrame()->PrintEnd();

  EXPECT_TRUE(test_api(autofill_agent()).is_popup_possibly_visible());
  EXPECT_EQ(date_field.SuggestedValue().Utf16(), u"2026-01-02");
  int event_count = 0;
  ASSERT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"window.eventsDuringScroll || 0", &event_count));
  EXPECT_EQ(event_count, 0);

  EXPECT_CALL(autofill_driver(), HidePopup);
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(test_api(autofill_agent()).is_popup_possibly_visible());
  EXPECT_TRUE(date_field.SuggestedValue().IsEmpty());
}

// Tests that suggestion availability updates the field identified by
// `field_id`.
TEST_F(AutofillAgentTest, SetSuggestionAvailabilityUsesFieldId) {
  LoadHTML("<body><input id=ff></body>");

  auto ax_context = std::make_unique<blink::WebAXContext>(
      GetDocument(), ui::kAXModeDefaultForTests);
  ax_context->UpdateAXForAllDocuments();

  blink::WebAXObject element_ax_object =
      blink::WebAXObject::FromWebNode(GetWebElementById("ff"));
  ui::AXNodeData node_data;
  element_ax_object.Serialize(&node_data, ui::AXMode::kExtendedProperties);
  ASSERT_FALSE(node_data.HasState(ax::mojom::State::kAutofillAvailable));

  autofill_agent().SetSuggestionAvailability(
      GetFieldRendererIdById("ff"),
      mojom::AutofillSuggestionAvailability::kAutofillAvailable);
  ax_context->UpdateAXForAllDocuments();

  node_data = ui::AXNodeData();
  element_ax_object.Serialize(&node_data, ui::AXMode::kExtendedProperties);
  EXPECT_TRUE(node_data.HasState(ax::mojom::State::kAutofillAvailable));
}

// Tests that accepting a datalist suggestion fills the field identified by
// `field_id`.
TEST_F(AutofillAgentTest, AcceptDataListSuggestionUsesFieldId) {
  LoadHTML("<body><input id=ff><input id=other></body>");

  autofill_agent().AcceptDataListSuggestion(GetFieldRendererIdById("ff"),
                                            u"Strawberry");

  WebFormControlElement field =
      GetWebElementById("ff").DynamicTo<WebFormControlElement>();
  WebFormControlElement other =
      GetWebElementById("other").DynamicTo<WebFormControlElement>();
  EXPECT_EQ(field.Value().Utf16(), u"Strawberry");
  EXPECT_TRUE(other.Value().IsEmpty());
}

// Tests that select option changes are ignored before Autofill fills a field.
TEST_F(AutofillAgentTest, SelectFieldOptionsChangedIgnoredWithoutFill) {
  LoadHTML("<form><select id=select_id><option>One</option></select></form>");

  EXPECT_CALL(autofill_driver(), SelectFieldOptionsDidChange).Times(0);
  test_api(autofill_agent())
      .SelectFieldOptionsChanged(
          GetWebElementById("select_id").DynamicTo<WebSelectElement>());
  task_environment_.FastForwardBy(base::Milliseconds(100));
}

// Tests that select option changes after filling use the changed select field.
TEST_F(AutofillAgentTest, SelectFieldOptionsChangedAfterFillUsesFieldId) {
  LoadHTML(
      "<form><select id=select_id><option value=one>One</option><option "
      "value=two>Two</option></select></form>");

  std::vector<WebFormElement> forms = GetDocument().GetOutermostForms();
  ASSERT_EQ(forms.size(), 1u);

  std::optional<FormData> form = ExtractFormData(forms.front());
  ASSERT_TRUE(form);
  ASSERT_EQ(form->fields().size(), 1u);

  test_api(*form).field(0).set_value(u"two");
  test_api(*form).field(0).set_selected_option_text(u"Two");
  test_api(*form).field(0).set_is_autofilled_according_to_renderer(true);
  autofill_agent().ApplyFieldsAction(
      mojom::FormActionType::kFill, mojom::ActionPersistence::kFill,
      GetFillData(form->fields()), FillId::Create(),
      /*supports_refill=*/false);

  ExecuteJavaScriptForTests(R"(
    const option = document.createElement('option');
    option.value = 'three';
    option.text = 'Three';
    document.getElementById('select_id').appendChild(option);
  )");

  WebSelectElement select =
      GetWebElementById("select_id").DynamicTo<WebSelectElement>();
  ASSERT_TRUE(select);
  FieldRendererId select_id = form_util::GetFieldRendererId(select);
  EXPECT_CALL(autofill_driver(), SelectFieldOptionsDidChange(_, select_id));
  test_api(autofill_agent()).SelectFieldOptionsChanged(select);
  task_environment_.FastForwardBy(base::Milliseconds(100));
}

// Tests that `AutofillAgent::TriggerSuggestions()` works for contenteditables.
TEST_F(AutofillAgentTest, TriggerSuggestionsForContenteditable) {
  LoadHTML(R"(<body><div id="ce" contenteditable></div></body>)");
  EXPECT_CALL(autofill_driver(),
              AskForValuesToFill(
                  _, GetFieldRendererIdById("ce"), _,
                  AutofillSuggestionTriggerSource::kComposeDialogLostFocus, _));
  autofill_agent().TriggerSuggestions(
      GetFieldRendererIdById("ce"),
      AutofillSuggestionTriggerSource::kComposeDialogLostFocus);
}

// Tests that `AutofillAgent::ApplyFormAction(kFill, kPreview)` and
// `AutofillAgent::ClearPreviewedForm()` correctly set/reset the autofill state
// of a field.
TEST_F(AutofillAgentTest, PreviewThenClear) {
  LoadHTML(R"(
    <form id="form_id">
      <input id="text_id">
    </form>
  )");

  std::vector<blink::WebFormElement> forms = GetDocument().GetOutermostForms();
  ASSERT_EQ(1U, forms.size());
  std::optional<FormData> form = ExtractFormData(forms.front());
  ASSERT_TRUE(form);
  ASSERT_EQ(form->fields().size(), 1u);
  blink::WebFormControlElement field =
      GetWebElementById("text_id").DynamicTo<blink::WebFormControlElement>();
  ASSERT_TRUE(field);

  test_api(*form).field(0).set_value(form->fields()[0].value() + u"AUTOFILLED");
  test_api(*form).field(0).set_is_autofilled_according_to_renderer(true);

  ASSERT_EQ(field.GetAutofillState(), blink::WebAutofillState::kNotFilled);
  autofill_agent().ApplyFieldsAction(
      mojom::FormActionType::kFill, mojom::ActionPersistence::kPreview,
      GetFillData(form->fields()), FillId::Create(),
      /*supports_refill=*/false);
  EXPECT_EQ(field.GetAutofillState(), blink::WebAutofillState::kPreviewed);
  autofill_agent().ClearPreviewedForm();
  EXPECT_EQ(field.GetAutofillState(), blink::WebAutofillState::kNotFilled);
}

// Tests that when JS adds a non-autofillable element to the DOM, we do not
// trigger a DOM reparse (for performance reasons).
TEST_F(AutofillAgentTest,
       DynamicElementNotificationFiltering_AddNonAutofillableElement) {
  LoadHTML(R"(<form id="form_id"> <input id="name"></form>)");
  const auto& extracted_forms =
      test_api(test_api(autofill_agent()).form_cache()).extracted_forms();
  ASSERT_EQ(num_extracted_forms(), 1u);
  ASSERT_EQ(extracted_forms.rbegin()->second->fields().size(), 1u);

  // Add a button to the form. We also modify the ID attribute of the first
  // input to be able to check whether the agent triggered a reparse or not.
  ExecuteJavaScriptForTests(R"(
    form = document.getElementById('form_id');
    button = document.createElement('button');
    button.type = 'submit';
    button.id = 'submit_button';
    form.appendChild(button);
    first_input = form.querySelectorAll('input')[0];
    first_input.id = 'new_name'
  )");
  EXPECT_FALSE(test_api(autofill_agent())
                   .process_forms_after_dynamic_change_timer()
                   .IsRunning());
  WaitForFormsSeen();

  ASSERT_EQ(num_extracted_forms(), 1u);
  // The JS changes to the ID are not reflected in the cache, meaning that the
  // cache was not updated as a result of executing the prior JS script.
  EXPECT_THAT(extracted_forms.rbegin()->second->fields(),
              ElementsAre(Property(&FormFieldData::id_attribute, u"name")));
}

// Tests that when JS adds an autofillable element to the DOM, we trigger a DOM
// reparse and update the cache.
TEST_F(AutofillAgentTest,
       DynamicElementNotificationFiltering_AddAutofillableElement) {
  LoadHTML(R"(<form id="form_id"> <input id="name"></form>)");
  const auto& extracted_forms =
      test_api(test_api(autofill_agent()).form_cache()).extracted_forms();
  ASSERT_EQ(num_extracted_forms(), 1u);
  ASSERT_EQ(extracted_forms.rbegin()->second->fields().size(), 1u);

  // Add a fourth text field. This should be detected by the agent and should
  // trigger a reparse.
  ExecuteJavaScriptForTests(R"(
    form = document.getElementById('form_id');
    second_input = document.createElement('input');
    second_input.type = 'text';
    second_input.id = 'new_field';
    form.appendChild(second_input);
  )");
  EXPECT_TRUE(test_api(autofill_agent())
                  .process_forms_after_dynamic_change_timer()
                  .IsRunning());
  WaitForFormsSeen();
  EXPECT_FALSE(test_api(autofill_agent())
                   .process_forms_after_dynamic_change_timer()
                   .IsRunning());

  ASSERT_EQ(num_extracted_forms(), 1u);
  // The added input should be visible in the cache now.
  EXPECT_EQ(extracted_forms.rbegin()->second->fields().size(), 2u);
}

// Tests that when JS adds a new form to the DOM, we trigger a DOM
// reparse and update the cache.
TEST_F(AutofillAgentTest, DynamicElementNotificationFiltering_AddForm) {
  LoadHTML(R"(<form id="form_id"> <input id="name"></form>)");
  ASSERT_EQ(num_extracted_forms(), 1u);

  // Add a second form. This should also be detected by the agent and should
  // trigger a reparse.
  ExecuteJavaScriptForTests(R"(
    second_form = document.createElement('form');
    second_form.id = 'second_form';
    input = document.createElement('input');
    input.type = 'text';
    input.id = 'second_form_input';
    second_form.appendChild(input);
    document.body.appendChild(second_form);
  )");
  EXPECT_TRUE(test_api(autofill_agent())
                  .process_forms_after_dynamic_change_timer()
                  .IsRunning());
  WaitForFormsSeen();
  EXPECT_FALSE(test_api(autofill_agent())
                   .process_forms_after_dynamic_change_timer()
                   .IsRunning());

  ASSERT_EQ(num_extracted_forms(), 2u);
}

struct SelectFillingTestCase {
  std::string test_name;

  // The block of HTML that represents the select element being tested.
  std::string html_select;

  // The value and text of the option that Autofill wants the agent to select.
  std::u16string fill_value;
  std::u16string fill_text;

  // The expected id, value and text of the option finally selected upon
  // autofilling, or `std::nullopt if no option` is selected.
  std::optional<std::string> expected_option_id;
  std::optional<std::u16string> expected_value;
  std::optional<std::u16string> expected_text;
};

class AutofillAgentSelectFillingTest
    : public AutofillAgentTest,
      public WithParamInterface<SelectFillingTestCase> {};

// Tests that select elements are correctly filled upon instructions by
// Autofill. Various examples are described in details below.
TEST_P(AutofillAgentSelectFillingTest, FillingSelectElements) {
  const auto& param = GetParam();
  LoadHTML(("<form>" + param.html_select + "</form>").c_str());

  std::vector<WebFormElement> forms = GetDocument().GetOutermostForms();
  ASSERT_EQ(forms.size(), 1u);

  std::optional<FormData> form = ExtractFormData(forms.front());
  ASSERT_TRUE(form);

  // Set the filling data.
  test_api(*form).field(0).set_value(param.fill_value);
  test_api(*form).field(0).set_selected_option_text(param.fill_text);
  test_api(*form).field(0).set_is_autofilled_according_to_renderer(true);

  autofill_agent().ApplyFieldsAction(
      mojom::FormActionType::kFill, mojom::ActionPersistence::kFill,
      GetFillData(form->fields()), FillId::Create(),
      /*supports_refill=*/false);

  // Verification Logic
  auto select = GetWebElementById("select_id").DynamicTo<WebSelectElement>();
  ASSERT_TRUE(select);
  EXPECT_EQ(select.GetAutofillState(), param.expected_option_id
                                           ? WebAutofillState::kAutofilled
                                           : WebAutofillState::kNotFilled);

  std::vector<WebElement> options = select.GetListItems();
  auto it = std::ranges::find_if(options, [](WebElement e) {
    return e.DynamicTo<WebOptionElement>() &&
           e.DynamicTo<WebOptionElement>().IsSelected();
  });

  if (param.expected_option_id) {
    ASSERT_NE(it, options.end());
    auto selected_option = it->DynamicTo<WebOptionElement>();
    EXPECT_EQ(selected_option.GetIdAttribute().Ascii(),
              param.expected_option_id);
    EXPECT_EQ(selected_option.Value().Utf16(), param.expected_value);
    EXPECT_EQ(selected_option.GetText().Utf16(), param.expected_text);
  } else {
    ASSERT_EQ(it, options.end());
  }
}

INSTANTIATE_TEST_SUITE_P(
    AllScenarios,
    AutofillAgentSelectFillingTest,
    ::testing::Values(
        // Everything is unique, filling info match a unique option, filling
        // works as expected.
        SelectFillingTestCase{.test_name = "UniqueMatch",
                              .html_select = R"(
              <select id="select_id">
                <option id="1" value="val_a">Option A</option>
                <option id="2" value="val_b">Option B</option>
              </select>)",
                              .fill_value = u"val_b",
                              .fill_text = u"Option B",
                              .expected_option_id = "2",
                              .expected_value = u"val_b",
                              .expected_text = u"Option B"},
        // Value is equal for two options, but text disambiguates them. Filling
        // info match a unique option, filling works as expected.
        SelectFillingTestCase{.test_name = "DuplicateValueUniqueText",
                              .html_select = R"(
              <select id="select_id">
                <option id="1" value="val_a">Option A</option>
                <option id="2" value="val_b">Option B1</option>
                <option id="3" value="val_b">Option B2</option>
              </select>)",
                              .fill_value = u"val_b",
                              .fill_text = u"Option B2",
                              .expected_option_id = "3",
                              .expected_value = u"val_b",
                              .expected_text = u"Option B2"},
        // Value is equal for two options, but text disambiguates them. Filling
        // value matches the two options, but filling text does not correspond
        // to any of them. Filling then falls back to standard value-filling,
        // resulting in the first of the two options being selected.
        SelectFillingTestCase{
            .test_name = "DuplicateValueMismatchedTextFallback",
            .html_select = R"(
              <select id="select_id">
                <option id="1" value="val_a">Option A</option>
                <option id="2" value="val_b">Option B1</option>
                <option id="3" value="val_b">Option B2</option>
              </select>)",
            .fill_value = u"val_b",
            .fill_text = u"Option A",
            .expected_option_id = "2",
            .expected_value = u"val_b",
            .expected_text = u"Option B1"},
        // Value and text are equal for two options. Filling selects the first
        // of the two options.
        SelectFillingTestCase{.test_name = "DuplicateValueAndText",
                              .html_select = R"(
              <select id="select_id">
                <option id="1" value="val_a">Option A</option>
                <option id="2" value="val_b">Option B</option>
                <option id="3" value="val_b">Option B</option>
              </select>)",
                              .fill_value = u"val_b",
                              .fill_text = u"Option B",
                              .expected_option_id = "2",
                              .expected_value = u"val_b",
                              .expected_text = u"Option B"},
        // Filling value is not found in the list. Field should remain unfilled.
        SelectFillingTestCase{.test_name = "NoValueMatch",
                              .html_select = R"(
              <select id="select_id">
                <option id="1" value="val_a">Option A</option>
                <option id="2" value="val_b">Option B</option>
              </select>)",
                              .fill_value = u"val_c",
                              .fill_text = u"Option B",
                              .expected_option_id = std::nullopt,
                              .expected_value = std::nullopt,
                              .expected_text = std::nullopt}),
    [](const TestParamInfo<AutofillAgentSelectFillingTest::ParamType>& info) {
      // Makes test output readable in the console
      return info.param.test_name;
    });

class AutofillAgentTestNavigationReset : public AutofillAgentTest {
 public:
  std::unique_ptr<AutofillAgent> CreateAutofillAgent(
      content::RenderFrame* render_frame,
      std::unique_ptr<PasswordAutofillAgent> password_autofill_agent,
      std::unique_ptr<PasswordGenerationAgent> password_generation_agent,
      blink::AssociatedInterfaceRegistry* associated_interfaces) override {
    return std::make_unique<MockAutofillAgent>(
        render_frame, std::move(password_autofill_agent),
        std::move(password_generation_agent), associated_interfaces);
  }

  MockAutofillAgent& autofill_agent() {
    return static_cast<MockAutofillAgent&>(AutofillAgentTest::autofill_agent());
  }
};

TEST_F(AutofillAgentTestNavigationReset, NavigationResetsIsDomContentLoaded) {
  std::vector<bool> is_dom_content_loaded;
  EXPECT_CALL(autofill_agent(), DidDispatchDOMContentLoadedEvent)
      .WillRepeatedly([&] {
        is_dom_content_loaded.push_back(
            test_api(autofill_agent()).is_dom_content_loaded());
        autofill_agent().OverriddenDidDispatchDOMContentLoadedEvent();
        is_dom_content_loaded.push_back(
            test_api(autofill_agent()).is_dom_content_loaded());
      });
  LoadHTML(R"(Hello world)");
  LoadHTML(R"(Hello world)");
  EXPECT_THAT(is_dom_content_loaded, ElementsAre(false, true, false, true));
}

// Test fixture for FocusedElementChanged().
class AutofillAgentTestFocus : public AutofillAgentTest {
 public:
  // A permutation of the fields. Cycling through these fields guarantees a
  // diverse collection of transitions:
  // - [un]owned -> [un]owned (all four combinations),
  // - <input>, <select>, <textarea>, contenteditable
  static constexpr std::array kPermutationOfFields = {
      "owned_field",  "owned_select",  "unowned_field",  "contenteditable",
      "owned_field2", "unowned_field", "unowned_select", "owned_select2"};

  void SetUp() override {
    AutofillAgentTest::SetUp();
    LoadHTML(R"(
      <html>
      <div id=uneditable></div>
      <div id=contenteditable contenteditable></div>
      <input id=unowned_field>
      <select id=unowned_select><option>Something</option></select>
      <form>
        <input id=owned_field>
        <select id=owned_select><option>Something</option></select>
      </form>
      <form>
        <textarea id=owned_field2></textarea>
        <select id=owned_select2><option>Something</option></select>
      </form>
    )");
    for (std::string_view id : kPermutationOfFields) {
      ASSERT_TRUE(GetWebElementById(id));
    }
  }

  void FocusedElementChanged(blink::WebElement e) {
    test_api(autofill_agent()).FocusedElementChanged(e);
    task_environment_.RunUntilIdle();
  }

  void FocusedElementChanged(std::string_view id) {
    blink::WebElement e = GetWebElementById(id);
    ASSERT_TRUE(e) << "Field " << id << " doesn't exist";
    FocusedElementChanged(e);
  }
};

// Tests that when the focus moves from field to field, FocusedElementChanged()
// fires FocusOnFormField() and FocusOnNonFormField().
TEST_F(AutofillAgentTestFocus, FireFocusEventsWhenCyclingThroughFields) {
  testing::MockFunction<void(std::string_view)> checkpoint;
  {
    testing::InSequence s;
    // Moves the focus one field to another.
    for (std::string_view id : kPermutationOfFields) {
      EXPECT_CALL(checkpoint, Call(id));
      EXPECT_CALL(autofill_driver(), FocusOnNonFormField).Times(0);
      EXPECT_CALL(autofill_driver(),
                  FocusOnFormField(_, GetFieldRendererIdById(id)));
    }
  }
  for (std::string_view id : kPermutationOfFields) {
    checkpoint.Call(id);
    FocusedElementChanged(id);
  }
}

// Tests that when the focus switches between an uneditable <div> and
// a field, FocusedElementChanged() fires FocusOnFormField() and
// FocusOnNonFormField().
TEST_F(AutofillAgentTestFocus,
       FireFocusEventsWhenSwitchingBetweenFieldAndNonField) {
  testing::MockFunction<void(std::string_view)> checkpoint;
  {
    testing::InSequence s;
    for (std::string_view id : kPermutationOfFields) {
      EXPECT_CALL(checkpoint, Call("uneditable"));
      EXPECT_CALL(autofill_driver(), FocusOnNonFormField);
      EXPECT_CALL(autofill_driver(), FocusOnFormField).Times(0);
      EXPECT_CALL(checkpoint, Call(id));
      EXPECT_CALL(autofill_driver(), FocusOnNonFormField).Times(0);
      EXPECT_CALL(autofill_driver(),
                  FocusOnFormField(_, GetFieldRendererIdById(id)));
    }
  }
  for (std::string_view id : kPermutationOfFields) {
    checkpoint.Call("uneditable");
    FocusedElementChanged("uneditable");
    checkpoint.Call(id);
    FocusedElementChanged(id);
  }
}

// Tests that FocusedElementChanged() treats null as a non-FormField.
TEST_F(AutofillAgentTestFocus, FireFocusEventsForNullElement) {
  testing::MockFunction<void(std::string_view)> checkpoint;
  {
    testing::InSequence s;
    EXPECT_CALL(checkpoint, Call("owned_field"));
    EXPECT_CALL(autofill_driver(), FocusOnFormField);
    EXPECT_CALL(checkpoint, Call("null"));
    EXPECT_CALL(autofill_driver(), FocusOnNonFormField);
    EXPECT_CALL(checkpoint, Call("contenteditable"));
    EXPECT_CALL(autofill_driver(), FocusOnFormField);
    EXPECT_CALL(checkpoint, Call("null"));
    EXPECT_CALL(autofill_driver(), FocusOnNonFormField);
  }
  checkpoint.Call("owned_field");
  FocusedElementChanged("owned_field");
  checkpoint.Call("null");
  FocusedElementChanged(blink::WebElement());
  checkpoint.Call("contenteditable");
  FocusedElementChanged("contenteditable");
  checkpoint.Call("null");
  FocusedElementChanged(blink::WebElement());
}

// Tests that focusing an input element, removing it from the DOM, and then
// shifting focus away allows the input element to be garbage collected (i.e.,
// it doesn't leak memory via C++ persistent roots in AutofillAgent).
// Times out on asan: https://issues.chromium.org/issues/524395187
#if defined(ADDRESS_SANITIZER)
#define MAYBE_InputElementIsGarbageCollectedAfterRemoval \
  DISABLED_InputElementIsGarbageCollectedAfterRemoval
#else
#define MAYBE_InputElementIsGarbageCollectedAfterRemoval \
  InputElementIsGarbageCollectedAfterRemoval
#endif
TEST_F(AutofillAgentTestFocus,
       MAYBE_InputElementIsGarbageCollectedAfterRemoval) {
  // Setup FinalizationRegistry in JS to track the element.
  ExecuteJavaScriptForTests(R"(
    window.element_collected = false;
    window.registry = new FinalizationRegistry(() => {
      window.element_collected = true;
    });

    // Create and append input.
    window.input_element = document.createElement("input");
    window.input_element.id = "test_leak_input";
    document.body.appendChild(window.input_element);

    // Register it.
    window.registry.register(window.input_element, "token");
  )");

  // Focus the element using JS focus.
  Focus("test_leak_input");
  EXPECT_EQ(autofill_agent().last_queried_element(),
            GetWebElementById("test_leak_input"));

  // Remove the element and release JS reference.
  ExecuteJavaScriptForTests(R"(
    {
      let el = document.getElementById("test_leak_input");
      el.remove();
    }
    window.input_element = null; // Release JS reference.
  )");

  // Focus uneditable to trigger focus loss in AutofillAgent.
  Focus("uneditable");

  // Trigger GC and wait until the element is collected.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    Isolate()->RequestGarbageCollectionForTesting(
        v8::Isolate::kFullGarbageCollection);
    int collected = 0;
    return ExecuteJavaScriptAndReturnIntValue(
               u"window.element_collected ? 1 : 0", &collected) &&
           collected == 1;
  }));
}

// This test fixture initializes the agent to use platform autofill. The agent
// expects the client counterpart to forward requests to the platform instead of
// using an embedder-specific implementation. This behavior matches Android
// Autofill in WebViews and 3P Mode in Chrome.
class AutofillAgentTestUsingPlatformAutofill : public AutofillAgentTest {
 public:
  std::unique_ptr<AutofillAgent> CreateAutofillAgent(
      content::RenderFrame* render_frame,
      std::unique_ptr<PasswordAutofillAgent> password_autofill_agent,
      std::unique_ptr<PasswordGenerationAgent> password_generation_agent,
      blink::AssociatedInterfaceRegistry* associated_interfaces) override {
    EnablePlatformAutofillForFrame(render_frame);
    return std::make_unique<AutofillAgent>(
        render_frame, std::move(password_autofill_agent),
        std::move(password_generation_agent), associated_interfaces);
  }
};

// Tests that the agent in 3P mode doesn't fill insecure forms.
TEST_F(AutofillAgentTestUsingPlatformAutofill, InactiveWithoutSecureContext) {
  EXPECT_CALL(autofill_driver(), FormsSeen);
  LoadHTMLWithUrlOverride("<body><form><input id=ff></form></body>",
                          "http://example.com");  // Insecure context!
  WaitForFormsSeen();

  EXPECT_CALL(autofill_driver(), AskForValuesToFill).Times(0);
  autofill_agent().TriggerSuggestions(
      GetFieldRendererIdById("ff"),
      AutofillSuggestionTriggerSource::kFormControlElementClicked);
  task_environment_.RunUntilIdle();
}

// Tests that the agent in 3P mode does fill secure forms.
TEST_F(AutofillAgentTestUsingPlatformAutofill,
       AskForValuesToFillWithSecureContext) {
  EXPECT_CALL(autofill_driver(), FormsSeen);
  LoadHTMLWithUrlOverride("<body><form><input id=ff></form></body>",
                          "https://example.com");  // Needs secure context!
  WaitForFormsSeen();

  EXPECT_CALL(autofill_driver(), AskForValuesToFill);
  autofill_agent().TriggerSuggestions(
      GetFieldRendererIdById("ff"),
      AutofillSuggestionTriggerSource::kFormControlElementClicked);
  task_environment_.RunUntilIdle();
}

// Test fixture for caret position extraction and movement detection.
class AutofillAgentTestCaret : public AutofillAgentTest,
                               public WithParamInterface<FormControlType> {
 public:
  FormControlType form_control_type() const { return GetParam(); }

  void SetUp() override {
    AutofillAgentTest::SetUp();
    switch (form_control_type()) {
      case FormControlType::kContentEditable:
        LoadHTML(
            R"(<div id=f contenteditable
               style="width: 10em; height: 3ex;">012345</div>)");
        break;
      case FormControlType::kInputText:
        LoadHTML(R"(<input id=f value=012345>)");
        break;
      case FormControlType::kTextArea:
        LoadHTML(R"(<textarea id=f>012345</textarea>)");
        break;
      default:
        NOTREACHED();
    }
  }

  blink::WebElement GetElement() { return GetWebElementById("f"); }

  void TriggerAskForValuesToFill() {
    switch (form_control_type()) {
      case FormControlType::kContentEditable:
        test_api(autofill_agent())
            .ShowSuggestionsForContentEditable(GetElement(), {});
        break;
      case FormControlType::kInputText:
      case FormControlType::kTextArea:
        test_api(autofill_agent())
            .ShowSuggestions(
                GetElement().DynamicTo<blink::WebFormControlElement>(),
                AutofillSuggestionTriggerSource::kFormControlElementClicked,
                /*form_cache=*/{},
                /*password_request=*/std::nullopt);
        break;
      default:
        NOTREACHED();
    }
    task_environment_.RunUntilIdle();
  }

  void SetCaret(int begin, int end, base::TimeDelta pause_for) {
    switch (form_control_type()) {
      case FormControlType::kContentEditable:
        ExecuteJavaScriptForTests(base::StringPrintf(
            R"(var c = document.getElementById('f').firstChild;
               document.getSelection().setBaseAndExtent(c, %d, c, %d);)",
            begin, end));
        break;
      case FormControlType::kInputText:
      case FormControlType::kTextArea:
        ExecuteJavaScriptForTests(base::StringPrintf(
            R"(document.getElementById('f').setSelectionRange(%d, %d);)", begin,
            end));
        break;
      default:
        NOTREACHED();
    }
    task_environment_.FastForwardBy(pause_for);
  }
};

INSTANTIATE_TEST_SUITE_P(AutofillAgentTest,
                         AutofillAgentTestCaret,
                         ::testing::Values(FormControlType::kTextArea,
                                           FormControlType::kContentEditable));

// Tests that AskForValuesToFill() is parameterized with the caret position.
TEST_P(AutofillAgentTestCaret, AskForValuesToFillContainsCaret) {
  FormData form;
  gfx::Rect caret_bounds;
  EXPECT_CALL(autofill_driver(), AskForValuesToFill)
      .WillOnce(DoAll(SaveArg<0>(&form), SaveArg<2>(&caret_bounds)));
  Focus("f");
  TriggerAskForValuesToFill();
  EXPECT_FALSE(form.fields()[0].bounds().IsEmpty());
  EXPECT_FALSE(caret_bounds.origin().IsOrigin());
  EXPECT_GT(caret_bounds.height(), 0);
  EXPECT_TRUE(form.fields()[0].bounds().Contains(gfx::RectF(caret_bounds)));
}

// Tests that CaretMovedInFormField() is fired for each caret movement, provided
// there's enough time between the movements.
TEST_P(AutofillAgentTestCaret, MovingCaretSlowlyFiresEvent) {
  std::array<FormData, 3> forms;
  std::array<gfx::Rect, 3> caret_bounds;
  testing::MockFunction<void(std::string_view)> checkpoint;
  {
    testing::InSequence s;
    EXPECT_CALL(checkpoint, Call("focus"));
    EXPECT_CALL(autofill_driver(), CaretMovedInFormField)
        .WillOnce(DoAll(SaveArg<0>(&forms[0]), SaveArg<2>(&caret_bounds[0])));
    EXPECT_CALL(checkpoint, Call("first move"));
    EXPECT_CALL(autofill_driver(), CaretMovedInFormField)
        .WillOnce(DoAll(SaveArg<0>(&forms[1]), SaveArg<2>(&caret_bounds[1])));
    EXPECT_CALL(checkpoint, Call("second move"));
    EXPECT_CALL(autofill_driver(), CaretMovedInFormField)
        .WillOnce(DoAll(SaveArg<0>(&forms[2]), SaveArg<2>(&caret_bounds[2])));
    EXPECT_CALL(checkpoint, Call("done"));
  }
  checkpoint.Call("focus");
  Focus("f");
  checkpoint.Call("first move");
  SetCaret(1, 1, /*pause_for=*/base::Seconds(1));
  checkpoint.Call("second move");
  SetCaret(2, 2, /*pause_for=*/base::Seconds(1));
  checkpoint.Call("done");
  EXPECT_TRUE(
      forms[0].fields()[0].bounds().Contains(gfx::RectF(caret_bounds[0])));
  EXPECT_TRUE(
      forms[1].fields()[0].bounds().Contains(gfx::RectF(caret_bounds[1])));
  EXPECT_TRUE(
      forms[2].fields()[0].bounds().Contains(gfx::RectF(caret_bounds[2])));
  EXPECT_FALSE(caret_bounds[0].origin().IsOrigin());
  EXPECT_FALSE(caret_bounds[1].origin().IsOrigin());
  EXPECT_FALSE(caret_bounds[2].origin().IsOrigin());
  EXPECT_NE(caret_bounds[0], caret_bounds[1]);
  EXPECT_NE(caret_bounds[0], caret_bounds[2]);
  EXPECT_NE(caret_bounds[1], caret_bounds[2]);
}

// Tests that CaretMovedInFormField() is fired in a throttled manner when the
// caret moves fast.
TEST_P(AutofillAgentTestCaret, MovingCaretFastThrottlesEvent) {
  testing::MockFunction<void(std::string_view)> checkpoint;
  {
    testing::InSequence s;
    EXPECT_CALL(checkpoint, Call("focus"));
    EXPECT_CALL(autofill_driver(), CaretMovedInFormField);
    EXPECT_CALL(checkpoint, Call("first move"));
    EXPECT_CALL(autofill_driver(), CaretMovedInFormField);
    EXPECT_CALL(checkpoint, Call("second move is ignored"));
    EXPECT_CALL(autofill_driver(), CaretMovedInFormField).Times(0);
    EXPECT_CALL(checkpoint, Call("third move is throttled"));
    EXPECT_CALL(autofill_driver(), CaretMovedInFormField).Times(0);
    EXPECT_CALL(checkpoint, Call("timer expires"));
    EXPECT_CALL(autofill_driver(), CaretMovedInFormField);
    EXPECT_CALL(checkpoint, Call("done"));
  }
  checkpoint.Call("focus");
  Focus("f");
  checkpoint.Call("first move");
  SetCaret(1, 1, /*pause_for=*/base::Milliseconds(1));
  checkpoint.Call("second move is ignored");
  SetCaret(2, 2, /*pause_for=*/base::Milliseconds(1));
  checkpoint.Call("third move is throttled");
  SetCaret(3, 3, /*pause_for=*/base::Milliseconds(1));
  checkpoint.Call("timer expires");
  task_environment_.FastForwardBy(base::Seconds(1));
  checkpoint.Call("done");
}

// Tests that selecting text fires CaretMovedInFormField() with the text
// selection.
TEST_P(AutofillAgentTestCaret, SelectionFiresEvent) {
  testing::MockFunction<void(std::string_view)> checkpoint;
  {
    testing::InSequence s;
    EXPECT_CALL(checkpoint, Call("focus"));
    EXPECT_CALL(autofill_driver(),
                CaretMovedInFormField(FieldsAre(HasSelectedText(u"")), _, _));
    EXPECT_CALL(checkpoint, Call("selection"));
    EXPECT_CALL(
        autofill_driver(),
        CaretMovedInFormField(FieldsAre(HasSelectedText(u"123")), _, _));
    EXPECT_CALL(checkpoint, Call("done"));
  }
  checkpoint.Call("focus");
  Focus("f");
  checkpoint.Call("selection");
  SetCaret(1, 4, /*pause_for=*/base::Seconds(1));
  checkpoint.Call("done");
}

// Tests fixture for click handling.
class AutofillAgentTestClick : public AutofillAgentTest,
                               public WithParamInterface<const char*> {
 public:
  const char* field_html() const { return GetParam(); }

  void SetUp() override {
    AutofillAgentTest::SetUp();
    // The DIV and SPAN dimensions are chosen so that
    // - an empty DIV is clickable and
    // - clicking on a non-empty DIV hits the node (a text node or SPAN) inside
    //   that DIV.
    LoadHTML(base::StringPrintf(R"(<html>
                                   <style>
                                   div { width: 5em; height: 2ex; }
                                   </style>
                                   <body>
                                   <div id=other></div>
                                   %s)",
                                field_html()));
  }
};

INSTANTIATE_TEST_SUITE_P(
    AutofillAgentTest,
    AutofillAgentTestClick,
    ::testing::Values(R"(<input id=f>)",
                      R"(<textarea id=f></textarea>)",
                      R"(<div contenteditable id=f></div>)",
                      R"(<div contenteditable id=f>Hello world</div>)",
                      R"(<div contenteditable id=f><div></div></div>)"));

// Tests that clicking on a field triggers AskForValuesToFillOnClick().
// TODO(crbug.com/342126797): Fix Android's OnAskForValuesToFill() event.
#if !BUILDFLAG(IS_ANDROID)
#define MAYBE_AskForValuesToFillOnClick AskForValuesToFillOnClick
#else
#define MAYBE_AskForValuesToFillOnClick DISABLED_AskForValuesToFillOnClick
#endif
TEST_P(AutofillAgentTestClick, MAYBE_AskForValuesToFillOnClick) {
  testing::MockFunction<void(std::string_view)> checkpoint;
  {
    testing::InSequence s;
    FieldRendererId field = GetFieldRendererIdById("f");

    EXPECT_CALL(checkpoint, Call("click on field"));
    EXPECT_CALL(autofill_driver(),
                AskForValuesToFill(_, field, _, _, Eq(std::nullopt)));

    EXPECT_CALL(checkpoint, Call("click on field"));
    EXPECT_CALL(autofill_driver(),
                AskForValuesToFill(_, field, _, _, Eq(std::nullopt)));

    EXPECT_CALL(checkpoint, Call("click outside of field"));
    EXPECT_CALL(autofill_driver(), AskForValuesToFill).Times(0);

    EXPECT_CALL(checkpoint, Call("right click on field"));
    EXPECT_CALL(autofill_driver(), AskForValuesToFill).Times(0);
    EXPECT_CALL(
        autofill_driver(),
        AskForValuesToFill(
            _, _, _,
            AutofillSuggestionTriggerSource::kTextareaFocusedWithoutClick,
            Eq(std::nullopt)))
        .Times(AtMost(1));
  }

  // Makes sure the next AskForValuesToFill() event is not throttled in
  // AutofillAgent.
  auto skip_throttle = [this]() {
    task_environment_.FastForwardBy(base::Seconds(1));
  };

  WaitForFormsSeen();

  skip_throttle();
  checkpoint.Call("click on field");
  Click("f");

  skip_throttle();
  checkpoint.Call("click on field");
  Click("f");

  skip_throttle();
  checkpoint.Call("click outside of field");
  Click("other");

  skip_throttle();
  checkpoint.Call("right click on field");
  RightClick("f");
}

// Tests that DOMContentLoaded() emits a metric.
TEST_F(AutofillAgentTest, DOMContentLoadedEmitsMetric) {
  base::HistogramTester histogram_tester;
  LoadHTML(R"(
    <p>Hello world</p>
  )");
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "Autofill.DOMContentLoadedInOutermostMainFrame"),
              base::BucketsAre(base::Bucket(true, 1), base::Bucket(false, 0)));
}

// Tests that AutofillAgent::RequestRefill() registers a callback that is called
// when the corresponding ApplyFieldsAction() message is received.
TEST_F(AutofillAgentTest, RequestRefill) {
  const FillId fill_id = FillId::Create();
  std::vector<FormData> forms;
  base::MockOnceCallback<void(bool)> on_refill;
  base::RunLoop run_loop;
  {
    testing::InSequence in_sequence;
    EXPECT_CALL(autofill_driver(), FormsSeen).WillOnce(SaveArg<0>(&forms));
    EXPECT_CALL(autofill_driver(), RequestRefill)
        .WillOnce([&](const FillId& fill) {
          FormFieldData field = forms.front().fields().front();
          autofill_agent().ApplyFieldsAction(
              mojom::FormActionType::kFill, mojom::ActionPersistence::kFill,
              {FormFieldData::FillData(field)}, fill_id,
              /*supports_refill=*/false);
        });
    EXPECT_CALL(on_refill, Run(true));
    EXPECT_CALL(autofill_driver(), FormsSeen)
        .WillOnce(RunOnceClosure(run_loop.QuitClosure()));
  }
  LoadHTML(R"(<form><input></form>)");
  WaitForFormsSeen();
  autofill_agent().RequestRefill(*fill_id, on_refill.Get());
  std::move(run_loop).Run();
}

// Tests that AutofillAgent::RequestRefill() registers a callback that is called
// after a timeout if no refill happens.
TEST_F(AutofillAgentTest, RequestRefillTimesOut) {
  const FillId fill_id = FillId::Create();
  std::vector<FormData> forms;
  base::MockOnceCallback<void(bool)> on_refill;
  base::RunLoop run_loop;
  {
    testing::InSequence in_sequence;
    EXPECT_CALL(autofill_driver(), FormsSeen).WillOnce(SaveArg<0>(&forms));
    EXPECT_CALL(autofill_driver(), RequestRefill(fill_id))
        .WillOnce([&](const FillId& fill) {
          FormFieldData field = forms.front().fields().front();
          // None of the three ApplyFieldsAction() calls below is a refill:
          // They're a preview, an undo, and a fill with a different FillId.
          // So they must not call `on_refill`.
          autofill_agent().ApplyFieldsAction(
              mojom::FormActionType::kFill, mojom::ActionPersistence::kPreview,
              {FormFieldData::FillData(field)}, fill_id,
              /*supports_refill=*/false);
          autofill_agent().ApplyFieldsAction(
              mojom::FormActionType::kUndo, mojom::ActionPersistence::kFill,
              {FormFieldData::FillData(field)}, fill_id,
              /*supports_refill=*/false);
          autofill_agent().ApplyFieldsAction(
              mojom::FormActionType::kFill, mojom::ActionPersistence::kFill,
              {FormFieldData::FillData(field)}, FillId::Create(),
              /*supports_refill=*/false);
        });
    EXPECT_CALL(autofill_driver(), FormsSeen).Times(2);
    EXPECT_CALL(on_refill, Run(false))
        .WillOnce(RunOnceClosure(run_loop.QuitClosure()));
  }
  LoadHTML(R"(<form><input></form>)");
  WaitForFormsSeen();
  autofill_agent().RequestRefill(*fill_id, on_refill.Get());
  std::move(run_loop).Run();
}

// Test that calling `ShouldThrottleAskForValuesToFill()` twice returns `true`
// in the second case if the first `trigger_source` is not throttleable but the
// second is.
TEST_F(AutofillAgentTest,
       ThrottleAskForValuesToFill_UnthrottlableThenThrottlable) {
  base::test::ScopedFeatureList scoped_feature_list{
      features::kAutofillThrottleAskForValuesToFillByTriggerSource};
  EXPECT_FALSE(
      test_api(autofill_agent())
          .ShouldThrottleAskForValuesToFill(
              FieldRendererId(1),
              AutofillSuggestionTriggerSource::kManualFallbackPasswords));
  EXPECT_TRUE(
      test_api(autofill_agent())
          .ShouldThrottleAskForValuesToFill(
              FieldRendererId(1),
              AutofillSuggestionTriggerSource::kFormControlElementClicked));
}

// Tests that `ApplyFieldAction` with `FieldActionType::kReplaceAll` fills and
// previews `FormControlType::kSelectOne` (`<select>`) elements (used by
// `send_tab_to_self::ReceivedTabFormsFiller`).
TEST_F(AutofillAgentTest, ApplyFieldAction_SelectOneElement) {
  using mojom::ActionPersistence;
  using mojom::FieldActionType;

  LoadHTML(R"(
    <form id="form_id">
      <select id="select_id">
        <option value="">Choose...</option>
        <option value="US">United States</option>
        <option value="CA">Canada</option>
      </select>
    </form>
  )");

  WebSelectElement select =
      GetWebElementById("select_id").DynamicTo<WebSelectElement>();
  ASSERT_TRUE(select);
  FieldRendererId field_id = form_util::GetFieldRendererId(select);

  autofill_agent().ApplyFieldAction(FieldActionType::kReplaceAll,
                                    ActionPersistence::kPreview, field_id,
                                    u"US", /*is_sensitive=*/false);
  EXPECT_EQ(select.SuggestedValue().Utf16(), u"US");
  EXPECT_EQ(select.Value().Utf16(), u"");
  EXPECT_EQ(select.GetAutofillState(), WebAutofillState::kPreviewed);

  autofill_agent().ClearPreviewedForm();
  EXPECT_TRUE(select.SuggestedValue().IsEmpty());
  EXPECT_EQ(select.GetAutofillState(), WebAutofillState::kNotFilled);

  autofill_agent().ApplyFieldAction(FieldActionType::kReplaceAll,
                                    ActionPersistence::kPreview, field_id,
                                    u"INVALID", /*is_sensitive=*/false);
  EXPECT_TRUE(select.SuggestedValue().IsEmpty());
  EXPECT_EQ(select.GetAutofillState(), WebAutofillState::kNotFilled);

  autofill_agent().ApplyFieldAction(FieldActionType::kReplaceAll,
                                    ActionPersistence::kFill, field_id, u"CA",
                                    /*is_sensitive=*/false);
  EXPECT_EQ(select.Value().Utf16(), u"CA");
  EXPECT_EQ(select.GetAutofillState(), WebAutofillState::kAutofilled);

  autofill_agent().ApplyFieldAction(FieldActionType::kSelectAll,
                                    ActionPersistence::kFill, field_id, u"",
                                    /*is_sensitive=*/false);
  EXPECT_EQ(select.Value().Utf16(), u"CA");
  EXPECT_EQ(select.GetAutofillState(), WebAutofillState::kAutofilled);

  autofill_agent().ApplyFieldAction(FieldActionType::kReplaceAll,
                                    ActionPersistence::kFill, field_id,
                                    u"INVALID", /*is_sensitive=*/false);
  EXPECT_TRUE(select.Value().IsEmpty());
  EXPECT_EQ(select.GetAutofillState(), WebAutofillState::kNotFilled);
}

TEST_F(AutofillAgentTest, ApplyFieldActionSetsSensitiveValueFilled) {
  LoadHTML(R"(
    <form>
      <input id="otp" type="text">
      <input id="name" type="text">
      <textarea id="notes"></textarea>
      <select id="exp_month">
        <option value="">Month</option>
        <option value="05">05</option>
      </select>
    </form>
  )");

  WebFormControlElement otp = GetFormControlElementById("otp");
  WebFormControlElement name = GetFormControlElementById("name");
  WebFormControlElement notes = GetFormControlElementById("notes");
  WebFormControlElement exp_month = GetFormControlElementById("exp_month");

  // Preview must never mark the field sensitive even if is_sensitive is true.
  autofill_agent().ApplyFieldAction(
      mojom::FieldActionType::kReplaceAll, mojom::ActionPersistence::kPreview,
      form_util::GetFieldRendererId(otp), u"123456", /*is_sensitive=*/true);
  EXPECT_FALSE(otp.SensitiveValueFilled());

  // Sensitive single-field fills mark text inputs, textareas, and selects.
  autofill_agent().ApplyFieldAction(
      mojom::FieldActionType::kReplaceAll, mojom::ActionPersistence::kFill,
      form_util::GetFieldRendererId(otp), u"123456", /*is_sensitive=*/true);
  EXPECT_TRUE(otp.SensitiveValueFilled());

  autofill_agent().ApplyFieldAction(
      mojom::FieldActionType::kReplaceAll, mojom::ActionPersistence::kFill,
      form_util::GetFieldRendererId(notes), u"4111", /*is_sensitive=*/true);
  EXPECT_TRUE(notes.SensitiveValueFilled());

  autofill_agent().ApplyFieldAction(
      mojom::FieldActionType::kReplaceAll, mojom::ActionPersistence::kFill,
      form_util::GetFieldRendererId(exp_month), u"05", /*is_sensitive=*/true);
  EXPECT_TRUE(exp_month.SensitiveValueFilled());

  // Non-sensitive fills leave SensitiveValueFilled() false.
  autofill_agent().ApplyFieldAction(
      mojom::FieldActionType::kReplaceAll, mojom::ActionPersistence::kFill,
      form_util::GetFieldRendererId(name), u"Jane Doe", /*is_sensitive=*/false);
  EXPECT_FALSE(name.SensitiveValueFilled());
}

TEST_F(AutofillAgentTest,
       ApplyFieldActionReplaceSelectionSensitivePasteOrderingAndCancel) {
  LoadHTML(R"(
    <form>
      <input id="cancelled" type="text">
      <input id="cloned" type="text">
      <div id="clones"></div>
    </form>
  )");

  ExecuteJavaScriptForTests(R"(
    document.getElementById('cancelled').addEventListener(
        'beforeinput', e => e.preventDefault());
    document.getElementById('cloned').addEventListener('input', e => {
      const clone = e.target.cloneNode(true);
      clone.id = 'cloned_copy';
      document.getElementById('clones').appendChild(clone);
    });
  )");

  // Cancelled paste leaves an empty control unmarked.
  WebFormControlElement cancelled = GetFormControlElementById("cancelled");
  SimulateElementClick("cancelled");
  autofill_agent().ApplyFieldAction(mojom::FieldActionType::kReplaceSelection,
                                    mojom::ActionPersistence::kFill,
                                    form_util::GetFieldRendererId(cancelled),
                                    u"4111", /*is_sensitive=*/true);
  EXPECT_TRUE(cancelled.Value().IsEmpty());
  EXPECT_FALSE(cancelled.SensitiveValueFilled());

  // Sensitive flag is set before PasteText() dispatches events so a clone
  // created inside an `input` listener inherits it.
  WebFormControlElement cloned = GetFormControlElementById("cloned");
  SimulateElementClick("cloned");
  autofill_agent().ApplyFieldAction(mojom::FieldActionType::kReplaceSelection,
                                    mojom::ActionPersistence::kFill,
                                    form_util::GetFieldRendererId(cloned),
                                    u"4111", /*is_sensitive=*/true);
  EXPECT_EQ(cloned.Value().Utf16(), u"4111");
  EXPECT_TRUE(cloned.SensitiveValueFilled());
  WebFormControlElement cloned_copy = GetFormControlElementById("cloned_copy");
  ASSERT_TRUE(cloned_copy);
  EXPECT_TRUE(cloned_copy.SensitiveValueFilled());

  // Empty sensitive kReplaceSelection on an existing non-sensitive control must
  // not mark it sensitive.
  LoadHTML(R"(
    <form>
      <input id="non_empty" type="text" value="existing">
      <input id="removed" type="text">
    </form>
  )");
  ExecuteJavaScriptForTests(R"(
    document.getElementById('removed').addEventListener('input', e => {
      e.target.remove();
    });
  )");

  WebFormControlElement non_empty = GetFormControlElementById("non_empty");
  SimulateElementClick("non_empty");
  autofill_agent().ApplyFieldAction(mojom::FieldActionType::kReplaceSelection,
                                    mojom::ActionPersistence::kFill,
                                    form_util::GetFieldRendererId(non_empty),
                                    u"", /*is_sensitive=*/true);
  EXPECT_EQ(non_empty.Value().Utf16(), u"existing");
  EXPECT_FALSE(non_empty.SensitiveValueFilled());

  // Removing the control during sensitive kReplaceSelection must not crash.
  WebFormControlElement removed = GetFormControlElementById("removed");
  SimulateElementClick("removed");
  autofill_agent().ApplyFieldAction(mojom::FieldActionType::kReplaceSelection,
                                    mojom::ActionPersistence::kFill,
                                    form_util::GetFieldRendererId(removed),
                                    u"4111", /*is_sensitive=*/true);
  EXPECT_FALSE(GetFormControlElementById("removed"));
}

// Malicious web pages can attempt to steal saved autofill data via a
// side-channel brute-force attack by rapidly cycling input prefixes and
// monitoring :autofill state changes.
// These tests ensure integrity of the threshold mechanisms.
class AutofillAgentBruteForceProbingTest : public AutofillAgentTest {
 public:
  void Init(bool enabled,
            int max_tokens = 15,
            base::TimeDelta replenish_rate = base::Milliseconds(750)) {
    if (enabled) {
      feature_list_.InitAndEnableFeatureWithParameters(
          features::kAutofillThrottleBruteForceProbing,
          {{features::kAutofillThrottleBruteForceProbingMaxTokens.name,
            base::NumberToString(max_tokens)},
           {features::kAutofillThrottleBruteForceProbingReplenishRate.name,
            base::NumberToString(replenish_rate.InMilliseconds()) + "ms"}});
    } else {
      feature_list_.InitAndDisableFeature(
          features::kAutofillThrottleBruteForceProbing);
    }
  }

  void SetupHtmlAndGetElements(blink::WebFormControlElement& f1,
                               blink::WebFormControlElement& f2) {
    EXPECT_CALL(autofill_driver(), FormsSeen);
    LoadHTML(R"(
      <form>
        <input id=f1>
        <input id=f2>
      </form>
    )");
    WaitForFormsSeen();
    f1 = GetFormControlElementById("f1");
    f2 = GetFormControlElementById("f2");
  }

  void ShowSuggestion(const blink::WebFormControlElement& element) {
    test_api(autofill_agent())
        .ShowSuggestions(
            element,
            AutofillSuggestionTriggerSource::kFormControlElementClicked,
            /*form_cache=*/{},
            /*password_request=*/std::nullopt);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(AutofillAgentBruteForceProbingTest, NormalUsageIsNotThrottled) {
  Init(/*enabled=*/true, /*max_tokens=*/5,
       /*replenish_rate=*/base::Milliseconds(500));
  blink::WebFormControlElement f1;
  blink::WebFormControlElement f2;
  SetupHtmlAndGetElements(f1, f2);

  // 3 calls (under the 5 token limit) should be permitted.
  EXPECT_CALL(autofill_driver(), AskForValuesToFill).Times(3);
  for (int i = 0; i < 3; ++i) {
    ShowSuggestion(i % 2 == 0 ? f1 : f2);
  }
  task_environment_.FastForwardBy(base::Milliseconds(0));
}

// Verify that `ShowSuggestion` calls do not trigger lookups for
// data once a burst exceeds the number of permitted calls.
TEST_F(AutofillAgentBruteForceProbingTest, BurstExceedsMaxTokens) {
  Init(/*enabled=*/true, /*max_tokens=*/3,
       /*replenish_rate=*/base::Milliseconds(500));
  blink::WebFormControlElement f1;
  blink::WebFormControlElement f2;
  SetupHtmlAndGetElements(f1, f2);

  MockFunction<void(std::string_view)> check;
  {
    InSequence s;
    // Phase 1: 3 calls permitted by burst budget.
    EXPECT_CALL(check, Call("Phase 1"));
    EXPECT_CALL(autofill_driver(), AskForValuesToFill).Times(3);
    // Phase 2: 4th call should be throttled.
    EXPECT_CALL(check, Call("Phase 2"));
    EXPECT_CALL(autofill_driver(), AskForValuesToFill).Times(0);
  }

  // Phase 1: 3 calls permitted by burst budget.
  check.Call("Phase 1");
  for (int i = 0; i < 3; ++i) {
    ShowSuggestion(i % 2 == 0 ? f1 : f2);
  }
  task_environment_.FastForwardBy(base::Milliseconds(0));

  // Phase 2: 4th call should be throttled.
  check.Call("Phase 2");
  ShowSuggestion(f2);
  task_environment_.FastForwardBy(base::Milliseconds(0));
}

TEST_F(AutofillAgentBruteForceProbingTest, TokenReplenishing) {
  Init(/*enabled=*/true, /*max_tokens=*/2,
       /*replenish_rate=*/base::Milliseconds(500));
  blink::WebFormControlElement f1;
  blink::WebFormControlElement f2;
  SetupHtmlAndGetElements(f1, f2);

  MockFunction<void(std::string_view)> check;
  {
    InSequence s;
    // Exhaust tokens (2 calls).
    EXPECT_CALL(check, Call("Phase 1"));
    EXPECT_CALL(autofill_driver(), AskForValuesToFill).Times(2);

    // Verify currently empty bucket throttles.
    EXPECT_CALL(check, Call("Phase 2"));
    EXPECT_CALL(autofill_driver(), AskForValuesToFill).Times(0);

    // Exactly 1 new call should be permitted.
    EXPECT_CALL(check, Call("Phase 3"));
    EXPECT_CALL(autofill_driver(), AskForValuesToFill).Times(1);

    // Next call immediately after should be throttled again.
    EXPECT_CALL(check, Call("Phase 4"));
    EXPECT_CALL(autofill_driver(), AskForValuesToFill).Times(0);
  }

  // Exhaust tokens (2 calls).
  check.Call("Phase 1");
  ShowSuggestion(f1);
  ShowSuggestion(f2);
  task_environment_.FastForwardBy(base::Milliseconds(0));

  // Verify currently empty bucket throttles.
  check.Call("Phase 2");
  ShowSuggestion(f1);
  task_environment_.FastForwardBy(base::Milliseconds(0));

  // Advance time by 500ms to earn exactly 1 token.
  task_environment_.FastForwardBy(base::Milliseconds(500));

  // Exactly 1 new call should be permitted.
  check.Call("Phase 3");
  ShowSuggestion(f2);
  task_environment_.FastForwardBy(base::Milliseconds(0));

  // Next call immediately after should be throttled again.
  check.Call("Phase 4");
  ShowSuggestion(f1);
  task_environment_.FastForwardBy(base::Milliseconds(0));
}

TEST_F(AutofillAgentBruteForceProbingTest, FeatureDisabled) {
  Init(/*enabled=*/false, /*max_tokens=*/2,
       /*replenish_rate=*/base::Milliseconds(500));
  blink::WebFormControlElement f1;
  blink::WebFormControlElement f2;
  SetupHtmlAndGetElements(f1, f2);

  // When disabled, calls beyond max_tokens (2) should be permitted.
  EXPECT_CALL(autofill_driver(), AskForValuesToFill).Times(4);
  for (int i = 0; i < 4; ++i) {
    ShowSuggestion(i % 2 == 0 ? f1 : f2);
  }
  task_environment_.FastForwardBy(base::Milliseconds(0));
}

class TestAutofillVisibilityObserver
    : public mojom::AutofillVisibilityObserver {
 public:
  explicit TestAutofillVisibilityObserver(
      mojo::PendingReceiver<mojom::AutofillVisibilityObserver> receiver)
      : receiver_(this, std::move(receiver)) {
    receiver_.set_disconnect_handler(base::BindOnce(
        &TestAutofillVisibilityObserver::OnDisconnect, base::Unretained(this)));
  }

  void OnFieldBecameVisible() override {
    became_visible_ = true;
    if (run_loop_) {
      run_loop_->Quit();
    }
  }

  void OnDisconnect() {
    disconnected_ = true;
    if (run_loop_) {
      run_loop_->Quit();
    }
  }

  bool became_visible() const { return became_visible_; }
  bool disconnected() const { return disconnected_; }

  void WaitForEvent() {
    if (became_visible_ || disconnected_) {
      return;
    }
    run_loop_ = std::make_unique<base::RunLoop>();
    run_loop_->Run();
  }

 private:
  mojo::Receiver<mojom::AutofillVisibilityObserver> receiver_;
  bool became_visible_ = false;
  bool disconnected_ = false;
  std::unique_ptr<base::RunLoop> run_loop_;
};

class AutofillAgentTestObserveFieldVisibility : public AutofillAgentTest {};

// Tests that ObserveFieldVisibility triggers OnFieldBecameVisible for a visible
// element after the minimum visible duration (800ms) has passed.
TEST_F(AutofillAgentTestObserveFieldVisibility,
       VisibleElementForMinimumVisibleDuration) {
  LoadHTML(
      R"(<body><input id="target" style="width: 10px; height: 10px;"></body>)");
  WaitForFormsSeen();

  blink::WebTestingSupport::InjectInternalsObject(GetMainFrame());

  mojo::PendingRemote<mojom::AutofillVisibilityObserver> remote;
  TestAutofillVisibilityObserver observer(
      remote.InitWithNewPipeAndPassReceiver());
  autofill_agent().ObserveFieldVisibility(GetFieldRendererIdById("target"),
                                          std::move(remote));

  ExecuteJavaScriptForTests(
      "window.internals.forceCompositingUpdate(document);");
  // Fast forward by the minimum visible duration (800ms) plus some margin.
  task_environment_.FastForwardBy(base::Milliseconds(900));

  observer.WaitForEvent();
  EXPECT_TRUE(observer.became_visible());
}

// Tests that ObserveFieldVisibility does not trigger OnFieldBecameVisible if
// the element has been visible for less than the minimum visible duration
// (800ms).
TEST_F(AutofillAgentTestObserveFieldVisibility,
       VisibleElementNotForMinimumVisibleDuration) {
  LoadHTML(
      R"(<body><input id="target" style="width: 10px; height: 10px;"></body>)");
  WaitForFormsSeen();

  blink::WebTestingSupport::InjectInternalsObject(GetMainFrame());

  mojo::PendingRemote<mojom::AutofillVisibilityObserver> remote;
  TestAutofillVisibilityObserver observer(
      remote.InitWithNewPipeAndPassReceiver());
  autofill_agent().ObserveFieldVisibility(GetFieldRendererIdById("target"),
                                          std::move(remote));

  ExecuteJavaScriptForTests(
      "window.internals.forceCompositingUpdate(document);");
  // Fast forward by less than the minimum visible duration (800ms).
  task_environment_.FastForwardBy(base::Milliseconds(500));

  EXPECT_FALSE(observer.became_visible());
  EXPECT_FALSE(observer.disconnected());
}

// Tests that ObserveFieldVisibility does not trigger OnFieldBecameVisible for
// an invisible element (e.g. opacity: 0) even after the minimum visible
// duration has passed.
TEST_F(AutofillAgentTestObserveFieldVisibility,
       InvisibleElementForMinimumVisibleDuration) {
  LoadHTML(R"(<body>
    <input id="target" style="width: 10px; height: 10px; opacity: 0;">
  </body>)");
  WaitForFormsSeen();

  blink::WebTestingSupport::InjectInternalsObject(GetMainFrame());

  mojo::PendingRemote<mojom::AutofillVisibilityObserver> remote;
  TestAutofillVisibilityObserver observer(
      remote.InitWithNewPipeAndPassReceiver());
  autofill_agent().ObserveFieldVisibility(GetFieldRendererIdById("target"),
                                          std::move(remote));

  ExecuteJavaScriptForTests(
      "window.internals.forceCompositingUpdate(document);");
  // Fast forward by the minimum visible duration (800ms) plus some margin.
  task_environment_.FastForwardBy(base::Milliseconds(900));

  EXPECT_FALSE(observer.became_visible());
  EXPECT_FALSE(observer.disconnected());
}

// Tests that ObserveFieldVisibility disconnects the observer immediately for a
// non-existent element.
TEST_F(AutofillAgentTestObserveFieldVisibility, NonExistentElement) {
  LoadHTML(R"(<body><input></body>)");
  WaitForFormsSeen();

  mojo::PendingRemote<mojom::AutofillVisibilityObserver> remote;
  TestAutofillVisibilityObserver observer(
      remote.InitWithNewPipeAndPassReceiver());
  autofill_agent().ObserveFieldVisibility(FieldRendererId(123),
                                          std::move(remote));

  observer.WaitForEvent();
  EXPECT_TRUE(observer.disconnected());
  EXPECT_FALSE(observer.became_visible());
}

}  // namespace

}  // namespace autofill
