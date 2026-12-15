// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <algorithm>
#import <optional>
#import <set>
#import <string>
#import <utility>
#import <vector>

#import "base/task/thread_pool/thread_pool_instance.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/time/time.h"
#import "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#import "components/autofill/core/browser/foundations/test_autofill_client.h"
#import "components/autofill/core/browser/foundations/test_autofill_manager_waiter.h"
#import "components/autofill/core/common/autofill_constants.h"
#import "components/autofill/core/common/autofill_test_util.h"
#import "components/autofill/core/common/field_data_manager.h"
#import "components/autofill/core/common/form_data.h"
#import "components/autofill/core/common/form_data_test_api.h"
#import "components/autofill/core/common/form_field_data.h"
#import "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/browser/autofill_driver_ios.h"
#import "components/autofill/ios/browser/autofill_driver_ios_factory.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/browser/test_autofill_client_ios.h"
#import "components/autofill/ios/browser/test_autofill_manager_injector.h"
#import "components/autofill/ios/common/features.h"
#import "components/autofill/ios/common/field_data_manager_factory_ios.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

using ::autofill::test::FormDataEq;
using ::autofill::test::WithoutValues;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::Property;

namespace autofill {

namespace {

// Returns a copy of `form` with `version` reset to its default value so tests
// can compare a pre-routing `FormData` against one submitted via
// `AutofillDriverIOS` (which bumps `FormData::version`).
FormData WithoutVersion(FormData form) {
  form.set_version(FormVersion());
  return form;
}

// Returns a field of `form` with `renderer_id` and `value`.
FormFieldData MakeField(const FormData& form,
                        FieldRendererId renderer_id,
                        std::u16string value) {
  FormFieldData field;
  field.set_renderer_id(renderer_id);
  field.set_host_form_id(form.renderer_id());
  field.set_host_frame(form.host_frame());
  field.set_value(std::move(value));
  return field;
}

// Returns a form of the frame of `driver` with one text field. A null
// `form_id` makes it the synthetic form of the frame's unowned fields.
FormData CreateFormWithField(const AutofillDriverIOS& driver,
                             FormRendererId form_id,
                             FieldRendererId field_id) {
  FormData form;
  form.set_renderer_id(form_id);
  form.set_host_frame(driver.GetFrameToken());
  // Only the forms of web pages are parsed and cached.
  form.set_url(GURL("https://example.com"));
  FormFieldData field;
  field.set_renderer_id(field_id);
  field.set_host_form_id(form_id);
  field.set_host_frame(driver.GetFrameToken());
  field.set_value(u"value");
  form.set_fields({field});
  return form;
}

}  // namespace

class TestingAutofillManager : public BrowserAutofillManager {
 public:
  explicit TestingAutofillManager(AutofillDriverIOS* driver)
      : BrowserAutofillManager(driver) {}

  void OnFormSubmitted(const FormData& form,
                       const mojom::SubmissionSource source,
                       RendererEventPassKey pass_key) override {
    submitted_form_ = form;
    BrowserAutofillManager::OnFormSubmitted(form, source, pass_key);
  }

  const std::optional<FormData>& submitted_form() const {
    return submitted_form_;
  }

 private:
  std::optional<FormData> submitted_form_ = std::nullopt;
};

// Test fixture for validating async form submission detection logic in
// AutofillDriverIOS.
class AutofillXHRSubmissionDetectionTest : public PlatformTest {
 public:
  void SetUp() override {
    PlatformTest::SetUp();

    histogram_tester_ = std::make_unique<base::HistogramTester>();

    // Setup fake frames injection in the content world used by Autofill
    // features.
    auto web_frames_manager = std::make_unique<web::FakeWebFramesManager>();
    web_frames_manager_ = web_frames_manager.get();
    web::ContentWorld content_world =
        AutofillJavaScriptFeature::GetInstance()->GetSupportedContentWorld();
    web_state_.SetWebFramesManager(content_world,
                                   std::move(web_frames_manager));

    // Driver factory needs to exist before any call to
    // `AutofillDriverIOS::FromWebStateAndWebFrame`, or we crash.
    autofill_client_ =
        std::make_unique<TestAutofillClientIOS>(&web_state_, /*bridge=*/nil);

    // Replace AutofillManager with the test implementation.
    autofill_manager_injector_ = std::make_unique<
        TestAutofillManagerInjectorIOS<TestingAutofillManager>>(&web_state_);

    // Inject a fake main frame.
    auto main_frame =
        web::FakeWebFrame::CreateMainWebFrame(GURL("https://example.com"));

    web_frames_manager_->AddWebFrame(std::move(main_frame));
  }

  web::WebFrame* main_frame() { return web_frames_manager_->GetMainWebFrame(); }

  AutofillDriverIOS* main_frame_driver() {
    return AutofillDriverIOS::FromWebStateAndWebFrame(&web_state_,
                                                      main_frame());
  }

  TestingAutofillManager& main_frame_manager() {
    return static_cast<TestingAutofillManager&>(
        main_frame_driver()->GetAutofillManager());
  }

  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<TestAutofillClientIOS> autofill_client_;
  web::FakeWebState web_state_;
  raw_ptr<web::FakeWebFramesManager> web_frames_manager_;
  std::unique_ptr<TestAutofillManagerInjectorIOS<TestingAutofillManager>>
      autofill_manager_injector_;
  std::unique_ptr<base::HistogramTester> histogram_tester_;
};

// Tests that typing values in forms and removing them triggers a submission
// detection.
TEST_F(AutofillXHRSubmissionDetectionTest,
       SubmissionDetectedAfterLastInteractedFormRemoved) {
  auto* autofill_driver = main_frame_driver();
  ASSERT_TRUE(autofill_driver);
  // Create two dummy FormData to simulate interaction and removal.
  FormData form_data1;
  form_data1.set_renderer_id(FormRendererId(1));
  form_data1.set_host_frame(autofill_driver->GetFrameToken());
  FormFieldData form_field_data1;
  form_field_data1.set_renderer_id(FieldRendererId(2));
  form_field_data1.set_host_form_id(form_data1.renderer_id());
  form_field_data1.set_host_frame(autofill_driver->GetFrameToken());
  form_data1.set_fields({form_field_data1});

  FormData form_data2;
  form_data2.set_renderer_id(FormRendererId(3));
  form_data2.set_host_frame(autofill_driver->GetFrameToken());
  FormFieldData form_field_data2;
  form_field_data2.set_renderer_id(FieldRendererId(4));
  form_field_data2.set_host_form_id(form_data2.renderer_id());
  form_field_data2.set_host_frame(autofill_driver->GetFrameToken());
  FormFieldData form_field_data3;
  form_field_data3.set_renderer_id(FieldRendererId(5));
  form_field_data3.set_host_form_id(form_data2.renderer_id());
  form_field_data3.set_host_frame(autofill_driver->GetFrameToken());

  // Simulate typing in the first form.
  autofill_driver->TextFieldValueChanged(
      form_data1, form_field_data1.global_id(), base::TimeTicks::Now());
  // Simulate typing in the first field of the second form.
  form_field_data2.set_value(u"value2");
  form_data2.set_fields({form_field_data2, form_field_data3});
  autofill_driver->TextFieldValueChanged(
      form_data2, form_field_data2.global_id(), base::TimeTicks::Now());

  // Simulate typing on the other field of the second form.
  form_field_data3.set_value(u"value3");
  form_data2.set_fields({form_field_data2, form_field_data3});
  autofill_driver->TextFieldValueChanged(
      form_data2, form_field_data3.global_id(), base::TimeTicks::Now());
  // Simulate forms removal.
  autofill_driver->FormsRemoved(
      /*removed_forms=*/{form_data1.renderer_id(), form_data2.renderer_id()},
      /*removed_unowned_fields=*/{});

  // Validate that last interacted form was detected as submitted and sent to
  // AutofillManager.
  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  // Check that the submitted form has the values "typed" in each field.
  EXPECT_THAT(WithoutVersion(*autofill_manager.submitted_form()),
              FormDataEq(form_data2));
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(Property(&FormFieldData::value, u"value2"),
                          Property(&FormFieldData::value, u"value3")));

