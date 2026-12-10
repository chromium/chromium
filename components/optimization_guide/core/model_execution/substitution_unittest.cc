// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/substitution.h"

#include <cstdint>
#include <initializer_list>
#include <sstream>

#include "base/logging.h"
#include "base/test/test.pb.h"
#include "base/values.h"
#include "components/optimization_guide/core/model_execution/configs/substitution_builder.h"
#include "components/optimization_guide/core/model_execution/multimodal_message.h"
#include "components/optimization_guide/core/model_execution/on_device_model_execution_proto_descriptors.h"
#include "components/optimization_guide/core/model_execution/test/feature_config_builder.h"
#include "components/optimization_guide/core/model_execution/test/request_builder.h"
#include "components/optimization_guide/proto/descriptors.pb.h"
#include "components/optimization_guide/proto/features/compose.pb.h"
#include "components/optimization_guide/proto/features/example_for_testing.pb.h"
#include "components/optimization_guide/proto/features/history_answer.pb.h"
#include "components/optimization_guide/proto/features/prompt_api.pb.h"
#include "components/optimization_guide/proto/substitution.pb.h"
#include "services/on_device_model/ml/chrome_ml_audio_buffer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace optimization_guide {

namespace {

using ::google::protobuf::RepeatedPtrField;

using Substitutions = RepeatedPtrField<proto::SubstitutedString>;

class SubstitutionTest : public testing::Test {
 public:
  SubstitutionTest() = default;
  ~SubstitutionTest() override = default;
};

// ComposeRequest::page_metadata.page_title
auto PageTitleField() {
  return ProtoField({3, 2});
}
// ComposeRequest::rewrite_params.tone
auto ToneField() {
  return ProtoField({8, 2});
}
// ComposeRequest::rewrite_params.length
auto LengthField() {
  return ProtoField({8, 3});
}
// HistoryAnswerRequest::passages (field 2)
auto PassagesField() {
  return ProtoField({2});
}
// Passage::passage_id (field 3)
auto PassageId() {
  return ProtoField({3});
}
// Passage::text (field 1)
auto PassageText() {
  return ProtoField({1});
}

// PromptApiRequest::prompts
auto InitialPromptsField() {
  return ProtoField({1});
}
// PromptApiRequest::current_prompts
auto PromptHistoryField() {
  return ProtoField({2});
}
// PromptApiRequest::current_prompts
auto CurrentPromptField() {
  return ProtoField({3});
}
// PromptApiPrompt::role
auto RoleField() {
  return ProtoField({1});
}
// PromptApiPrompt::content
auto ContentField() {
  return ProtoField({2});
}

auto Condition(proto::ProtoField&& p,
               proto::OperatorType op,
               proto::Value&& val) {
  proto::Condition c;
  *c.mutable_proto_field() = std::move(p);
  c.set_operator_type(op);
  *c.mutable_value() = std::move(val);
  return c;
}

auto ConditionList(proto::ConditionEvaluationType t,
                   std::initializer_list<proto::Condition> conds) {
  proto::ConditionList l;
  l.set_condition_evaluation_type(t);
  for (const auto& cond : conds) {
    *l.add_conditions() = std::move(cond);
  }
  return l;
}

// A simple expression that evaluates to "Cond: {name} {matched/not_matched} ".
auto ConditionCheckExpr(const std::string& cond_name,
                        proto::ConditionList&& cond_list) {
  proto::SubstitutedString expr;
  expr.set_string_template("Cond: %s %s ");
  expr.add_substitutions()->add_candidates()->set_raw_string(cond_name);
  auto* sub = expr.add_substitutions();
  auto* c = sub->add_candidates();
  c->set_raw_string("matched");
  *c->mutable_conditions() = std::move(cond_list);
  sub->add_candidates()->set_raw_string("not_matched");
  return expr;
}

auto EnumCaseConditionList(proto::ProtoField&& field, auto v) {
  return ConditionList(
      proto::CONDITION_EVALUATION_TYPE_OR,
      {
          Condition(std::move(field), proto::OPERATOR_TYPE_EQUAL_TO,
                    Int32Proto(static_cast<uint32_t>(v))),
      });
}

proto::PromptApiPrompt RolePrompt(proto::PromptApiRole role,
                                  std::string content) {
  proto::PromptApiPrompt prompt;
  prompt.set_role(role);
  prompt.set_text(content);
  return prompt;
}

proto::SubstitutedString ResolvePromptApiPrompt() {
  proto::SubstitutedString prompt_expr;
  prompt_expr.set_string_template("%s%s%s");
  {
    auto* role = prompt_expr.add_substitutions();
    auto* sys = role->add_candidates();
    *sys->mutable_conditions() =
        EnumCaseConditionList(RoleField(), proto::PROMPT_API_ROLE_SYSTEM);
    sys->set_control_token(proto::CONTROL_TOKEN_SYSTEM);
    auto* user = role->add_candidates();
    *user->mutable_conditions() =
        EnumCaseConditionList(RoleField(), proto::PROMPT_API_ROLE_USER);
    user->set_control_token(proto::CONTROL_TOKEN_USER);
    auto* assistant = role->add_candidates();
    assistant->set_control_token(proto::CONTROL_TOKEN_MODEL);
  }
  *prompt_expr.add_substitutions()->add_candidates()->mutable_proto_field() =
      ContentField();
  prompt_expr.add_substitutions()->add_candidates()->set_control_token(
      proto::CONTROL_TOKEN_END);
  return prompt_expr;
}

auto PromptApiConfig() {
  google::protobuf::RepeatedPtrField<proto::SubstitutedString> subs;
  auto* root = subs.Add();
  root->set_string_template("%s%s%s%s");
  {
    auto* range =
        root->add_substitutions()->add_candidates()->mutable_range_expr();
    *range->mutable_proto_field() = InitialPromptsField();
    *range->mutable_expr() = ResolvePromptApiPrompt();
  }
  {
    auto* range =
        root->add_substitutions()->add_candidates()->mutable_range_expr();
    *range->mutable_proto_field() = PromptHistoryField();
    *range->mutable_expr() = ResolvePromptApiPrompt();
  }
  {
    auto* range =
        root->add_substitutions()->add_candidates()->mutable_range_expr();
    *range->mutable_proto_field() = CurrentPromptField();
    *range->mutable_expr() = ResolvePromptApiPrompt();
  }
  root->add_substitutions()->add_candidates()->set_control_token(
      proto::CONTROL_TOKEN_MODEL);
  return subs;
}

TEST_F(SubstitutionTest, RawString) {
  google::protobuf::RepeatedPtrField<proto::SubstitutedString> subs;
  auto* substitution = subs.Add();
  substitution->set_string_template("hello this is a %%%s%%");
  substitution->add_substitutions()->add_candidates()->set_raw_string("test");

  base::test::TestMessage request;
  request.set_test("some test");
  auto result = CreateSubstitutions(MultimodalMessageReadView(request), subs);

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->ToString(), "hello this is a %test%");
  EXPECT_FALSE(result->should_ignore_input_context);
}

