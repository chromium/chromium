// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/autofill/ios/browser/autofill_util.h"

#import <stddef.h>

#import <initializer_list>
#import <limits>
#import <memory>
#import <optional>
#import <string>
#import <utility>
#import <variant>
#import <vector>

#import "base/memory/scoped_refptr.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/string_util.h"
#import "base/strings/utf_string_conversions.h"
#import "base/test/scoped_feature_list.h"
#import "base/values.h"
#import "components/autofill/core/common/field_data_manager.h"
#import "components/autofill/core/common/form_data.h"
#import "components/autofill/core/common/form_field_data.h"
#import "components/autofill/core/common/signatures.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/common/features.h"
#import "components/autofill/ios/common/javascript_feature_util.h"
#import "components/safe_browsing/core/browser/db/sb_protocol_manager_util.h"
#import "components/safe_browsing/ios/browser/safe_browsing_url_allow_list.h"
#import "ios/web/public/js_messaging/content_world.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/security/security_style.h"
#import "ios/web/public/security/ssl_status.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "net/cert/cert_status_flags.h"
#import "net/cert/x509_certificate.h"
#import "net/cert/x509_util.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace autofill {

namespace {

using AutofillUtilTest = PlatformTest;

using ::base::ASCIIToUTF16;
using ::testing::AllOf;
using ::testing::Field;
using ::testing::IsEmpty;
using ::testing::Optional;
using ::testing::ResultOf;
using ::testing::SizeIs;
using ::testing::VariantWith;

TEST_F(AutofillUtilTest, ExtractFormData_FullUrl) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kAutofillExtractFullUrlOnIOs);

  base::DictValue form_dict;
  form_dict.Set("name", "form_name");
  form_dict.Set("origin", "https://example.com");
  form_dict.Set("host_frame", "11111111111111111111111111111111");
  base::ListValue fields;
  base::DictValue field;
  field.Set("name", "field_name");
  field.Set("form_control_type", "text");
  fields.Append(std::move(field));
  form_dict.Set("fields", std::move(fields));

  GURL main_frame_url("https://example.com");
  url::Origin form_frame_origin =
      url::Origin::Create(GURL("https://example.com"));
  GURL form_frame_url("https://user:pass@example.com/foo?bar=baz");
  auto field_data_manager = base::MakeRefCounted<FieldDataManager>();
  std::string frame_id = "11111111111111111111111111111111";

  base::expected<FormData, ExtractFormDataFailure> result = ExtractFormData(
      form_dict, /*formNameFilter=*/std::nullopt, main_frame_url,
      form_frame_origin, form_frame_url, *field_data_manager, frame_id);

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result.value().full_url(), GURL("https://example.com/foo?bar=baz"));
  ASSERT_EQ(result.value().fields().size(), 1u);
  EXPECT_EQ(result.value().fields()[0].host_form_signature(),
            CalculateFormSignature(result.value()));
  EXPECT_EQ(result.value().fields()[0].host_form_structural_signature(),
            CalculateStructuralFormSignature(result.value()));
}

TEST_F(AutofillUtilTest, ExtractFormData_NoFullUrlWhenDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kAutofillExtractFullUrlOnIOs);

  base::DictValue form_dict;
  form_dict.Set("name", "form_name");
  form_dict.Set("origin", "https://example.com");
  form_dict.Set("host_frame", "11111111111111111111111111111111");
  base::ListValue fields;
  base::DictValue field;
  field.Set("name", "field_name");
  field.Set("form_control_type", "text");
  fields.Append(std::move(field));
  form_dict.Set("fields", std::move(fields));

  GURL main_frame_url("https://example.com");
  url::Origin form_frame_origin =
      url::Origin::Create(GURL("https://example.com"));
  GURL form_frame_url("https://example.com/foo?bar=baz");
  auto field_data_manager = base::MakeRefCounted<FieldDataManager>();
  std::string frame_id = "11111111111111111111111111111111";

  base::expected<FormData, ExtractFormDataFailure> result = ExtractFormData(
      form_dict, /*formNameFilter=*/std::nullopt, main_frame_url,
      form_frame_origin, form_frame_url, *field_data_manager, frame_id);

  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result.value().full_url().is_empty());
}

