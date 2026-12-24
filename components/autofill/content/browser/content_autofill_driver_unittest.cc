// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/content/browser/content_autofill_driver.h"

#include <stdint.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/barrier_closure.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "components/autofill/content/browser/content_autofill_driver_factory.h"
#include "components/autofill/content/browser/content_autofill_driver_factory_test_api.h"
#include "components/autofill/content/browser/content_autofill_driver_test_api.h"
#include "components/autofill/content/browser/integrators/custom_form_controls/mock_custom_form_control_agent.h"
#include "components/autofill/content/browser/test_autofill_client_injector.h"
#include "components/autofill/content/browser/test_autofill_driver_injector.h"
#include "components/autofill/content/browser/test_autofill_manager_injector.h"
#include "components/autofill/content/browser/test_content_autofill_client.h"
#include "components/autofill/content/common/mojom/autofill_agent.mojom.h"
#include "components/autofill/core/browser/foundations/autofill_driver_router.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#include "components/autofill/core/browser/foundations/test_autofill_driver.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/ui/autofill_external_delegate.h"
#include "components/autofill/core/common/aliases.h"
#include "components/autofill/core/common/autofill_constants.h"
#include "components/autofill/core/common/autofill_debug_features.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_switches.h"
#include "components/autofill/core/common/form_data_predictions.h"
#include "components/autofill/core/common/form_data_test_api.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#include "components/autofill/core/common/signatures.h"
#include "components/autofill/core/common/test_matchers.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/version_info/version_info.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/ssl_status.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_features.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/associated_receiver_set.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/system/functions.h"
#include "net/base/net_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"

namespace autofill {

namespace {

using ::autofill::test::LazyRef;
using ::autofill::test::SaveArgPtr;
using ::base::test::RunClosure;
using ::base::test::RunOnceCallback;
using ::base::test::RunOnceCallbackRepeatedly;
using ::testing::_;
using ::testing::AllOf;
using ::testing::Bool;
using ::testing::DoAll;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Field;
using ::testing::Gt;
using ::testing::IsEmpty;
using ::testing::IsNull;
using ::testing::Optional;
using ::testing::Pointwise;
using ::testing::Property;
using ::testing::SaveArg;
using ::testing::SizeIs;
using ::testing::StrictMock;
using ::testing::WithParamInterface;

MATCHER(EqualsFillData, "") {
  FormFieldData lhs_field = std::get<0>(arg);
  FormFieldData::FillData rhs_field = std::get<1>(arg);
  return lhs_field.value() == rhs_field.value &&
         lhs_field.renderer_id() == rhs_field.renderer_id &&
         lhs_field.host_form_id() == rhs_field.host_form_id &&
         lhs_field.is_autofilled_according_to_renderer() ==
             rhs_field.is_autofilled &&
         lhs_field.force_override() == rhs_field.force_override;
}

class FakeAutofillAgent : public mojom::AutofillAgent {
 public:
  FakeAutofillAgent() {
    ON_CALL(*this, TriggerFormExtraction)
        .WillByDefault(RunOnceCallbackRepeatedly<1>(true));
  }

  ~FakeAutofillAgent() override = default;

  void BindPendingReceiver(mojo::ScopedInterfaceEndpointHandle handle) {
    receivers_.Add(this, mojo::PendingAssociatedReceiver<mojom::AutofillAgent>(
                             std::move(handle)));
  }

  void CloseReceivers() { receivers_.Clear(); }

  void SetQuitLoopClosure(base::OnceClosure closure) {
    quit_closure_ = std::move(closure);
  }

  // Returns the `FormData` received via mojo interface method
  // mojom::AutofillAgent::FillOrPreviewForm().
  std::optional<std::vector<FormFieldData::FillData>>
  GetAutofillFillFormMessage() {
    return fill_form_fields_;
  }

  // Returns the `FormData` received via mojo interface method
  // mojom::AutofillAgent::PreviewForm().
  std::optional<std::vector<FormFieldData::FillData>>
  GetAutofillPreviewFormMessage() {
    return preview_form_fields_;
  }

  // Returns data received via mojo interface method
  // mojom::AutofillAgent::FieldTypePredictionsAvailable().
  std::optional<std::vector<FormDataPredictions>>
  GetFieldTypePredictionsAvailable() {
    return predictions_;
  }

  // Returns whether mojo interface method
  // mojom::AutofillAgent::ClearPreviewedForm() got called.
  bool GetCalledClearPreviewedForm() { return called_clear_previewed_form_; }

  // Returns data received via the mojo interface method
  // `mojom::AutofillAgent::TriggerSuggestions()`.
  std::optional<AutofillSuggestionTriggerSource>
  GetCalledTriggerSuggestionsSource(const FieldGlobalId& field) {
    if (value_renderer_id_ != field.renderer_id) {
      return std::nullopt;
    }
    return suggestion_trigger_source_;
  }

  // Returns data received via mojo interface method
  // mojom::AutofillAgent::ApplyFieldAction(kFill).
  std::optional<std::u16string> GetString16FillFieldWithValue(
      const FieldGlobalId& field) {
    if (value_renderer_id_ != field.renderer_id) {
      return std::nullopt;
    }
    return value_fill_field_;
  }

  // Returns data received via mojo interface method
  // mojom::AutofillAgent::ApplyFieldAction(kPreview).
  std::optional<std::u16string> GetString16PreviewFieldWithValue(
      const FieldGlobalId field) {
    if (value_renderer_id_ != field.renderer_id) {
      return std::nullopt;
    }
    return value_preview_field_;
  }

  std::optional<bool> GetIsSensitiveFillField(
      const FieldGlobalId& field) const {
    if (value_renderer_id_ != field.renderer_id) {
      return std::nullopt;
    }
    return is_sensitive_fill_field_;
  }

  // Returns data received via mojo interface method
  // mojom::AutofillAgent::AcceptDataListSuggestion().
  std::optional<std::u16string> GetString16AcceptDataListSuggestion(
      FieldGlobalId field) {
    if (value_renderer_id_ != field.renderer_id) {
      return std::nullopt;
    }
    return value_accept_data_;
  }

  // mojom::AutofillAgent:
  MOCK_METHOD(void,
              TriggerFormExtraction,
              (bool, base::OnceCallback<void(bool)>),
              (override));
  MOCK_METHOD(void,
              ExtractFormWithField,
              (FieldRendererId,
               base::OnceCallback<void(const std::optional<FormData>&)>),
              (override));
  MOCK_METHOD(void,
              GetPotentialLastFourCombinationsForStandaloneCvc,
              (base::OnceCallback<void(const std::vector<std::string>&)>),
              (override));
  MOCK_METHOD(void, ExposeDomNodeIds, (), (override));
  MOCK_METHOD(void,
              ExtractLabeledTextNodeValue,
              (const std::u16string&,
               const std::u16string&,
               uint32_t number_of_ancestor_levels_to_search,
               base::OnceCallback<void(const std::string&)>),
              (override));
  MOCK_METHOD(void,
              GetEmailVerificationParams,
              (FieldRendererId, GetEmailVerificationParamsCallback),
              (override));
  MOCK_METHOD(void,
              SendEmailVerificationToken,
              (FieldRendererId, const std::string&, const std::string&),
              (override));
  MOCK_METHOD(void,
              ObserveFieldVisibility,
              (FieldRendererId,
               mojo::PendingRemote<mojom::AutofillVisibilityObserver>),
              (override));

