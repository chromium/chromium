// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/data_decoder/public/cpp/data_decoder.h"

#include <optional>
#include <string>
#include <string_view>

#include "base/json/json_reader.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "services/data_decoder/public/cpp/test_support/in_process_data_decoder.h"
#include "services/data_decoder/public/mojom/xml_parser.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace data_decoder {

namespace {

constexpr char kTestXml[] = "<hello>bonjour</hello>";
constexpr char kTestJson[] = R"(
    {"type": "element",
     "tag": "hello",
     "children": [{"type": "text", "text": "bonjour"}]
     } )";

class DataDecoderXmlTest : public testing::Test {
 protected:
  // Parses |xml| and compares its parsed representation with |expected_json|.
  // If |expected_json| is empty, the XML parsing is expected to fail.
  void TestParse(std::string_view xml, const std::string& expected_json) {
    SCOPED_TRACE(xml);

    base::test::TestFuture<DataDecoder::ValueOrError> future;
    DataDecoder::ParseXmlIsolated(std::string(xml),
                                  mojom::XmlParser::WhitespaceBehavior::kIgnore,
                                  future.GetCallback());
    if (expected_json.empty()) {
      EXPECT_FALSE(future.Get().has_value());
      return;
    }
    std::optional<base::Value> expected_value = base::JSONReader::Read(
        expected_json, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
    ASSERT_TRUE(expected_value)
        << "Bad test, incorrect JSON: " << expected_json;
    ASSERT_THAT(
        future.Get(),
        base::test::ValueIs(::testing::Eq(::testing::ByRef(*expected_value))));
  }

  base::test::TaskEnvironment task_environment_;
  test::InProcessDataDecoder in_process_data_decoder_;
};

// Tests that DataDecoder's XML parsing entry point does parse. (Actual XML
// parsing is covered by xml_parser_unittest.cc.)
TEST_F(DataDecoderXmlTest, ParseXmlIsolated) {
  TestParse("[\"this is JSON not XML\"]", "");
  TestParse(kTestXml, kTestJson);
}

}  // namespace

}  // namespace data_decoder