  histogram_tester_->ExpectUniqueSample(
      /*name=*/kAutofillSubmissionDetectionSourceHistogram,
      /*sample=*/mojom::SubmissionSource::XHR_SUCCEEDED,
      /*expected_bucket_count=*/1);
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kFormSubmissionAfterFormRemovalHistogram, /*sample=*/true,
      /*expected_bucket_count=*/1);
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kFormRemovalRemovedUnownedFieldsHistogram, /*sample=*/0,
      /*expected_bucket_count=*/1);
}

// Tests that autofilling a form and removing it triggers a submission
// detection.
TEST_F(AutofillXHRSubmissionDetectionTest,
       SubmissionDetectedAfterLastAutofilledFormRemoved) {
  auto* autofill_driver = main_frame_driver();
  ASSERT_TRUE(autofill_driver);
  // Create a dummy FormData to simulate interaction and removal.
  FormData form_data;
  form_data.set_renderer_id(FormRendererId(1));
  form_data.set_host_frame(autofill_driver->GetFrameToken());
  FormFieldData form_field_data;
  form_field_data.set_renderer_id(FieldRendererId(2));
  form_field_data.set_host_form_id(form_data.renderer_id());
  form_field_data.set_host_frame(autofill_driver->GetFrameToken());
  form_field_data.set_value(u"value");
  form_data.set_fields({form_field_data});

  // Simulate autofilling the form.
  autofill_driver->DidAutofillForm(form_data);

  // Simulate form removal.
  autofill_driver->FormsRemoved(/*removed_forms=*/{form_data.renderer_id()},
                                /*removed_unowned_fields=*/{});

  // Validate that the form was detected as submitted and sent to
  // AutofillManager.
  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutVersion(*autofill_manager.submitted_form()),
              FormDataEq(form_data));
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(Property(&FormFieldData::value, u"value")));

  histogram_tester_->ExpectUniqueSample(
      /*name=*/kAutofillSubmissionDetectionSourceHistogram,
      /*sample=*/mojom::SubmissionSource::XHR_SUCCEEDED,
      /*expected_count=*/1);
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kFormSubmissionAfterFormRemovalHistogram, /*sample=*/true,
      /*expected_bucket_count=*/1);
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kFormRemovalRemovedUnownedFieldsHistogram, /*sample=*/0,
      /*expected_bucket_count=*/1);
}

// Tests that removing a form after a <select> change detects a submission.
TEST_F(AutofillXHRSubmissionDetectionTest,
       SubmissionDetectedAfterFormWithSelectionChangeRemoved) {
  auto* autofill_driver = main_frame_driver();
  ASSERT_TRUE(autofill_driver);
  FormData form_data;
  form_data.set_renderer_id(FormRendererId(1));
  form_data.set_host_frame(autofill_driver->GetFrameToken());
  FormFieldData select_field;
  select_field.set_form_control_type(FormControlType::kSelectOne);
  select_field.set_renderer_id(FieldRendererId(2));
  select_field.set_host_form_id(form_data.renderer_id());
  select_field.set_host_frame(autofill_driver->GetFrameToken());
  select_field.set_value(u"selected_option");
  form_data.set_fields({select_field});

  // Simulate the user changing the selection.
  autofill_driver->SelectControlSelectionChanged(form_data,
                                                 select_field.global_id());

  // Simulate form removal.
  autofill_driver->FormsRemoved(/*removed_forms=*/{form_data.renderer_id()},
                                /*removed_unowned_fields=*/{});

  // Validate that the form was submitted with the selected value.
  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutVersion(*autofill_manager.submitted_form()),
              FormDataEq(form_data));
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(Property(&FormFieldData::value, u"selected_option")));

  histogram_tester_->ExpectUniqueSample(
      /*name=*/kAutofillSubmissionDetectionSourceHistogram,
      /*sample=*/mojom::SubmissionSource::XHR_SUCCEEDED,
      /*expected_bucket_count=*/1);
}

// Tests that removing a formless <select> after a change detects a submission.
TEST_F(AutofillXHRSubmissionDetectionTest,
       SubmissionDetectedAfterFormlessSelectFieldRemoved) {
  auto* autofill_driver = main_frame_driver();
  ASSERT_TRUE(autofill_driver);
  FormData form_data;
  form_data.set_host_frame(autofill_driver->GetFrameToken());
  // Explicitly setting "formless form" renderer id for clarity.
  form_data.set_renderer_id(FormRendererId(0));
  FormFieldData select_field;
  select_field.set_form_control_type(FormControlType::kSelectOne);
  select_field.set_renderer_id(FieldRendererId(1));
  select_field.set_host_form_id(form_data.renderer_id());
  select_field.set_host_frame(autofill_driver->GetFrameToken());
  select_field.set_value(u"selected_option");
  form_data.set_fields({select_field});

  // Simulate the user changing the selection.
  autofill_driver->SelectControlSelectionChanged(form_data,
                                                 select_field.global_id());

  // Simulate the removal of the formless field.
  autofill_driver->FormsRemoved(
      /*removed_forms=*/{},
      /*removed_unowned_fields=*/{select_field.renderer_id()});

  // Validate that the formless form was submitted with the selected value.
  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutVersion(*autofill_manager.submitted_form()),
              FormDataEq(form_data));
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(Property(&FormFieldData::value, u"selected_option")));

  histogram_tester_->ExpectUniqueSample(
      /*name=*/kAutofillSubmissionDetectionSourceHistogram,
      /*sample=*/mojom::SubmissionSource::XHR_SUCCEEDED,
      /*expected_bucket_count=*/1);
}

