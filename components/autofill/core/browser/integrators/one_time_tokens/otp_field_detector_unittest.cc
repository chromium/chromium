// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/integrators/one_time_tokens/otp_field_detector.h"

#include <memory>
#include <optional>

#include "base/callback_list.h"
#include "base/notreached.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/mock_callback.h"
#include "base/test/task_environment.h"
#include "components/autofill/core/browser/autofill_type.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_driver_test_api.h"
#include "components/autofill/core/browser/foundations/autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/foundations/test_autofill_driver.h"
#include "components/autofill/core/browser/foundations/test_browser_autofill_manager.h"
#include "components/autofill/core/browser/foundations/with_test_autofill_client_driver_manager.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/form_field_data.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace autofill {

using ::autofill::test::MakeFormGlobalId;
using ::testing::InSequence;
using ::testing::IsEmpty;
using ::testing::MockFunction;

namespace {

class TestOtpFieldDetector : public OtpFieldDetector {
 public:
  // Passing no autofill client disables subscription to
  // AutofillManager::Observer events.
  TestOtpFieldDetector() : OtpFieldDetector(nullptr) {}
  ~TestOtpFieldDetector() override = default;
  using OtpFieldDetector::AddFormAndNotifyIfNecessary;
  using OtpFieldDetector::OtpFieldDetector;
  using OtpFieldDetector::RemoveFormAndNotifyIfNecessary;
};

}  // namespace

// These are tests for the basic callback mechanisms, mocking the integration
// AutofillManager::Observer aspects.
class OtpFieldDetectorTest : public testing::Test {
 public:
  OtpFieldDetectorTest() = default;

 private:
  test::AutofillUnitTestEnvironment autofill_test_environment_;
};

// Verifies that the OtpFieldsDetectedCallback is called during the transition
// from 0 OTP forms to >0 OTP forms.
TEST_F(OtpFieldDetectorTest, TestCallbacks) {
  int detected_call_counter = 0;
  auto detected_callback = base::BindLambdaForTesting(
      [&detected_call_counter]() { detected_call_counter++; });
  int submitted_call_counter = 0;
  auto submitted_callback = base::BindLambdaForTesting(
      [&submitted_call_counter]() { submitted_call_counter++; });

  TestOtpFieldDetector detector;
  base::CallbackListSubscription detected_subscription =
      detector.RegisterOtpFieldsDetectedCallback(detected_callback);
  base::CallbackListSubscription submitted_subscription =
      detector.RegisterOtpFieldsSubmittedCallback(submitted_callback);

  FormGlobalId form1 = MakeFormGlobalId();
  FormGlobalId form2 = MakeFormGlobalId();

  EXPECT_EQ(detected_call_counter, 0);
  EXPECT_EQ(submitted_call_counter, 0);

  // [0 -> 1 OTP forms]: The first time an OTP form generates a callback.
  detector.AddFormAndNotifyIfNecessary(form1);
  EXPECT_EQ(detected_call_counter, 1);
  EXPECT_EQ(submitted_call_counter, 0);

  // [1 -> 1 OTP forms]: If the form is seen a second time, that does not
  // trigger a callback.
  detector.AddFormAndNotifyIfNecessary(form1);
  EXPECT_EQ(detected_call_counter, 1);
  EXPECT_EQ(submitted_call_counter, 0);

  // [1 -> 2 OTP forms]: If a another form with OTPs is observed, that does not
  // trigger a callback
  detector.AddFormAndNotifyIfNecessary(form2);
  EXPECT_EQ(detected_call_counter, 1);
  EXPECT_EQ(submitted_call_counter, 0);

  // [2 -> 1 OTP forms]: If only one of two forms is removed, that does not
  // trigger a submitted-callback.
  detector.RemoveFormAndNotifyIfNecessary(form1);
  EXPECT_EQ(detected_call_counter, 1);
  EXPECT_EQ(submitted_call_counter, 0);

  // [1 -> 0 OTP forms]: If the last OTP form is removed, that triggers a
  // a submitted-callback.
  detector.RemoveFormAndNotifyIfNecessary(form2);
  EXPECT_EQ(detected_call_counter, 1);
  EXPECT_EQ(submitted_call_counter, 1);

  // [0 -> 1 OTP forms]: Adding an OTP form back triggers a callback again.
  detector.AddFormAndNotifyIfNecessary(form2);
  EXPECT_EQ(detected_call_counter, 2);
  EXPECT_EQ(submitted_call_counter, 1);
}

// Verifies the correct answers of `IsOtpFieldPresent`.
TEST_F(OtpFieldDetectorTest, IsOtpFieldPresent) {
  TestOtpFieldDetector detector;
  FormGlobalId form = MakeFormGlobalId();

  // 0 OTP fields are present.

  EXPECT_FALSE(detector.IsOtpFieldPresent());

  detector.AddFormAndNotifyIfNecessary(form);
  // Now 1 OTP field is present.

  EXPECT_TRUE(detector.IsOtpFieldPresent());

  detector.RemoveFormAndNotifyIfNecessary(form);
  // Now 0 OTP fields are present.

  EXPECT_FALSE(detector.IsOtpFieldPresent());
}

