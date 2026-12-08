// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/permissions_policy/document_policy_parser.h"

#include <memory>
#include <optional>
#include <type_traits>
#include <vector>

#include "base/location.h"
#include "base/synchronization/waitable_event.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/permissions_policy/document_policy.h"
#include "third_party/blink/renderer/core/permissions_policy/policy_helper.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_response.h"
#include "third_party/blink/renderer/platform/network/http_names.h"
#include "third_party/blink/renderer/platform/scheduler/public/non_main_thread.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"

namespace blink {

namespace {

void VerifyDocumentPolicyParse() {
  const DocumentPolicyFeatureState expected_state{
      {mojom::blink::DocumentPolicyFeature::kForceLoadAtTop,
       PolicyValue::CreateBool(true)},
      {mojom::blink::DocumentPolicyFeature::kJSProfiling,
       PolicyValue::CreateBool(false)},
      {mojom::blink::DocumentPolicyFeature::kIncludeJSCallStacksInCrashReports,
       PolicyValue::CreateBool(true)},
      {mojom::blink::DocumentPolicyFeature::kSyncXHR,
       PolicyValue::CreateBool(false)},
  };
  const DocumentPolicy::FeatureEndpointMap expected_endpoints{
      {mojom::blink::DocumentPolicyFeature::kJSProfiling, "endpoint"},
  };

  PolicyParserMessageBuffer logger;
  std::optional<DocumentPolicy::ParsedDocumentPolicy> parsed =
      DocumentPolicyParser::Parse(
          "force-load-at-top, "
          "js-profiling=?0;report-to=endpoint, "
          "include-js-call-stacks-in-crash-reports, "
          "sync-xhr=?0, "
          "js-profiling-mode=eager",
          logger);
  ASSERT_TRUE(parsed.has_value());
  EXPECT_EQ(parsed->feature_state, expected_state);
  EXPECT_EQ(parsed->endpoint_map, expected_endpoints);
  EXPECT_TRUE(logger.GetMessages().empty());
}

}  // namespace

constexpr const mojom::blink::DocumentPolicyFeature kDefault =
    mojom::blink::DocumentPolicyFeature::kDefault;
constexpr const mojom::blink::DocumentPolicyFeature kBoolFeature =
    static_cast<mojom::blink::DocumentPolicyFeature>(1);
constexpr const mojom::blink::DocumentPolicyFeature kDoubleFeature =
    static_cast<mojom::blink::DocumentPolicyFeature>(2);
// kEnumFeature aliases kJSProfilingMode — the only registered enum feature —
// so that serialization round-trips go through DocumentPolicyEnumValueToToken.
constexpr const mojom::blink::DocumentPolicyFeature kEnumFeature =
    mojom::blink::DocumentPolicyFeature::kJSProfilingMode;

// This is the test version of |PolicyParserMessageBuffer::Message| as
// blink::String cannot be statically allocated.
struct MessageForTest {
  mojom::ConsoleMessageLevel level;
  const char* content;
};

struct ParseTestCase {
  const char* test_name;
  const char* input_string;
  DocumentPolicy::ParsedDocumentPolicy parsed_policy;
  std::vector<MessageForTest> messages;
};

class DocumentPolicyParserTest
    : public ::testing::TestWithParam<ParseTestCase> {
 protected:
  DocumentPolicyParserTest()
      : name_feature_map(DocumentPolicyNameFeatureMap{
            {"*", kDefault},
            {"f-bool", kBoolFeature},
            {"f-double", kDoubleFeature},
            {"f-enum", kEnumFeature},
        }),
        feature_info_map(DocumentPolicyFeatureInfoMap{
            {kDefault, {"*", PolicyValue::CreateBool(true)}},
            {kBoolFeature, {"f-bool", PolicyValue::CreateBool(true)}},
            {kDoubleFeature, {"f-double", PolicyValue::CreateDecDouble(1.0)}},
            {kEnumFeature, {"f-enum", PolicyValue::CreateEnum(0)}},
        }) {
    available_features.Put(kBoolFeature);
    available_features.Put(kDoubleFeature);
    available_features.Put(kEnumFeature);
  }

  ~DocumentPolicyParserTest() override = default;

  std::optional<DocumentPolicy::ParsedDocumentPolicy> Parse(
      const String& policy_string,
      PolicyParserMessageBuffer& logger) {
    return DocumentPolicyParser::ParseInternal(policy_string, name_feature_map,
                                               feature_info_map,
                                               available_features, logger);
  }

  std::optional<std::string> Serialize(
      const DocumentPolicyFeatureState& policy) {
    return DocumentPolicy::SerializeInternal(policy, feature_info_map);
  }

 private:
  const DocumentPolicyNameFeatureMap name_feature_map;
  const DocumentPolicyFeatureInfoMap feature_info_map;
  DocumentPolicyFeatureSet available_features;

 public:
  static const ParseTestCase kCases[];
};

const ParseTestCase DocumentPolicyParserTest::kCases[] = {
    //
    // Parse valid policy strings.
    //
    {
        "ParseEmptyPolicyString",
        "",
        /* parsed_policy */
        {
            /* feature_state */ {},
            /* endpoint_map */ {},
        },
        /* messages */ {},
    },
    {
        "ParseWhitespaceOnlyString",
        " ",
        /* parsed_policy */
        {
            /* feature_state */ {},
            /* endpoint_map */ {},
        },
        /* messages */ {},
    },
    {
        "ParseBoolFeatureWithValueTrue",
        "f-bool",
        /* parsed_policy */
        {
            /* feature_state */ {{kBoolFeature, PolicyValue::CreateBool(true)}},
            /* endpoint_map */ {},
        },
        /* messages */ {},
    },
    {
        "ParseBoolFeatureWithValueFalse",
        "f-bool=?0",
        /* parsed_policy */
        {
            /* feature_state */ {
                {kBoolFeature, PolicyValue::CreateBool(false)}},
            /* endpoint_map */ {},
        },
        /* messages */ {},
    },
    {
        "ParseDoubleFeature1",
        "f-double=1.0",
        /* parsed_policy */
        {
            /* feature_state */ {
                {kDoubleFeature, PolicyValue::CreateDecDouble(1.0)}},
            /* endpoint_map */ {},
        },
        /* messages */ {},
    },
    {
        "ParseDoubleFeature2",
        "f-double=2",
        /* parsed_policy */
        {
            /* feature_state */ {
                {kDoubleFeature, PolicyValue::CreateDecDouble(2.0)}},
            /* endpoint_map */ {},
        },
        /* messages */ {},
    },
    {
        "ParseDoubleFeatureAndBoolFeature",
        "f-double=1,f-bool=?0",
        /* parsed_policy */
        {
            /* feature_state */ {
                {kBoolFeature, PolicyValue::CreateBool(false)},
                {kDoubleFeature, PolicyValue::CreateDecDouble(1.0)}},
            /* endpoint_map */ {},
        },
        /* messages */ {},
    },
    {
        "ParseBoolFeatureAndDoubleFeature",
        "f-bool=?0,f-double=1",
        /* parsed_policy */
        {
            /* feature_state */ {
                {kBoolFeature, PolicyValue::CreateBool(false)},
                {kDoubleFeature, PolicyValue::CreateDecDouble(1.0)}},
            /* endpoint_map */ {},
        },
        /* messages */ {},
    },
    {
        "WhitespaceIsAllowedInSomePositionsInStructuredHeader",
        "f-bool=?0,   f-double=1",
        /* parsed_policy */
        {/* feature_state */ {
             {kBoolFeature, PolicyValue::CreateBool(false)},
             {kDoubleFeature, PolicyValue::CreateDecDouble(1.0)}},
         /* endpoint_map */ {}},
        /* messages */ {},
    },
    {
        "UnrecognizedParametersAreIgnoredButTheFeatureEntryShould"
        "RemainValid",
        "f-bool=?0,f-double=1;unknown_param=xxx",
        /* parsed_policy */
        {/* feature_state */ {
             {kBoolFeature, PolicyValue::CreateBool(false)},
             {kDoubleFeature, PolicyValue::CreateDecDouble(1.0)}},
         /* endpoint_map */ {}},
        /* messages */
        {{mojom::blink::ConsoleMessageLevel::kWarning,
          "Unrecognized parameter name unknown_param for feature f-double."}},
    },
    {
        "ParsePolicyWithReportEndpointSpecified1",
        "f-bool=?0,f-double=1;report-to=default",
        /* parsed_policy */
        {/* feature_state */ {
             {kBoolFeature, PolicyValue::CreateBool(false)},
             {kDoubleFeature, PolicyValue::CreateDecDouble(1.0)}},
         /* endpoint_map */ {{kDoubleFeature, "default"}}},
        /* messages */ {},
    },
    {
        "ParsePolicyWithReportEndpointSpecified2",
        "f-bool=?0;report-to=default,f-double=1",
        /* parsed_policy */
        {/* feature_state */ {
             {kBoolFeature, PolicyValue::CreateBool(false)},
             {kDoubleFeature, PolicyValue::CreateDecDouble(1.0)}},
         /* endpoint_map */ {{kBoolFeature, "default"}}},
        /* messages */ {},
    },
    {
        "ParsePolicyWithDefaultReportEndpointAndNone"
        "KeywordShouldOverwriteDefaultValue",
        "f-bool=?0;report-to=none, f-double=2.0, *;report-to=default",
        /* parsed_policy */
        {/* feature_state */ {
             {kBoolFeature, PolicyValue::CreateBool(false)},
             {kDoubleFeature, PolicyValue::CreateDecDouble(2.0)}},
         /* endpoint_map */ {{kDoubleFeature, "default"}}},
        /* messages */ {},
    },
    {
        "ParsePolicyWithDefaultReportEndpointSpecified",
        "f-bool=?0;report-to=not_none, f-double=2.0, "
        "*;report-to=default",
        /* parsed_policy */
        {/* feature_state */ {
             {kBoolFeature, PolicyValue::CreateBool(false)},
             {kDoubleFeature, PolicyValue::CreateDecDouble(2.0)}},
         /* endpoint_map */ {{kBoolFeature, "not_none"},
                             {kDoubleFeature, "default"}}},
        /* messages */ {},
    },
    {
        "ParsePolicyWithDefaultReportEndpointSpecifiedAsNone",
        "f-bool=?0;report-to=not_none, f-double=2.0, *;report-to=none",
        /* parsed_policy */
        {/* feature_state */ {
             {kBoolFeature, PolicyValue::CreateBool(false)},
             {kDoubleFeature, PolicyValue::CreateDecDouble(2.0)}},
         /* endpoint_map */ {{kBoolFeature, "not_none"}}},
        /* messages */ {},
    },
    {
        "DefaultEndpointCanBeSpecifiedAnywhereInTheHeader",
        "f-bool=?0;report-to=not_none, *;report-to=default, "
        "f-double=2.0",
        /* parsed_policy */
        {/* feature_state */ {
             {kBoolFeature, PolicyValue::CreateBool(false)},
             {kDoubleFeature, PolicyValue::CreateDecDouble(2.0)}},
         /* endpoint_map */ {{kBoolFeature, "not_none"},
                             {kDoubleFeature, "default"}}},
        /* messages */ {},
    },
    {
        "DefaultEndpointCanBeSpecifiedMultipleTimesInTheHeader",
        "f-bool=?0;report-to=not_none, f-double=2.0, "
        "*;report-to=default, *;report-to=none",
        /* parsed_policy */
        {/* feature_state */ {
             {kBoolFeature, PolicyValue::CreateBool(false)},
             {kDoubleFeature, PolicyValue::CreateDecDouble(2.0)}},
         /* endpoint_map */ {{kBoolFeature, "not_none"}}},
        /* messages */ {},
    },
    {
        "EvenIfDefaultEndpointIsNotSpecifiedNoneStillShouldBe"
        "TreatedAsReservedKeywordForEndpointNames",
        "f-bool=?0;report-to=none",
        /* parsed_policy */
        {/* feature_state */ {{kBoolFeature, PolicyValue::CreateBool(false)}},
         /* endpoint_map */ {}},
        /* messages */ {},
    },
    {
        "MissingEndpointGroupForDefaultFeature1",
        "*",
        /* parsed_policy */
        {
            /* feature_state */ {},
            /* endpoint_map */ {},
        },
        /* messages */ {},
    },
    {
        "MissingEndpointGroupForDefaultFeature2",
        "*,f-bool=?0,f-double=1;report-to=default",
        /* parsed_policy */
        {/* feature_state */ {
             {kBoolFeature, PolicyValue::CreateBool(false)},
             {kDoubleFeature, PolicyValue::CreateDecDouble(1.0)}},
         /* endpoint_map */ {{kDoubleFeature, "default"}}},
        /* messages */ {},
    },
    //
    // Parse invalid policies.
    //
    {
        "ParsePolicyWithUnrecognizedFeatureName1",
        "bad-feature-name",
        /* parsed_policy */
        {
            /* feature_state */ {},
            /* endpoint_map */ {},
        },
        /* messages */
        {{mojom::blink::ConsoleMessageLevel::kWarning,
          "Unrecognized document policy feature name "
          "bad-feature-name."}},
    },
    {
        "ParsePolicyWithUnrecognizedFeatureName2",
        "no-bad-feature-name",
        /* parsed_policy */
        {
            /* feature_state */ {},
            /* endpoint_map */ {},
        },
        /* messages */
        {{mojom::blink::ConsoleMessageLevel::kWarning,
          "Unrecognized document policy feature name "
          "no-bad-feature-name."}},
    },
    {
        "ParsePolicyWithWrongTypeOfParamExpectedDoubleTypeButGet"
        "BooleanType",
        "f-double=?0",
        /* parsed_policy */
        {
            /* feature_state */ {},
            /* endpoint_map */ {},
        },
        /* messages */
        {{mojom::blink::ConsoleMessageLevel::kWarning,
          "Parameter for feature f-double should be double, not "
          "boolean."}},
    },
    {
        "ParsePolicyWithWrongTypeOfParamExpectedBooleanTypeButGet"
        "DoubleType",
        "f-bool=1.0",
        /* parsed_policy */
        {
            /* feature_state */ {},
            /* endpoint_map */ {},
        },
        /* messages */
        {{mojom::blink::ConsoleMessageLevel::kWarning,
          "Parameter for feature f-bool should be boolean, not "
          "decimal."}},
    },
    {
        "FeatureValueItemShouldNotBeEmpty",
        "f-double=()",
        /* parsed_policy */
        {
            /* feature_state */ {},
            /* endpoint_map */ {},
        },
        /* messages */
        {{mojom::blink::ConsoleMessageLevel::kWarning,
          "Parameter for feature f-double should be single item, but got inner "
          "list."}},
    },
    {
        "TooManyFeatureValueItems",
        "f-double=(1.1 2.0)",
        /* parsed_policy */
        {
            /* feature_state */ {},
            /* endpoint_map */ {},
        },
        /* messages */
        {{mojom::blink::ConsoleMessageLevel::kWarning,
          "Parameter for feature f-double should be single item, but got inner "
          "list."}},
    },
    {
        "ReportToParameterValueTypeShouldBeTokenInsteadOf"
        "String",
        "f-bool;report-to=\"default\"",
        /* parsed_policy */
        {
            /* feature_state */ {},
            /* endpoint_map */ {},
        },
        /* messages */
        {{mojom::blink::ConsoleMessageLevel::kWarning,
          "\"report-to\" parameter should be a token in feature f-bool."}},
    },
    //
    // Enum feature tests.
    //
    {
        "ParseEnumFeatureEager",
        "f-enum=eager",
        /* parsed_policy */
        {
            /* feature_state */ {{kEnumFeature, PolicyValue::CreateEnum(1)}},
            /* endpoint_map */ {},
        },
        /* messages */ {},
    },
    {
        "ParseEnumFeatureLazy",
        "f-enum=lazy",
        /* parsed_policy */
        {
            /* feature_state */ {{kEnumFeature, PolicyValue::CreateEnum(2)}},
            /* endpoint_map */ {},
        },
        /* messages */ {},
    },
    {
        // When js-profiling-mode is absent the feature is not present in
        // feature_state; callers fall back to the default value (kNone/0).
        "ParseEnumFeatureAbsent",
        "",
        /* parsed_policy */
        {
            /* feature_state */ {},
            /* endpoint_map */ {},
        },
        /* messages */ {},
    },
    {
        // Enum features require an explicit value; a bare token (no =value)
        // is parsed as a boolean true by the structured header parser, which
        // is the wrong type and should produce a warning.
        "ParseEnumFeatureNoValue",
        "f-enum",
        /* parsed_policy */
        {
            /* feature_state */ {},
            /* endpoint_map */ {},
        },
        /* messages */
        {{mojom::blink::ConsoleMessageLevel::kWarning,
          "Parameter for feature f-enum should be enum, not boolean."}},
    },
    {
        "ParseEnumFeatureInvalidToken",
        "f-enum=unknown",
        /* parsed_policy */
        {
            /* feature_state */ {},
            /* endpoint_map */ {},
        },
        /* messages */
        {{mojom::blink::ConsoleMessageLevel::kWarning,
          "Parameter for feature f-enum should be enum, not token."}},
    },
    {
        "ParseEnumFeatureWrongTypeBool",
        "f-enum=?1",
        /* parsed_policy */
        {
            /* feature_state */ {},
            /* endpoint_map */ {},
        },
        /* messages */
        {{mojom::blink::ConsoleMessageLevel::kWarning,
          "Parameter for feature f-enum should be enum, not boolean."}},
    },
};

const std::pair<DocumentPolicyFeatureState, std::string>
    kPolicySerializationTestCases[] = {
        {{{kBoolFeature, PolicyValue::CreateBool(false)},
          {kDoubleFeature, PolicyValue::CreateDecDouble(1.0)}},
         "f-bool=?0, f-double=1.0"},
        // Changing ordering of FeatureState element should not affect
        // serialization result.
        {{{kDoubleFeature, PolicyValue::CreateDecDouble(1.0)},
          {kBoolFeature, PolicyValue::CreateBool(false)}},
         "f-bool=?0, f-double=1.0"},
        // Flipping boolean-valued policy from false to true should not affect
        // result ordering of feature.
        {{{kBoolFeature, PolicyValue::CreateBool(true)},
          {kDoubleFeature, PolicyValue::CreateDecDouble(1.0)}},
         "f-bool, f-double=1.0"},
        // Enum features serialize to tokens (value 0 has no token and is
        // skipped).
        {{{kEnumFeature, PolicyValue::CreateEnum(1)}}, "f-enum=eager"},
        {{{kEnumFeature, PolicyValue::CreateEnum(2)}}, "f-enum=lazy"}};

const DocumentPolicyFeatureState kParsedPolicies[] = {
    {},  // An empty policy
    {{kBoolFeature, PolicyValue::CreateBool(false)}},
    {{kBoolFeature, PolicyValue::CreateBool(true)}},
    {{kDoubleFeature, PolicyValue::CreateDecDouble(1.0)}},
    {{kBoolFeature, PolicyValue::CreateBool(true)},
     {kDoubleFeature, PolicyValue::CreateDecDouble(1.0)}},
    {{kEnumFeature, PolicyValue::CreateEnum(1)}},
    {{kEnumFeature, PolicyValue::CreateEnum(2)}}};

// Serialize and then Parse the result of serialization should cancel each
// other out, i.e. d == Parse(Serialize(d)).
// The other way s == Serialize(Parse(s)) is not always true because structured
// header allows some optional white spaces in its parsing targets and floating
// point numbers will be rounded, e.g. value=1 will be parsed to
// PolicyValue::CreateDecDouble(1.0) and get serialized to value=1.0.
TEST_F(DocumentPolicyParserTest, SerializeAndParse) {
  for (const auto& policy : kParsedPolicies) {
    const std::optional<std::string> policy_string = Serialize(policy);
    ASSERT_TRUE(policy_string.has_value());
    PolicyParserMessageBuffer logger;
    const std::optional<DocumentPolicy::ParsedDocumentPolicy> reparsed_policy =
        Parse(policy_string.value().c_str(), logger);

    ASSERT_TRUE(reparsed_policy.has_value());
    EXPECT_EQ(reparsed_policy.value().feature_state, policy);
  }
}

TEST_F(DocumentPolicyParserTest, SerializeResultShouldMatch) {
  for (const auto& test_case : kPolicySerializationTestCases) {
    const DocumentPolicyFeatureState& policy = test_case.first;
    const std::string& expected = test_case.second;
    const auto result = Serialize(policy);

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result.value(), expected);
  }
}