// Tests that typing values in formless fields and then removing the last
// interacted one triggers a submission detection.
TEST_F(AutofillXHRSubmissionDetectionTest,
       SubmissionDetectedAfterFormlessFieldsRemoved) {
  // Create a dummy formless FormData to simulate interaction and removal.
  FormData form_data;
  auto* autofill_driver = main_frame_driver();
  ASSERT_TRUE(autofill_driver);
  form_data.set_host_frame(autofill_driver->GetFrameToken());
  // Explicitly setting "formless form" renderer id for clarity.
  form_data.set_renderer_id(FormRendererId(0));
  // Create two fields.
  FormFieldData form_field_data1;
  form_field_data1.set_renderer_id(FieldRendererId(1));
  form_field_data1.set_host_form_id(form_data.renderer_id());
  form_field_data1.set_host_frame(autofill_driver->GetFrameToken());
  FormFieldData form_field_data2;
  form_field_data2.set_renderer_id(FieldRendererId(2));
  form_field_data2.set_host_form_id(form_data.renderer_id());
  form_field_data2.set_host_frame(autofill_driver->GetFrameToken());
  form_data.set_fields({form_field_data1, form_field_data2});

  // Simulate the user updating the first field.
  form_field_data1.set_value(u"value1");
  form_data.set_fields({form_field_data1, form_field_data2});
  autofill_driver->TextFieldValueChanged(
      form_data, form_field_data1.global_id(), base::TimeTicks::Now());

  // Simulate the user updating the second field.
  form_field_data2.set_value(u"value2");
  form_data.set_fields({form_field_data1, form_field_data2});
  autofill_driver->TextFieldValueChanged(
      form_data, form_field_data2.global_id(), base::TimeTicks::Now());

  // Simulate the removal of the first formless field.
  autofill_driver->FormsRemoved(
      /*removed_forms=*/{},
      /*removed_unowned_fields=*/{form_field_data1.renderer_id()});

  // No submission detected because the first field did not receive the last
  // user interaction.
  auto& autofill_manager = main_frame_manager();
  EXPECT_FALSE(autofill_manager.submitted_form());

  histogram_tester_->ExpectTotalCount(
      /*name=*/kAutofillSubmissionDetectionSourceHistogram,
      /*expected_count=*/0);
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kFormSubmissionAfterFormRemovalHistogram, /*sample=*/false,
      /*expected_bucket_count=*/1);
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kFormRemovalRemovedUnownedFieldsHistogram, /*sample=*/1,
      /*expected_bucket_count=*/1);

  // Reset histogram stats and measure second removal event.
  histogram_tester_ = std::make_unique<base::HistogramTester>();

  // Simulate the removal of the second field.
  autofill_driver->FormsRemoved(
      /*removed_forms=*/{},
      /*removed_unowned_fields=*/{form_field_data2.renderer_id()});

  // Validate that the formless form was detected as submitted and sent to
  // AutofillManager.
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutVersion(*autofill_manager.submitted_form()),
              FormDataEq(form_data));
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(Property(&FormFieldData::value, u"value1"),
                          Property(&FormFieldData::value, u"value2")));

  histogram_tester_->ExpectUniqueSample(
      /*name=*/kAutofillSubmissionDetectionSourceHistogram,
      /*sample=*/mojom::SubmissionSource::XHR_SUCCEEDED,
      /*expected_count=*/1);
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kFormSubmissionAfterFormRemovalHistogram, /*sample=*/true,
      /*expected_bucket_count=*/1);
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kFormRemovalRemovedUnownedFieldsHistogram, /*sample=*/1,
      /*expected_bucket_count=*/1);
}

// Tests that no submission is detected if a form is removed without user
// interactions with it.
TEST_F(AutofillXHRSubmissionDetectionTest,
       NoSubmissionDetectedAfterFormRemovedWithoutInteractions) {
  auto* autofill_driver = main_frame_driver();
  ASSERT_TRUE(autofill_driver);
  // Create a dummy FormData to simulate removal.
  FormData form_data;
  form_data.set_renderer_id(FormRendererId(1));
  form_data.set_host_frame(autofill_driver->GetFrameToken());
  FormFieldData form_field_data;
  form_field_data.set_renderer_id(FieldRendererId(2));
  form_field_data.set_host_form_id(form_data.renderer_id());
  form_field_data.set_host_frame(autofill_driver->GetFrameToken());
  form_data.set_fields({form_field_data});

  // Simulate form removal without interactions.
  autofill_driver->FormsRemoved(/*removed_forms=*/{form_data.renderer_id()},
                                /*removed_unowned_fields=*/{});

  // Validate that no form was sent to `AutofillManager` as submitted.
  auto& autofill_manager = main_frame_manager();
  EXPECT_FALSE(autofill_manager.submitted_form());

  histogram_tester_->ExpectTotalCount(
      /*name=*/kAutofillSubmissionDetectionSourceHistogram,
      /*expected_count=*/0);
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kFormSubmissionAfterFormRemovalHistogram, /*sample=*/false,
      /*expected_bucket_count=*/1);
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kFormRemovalRemovedUnownedFieldsHistogram, /*sample=*/0,
      /*expected_bucket_count=*/1);
}

// Tests that the removal of an unowned field with a null id doesn't trigger a
// submission detection, although the last autofilled form has a null formless
// field id too.
TEST_F(AutofillXHRSubmissionDetectionTest,
       NoSubmissionDetectedAfterFieldWithNullIdRemoved) {
  auto* autofill_driver = main_frame_driver();
  ASSERT_TRUE(autofill_driver);
  const FormData form_data = CreateFormWithField(
      *autofill_driver, FormRendererId(1), FieldRendererId(2));

  // Simulate autofilling the form.
  autofill_driver->DidAutofillForm(form_data);

  // Simulate the removal of an unowned field with a null id.
  autofill_driver->FormsRemoved(/*removed_forms=*/{},
                                /*removed_unowned_fields=*/{FieldRendererId()});

  EXPECT_FALSE(main_frame_manager().submitted_form());
  histogram_tester_->ExpectTotalCount(
      /*name=*/kAutofillSubmissionDetectionSourceHistogram,
      /*expected_count=*/0);
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kFormSubmissionAfterFormRemovalHistogram, /*sample=*/false,
      /*expected_bucket_count=*/1);
}

// Tests that a removed form detected as submitted is updated with data from
// FieldDataManager.
TEST_F(AutofillXHRSubmissionDetectionTest,
       SubmittedFormUpdatedFromFieldDataManager) {
  auto* autofill_driver = main_frame_driver();
  ASSERT_TRUE(autofill_driver);
  // Create a dummy FormData to simulate interaction and removal.
  FormData form_data;
  form_data.set_renderer_id(FormRendererId(1));
  form_data.set_host_frame(autofill_driver->GetFrameToken());
  FormFieldData form_field_data;
  form_field_data.set_renderer_id(FieldRendererId(2));
  form_field_data.set_host_form_id(form_data.renderer_id());
  form_field_data.set_host_frame(autofill_driver->GetFrameToken());
  form_field_data.set_value(u"value1");
  form_data.set_fields({form_field_data});

  // Simulate the user updating the form field.
  autofill_driver->TextFieldValueChanged(form_data, form_field_data.global_id(),
                                         base::TimeTicks::Now());

  // Update the form field in FieldDataManager.
  std::u16string data_manager_value = u"value2";
  auto data_manager_mask = FieldPropertiesFlags::kUserTyped;
  FieldDataManager* fieldDataManager =
      autofill::FieldDataManagerFactoryIOS::FromWebFrame(main_frame());
  fieldDataManager->UpdateFieldDataMap(form_field_data.renderer_id(),
                                       data_manager_value, data_manager_mask);

  // Simulate form removal.
  autofill_driver->FormsRemoved(/*removed_forms=*/{form_data.renderer_id()},
                                /*removed_unowned_fields=*/{});

  // Validate that form was detected as submitted and sent to
  // AutofillManager with the field data updated with the value in
  // FieldDataManager.
  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutValues(WithoutVersion(*autofill_manager.submitted_form())),
              FormDataEq(WithoutValues(form_data)));
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(Property(&FormFieldData::value, u"value2")));
}