// Tests that the AutofillManager::Observer notifications work as expected.
class OtpFieldDetectorAutofillManagerObserverTest
    : public testing::Test,
      public WithTestAutofillClientDriverManager<> {
 public:
  OtpFieldDetectorAutofillManagerObserverTest() = default;
  ~OtpFieldDetectorAutofillManagerObserverTest() override = default;

  void SetUp() override {
    InitAutofillClient();
    CreateAndActivateAutofillDriver();
    autofill_manager_observation_.Observe(&autofill_manager());
  }

  void TearDown() override {
    autofill_manager_observation_.Reset();
    DestroyAutofillClient();
  }

  void SimulateNavigation() {
    otp_field_detector_.OnAutofillManagerStateChanged(
        autofill_manager(), AutofillDriver::LifecycleState::kActive,
        AutofillDriver::LifecycleState::kPendingDeletion);
  }

  FormData CreateSimpleOtp(
      bool is_focusable = true,
      const GURL& url = GURL("https://www.foo.com"),
      std::optional<url::Origin> main_frame_origin = std::nullopt,
      FormControlType form_control_type = FormControlType::kInputText) {
    FormData form;
    form.set_url(url);
    form.set_main_frame_origin(
        main_frame_origin.value_or(url::Origin::Create(url)));
    form.set_renderer_id(test::MakeFormRendererId());
    FormFieldData field = {test::CreateTestFormField(
        "some_label", "some_name", "some_value", form_control_type)};
    field.set_origin(url::Origin::Create(url));
    field.set_is_focusable(is_focusable);
    form.set_fields({field});
    return form;
  }

  void AddOtpToThePage(const FormData& form, size_t driver_index = 0) {
    TestBrowserAutofillManager& manager = autofill_manager(driver_index);
    manager.AddSeenForm(form,
                        /*field_types=*/std::vector<FieldType>{ONE_TIME_CODE});

    // Notify observers manually as this would typically happen during parsing
    // but the step is skipped when using the Test APIs.
    manager.NotifyObservers(
        &TestBrowserAutofillManager::Observer::OnFieldTypesDetermined,
        form.global_id(),
        TestBrowserAutofillManager::Observer::FieldTypeSource::
            kHeuristicsOrAutocomplete,
        /*small_forms_were_parsed=*/false);
  }

  void RemoveOtpFromThePage(FormData form) {
    autofill_manager().OnFormsSeen(/*updated_forms=*/{},
                                   /*removed_forms=*/{form.global_id()},
                                   AutofillManagerTestApi::pass_key());
  }

  void SimulateSubmission(FormData form) {
    autofill_manager().OnFormSubmitted(form,
                                       mojom::SubmissionSource::XHR_SUCCEEDED,
                                       AutofillManagerTestApi::pass_key());
  }

  OtpFieldDetector& otp_field_detector() { return otp_field_detector_; }

 private:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  test::AutofillUnitTestEnvironment autofill_environment_;
  // Passing no autofill client disables subscription to
  // AutofillManager::Observer events.
  OtpFieldDetector otp_field_detector_{nullptr};
  // Instead of relying on the ScopedAutofillManagersObservation
  // in OtpFieldDetector, these tests use the following ScopedObservation.
  base::ScopedObservation<AutofillManager, AutofillManager::Observer>
      autofill_manager_observation_{&otp_field_detector_};
};

// Verify that `IsOtpFieldPresent` works as expected.
TEST_F(OtpFieldDetectorAutofillManagerObserverTest, IsOtpFieldPresent) {
  EXPECT_FALSE(otp_field_detector().IsOtpFieldPresent());

  FormData form = CreateSimpleOtp();
  AddOtpToThePage(form);

  EXPECT_TRUE(otp_field_detector().IsOtpFieldPresent());

  RemoveOtpFromThePage(form);

  EXPECT_FALSE(otp_field_detector().IsOtpFieldPresent());
}

// Verify that OTP fields in embedded frame trees (e.g. fenced frames) do not
// register as present.
TEST_F(OtpFieldDetectorAutofillManagerObserverTest,
       IsOtpFieldPresent_EmbeddedFrameTreeIgnored) {
  // An embedded frame tree exists alongside the primary main frame.
  CreateAndActivateAutofillDriver({.is_embedded = true});
  base::ScopedObservation<AutofillManager, AutofillManager::Observer>
      embedded_manager_observation{&otp_field_detector()};
  embedded_manager_observation.Observe(&autofill_manager(1));
  EXPECT_FALSE(otp_field_detector().IsOtpFieldPresent());

  FormData form = CreateSimpleOtp();
  form.set_host_frame(autofill_driver(1).GetFrameToken());
  AddOtpToThePage(form, /*driver_index=*/1);

  EXPECT_FALSE(otp_field_detector().IsOtpFieldPresent());
}

class OtpFieldDetectorNonActiveStateTest
    : public OtpFieldDetectorAutofillManagerObserverTest,
      public testing::WithParamInterface<AutofillDriver::LifecycleState> {
 public:
  void SetUp() override {
    OtpFieldDetectorAutofillManagerObserverTest::SetUp();
    autofill_client().GetAutofillDriverFactory().RequirePrimaryMainFrame(false);
  }

  void TearDown() override {
    if (GetParam() != AutofillDriver::LifecycleState::kInactive) {
      // `DestroyAutofillClient()` transitions every driver to
      // `kPendingDeletion`, which is only valid from `kActive` or `kInactive`.
      test_api(autofill_driver())
          .SetLifecycleState(AutofillDriver::LifecycleState::kActive);
    }
    OtpFieldDetectorAutofillManagerObserverTest::TearDown();
  }
};

// Verify that OTP fields in non-active frames (inactive, pending reset, or
// pending deletion) do not register as present or invoke detection callbacks.
TEST_P(OtpFieldDetectorNonActiveStateTest,
       IsOtpFieldPresent_NonActiveFrameIgnored) {
  if (GetParam() == AutofillDriver::LifecycleState::kInactive) {
    DeactivateAutofillDriver(autofill_driver());
  } else {
    test_api(autofill_driver()).SetLifecycleState(GetParam());
  }

  base::MockRepeatingCallback<void()> otp_detected_callback;
  base::CallbackListSubscription subscription =
      otp_field_detector().RegisterOtpFieldsDetectedCallback(
          otp_detected_callback.Get());
  EXPECT_CALL(otp_detected_callback, Run()).Times(0);

  AddOtpToThePage(CreateSimpleOtp());
  EXPECT_FALSE(otp_field_detector().IsOtpFieldPresent());
}