TEST_F(AutofillUtilTest, ExtractIDs) {
  NSString* valid_ids = @"[\"1\",\"2\"]";
  std::set<FieldRendererId> expected_result = {FieldRendererId(1),
                                               FieldRendererId(2)};
  std::optional<std::set<FieldRendererId>> extracted_ids =
      ExtractIDs<FieldRendererId>(valid_ids);
  EXPECT_TRUE(extracted_ids);
  EXPECT_EQ(expected_result, *extracted_ids);

  NSString* empty_ids = @"[]";
  extracted_ids = ExtractIDs<FieldRendererId>(empty_ids);
  EXPECT_TRUE(extracted_ids);
  EXPECT_TRUE(extracted_ids.value().empty());

  NSString* invalid_ids1 = @"[\"1\"\"2\"]";
  EXPECT_FALSE(ExtractIDs<FieldRendererId>(invalid_ids1));
  NSString* invalid_ids2 = @"[1,2]";
  EXPECT_FALSE(ExtractIDs<FieldRendererId>(invalid_ids2));
  NSString* too_big_id = @"[\"111222333444\"]";
  EXPECT_FALSE(ExtractIDs<FieldRendererId>(too_big_id));
}

TEST_F(AutofillUtilTest, ExtractFillingResults) {
  std::map<uint32_t, std::u16string> extracted_results;
  NSString* valid_results = @"{\"1\":\"username\",\"2\":\"adress\"}";
  std::map<uint32_t, std::u16string> expected_result = {{1, u"username"},
                                                        {2, u"adress"}};
  EXPECT_TRUE(ExtractFillingResults(valid_results, &extracted_results));
  EXPECT_EQ(expected_result, extracted_results);

  extracted_results.clear();
  NSString* empty_results = @"{}";
  EXPECT_TRUE(ExtractFillingResults(empty_results, &extracted_results));
  EXPECT_TRUE(extracted_results.empty());

  NSString* invalid_results1 = @"{\"1\":\"username\"\"2\":\"adress\"}";
  EXPECT_FALSE(ExtractFillingResults(invalid_results1, &extracted_results));
  NSString* invalid_results2 = @"{\"1\":\"username\",\"2\":100}";
  EXPECT_FALSE(ExtractFillingResults(invalid_results2, &extracted_results));
}

TEST_F(AutofillUtilTest, ExtractFillingResults_InvalidEntries) {
  const std::map<uint32_t, std::u16string> kInitialResults = {{42, u"initial"}};

  // Dictionary entries with non-string values should be rejected without
  // modifying the output map.
  NSArray<NSString*>* invalid_value_cases = @[
    @"{\"1\":\"username\",\"2\":100}",
    @"{\"1\":null}",
    @"{\"1\":true}",
    @"{\"1\":[]}",
    @"{\"1\":{}}",
  ];
  for (NSString* json in invalid_value_cases) {
    std::map<uint32_t, std::u16string> extracted_results = kInitialResults;
    EXPECT_FALSE(ExtractFillingResults(json, &extracted_results));
    EXPECT_EQ(extracted_results, kInitialResults);
  }

  // Dictionary keys that cannot be parsed as uint32_t should be rejected
  // without modifying the output map.
  NSArray<NSString*>* invalid_key_cases = @[
    @"{\"1\":\"username\",\"not_a_number\":\"value\"}",
    @"{\"4294967296\":\"username\"}",
    @"{\"-1\":\"username\"}",
    @"{\"\":\"username\"}",
  ];
  for (NSString* json in invalid_key_cases) {
    std::map<uint32_t, std::u16string> extracted_results = kInitialResults;
    EXPECT_FALSE(ExtractFillingResults(json, &extracted_results));
    EXPECT_EQ(extracted_results, kInitialResults);
  }
}

// Tests that out-of-range max_length values fall back to the default so that
// the extracted value never exceeds FormFieldData::kDefaultMaxLength.
TEST_F(AutofillUtilTest, ExtractFormFieldData_MaxLength) {
  const scoped_refptr<autofill::FieldDataManager> field_data_manager =
      base::MakeRefCounted<autofill::FieldDataManager>();

  const struct {
    std::optional<double> max_length;
    uint64_t expected;
  } kCases[] = {
      {std::nullopt, autofill::FormFieldData::kDefaultMaxLength},
      {-1.0, autofill::FormFieldData::kDefaultMaxLength},
      {0.0, 0u},
      {10.0, 10u},
      {1e15, autofill::FormFieldData::kDefaultMaxLength},
  };
  for (const auto& test : kCases) {
    SCOPED_TRACE(testing::Message()
                 << "Testing max_length: "
                 << (test.max_length ? base::NumberToString(*test.max_length)
                                     : "std::nullopt"));

    base::DictValue field;
    // Set mandatory field attributes.
    field.Set("name", base::Value("name"));
    field.Set("form_control_type", base::Value("text"));
    if (test.max_length) {
      field.Set("max_length", base::Value(*test.max_length));
    }

    autofill::FormFieldData field_data;
    ASSERT_TRUE(autofill::ExtractFormFieldData(field, *field_data_manager,
                                               &field_data));
    EXPECT_EQ(test.expected, field_data.max_length());
    EXPECT_LE(field_data.max_length(),
              autofill::FormFieldData::kDefaultMaxLength);
  }
}