 private:
  void CallDone() {
    if (!quit_closure_.is_null()) {
      std::move(quit_closure_).Run();
    }
  }

  // mojom::AutofillAgent:
  void ApplyFieldsAction(mojom::FormActionType action_type,
                         mojom::ActionPersistence action_persistence,
                         const std::vector<FormFieldData::FillData>& fields,
                         const FillId& fill_id,
                         bool supports_refill) override {
    switch (action_persistence) {
      case mojom::ActionPersistence::kPreview:
        preview_form_fields_ = fields;
        break;
      case mojom::ActionPersistence::kFill:
        fill_form_fields_ = fields;
        break;
    }
    CallDone();
  }

  void ApplyFieldAction(mojom::FieldActionType action_type,
                        mojom::ActionPersistence action_persistence,
                        FieldRendererId field,
                        const std::u16string& value,
                        bool is_sensitive) override {
    value_renderer_id_ = field;
    is_sensitive_fill_field_ = is_sensitive;
    switch (action_persistence) {
      case mojom::ActionPersistence::kPreview:
        value_preview_field_ = value;
        break;
      case mojom::ActionPersistence::kFill:
        value_fill_field_ = value;
        break;
    }
    CallDone();
  }

  void FieldTypePredictionsAvailable(
      const std::vector<FormDataPredictions>& forms) override {
    predictions_ = forms;
    CallDone();
  }

  void ClearPreviewedForm() override {
    called_clear_previewed_form_ = true;
    CallDone();
  }

  void TriggerSuggestions(
      FieldRendererId field,
      AutofillSuggestionTriggerSource trigger_source) override {
    value_renderer_id_ = field;
    suggestion_trigger_source_ = trigger_source;
    CallDone();
  }

  void SetSuggestionAvailability(
      FieldRendererId field,
      mojom::AutofillSuggestionAvailability suggestion_availability) override {
    value_renderer_id_ = field;
    if (suggestion_availability ==
        mojom::AutofillSuggestionAvailability::kAutofillAvailable) {
      suggestions_available_ = true;
    } else if (suggestion_availability ==
               mojom::AutofillSuggestionAvailability::kNoSuggestions) {
      suggestions_available_ = false;
    }
    CallDone();
  }

  void AcceptDataListSuggestion(FieldRendererId field,
                                const std::u16string& value) override {
    value_renderer_id_ = field;
    value_accept_data_ = value;
    CallDone();
  }

  void PreviewPasswordSuggestion(const std::u16string& username,
                                 const std::u16string& password) override {}

  void PreviewPasswordGenerationSuggestion(
      const std::u16string& password) override {}

  void ScrollFieldIntoView(FieldRendererId field_id) override {}

  mojo::AssociatedReceiverSet<mojom::AutofillAgent> receivers_;

  base::OnceClosure quit_closure_;

  // Records data received from FillOrPreviewForm() call.
  std::optional<std::vector<FormFieldData::FillData>> fill_form_fields_;
  std::optional<std::vector<FormFieldData::FillData>> preview_form_fields_;
  // Records data received from FieldTypePredictionsAvailable() call.
  std::optional<std::vector<FormDataPredictions>> predictions_;
  // Records whether ClearPreviewedForm() got called.
  bool called_clear_previewed_form_ = false;
  // Records the trigger source received from a TriggerSuggestions() call.
  std::optional<AutofillSuggestionTriggerSource> suggestion_trigger_source_;
  // Records the ID received from ApplyFieldAction(),
  // SetSuggestionAvailability(), or AcceptDataListSuggestion().
  std::optional<FieldRendererId> value_renderer_id_;
  // Records string received from ApplyFieldAction() call.
  std::optional<std::u16string> value_fill_field_;
  std::optional<std::u16string> value_preview_field_;
  // Records bool received from ApplyFieldAction() call.
  std::optional<bool> is_sensitive_fill_field_;
  // Records string received from AcceptDataListSuggestion() call.
  std::optional<std::u16string> value_accept_data_;
  // Records bool received from SetSuggestionAvailability() call.
  bool suggestions_available_;
};

class MockBrowserAutofillManager : public BrowserAutofillManager {
 public:
  explicit MockBrowserAutofillManager(AutofillDriver* driver)
      : BrowserAutofillManager(driver) {}
  ~MockBrowserAutofillManager() override = default;

  MOCK_METHOD(void, Reset, (), (override));
  MOCK_METHOD(bool, ShouldParseForms, (), (override));
  MOCK_METHOD(void,
              OnAskForValuesToFill,
              (const FormData&,
               const FieldGlobalId&,
               const gfx::Rect&,
               AutofillSuggestionTriggerSource,
               std::optional<PasswordSuggestionRequest>,
               RendererEventPassKey),
              (override));
  MOCK_METHOD(void,
              OnFormsSeen,
              (std::vector<FormData> updated_forms,
               std::vector<FormGlobalId> removed_forms,
               RendererEventPassKey),
              (override));
};

class ContentAutofillDriverWithFakeAutofillAgent
    : public ContentAutofillDriver {
 public:
  ContentAutofillDriverWithFakeAutofillAgent(
      content::RenderFrameHost* render_frame_host,
      ContentAutofillDriverFactory* owner)
      : ContentAutofillDriver(render_frame_host, owner) {
    blink::AssociatedInterfaceProvider* remote_interfaces =
        render_frame_host->GetRemoteAssociatedInterfaces();
    remote_interfaces->OverrideBinderForTesting(
        mojom::AutofillAgent::Name_,
        base::BindRepeating(&FakeAutofillAgent::BindPendingReceiver,
                            base::Unretained(&agent_)));
    remote_interfaces->OverrideBinderForTesting(
        mojom::CustomFormControlAgent::Name_,
        base::BindRepeating(&MockCustomFormControlAgent::BindPendingReceiver,
                            base::Unretained(&custom_form_control_agent_)));
  }

  FakeAutofillAgent& agent() { return agent_; }
  MockCustomFormControlAgent& custom_form_control_agent() {
    return custom_form_control_agent_;
  }

 private:
  FakeAutofillAgent agent_;
  MockCustomFormControlAgent custom_form_control_agent_;
};

// RAII type that intercepts mojom::ReportBadMessage() calls.
class BadMessageHelper {
 public:
  BadMessageHelper() = default;
  ~BadMessageHelper() = default;

  // This callback is invoked when a bad message arrives.
  base::MockRepeatingCallback<void(const std::string&)>& callback() {
    return callback_;
  }

 private:
  base::MockRepeatingCallback<void(const std::string&)> callback_;
  mojo::ScopedDefaultProcessErrorHandlerForTesting error_handler_{
      callback_.Get()};
  // mojo::ReportBadMessage() needs a MessageDispatchContext.
  mojo::Message dummy_message_{0, 0, 0, 0, nullptr};
  mojo::internal::MessageDispatchContext context_{&dummy_message_};
};

class ContentAutofillDriverTest : public content::RenderViewHostTestHarness {
 public:
  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    // This needed to keep the WebContentsObserverConsistencyChecker checks
    // happy for when AppendChild is called.
    NavigateAndCommit(GURL("https://a.test/"));
  }