INSTANTIATE_TEST_SUITE_P(
    ,
    OtpFieldDetectorNonActiveStateTest,
    testing::Values(AutofillDriver::LifecycleState::kInactive,
                    AutofillDriver::LifecycleState::kPendingReset,
                    AutofillDriver::LifecycleState::kPendingDeletion),
    [](const testing::TestParamInfo<AutofillDriver::LifecycleState>& info) {
      switch (info.param) {
        case AutofillDriver::LifecycleState::kInactive:
          return "Inactive";
        case AutofillDriver::LifecycleState::kPendingReset:
          return "PendingReset";
        case AutofillDriver::LifecycleState::kPendingDeletion:
          return "PendingDeletion";
        case AutofillDriver::LifecycleState::kActive:
          NOTREACHED();
      }
    });

// Verify that entering BFCache clears OTP presence, late field-type updates on
// the inactive BFCached manager are ignored, and restoring the frame from
// BFCache restores OTP presence from its cached forms.
TEST_F(OtpFieldDetectorAutofillManagerObserverTest,
       BackForwardCacheLifecycle_IgnoresLateParseAndRestoresOnReactivation) {
  int detected_count = 0;
  base::CallbackListSubscription detected_sub =
      otp_field_detector().RegisterOtpFieldsDetectedCallback(
          base::BindLambdaForTesting([&]() { ++detected_count; }));
  int submitted_count = 0;
  base::CallbackListSubscription submitted_sub =
      otp_field_detector().RegisterOtpFieldsSubmittedCallback(
          base::BindLambdaForTesting([&]() { ++submitted_count; }));

  FormData initial_form = test::CreateFormDataForFrame(
      CreateSimpleOtp(), autofill_driver().GetFrameToken());
  AddOtpToThePage(initial_form);
  EXPECT_TRUE(otp_field_detector().IsOtpFieldPresent());
  EXPECT_EQ(detected_count, 1);
  EXPECT_EQ(submitted_count, 0);

  // Transition to inactive (BFCache): OTP presence is cleared.
  autofill_client().GetAutofillDriverFactory().RequirePrimaryMainFrame(false);
  DeactivateAutofillDriver(autofill_driver());
  EXPECT_FALSE(otp_field_detector().IsOtpFieldPresent());
  EXPECT_EQ(detected_count, 1);
  EXPECT_EQ(submitted_count, 1);

  // A late form parse while inactive (e.g. from `pagehide` or an in-flight
  // heuristic parse) must not mark an OTP field as present.
  FormData late_form = test::CreateFormDataForFrame(
      CreateSimpleOtp(), autofill_driver().GetFrameToken());
  AddOtpToThePage(late_form);
  EXPECT_FALSE(otp_field_detector().IsOtpFieldPresent());
  EXPECT_EQ(detected_count, 1);
  EXPECT_EQ(submitted_count, 1);

  // Restoring the frame from BFCache restores OTP presence from cached forms.
  ActivateAutofillDriver(autofill_driver());
  EXPECT_TRUE(otp_field_detector().IsOtpFieldPresent());
  EXPECT_EQ(detected_count, 2);
  EXPECT_EQ(submitted_count, 1);
}

// Verify that if a cached OTP form is reclassified as a non-OTP form while the
// frame is inactive, restoring the frame from BFCache does not restore OTP
// presence.
TEST_F(OtpFieldDetectorAutofillManagerObserverTest,
       BackForwardCacheLifecycle_FormReclassifiedWhileInactive) {
  FormData form = test::CreateFormDataForFrame(
      CreateSimpleOtp(), autofill_driver().GetFrameToken());
  AddOtpToThePage(form);
  ASSERT_TRUE(otp_field_detector().IsOtpFieldPresent());

  autofill_client().GetAutofillDriverFactory().RequirePrimaryMainFrame(false);
  DeactivateAutofillDriver(autofill_driver());
  ASSERT_FALSE(otp_field_detector().IsOtpFieldPresent());

  // Reclassify the cached form as non-OTP while inactive.
  autofill_manager().AddSeenForm(
      form, /*field_types=*/std::vector<FieldType>{NAME_FIRST});
  autofill_manager().NotifyObservers(
      &TestBrowserAutofillManager::Observer::OnFieldTypesDetermined,
      form.global_id(),
      TestBrowserAutofillManager::Observer::FieldTypeSource::kAutofillServer,
      /*small_forms_were_parsed=*/false);
  EXPECT_FALSE(otp_field_detector().IsOtpFieldPresent());

  // Reactivation must respect the updated classification.
  ActivateAutofillDriver(autofill_driver());
  EXPECT_FALSE(otp_field_detector().IsOtpFieldPresent());
}

// Verify that activating an embedded frame tree (e.g. fenced frame) with
// cached OTP forms does not mark OTP fields as present.
TEST_F(OtpFieldDetectorAutofillManagerObserverTest,
       StateChange_EmbeddedFrameActivationIgnored) {
  CreateAutofillDriver({.is_embedded = true});
  base::ScopedObservation<AutofillManager, AutofillManager::Observer>
      embedded_manager_observation{&otp_field_detector()};
  embedded_manager_observation.Observe(&autofill_manager(1));

  FormData form = CreateSimpleOtp();
  form.set_host_frame(autofill_driver(1).GetFrameToken());
  AddOtpToThePage(form, /*driver_index=*/1);
  ASSERT_FALSE(otp_field_detector().IsOtpFieldPresent());

  ActivateAutofillDriver(autofill_driver(1));
  EXPECT_FALSE(otp_field_detector().IsOtpFieldPresent());
}