TEST_F(DocumentPolicyParserTest, ParseResponseHeaders) {
  ResourceResponse response;
  response.SetHttpHeaderField(
      http_names::kDocumentPolicy,
      AtomicString("force-load-at-top;report-to=endpoint, js-profiling=?0"));
  response.SetHttpHeaderField(
      http_names::kDocumentPolicyReportOnly,
      AtomicString("force-load-at-top=?0;report-to=reports"));

  const auto bundle = DocumentPolicyParser::ParseResponseHeaders(response);

  const DocumentPolicyFeatureState expected_state = {
      {mojom::blink::DocumentPolicyFeature::kForceLoadAtTop,
       PolicyValue::CreateBool(true)},
      {mojom::blink::DocumentPolicyFeature::kJSProfiling,
       PolicyValue::CreateBool(false)}};
  const DocumentPolicy::FeatureEndpointMap expected_endpoints = {
      {mojom::blink::DocumentPolicyFeature::kForceLoadAtTop, "endpoint"}};
  EXPECT_EQ(bundle.policy.feature_state, expected_state);
  EXPECT_EQ(bundle.policy.endpoint_map, expected_endpoints);
  EXPECT_EQ(bundle.report_only_header,
            "force-load-at-top=?0;report-to=reports");
}

TEST_F(DocumentPolicyParserTest, ParseReportOnlyResponseHeader) {
  ResourceResponse response;
  response.SetHttpHeaderField(http_names::kDocumentPolicyReportOnly,
                              AtomicString("force-load-at-top"));

  const auto bundle = DocumentPolicyParser::ParseResponseHeaders(response);

  EXPECT_TRUE(bundle.policy.feature_state.empty());
  EXPECT_TRUE(bundle.policy.endpoint_map.empty());
  EXPECT_EQ(bundle.report_only_header, "force-load-at-top");
}