// Test that the properties mask is extracted from the form field data.
TEST_F(AutofillUtilTest, ExtractFormFieldData_PropertiesMask) {
  base::DictValue field;
  // Set mandatory field attributes.
  field.Set("name", base::Value("email"));
  field.Set("form_control_type", base::Value("text"));

  // Set field attribute to get mask.
  field.Set("renderer_id", base::Value("1"));

  const scoped_refptr<FieldDataManager> field_data_manager =
      base::MakeRefCounted<FieldDataManager>();
  // Set test field property as user typed.
  field_data_manager->UpdateFieldDataMap(FieldRendererId(1), u"my@mail",
                                         FieldPropertiesFlags::kUserTyped);

  FormFieldData field_data;
  ExtractFormFieldData(field, *field_data_manager, &field_data);

  EXPECT_EQ(FieldRendererId(1), field_data.renderer_id());
  EXPECT_EQ(1, field_data.form_control_ax_id());
  EXPECT_EQ(u"my@mail", field_data.user_input());
  EXPECT_EQ(FieldPropertiesFlags::kUserTyped, field_data.properties_mask());
}

// Tests various aspects of converting hex IDs equivalent to those generated by
// JavaScript into UnguessableTokens.
TEST_F(AutofillUtilTest, DeserializeTokens) {
  // Should work with a 32-character (128-bit) hex string. Also test that
  // hex conversion is robust to upper/lower case.
  std::optional<base::UnguessableToken> token =
      DeserializeJavaScriptFrameId("0123456789abcdef0123456789ABCDEF");
  ASSERT_TRUE(token.has_value());
  EXPECT_EQ("0123456789abcdef0123456789abcdef",
            base::ToLowerASCII(token->ToString()));

  // Should fail if the string has the wrong length
  token = DeserializeJavaScriptFrameId(std::string(4, '1'));
  EXPECT_FALSE(token.has_value());
  token = DeserializeJavaScriptFrameId(std::string(34, 'f'));
  EXPECT_FALSE(token.has_value());

  // Should fail if the string isn't hex
  token = DeserializeJavaScriptFrameId(std::string(32, '?'));
  EXPECT_FALSE(token.has_value());
}

// Test that the child frames is extracted from the form field data.
TEST_F(AutofillUtilTest, ExtractRemoteFrameToken) {
  base::DictValue wellformed1;
  wellformed1.Set("token", base::Value("beefbeefbeefbeefcafecafecafecafe"));
  wellformed1.Set("predecessor", base::Value(64));

  EXPECT_THAT(
      ExtractRemoteFrameTokenForTest(wellformed1),
      Optional(AllOf(Field(&FrameTokenWithPredecessor::token,
                           VariantWith<RemoteFrameToken>(ResultOf(
                               [](const RemoteFrameToken& t) {
                                 return base::ToLowerASCII(t.ToString());
                               },
                               "beefbeefbeefbeefcafecafecafecafe"))),
                     Field(&FrameTokenWithPredecessor::predecessor, 64))));

  base::DictValue malformed1;
  malformed1.Set("garbage", base::Value("garbage"));
  EXPECT_EQ(ExtractRemoteFrameTokenForTest(malformed1), std::nullopt);

  base::DictValue malformed2;
  malformed2.Set("token", base::Value("garbage"));
  EXPECT_EQ(ExtractRemoteFrameTokenForTest(malformed2), std::nullopt);

  base::DictValue malformed3;
  malformed3.Set("token", base::Value("beefbeefbeefbeefcafecafecafecafe"));
  malformed3.Set("predecessor", base::Value("garbage"));
  EXPECT_EQ(ExtractRemoteFrameTokenForTest(malformed3), std::nullopt);

  // Test that -1 is the only negative number supported for `predecessor`.
  base::DictValue wellformed2 = wellformed1.Clone();
  wellformed2.Set("predecessor", base::Value(-1));
  EXPECT_NE(ExtractRemoteFrameTokenForTest(wellformed2), std::nullopt);

  base::DictValue malformed4 = wellformed1.Clone();
  malformed4.Set("predecessor", base::Value(-5));
  EXPECT_EQ(ExtractRemoteFrameTokenForTest(malformed4), std::nullopt);
}

