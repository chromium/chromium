// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/network/public/cpp/orb/orb_sniffers.h"

#include <array>
#include <string>
#include <string_view>
#include <utility>

#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "services/network/public/cpp/features.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/fuzztest/src/fuzztest/fuzztest.h"

namespace network::orb {
namespace {

class OrbSnifferTest : public ::testing::TestWithParam<bool> {
 public:
  OrbSnifferTest() {
    features_.InitWithFeatureState(features::kOrbSniffersInRust, GetParam());
  }

 private:
  base::test::ScopedFeatureList features_;
};

INSTANTIATE_TEST_SUITE_P(,
                         OrbSnifferTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "Rust" : "Cpp";
                         });

TEST_P(OrbSnifferTest, SniffForHTML) {
  // Something that technically matches the start of a valid HTML tag.
  EXPECT_EQ(SniffingResult::kYes,
            SniffForHTML("  \t\r\n    <HtMladfokadfkado"));

  // HTML comment followed by whitespace and valid HTML tags.
  EXPECT_EQ(SniffingResult::kYes,
            SniffForHTML(" <!-- this is comment -->\n<html><body>"));

  // All whitespace characters listed by
  // https://infra.spec.whatwg.org/#ascii-whitespace
  // (regression test for https://crbug.com/527665262).
  constexpr auto kWhitespaceStrings =
      std::to_array<std::pair<std::string_view, std::string_view>>({
          {"\u0009", "tab"},
          {"\u000a", "lf"},
          {"\u000c", "ff"},
          {"\u000d", "cr"},
          {"\u0020", "space"},
      });
  for (const auto& [whitespace, name] : kWhitespaceStrings) {
    SCOPED_TRACE(testing::Message() << "Testing `" << name << "`");
    EXPECT_EQ(SniffingResult::kYes,
              SniffForHTML(base::StrCat({whitespace, "<html>"})));
  }

  // HTML comment, whitespace, more HTML comments, HTML tags.
  EXPECT_EQ(
      SniffingResult::kYes,
      SniffForHTML(
          "<!-- this is comment -->\n<!-- this is comment -->\n<html><body>"));

  // HTML comment followed by valid HTML tag.
  EXPECT_EQ(SniffingResult::kYes,
            SniffForHTML("<!-- this is comment <!-- -->\n<script></script>"));

  // Whitespace followed by valid Javascript.
  EXPECT_EQ(SniffingResult::kNo,
            SniffForHTML("        var name=window.location;\nadfadf"));

  // HTML comment followed by valid Javascript.
  EXPECT_EQ(
      SniffingResult::kNo,
      SniffForHTML(
          " <!-- this is comment\n document.write(1);\n// -->\nwindow.open()"));

  // HTML/Javascript polyglot should return kNo.
  EXPECT_EQ(SniffingResult::kNo,
            SniffForHTML(
                "<!--/*--><html><body><script type='text/javascript'><!--//*/\n"
                "var blah = 123;\n"
                "//--></script></body></html>"));

  // Tests to cover more of MaybeSkipHtmlComment.
  EXPECT_EQ(SniffingResult::kMaybe, SniffForHTML("<!-- -/* --><html>"));
  EXPECT_EQ(SniffingResult::kMaybe, SniffForHTML("<!-- --/* --><html>"));
  EXPECT_EQ(SniffingResult::kYes, SniffForHTML("<!-- -/* -->\n<html>"));
  EXPECT_EQ(SniffingResult::kYes, SniffForHTML("<!-- --/* -->\n<html>"));
  EXPECT_EQ(SniffingResult::kMaybe, SniffForHTML("<!----> <html>"));
  EXPECT_EQ(SniffingResult::kYes, SniffForHTML("<!---->\n<html>"));
  EXPECT_EQ(SniffingResult::kYes, SniffForHTML("<!---->\r<html>"));
  EXPECT_EQ(SniffingResult::kYes, SniffForHTML("<!-- ---/-->\n<html><body>"));

  // HTML spec only allows *ASCII* whitespace before the first html element.
  // See also https://html.spec.whatwg.org/multipage/syntax.html and
  // https://infra.spec.whatwg.org/#ascii-whitespace.
  EXPECT_EQ(SniffingResult::kNo, SniffForHTML("<!---->\u2028<html>"));
  EXPECT_EQ(SniffingResult::kNo, SniffForHTML("<!---->\u2029<html>"));

  // Order of line terminators.
  EXPECT_EQ(SniffingResult::kYes, SniffForHTML("<!-- -->\n<b>\rx"));
  EXPECT_EQ(SniffingResult::kYes, SniffForHTML("<!-- -->\r<b>\nx"));
  EXPECT_EQ(SniffingResult::kNo, SniffForHTML("<!-- -->\nx\r<b>"));
  EXPECT_EQ(SniffingResult::kNo, SniffForHTML("<!-- -->\rx\n<b>"));
  EXPECT_EQ(SniffingResult::kYes, SniffForHTML("<!-- -->\n<b>\u2028x"));
  EXPECT_EQ(SniffingResult::kNo, SniffForHTML("<!-- -->\u2028<b>\n<b>"));

  // In UTF8 encoding <LS> is 0xE2 0x80 0xA8 and <PS> is 0xE2 0x80 0xA9.
  // Let's verify that presence of 0xE2 alone doesn't throw
  // FindFirstJavascriptLineTerminator into an infinite loop.
  EXPECT_EQ(SniffingResult::kYes, SniffForHTML("<!-- --> \xe2 \n<b"));
  EXPECT_EQ(SniffingResult::kYes, SniffForHTML("<!-- --> \xe2\x80 \n<b"));
  EXPECT_EQ(SniffingResult::kYes, SniffForHTML("<!-- --> \x80 \n<b"));

  // Commented out html tag followed by non-html (" x").
  std::string_view commented_out_html_tag_data(
      "<!-- <html> <?xml> \n<html>-->\nx");
  EXPECT_EQ(SniffingResult::kNo, SniffForHTML(commented_out_html_tag_data));

  // Prefixes of |commented_out_html_tag_data| should be indeterminate.
  // This covers testing "<!-" as well as "<!-- not terminated yet...".
  std::string_view almost_html = commented_out_html_tag_data;
  while (!almost_html.empty()) {
    almost_html.remove_suffix(1);
    EXPECT_EQ(SniffingResult::kMaybe, SniffForHTML(almost_html)) << almost_html;
  }

  // Explicit tests for an unfinished comment (some also covered by the prefix
  // tests above).
  EXPECT_EQ(SniffingResult::kMaybe, SniffForHTML(""));
  EXPECT_EQ(SniffingResult::kMaybe, SniffForHTML("<!"));
  EXPECT_EQ(SniffingResult::kMaybe, SniffForHTML("<!-- unterminated..."));
  EXPECT_EQ(SniffingResult::kMaybe,
            SniffForHTML("<!-- blah --> <html> no newline yet"));

  // UTF-8 BOM (https://en.wikipedia.org/wiki/Byte_order_mark#UTF-8) followed by
  // valid HTML tags.
  EXPECT_EQ(SniffingResult::kYes, SniffForHTML("\xEF\xBB\xBF<html><body>"));
}

TEST_P(OrbSnifferTest, SniffForXML) {
  std::string_view xml_data(
      "   \t \r \n \f    <?xml version=\"1.0\"?>\n <catalog");
  std::string_view non_xml_data("        var name=window.location;\nadfadf");
  std::string_view empty_data("");

  EXPECT_EQ(SniffingResult::kYes, SniffForXML(xml_data));
  EXPECT_EQ(SniffingResult::kNo, SniffForXML(non_xml_data));

  // Empty string should be indeterminate.
  EXPECT_EQ(SniffingResult::kMaybe, SniffForXML(empty_data));

  // UTF-8 BOM (https://en.wikipedia.org/wiki/Byte_order_mark#UTF-8) followed by
  // valid XML tags.
  EXPECT_EQ(SniffingResult::kYes,
            SniffForXML("\xEF\xBB\xBF<?xml version=\"1.0\"?>\n <catalog"));
}

TEST_P(OrbSnifferTest, SniffForJSON) {
  std::string_view json_data("\t\t\r\n   { \"name\" : \"chrome\", ");
  std::string_view json_corrupt_after_first_key(
      "\t\t\r\n\f   { \"name\" :^^^^!!@#\1\", ");
  std::string_view json_data2("{ \"key   \\\"  \"          \t\t\r\n:");
  std::string_view non_json_data0("\t\t\r\n   { name : \"chrome\", ");
  std::string_view non_json_data1("\t\t\r\n   foo({ \"name\" : \"chrome\", ");

  EXPECT_EQ(SniffingResult::kYes, SniffForJSON(json_data));
  EXPECT_EQ(SniffingResult::kYes, SniffForJSON(json_corrupt_after_first_key));

  EXPECT_EQ(SniffingResult::kYes, SniffForJSON(json_data2));

  // All prefixes prefixes of |json_data2| ought to be indeterminate.
  std::string_view almost_json = json_data2;
  while (!almost_json.empty()) {
    almost_json.remove_suffix(1);
    EXPECT_EQ(SniffingResult::kMaybe, SniffForJSON(almost_json)) << almost_json;
  }

  EXPECT_EQ(SniffingResult::kNo, SniffForJSON(non_json_data0));
  EXPECT_EQ(SniffingResult::kNo, SniffForJSON(non_json_data1));

  EXPECT_EQ(SniffingResult::kYes, SniffForJSON(R"({"" : 1})"))
      << "Empty strings are accepted";
  EXPECT_EQ(SniffingResult::kNo, SniffForJSON(R"({'' : 1})"))
      << "Single quotes are not accepted";
  EXPECT_EQ(SniffingResult::kYes, SniffForJSON("{\"\\\"\" : 1}"))
      << "Escaped quotes are recognized";
  EXPECT_EQ(SniffingResult::kYes, SniffForJSON(R"({"\\\u000a" : 1})"))
      << "Escaped control characters are recognized";
  EXPECT_EQ(SniffingResult::kMaybe, SniffForJSON(R"({"\\\u00)"))
      << "Incomplete escape results in maybe";
  EXPECT_EQ(SniffingResult::kMaybe, SniffForJSON("{\"\\"))
      << "Incomplete escape results in maybe";
  EXPECT_EQ(SniffingResult::kMaybe, SniffForJSON("{\"\\\""))
      << "Incomplete escape results in maybe";
  EXPECT_EQ(SniffingResult::kYes, SniffForJSON("{\"\n\" : true}"))
      << "Unescaped control characters are accepted (a bit more like "
      << "Javascript than strict reading of the JSON spec)";
  EXPECT_EQ(SniffingResult::kNo, SniffForJSON("{}"))
      << "Empty dictionary is not recognized (since it's valid JS too)";
  EXPECT_EQ(SniffingResult::kNo, SniffForJSON("[true, false, 1, 2]"))
      << "Lists dictionary are not recognized (since they're valid JS too)";
  EXPECT_EQ(SniffingResult::kNo, SniffForJSON(R"({":"})"))
      << "A colon character inside a string does not trigger a match";

  // UTF-8 BOM (https://en.wikipedia.org/wiki/Byte_order_mark#UTF-8) followed by
  // valid JSON.
  EXPECT_EQ(SniffingResult::kYes,
            SniffForJSON("\xEF\xBB\xBF   { \"name\" : \"chrome\", "));
}

TEST_P(OrbSnifferTest, SniffForFetchOnlyResource) {
  constexpr auto kPrefixes = std::to_array<std::string_view>({
      ")]}'",
      "{}&&",
      "{} &&",
      "for(;;);",
      "while(1);",
      "for (;;);",
      "while (1);",
  });

  // All whitespace characters listed by
  // https://infra.spec.whatwg.org/#ascii-whitespace.
  constexpr auto kWhitespaceStrings =
      std::to_array<std::pair<std::string_view, std::string_view>>({
          {"", "none"},
          {"\u0009", "tab"},
          {"\u000a", "lf"},
          {"\u000c", "ff"},
          {"\u000d", "cr"},
          {"\u0020", "space"},
          {" \t\r\n\f ", "mixed"},
      });

  for (std::string_view prefix : kPrefixes) {
    for (const auto& [whitespace, name] : kWhitespaceStrings) {
      SCOPED_TRACE(testing::Message() << "Prefix: `" << prefix
                                      << "`, whitespace: `" << name << "`");
      std::string prefix_with_whitespace = base::StrCat({whitespace, prefix});
      EXPECT_EQ(SniffingResult::kYes,
                SniffForFetchOnlyResource(prefix_with_whitespace));
      EXPECT_EQ(SniffingResult::kYes,
                SniffForFetchOnlyResource(
                    base::StrCat({prefix_with_whitespace, "\n[1, 2, 3]"})));
      EXPECT_EQ(SniffingResult::kYes,
                SniffForFetchOnlyResource(
                    base::StrCat({"\xEF\xBB\xBF", prefix_with_whitespace})));
      EXPECT_EQ(SniffingResult::kYes,
                SniffForFetchOnlyResource(base::StrCat(
                    {"\xEF\xBB\xBF", prefix_with_whitespace, "\n[1, 2, 3]"})));

      // All proper prefixes of `whitespace + prefix` (including "{}" via
      // "{}&&") should return kMaybe.
      std::string_view partial = prefix_with_whitespace;
      while (!partial.empty()) {
        partial.remove_suffix(1);
        EXPECT_EQ(SniffingResult::kMaybe, SniffForFetchOnlyResource(partial))
            << partial;
      }
    }
  }

  // Empty, BOM-only, and whitespace-only inputs are indeterminate.
  EXPECT_EQ(SniffingResult::kMaybe, SniffForFetchOnlyResource(""));
  EXPECT_EQ(SniffingResult::kMaybe, SniffForFetchOnlyResource("\xEF\xBB\xBF"));
  EXPECT_EQ(SniffingResult::kMaybe, SniffForFetchOnlyResource(" \t\r\n\f "));
  EXPECT_EQ(SniffingResult::kMaybe,
            SniffForFetchOnlyResource("\xEF\xBB\xBF \t\r\n\f "));

  // Falls back to SniffForJSON when no parser-breaker prefix matches, with and
  // without leading BOM/whitespace.
  EXPECT_EQ(SniffingResult::kYes,
            SniffForFetchOnlyResource(R"({"name": "chrome"})"));
  EXPECT_EQ(SniffingResult::kYes,
            SniffForFetchOnlyResource("\t\r\n\f { \"name\" : \"chrome\" }"));
  EXPECT_EQ(SniffingResult::kYes,
            SniffForFetchOnlyResource(
                "\xEF\xBB\xBF \t\r\n { \"name\" : \"chrome\" }"));
  EXPECT_EQ(SniffingResult::kMaybe, SniffForFetchOnlyResource("  { \"name\" "));

  // Valid JS and non-fetch-only inputs should return kNo.
  EXPECT_EQ(SniffingResult::kNo, SniffForFetchOnlyResource("var x = 1;"));
  EXPECT_EQ(SniffingResult::kNo,
            SniffForFetchOnlyResource(" \t\r\n\f var x = 1;"));
  EXPECT_EQ(SniffingResult::kNo,
            SniffForFetchOnlyResource("  for (let i = 0; i < 1; ++i);"));
  EXPECT_EQ(SniffingResult::kNo, SniffForFetchOnlyResource("  while (false);"));
  EXPECT_EQ(SniffingResult::kNo, SniffForFetchOnlyResource("{}\n"));
  EXPECT_EQ(SniffingResult::kNo, SniffForFetchOnlyResource(" \t\r\n\f {}\n"));
  EXPECT_EQ(SniffingResult::kNo, SniffForFetchOnlyResource("  {};"));
  EXPECT_EQ(SniffingResult::kNo, SniffForFetchOnlyResource("[1, 2, 3]"));
  EXPECT_EQ(SniffingResult::kNo,
            SniffForFetchOnlyResource(" \t\r\n\f [1, 2, 3]"));

  // Parser-breaker matching is case-sensitive.
  EXPECT_EQ(SniffingResult::kNo, SniffForFetchOnlyResource("FOR(;;);"));
  EXPECT_EQ(SniffingResult::kNo, SniffForFetchOnlyResource("WHILE(1);"));
  EXPECT_EQ(SniffingResult::kNo, SniffForFetchOnlyResource(" \nWHILE(1);"));

  // Only ASCII whitespace is skipped before parser-breaker prefixes.
  EXPECT_EQ(SniffingResult::kNo, SniffForFetchOnlyResource("\u2028)]}'\n"));
  EXPECT_EQ(SniffingResult::kNo, SniffForFetchOnlyResource("\u2029for(;;);"));
  EXPECT_EQ(SniffingResult::kNo, SniffForFetchOnlyResource("\v)]}'\n"));

  // UTF-8 BOM is only stripped once, and only at the start of the input.
  EXPECT_EQ(SniffingResult::kNo,
            SniffForFetchOnlyResource("\xEF\xBB\xBF\xEF\xBB\xBF{\"a\":1}"));
  EXPECT_EQ(SniffingResult::kNo,
            SniffForFetchOnlyResource(" \xEF\xBB\xBF{\"a\":1}"));
  EXPECT_EQ(SniffingResult::kNo,
            SniffForFetchOnlyResource("\xEF\xBB\xBF \xEF\xBB\xBF{\"a\":1}"));
  EXPECT_EQ(SniffingResult::kNo,
            SniffForFetchOnlyResource(" \xEF\xBB\xBF)]}'\n"));
}

void SniffForHTMLParity(std::string_view data) {
  EXPECT_EQ(internal::SniffForHTMLCpp(data), internal::SniffForHTMLRust(data));
}
FUZZ_TEST(OrbSnifferParityTest, SniffForHTMLParity);

void SniffForXMLParity(std::string_view data) {
  EXPECT_EQ(internal::SniffForXMLCpp(data), internal::SniffForXMLRust(data));
}
FUZZ_TEST(OrbSnifferParityTest, SniffForXMLParity);

void SniffForJSONParity(std::string_view data) {
  EXPECT_EQ(internal::SniffForJSONCpp(data), internal::SniffForJSONRust(data));
}
FUZZ_TEST(OrbSnifferParityTest, SniffForJSONParity);

void SniffForFetchOnlyResourceParity(std::string_view data) {
  EXPECT_EQ(internal::SniffForFetchOnlyResourceCpp(data),
            internal::SniffForFetchOnlyResourceRust(data));
}
FUZZ_TEST(OrbSnifferParityTest, SniffForFetchOnlyResourceParity);

}  // namespace
}  // namespace network::orb