 protected:
  TestContentAutofillClient* client() {
    return autofill_client_injector_[web_contents()];
  }

  ContentAutofillDriverFactory& factory() {
    return client()->GetAutofillDriverFactory();
  }

  AutofillDriverRouter& router() { return factory().router(); }

  ContentAutofillDriver& driver(content::RenderFrameHost* rfh = nullptr) {
    return *autofill_driver_injector_[rfh ? rfh : main_frame()];
  }

  FakeAutofillAgent& agent(content::RenderFrameHost* rfh = nullptr) {
    return autofill_driver_injector_[rfh ? rfh : main_frame()]->agent();
  }

  MockCustomFormControlAgent& custom_form_control_agent(
      content::RenderFrameHost* rfh = nullptr) {
    return autofill_driver_injector_[rfh ? rfh : main_frame()]
        ->custom_form_control_agent();
  }

  MockBrowserAutofillManager& manager(content::RenderFrameHost* rfh = nullptr) {
    return *autofill_manager_injector_[rfh ? rfh : main_frame()];
  }

  MockBrowserAutofillManager& manager(ContentAutofillDriver* driver) {
    return *autofill_manager_injector_[driver->render_frame_host()];
  }

  LocalFrameToken frame_token(content::RenderFrameHost* rfh = nullptr) {
    return LocalFrameToken((rfh ? rfh : main_frame())->GetFrameToken().value());
  }

  content::RenderFrameHost* main_frame() {
    return web_contents()->GetPrimaryMainFrame();
  }

  // `source_rfh` represents the render frame the form comes from.
  // `target_rfh` is the frame the form is routed to by AutofillDriverRouter,
  // i.e., it's either `source_rfh` itself (or `nullptr` as a shorthand) or an
  // ancestor of `source_rfh`.
  FormData SeeForm(content::RenderFrameHost* source_rfh,
                   FormData form,
                   content::RenderFrameHost* target_rfh = nullptr) {
    if (!target_rfh) {
      target_rfh = source_rfh;
    }
    std::vector<FormData> augmented_forms;
    EXPECT_CALL(manager(target_rfh), OnFormsSeen)
        .WillOnce(SaveArg<0>(&augmented_forms));
    driver(source_rfh)
        .renderer_events()
        .FormsSeen(/*updated_forms=*/{std::move(form)},
                   /*removed_forms=*/{});
    // The augmented form has its metadata set by ContentAutofillDriver::Lift().
    // It may be flattened.
    return augmented_forms.front();
  }

  test::AutofillUnitTestEnvironment autofill_test_environment_;
  content::test::ScopedPrerenderFeatureList prerender_feature_list_;

  TestAutofillClientInjector<TestContentAutofillClient>
      autofill_client_injector_;
  TestAutofillDriverInjector<ContentAutofillDriverWithFakeAutofillAgent>
      autofill_driver_injector_;
  TestAutofillManagerInjector<MockBrowserAutofillManager>
      autofill_manager_injector_;
};

class ContentAutofillDriverTestWithAddressForm
    : public ContentAutofillDriverTest {
 public:
  void SetUp() override {
    ContentAutofillDriverTest::SetUp();
    address_form_ = SeeForm(main_frame(), test::CreateTestAddressFormData());
  }

  FormData& address_form() { return address_form_; }

  absl::flat_hash_map<FieldGlobalId, FieldType> field_type_map() {
    absl::flat_hash_map<FieldGlobalId, FieldType> map;
    for (const FormFieldData& field : address_form_.fields()) {
      map.emplace(field.global_id(), UNKNOWN_TYPE);
    }
    return map;
  }

 private:
  FormData address_form_;
};

class ContentAutofillDriverWithMultiFrameCreditCardForm
    : public ContentAutofillDriverTest {
 public:
  static constexpr size_t kName = 0;
  static constexpr size_t kNumber = 1;
  static constexpr size_t kExp = 2;
  static constexpr size_t kCvc = 3;

  void SetUp() override {
    ContentAutofillDriverTest::SetUp();

    rfhs_[kName] = CreateChild("name");
    rfhs_[kNumber] = CreateChild("number");
    rfhs_[kExp] = CreateChild("exp");
    rfhs_[kCvc] = CreateChild("cvc");

    // We see the subframes before the ancestor frame, so the forms are not
    // flattened and not routed to an ancestor frame.
    forms_[kName] = SeeFormWithField(rfh(kName), "name");
    forms_[kNumber] = SeeFormWithField(rfh(kNumber), "number");
    forms_[kExp] = SeeFormWithField(rfh(kExp), "exp");
    forms_[kCvc] = SeeFormWithField(rfh(kCvc), "csc");

    FormData main_form;
    main_form.set_child_frames([&] {
      std::vector<FrameTokenWithPredecessor> child_frames;
      child_frames.resize(4);
      child_frames[kName].token = form(kName).host_frame();
      child_frames[kNumber].token = form(kNumber).host_frame();
      child_frames[kExp].token = form(kExp).host_frame();
      child_frames[kCvc].token = form(kCvc).host_frame();
      return child_frames;
    }());
    SeeForm(main_frame(), main_form);
  }

  void TearDown() override {
    rfhs_[kName] = nullptr;
    rfhs_[kNumber] = nullptr;
    rfhs_[kExp] = nullptr;
    rfhs_[kCvc] = nullptr;
    ContentAutofillDriverTest::TearDown();
  }

  content::RenderFrameHost* rfh(size_t i) { return rfhs_[i]; }
  const FormData& form(size_t i) { return forms_[i]; }
  FormGlobalId form_id(size_t i) { return form(i).global_id(); }
  FieldGlobalId field_id(size_t i) {
    return form(i).fields().front().global_id();
  }

 private:
  content::RenderFrameHost* CreateChild(std::string_view name) {
    return content::NavigationSimulator::NavigateAndCommitFromDocument(
        GURL(base::StrCat({"https://a.test/", name})),
        content::RenderFrameHostTester::For(main_rfh())
            ->AppendChild(std::string(name)));
  }

  FormData SeeFormWithField(content::RenderFrameHost* source_rfh,
                            std::string_view name,
                            content::RenderFrameHost* target_rfh = nullptr) {
    FormData form;
    test_api(form).Append(test::CreateTestFormField(
        /*label=*/name, /*name=*/name, /*value=*/"",
        FormControlType::kInputText,
        /*autocomplete=*/base::StrCat({"cc-", name})));
    form = SeeForm(source_rfh, std::move(form), target_rfh);
    return form;
  }

  std::array<FormData, 4> forms_;
  std::array<raw_ptr<content::RenderFrameHost>, 4> rfhs_;
};

TEST_F(ContentAutofillDriverTest, Lift_Form) {
  NavigateAndCommit(GURL("https://username:password@a.test/path?query#hash"));
  FormData form;
  test_api(form).Append(FormFieldData());
  test_api(driver()).LiftForTest(form);

  EXPECT_EQ(form.host_frame(), frame_token());
  EXPECT_EQ(form.url(), GURL("https://a.test/path"));
  EXPECT_EQ(form.full_url(), GURL("https://a.test/path?query#hash"));
  EXPECT_EQ(form.main_frame_origin(),
            web_contents()->GetPrimaryMainFrame()->GetLastCommittedOrigin());
  EXPECT_EQ(form.main_frame_origin(),
            url::Origin::CreateFromNormalizedTuple("https", "a.test", 443));
  EXPECT_THAT(
      form.fields(),
      ElementsAre(AllOf(Property(&FormFieldData::host_frame, frame_token()),
                        Property(&FormFieldData::host_form_signature,
                                 CalculateFormSignature(form)),
                        Property(&FormFieldData::host_form_structural_signature,
                                 CalculateStructuralFormSignature(form)))));
}

// Test that forms in "about:" without parents have an empty FormData::url.
TEST_F(ContentAutofillDriverTest, Lift_Form_AboutScheme) {
  NavigateAndCommit(GURL("about:blank"));
  ASSERT_TRUE(main_rfh()->GetLastCommittedURL().IsAboutBlank());

  FormData form;
  test_api(driver()).LiftForTest(form);

  EXPECT_TRUE(form.url().is_empty());
}

// Test that forms in "about:" subframes inherit the URL of their next
// non-"about:" ancestor in FormData::url.
TEST_F(ContentAutofillDriverTest,
       Lift_Form_AboutSchemeInheritsFromGrandParent) {
  NavigateAndCommit(GURL("https://username:password@a.test/path?query#hash"));
  content::RenderFrameHost* child_rfh =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("about:blank"), content::RenderFrameHostTester::For(main_rfh())
                                   ->AppendChild("child"));
  content::RenderFrameHost* grandchild_rfh =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("about:blank"),
          content::RenderFrameHostTester::For(child_rfh)->AppendChild(
              "grandchild"));
  // Unlike `autofill_driver_injector_[grandchild_rfh]`, GetForRenderFrameHost()
  // creates a driver (if none exists).
  ContentAutofillDriver* grandchild_driver =
      ContentAutofillDriver::GetForRenderFrameHost(grandchild_rfh);
  autofill_driver_injector_[grandchild_rfh];
  ASSERT_TRUE(child_rfh->GetLastCommittedURL().IsAboutBlank());
  ASSERT_TRUE(grandchild_rfh->GetLastCommittedURL().IsAboutBlank());

  FormData form;
  test_api(*grandchild_driver).LiftForTest(form);

  EXPECT_EQ(form.url(), GURL("https://a.test"));
}