// Tests that ExtractChildFrames() only accepts predecessors that in ascending
// order.
TEST_F(AutofillUtilTest, ExtractChildFrames_PredecessorsMustBeSorted) {
  auto create_child = [](std::string token, int predecessor) {
    base::DictValue child;
    child.Set("token", base::Value(std::move(token)));
    child.Set("predecessor", base::Value(predecessor));
    return child;
  };
  auto create_children = [](auto&&... children) {
    base::ListValue list;
    (list.Append(std::move(children)), ...);
    return list;
  };

  base::DictValue form;
  // Large enough for all predecessors below to refer to a field.
  static constexpr size_t kNumFields = 100;
  EXPECT_THAT(ExtractChildFramesForTest(form, kNumFields), IsEmpty());

  form.Set("child_frames", base::ListValue());
  EXPECT_THAT(ExtractChildFramesForTest(form, kNumFields), IsEmpty());

  form.Set("child_frames", create_children());
  EXPECT_THAT(ExtractChildFramesForTest(form, kNumFields), IsEmpty());

  form.Set("child_frames", create_children(create_child(
                               "aeefbeefbeefbeefcafecafecafecafe", 12)));
  EXPECT_THAT(ExtractChildFramesForTest(form, kNumFields), SizeIs(1));

  form.Set(
      "child_frames",
      create_children(create_child("aeefbeefbeefbeefcafecafecafecafe", 12),
                      create_child("beefbeefbeefbeefcafecafecafecafe", 23)));
  EXPECT_THAT(ExtractChildFramesForTest(form, kNumFields), SizeIs(2));

  form.Set(
      "child_frames",
      create_children(create_child("aeefbeefbeefbeefcafecafecafecafe", -1),
                      create_child("beefbeefbeefbeefcafecafecafecafe", 12),
                      create_child("ceefbeefbeefbeefcafecafecafecafe", 23)));
  EXPECT_THAT(ExtractChildFramesForTest(form, kNumFields), SizeIs(3));

  form.Set(
      "child_frames",
      create_children(create_child("aeefbeefbeefbeefcafecafecafecafe", 99),
                      create_child("beefbeefbeefbeefcafecafecafecafe", 1)));
  EXPECT_THAT(ExtractChildFramesForTest(form, kNumFields), IsEmpty());
}

// Tests that ExtractChildFrames() only accepts predecessors that are -1 or the
// index of a field of the form.
TEST_F(AutofillUtilTest, ExtractChildFrames_PredecessorsMustBeFieldIndices) {
  auto create_form = [](std::initializer_list<int> predecessors) {
    base::ListValue children;
    for (int predecessor : predecessors) {
      base::DictValue child;
      child.Set("token", "beefbeefbeefbeefcafecafecafecafe");
      child.Set("predecessor", predecessor);
      children.Append(std::move(child));
    }
    base::DictValue form;
    form.Set("child_frames", std::move(children));
    return form;
  };

  // -1 is valid even if the form has no fields.
  EXPECT_THAT(ExtractChildFramesForTest(create_form({-1}), 0), SizeIs(1));
  EXPECT_THAT(ExtractChildFramesForTest(create_form({0}), 0), IsEmpty());

  // The last valid predecessor is the index of the last field.
  EXPECT_THAT(ExtractChildFramesForTest(create_form({-1, 0, 2}), 3), SizeIs(3));
  EXPECT_THAT(ExtractChildFramesForTest(create_form({3}), 3), IsEmpty());
  EXPECT_THAT(ExtractChildFramesForTest(
                  create_form({std::numeric_limits<int>::max()}), 3),
              IsEmpty());

  // A single out-of-range predecessor invalidates all child frames.
  EXPECT_THAT(ExtractChildFramesForTest(create_form({-1, 0, 3}), 3), IsEmpty());
}