// Evaluate an expression over a list of passages.
// The substititon should produce a string like "Tabs: E,E,"
// Where "E" is the 'expr' evaluated over the list of passages.
proto::SubstitutedString PassagesExpr(const proto::StringSubstitution& expr) {
  proto::SubstitutedString root;
  root.set_string_template("Tabs: %s");
  auto* range =
      root.add_substitutions()->add_candidates()->mutable_range_expr();
  *range->mutable_proto_field() = PassagesField();

  auto* substitution = range->mutable_expr();
  substitution->set_string_template("%s,");
  substitution->add_substitutions()->MergeFrom(expr);

  return root;
}

// Make a simple request with two passages.
proto::HistoryAnswerRequest TwoPassageRequest() {
  proto::HistoryAnswerRequest request;
  auto* passages = request.mutable_passages();
  {
    auto* p1 = passages->Add();
    p1->set_text("tabA");
    p1->set_passage_id("10");
  }
  {
    auto* p2 = passages->Add();
    p2->set_text("tabB");
    p2->set_passage_id("20");
  }
  return request;
}

TEST_F(SubstitutionTest, ControlTokens) {
  google::protobuf::RepeatedPtrField<proto::SubstitutedString> subs;
  auto* substitution = subs.Add();
  substitution->set_string_template("%s%s%s%s");
  substitution->add_substitutions()->add_candidates()->set_control_token(
      proto::CONTROL_TOKEN_SYSTEM);
  substitution->add_substitutions()->add_candidates()->set_control_token(
      proto::CONTROL_TOKEN_MODEL);
  substitution->add_substitutions()->add_candidates()->set_control_token(
      proto::CONTROL_TOKEN_USER);
  substitution->add_substitutions()->add_candidates()->set_control_token(
      proto::CONTROL_TOKEN_END);

  base::test::TestMessage request;
  request.set_test("some test");
  auto result = CreateSubstitutions(MultimodalMessageReadView(request), subs);

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->ToString(), "<system><model><user><end>");
  EXPECT_FALSE(result->should_ignore_input_context);
}

