// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/integrators/one_time_tokens/otp_target_field_identifier.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/test/task_environment.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/form_structure_test_api.h"
#include "components/autofill/core/browser/foundations/autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/foundations/test_autofill_driver.h"
#include "components/autofill/core/browser/foundations/test_browser_autofill_manager.h"
#include "components/autofill/core/browser/foundations/with_test_autofill_client_driver_manager.h"
#include "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/unique_ids.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace autofill {
namespace {

using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::IsEmpty;
using ::testing::Test;

class OtpTargetFieldIdentifierTest
    : public Test,
      public WithTestAutofillClientDriverManager<TestAutofillClient,
                                                 TestAutofillDriver> {
 protected:
  void SetUp() override {
    InitAutofillClient();
    CreateAndActivateAutofillDriver();
    CreateAndActivateAutofillDriver({.parent = &autofill_driver(0)});
  }

  FormData AddForm(
      TestBrowserAutofillManager& manager,
      std::vector<FieldType> types,
      bool user_typed = false,
      std::optional<LocalFrameToken> field_host_frame = std::nullopt) {
    test::FormDescription form_description;
    form_description.host_frame = manager.driver().GetFrameToken();
    const LocalFrameToken host_frame =
        field_host_frame.value_or(manager.driver().GetFrameToken());
    for (FieldType type : types) {
      form_description.fields.push_back({.server_type = type,
                                         .host_frame = host_frame,
                                         .value = user_typed ? u"123" : u""});
    }
    return AddForm(manager, form_description, user_typed);
  }

  FormData AddForm(TestBrowserAutofillManager& manager,
                   const test::FormDescription& form_description,
                   bool user_typed = false) {
    FormData form = test::GetFormData(form_description);
    auto form_structure = std::make_unique<FormStructure>(form);
    test_api(*form_structure)
        .SetFieldTypes(test::GetServerTypes(form_description));
    test_api(*form_structure).AssignSections();
    if (user_typed && form_structure->field_count() > 0) {
      form_structure->field(0)->AddFieldModifier(FieldModifier::kUser);
    }
    test_api(manager).AddSeenFormStructure(std::move(form_structure));
    test_api(manager).OnFieldTypesDeterminedImpl({form.global_id()});
    return form;
  }

  base::test::TaskEnvironment task_environment_;
  test::AutofillUnitTestEnvironment autofill_test_environment_;
};

// Verifies that `GetTarget()`, `GetEligibleTargets()`, and
// `HasNonOtpFocusAnywhere()` track cross-frame focus across flattened forms,
// suppress `GetTarget()` (while keeping `GetEligibleTargets()` populated) when
// a non-OTP field has focus, ignore broadcast `FocusOnNonFormField()`
// notifications from unrelated frames, and clear focus when the child frame
// hosting a flattened field reports focus leaving the form.
TEST_F(OtpTargetFieldIdentifierTest, CrossFrameFocus) {
  OtpTargetFieldIdentifier identifier;
  identifier.RegisterManager(autofill_manager(0));
  identifier.RegisterManager(autofill_manager(1));

  // Flattened form owned by frame 0 with an OTP field and a username field
  // hosted in child frame 1.
  FormData flattened_form =
      AddForm(autofill_manager(0), {ONE_TIME_CODE, USERNAME},
              /*user_typed=*/false, autofill_driver(1).GetFrameToken());
  const FieldGlobalId otp_field_id = flattened_form.fields()[0].global_id();
  const FieldGlobalId login_field_id = flattened_form.fields()[1].global_id();

  // Unfocused: picks first eligible OTP field and records both hosting frame
  // and form-owning frame.
  std::optional<OtpTarget> target = identifier.GetTarget();
  ASSERT_TRUE(target.has_value());
  EXPECT_EQ(target->field, otp_field_id);
  EXPECT_EQ(target->frame, autofill_driver(1).GetFrameToken());
  EXPECT_EQ(target->form_owner, autofill_driver(0).GetFrameToken());
  EXPECT_THAT(identifier.GetEligibleTargets(),
              ElementsAre(Field(&OtpTarget::field, otp_field_id)));
  EXPECT_FALSE(identifier.HasNonOtpFocusAnywhere());
  EXPECT_FALSE(identifier.IsFieldFocused(otp_field_id));

  // Focus OTP field in child frame 1 reported via parent frame 0's manager.
  identifier.OnFocusChanged(autofill_driver(0).GetFrameToken(),
                            flattened_form.global_id(), otp_field_id);
  EXPECT_TRUE(identifier.IsFieldFocused(otp_field_id));
  target = identifier.GetTarget();
  ASSERT_TRUE(target.has_value());
  EXPECT_EQ(target->field, otp_field_id);
  EXPECT_EQ(target->form_owner, autofill_driver(0).GetFrameToken());
  EXPECT_FALSE(identifier.HasNonOtpFocusAnywhere());

  // Focus non-OTP field hosted in child frame 1 (reported via parent frame 0's
  // manager): suppresses `GetTarget()` and reports non-OTP focus, while
  // `GetEligibleTargets()` still returns the OTP field regardless of focus.
  identifier.OnFocusChanged(autofill_driver(0).GetFrameToken(),
                            flattened_form.global_id(), login_field_id);
  EXPECT_FALSE(identifier.GetTarget().has_value());
  EXPECT_THAT(identifier.GetEligibleTargets(),
              ElementsAre(Field(&OtpTarget::field, otp_field_id)));
  EXPECT_TRUE(identifier.HasNonOtpFocusAnywhere());
  EXPECT_TRUE(identifier.IsFieldFocused(login_field_id));

  // Broadcast `FocusOnNonFormField()` from an unrelated frame must NOT wipe
  // focus.
  identifier.OnFocusChanged(test::MakeLocalFrameToken(), std::nullopt,
                            std::nullopt);
  EXPECT_TRUE(identifier.HasNonOtpFocusAnywhere());

  // `FocusOnNonFormField()` originating from child frame 1 (which hosts
  // `login_field_id`) clears focus even though focus was originally reported
  // via parent frame 0.
  identifier.OnFocusChanged(autofill_driver(1).GetFrameToken(), std::nullopt,
                            std::nullopt);
  EXPECT_FALSE(identifier.HasNonOtpFocusAnywhere());
  EXPECT_FALSE(identifier.IsFieldFocused(login_field_id));
  target = identifier.GetTarget();
  ASSERT_TRUE(target.has_value());
  EXPECT_EQ(target->field, otp_field_id);
}

// Verifies that a frame that becomes inactive is excluded from OTP target
// resolution and user-typed input checks, that its focus state is cleared, and
// that target resolution falls back to the remaining active frame.
TEST_F(OtpTargetFieldIdentifierTest, InactiveFrameIsIgnored) {
  OtpTargetFieldIdentifier identifier;
  identifier.RegisterManager(autofill_manager(0));
  identifier.RegisterManager(autofill_manager(1));

  FormData otp_form_0 = AddForm(autofill_manager(0), {ONE_TIME_CODE});
  FormData otp_form_1 = AddForm(autofill_manager(1), {ONE_TIME_CODE},
                                /*user_typed=*/true);

  EXPECT_TRUE(identifier.AnyOtpFieldContainsTypedInput());
  // Clearing the OTP field's value makes `AnyOtpFieldContainsTypedInput()`
  // return false even though `FieldModifier::kUser` remains set.
  test_api(autofill_manager(1))
      .FindCachedFormById(otp_form_1.global_id())
      ->field(0)
      ->set_value(u"");
  EXPECT_FALSE(identifier.AnyOtpFieldContainsTypedInput());
  test_api(autofill_manager(1))
      .FindCachedFormById(otp_form_1.global_id())
      ->field(0)
      ->set_value(u"123");
  EXPECT_TRUE(identifier.AnyOtpFieldContainsTypedInput());
  EXPECT_THAT(
      identifier.GetEligibleTargets(),
      ElementsAre(
          Field(&OtpTarget::field, otp_form_0.fields()[0].global_id()),
          Field(&OtpTarget::field, otp_form_1.fields()[0].global_id())));

  // Focusing frame 1 and then marking frame 1 inactive suppresses focused
  // target resolution immediately and falls back to active frame 0 once
  // `OnFrameBecameInactive()` clears focus.
  identifier.OnFocusChanged(autofill_driver(1).GetFrameToken(),
                            otp_form_1.global_id(),
                            otp_form_1.fields()[0].global_id());
  DeactivateAutofillDriver(autofill_driver(1));
  EXPECT_FALSE(identifier.GetTarget().has_value());
  identifier.OnFrameBecameInactive(autofill_driver(1).GetFrameToken());

  EXPECT_FALSE(identifier.IsFieldFocused(otp_form_1.fields()[0].global_id()));
  EXPECT_FALSE(identifier.AnyOtpFieldContainsTypedInput());
  std::optional<OtpTarget> target = identifier.GetTarget();
  ASSERT_TRUE(target.has_value());
  EXPECT_EQ(target->field, otp_form_0.fields()[0].global_id());
  EXPECT_THAT(identifier.GetEligibleTargets(),
              ElementsAre(Field(&OtpTarget::field,
                                otp_form_0.fields()[0].global_id())));
}

// Verifies that frames in embedded frame trees (e.g. fenced frames) are
// excluded from OTP target resolution and user-typed input checks.
TEST_F(OtpTargetFieldIdentifierTest, EmbeddedFrameIsIgnored) {
  // An embedded frame tree exists alongside the primary main frame.
  CreateAndActivateAutofillDriver({.is_embedded = true});

  OtpTargetFieldIdentifier identifier;
  identifier.RegisterManager(autofill_manager(0));
  identifier.RegisterManager(autofill_manager(2));

  AddForm(autofill_manager(2), {ONE_TIME_CODE}, /*user_typed=*/true);
  EXPECT_FALSE(identifier.AnyOtpFieldContainsTypedInput());
  EXPECT_FALSE(identifier.GetTarget().has_value());
  EXPECT_THAT(identifier.GetEligibleTargets(), IsEmpty());

  // Only the form in the primary main frame is eligible.
  FormData otp_form_0 = AddForm(autofill_manager(0), {ONE_TIME_CODE});
  EXPECT_THAT(identifier.GetEligibleTargets(),
              ElementsAre(Field(&OtpTarget::field,
                                otp_form_0.fields()[0].global_id())));
}

// Verifies that a field of a flattened form is excluded from OTP target
// resolution and user-typed input checks while the child frame that hosts it is
// inactive or unregistered, that deactivating the child frame clears its focus
// state, and that unregistering the form-owning frame excludes its forms.
TEST_F(OtpTargetFieldIdentifierTest, ChildFrameLifecycleAndRegistration) {
  OtpTargetFieldIdentifier identifier;
  identifier.RegisterManager(autofill_manager(0));
  identifier.RegisterManager(autofill_manager(1));

  // The active parent frame (frame 0) owns a flattened form whose OTP field is
  // hosted in the child frame (frame 1).
  FormData flattened_in_frame_0 =
      AddForm(autofill_manager(0), {ONE_TIME_CODE}, /*user_typed=*/true,
              autofill_driver(1).GetFrameToken());
  const FieldGlobalId child_otp_field =
      flattened_in_frame_0.fields()[0].global_id();
  identifier.OnFocusChanged(autofill_driver(0).GetFrameToken(),
                            flattened_in_frame_0.global_id(), child_otp_field);
  EXPECT_TRUE(identifier.IsFieldFocused(child_otp_field));
  EXPECT_TRUE(identifier.AnyOtpFieldContainsTypedInput());

  // While the child frame is inactive, the field is excluded from target
  // resolution and typed-input checks, and `OnFrameBecameInactive()` clears
  // focus.
  DeactivateAutofillDriver(autofill_driver(1));
  EXPECT_FALSE(identifier.GetTarget().has_value());
  identifier.OnFrameBecameInactive(autofill_driver(1).GetFrameToken());
  EXPECT_FALSE(identifier.IsFieldFocused(child_otp_field));
  EXPECT_FALSE(identifier.AnyOtpFieldContainsTypedInput());
  EXPECT_FALSE(identifier.GetTarget().has_value());
  EXPECT_THAT(identifier.GetEligibleTargets(), IsEmpty());

  // Reactivating frame 1 makes the flattened field eligible again; destroying
  // and unregistering child frame 1 excludes fields hosted in frame 1 even if
  // parent frame 0 still caches the form.
  ActivateAutofillDriver(autofill_driver(1));
  EXPECT_TRUE(identifier.AnyOtpFieldContainsTypedInput());
  std::optional<OtpTarget> target = identifier.GetTarget();
  ASSERT_TRUE(target.has_value());
  EXPECT_EQ(target->field, child_otp_field);
  identifier.UnregisterManager(autofill_manager(1));
  DeleteAutofillDriver(autofill_driver(1));
  EXPECT_FALSE(identifier.AnyOtpFieldContainsTypedInput());
  EXPECT_FALSE(identifier.GetTarget().has_value());
  EXPECT_THAT(identifier.GetEligibleTargets(), IsEmpty());

  // Unregistering an active owning frame (frame 0) also excludes its forms.
  AddForm(autofill_manager(0), {ONE_TIME_CODE}, /*user_typed=*/true);
  EXPECT_TRUE(identifier.AnyOtpFieldContainsTypedInput());
  EXPECT_TRUE(identifier.GetTarget().has_value());
  identifier.UnregisterManager(autofill_manager(0));
  EXPECT_FALSE(identifier.AnyOtpFieldContainsTypedInput());
  EXPECT_FALSE(identifier.GetTarget().has_value());
  EXPECT_THAT(identifier.GetEligibleTargets(), IsEmpty());
}

// Verifies that in a stitched form containing both a cross-site `ONE_TIME_CODE`
// field and a same-site `ONE_TIME_CODE` field, `GetEligibleTargets()` and
// `GetTarget()` include only the same-site field and treat focus on the
// cross-site field as non-OTP focus.
TEST_F(OtpTargetFieldIdentifierTest,
       StitchedFormWithCrossSiteAndSameSiteOtpFields) {
  OtpTargetFieldIdentifier identifier;
  identifier.RegisterManager(autofill_manager(0));
  identifier.RegisterManager(autofill_manager(1));

  const FormData form = AddForm(
      autofill_manager(0),
      test::FormDescription{
          .fields =
              {
                  {.server_type = ONE_TIME_CODE,
                   .host_frame = autofill_driver(1).GetFrameToken(),
                   .origin =
                       url::Origin::Create(GURL("https://attacker.test"))},
                  {.server_type = ONE_TIME_CODE,
                   .host_frame = autofill_driver(0).GetFrameToken(),
                   .origin =
                       url::Origin::Create(GURL("https://sub.example.test"))},
              },
          .host_frame = autofill_driver(0).GetFrameToken(),
          .main_frame_origin =
              url::Origin::Create(GURL("https://example.test")),
      });
  const FieldGlobalId cross_site_field_id = form.fields()[0].global_id();
  const FieldGlobalId same_site_field_id = form.fields()[1].global_id();

  EXPECT_THAT(identifier.GetEligibleTargets(),
              ElementsAre(Field(&OtpTarget::field, same_site_field_id)));
  ASSERT_TRUE(identifier.GetTarget().has_value());
  EXPECT_EQ(identifier.GetTarget()->field, same_site_field_id);

  // Focus on the cross-site `ONE_TIME_CODE` field counts as non-OTP focus.
  identifier.OnFocusChanged(autofill_driver(0).GetFrameToken(),
                            form.global_id(), cross_site_field_id);
  EXPECT_FALSE(identifier.GetTarget().has_value());
  EXPECT_TRUE(identifier.HasNonOtpFocusAnywhere());

  // Focus on the same-site `ONE_TIME_CODE` field resolves to that field.
  identifier.OnFocusChanged(autofill_driver(0).GetFrameToken(),
                            form.global_id(), same_site_field_id);
  ASSERT_TRUE(identifier.GetTarget().has_value());
  EXPECT_EQ(identifier.GetTarget()->field, same_site_field_id);
  EXPECT_FALSE(identifier.HasNonOtpFocusAnywhere());
}

}  // namespace
}  // namespace autofill