// Verify that when a form has already been erased from `AutofillManager`'s form
// cache before `OnAutofillManagerStateChanged` transitions away from `kActive`,
// any tracked form matching the driver's frame token is still removed.
TEST_F(OtpFieldDetectorAutofillManagerObserverTest,
       StateChangeClearsUncachedFormForFrameToken) {
  CreateAndActivateAutofillDriver({.parent = &autofill_driver(0)});
  base::ScopedObservation<AutofillManager, AutofillManager::Observer>
      child_manager_observation{&otp_field_detector()};
  child_manager_observation.Observe(&autofill_manager(1));

  FormData parent_form = test::CreateFormDataForFrame(
      CreateSimpleOtp(), autofill_driver(0).GetFrameToken());
  AddOtpToThePage(parent_form, /*driver_index=*/0);
  FormData child_form = test::CreateFormDataForFrame(
      CreateSimpleOtp(), autofill_driver(1).GetFrameToken());
  AddOtpToThePage(child_form, /*driver_index=*/1);
  ASSERT_TRUE(otp_field_detector().IsOtpFieldPresent());

  base::MockRepeatingCallback<void()> otp_submitted_callback;
  base::CallbackListSubscription subscription =
      otp_field_detector().RegisterOtpFieldsSubmittedCallback(
          otp_submitted_callback.Get());

  // Simulate synchronous cache erasure (as in `AutofillManager::OnFormsSeen`)
  // before `OnAfterFormsSeen` runs, followed by child frame deactivation.
  // Because the parent frame still holds an OTP form, the callback must not
  // run yet.
  EXPECT_CALL(otp_submitted_callback, Run()).Times(0);
  test_api(autofill_manager(1)).ClearFormStructures();
  DeactivateAutofillDriver(autofill_driver(1));
  EXPECT_TRUE(otp_field_detector().IsOtpFieldPresent());
  testing::Mock::VerifyAndClearExpectations(&otp_submitted_callback);

  // Clearing and deactivating the parent frame removes the remaining uncached
  // form and triggers the submitted callback once.
  EXPECT_CALL(otp_submitted_callback, Run()).Times(1);
  autofill_client().GetAutofillDriverFactory().RequirePrimaryMainFrame(false);
  test_api(autofill_manager(0)).ClearFormStructures();
  DeactivateAutofillDriver(autofill_driver(0));
  EXPECT_FALSE(otp_field_detector().IsOtpFieldPresent());
}

// Verify that the OtpFieldsDetectedCallback is triggered when an OTP form is
// detected.
TEST_F(OtpFieldDetectorAutofillManagerObserverTest, DiscoverOTPs) {
  base::MockRepeatingCallback<void()> otp_detected_callback;
  MockFunction<void(std::string_view)> check;
  {
    InSequence s;
    EXPECT_CALL(otp_detected_callback, Run()).Times(1);
    EXPECT_CALL(check, Call("otp_detected_callback called once"));
    EXPECT_CALL(otp_detected_callback, Run()).Times(0);
  }

  base::CallbackListSubscription subscription =
      otp_field_detector().RegisterOtpFieldsDetectedCallback(
          otp_detected_callback.Get());

  AddOtpToThePage(CreateSimpleOtp());
  check.Call("otp_detected_callback called once");
  // The second addition of OTPs should not generate more callbacks
  AddOtpToThePage(CreateSimpleOtp());
}

// Verify that an OTP form that is parsed but has non-focusable fields does
// not trigger the OTP detected callback.
TEST_F(OtpFieldDetectorAutofillManagerObserverTest,
       DiscoverOTPs_IgnoreNonfocusableOtpFields) {
  base::MockRepeatingCallback<void()> otp_detected_callback;
  base::CallbackListSubscription subscription =
      otp_field_detector().RegisterOtpFieldsDetectedCallback(
          otp_detected_callback.Get());

  EXPECT_CALL(otp_detected_callback, Run()).Times(0);
  AddOtpToThePage(CreateSimpleOtp(/*is_focusable=*/false));
}

// Verify that an OTP form containing only password fields does not trigger the
// OTP detected callback.
TEST_F(OtpFieldDetectorAutofillManagerObserverTest,
       DiscoverOTPs_IgnorePasswordFields) {
  base::MockRepeatingCallback<void()> otp_detected_callback;
  base::CallbackListSubscription subscription =
      otp_field_detector().RegisterOtpFieldsDetectedCallback(
          otp_detected_callback.Get());

  EXPECT_CALL(otp_detected_callback, Run()).Times(0);
  AddOtpToThePage(CreateSimpleOtp(
      /*is_focusable=*/true, GURL("https://www.foo.com"),
      /*main_frame_origin=*/std::nullopt,
      /*form_control_type=*/FormControlType::kInputPassword));
  EXPECT_FALSE(otp_field_detector().IsOtpFieldPresent());
}

// Verify that a navigation which drops all forms is recognized.
TEST_F(OtpFieldDetectorAutofillManagerObserverTest,
       CallbackInvokedAfterNavigationClearsOtps) {
  AddOtpToThePage(CreateSimpleOtp());

  base::MockRepeatingCallback<void()> otp_fields_submitted_callback;
  MockFunction<void(std::string_view)> check;
  {
    InSequence s;
    EXPECT_CALL(otp_fields_submitted_callback, Run()).Times(0);
    EXPECT_CALL(check, Call("no otp_fields_submitted_callback callbacks"));
    EXPECT_CALL(otp_fields_submitted_callback, Run()).Times(1);
  }

  base::CallbackListSubscription subscription =
      otp_field_detector().RegisterOtpFieldsSubmittedCallback(
          otp_fields_submitted_callback.Get());
  check.Call("no otp_fields_submitted_callback callbacks");

  // Verify that a navigation triggers a callback.
  SimulateNavigation();
}