// Tests that a submitted form keeps the user's <select> pick over Autofill's.
TEST_F(AutofillXHRSubmissionDetectionTest,
       SubmittedFormKeepsPickedOptionOverFieldDataManager) {
  base::test::ScopedFeatureList feature_list(
      kAutofillSubmissionDetectionIframesIos);
  auto* autofill_driver = main_frame_driver();
  ASSERT_TRUE(autofill_driver);
  FormData form_data;
  form_data.set_renderer_id(FormRendererId(1));
  form_data.set_host_frame(autofill_driver->GetFrameToken());
  FormFieldData select_field;
  select_field.set_form_control_type(FormControlType::kSelectOne);
  select_field.set_renderer_id(FieldRendererId(2));
  select_field.set_host_form_id(form_data.renderer_id());
  select_field.set_host_frame(autofill_driver->GetFrameToken());
  select_field.set_value(u"picked_option");
  form_data.set_fields({select_field});

  // Simulate Autofill filling the field with another option.
  FieldDataManagerFactoryIOS::FromWebFrame(main_frame())
      ->UpdateFieldDataMap(select_field.renderer_id(), u"autofilled_option",
                           FieldPropertiesFlags::kAutofilledOnUserTrigger);

  // Simulate the user picking an option.
  autofill_driver->SelectControlSelectionChanged(form_data,
                                                 select_field.global_id());

  // Simulate form removal.
  autofill_driver->FormsRemoved(/*removed_forms=*/{form_data.renderer_id()},
                                /*removed_unowned_fields=*/{});

  // Validate the picked option, still marked as filled by Autofill.
  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(AllOf(
                  Property(&FormFieldData::value, u"picked_option"),
                  Property(&FormFieldData::properties_mask,
                           FieldPropertiesFlags::kAutofilledOnUserTrigger))));
}

// Tests that hiding the last interacted form triggers a submission detection,
// like removing it, without being recorded as a form removal. Removing the form
// afterwards doesn't trigger a second submission detection.
TEST_F(AutofillXHRSubmissionDetectionTest,
       SubmissionDetectedAfterLastInteractedFormHidden) {
  base::test::ScopedFeatureList feature_list(
      kAutofillSubmissionDetectionHiddenFormsIos);
  auto* autofill_driver = main_frame_driver();
  ASSERT_TRUE(autofill_driver);
  const FormData form_data = CreateFormWithField(
      *autofill_driver, FormRendererId(1), FieldRendererId(2));

  // Simulate the user typing in the form.
  autofill_driver->TextFieldValueChanged(
      form_data, form_data.fields()[0].global_id(), base::TimeTicks::Now());

  // Simulate the form becoming hidden.
  autofill_driver->FormsRemoved(/*removed_forms=*/{},
                                /*removed_unowned_fields=*/{},
                                /*hidden_forms=*/{form_data.renderer_id()},
                                /*hidden_unowned_fields=*/{});

  // Validate that the form was detected as submitted and sent to
  // AutofillManager.
  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutVersion(*autofill_manager.submitted_form()),
              FormDataEq(form_data));

  histogram_tester_->ExpectUniqueSample(
      /*name=*/kAutofillSubmissionDetectionSourceHistogram,
      /*sample=*/mojom::SubmissionSource::XHR_SUCCEEDED,
      /*expected_bucket_count=*/1);
  histogram_tester_->ExpectTotalCount(
      /*name=*/kFormSubmissionAfterFormRemovalHistogram,
      /*expected_count=*/0);
  histogram_tester_->ExpectTotalCount(
      /*name=*/kFormRemovalRemovedUnownedFieldsHistogram,
      /*expected_count=*/0);

  // Simulate the removal of the hidden form.
  autofill_driver->FormsRemoved(/*removed_forms=*/{form_data.renderer_id()},
                                /*removed_unowned_fields=*/{});

  // Validate that the removal didn't trigger a second submission detection,
  // since the first one cleared the last interacted form.
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kAutofillSubmissionDetectionSourceHistogram,
      /*sample=*/mojom::SubmissionSource::XHR_SUCCEEDED,
      /*expected_bucket_count=*/1);
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kFormSubmissionAfterFormRemovalHistogram, /*sample=*/false,
      /*expected_bucket_count=*/1);
}

// Tests that hiding the last interacted formless field triggers a submission
// detection.
TEST_F(AutofillXHRSubmissionDetectionTest,
       SubmissionDetectedAfterLastInteractedFormlessFieldHidden) {
  base::test::ScopedFeatureList feature_list(
      kAutofillSubmissionDetectionHiddenFormsIos);
  auto* autofill_driver = main_frame_driver();
  ASSERT_TRUE(autofill_driver);
  const FormData form_data = CreateFormWithField(
      *autofill_driver, FormRendererId(0), FieldRendererId(1));
  const FormFieldData& field = form_data.fields()[0];

  // Simulate the user typing in the formless field.
  autofill_driver->TextFieldValueChanged(form_data, field.global_id(),
                                         base::TimeTicks::Now());

  // Simulate the formless field becoming hidden.
  autofill_driver->FormsRemoved(
      /*removed_forms=*/{}, /*removed_unowned_fields=*/{},
      /*hidden_forms=*/{}, /*hidden_unowned_fields=*/{field.renderer_id()});

  // Validate that the formless form was detected as submitted and sent to
  // AutofillManager.
  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutVersion(*autofill_manager.submitted_form()),
              FormDataEq(form_data));

  histogram_tester_->ExpectUniqueSample(
      /*name=*/kAutofillSubmissionDetectionSourceHistogram,
      /*sample=*/mojom::SubmissionSource::XHR_SUCCEEDED,
      /*expected_bucket_count=*/1);
}

// Tests that hiding the last interacted form after a same-document navigation
// gets the same submission source as removing it.
TEST_F(AutofillXHRSubmissionDetectionTest,
       SameDocumentNavigationLabelAfterLastInteractedFormHidden) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kAutofillSubmissionDetectionHiddenFormsIos,
                            kAutofillSubmissionDetectionNavigationIos},
      /*disabled_features=*/{});
  auto* autofill_driver = main_frame_driver();
  ASSERT_TRUE(autofill_driver);
  const FormData form_data = CreateFormWithField(
      *autofill_driver, FormRendererId(1), FieldRendererId(2));

  // Simulate the user typing in the form, a same-document navigation, and the
  // form becoming hidden.
  autofill_driver->TextFieldValueChanged(
      form_data, form_data.fields()[0].global_id(), base::TimeTicks::Now());
  autofill_driver->DidFinishSameDocumentNavigation();
  autofill_driver->FormsRemoved(/*removed_forms=*/{},
                                /*removed_unowned_fields=*/{},
                                /*hidden_forms=*/{form_data.renderer_id()},
                                /*hidden_unowned_fields=*/{});

  ASSERT_TRUE(main_frame_manager().submitted_form());
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kAutofillSubmissionDetectionSourceHistogram,
      /*sample=*/mojom::SubmissionSource::SAME_DOCUMENT_NAVIGATION,
      /*expected_bucket_count=*/1);
}