// Tests that the FormData::version of forms passed to AutofillManager
// increases.
TEST_F(ContentAutofillDriverTest, WithNewVersion) {
  FormData form = test::CreateTestAddressFormData();
  std::vector<FormData> augmented_forms;
  EXPECT_CALL(manager(), OnFormsSeen).WillOnce(MoveArg<0>(&augmented_forms));
  driver().renderer_events().FormsSeen(/*updated_forms=*/{form},
                                       /*removed_forms=*/{});
  ASSERT_THAT(augmented_forms, SizeIs(1));
  FormVersion previous_version = augmented_forms[0].version();
  EXPECT_CALL(
      manager(),
      OnFormsSeen(ElementsAre(Property("FormData::version", &FormData::version,
                                       Gt(previous_version))),
                  _, _));
  driver().renderer_events().FormsSeen(/*updated_forms=*/{form},
                                       /*removed_forms=*/{});
}

// Tests that FormsSeen() for an updated form arrives in the AutofillManager.
// Does not test multiple frames.
TEST_F(ContentAutofillDriverTest, FormsSeen_UpdatedForm) {
  FormData form = test::CreateTestAddressFormData();
  EXPECT_CALL(
      manager(),
      OnFormsSeen(ElementsAre(AllOf(
                      // The received form has some frame-specific meta
                      // data set, which we don't test here.
                      Property("FormData::frame_token", &FormData::host_frame,
                               frame_token()),
                      Property("FormData::renderer_id", &FormData::renderer_id,
                               form.renderer_id()),
                      Property("FormData::fields", &FormData::fields,
                               SizeIs(form.fields().size())))),
                  IsEmpty(), _));
  driver().renderer_events().FormsSeen(/*updated_forms=*/{form},
                                       /*removed_forms=*/{});
}

// Tests that FormsSeen() for a removed form arrives in the AutofillManager.
// Does not test multiple frames.
TEST_F(ContentAutofillDriverTest, FormsSeen_RemovedForm) {
  FormRendererId form_renderer_id = test::MakeFormRendererId();
  EXPECT_CALL(
      manager(),
      OnFormsSeen(IsEmpty(),
                  ElementsAre(FormGlobalId(frame_token(), form_renderer_id)),
                  _));
  driver().renderer_events().FormsSeen(/*updated_forms=*/{},
                                       /*removed_forms=*/{form_renderer_id});
}

// Tests that FormsSeen() for one updated and one removed form arrives in the
// AutofillManager.
// Does not test multiple frames.
TEST_F(ContentAutofillDriverTest, FormsSeen_UpdatedAndRemovedForm) {
  FormData form = test::CreateTestAddressFormData();
  FormRendererId other_form_renderer_id = test::MakeFormRendererId();
  EXPECT_CALL(
      manager(),
      OnFormsSeen(
          ElementsAre(AllOf(
              // The received form has some frame-specific meta
              // data set, which we don't test here.
              Property("FormData::frame_token", &FormData::host_frame,
                       frame_token()),
              Property("FormData::renderer_id", &FormData::renderer_id,
                       form.renderer_id()),
              Property("FormData::fields", &FormData::fields,
                       SizeIs(form.fields().size())))),
          ElementsAre(FormGlobalId(frame_token(), other_form_renderer_id)), _));
  driver().renderer_events().FormsSeen(
      /*updated_forms=*/{form},
      /*removed_forms=*/{other_form_renderer_id});
}

TEST_F(ContentAutofillDriverTestWithAddressForm,
       FormDataSentToRenderer_FillForm) {
  url::Origin triggered_origin;
  for (FormFieldData& field : test_api(address_form()).fields()) {
    field.set_origin(triggered_origin);
    field.set_value(u"dummy_value");
  }
  base::RunLoop run_loop;
  agent().SetQuitLoopClosure(run_loop.QuitClosure());
  driver().browser_events().ApplyFormAction(
      mojom::FormActionType::kFill, mojom::ActionPersistence::kFill,
      address_form().fields(), FillId::Create(),
      /*supports_refill=*/false, triggered_origin, field_type_map());

  run_loop.Run();

  EXPECT_FALSE(agent().GetAutofillPreviewFormMessage());
  std::optional<std::vector<FormFieldData::FillData>> output_fields =
      agent().GetAutofillFillFormMessage();
  ASSERT_TRUE(output_fields.has_value());
  EXPECT_THAT(test::WithoutUnserializedData(address_form()).fields(),
              Pointwise(EqualsFillData(), *output_fields));
}