TEST_F(DocumentPolicyParserTest, ParseMalformedEnforcedResponseHeader) {
  ResourceResponse response;
  response.SetHttpHeaderField(http_names::kDocumentPolicy,
                              AtomicString("force-load-at-top=("));
  response.SetHttpHeaderField(http_names::kDocumentPolicyReportOnly,
                              AtomicString("force-load-at-top"));

  const auto bundle = DocumentPolicyParser::ParseResponseHeaders(response);

  EXPECT_TRUE(bundle.policy.feature_state.empty());
  EXPECT_TRUE(bundle.policy.endpoint_map.empty());
  EXPECT_EQ(bundle.report_only_header, "force-load-at-top");
}

INSTANTIATE_TEST_SUITE_P(
    All,
    DocumentPolicyParserTest,
    ::testing::ValuesIn(DocumentPolicyParserTest::kCases),
    [](const ::testing::TestParamInfo<ParseTestCase>& param_info) {
      return param_info.param.test_name;
    });

TEST_P(DocumentPolicyParserTest, ParseResultShouldMatch) {
  const ParseTestCase& test_case = GetParam();
  PolicyParserMessageBuffer logger;

  const auto result = Parse(test_case.input_string, logger);

  // All tese cases should not return std::nullopt because they all comply to
  // structured header syntax.
  ASSERT_TRUE(result.has_value());

  EXPECT_EQ(result->endpoint_map, test_case.parsed_policy.endpoint_map)
      << "\n endpoint map should match";
  EXPECT_EQ(result->feature_state, test_case.parsed_policy.feature_state)
      << "\n feature state should match";
  EXPECT_EQ(logger.GetMessages().size(), test_case.messages.size())
      << "\n messages length should match";

  const auto& actual_messages = logger.GetMessages();
  const std::vector<MessageForTest>& expected_messages = test_case.messages;

  ASSERT_EQ(actual_messages.size(), expected_messages.size())
      << "message count should match";
  for (wtf_size_t i = 0; i < expected_messages.size(); ++i) {
    const auto& actual_message = actual_messages[i];
    const MessageForTest& expected_message = expected_messages[i];

    EXPECT_EQ(actual_message.level, expected_message.level)
        << "\n message level should match";
    EXPECT_EQ(actual_message.content, String(expected_message.content))
        << "\n message content should match";
  }
}

