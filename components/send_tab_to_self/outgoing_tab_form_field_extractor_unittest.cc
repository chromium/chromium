// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/send_tab_to_self/outgoing_tab_form_field_extractor.h"

#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "base/strings/utf_string_conversions.h"
#include "base/test/task_environment.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_driver.h"
#include "components/autofill/core/browser/foundations/autofill_driver_test_api.h"
#include "components/autofill/core/browser/foundations/autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/mock_autofill_manager.h"
#include "components/autofill/core/browser/foundations/test_autofill_driver.h"
#include "components/autofill/core/browser/foundations/test_autofill_driver_factory.h"
#include "components/autofill/core/browser/foundations/with_test_autofill_client_driver_manager.h"
#include "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/signatures.h"
#include "components/send_tab_to_self/page_context.h"
#include "components/send_tab_to_self/test_matchers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace send_tab_to_self {

namespace {

using autofill::AutofillField;
using autofill::FormControlType;
using autofill::FormData;
using autofill::FormStructure;
using ::testing::_;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::SizeIs;
using ::testing::Test;
using ::testing::UnorderedElementsAre;

void AddSingleUserEditedFieldToManager(autofill::AutofillManager& manager,
                                       const GURL& form_url,
                                       const url::Origin& field_origin,
                                       std::u16string id_attribute,
                                       std::u16string value) {
  auto form_structure = std::make_unique<FormStructure>(
      autofill::test::GetFormData({.fields = {{.id_attribute = id_attribute,
                                               .value = value,
                                               .origin = field_origin}},
                                   .url = form_url.spec()}));
  form_structure->field(0)->AddFieldModifier(autofill::FieldModifier::kUser);
  autofill::test_api(manager).AddSeenFormStructure(std::move(form_structure));
}

class OutgoingTabFormFieldExtractorTest
    : public Test,
      public autofill::WithTestAutofillClientDriverManager<
          autofill::TestAutofillClient,
          autofill::TestAutofillDriver,
          autofill::MockAutofillManager> {
 public:
  OutgoingTabFormFieldExtractorTest() = default;

  void SetUp() override {
    InitAutofillClient();
    CreateAndActivateAutofillDriver();
  }

  void TearDown() override { DestroyAutofillClient(); }

 protected:
  PageContext::FormFieldInfo ExtractForCommittedUrl(const GURL& url) {
    autofill_client().set_last_committed_primary_main_frame_url(url);
    return ExtractOutgoingTabFormFields(autofill_client(), url);
  }

 private:
  autofill::test::AutofillUnitTestEnvironment autofill_test_environment_;
  base::test::TaskEnvironment task_environment_;
};

// Tests that user-edited and autofilled fields matching the committed URL and
// origin are extracted.
TEST_F(OutgoingTabFormFieldExtractorTest, ShouldExtractFields) {
  const GURL kUrl("https://www.example.com");
  auto form_structure =
      std::make_unique<FormStructure>(autofill::test::GetFormData(
          {.fields = {{.label = u"label1",
                       .name_attribute = u"name1",
                       .id_attribute = u"id1",
                       .value = u"value1",
                       .origin = url::Origin::Create(kUrl)},
                      {.label = u"label2",
                       .name_attribute = u"name2",
                       .id_attribute = u"id2",
                       .value = u"value2",
                       .origin = url::Origin::Create(kUrl)}},
           .url = kUrl.spec()}));

  // Mark fields as user edited so they are not filtered out.
  form_structure->field(0)->AddFieldModifier(autofill::FieldModifier::kUser);
  form_structure->field(1)->AddFieldModifier(
      autofill::FieldModifier::kAutofill);

  autofill::test_api(autofill_manager())
      .AddSeenFormStructure(std::move(form_structure));

  EXPECT_THAT(
      ExtractForCommittedUrl(kUrl).fields,
      ElementsAre(MatchesFormField(Eq(u"id1"), _, _, Eq(u"value1"), _, _),
                  MatchesFormField(Eq(u"id2"), _, _, Eq(u"value2"), _, _)));
}

// Tests that fields without user or autofill interaction modifiers are skipped.
TEST_F(OutgoingTabFormFieldExtractorTest, ShouldFilterUninteractedFields) {
  const GURL kUrl("https://www.example.com");
  auto form_structure =
      std::make_unique<FormStructure>(autofill::test::GetFormData(
          {.fields = {{.id_attribute = u"id1",
                       .value = u"value1",
                       .origin = url::Origin::Create(kUrl)},
                      {.id_attribute = u"id2",
                       .value = u"value2",
                       .origin = url::Origin::Create(kUrl)}},
           .url = kUrl.spec()}));

  // Only field1 is interacted with.
  form_structure->field(0)->AddFieldModifier(autofill::FieldModifier::kUser);

  autofill::test_api(autofill_manager())
      .AddSeenFormStructure(std::move(form_structure));

  EXPECT_THAT(ExtractForCommittedUrl(kUrl).fields,
              ElementsAre(MatchesFormField(Eq(u"id1"), _, _, _, _, _)));
}

// Tests that fields with an empty value or missing both id and name attributes
// are skipped.
TEST_F(OutgoingTabFormFieldExtractorTest, ShouldFilterEmptyFields) {
  const GURL kUrl("https://www.example.com");
  auto form_structure =
      std::make_unique<FormStructure>(autofill::test::GetFormData(
          {.fields = {{.id_attribute = u"id1",
                       .value = u"",
                       .origin = url::Origin::Create(kUrl)},
                      {.value = u"value2",
                       .origin = url::Origin::Create(kUrl)}},
           .url = kUrl.spec()}));

  form_structure->field(0)->AddFieldModifier(autofill::FieldModifier::kUser);
  form_structure->field(1)->AddFieldModifier(autofill::FieldModifier::kUser);

  autofill::test_api(autofill_manager())
      .AddSeenFormStructure(std::move(form_structure));

  EXPECT_THAT(ExtractForCommittedUrl(kUrl).fields, IsEmpty());
}

// Tests that sensitive password fields are never extracted.
TEST_F(OutgoingTabFormFieldExtractorTest, ShouldFilterPasswordFields) {
  const GURL kUrl("https://www.example.com");
  auto form_structure =
      std::make_unique<FormStructure>(autofill::test::GetFormData(
          {.fields = {{.id_attribute = u"id1",
                       .value = u"secret",
                       .form_control_type = FormControlType::kInputPassword,
                       .origin = url::Origin::Create(kUrl)}},
           .url = kUrl.spec()}));

  form_structure->field(0)->AddFieldModifier(autofill::FieldModifier::kUser);

  autofill::test_api(autofill_manager())
      .AddSeenFormStructure(std::move(form_structure));

  EXPECT_THAT(ExtractForCommittedUrl(kUrl).fields, IsEmpty());
}

// Tests that cached forms belonging to a different origin than the primary main
// frame are filtered out.
TEST_F(OutgoingTabFormFieldExtractorTest, ShouldFilterDifferentOrigin) {
  const GURL kUrl("https://www.example.com");
  const GURL kOtherUrl("https://www.other.com");
  AddSingleUserEditedFieldToManager(autofill_manager(), kOtherUrl,
                                    url::Origin::Create(kOtherUrl), u"id1",
                                    u"value1");

  // Ensure that extraction works when `kOtherUrl` is the committed page.
  ASSERT_THAT(ExtractForCommittedUrl(kOtherUrl).fields, Not(IsEmpty()));

  // Extraction when `kUrl` is committed must ignore forms from `kOtherUrl`.
  EXPECT_THAT(ExtractForCommittedUrl(kUrl).fields, IsEmpty());
}

// Tests that in a flattened form containing fields from multiple origins, only
// fields matching the primary main frame's origin are extracted.
TEST_F(OutgoingTabFormFieldExtractorTest,
       ShouldExtractOnlyFieldsWithMatchingOriginInCrossOriginForm) {
  const GURL kUrl("https://www.example.com");
  const GURL kOtherUrl("https://www.other.com");
  auto form_structure =
      std::make_unique<FormStructure>(autofill::test::GetFormData(
          {.fields = {{.id_attribute = u"id1",
                       .value = u"value1",
                       .origin = url::Origin::Create(kUrl)},
                      {.id_attribute = u"id2",
                       .value = u"value2",
                       .origin = url::Origin::Create(kOtherUrl)}},
           .url = kUrl.spec()}));

  form_structure->field(0)->AddFieldModifier(autofill::FieldModifier::kUser);
  form_structure->field(1)->AddFieldModifier(autofill::FieldModifier::kUser);

  autofill::test_api(autofill_manager())
      .AddSeenFormStructure(std::move(form_structure));

  EXPECT_THAT(ExtractForCommittedUrl(kUrl).fields,
              ElementsAre(MatchesFormField(Eq(u"id1"), _, _, _, _, _)));
}

// Tests that Autofill form and field signatures are populated on extracted
// fields.
TEST_F(OutgoingTabFormFieldExtractorTest, ShouldExtractSignatures) {
  const GURL kUrl("https://www.example.com");
  auto form_structure =
      std::make_unique<FormStructure>(autofill::test::GetFormData(
          {.fields = {{.id_attribute = u"id1",
                       .value = u"value1",
                       .origin = url::Origin::Create(kUrl)},
                      {.id_attribute = u"id2",
                       .value = u"value2",
                       .origin = url::Origin::Create(kUrl)}},
           .url = kUrl.spec()}));

  form_structure->field(0)->AddFieldModifier(autofill::FieldModifier::kUser);
  form_structure->field(1)->AddFieldModifier(autofill::FieldModifier::kUser);

  // Hardcoded values are used to detect changes in Autofill's signature
  // calculation algorithms, to know if the protocol potentially needs to be
  // updated.
  const autofill::FormSignature expected_form_signature(3892079296185715679ULL);
  const autofill::FieldSignature expected_field_sig1(1318412689);
  const autofill::FieldSignature expected_field_sig2(1318412689);

  autofill::test_api(autofill_manager())
      .AddSeenFormStructure(std::move(form_structure));

  EXPECT_THAT(
      ExtractForCommittedUrl(kUrl).fields,
      ElementsAre(
          MatchesFormField(_, _, _, _,
                           MatchesAutofillSignature(expected_form_signature,
                                                    expected_field_sig1),
                           _),
          MatchesFormField(_, _, _, _,
                           MatchesAutofillSignature(expected_form_signature,
                                                    expected_field_sig2),
                           _)));
}

// Tests that the extractor successfully extracts multiple classified Autofill
// types for a single field.
TEST_F(OutgoingTabFormFieldExtractorTest, ShouldExtractMultipleAutofillTypes) {
  const GURL kUrl("https://www.example.com");
  auto form_structure =
      std::make_unique<FormStructure>(autofill::test::GetFormData(
          {.fields = {{.id_attribute = u"id1",
                       .value = u"value1",
                       .origin = url::Origin::Create(kUrl)}},
           .url = kUrl.spec()}));

  form_structure->field(0)->AddFieldModifier(autofill::FieldModifier::kUser);
  form_structure->field(0)->SetTypeTo(
      autofill::AutofillType(
          {autofill::FieldType::USERNAME, autofill::FieldType::EMAIL_ADDRESS}),
      std::nullopt);

  autofill::test_api(autofill_manager())
      .AddSeenFormStructure(std::move(form_structure));

  EXPECT_THAT(ExtractForCommittedUrl(kUrl).fields,
              ElementsAre(MatchesFormField(
                  Eq(u"id1"), _, _, _, _,
                  UnorderedElementsAre(
                      sync_pb::FormField_AutofillFieldType_EMAIL_ADDRESS,
                      sync_pb::FormField_AutofillFieldType_USERNAME))));
}

// Tests that the extractor filters out Autofill types that are not fillable,
// ensuring only useful types are propagated.
TEST_F(OutgoingTabFormFieldExtractorTest,
       ShouldExtractOnlyFillableAutofillTypes) {
  const GURL kUrl("https://www.example.com");
  auto form_structure =
      std::make_unique<FormStructure>(autofill::test::GetFormData(
          {.fields = {{.id_attribute = u"id1",
                       .value = u"value1",
                       .origin = url::Origin::Create(kUrl)}},
           .url = kUrl.spec()}));

  form_structure->field(0)->AddFieldModifier(autofill::FieldModifier::kUser);
  form_structure->field(0)->SetTypeTo(
      autofill::AutofillType({autofill::FieldType::USERNAME,
                              autofill::FieldType::MERCHANT_EMAIL_SIGNUP}),
      std::nullopt);

  autofill::test_api(autofill_manager())
      .AddSeenFormStructure(std::move(form_structure));

  EXPECT_THAT(ExtractForCommittedUrl(kUrl).fields,
              ElementsAre(MatchesFormField(
                  Eq(u"id1"), _, _, _, _,
                  UnorderedElementsAre(
                      sync_pb::FormField_AutofillFieldType_USERNAME))));
}

// Tests that extraction returns empty whenever `shared_url` is invalid or does
// not exactly match the client's last committed primary main frame URL, even on
// the same origin.
TEST_F(OutgoingTabFormFieldExtractorTest,
       ShouldReturnEmptyWhenSharedUrlDiffersFromCommittedUrl) {
  const GURL kCommittedUrl("https://www.example.com/form");
  const GURL kSameOriginDifferentPath("https://www.example.com/other");
  const GURL kCrossOriginUrl("https://www.other.com/form");
  const url::Origin kCommittedOrigin = url::Origin::Create(kCommittedUrl);

  AddSingleUserEditedFieldToManager(autofill_manager(), kCommittedUrl,
                                    kCommittedOrigin, u"id1", u"value1");

  // Unset committed main-frame URL must reject extraction.
  EXPECT_THAT(
      ExtractOutgoingTabFormFields(autofill_client(), kCommittedUrl).fields,
      IsEmpty());

  autofill_client().set_last_committed_primary_main_frame_url(kCommittedUrl);

  // Invalid URL, cross-origin URL, and same-origin different-path URL must all
  // be rejected.
  EXPECT_THAT(ExtractOutgoingTabFormFields(autofill_client(), GURL()).fields,
              IsEmpty());
  EXPECT_THAT(
      ExtractOutgoingTabFormFields(autofill_client(), kCrossOriginUrl).fields,
      IsEmpty());
  EXPECT_THAT(
      ExtractOutgoingTabFormFields(autofill_client(), kSameOriginDifferentPath)
          .fields,
      IsEmpty());
}

// Tests that extraction aggregates fields across active non-embedded frames on
// the main frame's origin while skipping cross-origin child frames, inactive
// BFCache/prerendered frames, unloading frames (`IsActive() == false` while
// `LifecycleState::kActive`), and embedded fenced-frame/guest-view drivers.
TEST_F(OutgoingTabFormFieldExtractorTest,
       ShouldExtractAcrossActiveFramesAndSkipInactiveOrEmbeddedDrivers) {
  const GURL kMainUrl("https://www.example.com/form");
  const GURL kCrossOriginUrl("https://www.other.com/embed");
  const url::Origin kMainOrigin = url::Origin::Create(kMainUrl);
  const url::Origin kCrossOrigin = url::Origin::Create(kCrossOriginUrl);

  autofill_client().set_last_committed_primary_main_frame_url(kMainUrl);

  autofill::TestAutofillDriver& active_same_origin_child =
      CreateAndActivateAutofillDriver({.parent = &autofill_driver()});
  autofill::TestAutofillDriver& active_cross_origin_child =
      CreateAndActivateAutofillDriver({.parent = &autofill_driver()});
  autofill::TestAutofillDriver& inactive_top_level_driver =
      CreateAutofillDriver();
  autofill::TestAutofillDriver& inactive_child_driver =
      CreateAutofillDriver({.parent = &autofill_driver()});
  autofill::TestAutofillDriver& unloading_child_driver =
      CreateAutofillDriver({.parent = &autofill_driver()});
  autofill::TestAutofillDriver& active_embedded_driver =
      CreateAndActivateAutofillDriver({.is_embedded = true});

  AddSingleUserEditedFieldToManager(autofill_manager(), kMainUrl, kMainOrigin,
                                    u"main_field", u"main_value");
  AddSingleUserEditedFieldToManager(
      active_same_origin_child.GetAutofillManager(), kMainUrl, kMainOrigin,
      u"child_field", u"child_value");
  AddSingleUserEditedFieldToManager(
      active_cross_origin_child.GetAutofillManager(), kCrossOriginUrl,
      kCrossOrigin, u"cross_field", u"cross_value");
  AddSingleUserEditedFieldToManager(
      inactive_top_level_driver.GetAutofillManager(), kMainUrl, kMainOrigin,
      u"bfcache_field", u"bfcache_value");
  AddSingleUserEditedFieldToManager(inactive_child_driver.GetAutofillManager(),
                                    kMainUrl, kMainOrigin,
                                    u"inactive_child_field", u"stale_value");
  AddSingleUserEditedFieldToManager(
      unloading_child_driver.GetAutofillManager(), kMainUrl, kMainOrigin,
      u"unloading_child_field", u"unloading_value");
  AddSingleUserEditedFieldToManager(active_embedded_driver.GetAutofillManager(),
                                    kMainUrl, kMainOrigin, u"embedded_field",
                                    u"embedded_value");

  // Simulate an unloading subframe (`RFH::kPendingDeletion`) where
  // `driver.IsActive()` is already false before `RenderFrameDeleted()` updates
  // `LifecycleState` away from `kActive`.
  autofill::TestAutofillDriverFactory::ScopedValidationSuppressor suppressor(
      autofill_client().GetAutofillDriverFactory());
  autofill::test_api(unloading_child_driver)
      .SetLifecycleState(autofill::AutofillDriver::LifecycleState::kActive);
  ASSERT_FALSE(unloading_child_driver.IsActive());

  EXPECT_THAT(ExtractOutgoingTabFormFields(autofill_client(), kMainUrl).fields,
              UnorderedElementsAre(MatchesFormField(Eq(u"main_field"), _, _,
                                                    Eq(u"main_value"), _, _),
                                   MatchesFormField(Eq(u"child_field"), _, _,
                                                    Eq(u"child_value"), _, _)));

  autofill::test_api(unloading_child_driver)
      .SetLifecycleState(autofill::AutofillDriver::LifecycleState::kInactive);
}

// Tests that `ExtractOutgoingTabFormFieldsForTesting` writes per-field
// diagnostic output when extraction runs and produces no output when blocked by
// a mismatched URL.
TEST_F(OutgoingTabFormFieldExtractorTest,
       ShouldLogExtractionInsightsForTesting) {
  const GURL kUrl("https://www.example.com/form");
  const GURL kMismatchedUrl("https://www.example.com/other");
  const url::Origin kOrigin = url::Origin::Create(kUrl);

  autofill_client().set_last_committed_primary_main_frame_url(kUrl);
  AddSingleUserEditedFieldToManager(autofill_manager(), kUrl, kOrigin, u"id1",
                                    u"value1");

  std::ostringstream mismatched_os;
  EXPECT_THAT(ExtractOutgoingTabFormFieldsForTesting(
                  autofill_client(), kMismatchedUrl, mismatched_os)
                  .fields,
              IsEmpty());
  EXPECT_THAT(mismatched_os.str(), IsEmpty());

  std::ostringstream matching_os;
  EXPECT_THAT(
      ExtractOutgoingTabFormFieldsForTesting(autofill_client(), kUrl,
                                             matching_os)
          .fields,
      ElementsAre(MatchesFormField(Eq(u"id1"), _, _, Eq(u"value1"), _, _)));
  EXPECT_THAT(matching_os.str(), HasSubstr("EXTRACTED"));
}

}  // namespace

}  // namespace send_tab_to_self