TEST_F(ContentAutofillDriverTestWithAddressForm,
       FormDataSentToRenderer_PreviewForm) {
  url::Origin triggered_origin;
  for (FormFieldData& field : test_api(address_form()).fields()) {
    field.set_origin(triggered_origin);
    field.set_value(u"dummy_value");
  }
  ASSERT_TRUE(std::ranges::all_of(
      address_form().fields(),
      [](const FormFieldData& field) { return !field.value().empty(); }));
  base::RunLoop run_loop;
  agent().SetQuitLoopClosure(run_loop.QuitClosure());
  driver().browser_events().ApplyFormAction(
      mojom::FormActionType::kFill, mojom::ActionPersistence::kPreview,
      address_form().fields(), FillId::Create(),
      /*supports_refill=*/false, triggered_origin, field_type_map());

  run_loop.Run();

  EXPECT_FALSE(agent().GetAutofillFillFormMessage());
  std::optional<std::vector<FormFieldData::FillData>> output_fields =
      agent().GetAutofillPreviewFormMessage();
  ASSERT_TRUE(output_fields);
  EXPECT_THAT(test::WithoutUnserializedData(address_form()).fields(),
              Pointwise(EqualsFillData(), *output_fields));
}

TEST_F(ContentAutofillDriverTest, TypePredictionsSentToRendererWhenEnabled) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(features::debug::kAutofillShowTypePredictions);
  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kShowAutofillTypePredictions);

  FormData form = test::CreateTestAddressFormData();
  form.set_is_action_empty(false);
  form.set_submission_event(mojom::SubmissionIndicatorEvent::NONE);
  std::vector<FormData> augmented_forms;
  EXPECT_CALL(manager(), OnFormsSeen).WillOnce(MoveArg<0>(&augmented_forms));
  driver().renderer_events().FormsSeen(/*updated_forms=*/{form},
                                       /*removed_forms=*/{});

  test_api(driver()).LiftForTest(form);
  ASSERT_THAT(augmented_forms, SizeIs(1));
  EXPECT_EQ(test::WithoutUnserializedData(augmented_forms.front()),
            test::WithoutUnserializedData(form));

  FormStructure form_structure(form);

  base::RunLoop run_loop;
  agent().SetQuitLoopClosure(run_loop.QuitClosure());
  driver().browser_events().SendTypePredictionsToRenderer(form_structure);
  run_loop.Run();

  EXPECT_THAT(agent().GetFieldTypePredictionsAvailable(),
              Optional(ElementsAre(form_structure.GetFieldTypePredictions())));
}

TEST_F(ContentAutofillDriverTestWithAddressForm, AcceptDataListSuggestion) {
  FieldGlobalId field = address_form().fields().front().global_id();
  std::u16string input_value(u"barfoo");

  base::RunLoop run_loop;
  agent().SetQuitLoopClosure(run_loop.QuitClosure());
  driver().browser_events().RendererShouldAcceptDataListSuggestion(field,
                                                                   input_value);
  run_loop.Run();

  EXPECT_EQ(input_value, agent().GetString16AcceptDataListSuggestion(field));
}

TEST_F(ContentAutofillDriverTestWithAddressForm,
       ClearPreviewedFormSentToRenderer) {
  base::RunLoop run_loop;
  agent().SetQuitLoopClosure(run_loop.QuitClosure());
  driver().browser_events().RendererShouldClearPreviewedForm();
  run_loop.Run();

  EXPECT_TRUE(agent().GetCalledClearPreviewedForm());
}

// Tests that `AutofillDriver::RendererShouldTriggerSuggestions()` calls make
// it to AutofillAgent.
TEST_F(ContentAutofillDriverTestWithAddressForm, TriggerSuggestions) {
  const FieldGlobalId field = address_form().fields().front().global_id();
  const auto input_source =
      AutofillSuggestionTriggerSource::kFormControlElementClicked;

  base::RunLoop run_loop;
  agent().SetQuitLoopClosure(run_loop.QuitClosure());
  driver().browser_events().RendererShouldTriggerSuggestions(field,
                                                             input_source);
  run_loop.Run();

  EXPECT_EQ(input_source, agent().GetCalledTriggerSuggestionsSource(field));
}

TEST_F(ContentAutofillDriverTestWithAddressForm, ApplyFieldAction_Fill) {
  FieldGlobalId field = address_form().fields().front().global_id();
  std::u16string input_value(u"barqux");

  base::RunLoop run_loop;
  agent().SetQuitLoopClosure(run_loop.QuitClosure());
  driver().browser_events().ApplyFieldAction(
      mojom::FieldActionType::kReplaceAll, mojom::ActionPersistence::kFill,
      field, input_value, IsSensitiveValue(true));
  run_loop.Run();

  EXPECT_EQ(input_value, agent().GetString16FillFieldWithValue(field));
  EXPECT_EQ(true, agent().GetIsSensitiveFillField(field));
}

TEST_F(ContentAutofillDriverTestWithAddressForm, ApplyFieldAction_Preview) {
  FieldGlobalId field = address_form().fields().front().global_id();
  std::u16string input_value(u"barqux");

  base::RunLoop run_loop;
  agent().SetQuitLoopClosure(run_loop.QuitClosure());
  driver().browser_events().ApplyFieldAction(
      mojom::FieldActionType::kReplaceAll, mojom::ActionPersistence::kPreview,
      field, input_value, IsSensitiveValue(false));
  run_loop.Run();

  EXPECT_EQ(input_value, agent().GetString16PreviewFieldWithValue(field));
  EXPECT_EQ(false, agent().GetIsSensitiveFillField(field));
}

class ContentAutofillDriverTest_TriggerFormExtraction
    : public ContentAutofillDriverTest,
      public WithParamInterface<bool> {
 public:
  bool should_force() const { return GetParam(); }
};

TEST_P(ContentAutofillDriverTest_TriggerFormExtraction,
       TriggerFormExtractionInAllFrames) {
  base::RunLoop run_loop;
  base::OnceCallback<void(bool)> form_extraction_finished_callback;
  EXPECT_CALL(agent(), TriggerFormExtraction(should_force(), _))
      .WillOnce(DoAll(RunClosure(run_loop.QuitClosure()),
                      MoveArg<1>(&form_extraction_finished_callback)));

  base::test::TestFuture<bool> extraction_finished;
  driver().browser_events().TriggerFormExtractionInAllFrames(
      should_force(), extraction_finished.GetCallback());
  run_loop.Run();

  ASSERT_FALSE(form_extraction_finished_callback.is_null());
  EXPECT_FALSE(extraction_finished.IsReady());
  std::move(form_extraction_finished_callback).Run(true);
  EXPECT_TRUE(extraction_finished.Get());
}

INSTANTIATE_TEST_SUITE_P(ContentAutofillDriverTest,
                         ContentAutofillDriverTest_TriggerFormExtraction,
                         Bool());