// Regression test for crbug.com/581888255: DocumentPolicyParser::Parse() must
// be safe to call concurrently from a worker thread and must evaluate both
// enabled and disabled `depends_on` runtime features.
TEST_F(DocumentPolicyParserTest, ConcurrentParseOnWorkerThread) {
  static_assert(
      !std::is_reference_v<decltype(GetAvailableDocumentPolicyFeatures())>);

  // Explicitly set runtime-enabled features before spawning the worker thread
  // (and keep the scopes alive until after the worker joins on destruction) so
  // both enabled and disabled `depends_on` paths in
  // GetAvailableDocumentPolicyFeatures() are exercised concurrently.
  ScopedDocumentPolicySyncXHRForTest scoped_sync_xhr(true);
  ScopedDocumentPolicyJSProfilingModeForTest scoped_js_profiling_mode(false);

  std::unique_ptr<NonMainThread> worker = NonMainThread::CreateThread(
      ThreadCreationParams(ThreadType::kTestThread));
  base::WaitableEvent worker_ready;
  base::WaitableEvent start_gate;
  base::WaitableEvent worker_done;

  PostCrossThreadTask(
      *worker->GetTaskRunner(), FROM_HERE,
      CrossThreadBindOnce(
          [](base::WaitableEvent* ready, base::WaitableEvent* start,
             base::WaitableEvent* done) {
            ready->Signal();
            start->Wait();
            VerifyDocumentPolicyParse();
            done->Signal();
          },
          CrossThreadUnretained(&worker_ready),
          CrossThreadUnretained(&start_gate),
          CrossThreadUnretained(&worker_done)));

  worker_ready.Wait();
  start_gate.Signal();
  VerifyDocumentPolicyParse();
  worker_done.Wait();
}

TEST_F(DocumentPolicyParserTest, ParseRespectsScopedRuntimeEnabledFeature) {
  {
    ScopedDocumentPolicyJSProfilingModeForTest scoped_feature(false);
    PolicyParserMessageBuffer logger;
    std::optional<DocumentPolicy::ParsedDocumentPolicy> parsed =
        DocumentPolicyParser::Parse("js-profiling-mode=eager", logger);
    ASSERT_TRUE(parsed.has_value());
    EXPECT_TRUE(parsed->feature_state.empty());
  }
  {
    ScopedDocumentPolicyJSProfilingModeForTest scoped_feature(true);
    PolicyParserMessageBuffer logger;
    std::optional<DocumentPolicy::ParsedDocumentPolicy> parsed =
        DocumentPolicyParser::Parse("js-profiling-mode=eager", logger);
    ASSERT_TRUE(parsed.has_value());
    const DocumentPolicyFeatureState expected{
        {mojom::blink::DocumentPolicyFeature::kJSProfilingMode,
         PolicyValue::CreateEnum(1)},
    };
    EXPECT_EQ(parsed->feature_state, expected);
  }
}

}  // namespace blink