// Tests that ExtractFormData() validates the predecessors of the child frames
// against the fields of the form.
TEST_F(AutofillUtilTest, ExtractFormData_ChildFramePredecessorOutOfRange) {
  const std::string frame_id = "11111111111111111111111111111111";
  auto extract_child_frames = [&](int predecessor) {
    base::DictValue form_dict;
    form_dict.Set("name", "form_name");
    form_dict.Set("origin", "https://example.com");
    form_dict.Set("host_frame", frame_id);
    base::ListValue fields;
    base::DictValue field;
    field.Set("name", "field_name");
    field.Set("form_control_type", "text");
    fields.Append(std::move(field));
    form_dict.Set("fields", std::move(fields));
    base::ListValue children;
    base::DictValue child;
    child.Set("token", "beefbeefbeefbeefcafecafecafecafe");
    child.Set("predecessor", predecessor);
    children.Append(std::move(child));
    form_dict.Set("child_frames", std::move(children));

    auto field_data_manager = base::MakeRefCounted<FieldDataManager>();
    base::expected<FormData, ExtractFormDataFailure> result = ExtractFormData(
        form_dict, /*form_name_filter=*/std::nullopt,
        GURL("https://example.com"),
        url::Origin::Create(GURL("https://example.com")),
        GURL("https://example.com"), *field_data_manager, frame_id);
    EXPECT_TRUE(result.has_value());
    return result.has_value() ? result.value().child_frames()
                              : std::vector<FrameTokenWithPredecessor>();
  };

  // The form has one field, so only -1 and 0 are valid predecessors.
  EXPECT_THAT(extract_child_frames(-1), SizeIs(1));
  EXPECT_THAT(extract_child_frames(0), SizeIs(1));
  EXPECT_THAT(extract_child_frames(1), IsEmpty());
  EXPECT_THAT(extract_child_frames(std::numeric_limits<int>::max()), IsEmpty());
}

// Test fixture for `IsContextSecureForWebState()` with a `FakeWebState`,
// `FakeNavigationManager`, and `SafeBrowsingUrlAllowList`.
class IsContextSecureForWebStateTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    SafeBrowsingUrlAllowList::CreateForWebState(&web_state_);
    web_state_.SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
  }

  web::FakeNavigationManager* navigation_manager() {
    return static_cast<web::FakeNavigationManager*>(
        web_state_.GetNavigationManager());
  }

  std::unique_ptr<web::NavigationItem> CreateItem(const GURL& url,
                                                  bool is_https) {
    auto item = web::NavigationItem::Create();
    item->SetURL(url);
    if (is_https) {
      item->GetSSL().security_style = web::SECURITY_STYLE_AUTHENTICATED;
      item->GetSSL().certificate = net::X509Certificate::CreateFromBytes(
          net::x509_util::CreateUnusableCert("CN=Test"));
      EXPECT_TRUE(item->GetSSL().certificate);
    } else {
      item->GetSSL().security_style = web::SECURITY_STYLE_UNAUTHENTICATED;
    }
    return item;
  }

  web::NavigationItem* SetCommittedItem(const GURL& url, bool is_https) {
    auto item = CreateItem(url, is_https);
    navigation_manager()->SetLastCommittedItem(item.get());
    committed_item_ = std::move(item);
    return committed_item_.get();
  }

  void SetVisibleItem(const GURL& url, bool is_https) {
    auto item = CreateItem(url, is_https);
    navigation_manager()->SetVisibleItem(item.get());
    visible_item_ = std::move(item);
  }

  void SetNavigationAllowed(const GURL& url,
                            safe_browsing::SBThreatType threat) {
    SafeBrowsingUrlAllowList::FromWebState(&web_state_)
        ->AllowUnsafeNavigations(url, threat);
  }

  // Declared before `web_state_` so items outlive the `FakeNavigationManager`.
  std::unique_ptr<web::NavigationItem> committed_item_;
  std::unique_ptr<web::NavigationItem> visible_item_;
  web::FakeWebState web_state_;
};