// Tests that hiding a form that isn't the last interacted form doesn't trigger
// a submission detection.
TEST_F(AutofillXHRSubmissionDetectionTest,
       NoSubmissionDetectedAfterOtherFormHidden) {
  base::test::ScopedFeatureList feature_list(
      kAutofillSubmissionDetectionHiddenFormsIos);
  auto* autofill_driver = main_frame_driver();
  ASSERT_TRUE(autofill_driver);
  const FormData form_data1 = CreateFormWithField(
      *autofill_driver, FormRendererId(1), FieldRendererId(2));
  const FormData form_data2 = CreateFormWithField(
      *autofill_driver, FormRendererId(3), FieldRendererId(4));

  // Simulate the user typing in the second form.
  autofill_driver->TextFieldValueChanged(
      form_data2, form_data2.fields()[0].global_id(), base::TimeTicks::Now());

  // Simulate the first form becoming hidden.
  autofill_driver->FormsRemoved(/*removed_forms=*/{},
                                /*removed_unowned_fields=*/{},
                                /*hidden_forms=*/{form_data1.renderer_id()},
                                /*hidden_unowned_fields=*/{});

  EXPECT_FALSE(main_frame_manager().submitted_form());
  histogram_tester_->ExpectTotalCount(
      /*name=*/kAutofillSubmissionDetectionSourceHistogram,
      /*expected_count=*/0);
}

// Tests that an unowned field with a null id becoming hidden doesn't trigger a
// submission detection, although the last interacted form, which isn't
// formless, has a null formless field id too.
TEST_F(AutofillXHRSubmissionDetectionTest,
       NoSubmissionDetectedAfterFieldWithNullIdHidden) {
  base::test::ScopedFeatureList feature_list(
      kAutofillSubmissionDetectionHiddenFormsIos);
  auto* autofill_driver = main_frame_driver();
  ASSERT_TRUE(autofill_driver);
  const FormData form_data = CreateFormWithField(
      *autofill_driver, FormRendererId(1), FieldRendererId(2));

  // Simulate the user typing in the form.
  autofill_driver->TextFieldValueChanged(
      form_data, form_data.fields()[0].global_id(), base::TimeTicks::Now());

  // Simulate an unowned field with a null id becoming hidden.
  autofill_driver->FormsRemoved(/*removed_forms=*/{},
                                /*removed_unowned_fields=*/{},
                                /*hidden_forms=*/{},
                                /*hidden_unowned_fields=*/{FieldRendererId()});

  EXPECT_FALSE(main_frame_manager().submitted_form());
  histogram_tester_->ExpectTotalCount(
      /*name=*/kAutofillSubmissionDetectionSourceHistogram,
      /*expected_count=*/0);
}

// Tests that hiding the last interacted form doesn't trigger a submission
// detection if `kAutofillSubmissionDetectionHiddenFormsIos` is disabled, so
// that removing the form afterwards still does.
TEST_F(AutofillXHRSubmissionDetectionTest,
       NoSubmissionDetectedAfterFormHiddenIfFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      kAutofillSubmissionDetectionHiddenFormsIos);
  auto* autofill_driver = main_frame_driver();
  ASSERT_TRUE(autofill_driver);
  const FormData form_data = CreateFormWithField(
      *autofill_driver, FormRendererId(1), FieldRendererId(2));

  // Simulate the user typing in the form.
  autofill_driver->TextFieldValueChanged(
      form_data, form_data.fields()[0].global_id(), base::TimeTicks::Now());

  // Simulate the form becoming hidden.
  autofill_driver->FormsRemoved(/*removed_forms=*/{},
                                /*removed_unowned_fields=*/{},
                                /*hidden_forms=*/{form_data.renderer_id()},
                                /*hidden_unowned_fields=*/{});

  EXPECT_FALSE(main_frame_manager().submitted_form());
  histogram_tester_->ExpectTotalCount(
      /*name=*/kAutofillSubmissionDetectionSourceHistogram,
      /*expected_count=*/0);

  // Simulate the removal of the hidden form.
  autofill_driver->FormsRemoved(/*removed_forms=*/{form_data.renderer_id()},
                                /*removed_unowned_fields=*/{});

  // Validate that the removal still triggered a submission detection, since the
  // hidden form was ignored.
  ASSERT_TRUE(main_frame_manager().submitted_form());
  EXPECT_THAT(WithoutVersion(*main_frame_manager().submitted_form()),
              FormDataEq(form_data));
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kAutofillSubmissionDetectionSourceHistogram,
      /*sample=*/mojom::SubmissionSource::XHR_SUCCEEDED,
      /*expected_bucket_count=*/1);
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kFormSubmissionAfterFormRemovalHistogram, /*sample=*/true,
      /*expected_bucket_count=*/1);
}

// Tests that a hidden form, which is still in the DOM, stays known to Autofill
// after it is detected as submitted.
TEST_F(AutofillXHRSubmissionDetectionTest, HiddenFormStaysInFormCache) {
  base::test::ScopedFeatureList feature_list(
      kAutofillSubmissionDetectionHiddenFormsIos);
  auto* autofill_driver = main_frame_driver();
  ASSERT_TRUE(autofill_driver);
  const FormData form_data = CreateFormWithField(
      *autofill_driver, FormRendererId(1), FieldRendererId(2));
  auto& autofill_manager = main_frame_manager();

  // Simulate the extraction of the form.
  TestAutofillManagerWaiter waiter(autofill_manager,
                                   {AutofillManagerEvent::kFormsSeen});
  autofill_driver->FormsSeen({form_data}, /*removed_forms=*/{});
  ASSERT_TRUE(waiter.Wait());
  ASSERT_TRUE(autofill_manager.FindCachedFormById(form_data.global_id()));

  // Simulate the user typing in the form, and the form becoming hidden.
  autofill_driver->TextFieldValueChanged(
      form_data, form_data.fields()[0].global_id(), base::TimeTicks::Now());
  autofill_driver->FormsRemoved(/*removed_forms=*/{},
                                /*removed_unowned_fields=*/{},
                                /*hidden_forms=*/{form_data.renderer_id()},
                                /*hidden_unowned_fields=*/{});

  EXPECT_TRUE(autofill_manager.submitted_form());
  EXPECT_TRUE(autofill_manager.FindCachedFormById(form_data.global_id()));
}

// Tests that the synthetic form of a hidden formless field, which is still in
// the DOM, stays known to Autofill after it is detected as submitted.
TEST_F(AutofillXHRSubmissionDetectionTest,
       HiddenFormlessFieldStaysInFormCache) {
  base::test::ScopedFeatureList feature_list(
      kAutofillSubmissionDetectionHiddenFormsIos);
  auto* autofill_driver = main_frame_driver();
  ASSERT_TRUE(autofill_driver);
  const FormData form_data = CreateFormWithField(
      *autofill_driver, FormRendererId(0), FieldRendererId(1));
  const FormFieldData& field = form_data.fields()[0];
  auto& autofill_manager = main_frame_manager();

  // Simulate the extraction of the formless field.
  TestAutofillManagerWaiter waiter(autofill_manager,
                                   {AutofillManagerEvent::kFormsSeen});
  autofill_driver->FormsSeen({form_data}, /*removed_forms=*/{});
  ASSERT_TRUE(waiter.Wait());
  ASSERT_TRUE(autofill_manager.FindCachedFormById(form_data.global_id()));

  // Simulate the user typing in the formless field, and the field becoming
  // hidden.
  autofill_driver->TextFieldValueChanged(form_data, field.global_id(),
                                         base::TimeTicks::Now());
  autofill_driver->FormsRemoved(
      /*removed_forms=*/{}, /*removed_unowned_fields=*/{},
      /*hidden_forms=*/{}, /*hidden_unowned_fields=*/{field.renderer_id()});

  EXPECT_TRUE(autofill_manager.submitted_form());
  EXPECT_TRUE(autofill_manager.FindCachedFormById(form_data.global_id()));
}