// Verify that removing an OTP form from the DOM is detected.
TEST_F(OtpFieldDetectorAutofillManagerObserverTest,
       CallbackInvokedFromFormRemoval) {
  FormData form = CreateSimpleOtp();
  AddOtpToThePage(form);

  base::MockRepeatingCallback<void()> otp_fields_submitted_callback;
  MockFunction<void(std::string_view)> check;
  {
    InSequence s;
    EXPECT_CALL(otp_fields_submitted_callback, Run()).Times(0);
    EXPECT_CALL(check, Call("1: no otp_fields_submitted_callback callbacks"));
    EXPECT_CALL(otp_fields_submitted_callback, Run()).Times(1);
    EXPECT_CALL(check, Call("2: otp_fields_submitted_callback called once"));
    EXPECT_CALL(otp_fields_submitted_callback, Run()).Times(0);
  }

  base::CallbackListSubscription subscription =
      otp_field_detector().RegisterOtpFieldsSubmittedCallback(
          otp_fields_submitted_callback.Get());

  check.Call("1: no otp_fields_submitted_callback callbacks");
  // Now, make the field disappear and simulate another navigation.
  RemoveOtpFromThePage(form);

  check.Call("2: otp_fields_submitted_callback called once");
  // A following navigation should not trigger another callback.
  SimulateNavigation();
}

// Verify that submitting an OTP form is detected.
TEST_F(OtpFieldDetectorAutofillManagerObserverTest,
       CallbackInvokedFromFormSubmission) {
  FormData form = CreateSimpleOtp();
  AddOtpToThePage(form);

  base::MockRepeatingCallback<void()> otp_fields_submitted_callback;
  MockFunction<void(std::string_view)> check;
  {
    InSequence s;
    EXPECT_CALL(otp_fields_submitted_callback, Run()).Times(0);
    EXPECT_CALL(check, Call("1: no otp_fields_submitted_callback callbacks"));
    EXPECT_CALL(otp_fields_submitted_callback, Run()).Times(1);
    EXPECT_CALL(check, Call("2: otp_fields_submitted_callback called once"));
    EXPECT_CALL(otp_fields_submitted_callback, Run()).Times(0);
  }

  base::CallbackListSubscription subscription =
      otp_field_detector().RegisterOtpFieldsSubmittedCallback(
          otp_fields_submitted_callback.Get());

  check.Call("1: no otp_fields_submitted_callback callbacks");
  // Now, make the field disappear and simulate another navigation.
  SimulateSubmission(form);

  check.Call("2: otp_fields_submitted_callback called once");
  // A following navigation should not trigger another callback because the site
  // had a single form that was considered removed at submission time (even
  // though it stayed in the DOM).
  SimulateNavigation();
}

// Verify that OTP fields in the main frame trigger detection callbacks.
TEST_F(OtpFieldDetectorAutofillManagerObserverTest, AllowsMainFrame) {
  base::MockRepeatingCallback<void()> otp_detected_callback;
  base::CallbackListSubscription subscription =
      otp_field_detector().RegisterOtpFieldsDetectedCallback(
          otp_detected_callback.Get());

  EXPECT_CALL(otp_detected_callback, Run()).Times(1);
  AddOtpToThePage(CreateSimpleOtp());
}

// Verify that OTP fields in iframes with the same TLD+1 trigger detection
// callbacks.
TEST_F(OtpFieldDetectorAutofillManagerObserverTest,
       AllowsSameTldPlusOneIframe) {
  url::Origin top_frame_origin =
      url::Origin::Create(GURL("https://example.com"));

  base::MockRepeatingCallback<void()> otp_detected_callback;
  base::CallbackListSubscription subscription =
      otp_field_detector().RegisterOtpFieldsDetectedCallback(
          otp_detected_callback.Get());

  EXPECT_CALL(otp_detected_callback, Run()).Times(1);
  AddOtpToThePage(
      CreateSimpleOtp(true, GURL("https://sub.example.com"), top_frame_origin));
}

// Verify that OTP fields in cross-origin iframes with mismatched TLD+1 are
// ignored and do not trigger detection callbacks.
TEST_F(OtpFieldDetectorAutofillManagerObserverTest, IgnoreCrossOriginIframe) {
  // Set up mismatched TLD+1 origins.
  url::Origin top_frame_origin =
      url::Origin::Create(GURL("https://example.com"));

  base::MockRepeatingCallback<void()> otp_detected_callback;
  base::CallbackListSubscription subscription =
      otp_field_detector().RegisterOtpFieldsDetectedCallback(
          otp_detected_callback.Get());

  EXPECT_CALL(otp_detected_callback, Run()).Times(0);
  AddOtpToThePage(
      CreateSimpleOtp(true, GURL("https://attacker.com"), top_frame_origin));
}

// Tests that OTP fields on plaintext HTTP pages do not trigger detection
// callbacks or register as present.
TEST_F(OtpFieldDetectorAutofillManagerObserverTest, IgnorePlaintextHttpOrigin) {
  base::MockRepeatingCallback<void()> otp_detected_callback;
  base::CallbackListSubscription subscription =
      otp_field_detector().RegisterOtpFieldsDetectedCallback(
          otp_detected_callback.Get());

  EXPECT_CALL(otp_detected_callback, Run()).Times(0);
  AddOtpToThePage(
      CreateSimpleOtp(/*is_focusable=*/true, GURL("http://www.foo.com")));
  EXPECT_FALSE(otp_field_detector().IsOtpFieldPresent());
}