// Tests `IsContextSecureForWebState()` for missing committed items, HTTP,
// localhost, valid HTTPS, and HTTPS with a certificate error.
TEST_F(IsContextSecureForWebStateTest, BasicSecurityStates) {
  EXPECT_FALSE(IsContextSecureForWebState(&web_state_));

  SetCommittedItem(GURL("http://example.test"), /*is_https=*/false);
  EXPECT_FALSE(IsContextSecureForWebState(&web_state_));

  SetCommittedItem(GURL("http://127.0.0.1/"), /*is_https=*/false);
  EXPECT_TRUE(IsContextSecureForWebState(&web_state_));

  web::NavigationItem* broken_localhost_item =
      SetCommittedItem(GURL("https://127.0.0.1/"), /*is_https=*/true);
  broken_localhost_item->GetSSL().security_style =
      web::SECURITY_STYLE_AUTHENTICATION_BROKEN;
  broken_localhost_item->GetSSL().cert_status =
      net::CERT_STATUS_AUTHORITY_INVALID;
  EXPECT_TRUE(IsContextSecureForWebState(&web_state_));

  web::NavigationItem* https_item =
      SetCommittedItem(GURL("https://example.test"), /*is_https=*/true);
  EXPECT_TRUE(IsContextSecureForWebState(&web_state_));

  https_item->GetSSL().security_style =
      web::SECURITY_STYLE_AUTHENTICATION_BROKEN;
  https_item->GetSSL().cert_status = net::CERT_STATUS_AUTHORITY_INVALID;
  EXPECT_FALSE(IsContextSecureForWebState(&web_state_));
}

// Tests that `IsContextSecureForWebState()` returns true for valid HTTPS when
// no `SafeBrowsingUrlAllowList` is attached to the `WebState`.
TEST_F(IsContextSecureForWebStateTest, ValidHttpsWithoutAllowList) {
  auto item = CreateItem(GURL("https://example.test"), /*is_https=*/true);
  web::FakeWebState web_state_without_allow_list;
  auto nav_manager = std::make_unique<web::FakeNavigationManager>();
  nav_manager->SetLastCommittedItem(item.get());
  web_state_without_allow_list.SetNavigationManager(std::move(nav_manager));

  EXPECT_TRUE(IsContextSecureForWebState(&web_state_without_allow_list));
}

// Tests that `IsContextSecureForWebState()` returns false when the committed
// item has `security_state::DANGEROUS` for both allowed and pending unsafe
// navigations, including on localhost.
TEST_F(IsContextSecureForWebStateTest, DangerousSecurityLevelReturnsFalse) {
  const GURL https_url("https://example.test");
  SetCommittedItem(https_url, /*is_https=*/true);
  SetNavigationAllowed(
      https_url, safe_browsing::SBThreatType::SB_THREAT_TYPE_URL_UNWANTED);
  EXPECT_FALSE(IsContextSecureForWebState(&web_state_));

  const GURL other_url("https://other.test");
  SetCommittedItem(other_url, /*is_https=*/true);
  SafeBrowsingUrlAllowList::FromWebState(&web_state_)
      ->AddPendingUnsafeNavigationDecision(
          other_url, safe_browsing::SBThreatType::SB_THREAT_TYPE_URL_UNWANTED);
  EXPECT_FALSE(IsContextSecureForWebState(&web_state_));

  const GURL localhost_url("http://127.0.0.1/");
  SetCommittedItem(localhost_url, /*is_https=*/false);
  SetNavigationAllowed(
      localhost_url, safe_browsing::SBThreatType::SB_THREAT_TYPE_URL_UNWANTED);
  EXPECT_FALSE(IsContextSecureForWebState(&web_state_));
}

// Tests that `IsContextSecureForWebState()` evaluates the committed item rather
// than the visible item in both directions.
TEST_F(IsContextSecureForWebStateTest, UsesCommittedItemOverVisibleItem) {
  const GURL flagged_url("https://example.test");
  const GURL clean_url("https://other.test");
  SetNavigationAllowed(
      flagged_url, safe_browsing::SBThreatType::SB_THREAT_TYPE_URL_UNWANTED);

  SetCommittedItem(flagged_url, /*is_https=*/true);
  SetVisibleItem(clean_url, /*is_https=*/true);
  EXPECT_FALSE(IsContextSecureForWebState(&web_state_));

  SetCommittedItem(clean_url, /*is_https=*/true);
  SetVisibleItem(flagged_url, /*is_https=*/true);
  EXPECT_TRUE(IsContextSecureForWebState(&web_state_));
}

// Tests that `IsContextSecureForWebState()` returns false when `WebState` has
// no `NavigationManager`.
TEST_F(IsContextSecureForWebStateTest, MissingNavigationManagerReturnsFalse) {
  const web::FakeWebState web_state_without_nav_manager;
  EXPECT_FALSE(IsContextSecureForWebState(&web_state_without_nav_manager));
}