TEST_F(SubstitutionTest, BadTemplate) {
  google::protobuf::RepeatedPtrField<proto::SubstitutedString> subs;
  auto* substitution = subs.Add();
  substitution->set_string_template("hello this is a %s%");
  substitution->add_substitutions()->add_candidates()->set_raw_string("test");

  base::test::TestMessage request;
  request.set_test("some test");
  auto result = CreateSubstitutions(MultimodalMessageReadView(request), subs);

  ASSERT_FALSE(result.has_value());
}

TEST_F(SubstitutionTest, ProtoField) {
  google::protobuf::RepeatedPtrField<proto::SubstitutedString> subs;
  auto* substitution = subs.Add();
  substitution->set_string_template("hello this is a test: %s %s");
  substitution->set_should_ignore_input_context(true);
  *substitution->add_substitutions()->add_candidates()->mutable_proto_field() =
      PageTitleField();
  *substitution->add_substitutions()->add_candidates()->mutable_proto_field() =
      UserInputField();

  proto::ComposeRequest request;
  request.mutable_page_metadata()->set_page_title("nested");
  request.mutable_generate_params()->set_user_input("inner type");
  auto result = CreateSubstitutions(MultimodalMessageReadView(request), subs);

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->ToString(), "hello this is a test: nested inner type");
  EXPECT_TRUE(result->should_ignore_input_context);
}

TEST_F(SubstitutionTest, BadProtoField) {
  google::protobuf::RepeatedPtrField<proto::SubstitutedString> subs;
  auto* substitution = subs.Add();
  substitution->set_string_template("hello this is a test: %s");
  *substitution->add_substitutions()->add_candidates()->mutable_proto_field() =
      ProtoField({10000});

  proto::ComposeRequest request;
  request.mutable_page_metadata()->set_page_title("nested");

  auto result = CreateSubstitutions(MultimodalMessageReadView(request), subs);

  EXPECT_FALSE(result);
}