namespace {

// Helper to construct a FormStructure with a single field for testing
// `IsOtpForm`.
std::unique_ptr<FormStructure> CreateFormWithField(
    const url::Origin& main_frame_origin,
    const url::Origin& field_origin,
    FieldType type,
    bool is_focusable = true,
    FormControlType form_control_type = FormControlType::kInputText) {
  FormData form;
  form.set_main_frame_origin(main_frame_origin);
  FormFieldData field;
  field.set_origin(field_origin);
  field.set_is_focusable(is_focusable);
  field.set_form_control_type(form_control_type);
  form.set_fields({field});

  auto form_structure = std::make_unique<FormStructure>(form);
  if (form_structure->fields().empty()) {
    return nullptr;
  }
  form_structure->field(0)->SetTypeTo(AutofillType(type), std::nullopt);
  return form_structure;
}

}  // namespace

// Tests that `IsOtpForm` returns false when there are no OTP fields in the
// form.
TEST(OtpFieldDetectorIsOtpFormTest, NoOtpField) {
  std::unique_ptr<FormStructure> form_structure = CreateFormWithField(
      /*main_frame_origin=*/url::Origin::Create(GURL("https://example.com")),
      /*field_origin=*/url::Origin::Create(GURL("https://example.com")),
      /*type=*/UNKNOWN_TYPE);
  ASSERT_TRUE(form_structure);
  EXPECT_FALSE(OtpFieldDetector::IsOtpForm(*form_structure));
}

// Tests that `IsOtpForm` returns false when the only OTP field is not
// focusable.
TEST(OtpFieldDetectorIsOtpFormTest, UnfocusableOtpField) {
  std::unique_ptr<FormStructure> form_structure = CreateFormWithField(
      /*main_frame_origin=*/url::Origin::Create(GURL("https://example.com")),
      /*field_origin=*/url::Origin::Create(GURL("https://example.com")),
      /*type=*/ONE_TIME_CODE, /*is_focusable=*/false);
  ASSERT_TRUE(form_structure);
  EXPECT_FALSE(OtpFieldDetector::IsOtpForm(*form_structure));
}

// Tests that `IsOtpForm` returns true when there is a focusable OTP field on
// the same origin as the main frame.
TEST(OtpFieldDetectorIsOtpFormTest, FocusableOtpFieldSameOrigin) {
  std::unique_ptr<FormStructure> form_structure = CreateFormWithField(
      /*main_frame_origin=*/url::Origin::Create(GURL("https://example.com")),
      /*field_origin=*/url::Origin::Create(GURL("https://example.com")),
      /*type=*/ONE_TIME_CODE, /*is_focusable=*/true);
  ASSERT_TRUE(form_structure);
  EXPECT_TRUE(OtpFieldDetector::IsOtpForm(*form_structure));
}

// Tests that `IsOtpForm` returns true when an OTP field is in a subdomain
// iframe matching the main frame's TLD+1.
TEST(OtpFieldDetectorIsOtpFormTest, SameTldPlusOneSubdomain) {
  std::unique_ptr<FormStructure> form_structure = CreateFormWithField(
      /*main_frame_origin=*/url::Origin::Create(GURL("https://example.com")),
      /*field_origin=*/url::Origin::Create(GURL("https://sub.example.com")),
      /*type=*/ONE_TIME_CODE);
  ASSERT_TRUE(form_structure);
  EXPECT_TRUE(OtpFieldDetector::IsOtpForm(*form_structure));
}

// Tests that `IsOtpForm` returns false when an OTP field is in a cross-origin
// iframe with mismatched TLD+1.
TEST(OtpFieldDetectorIsOtpFormTest, MismatchedTldPlusOne) {
  std::unique_ptr<FormStructure> form_structure = CreateFormWithField(
      /*main_frame_origin=*/url::Origin::Create(GURL("https://example.com")),
      /*field_origin=*/url::Origin::Create(GURL("https://attacker.com")),
      /*type=*/ONE_TIME_CODE);
  ASSERT_TRUE(form_structure);
  EXPECT_FALSE(OtpFieldDetector::IsOtpForm(*form_structure));
}

// Tests that `IsOtpForm` returns true when multiple OTP fields are present and
// at least one is eligible on the same origin, even if another has a mismatched
// TLD+1 with the main frame.
TEST(OtpFieldDetectorIsOtpFormTest, MultipleOtpFieldsOneMismatched) {
  FormData form;
  form.set_main_frame_origin(url::Origin::Create(GURL("https://example.com")));
  FormFieldData field1;
  field1.set_origin(url::Origin::Create(GURL("https://example.com")));
  field1.set_is_focusable(true);
  FormFieldData field2;
  field2.set_origin(url::Origin::Create(GURL("https://attacker.com")));
  field2.set_is_focusable(true);
  form.set_fields({field1, field2});

  FormStructure form_structure(form);
  ASSERT_EQ(form_structure.fields().size(), 2u);
  form_structure.field(0)->SetTypeTo(AutofillType(ONE_TIME_CODE), std::nullopt);
  form_structure.field(1)->SetTypeTo(AutofillType(ONE_TIME_CODE), std::nullopt);

  EXPECT_TRUE(OtpFieldDetector::IsOtpForm(form_structure));
  EXPECT_TRUE(
      OtpFieldDetector::IsOtpField(form_structure, *form_structure.field(0)));
  EXPECT_FALSE(
      OtpFieldDetector::IsOtpField(form_structure, *form_structure.field(1)));
}