// Tests that if a report has both removed and hidden forms, the form removal
// metrics only record whether the removals triggered a submission detection.
TEST_F(AutofillXHRSubmissionDetectionTest,
       FormRemovalMetricsIgnoreHiddenFormsInMixedReport) {
  base::test::ScopedFeatureList feature_list(
      kAutofillSubmissionDetectionHiddenFormsIos);
  auto* autofill_driver = main_frame_driver();
  ASSERT_TRUE(autofill_driver);
  const FormData form_data1 = CreateFormWithField(
      *autofill_driver, FormRendererId(1), FieldRendererId(2));
  const FormData form_data2 = CreateFormWithField(
      *autofill_driver, FormRendererId(3), FieldRendererId(4));

  // Simulate the user typing in the first form.
  autofill_driver->TextFieldValueChanged(
      form_data1, form_data1.fields()[0].global_id(), base::TimeTicks::Now());

  // Simulate the removal of the second form while the first form becomes
  // hidden.
  autofill_driver->FormsRemoved(/*removed_forms=*/{form_data2.renderer_id()},
                                /*removed_unowned_fields=*/{},
                                /*hidden_forms=*/{form_data1.renderer_id()},
                                /*hidden_unowned_fields=*/{});

  // Validate that the hidden form was detected as submitted, while the removal
  // is recorded as not triggering a submission detection.
  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutVersion(*autofill_manager.submitted_form()),
              FormDataEq(form_data1));
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kAutofillSubmissionDetectionSourceHistogram,
      /*sample=*/mojom::SubmissionSource::XHR_SUCCEEDED,
      /*expected_bucket_count=*/1);
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kFormSubmissionAfterFormRemovalHistogram, /*sample=*/false,
      /*expected_bucket_count=*/1);
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kFormRemovalRemovedUnownedFieldsHistogram, /*sample=*/0,
      /*expected_bucket_count=*/1);
}

// Test fixture for refreshing the last interacted form with the forms of a
// form scan, which are reported to `FormsSeen()`.
class AutofillXHRSubmissionDetectionFormSnapshotTest
    : public AutofillXHRSubmissionDetectionTest {
 public:
  void SetUp() override {
    AutofillXHRSubmissionDetectionTest::SetUp();
    ASSERT_TRUE(main_frame_driver());
    form_data_.set_renderer_id(FormRendererId(1));
    form_data_.set_host_frame(main_frame_driver()->GetFrameToken());
    typed_field_ = MakeField(form_data_, FieldRendererId(2), u"typed");
    added_field_ = MakeField(form_data_, FieldRendererId(3), u"added");
    form_data_.set_fields({typed_field_});
  }

  void TearDown() override {
    // `FormsSeen()` and `TextFieldValueChanged()` parse forms on the thread
    // pool, which reads features, so finish the parsing before `feature_list_`
    // is destroyed.
    base::ThreadPoolInstance::Get()->FlushForTesting();
    AutofillXHRSubmissionDetectionTest::TearDown();
  }

 protected:
  // Simulates the user typing in `typed_field_`.
  void TypeInForm() {
    main_frame_driver()->TextFieldValueChanged(
        form_data_, typed_field_.global_id(), base::TimeTicks::Now());
  }

  // Returns `form_data_` after the page added a field and set its value.
  FormData FormWithAddedField() const {
    FormData form = form_data_;
    form.set_fields({typed_field_, added_field_});
    return form;
  }

  // Returns another form of the frame of `form_data_`.
  FormData OtherForm() const {
    FormData form;
    form.set_renderer_id(FormRendererId(4));
    form.set_host_frame(form_data_.host_frame());
    form.set_fields({MakeField(form, FieldRendererId(5), u"other")});
    return form;
  }

  // Returns a <select> field of `form_data_` with the option that the user
  // picked.
  FormFieldData PickedSelectField() const {
    FormFieldData field = MakeField(form_data_, FieldRendererId(4), u"picked");
    field.set_form_control_type(FormControlType::kSelectOne);
    // Like extracted <select> fields, so that the form is valid.
    field.set_max_length(0);
    return field;
  }

  // Simulates the page removing `form_data_`.
  void RemoveForm() {
    main_frame_driver()->FormsRemoved(
        /*removed_forms=*/{form_data_.renderer_id()},
        /*removed_unowned_fields=*/{});
  }

  base::test::ScopedFeatureList feature_list_{
      kAutofillSubmissionDetectionFormSnapshotIos};
  FormData form_data_;
  FormFieldData typed_field_;
  FormFieldData added_field_;
};

// Tests that the submitted form has the fields that the page added after the
// last interaction.
TEST_F(AutofillXHRSubmissionDetectionFormSnapshotTest,
       SubmittedFormHasFieldsAddedAfterLastInteraction) {
  TypeInForm();

  // Simulate a form scan after the page added a field.
  main_frame_driver()->FormsSeen({FormWithAddedField()}, /*removed_forms=*/{});

  RemoveForm();

  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutVersion(*autofill_manager.submitted_form()),
              FormDataEq(FormWithAddedField()));
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(Property(&FormFieldData::value, u"typed"),
                          Property(&FormFieldData::value, u"added")));
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kAutofillSubmissionDetectionSourceHistogram,
      /*sample=*/mojom::SubmissionSource::XHR_SUCCEEDED,
      /*expected_bucket_count=*/1);
}

// Tests that a form scan with several forms refreshes the last interacted form
// with the form that has the same ID, even if it isn't the first form.
TEST_F(AutofillXHRSubmissionDetectionFormSnapshotTest,
       SubmittedFormHasFieldsAddedAfterLastInteractionInMultiFormScan) {
  TypeInForm();

  // Simulate a form scan that has another form before the form that the page
  // added a field to.
  FormData form_with_added_field = FormWithAddedField();
  main_frame_driver()->FormsSeen({OtherForm(), form_with_added_field},
                                 /*removed_forms=*/{});

  RemoveForm();

  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutVersion(*autofill_manager.submitted_form()),
              FormDataEq(form_with_added_field));
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(Property(&FormFieldData::value, u"typed"),
                          Property(&FormFieldData::value, u"added")));
}

// Tests that the submitted form has the fields that the page added after
// Autofill filled the form.
TEST_F(AutofillXHRSubmissionDetectionFormSnapshotTest,
       SubmittedFormHasFieldsAddedAfterFill) {
  main_frame_driver()->DidAutofillForm(form_data_);

  // Simulate a form scan after the page added a field.
  FormData form_with_added_field = FormWithAddedField();
  main_frame_driver()->FormsSeen({form_with_added_field}, /*removed_forms=*/{});

  RemoveForm();

  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutVersion(*autofill_manager.submitted_form()),
              FormDataEq(form_with_added_field));
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(Property(&FormFieldData::value, u"typed"),
                          Property(&FormFieldData::value, u"added")));
}