TEST_F(SubstitutionTest, Conditions) {
  proto::ComposeRequest request;
  // COMPOSE_LONGER == 2
  request.mutable_rewrite_params()->set_length(proto::COMPOSE_LONGER);
  // rewrite_params.tone is implicitly 0 / UNSPECIFIED_TONE

  // True conditions
  const auto length_is_2 =
      Condition(LengthField(), proto::OPERATOR_TYPE_EQUAL_TO, Int32Proto(2));
  const auto tone_not_1 =
      Condition(ToneField(), proto::OPERATOR_TYPE_NOT_EQUAL_TO, Int32Proto(1));

  // False conditions
  const auto length_is_1 =
      Condition(LengthField(), proto::OPERATOR_TYPE_EQUAL_TO, Int32Proto(1));
  const auto tone_is_1 =
      Condition(ToneField(), proto::OPERATOR_TYPE_EQUAL_TO, Int32Proto(1));

  google::protobuf::RepeatedPtrField<proto::SubstitutedString> subs;
  *subs.Add() = ConditionCheckExpr(
      "false_or_false", ConditionList(proto::CONDITION_EVALUATION_TYPE_OR,
                                      {tone_is_1, length_is_1}));
  *subs.Add() = ConditionCheckExpr(
      "false_or_true", ConditionList(proto::CONDITION_EVALUATION_TYPE_OR,
                                     {tone_is_1, length_is_2}));
  *subs.Add() = ConditionCheckExpr(
      "false_and_true", ConditionList(proto::CONDITION_EVALUATION_TYPE_AND,
                                      {length_is_1, tone_not_1}));
  *subs.Add() = ConditionCheckExpr(
      "true_and_true", ConditionList(proto::CONDITION_EVALUATION_TYPE_AND,
                                     {length_is_2, tone_not_1}));

  auto* dropped_expr = subs.Add();
  dropped_expr->set_string_template("dropped_expr");
  dropped_expr->set_should_ignore_input_context(true);
  *dropped_expr->mutable_conditions() =
      ConditionList(proto::CONDITION_EVALUATION_TYPE_AND, {length_is_1});

  auto* kept_expr = subs.Add();
  kept_expr->set_string_template("kept_expr");
  *kept_expr->mutable_conditions() =
      ConditionList(proto::CONDITION_EVALUATION_TYPE_AND, {length_is_2});

  auto result = CreateSubstitutions(MultimodalMessageReadView(request), subs);

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->ToString(),
            "Cond: false_or_false not_matched "
            "Cond: false_or_true matched "
            "Cond: false_and_true not_matched "
            "Cond: true_and_true matched "
            "kept_expr");
  EXPECT_FALSE(result->should_ignore_input_context);
}

TEST_F(SubstitutionTest, RepeatedRawField) {
  google::protobuf::RepeatedPtrField<proto::SubstitutedString> subs;
  {
    proto::StringSubstitution expr;
    expr.add_candidates()->set_raw_string("E");
    subs.Add()->MergeFrom(PassagesExpr(expr));
  }
  proto::HistoryAnswerRequest request = TwoPassageRequest();
  auto result = CreateSubstitutions(MultimodalMessageReadView(request), subs);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->ToString(), "Tabs: E,E,");
  EXPECT_FALSE(result->should_ignore_input_context);
}

TEST_F(SubstitutionTest, RepeatedProtoField) {
  google::protobuf::RepeatedPtrField<proto::SubstitutedString> subs;
  {
    proto::StringSubstitution expr;
    *expr.add_candidates()->mutable_proto_field() = PassageText();
    subs.Add()->MergeFrom(PassagesExpr(expr));
  }
  proto::HistoryAnswerRequest request = TwoPassageRequest();
  auto result = CreateSubstitutions(MultimodalMessageReadView(request), subs);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->ToString(), "Tabs: tabA,tabB,");
  EXPECT_FALSE(result->should_ignore_input_context);
}

TEST_F(SubstitutionTest, RepeatedZeroBasedIndexField) {
  google::protobuf::RepeatedPtrField<proto::SubstitutedString> subs;
  {
    proto::StringSubstitution expr;
    expr.add_candidates()->mutable_index_expr();
    subs.Add()->MergeFrom(PassagesExpr(expr));
  }
  proto::HistoryAnswerRequest request = TwoPassageRequest();
  auto result = CreateSubstitutions(MultimodalMessageReadView(request), subs);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->ToString(), "Tabs: 0,1,");
  EXPECT_FALSE(result->should_ignore_input_context);
}