// Tests that `IsOtpForm` returns false when the only OTP field is a password
// field.
TEST(OtpFieldDetectorIsOtpFormTest, PasswordOtpField) {
  std::unique_ptr<FormStructure> form_structure = CreateFormWithField(
      /*main_frame_origin=*/url::Origin::Create(GURL("https://example.com")),
      /*field_origin=*/url::Origin::Create(GURL("https://example.com")),
      /*type=*/ONE_TIME_CODE, /*is_focusable=*/true,
      /*form_control_type=*/FormControlType::kInputPassword);
  ASSERT_TRUE(form_structure);
  EXPECT_FALSE(OtpFieldDetector::IsOtpForm(*form_structure));
}

// Tests that `IsOtpForm` returns true when there is both a password field
// and a text-based OTP field on the same origin, while `IsOtpField` only
// returns true for the text-based OTP field.
TEST(OtpFieldDetectorIsOtpFormTest, PasswordFieldAndTextOtpField) {
  FormData form;
  form.set_main_frame_origin(url::Origin::Create(GURL("https://example.com")));
  FormFieldData field1;
  field1.set_origin(url::Origin::Create(GURL("https://example.com")));
  field1.set_is_focusable(true);
  field1.set_form_control_type(FormControlType::kInputPassword);
  FormFieldData field2;
  field2.set_origin(url::Origin::Create(GURL("https://example.com")));
  field2.set_is_focusable(true);
  field2.set_form_control_type(FormControlType::kInputText);
  form.set_fields({field1, field2});

  FormStructure form_structure(form);
  ASSERT_EQ(form_structure.fields().size(), 2u);
  form_structure.field(0)->SetTypeTo(AutofillType(ONE_TIME_CODE), std::nullopt);
  form_structure.field(1)->SetTypeTo(AutofillType(ONE_TIME_CODE), std::nullopt);

  EXPECT_TRUE(OtpFieldDetector::IsOtpForm(form_structure));
  EXPECT_FALSE(
      OtpFieldDetector::IsOtpField(form_structure, *form_structure.field(0)));
  EXPECT_TRUE(
      OtpFieldDetector::IsOtpField(form_structure, *form_structure.field(1)));
}

// Tests that `IsOtpForm` returns true when a cross-origin password field with
// `ONE_TIME_CODE` is present alongside an eligible same-origin text OTP field.
TEST(OtpFieldDetectorIsOtpFormTest,
     CrossOriginPasswordFieldAndSameOriginTextOtpField) {
  FormData form;
  form.set_main_frame_origin(url::Origin::Create(GURL("https://example.com")));
  FormFieldData field1;
  field1.set_origin(url::Origin::Create(GURL("https://attacker.com")));
  field1.set_is_focusable(true);
  field1.set_form_control_type(FormControlType::kInputPassword);
  FormFieldData field2;
  field2.set_origin(url::Origin::Create(GURL("https://example.com")));
  field2.set_is_focusable(true);
  field2.set_form_control_type(FormControlType::kInputText);
  form.set_fields({field1, field2});

  FormStructure form_structure(form);
  ASSERT_EQ(form_structure.fields().size(), 2u);
  form_structure.field(0)->SetTypeTo(AutofillType(ONE_TIME_CODE), std::nullopt);
  form_structure.field(1)->SetTypeTo(AutofillType(ONE_TIME_CODE), std::nullopt);

  EXPECT_TRUE(OtpFieldDetector::IsOtpForm(form_structure));
  EXPECT_FALSE(
      OtpFieldDetector::IsOtpField(form_structure, *form_structure.field(0)));
  EXPECT_TRUE(
      OtpFieldDetector::IsOtpField(form_structure, *form_structure.field(1)));
}

// Tests that `IsOtpForm` returns true when a cross-origin unfocusable field
// with `ONE_TIME_CODE` is present alongside an eligible same-origin text OTP
// field.
TEST(OtpFieldDetectorIsOtpFormTest,
     CrossOriginUnfocusableFieldAndSameOriginTextOtpField) {
  FormData form;
  form.set_main_frame_origin(url::Origin::Create(GURL("https://example.com")));
  FormFieldData field1;
  field1.set_origin(url::Origin::Create(GURL("https://attacker.com")));
  field1.set_is_focusable(false);
  field1.set_form_control_type(FormControlType::kInputText);
  FormFieldData field2;
  field2.set_origin(url::Origin::Create(GURL("https://example.com")));
  field2.set_is_focusable(true);
  field2.set_form_control_type(FormControlType::kInputText);
  form.set_fields({field1, field2});

  FormStructure form_structure(form);
  ASSERT_EQ(form_structure.fields().size(), 2u);
  form_structure.field(0)->SetTypeTo(AutofillType(ONE_TIME_CODE), std::nullopt);
  form_structure.field(1)->SetTypeTo(AutofillType(ONE_TIME_CODE), std::nullopt);

  EXPECT_TRUE(OtpFieldDetector::IsOtpForm(form_structure));
  EXPECT_FALSE(
      OtpFieldDetector::IsOtpField(form_structure, *form_structure.field(0)));
  EXPECT_TRUE(
      OtpFieldDetector::IsOtpField(form_structure, *form_structure.field(1)));
}