TEST_F(ContentAutofillDriverTest,
       TriggerFormExtractionInAllFrames_SubframeDetachedBeforeResponse) {
  content::RenderFrameHost* child_rfh =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://a.test/child"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("child"));

  base::RunLoop run_loop;
  base::RepeatingClosure both_called =
      base::BarrierClosure(2, run_loop.QuitClosure());
  base::OnceCallback<void(bool)> main_callback;
  base::OnceCallback<void(bool)> child_callback;
  EXPECT_CALL(agent(main_frame()), TriggerFormExtraction(false, _))
      .WillOnce(DoAll(RunClosure(both_called), MoveArg<1>(&main_callback)));
  EXPECT_CALL(agent(child_rfh), TriggerFormExtraction(false, _))
      .WillOnce(DoAll(RunClosure(both_called), MoveArg<1>(&child_callback)));

  base::test::TestFuture<bool> extraction_finished;
  driver().browser_events().TriggerFormExtractionInAllFrames(
      /*force=*/false, extraction_finished.GetCallback());
  run_loop.Run();

  ASSERT_TRUE(main_callback);
  ASSERT_TRUE(child_callback);
  EXPECT_FALSE(extraction_finished.IsReady());

  std::move(main_callback).Run(true);
  EXPECT_FALSE(extraction_finished.IsReady());

  // Detaching `child_rfh` destroys its `ContentAutofillDriver` and drops the
  // pending Mojo response callback. The barrier must still complete via a
  // posted task rather than running synchronously from
  // `~ContentAutofillDriver()`.
  content::RenderFrameHostTester::For(child_rfh)->Detach();
  EXPECT_FALSE(extraction_finished.IsReady());
  EXPECT_FALSE(extraction_finished.Get());
}

TEST_F(ContentAutofillDriverTest,
       TriggerFormExtractionInAllFrames_AgentDisconnectedBeforeResponse) {
  content::RenderFrameHost* child_rfh =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://a.test/child"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("child"));

  base::RunLoop run_loop;
  base::RepeatingClosure both_called =
      base::BarrierClosure(2, run_loop.QuitClosure());
  base::OnceCallback<void(bool)> main_callback;
  base::OnceCallback<void(bool)> child_callback;
  EXPECT_CALL(agent(main_frame()), TriggerFormExtraction(false, _))
      .WillOnce(DoAll(RunClosure(both_called), MoveArg<1>(&main_callback)));
  EXPECT_CALL(agent(child_rfh), TriggerFormExtraction(false, _))
      .WillOnce(DoAll(RunClosure(both_called), MoveArg<1>(&child_callback)));

  base::test::TestFuture<bool> extraction_finished;
  driver().browser_events().TriggerFormExtractionInAllFrames(
      /*force=*/false, extraction_finished.GetCallback());
  run_loop.Run();

  ASSERT_TRUE(main_callback);
  ASSERT_TRUE(child_callback);
  EXPECT_FALSE(extraction_finished.IsReady());

  std::move(main_callback).Run(true);
  // Closing the receiver drops `child_callback` as if the renderer crashed.
  agent(child_rfh).CloseReceivers();
  child_callback.Reset();
  EXPECT_FALSE(extraction_finished.Get());
}

TEST_F(ContentAutofillDriverWithMultiFrameCreditCardForm,
       ExtractFormWithField_NotFound) {
  using RendererResponseHandler =
      base::OnceCallback<void(const std::optional<FormData>&)>;
  using BrowserResponseHandler = AutofillDriver::BrowserFormHandler;
  EXPECT_CALL(agent(), ExtractFormWithField)
      .WillRepeatedly(
          [](FieldRendererId field_id, RendererResponseHandler callback) {
            std::move(callback).Run(std::nullopt);
          });
  base::MockCallback<BrowserResponseHandler> cb;
  EXPECT_CALL(cb, Run(IsNull(), Eq(std::nullopt)));
  driver().browser_events().ExtractFormWithField(test::MakeFieldGlobalId(),
                                                 cb.Get());
}

TEST_F(ContentAutofillDriverWithMultiFrameCreditCardForm,
       ExtractFormWithField_Found) {
  using RendererResponseHandler =
      base::OnceCallback<void(const std::optional<FormData>&)>;
  using BrowserResponseHandler = AutofillDriver::BrowserFormHandler;
  EXPECT_CALL(agent(rfh(kNumber)), ExtractFormWithField)
      .WillRepeatedly(
          [this](FieldRendererId field_id, RendererResponseHandler callback) {
            std::move(callback).Run(form(kNumber));
          });
  base::RunLoop run_loop;
  base::MockCallback<BrowserResponseHandler> cb;
  EXPECT_CALL(
      cb, Run(&driver(main_frame()),
              Optional(Property(
                  "FormData::fields", &FormData::fields,
                  ElementsAre(
                      Property("FormFieldData::global_id",
                               &FormFieldData::global_id, field_id(kName)),
                      Property("FormFieldData::global_id",
                               &FormFieldData::global_id, field_id(kNumber)),
                      Property("FormFieldData::global_id",
                               &FormFieldData::global_id, field_id(kExp)),
                      Property("FormFieldData::global_id",
                               &FormFieldData::global_id, field_id(kCvc)))))))
      .WillOnce(RunClosure(run_loop.QuitClosure()));
  driver(main_frame())
      .browser_events()
      .ExtractFormWithField(field_id(kNumber), cb.Get());
  run_loop.Run();
}

TEST_F(ContentAutofillDriverTest, GetFourDigitCombinationsFromDom_NoMatches) {
  EXPECT_CALL(agent(), GetPotentialLastFourCombinationsForStandaloneCvc)
      .WillOnce(RunOnceCallback<0>(std::vector<std::string>()));

  base::test::TestFuture<const std::vector<std::string>&> matches;
  driver().browser_events().GetFourDigitCombinationsFromDom(
      matches.GetCallback());
  EXPECT_THAT(matches.Get(), IsEmpty());
}

TEST_F(ContentAutofillDriverTest,
       GetFourDigitCombinationsFromDom_SuccessfulMatches) {
  const std::vector<std::string> expected_matches = {"1234"};
  EXPECT_CALL(agent(), GetPotentialLastFourCombinationsForStandaloneCvc)
      .WillOnce(RunOnceCallback<0>(expected_matches));

  base::test::TestFuture<const std::vector<std::string>&> actual_matches;
  driver().browser_events().GetFourDigitCombinationsFromDom(
      actual_matches.GetCallback());
  EXPECT_EQ(expected_matches, actual_matches.Get());
}

// Test that the inactive render frame does not trigger the DOM search and
// early return an empty string directly.
TEST_F(ContentAutofillDriverTest,
       ExtractLabeledTextNodeValue_DoesNotTriggerOnInactiveFrame) {
  // Create an AutofillDriver instance from an inactive RenderFrameHost.
  content::test::ScopedPrerenderWebContentsDelegate web_contents_delegate(
      *web_contents());
  NavigateAndCommit(GURL("https://a.test/"));
  content::RenderFrameHost* rfh =
      content::WebContentsTester::For(web_contents())
          ->AddPrerenderAndCommitNavigation(GURL("https://a.test/prerender"));

  ASSERT_NE(rfh->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kActive);
  ContentAutofillDriver& driver_of_inactive_render_frame_host = driver(rfh);

  base::MockCallback<base::OnceCallback<void(const std::string&)>>
      mock_callback;
  // Verify that AutofillAgent.ExtractLabeledTextNodeValue should not be called.
  EXPECT_CALL(agent(), ExtractLabeledTextNodeValue).Times(0);
  EXPECT_CALL(mock_callback, Run(""));

  driver_of_inactive_render_frame_host.browser_events()
      .ExtractLabeledTextNodeValue(u"value_regex", u"label_regex",
                                   /*number_of_ancestor_levels_to_search=*/6,
                                   mock_callback.Get());
}