TEST_F(SubstitutionTest, RepeatedOneBasedIndexField) {
  google::protobuf::RepeatedPtrField<proto::SubstitutedString> subs;
  {
    proto::StringSubstitution expr;
    expr.add_candidates()->mutable_index_expr()->set_one_based(true);
    subs.Add()->MergeFrom(PassagesExpr(expr));
  }
  proto::HistoryAnswerRequest request = TwoPassageRequest();
  auto result = CreateSubstitutions(MultimodalMessageReadView(request), subs);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->ToString(), "Tabs: 1,2,");
  EXPECT_FALSE(result->should_ignore_input_context);
}

TEST_F(SubstitutionTest, RepeatedCondition) {
  google::protobuf::RepeatedPtrField<proto::SubstitutedString> subs;
  {
    proto::StringSubstitution expr;
    auto* c1 = expr.add_candidates();
    auto* c2 = expr.add_candidates();
    c1->set_raw_string("Ten");
    *c1->mutable_conditions() = ConditionList(
        proto::CONDITION_EVALUATION_TYPE_OR,
        {
            Condition(PassageId(), proto::OPERATOR_TYPE_EQUAL_TO, StrProto("10")),
        });
    c2->set_raw_string("NotTen");
    subs.Add()->MergeFrom(PassagesExpr(expr));
  }
  proto::HistoryAnswerRequest request = TwoPassageRequest();
  auto result = CreateSubstitutions(MultimodalMessageReadView(request), subs);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->ToString(), "Tabs: Ten,NotTen,");
  EXPECT_FALSE(result->should_ignore_input_context);
}

TEST_F(SubstitutionTest, PromptApiNShot) {
  // https://github.com/explainers-by-googlers/prompt-api?tab=readme-ov-file#n-shot-prompting
  proto::PromptApiRequest request;
  *request.add_initial_prompts() =
      RolePrompt(proto::PROMPT_API_ROLE_SYSTEM,
                 "Predict up to 5 emojis as a response to a "
                 "comment. Output emojis, comma-separated.");
  *request.add_initial_prompts() =
      RolePrompt(proto::PROMPT_API_ROLE_USER, "This is amazing!");
  *request.add_initial_prompts() =
      RolePrompt(proto::PROMPT_API_ROLE_ASSISTANT, "❤️, ➕");
  *request.add_initial_prompts() =
      RolePrompt(proto::PROMPT_API_ROLE_USER, "LGTM");
  *request.add_initial_prompts() =
      RolePrompt(proto::PROMPT_API_ROLE_ASSISTANT, "👍, 🚢");
  *request.add_current_prompts() =
      RolePrompt(proto::PROMPT_API_ROLE_USER, "Back to the drawing board");
  auto result = CreateSubstitutions(MultimodalMessageReadView(request),
                                    PromptApiConfig());
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->ToString(),
            "<system>Predict up to 5 emojis as a response to a comment. Output "
            "emojis, comma-separated.<end>"
            "<user>This is amazing!<end>"
            "<model>❤️, ➕<end>"
            "<user>LGTM<end>"
            "<model>👍, 🚢<end>"
            "<user>Back to the drawing board<end>"
            "<model>");
}

TEST_F(SubstitutionTest, PromptApiPersistence) {
  // https://github.com/explainers-by-googlers/prompt-api#session-persistence-and-cloning
  proto::PromptApiRequest request;
  *request.add_initial_prompts() = RolePrompt(
      proto::PROMPT_API_ROLE_SYSTEM,
      "You are a friendly, helpful assistant specialized in clothing choices.");
  *request.add_prompt_history() =
      RolePrompt(proto::PROMPT_API_ROLE_USER,
                 "What should I wear today? It's sunny and I'm unsure between "
                 "a t-shirt and a polo.");
  *request.add_prompt_history() =
      RolePrompt(proto::PROMPT_API_ROLE_ASSISTANT, "Wear the t-shirt!");
  *request.add_current_prompts() =
      RolePrompt(proto::PROMPT_API_ROLE_USER,
                 "That sounds great, but oh no, it's actually going to rain! "
                 "New advice??");
  auto result = CreateSubstitutions(MultimodalMessageReadView(request),
                                    PromptApiConfig());
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->ToString(),
            "<system>You are a friendly, helpful assistant specialized in "
            "clothing choices.<end>"
            "<user>What should I wear today? It's sunny and I'm unsure between "
            "a t-shirt and a polo.<end>"
            "<model>Wear the t-shirt!<end>"
            "<user>That sounds great, but oh no, it's actually going to rain! "
            "New advice??<end>"
            "<model>");
}