// Tests that `IsOtpForm()` and `IsOtpField()` return false when both the main
// frame and field have plaintext HTTP origins.
TEST(OtpFieldDetectorIsOtpFormTest, PlaintextHttpMainFrameAndField) {
  std::unique_ptr<FormStructure> form_structure = CreateFormWithField(
      /*main_frame_origin=*/url::Origin::Create(GURL("http://example.com")),
      /*field_origin=*/url::Origin::Create(GURL("http://example.com")),
      /*type=*/ONE_TIME_CODE);
  ASSERT_TRUE(form_structure);
  EXPECT_FALSE(OtpFieldDetector::IsOtpForm(*form_structure));
  EXPECT_FALSE(
      OtpFieldDetector::IsOtpField(*form_structure, *form_structure->field(0)));
}

// Tests that `IsOtpForm()` and `IsOtpField()` return false when a plaintext
// HTTP subframe is embedded in an HTTPS main frame with the same TLD+1.
TEST(OtpFieldDetectorIsOtpFormTest, PlaintextHttpSubframeOnHttpsMainFrame) {
  std::unique_ptr<FormStructure> form_structure = CreateFormWithField(
      /*main_frame_origin=*/url::Origin::Create(GURL("https://example.com")),
      /*field_origin=*/url::Origin::Create(GURL("http://sub.example.com")),
      /*type=*/ONE_TIME_CODE);
  ASSERT_TRUE(form_structure);
  EXPECT_FALSE(OtpFieldDetector::IsOtpForm(*form_structure));
  EXPECT_FALSE(
      OtpFieldDetector::IsOtpField(*form_structure, *form_structure->field(0)));
}

// Tests that `IsOtpForm()` and `IsOtpField()` return false when an HTTPS
// subframe is embedded in a plaintext HTTP main frame with the same TLD+1.
TEST(OtpFieldDetectorIsOtpFormTest, HttpsSubframeOnPlaintextHttpMainFrame) {
  std::unique_ptr<FormStructure> form_structure = CreateFormWithField(
      /*main_frame_origin=*/url::Origin::Create(GURL("http://example.com")),
      /*field_origin=*/url::Origin::Create(GURL("https://sub.example.com")),
      /*type=*/ONE_TIME_CODE);
  ASSERT_TRUE(form_structure);
  EXPECT_FALSE(OtpFieldDetector::IsOtpForm(*form_structure));
  EXPECT_FALSE(
      OtpFieldDetector::IsOtpField(*form_structure, *form_structure->field(0)));
}

// Tests that `IsOtpForm()` and `IsOtpField()` reject plaintext `localhost`
// origins.
TEST(OtpFieldDetectorIsOtpFormTest, PlaintextHttpLocalhost) {
  std::unique_ptr<FormStructure> form_structure = CreateFormWithField(
      /*main_frame_origin=*/url::Origin::Create(GURL("http://localhost")),
      /*field_origin=*/url::Origin::Create(GURL("http://localhost")),
      /*type=*/ONE_TIME_CODE);
  ASSERT_TRUE(form_structure);
  EXPECT_FALSE(OtpFieldDetector::IsOtpForm(*form_structure));
  EXPECT_FALSE(
      OtpFieldDetector::IsOtpField(*form_structure, *form_structure->field(0)));
}

// Tests that `IsOtpForm()` and `IsOtpField()` reject an opaque main-frame
// origin even when derived from an HTTPS precursor.
TEST(OtpFieldDetectorIsOtpFormTest, OpaqueMainFrameOriginWithHttpsPrecursor) {
  const url::Origin https_origin =
      url::Origin::Create(GURL("https://example.com"));
  std::unique_ptr<FormStructure> form_structure = CreateFormWithField(
      /*main_frame_origin=*/https_origin.DeriveNewOpaqueOrigin(),
      /*field_origin=*/https_origin,
      /*type=*/ONE_TIME_CODE);
  ASSERT_TRUE(form_structure);
  EXPECT_FALSE(OtpFieldDetector::IsOtpForm(*form_structure));
  EXPECT_FALSE(
      OtpFieldDetector::IsOtpField(*form_structure, *form_structure->field(0)));
}

// Tests that `IsOtpForm()` and `IsOtpField()` reject an opaque field origin
// even when derived from an HTTPS precursor.
TEST(OtpFieldDetectorIsOtpFormTest, OpaqueFieldOriginWithHttpsPrecursor) {
  const url::Origin https_origin =
      url::Origin::Create(GURL("https://example.com"));
  std::unique_ptr<FormStructure> form_structure = CreateFormWithField(
      /*main_frame_origin=*/https_origin,
      /*field_origin=*/https_origin.DeriveNewOpaqueOrigin(),
      /*type=*/ONE_TIME_CODE);
  ASSERT_TRUE(form_structure);
  EXPECT_FALSE(OtpFieldDetector::IsOtpForm(*form_structure));
  EXPECT_FALSE(
      OtpFieldDetector::IsOtpField(*form_structure, *form_structure->field(0)));
}

// Tests that the `FormFieldData` overload of `IsOtpField()` rejects a field
// whose origin differs from the cached `AutofillField` and uses plaintext HTTP
// on the same TLD+1.
TEST(OtpFieldDetectorIsOtpFormTest, FormFieldDataWithPlaintextSameSiteOrigin) {
  std::unique_ptr<FormStructure> form_structure = CreateFormWithField(
      /*main_frame_origin=*/url::Origin::Create(GURL("https://example.com")),
      /*field_origin=*/url::Origin::Create(GURL("https://example.com")),
      /*type=*/ONE_TIME_CODE);
  ASSERT_TRUE(form_structure);
  ASSERT_TRUE(
      OtpFieldDetector::IsOtpField(*form_structure, *form_structure->field(0)));

  FormFieldData field_data = *form_structure->field(0);
  field_data.set_origin(url::Origin::Create(GURL("http://sub.example.com")));
  EXPECT_FALSE(OtpFieldDetector::IsOtpField(*form_structure, field_data));
}

}  // namespace autofill