// `FakeWebState` subclass that lets tests simulate `IsBeingDestroyed()` and
// asserts `GetWebFramesManager()` is not queried while crashed or destroying.
class GuardedFakeWebState : public web::FakeWebState {
 public:
  bool IsBeingDestroyed() const override { return is_being_destroyed_; }

  web::WebFramesManager* GetWebFramesManager(web::ContentWorld world) override {
    EXPECT_FALSE(is_being_destroyed_);
    EXPECT_FALSE(IsCrashed());
    return web::FakeWebState::GetWebFramesManager(world);
  }

  void set_is_being_destroyed(bool is_being_destroyed) {
    is_being_destroyed_ = is_being_destroyed;
  }

 private:
  bool is_being_destroyed_ = false;
};

// Tests that `GetWebFramesManagerForAutofillFrame()` handles null `WebState`,
// empty frame IDs, wrong content worlds, and missing vs. live frames.
TEST_F(AutofillUtilTest, GetWebFramesManagerForAutofillFrame) {
  EXPECT_EQ(nullptr, GetWebFramesManagerForAutofillFrame(
                         nullptr, web::kMainFakeFrameId));

  web::FakeWebState web_state;
  const web::ContentWorld autofill_world =
      ContentWorldForAutofillJavascriptFeatures();
  const web::ContentWorld other_world =
      autofill_world == web::ContentWorld::kIsolatedWorld
          ? web::ContentWorld::kPageContentWorld
          : web::ContentWorld::kIsolatedWorld;

  // Frame exists only in a non-Autofill content world and Autofill has no
  // `WebFramesManager`.
  auto other_manager = std::make_unique<web::FakeWebFramesManager>();
  other_manager->AddWebFrame(web::FakeWebFrame::CreateMainWebFrame());
  other_manager->AddWebFrame(web::FakeWebFrame::CreateChildWebFrame());
  web_state.SetWebFramesManager(other_world, std::move(other_manager));
  EXPECT_EQ(nullptr, GetWebFramesManagerForAutofillFrame(
                         &web_state, web::kMainFakeFrameId));

  // Install Autofill's `WebFramesManager` with only the main frame.
  auto autofill_manager = std::make_unique<web::FakeWebFramesManager>();
  web::FakeWebFramesManager* autofill_manager_ptr = autofill_manager.get();
  autofill_manager->AddWebFrame(web::FakeWebFrame::CreateMainWebFrame());
  web_state.SetWebFramesManager(autofill_world, std::move(autofill_manager));

  EXPECT_EQ(nullptr, GetWebFramesManagerForAutofillFrame(&web_state, ""));
  // Missing from Autofill's world even though present in `other_world`.
  EXPECT_EQ(nullptr, GetWebFramesManagerForAutofillFrame(
                         &web_state, web::kChildFakeFrameId));
  EXPECT_EQ(autofill_manager_ptr, GetWebFramesManagerForAutofillFrame(
                                      &web_state, web::kMainFakeFrameId));
}

// Tests that `GetWebFramesManagerForAutofillFrame()` returns `nullptr` without
// querying `GetWebFramesManager()` when `WebState` is crashed or destroying.
TEST_F(AutofillUtilTest,
       GetWebFramesManagerForAutofillFrameSkipsCrashedOrDestroyingWebState) {
  GuardedFakeWebState web_state;
  auto autofill_manager = std::make_unique<web::FakeWebFramesManager>();
  web::FakeWebFramesManager* autofill_manager_ptr = autofill_manager.get();
  autofill_manager->AddWebFrame(web::FakeWebFrame::CreateMainWebFrame());
  web_state.SetWebFramesManager(ContentWorldForAutofillJavascriptFeatures(),
                                std::move(autofill_manager));

  web_state.SetIsCrashed(true);
  EXPECT_EQ(nullptr, GetWebFramesManagerForAutofillFrame(
                         &web_state, web::kMainFakeFrameId));
  web_state.SetIsCrashed(false);
  EXPECT_EQ(autofill_manager_ptr, GetWebFramesManagerForAutofillFrame(
                                      &web_state, web::kMainFakeFrameId));

  web_state.set_is_being_destroyed(true);
  EXPECT_EQ(nullptr, GetWebFramesManagerForAutofillFrame(
                         &web_state, web::kMainFakeFrameId));
}

}  // namespace

}  // namespace autofill