auto MediaSubstitutionConfig() {
  using RequestProto = ::optimization_guide::proto::ExampleForTestingRequest;
  using NestedProto = ::optimization_guide::proto::ExampleForTestingMessage;
  google::protobuf::RepeatedPtrField<proto::SubstitutedString> subs;
  auto* root = subs.Add();
  root->set_string_template("%s");
  *root->add_substitutions()
       ->add_candidates()
       ->mutable_media_field()
       ->mutable_proto_field() = ProtoField(
      {RequestProto::kNested1FieldNumber, NestedProto::kMediaFieldNumber});
  return subs;
}

ml::AudioBuffer CreateAudioBuffer() {
  ml::AudioBuffer b;
  b.num_channels = 1;
  b.num_frames = 1;
  b.sample_rate_hz = 60;
  return b;
}

class ExampleProtoSubstitutionTest : public SubstitutionTest {
 public:
  void SetUp() override {
#if defined(OFFICIAL_BUILD)
    GTEST_SKIP() << "ExampleForTesting proto descriptors are omitted in "
                    "official builds.";
#else
    SubstitutionTest::SetUp();
#endif
  }
};

TEST_F(ExampleProtoSubstitutionTest, Image) {
  using RequestProto = ::optimization_guide::proto::ExampleForTestingRequest;
  using NestedProto = ::optimization_guide::proto::ExampleForTestingMessage;
  MultimodalMessage request{RequestProto()};
  request.edit()
      .GetMutableMessage(RequestProto::kNested1FieldNumber)
      .Set(NestedProto::kMediaFieldNumber, CreateBlackSkBitmap(1, 1));
  std::optional<SubstitutionResult> result =
      CreateSubstitutions(request.read(), MediaSubstitutionConfig());
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->ToString(), "<image>");
}

TEST_F(ExampleProtoSubstitutionTest, Audio) {
  using RequestProto = ::optimization_guide::proto::ExampleForTestingRequest;
  using NestedProto = ::optimization_guide::proto::ExampleForTestingMessage;
  MultimodalMessage request{RequestProto()};
  request.edit()
      .GetMutableMessage(RequestProto::kNested1FieldNumber)
      .Set(NestedProto::kMediaFieldNumber, CreateAudioBuffer());
  std::optional<SubstitutionResult> result =
      CreateSubstitutions(request.read(), MediaSubstitutionConfig());
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->ToString(), "<audio>");
}

TEST_F(ExampleProtoSubstitutionTest, ExcludesEmptyPieces) {
  // We should not omit pieces for empty strings, so that empty outputs
  // can be filtered.
  using RequestProto = ::optimization_guide::proto::ExampleForTestingRequest;

  Substitutions substitutions = []() {
    Substitutions result;
    auto expr1 = result.Add();
    // Empty strings between placeholders
    expr1->set_string_template("%s%s%s");
    {
      // Empty range
      auto* range =
          expr1->add_substitutions()->add_candidates()->mutable_range_expr();
      *range->mutable_proto_field() =
          ProtoField({RequestProto::kRepeatedFieldFieldNumber});
      range->mutable_expr()->set_string_template("item");
    }
    {
      // Empty string field
      *expr1->add_substitutions()->add_candidates()->mutable_proto_field() =
          ProtoField({RequestProto::kStringValueFieldNumber});
    }
    {
      // Empty raw string
      expr1->add_substitutions()->add_candidates()->set_raw_string("");
    }
    return result;
  }();

  MultimodalMessage request{RequestProto()};
  std::optional<SubstitutionResult> result =
      CreateSubstitutions(request.read(), substitutions);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->ToString(), "");
  EXPECT_EQ(result->input->pieces.size(), 0u);
}