// Tests that the submitted form has the fields that the page added after the
// user picked an option in a <select> field.
TEST_F(AutofillXHRSubmissionDetectionFormSnapshotTest,
       SubmittedFormHasFieldsAddedAfterSelectionChange) {
  FormFieldData select_field = PickedSelectField();
  FormData form = form_data_;
  form.set_fields({select_field});
  main_frame_driver()->SelectControlSelectionChanged(form,
                                                     select_field.global_id());

  // Simulate a form scan after the page added a field.
  FormData scanned_form = form;
  scanned_form.set_fields({select_field, added_field_});
  main_frame_driver()->FormsSeen({scanned_form}, /*removed_forms=*/{});

  RemoveForm();

  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutVersion(*autofill_manager.submitted_form()),
              FormDataEq(scanned_form));
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(Property(&FormFieldData::value, u"picked"),
                          Property(&FormFieldData::value, u"added")));
}

// Tests that the submitted form keeps the value that the user typed, even if
// the form scan has an outdated value.
TEST_F(AutofillXHRSubmissionDetectionFormSnapshotTest,
       SubmittedFormKeepsValueThatUserTyped) {
  TypeInForm();
  FieldDataManagerFactoryIOS::FromWebFrame(main_frame())
      ->UpdateFieldDataMap(typed_field_.renderer_id(), u"typed",
                           FieldPropertiesFlags::kUserTyped);

  // Simulate a form scan after the page added a field, with an outdated value
  // in the field that the user typed in.
  FormData scanned_form = FormWithAddedField();
  test_api(scanned_form).field(0).set_value(u"outdated");
  main_frame_driver()->FormsSeen({scanned_form}, /*removed_forms=*/{});

  RemoveForm();

  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutValues(WithoutVersion(*autofill_manager.submitted_form())),
              FormDataEq(WithoutValues(scanned_form)));
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(AllOf(Property(&FormFieldData::value, u"typed"),
                                Property(&FormFieldData::properties_mask,
                                         FieldPropertiesFlags::kUserTyped)),
                          Property(&FormFieldData::value, u"added")));
}

// Tests that a form scan of another form keeps the last interacted form, and
// doesn't make the other form the last interacted form.
TEST_F(AutofillXHRSubmissionDetectionFormSnapshotTest,
       ScanOfOtherFormKeepsLastInteractedForm) {
  TypeInForm();

  // Simulate a form scan that only has another form.
  FormData other_form = OtherForm();
  main_frame_driver()->FormsSeen({other_form}, /*removed_forms=*/{});

  // Removing the other form doesn't detect a submission.
  main_frame_driver()->FormsRemoved(
      /*removed_forms=*/{other_form.renderer_id()},
      /*removed_unowned_fields=*/{});
  auto& autofill_manager = main_frame_manager();
  EXPECT_FALSE(autofill_manager.submitted_form());

  RemoveForm();

  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutVersion(*autofill_manager.submitted_form()),
              FormDataEq(form_data_));
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(Property(&FormFieldData::value, u"typed")));
}

// Tests that a form scan keeps the last interacted form if the scanned form is
// invalid, because `AutofillManager` drops invalid forms on submission.
TEST_F(AutofillXHRSubmissionDetectionFormSnapshotTest,
       ScanOfInvalidFormKeepsLastInteractedForm) {
  TypeInForm();

  // Simulate a form scan after the page added a <select> with more options
  // than `AutofillManager` accepts.
  FormData invalid_form = FormWithAddedField();
  FormFieldData& select_field = test_api(invalid_form).field(1);
  select_field.set_form_control_type(FormControlType::kSelectOne);
  // Like extracted <select> fields, so that only the options are invalid.
  select_field.set_max_length(0);
  select_field.set_options(std::vector<SelectOption>(kMaxListSize + 1));
  main_frame_driver()->FormsSeen({invalid_form}, /*removed_forms=*/{});

  RemoveForm();

  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutVersion(*autofill_manager.submitted_form()),
              FormDataEq(form_data_));
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(Property(&FormFieldData::value, u"typed")));
}

// Tests that a form scan keeps the last interacted form if the scanned form has
// the same fields, e.g. after a script changed the value of a field, so that
// only the clients whose snapshot gains or loses fields join the experiment.
TEST_F(AutofillXHRSubmissionDetectionFormSnapshotTest,
       ScanWithSameFieldsKeepsLastInteractedForm) {
  FormData form = FormWithAddedField();
  main_frame_driver()->TextFieldValueChanged(form, typed_field_.global_id(),
                                             base::TimeTicks::Now());

  // Simulate a form scan after a script changed the value of a field.
  FormData scanned_form = form;
  test_api(scanned_form).field(1).set_value(u"set_by_script");
  main_frame_driver()->FormsSeen({scanned_form}, /*removed_forms=*/{});

  RemoveForm();

  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutVersion(*autofill_manager.submitted_form()),
              FormDataEq(form));
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(Property(&FormFieldData::value, u"typed"),
                          Property(&FormFieldData::value, u"added")));
}

// Tests that the submitted form keeps the option that the user picked if a form
// scan has the <select> field empty, e.g. because the page reset the form,
// since `FieldDataManager` doesn't have the options that the user picked.
TEST_F(AutofillXHRSubmissionDetectionFormSnapshotTest,
       SubmittedFormKeepsPickedOptionThatScanHasEmpty) {
  FormFieldData select_field = PickedSelectField();
  FormData form = form_data_;
  form.set_fields({select_field});
  main_frame_driver()->SelectControlSelectionChanged(form,
                                                     select_field.global_id());

  // Simulate a form scan after the page reset the form and added a field.
  FormFieldData reset_select_field = select_field;
  reset_select_field.set_value(u"");
  FormData scanned_form = form;
  scanned_form.set_fields({reset_select_field, added_field_});
  main_frame_driver()->FormsSeen({scanned_form}, /*removed_forms=*/{});

  RemoveForm();

  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(Property(&FormFieldData::value, u"picked"),
                          Property(&FormFieldData::value, u"added")));
}

// Tests that a form scan doesn't set the last interacted form.
TEST_F(AutofillXHRSubmissionDetectionFormSnapshotTest,
       ScanDoesNotSetLastInteractedForm) {
  main_frame_driver()->FormsSeen({FormWithAddedField()}, /*removed_forms=*/{});

  RemoveForm();

  EXPECT_FALSE(main_frame_manager().submitted_form());
  histogram_tester_->ExpectTotalCount(
      /*name=*/kAutofillSubmissionDetectionSourceHistogram,
      /*expected_count=*/0);
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kFormSubmissionAfterFormRemovalHistogram, /*sample=*/false,
      /*expected_bucket_count=*/1);
}

// Tests that a form scan doesn't set the last interacted form again after a
// submission cleared it.
TEST_F(AutofillXHRSubmissionDetectionFormSnapshotTest,
       ScanAfterSubmissionDoesNotRestoreLastInteractedForm) {
  TypeInForm();
  RemoveForm();

  // Simulate a form scan after the page added the form back.
  main_frame_driver()->FormsSeen({FormWithAddedField()}, /*removed_forms=*/{});
  RemoveForm();

  // Only the first removal detects a submission.
  histogram_tester_->ExpectUniqueSample(
      /*name=*/kAutofillSubmissionDetectionSourceHistogram,
      /*sample=*/mojom::SubmissionSource::XHR_SUCCEEDED,
      /*expected_bucket_count=*/1);
  histogram_tester_->ExpectBucketCount(
      /*name=*/kFormSubmissionAfterFormRemovalHistogram, /*sample=*/false,
      /*expected_count=*/1);
}