// Test that the renderer receives the call to run checkout amount extraction,
// and that the browser is able to get the result.
TEST_F(ContentAutofillDriverTest, ExtractLabeledTextNodeValue_Success) {
  base::test::TestFuture<const std::string&> captured_result_for_test;

  // On the renderer, when the call to run checkout amount extraction is
  // received, run callback with different results.
  EXPECT_CALL(agent(), ExtractLabeledTextNodeValue)
      .Times(1)
      .WillOnce(RunOnceCallback<3>("$1,234.56"));

  // Trigger checkout amount extraction from the browser, and capture the result
  // that the callback is called with.
  driver().browser_events().ExtractLabeledTextNodeValue(
      u"value_regex", u"label_regex",
      /*number_of_ancestor_levels_to_search=*/6,
      captured_result_for_test.GetCallback());

  // Verify that the correct result is captured.
  EXPECT_EQ(captured_result_for_test.Get<std::string>(), "$1,234.56");
}

// Tests that `LoadCustomFormControlScript()` forwards the script to the main
// frame's `CustomFormControlAgent` and forwards the agent's reply.
TEST_F(ContentAutofillDriverTest, LoadCustomFormControlScript) {
  base::test::TestFuture<mojom::CustomFormControlOperationResult> loaded;
  EXPECT_CALL(custom_form_control_agent(main_frame()),
              LoadUnsafeScript(main_frame()->GetDocumentToken(), "script1", _))
      .WillOnce(RunOnceCallback<2>(
          mojom::CustomFormControlOperationResult::kSuccess));
  driver(main_frame())
      .browser_events()
      .LoadCustomFormControlScript("script1", loaded.GetCallback());
  EXPECT_EQ(loaded.Get(), mojom::CustomFormControlOperationResult::kSuccess);
}

// Tests that `LoadCustomFormControlScript()` replies `kDocumentGone` without
// loading the script if the frame is inactive.
TEST_F(ContentAutofillDriverTest, LoadCustomFormControlScript_InactiveFrame) {
  content::test::ScopedPrerenderWebContentsDelegate web_contents_delegate(
      *web_contents());
  NavigateAndCommit(GURL("https://a.test/"));
  content::RenderFrameHost* rfh =
      content::WebContentsTester::For(web_contents())
          ->AddPrerenderAndCommitNavigation(GURL("https://a.test/prerender"));
  ASSERT_NE(rfh->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kActive);

  base::test::TestFuture<mojom::CustomFormControlOperationResult> loaded;
  EXPECT_CALL(custom_form_control_agent(rfh), LoadUnsafeScript).Times(0);
  driver(rfh).browser_events().LoadCustomFormControlScript(
      "script1", loaded.GetCallback());
  EXPECT_EQ(loaded.Get(),
            mojom::CustomFormControlOperationResult::kDocumentGone);
}

class MockAutofillVisibilityObserver
    : public mojom::AutofillVisibilityObserver {
 public:
  MOCK_METHOD(void, OnFieldBecameVisible, (), (override));
};

class ContentAutofillDriverTest_Prerender : public ContentAutofillDriverTest {
 private:
  content::test::ScopedPrerenderFeatureList prerender_feature_list_;
};

// Tests that a renderer event during prerendering causes a bad message.
TEST_F(ContentAutofillDriverTest_Prerender, BadMessageIfPrerendering) {
  content::test::ScopedPrerenderWebContentsDelegate web_contents_delegate(
      *web_contents());
  // This must "a.test" (or "http").
  // Otherwise AddPrerenderAndCommitNavigation() hits a DCHECK.
  NavigateAndCommit(GURL("https://a.test/"));
  content::RenderFrameHost* rfh =
      content::WebContentsTester::For(web_contents())
          ->AddPrerenderAndCommitNavigation(GURL("https://a.test/prerender"));
  ASSERT_EQ(rfh->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kPrerendering);
  BadMessageHelper bad_message_helper;
  EXPECT_CALL(manager(rfh), Reset).Times(0);
  EXPECT_CALL(bad_message_helper.callback(), Run);
  EXPECT_CALL(manager(rfh), OnFormsSeen).Times(0);
  driver(rfh).renderer_events().FormsSeen(/*updated_forms=*/{},
                                          /*removed_forms=*/{});
}

TEST_F(ContentAutofillDriverTest_Prerender,
       ObserveFieldVisibilityDisconnectsIfInactive) {
  content::test::ScopedPrerenderWebContentsDelegate web_contents_delegate(
      *web_contents());
  NavigateAndCommit(GURL("https://a.test/"));
  content::RenderFrameHost* rfh =
      content::WebContentsTester::For(web_contents())
          ->AddPrerenderAndCommitNavigation(GURL("https://a.test/prerender"));
  ASSERT_EQ(rfh->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kPrerendering);
  // Prerendering frames are inactive. We use a prerendering frame here to
  // simulate and test the behavior of an inactive driver.
  ASSERT_FALSE(driver(rfh).IsActive());

  StrictMock<MockAutofillVisibilityObserver> observer;
  mojo::Receiver<mojom::AutofillVisibilityObserver> receiver(&observer);
  auto remote = receiver.BindNewPipeAndPassRemote();

  base::test::TestFuture<void> disconnected;
  receiver.set_disconnect_handler(disconnected.GetCallback());

  driver(rfh).browser_events().ObserveFieldVisibility(test::MakeFieldGlobalId(),
                                                      std::move(remote));

  EXPECT_TRUE(disconnected.Wait());
}

// Tests that renderer events from an error document are ignored without
// triggering a bad message.
TEST_F(ContentAutofillDriverTest, DropsEventsFromErrorDocument) {
  NavigateAndCommit(GURL("https://a.test/"));
  content::RenderFrameHost* child_rfh =
      content::NavigationSimulator::NavigateAndFailFromDocument(
          GURL("https://b.test/login"), net::ERR_BLOCKED_BY_CSP,
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("child"));
  ASSERT_TRUE(child_rfh->IsErrorDocument());

  BadMessageHelper bad_message_helper;
  EXPECT_CALL(bad_message_helper.callback(), Run).Times(0);
  EXPECT_CALL(manager(child_rfh), OnFormsSeen).Times(0);
  EXPECT_CALL(manager(main_rfh()), OnFormsSeen).Times(0);
  EXPECT_CALL(manager(child_rfh), OnAskForValuesToFill).Times(0);
  EXPECT_CALL(manager(main_rfh()), OnAskForValuesToFill).Times(0);

  FormData form = test::CreateTestAddressFormData();
  driver(child_rfh).renderer_events().FormsSeen(/*updated_forms=*/{form},
                                                /*removed_forms=*/{});
  driver(child_rfh).renderer_events().AskForValuesToFill(
      form, form.fields().front().renderer_id(), gfx::Rect(),
      AutofillSuggestionTriggerSource::kFormControlElementClicked,
      std::nullopt);
}