Substitutions BlockCheck(proto::StringSubstitution sub) {
  Substitutions result;
  auto* expr1 = result.Add();
  expr1->set_string_template("%s for...%s...%s");
  expr1->add_substitutions()->add_candidates()->set_raw_string("waiting");
  *expr1->add_substitutions() = std::move(sub);
  expr1->add_substitutions()->add_candidates()->set_raw_string("complete");
  return result;
}

TEST_F(ExampleProtoSubstitutionTest, BlockOnPendingField) {
  using RequestProto = ::optimization_guide::proto::ExampleForTestingRequest;

  Substitutions substitutions = BlockCheck(
      Always(StringArg(ProtoField({RequestProto::kStringValueFieldNumber}))));

  MultimodalMessage request{proto::ExampleForTestingRequest()};
  request.edit().MarkPending(RequestProto::kStringValueFieldNumber);

  std::optional<SubstitutionResult> result =
      CreateSubstitutions(request.read(), substitutions);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->ToString(), "waiting for...");
}

TEST_F(ExampleProtoSubstitutionTest, BlockOnPendingMediaField) {
  using RequestProto = ::optimization_guide::proto::ExampleForTestingRequest;
  using Msg = ::optimization_guide::proto::ExampleForTestingMessage;

  Substitutions substitutions = BlockCheck(Always(MediaFieldArg(
      {RequestProto::kNested1FieldNumber, Msg::kMediaFieldNumber})));

  MultimodalMessage request{proto::ExampleForTestingRequest()};
  request.edit().MarkPending(RequestProto::kNested1FieldNumber);

  std::optional<SubstitutionResult> result =
      CreateSubstitutions(request.read(), substitutions);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->ToString(), "waiting for...");
}

TEST_F(ExampleProtoSubstitutionTest, BlockOnPendingFieldInCondition) {
  using RequestProto = ::optimization_guide::proto::ExampleForTestingRequest;
  using Msg = ::optimization_guide::proto::ExampleForTestingMessage;

  Substitutions substitutions = BlockCheck(
      Candidates({EnumCase(ProtoField({RequestProto::kEnumValueFieldNumber}),
                           Msg::VALUE0, StringArg("maybe_value")),
                  StringArg("fallback_value")}));

  MultimodalMessage request{proto::ExampleForTestingRequest()};
  request.edit().MarkPending(RequestProto::kEnumValueFieldNumber);

  std::optional<SubstitutionResult> result =
      CreateSubstitutions(request.read(), substitutions);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->ToString(), "waiting for...");
}

Substitutions BlockCheckRepeatedSubstitution() {
  using RequestProto = ::optimization_guide::proto::ExampleForTestingRequest;
  using Msg = ::optimization_guide::proto::ExampleForTestingMessage;
  return BlockCheck(Always(RangeExprArg(
      ProtoField({RequestProto::kRepeatedFieldFieldNumber}),
      Just(StringArg(ProtoField({Msg::kStringValueFieldNumber}))))));
}

MultimodalMessage RepeatedMessage() {
  using RequestProto = ::optimization_guide::proto::ExampleForTestingRequest;
  using Msg = ::optimization_guide::proto::ExampleForTestingMessage;
  MultimodalMessage msg{proto::ExampleForTestingRequest()};
  msg.edit()
      .MutableRepeatedField(RequestProto::kRepeatedFieldFieldNumber)
      .Add()
      .Set(Msg::kStringValueFieldNumber, "A");
  msg.edit()
      .MutableRepeatedField(RequestProto::kRepeatedFieldFieldNumber)
      .Add()
      .Set(Msg::kStringValueFieldNumber, "B");
  msg.edit()
      .MutableRepeatedField(RequestProto::kRepeatedFieldFieldNumber)
      .Add()
      .Set(Msg::kStringValueFieldNumber, "C");
  return msg;
}