// Tests that a form scan keeps the last interacted form if
// `kAutofillSubmissionDetectionFormSnapshotIos` is disabled.
TEST_F(AutofillXHRSubmissionDetectionFormSnapshotTest,
       ScanKeepsLastInteractedFormIfFeatureDisabled) {
  feature_list_.Reset();
  feature_list_.InitAndDisableFeature(
      kAutofillSubmissionDetectionFormSnapshotIos);
  TypeInForm();
  main_frame_driver()->FormsSeen({FormWithAddedField()}, /*removed_forms=*/{});

  RemoveForm();

  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutVersion(*autofill_manager.submitted_form()),
              FormDataEq(form_data_));
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(Property(&FormFieldData::value, u"typed")));
}

// Tests that the submitted formless form has the formless fields that the page
// added after the last interaction.
TEST_F(AutofillXHRSubmissionDetectionFormSnapshotTest,
       SubmittedFormlessFormHasFieldsAddedAfterLastInteraction) {
  FormData formless_form;
  formless_form.set_host_frame(main_frame_driver()->GetFrameToken());
  // Explicitly setting "formless form" renderer id for clarity.
  formless_form.set_renderer_id(FormRendererId(0));
  FormFieldData typed_field =
      MakeField(formless_form, FieldRendererId(6), u"typed");
  formless_form.set_fields({typed_field});
  main_frame_driver()->TextFieldValueChanged(
      formless_form, typed_field.global_id(), base::TimeTicks::Now());

  // Simulate a form scan after the page added a formless field.
  FormData scanned_form = formless_form;
  scanned_form.set_fields(
      {typed_field, MakeField(formless_form, FieldRendererId(7), u"added")});
  main_frame_driver()->FormsSeen({scanned_form}, /*removed_forms=*/{});

  // Removing the formless field that the user typed in still detects a
  // submission.
  main_frame_driver()->FormsRemoved(
      /*removed_forms=*/{},
      /*removed_unowned_fields=*/{typed_field.renderer_id()});

  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutVersion(*autofill_manager.submitted_form()),
              FormDataEq(scanned_form));
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(Property(&FormFieldData::value, u"typed"),
                          Property(&FormFieldData::value, u"added")));
}

// Tests that a form scan without the last interacted formless field keeps the
// last interacted form, so that the removal of that field submits the value
// that the user typed in it.
TEST_F(AutofillXHRSubmissionDetectionFormSnapshotTest,
       ScanWithoutTypedFormlessFieldKeepsLastInteractedForm) {
  FormData formless_form;
  formless_form.set_host_frame(main_frame_driver()->GetFrameToken());
  // Explicitly setting "formless form" renderer id for clarity.
  formless_form.set_renderer_id(FormRendererId(0));
  FormFieldData typed_field =
      MakeField(formless_form, FieldRendererId(6), u"typed");
  FormFieldData other_field =
      MakeField(formless_form, FieldRendererId(7), u"other");
  formless_form.set_fields({typed_field, other_field});
  main_frame_driver()->TextFieldValueChanged(
      formless_form, typed_field.global_id(), base::TimeTicks::Now());

  // Simulate a form scan after the page removed the typed field and added
  // another formless field, but before the removal is reported.
  FormData scanned_form = formless_form;
  scanned_form.set_fields(
      {other_field, MakeField(formless_form, FieldRendererId(8), u"added")});
  main_frame_driver()->FormsSeen({scanned_form}, /*removed_forms=*/{});

  // Simulate the late report of the removal of the typed field.
  main_frame_driver()->FormsRemoved(
      /*removed_forms=*/{},
      /*removed_unowned_fields=*/{typed_field.renderer_id()});

  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutVersion(*autofill_manager.submitted_form()),
              FormDataEq(formless_form));
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(Property(&FormFieldData::value, u"typed"),
                          Property(&FormFieldData::value, u"other")));
}

// Tests that a form scan keeps the last interacted form if the scanned form
// lacks a field that the user typed in, e.g. because the page replaced a step
// of a multi-step form, so that the submission keeps the typed value.
TEST_F(AutofillXHRSubmissionDetectionFormSnapshotTest,
       ScanWithoutTypedFieldKeepsLastInteractedForm) {
  TypeInForm();
  FieldDataManagerFactoryIOS::FromWebFrame(main_frame())
      ->UpdateFieldDataMap(typed_field_.renderer_id(), u"typed",
                           FieldPropertiesFlags::kUserTyped);

  // Simulate a form scan after the page replaced the typed field with another
  // field.
  FormData scanned_form = form_data_;
  scanned_form.set_fields({added_field_});
  main_frame_driver()->FormsSeen({scanned_form}, /*removed_forms=*/{});

  RemoveForm();

  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutValues(WithoutVersion(*autofill_manager.submitted_form())),
              FormDataEq(WithoutValues(form_data_)));
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(Property(&FormFieldData::value, u"typed")));
}

// Tests that a form scan keeps the last interacted formless form if the scanned
// form lacks a formless field that the user typed in before the last interacted
// formless field, so that the submission keeps the values of both fields.
TEST_F(AutofillXHRSubmissionDetectionFormSnapshotTest,
       ScanWithoutEarlierTypedFormlessFieldKeepsLastInteractedForm) {
  FormData formless_form;
  formless_form.set_host_frame(main_frame_driver()->GetFrameToken());
  // Explicitly setting "formless form" renderer id for clarity.
  formless_form.set_renderer_id(FormRendererId(0));
  FormFieldData first_typed_field =
      MakeField(formless_form, FieldRendererId(6), u"first");
  FormFieldData last_typed_field =
      MakeField(formless_form, FieldRendererId(7), u"last");
  formless_form.set_fields({first_typed_field, last_typed_field});
  FieldDataManager* field_data_manager =
      FieldDataManagerFactoryIOS::FromWebFrame(main_frame());
  field_data_manager->UpdateFieldDataMap(first_typed_field.renderer_id(),
                                         u"first",
                                         FieldPropertiesFlags::kUserTyped);
  field_data_manager->UpdateFieldDataMap(last_typed_field.renderer_id(),
                                         u"last",
                                         FieldPropertiesFlags::kUserTyped);
  main_frame_driver()->TextFieldValueChanged(
      formless_form, last_typed_field.global_id(), base::TimeTicks::Now());

  // Simulate a form scan after the page removed the first typed field and
  // added another formless field.
  FormData scanned_form = formless_form;
  scanned_form.set_fields(
      {last_typed_field,
       MakeField(formless_form, FieldRendererId(8), u"added")});
  main_frame_driver()->FormsSeen({scanned_form}, /*removed_forms=*/{});

  main_frame_driver()->FormsRemoved(
      /*removed_forms=*/{},
      /*removed_unowned_fields=*/{last_typed_field.renderer_id()});

  auto& autofill_manager = main_frame_manager();
  ASSERT_TRUE(autofill_manager.submitted_form());
  EXPECT_THAT(WithoutValues(WithoutVersion(*autofill_manager.submitted_form())),
              FormDataEq(WithoutValues(formless_form)));
  EXPECT_THAT(autofill_manager.submitted_form()->fields(),
              ElementsAre(Property(&FormFieldData::value, u"first"),
                          Property(&FormFieldData::value, u"last")));
}

}  // namespace autofill