// Tests that renderer events on speculative or pending-commit RenderFrameHosts
// do not hit RenderFrameHost::IsErrorDocument() lifecycle CHECKs/DCHECKs.
TEST_F(ContentAutofillDriverTest, UncommittedFrameDoesNotCrash) {
  struct SpeculativeFrameObserver : content::WebContentsObserver {
    explicit SpeculativeFrameObserver(content::WebContents* web_contents)
        : content::WebContentsObserver(web_contents) {}
    void RenderFrameCreated(content::RenderFrameHost* rfh) override {
      created_rfh = rfh;
    }
    raw_ptr<content::RenderFrameHost> created_rfh = nullptr;
  };

  NavigateAndCommit(GURL("https://a.test/"));
  SpeculativeFrameObserver observer(web_contents());
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://b.test/"), web_contents());
  navigation->Start();
  ASSERT_TRUE(observer.created_rfh);
  ContentAutofillDriver* speculative_driver =
      ContentAutofillDriver::GetForRenderFrameHost(observer.created_rfh);
  ASSERT_TRUE(speculative_driver);
  speculative_driver->renderer_events().FormsSeen(/*updated_forms=*/{},
                                                  /*removed_forms=*/{});

  navigation->ReadyToCommit();
  content::RenderFrameHost* pending_rfh = navigation->GetFinalRenderFrameHost();
  ASSERT_TRUE(pending_rfh->IsInLifecycleState(
      content::RenderFrameHost::LifecycleState::kPendingCommit));
  ContentAutofillDriver* pending_driver =
      ContentAutofillDriver::GetForRenderFrameHost(pending_rfh);
  ASSERT_TRUE(pending_driver);
  pending_driver->renderer_events().FormsSeen(/*updated_forms=*/{},
                                              /*removed_forms=*/{});
}

// Tests that a renderer event with a FieldRendererId that doesn't belong to the
// associated FormData causes a bad message.
TEST_F(ContentAutofillDriverTest, BadMessageIfFieldWithoutForm) {
  EXPECT_CALL(manager(), Reset).Times(0);
  BadMessageHelper bad_message_helper;
  EXPECT_CALL(bad_message_helper.callback(), Run);
  EXPECT_CALL(manager(), OnFormsSeen).Times(0);
  FormData form = test::CreateTestAddressFormData();
  FieldRendererId field = test::MakeFieldRendererId();
  driver().renderer_events().AskForValuesToFill(
      form, field, gfx::Rect(), AutofillSuggestionTriggerSource::kUnspecified,
      std::nullopt);
}

// Tests that all form signatures (primary, alternative, and structural) are
// correctly preserved when form predictions are routed from the browser to the
// renderer.
TEST_F(ContentAutofillDriverTest, FormSignaturesPreservedDuringRouting) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(features::debug::kAutofillShowTypePredictions);

  FormData form = test::CreateTestAddressFormData();
  // Register the form with the browser-side driver to establish its origin and
  // frame mapping, allowing the router to correctly target the renderer frame.
  driver().renderer_events().FormsSeen(/*updated_forms=*/{form},
                                       /*removed_forms=*/{});
  test_api(driver()).LiftForTest(form);

  FormStructure form_structure(form);
  FormSignature expected_signature = form_structure.form_signature();
  FormSignature expected_alternative_signature =
      form_structure.alternative_form_signature();
  FormSignature expected_structural_signature =
      form_structure.structural_form_signature();

  // Asynchronously route the predictions to the renderer and wait for the
  // Mojo message to be processed by the agent.
  base::RunLoop run_loop;
  agent().SetQuitLoopClosure(run_loop.QuitClosure());
  driver().browser_events().SendTypePredictionsToRenderer(form_structure);
  run_loop.Run();

  EXPECT_THAT(
      agent().GetFieldTypePredictionsAvailable(),
      Optional(ElementsAre(AllOf(
          Field(&FormDataPredictions::signature,
                base::NumberToString(expected_signature.value())),
          Field(&FormDataPredictions::alternative_signature,
                base::NumberToString(expected_alternative_signature.value())),
          Field(
              &FormDataPredictions::structural_form_signature,
              base::NumberToString(expected_structural_signature.value()))))));
}

// Tests that the policy-controlled feature "autofill" is force-enabled in the
// main frame and same-origin descendants.
TEST_F(ContentAutofillDriverTest, AutofillPolicyControlledFeature) {
  auto create_rfh = [](content::RenderFrameHost* parent, std::string_view url) {
    return content::NavigationSimulator::NavigateAndCommitFromDocument(
        GURL(url), content::RenderFrameHostTester::For(parent)->AppendChild(
                       std::string(url)));
  };

  content::RenderFrameHost* main = main_frame();
  content::RenderFrameHost* same1 = create_rfh(main, "https://a.test/same1");
  content::RenderFrameHost* cross1 = create_rfh(main, "https://b.test/cross1");
  content::RenderFrameHost* same2 = create_rfh(cross1, "https://a.test/same2");
  content::RenderFrameHost* cross2 = create_rfh(same1, "https://b.test/cross2");

  ASSERT_EQ(main->GetLastCommittedOrigin(), same1->GetLastCommittedOrigin());
  ASSERT_EQ(main->GetLastCommittedOrigin(), same2->GetLastCommittedOrigin());
  ASSERT_NE(main->GetLastCommittedOrigin(), cross1->GetLastCommittedOrigin());
  ASSERT_NE(main->GetLastCommittedOrigin(), cross2->GetLastCommittedOrigin());

  EXPECT_TRUE(driver(main).IsPolicyControlledFeatureAutofillEnabled());
  EXPECT_TRUE(driver(same1).IsPolicyControlledFeatureAutofillEnabled());
  EXPECT_TRUE(driver(same2).IsPolicyControlledFeatureAutofillEnabled());
  EXPECT_FALSE(driver(cross1).IsPolicyControlledFeatureAutofillEnabled());
  EXPECT_FALSE(driver(cross2).IsPolicyControlledFeatureAutofillEnabled());
}

// Tests that binding an AutofillDriver receiver when one is already bound
// reports a bad message.
TEST_F(ContentAutofillDriverTest,
       BindPendingReceiverWhenAlreadyBoundReportsBadMessage) {
  BadMessageHelper bad_message_helper;
  EXPECT_CALL(bad_message_helper.callback(),
              Run("AutofillDriver is already bound."));

  mojo::AssociatedRemote<mojom::AutofillDriver> remote1;
  ContentAutofillDriverFactory::BindAutofillDriver(
      main_frame(), remote1.BindNewEndpointAndPassDedicatedReceiver());

  mojo::AssociatedRemote<mojom::AutofillDriver> remote2;
  ContentAutofillDriverFactory::BindAutofillDriver(
      main_frame(), remote2.BindNewEndpointAndPassDedicatedReceiver());
}

}  // namespace

}  // namespace autofill