TEST_F(ExampleProtoSubstitutionTest, BlockOnPendingRepeated) {
  using RequestProto = ::optimization_guide::proto::ExampleForTestingRequest;

  Substitutions substitutions = BlockCheckRepeatedSubstitution();

  MultimodalMessage request = RepeatedMessage();
  request.edit().MarkPending(RequestProto::kRepeatedFieldFieldNumber);

  std::optional<SubstitutionResult> result =
      CreateSubstitutions(request.read(), substitutions);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->ToString(), "waiting for...");
}

TEST_F(ExampleProtoSubstitutionTest, BlockOnPendingFieldInRepeated) {
  using RequestProto = ::optimization_guide::proto::ExampleForTestingRequest;
  using Msg = ::optimization_guide::proto::ExampleForTestingMessage;

  Substitutions substitutions = BlockCheckRepeatedSubstitution();

  MultimodalMessage request = RepeatedMessage();
  request.edit()
      .MutableRepeatedField(RequestProto::kRepeatedFieldFieldNumber)
      .Get(1)
      .MarkPending(Msg::kStringValueFieldNumber);

  std::optional<SubstitutionResult> result =
      CreateSubstitutions(request.read(), substitutions);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->ToString(), "waiting for...A");
}

TEST_F(ExampleProtoSubstitutionTest, BlockOnIncompleteRepeated) {
  using RequestProto = ::optimization_guide::proto::ExampleForTestingRequest;

  Substitutions substitutions = BlockCheckRepeatedSubstitution();

  MultimodalMessage request = RepeatedMessage();
  request.edit()
      .MutableRepeatedField(RequestProto::kRepeatedFieldFieldNumber)
      .MarkIncomplete(true);

  std::optional<SubstitutionResult> result =
      CreateSubstitutions(request.read(), substitutions);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->ToString(), "waiting for...ABC");
}

TEST_F(SubstitutionTest, OnDeviceInputToStringToolCall) {
  base::DictValue arguments;
  arguments.Set("city", "Paris");
  auto input = on_device_model::mojom::Input::New();
  input->pieces.push_back(on_device_model::mojom::InputPiece::NewToolCall(
      on_device_model::mojom::ToolCall::New("call-1", "get_weather",
                                            std::move(arguments))));

  EXPECT_EQ(
      OnDeviceInputToString(*input),
      R"(<tool-call id=call-1 name=get_weather arguments={"city":"Paris"}>)");
}

TEST_F(ExampleProtoSubstitutionTest, MergeClearsPendingFields) {
  using RequestProto = ::optimization_guide::proto::ExampleForTestingRequest;

  Substitutions substitutions = BlockCheck(
      Always(StringArg(ProtoField({RequestProto::kStringValueFieldNumber}))));

  MultimodalMessage request{proto::ExampleForTestingRequest()};
  request.edit().MarkPending(RequestProto::kStringValueFieldNumber);

  // Before merge, it blocks because the field is marked pending.
  std::optional<SubstitutionResult> pending_result =
      CreateSubstitutions(request.read(), substitutions);
  ASSERT_TRUE(pending_result.has_value());
  EXPECT_EQ(pending_result->ToString(), "waiting for...");

  // Merge execution proto with the string field populated.
  proto::ExampleForTestingRequest execution_proto;
  execution_proto.set_string_value("execution_value");
  MultimodalMessage merged = request.Merge(execution_proto);

  // After merge, pending is cleared and the field is evaluated.
  std::optional<SubstitutionResult> merged_result =
      CreateSubstitutions(merged.read(), substitutions);
  ASSERT_TRUE(merged_result.has_value());
  EXPECT_EQ(merged_result->ToString(),
            "waiting for...execution_value...complete");
}

}  // namespace

}  // namespace optimization_guide
