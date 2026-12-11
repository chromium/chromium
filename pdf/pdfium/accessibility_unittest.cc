// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "pdf/accessibility.h"

#include <array>
#include <ranges>
#include <string>

#include "base/compiler_specific.h"
#include "base/containers/fixed_flat_map.h"
#include "base/containers/flat_map.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/test/scoped_feature_list.h"
#include "pdf/accessibility_structs.h"
#include "pdf/pdf_accessibility_constants_helper.h"
#include "pdf/pdf_features.h"
#include "pdf/pdfium/pdfium_engine.h"
#include "pdf/pdfium/pdfium_test_base.h"
#include "pdf/test/test_client.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/pdfium/public/fpdf_edit.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/vector2d.h"

namespace chrome_pdf {

using AccessibilityTest = PDFiumTestBase;

std::string_view PdfTagTypeToString(const PdfTagType& tag_type) {
  static const auto kPdfTagTypeToStringMap = []() {
    base::flat_map<PdfTagType, std::string_view> reverse_map;
    for (const auto& [str, type] : GetPdfTagTypeMap()) {
      reverse_map[type] = str;
    }
    return reverse_map;
  }();

  if (auto iter = kPdfTagTypeToStringMap.find(tag_type);
      iter != kPdfTagTypeToStringMap.end()) {
    return iter->second;
  }
  return "Unknown";
}

std::string AccessibilityStructureElementToString(
    const AccessibilityStructureElement& element) {
  static constexpr std::string_view kLevelPrefix = "\n++";
  std::string element_str =
      base::StrCat({"/S /", PdfTagTypeToString(element.type)});
  if (!element.language.empty()) {
    base::StrAppend(&element_str, {" /Lang (", element.language, ")"});
  }
  if (!element.alt_text.empty()) {
    base::StrAppend(&element_str, {" /Alt (", element.alt_text, ")"});
  }
  if (!element.abbreviation_expansion.empty()) {
    base::StrAppend(&element_str,
                    {" /E (", element.abbreviation_expansion, ")"});
  }
  if (!element.actual_text.empty()) {
    base::StrAppend(&element_str, {" /ActualText (", element.actual_text, ")"});
  }
  if (!element.associated_text_runs_if_available.empty()) {
    base::StrAppend(&element_str, {" AssociatedTextRunLens={"});
    for (const AccessibilityTextRunInfo* text_run :
         element.associated_text_runs_if_available) {
      base::StrAppend(&element_str, {" ", base::NumberToString(text_run->len)});
    }
    base::StrAppend(&element_str, {" }"});
  }
  if (element.associated_image_if_available) {
    base::StrAppend(
        &element_str,
        {" AssociatedImage={page_object_index=",
         base::NumberToString(
             element.associated_image_if_available->page_object_index),
         " bounds=", element.associated_image_if_available->bounds.ToString(),
         "}"});
  }
  for (const auto& child : element.children) {
    if (!child) {
      // Null children can occur for pages without structure trees.
      continue;
    }
    std::string child_str = AccessibilityStructureElementToString(*child);

    base::ReplaceChars(child_str, "\n", kLevelPrefix, &child_str);
    base::StrAppend(&element_str, {kLevelPrefix, child_str});
  }
  return element_str;
}

double GetExpectedCharWidth(bool using_test_fonts, size_t i, double expected) {
  if (!using_test_fonts) {
    return expected;
  }
  static constexpr auto kTestFontCharWidths = std::to_array<double>({
      11.647999, 7.008003,  4.447998,  4.608002,  8.431995,  3.104008,
      4.335999,  11.680000, 7.615997,  5.552002,  4.575996,  9.648003,
      3.248009,  0.0,       0.0,       16.320000, 11.861336, 11.861336,
      12.352005, 10.858658, 11.285332, 12.864006, 4.074661,  6.229332,
      15.850670, 12.757339, 6.890671,  4.053329,  13.034668, 2.069336,
  });
  return kTestFontCharWidths[i];
}

// NOTE: This test is sensitive to font metrics from the underlying platform.
// If changes to fonts on the system or to font code like FreeType cause this
// test to fail, please feel free to rebase the test expectations here, or
// update the GetExpected... functions above. If that becomes too much of a
// burden, consider changing the checks to just make sure the font metrics look
// sane.
TEST_P(AccessibilityTest, GetAccessibilityPage) {
  static constexpr size_t kExpectedTextRunCount = 2;
  struct ExpectedTextRuns {
    uint32_t len;
    double font_size;
    float bounds_x;
    float bounds_y;
    float bounds_w;
    float bounds_h;
  };
  static constexpr auto kExpectedTextRuns =
      std::to_array<ExpectedTextRuns>({
          {15, 12, 26.666666f, 189.333328f, 84.000008f, 13.333344f},
          {15, 16, 28.000000f, 117.333334f, 152.000000f, 19.999992f},
      });
  static constexpr auto kTestFontExpectedTextRuns =
      std::to_array<ExpectedTextRuns>({
          {15, 12, 26.970669f, 189.07202f, 84.384003f, 13.167999f},
          {15, 16, 27.690666f, 117.61069f, 152.36267f, 20.266663f},
      });
  static_assert(std::size(kExpectedTextRuns) == kExpectedTextRunCount,
                "Bad test expectation count");

  static constexpr size_t kExpectedCharCount = 30;
  static constexpr auto kExpectedChars =
      std::to_array<AccessibilityCharInfo>({
          {'H', 12},     {'e', 6.6666}, {'l', 5.3333}, {'l', 4},
          {'o', 8},      {',', 4},      {' ', 4},      {'w', 12},
          {'o', 6.6666}, {'r', 6.6666}, {'l', 4},      {'d', 9.3333},
          {'!', 4},      {'\r', 0},     {'\n', 0},     {'G', 16},
          {'o', 12},     {'o', 12},     {'d', 12},     {'b', 10.6666},
          {'y', 12},     {'e', 12},     {',', 4},      {' ', 6.6666},
          {'w', 16},     {'o', 12},     {'r', 8},      {'l', 4},
          {'d', 12},     {'!', 2.6666},
      });
  static_assert(std::size(kExpectedChars) == kExpectedCharCount,
                "Bad test expectation count");

  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  ASSERT_EQ(2, engine->GetNumberOfPages());
  AccessibilityPageInfo page_info;
  std::vector<AccessibilityTextRunInfo> text_runs;
  std::vector<AccessibilityCharInfo> chars;
  AccessibilityPageObjects page_objects;
  GetAccessibilityInfo(engine.get(), 0, page_info, text_runs, chars,
                       page_objects);
  EXPECT_EQ(0u, page_info.page_index);
  EXPECT_EQ(gfx::Rect(5, 3, 266, 266), page_info.bounds);
  EXPECT_EQ(text_runs.size(), page_info.text_run_count);
  EXPECT_EQ(chars.size(), page_info.char_count);

  bool using_test_fonts = UsingTestFonts();
  const auto& expected_runs =
      using_test_fonts ? kTestFontExpectedTextRuns : kExpectedTextRuns;
  // Native platform fonts have sub-point differences without rounding.
  const double tolerance = using_test_fonts ? 0.001 : 1.5;

  ASSERT_EQ(kExpectedTextRunCount, text_runs.size());
  for (size_t i = 0; i < kExpectedTextRunCount; ++i) {
    const auto& expected = expected_runs[i];
    EXPECT_EQ(expected.len, text_runs[i].len) << i;
    EXPECT_FLOAT_EQ(expected.font_size, text_runs[i].style.font_size) << i;
    EXPECT_NEAR(expected.bounds_x, text_runs[i].bounds.x(), tolerance) << i;
    EXPECT_NEAR(expected.bounds_y, text_runs[i].bounds.y(), tolerance) << i;
    EXPECT_NEAR(expected.bounds_w, text_runs[i].bounds.width(), tolerance) << i;
    EXPECT_NEAR(expected.bounds_h, text_runs[i].bounds.height(), tolerance)
        << i;
    EXPECT_EQ(AccessibilityTextDirection::kLeftToRight, text_runs[i].direction);
  }

  ASSERT_EQ(kExpectedCharCount, chars.size());
  for (size_t i = 0; i < kExpectedCharCount; ++i) {
    const auto& expected = kExpectedChars[i];
    EXPECT_EQ(expected.unicode_character, chars[i].unicode_character) << i;
    double expected_char_width =
        GetExpectedCharWidth(using_test_fonts, i, expected.char_width);
    EXPECT_NEAR(expected_char_width, chars[i].char_width, tolerance) << i;
  }
}

TEST_P(AccessibilityTest, AccessibilityStructureTree) {
  base::test::ScopedFeatureList pdf_tags;
  pdf_tags.InitAndEnableFeature(features::kPdfTags);

  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("tags.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  std::unique_ptr<AccessibilityStructureElement> doc_structure =
      engine->GetStructureTree();
  ASSERT_TRUE(doc_structure);

  static constexpr char kExpectedStructureTree[] = R"(/S /Document /Lang (en-US)
++/S /Part
++++/S /Document /Lang (en-US)
++++++/S /Art AssociatedTextRunLens={ 9 }
++++++/S /BlockQuote AssociatedTextRunLens={ 12 }
++++++/S /P AssociatedTextRunLens={ 11 }
++++++/S /H1 AssociatedTextRunLens={ 10 }
++++++/S /H2 AssociatedTextRunLens={ 8 })";

  EXPECT_EQ(kExpectedStructureTree,
            AccessibilityStructureElementToString(*doc_structure));
}

TEST_P(AccessibilityTest, AccessibilityStructureTreeWithImages) {
  base::test::ScopedFeatureList pdf_tags;
  pdf_tags.InitAndEnableFeature(features::kPdfTags);

  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("image_alt_text.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  std::unique_ptr<AccessibilityStructureElement> doc_structure =
      engine->GetStructureTree();
  ASSERT_TRUE(doc_structure);

  static constexpr char kExpectedStructureTree[] = R"(/S /Document /Lang (en-US)
++/S /Part
++++/S /Document
++++++/S /P
++++++++/S /Figure /Alt (Image 1) AssociatedImage={page_object_index=0 bounds=380,78 67x68}
++++++++/S /Figure /Alt (Image 2) AssociatedImage={page_object_index=1 bounds=380,385 27x28}
++++++++/S /Figure /Alt (Image 3) AssociatedImage={page_object_index=2 bounds=380,678 1x1})";

  EXPECT_EQ(kExpectedStructureTree,
            AccessibilityStructureElementToString(*doc_structure));
}

TEST_P(AccessibilityTest, AccessibilityStructureTreeWithExpansion) {
  base::test::ScopedFeatureList pdf_tags;
  pdf_tags.InitAndEnableFeature(features::kPdfTags);

  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("abbreviation_expansion.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  std::unique_ptr<AccessibilityStructureElement> doc_structure =
      engine->GetStructureTree();
  ASSERT_TRUE(doc_structure);

  static constexpr char kExpectedStructureTree[] =
      R"(/S /Document /Lang (en-US)
++/S /Part
++++/S /Document /Lang (en-US)
++++++/S /P AssociatedTextRunLens={ 10 }
++++++/S /Span /E (Portable Document Format) AssociatedTextRunLens={ 11 }
++++++/S /P)";

  EXPECT_EQ(kExpectedStructureTree,
            AccessibilityStructureElementToString(*doc_structure));
}

TEST_P(AccessibilityTest, AccessibilityStructureTreeWithMultipleMCIDs) {
  base::test::ScopedFeatureList pdf_tags;
  pdf_tags.InitAndEnableFeature(features::kPdfTags);

  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("tagged_marked_content.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  std::unique_ptr<AccessibilityStructureElement> doc_structure =
      engine->GetStructureTree();
  ASSERT_TRUE(doc_structure);

  // tagged_marked_content.pdf contains a Part with 4 child structure elements:
  // - Element 0: MCID value 0 (single MCID, text run length 10)
  // - Element 1: MCID value 1 (single MCID, text run length 12)
  // - Element 2: MCID values 2 and 3 (multiple MCIDs with text run lengths 14
  //              and 9)
  // - Element 3: No MCIDs (empty)
  static constexpr char kExpectedStructureTree[] = R"(/S /Document
++/S /Part
++++/S /NonStruct AssociatedTextRunLens={ 10 }
++++/S /NonStruct AssociatedTextRunLens={ 12 }
++++/S /NonStruct AssociatedTextRunLens={ 14 9 }
++++/S /NonStruct)";

  // Verifies that structure elements with multiple MCIDs correctly associate
  // all their text runs, not just the first one.
  EXPECT_EQ(kExpectedStructureTree,
            AccessibilityStructureElementToString(*doc_structure));
}

TEST_P(AccessibilityTest, DocumentLanguageFromCatalog) {
  base::test::ScopedFeatureList pdf_tags;
  pdf_tags.InitAndEnableFeature(features::kPdfTags);

  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("tags.pdf"));
  ASSERT_TRUE(engine);

  std::unique_ptr<AccessibilityStructureElement> doc_structure =
      engine->GetStructureTree();
  ASSERT_TRUE(doc_structure);

  // Verify the document root has the language from the catalog's /Lang entry.
  EXPECT_EQ(PdfTagType::kDocument, doc_structure->type);
  EXPECT_EQ("en-US", doc_structure->language);
}

TEST_P(AccessibilityTest, TextRunLanguageFromMarkedContent) {
  base::test::ScopedFeatureList feature_list(
      ::features::kPdfAccessibilityHeuristicEnhancements);
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  FPDF_PAGE fpdf_page = page.GetPage();
  ASSERT_TRUE(fpdf_page);
  ASSERT_GE(FPDFPage_CountObjects(fpdf_page), 2);

  // Nested marks on the first object: the innermost /Lang ("fr") wins.
  FPDF_PAGEOBJECT first_object = FPDFPage_GetObject(fpdf_page, 0);
  ASSERT_TRUE(first_object);
  FPDF_PAGEOBJECTMARK outer_mark = FPDFPageObj_AddMark(first_object, "P");
  ASSERT_TRUE(outer_mark);
  ASSERT_TRUE(FPDFPageObjMark_SetStringParam(engine->doc(), first_object,
                                             outer_mark, "Lang", "en"));
  FPDF_PAGEOBJECTMARK inner_mark = FPDFPageObj_AddMark(first_object, "Span");
  ASSERT_TRUE(inner_mark);
  ASSERT_TRUE(FPDFPageObjMark_SetStringParam(engine->doc(), first_object,
                                             inner_mark, "Lang", "fr"));

  AccessibilityPageInfo page_info;
  std::vector<AccessibilityTextRunInfo> text_runs;
  std::vector<AccessibilityCharInfo> chars;
  AccessibilityPageObjects page_objects;
  GetAccessibilityInfo(engine.get(), 0, page_info, text_runs, chars,
                       page_objects);

  ASSERT_EQ(2u, text_runs.size());
  EXPECT_EQ("fr", text_runs[0].language);
  EXPECT_EQ("", text_runs[1].language);
}

TEST_P(AccessibilityTest, TextRunLanguageFromMarkedContentSplitsTextRun) {
  base::test::ScopedFeatureList feature_list(
      ::features::kPdfAccessibilityHeuristicEnhancements);
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("abbreviation_expansion.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  // In `abbreviation_expansion.pdf`, objects 1 ("PDF", 3 chars) and 2
  // (" format.", 8 chars) share the same style and line and normally merge into
  // a single 11-character text run. Adding a /Lang mark to object 1 splits them
  // into separate runs.
  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  FPDF_PAGE fpdf_page = page.GetPage();
  ASSERT_TRUE(fpdf_page);
  ASSERT_EQ(3, FPDFPage_CountObjects(fpdf_page));

  FPDF_PAGEOBJECT second_object = FPDFPage_GetObject(fpdf_page, 1);
  ASSERT_TRUE(second_object);
  FPDF_PAGEOBJECTMARK mark = FPDFPageObj_AddMark(second_object, "Span");
  ASSERT_TRUE(mark);
  ASSERT_TRUE(FPDFPageObjMark_SetStringParam(engine->doc(), second_object, mark,
                                             "Lang", "fr"));

  AccessibilityPageInfo page_info;
  std::vector<AccessibilityTextRunInfo> text_runs;
  std::vector<AccessibilityCharInfo> chars;
  AccessibilityPageObjects page_objects;
  GetAccessibilityInfo(engine.get(), 0, page_info, text_runs, chars,
                       page_objects);

  ASSERT_EQ(3u, text_runs.size());
  EXPECT_EQ(10u, text_runs[0].len);
  EXPECT_EQ("", text_runs[0].language);
  // The leading space of object 2 (" format.") is absorbed into `text_runs[1]`
  // because `CalculateTextRunInfoAt()` only checks style and language changes
  // on non-whitespace characters.
  EXPECT_EQ(4u, text_runs[1].len);
  EXPECT_EQ("fr", text_runs[1].language);
  EXPECT_EQ(7u, text_runs[2].len);
  EXPECT_EQ("", text_runs[2].language);
}

TEST_P(AccessibilityTest, TextRunLanguageFromMarkedContentFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      ::features::kPdfAccessibilityHeuristicEnhancements);
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("abbreviation_expansion.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  FPDF_PAGE fpdf_page = page.GetPage();
  ASSERT_TRUE(fpdf_page);
  ASSERT_EQ(3, FPDFPage_CountObjects(fpdf_page));

  FPDF_PAGEOBJECT second_object = FPDFPage_GetObject(fpdf_page, 1);
  ASSERT_TRUE(second_object);
  FPDF_PAGEOBJECTMARK mark = FPDFPageObj_AddMark(second_object, "Span");
  ASSERT_TRUE(mark);
  ASSERT_TRUE(FPDFPageObjMark_SetStringParam(engine->doc(), second_object, mark,
                                             "Lang", "fr"));

  AccessibilityPageInfo page_info;
  std::vector<AccessibilityTextRunInfo> text_runs;
  std::vector<AccessibilityCharInfo> chars;
  AccessibilityPageObjects page_objects;
  GetAccessibilityInfo(engine.get(), 0, page_info, text_runs, chars,
                       page_objects);

  // With the feature disabled, objects 1 and 2 remain merged in a single
  // 11-char run and no language is populated.
  ASSERT_EQ(2u, text_runs.size());
  EXPECT_EQ(10u, text_runs[0].len);
  EXPECT_EQ("", text_runs[0].language);
  EXPECT_EQ(11u, text_runs[1].len);
  EXPECT_EQ("", text_runs[1].language);
}

TEST_P(AccessibilityTest, GetAccessibilityPageWithTags) {
  base::test::ScopedFeatureList pdf_tags;
  pdf_tags.InitAndEnableFeature(features::kPdfTags);

  static constexpr std::array<uint32_t, 5> kExpectedTextRunLens = {
      /*"Article\r\n"*/ 9,
      /*"BlockQuote\r\n"*/ 12,
      /*"Paragraph\r\n"*/ 11,
      /*"Heading1\r\n"*/ 10,
      /*"Heading2"*/ 8,
  };

  static constexpr char kExpectedChars[] =
      "Article\r\nBlockQuote\r\nParagraph\r\nHeading1\r\nHeading2";

  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("tags.pdf"));
  ASSERT_TRUE(engine);

  ASSERT_EQ(1, engine->GetNumberOfPages());
  AccessibilityPageInfo page_info;
  std::vector<AccessibilityTextRunInfo> text_runs;
  std::vector<AccessibilityCharInfo> chars;
  AccessibilityPageObjects page_objects;
  GetAccessibilityInfo(engine.get(), 0, page_info, text_runs, chars,
                       page_objects);
  EXPECT_EQ(0u, page_info.page_index);
  EXPECT_EQ(gfx::Rect(5, 3, 816, 1056), page_info.bounds);
  EXPECT_EQ(text_runs.size(), page_info.text_run_count);
  EXPECT_EQ(chars.size(), page_info.char_count);

  ASSERT_EQ(kExpectedTextRunLens.size(), text_runs.size());
  for (const auto [expected_len, actual] :
       std::views::zip(kExpectedTextRunLens, text_runs)) {
    EXPECT_EQ(expected_len, actual.len);
  }

  ASSERT_EQ(std::size(kExpectedChars) - 1, chars.size());
  for (const auto [expected, actual] : std::views::zip(kExpectedChars, chars)) {
    EXPECT_EQ(static_cast<uint32_t>(expected), actual.unicode_character);
  }
}

TEST_P(AccessibilityTest, GetAccessibilityImageInfo) {
  static const auto kExpectedImageInfo = std::to_array<AccessibilityImageInfo>({
      {"Image 1", 0, {380, 78, 67, 68}, {}},
      {"Image 2", 0, {380, 385, 27, 28}, {}},
      {"Image 3", 0, {380, 678, 1, 1}, {}},
  });

  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("image_alt_text.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  AccessibilityPageInfo page_info;
  std::vector<AccessibilityTextRunInfo> text_runs;
  std::vector<AccessibilityCharInfo> chars;
  AccessibilityPageObjects page_objects;
  GetAccessibilityInfo(engine.get(), 0, page_info, text_runs, chars,
                       page_objects);
  EXPECT_EQ(0u, page_info.page_index);
  EXPECT_EQ(gfx::Rect(5, 3, 816, 1056), page_info.bounds);
  EXPECT_EQ(text_runs.size(), page_info.text_run_count);
  EXPECT_EQ(chars.size(), page_info.char_count);
  ASSERT_EQ(page_objects.images.size(), std::size(kExpectedImageInfo));

  for (size_t i = 0; i < page_objects.images.size(); ++i) {
    EXPECT_EQ(page_objects.images[i].alt_text, kExpectedImageInfo[i].alt_text);
    EXPECT_EQ(kExpectedImageInfo[i].bounds, page_objects.images[i].bounds);
    EXPECT_EQ(page_objects.images[i].text_run_index,
              kExpectedImageInfo[i].text_run_index);
  }
}

TEST_P(AccessibilityTest, GetUnderlyingTextRangeForRect) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());

  PDFiumPage& page = GetPDFiumPage(*engine, 0);

  // The test rect spans across [0, 4] char indices.
  int start_index = -1;
  int char_count = 0;
  EXPECT_TRUE(page.GetUnderlyingTextRangeForRect(
      gfx::RectF(20.0f, 50.0f, 26.0f, 8.0f), &start_index, &char_count));
  EXPECT_EQ(start_index, 0);
  EXPECT_EQ(char_count, 5);

  // The input rectangle is spanning across multiple lines.
  // GetUnderlyingTextRangeForRect() should return only the char indices
  // of first line.
  start_index = -1;
  char_count = 0;
  EXPECT_TRUE(page.GetUnderlyingTextRangeForRect(
      gfx::RectF(20.0f, 0.0f, 26.0f, 58.0f), &start_index, &char_count));
  EXPECT_EQ(start_index, 0);
  EXPECT_EQ(char_count, 5);

  // There is no text below this rectangle. So, GetUnderlyingTextRangeForRect()
  // will return false and not change the dummy values set here.
  start_index = -9;
  char_count = -10;
  EXPECT_FALSE(page.GetUnderlyingTextRangeForRect(
      gfx::RectF(10.0f, 10.0f, 0.0f, 0.0f), &start_index, &char_count));
  EXPECT_EQ(start_index, -9);
  EXPECT_EQ(char_count, -10);
}

// This class overrides TestClient to record points received when a scroll
// call is made by tests.
class ScrollEnabledTestClient : public TestClient {
 public:
  explicit ScrollEnabledTestClient(bool use_skia_renderer)
      : TestClient(use_skia_renderer) {}
  ScrollEnabledTestClient(const ScrollEnabledTestClient&) = delete;
  ScrollEnabledTestClient& operator=(const ScrollEnabledTestClient&) = delete;
  ~ScrollEnabledTestClient() override = default;

  // Records the scroll delta received in a ScrollBy action request from tests.
  void ScrollBy(const gfx::Vector2d& scroll_delta) override {
    received_scroll_delta_ = scroll_delta;
  }

  // Returns the scroll delta received in a ScrollBy action for validation in
  // tests.
  const gfx::Vector2d& GetScrollRequestDelta() const {
    return received_scroll_delta_;
  }

 private:
  gfx::Vector2d received_scroll_delta_;
};

TEST_P(AccessibilityTest, ScrollIntoViewActionHandling) {
  // This test checks that accessibility scroll action is passed
  // on to the ScrollEnabledTestClient implementation.
  ScrollEnabledTestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("rectangles_multi_pages.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({400, 400});
  AccessibilityActionData action_data;
  action_data.action = AccessibilityAction::kScrollToMakeVisible;
  action_data.target_rect = {{120, 0}, {10, 10}};

  // Horizontal and Vertical scroll alignment of none should not scroll.
  action_data.horizontal_scroll_alignment = AccessibilityScrollAlignment::kNone;
  action_data.vertical_scroll_alignment = AccessibilityScrollAlignment::kNone;
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ(gfx::Vector2d(0, 0), client.GetScrollRequestDelta());

  action_data.horizontal_scroll_alignment = AccessibilityScrollAlignment::kLeft;
  action_data.vertical_scroll_alignment = AccessibilityScrollAlignment::kTop;
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ(gfx::Vector2d(120, 0), client.GetScrollRequestDelta());

  action_data.horizontal_scroll_alignment = AccessibilityScrollAlignment::kLeft;
  action_data.vertical_scroll_alignment = AccessibilityScrollAlignment::kBottom;
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ(gfx::Vector2d(120, -400), client.GetScrollRequestDelta());

  action_data.horizontal_scroll_alignment =
      AccessibilityScrollAlignment::kRight;
  action_data.vertical_scroll_alignment = AccessibilityScrollAlignment::kTop;
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ(gfx::Vector2d(-280, 0), client.GetScrollRequestDelta());

  action_data.horizontal_scroll_alignment =
      AccessibilityScrollAlignment::kRight;
  action_data.vertical_scroll_alignment = AccessibilityScrollAlignment::kBottom;
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ(gfx::Vector2d(-280, -400), client.GetScrollRequestDelta());

  action_data.horizontal_scroll_alignment =
      AccessibilityScrollAlignment::kCenter;
  action_data.vertical_scroll_alignment = AccessibilityScrollAlignment::kCenter;
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ(gfx::Vector2d(-80, -200), client.GetScrollRequestDelta());

  // Simulate a 150% zoom update in the PDFiumEngine.
  engine->PluginSizeUpdated({600, 600});

  action_data.horizontal_scroll_alignment = AccessibilityScrollAlignment::kNone;
  action_data.vertical_scroll_alignment = AccessibilityScrollAlignment::kNone;
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ(gfx::Vector2d(0, 0), client.GetScrollRequestDelta());

  action_data.horizontal_scroll_alignment = AccessibilityScrollAlignment::kLeft;
  action_data.vertical_scroll_alignment = AccessibilityScrollAlignment::kTop;
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ(gfx::Vector2d(120, 0), client.GetScrollRequestDelta());

  action_data.horizontal_scroll_alignment = AccessibilityScrollAlignment::kLeft;
  action_data.vertical_scroll_alignment = AccessibilityScrollAlignment::kBottom;
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ(gfx::Vector2d(120, -600), client.GetScrollRequestDelta());

  action_data.horizontal_scroll_alignment =
      AccessibilityScrollAlignment::kRight;
  action_data.vertical_scroll_alignment = AccessibilityScrollAlignment::kTop;
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ(gfx::Vector2d(-480, 0), client.GetScrollRequestDelta());

  action_data.horizontal_scroll_alignment =
      AccessibilityScrollAlignment::kRight;
  action_data.vertical_scroll_alignment = AccessibilityScrollAlignment::kBottom;
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ(gfx::Vector2d(-480, -600), client.GetScrollRequestDelta());

  action_data.horizontal_scroll_alignment =
      AccessibilityScrollAlignment::kCenter;
  action_data.vertical_scroll_alignment = AccessibilityScrollAlignment::kCenter;
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ(gfx::Vector2d(-180, -300), client.GetScrollRequestDelta());
}

TEST_P(AccessibilityTest, ScrollToNearestEdge) {
  ScrollEnabledTestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("rectangles_multi_pages.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({400, 400});
  AccessibilityActionData action_data;
  action_data.action = AccessibilityAction::kScrollToMakeVisible;

  action_data.horizontal_scroll_alignment =
      AccessibilityScrollAlignment::kClosestToEdge;
  action_data.vertical_scroll_alignment =
      AccessibilityScrollAlignment::kClosestToEdge;
  // Point which is in the middle of the viewport.
  action_data.target_rect = {{200, 200}, {10, 10}};
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ(gfx::Vector2d(200, 200), client.GetScrollRequestDelta());

  // Point which is near the top left of the viewport.
  action_data.target_rect = {{199, 199}, {10, 10}};
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ(gfx::Vector2d(199, 199), client.GetScrollRequestDelta());

  // Point which is near the top right of the viewport
  action_data.target_rect = {{201, 199}, {10, 10}};
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ(gfx::Vector2d(-199, 199), client.GetScrollRequestDelta());

  // Point which is near the bottom left of the viewport.
  action_data.target_rect = {{199, 201}, {10, 10}};
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ(gfx::Vector2d(199, -199), client.GetScrollRequestDelta());

  // Point which is near the bottom right of the viewport
  action_data.target_rect = {{201, 201}, {10, 10}};
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ(gfx::Vector2d(-199, -199), client.GetScrollRequestDelta());
}

TEST_P(AccessibilityTest, ScrollToGlobalPoint) {
  ScrollEnabledTestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("rectangles_multi_pages.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({400, 400});
  AccessibilityActionData action_data;
  action_data.action = AccessibilityAction::kScrollToGlobalPoint;

  // Scroll up if global point is below the target rect
  action_data.target_rect = {{201, 201}, {10, 10}};
  action_data.target_point = gfx::Point(230, 230);
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ(gfx::Vector2d(-29, -29), client.GetScrollRequestDelta());

  // Scroll down if global point is above the target rect
  action_data.target_rect = {{230, 230}, {10, 10}};
  action_data.target_point = gfx::Point(201, 201);
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ(gfx::Vector2d(29, 29), client.GetScrollRequestDelta());
}

// This class is required to just override the NavigateTo
// functionality for testing in a specific way. It will
// keep the TestClient class clean for extension by others.
class NavigationEnabledTestClient : public TestClient {
 public:
  explicit NavigationEnabledTestClient(bool use_skia_renderer)
      : TestClient(use_skia_renderer) {}
  NavigationEnabledTestClient(const NavigationEnabledTestClient&) = delete;
  NavigationEnabledTestClient& operator=(const NavigationEnabledTestClient&) =
      delete;
  ~NavigationEnabledTestClient() override = default;

  void NavigateTo(const std::string& url,
                  ui::mojom::WindowOpenDisposition disposition) override {
    url_ = url;
    disposition_ = disposition;
  }

  void NavigateToDestination(int page,
                             const float* x_in_pixels,
                             const float* y_in_pixels,
                             const float* zoom) override {
    page_ = page;
    if (x_in_pixels)
      x_in_pixels_ = *x_in_pixels;
    if (y_in_pixels)
      y_in_pixels_ = *y_in_pixels;
    if (zoom)
      zoom_ = *zoom;
  }

  const std::string& url() const { return url_; }
  ui::mojom::WindowOpenDisposition disposition() const { return disposition_; }
  int page() const { return page_; }
  int x_in_pixels() const { return x_in_pixels_; }
  int y_in_pixels() const { return y_in_pixels_; }
  float zoom() const { return zoom_; }

 private:
  std::string url_;
  ui::mojom::WindowOpenDisposition disposition_ =
      ui::mojom::WindowOpenDisposition::kUnknown;
  int page_ = -1;
  float x_in_pixels_ = 0;
  float y_in_pixels_ = 0;
  float zoom_ = 0;
};

TEST_P(AccessibilityTest, WebLinkClickActionHandling) {
  NavigationEnabledTestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("weblinks.pdf"));
  ASSERT_TRUE(engine);

  AccessibilityActionData action_data;
  action_data.action = AccessibilityAction::kDoDefaultAction;
  action_data.page_index = 0;
  action_data.annotation_type = AccessibilityAnnotationType::kLink;
  action_data.annotation_index = 0;
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ("http://yahoo.com", client.url());
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kCurrentTab,
            client.disposition());
}

TEST_P(AccessibilityTest, InternalLinkClickActionHandling) {
  NavigationEnabledTestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("link_annots.pdf"));
  ASSERT_TRUE(engine);

  AccessibilityActionData action_data;
  action_data.action = AccessibilityAction::kDoDefaultAction;
  action_data.page_index = 0;
  action_data.annotation_type = AccessibilityAnnotationType::kLink;
  action_data.annotation_index = 1;
  engine->HandleAccessibilityAction(action_data);
  EXPECT_EQ(1, client.page());
  EXPECT_EQ(266, client.x_in_pixels());
  EXPECT_EQ(89, client.y_in_pixels());
  EXPECT_FLOAT_EQ(1.75, client.zoom());
  EXPECT_TRUE(client.url().empty());
}

TEST_P(AccessibilityTest, GetAccessibilityLinkInfo) {
  auto expected_link_info = std::to_array<AccessibilityLinkInfo>({
      {"http://yahoo.com", 0, {75, 191, 110, 16}, {1, 1}},
      {"http://bing.com", 1, {131, 121, 138, 20}, {4, 1}},
      {"http://google.com", 2, {82, 67, 161, 21}, {7, 1}},
  });

  if (UsingTestFonts()) {
    expected_link_info[0].bounds = {75, 192, 110, 15};
    expected_link_info[1].bounds = {131, 120, 138, 22};
  }

  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("weblinks.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  AccessibilityPageInfo page_info;
  std::vector<AccessibilityTextRunInfo> text_runs;
  std::vector<AccessibilityCharInfo> chars;
  AccessibilityPageObjects page_objects;
  GetAccessibilityInfo(engine.get(), 0, page_info, text_runs, chars,
                       page_objects);
  EXPECT_EQ(0u, page_info.page_index);
  EXPECT_EQ(gfx::Rect(5, 3, 533, 266), page_info.bounds);
  EXPECT_EQ(text_runs.size(), page_info.text_run_count);
  EXPECT_EQ(chars.size(), page_info.char_count);
  ASSERT_EQ(page_objects.links.size(), std::size(expected_link_info));

  for (size_t i = 0; i < page_objects.links.size(); ++i) {
    const AccessibilityLinkInfo& link_info = page_objects.links[i];
    EXPECT_EQ(link_info.url, expected_link_info[i].url);
    EXPECT_EQ(link_info.index_in_page, expected_link_info[i].index_in_page);
    EXPECT_EQ(expected_link_info[i].bounds, link_info.bounds);
    EXPECT_EQ(link_info.text_range.index,
              expected_link_info[i].text_range.index);
    EXPECT_EQ(link_info.text_range.count,
              expected_link_info[i].text_range.count);
  }
}

TEST_P(AccessibilityTest, GetAccessibilityHighlightInfo) {
  constexpr uint32_t kHighlightDefaultColor = MakeARGB(255, 255, 255, 0);
  constexpr uint32_t kHighlightRedColor = MakeARGB(102, 230, 0, 0);
  constexpr uint32_t kHighlightNoColor = MakeARGB(0, 0, 0, 0);
  static const auto kExpectedHighlightInfo =
      std::to_array<AccessibilityHighlightInfo>({
          {"Text Note", 0, kHighlightDefaultColor, {5, 196, 49, 26}, {0, 1}},
          {"", 1, kHighlightRedColor, {110, 196, 77, 26}, {2, 1}},
          {"", 2, kHighlightNoColor, {192, 196, 13, 26}, {3, 1}},
      });

  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("highlights.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  AccessibilityPageInfo page_info;
  std::vector<AccessibilityTextRunInfo> text_runs;
  std::vector<AccessibilityCharInfo> chars;
  AccessibilityPageObjects page_objects;
  GetAccessibilityInfo(engine.get(), 0, page_info, text_runs, chars,
                       page_objects);
  EXPECT_EQ(0u, page_info.page_index);
  EXPECT_EQ(gfx::Rect(5, 3, 533, 266), page_info.bounds);
  EXPECT_EQ(text_runs.size(), page_info.text_run_count);
  EXPECT_EQ(chars.size(), page_info.char_count);
  ASSERT_EQ(page_objects.highlights.size(), std::size(kExpectedHighlightInfo));

  for (size_t i = 0; i < page_objects.highlights.size(); ++i) {
    const AccessibilityHighlightInfo& highlight_info =
        page_objects.highlights[i];
    EXPECT_EQ(highlight_info.index_in_page,
              kExpectedHighlightInfo[i].index_in_page);
    EXPECT_EQ(kExpectedHighlightInfo[i].bounds, highlight_info.bounds);
    EXPECT_EQ(highlight_info.text_range.index,
              kExpectedHighlightInfo[i].text_range.index);
    EXPECT_EQ(highlight_info.text_range.count,
              kExpectedHighlightInfo[i].text_range.count);
    EXPECT_EQ(highlight_info.color, kExpectedHighlightInfo[i].color);
    EXPECT_EQ(highlight_info.note_text, kExpectedHighlightInfo[i].note_text);
  }
}

TEST_P(AccessibilityTest, SelectionActionHandling) {
  struct TestCase {
    Selection action;
    Selection expected_result;
  };

  static constexpr TestCase kTestCases[] = {
      {{{0, 0}, {0, 0}}, {{0, 0}, {0, 0}}},
      {{{0, 0}, {1, 5}}, {{0, 0}, {1, 5}}},
      // Selection action data with invalid char index.
      // GetSelection() should return the previous selection in this case.
      {{{0, 0}, {0, 50}}, {{0, 0}, {1, 5}}},
      // Selection action data for reverse selection where start selection
      // index is greater than end selection index. GetSelection() should
      // return the sanitized selection value where start selection index
      // is less than end selection index.
      {{{1, 10}, {0, 5}}, {{0, 5}, {1, 10}}},
      {{{0, 10}, {0, 4}}, {{0, 4}, {0, 10}}},
      // Selection action data with invalid page index.
      // GetSelection() should return the previous selection in this case.
      {{{0, 10}, {2, 4}}, {{0, 4}, {0, 10}}},
  };

  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  // `GetSelection()` should return empty when nothing is selected.
  EXPECT_FALSE(engine->GetSelection().has_value());

  for (const auto& test_case : kTestCases) {
    AccessibilityActionData action_data;
    action_data.action = AccessibilityAction::kSetSelection;
    const Selection& sel_action = test_case.action;
    action_data.selection_start_index = sel_action.start;
    action_data.selection_end_index = sel_action.end;
    action_data.target_rect = {{0, 0}, {0, 0}};

    engine->HandleAccessibilityAction(action_data);
    std::optional<Selection> actual_selection = engine->GetSelection();
    ASSERT_TRUE(actual_selection.has_value());
    const Selection& expected_selection = test_case.expected_result;
    EXPECT_EQ(actual_selection->start.page_index,
              expected_selection.start.page_index);
    EXPECT_EQ(actual_selection->start.char_index,
              expected_selection.start.char_index);
    EXPECT_EQ(actual_selection->end.page_index,
              expected_selection.end.page_index);
    EXPECT_EQ(actual_selection->end.char_index,
              expected_selection.end.char_index);
  }
}

// Tests that a selection can end just past the last character of a page, e.g.
// to select a page's last paragraph, since the end index is exclusive.
TEST_P(AccessibilityTest, SetSelectionToEndOfPage) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  const int char_count = GetPDFiumPage(*engine, 0).GetCharCount();
  ASSERT_GT(char_count, 5);
  const uint32_t end_of_page = static_cast<uint32_t>(char_count);

  AccessibilityActionData action_data;
  action_data.action = AccessibilityAction::kSetSelection;
  action_data.selection_start_index = {0, 5};
  action_data.selection_end_index = {0, end_of_page};
  action_data.target_rect = gfx::Rect();
  engine->HandleAccessibilityAction(action_data);

  std::optional<Selection> selection = engine->GetSelection();
  ASSERT_TRUE(selection.has_value());
  EXPECT_EQ(0u, selection->start.page_index);
  EXPECT_EQ(5u, selection->start.char_index);
  EXPECT_EQ(0u, selection->end.page_index);
  EXPECT_EQ(end_of_page, selection->end.char_index);

  // An index past the end of the page is still rejected, keeping the previous
  // selection.
  action_data.selection_start_index = {0, 0};
  action_data.selection_end_index = {0, end_of_page + 1};
  engine->HandleAccessibilityAction(action_data);

  selection = engine->GetSelection();
  ASSERT_TRUE(selection.has_value());
  EXPECT_EQ(5u, selection->start.char_index);
  EXPECT_EQ(end_of_page, selection->end.char_index);
}

// Tests if PP_PDF_SET_SELECTION updates scroll offsets if the selection is not
// in the current visible rect.
TEST_P(AccessibilityTest, SetSelectionAndScroll) {
  struct TestCase {
    Selection action;
    Selection expected_result;
    bool expect_scroll;
  };

  static constexpr TestCase kTestCases[] = {
      {{{0, 15}, {0, 15}}, {{0, 15}, {0, 15}}, /*expect_scroll=*/false},
      {{{1, 15}, {1, 15}}, {{1, 15}, {1, 15}}, /*expect_scroll=*/true},
  };

  ScrollEnabledTestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({400, 400});

  int index = 0;
  for (const auto& test_case : kTestCases) {
    AccessibilityActionData action_data;
    action_data.action = AccessibilityAction::kSetSelection;
    const Selection& sel_action = test_case.action;
    action_data.selection_start_index = sel_action.start;
    action_data.selection_end_index = sel_action.end;

    PDFiumPage& page = GetPDFiumPage(*engine, sel_action.start.page_index);
    gfx::Rect char_bounds =
        gfx::ToEnclosingRect(page.GetCharBounds(sel_action.start.char_index));
    action_data.target_rect = {{char_bounds.x(), char_bounds.y() + 400 * index},
                               char_bounds.size()};

    engine->HandleAccessibilityAction(action_data);
    std::optional<Selection> actual_selection = engine->GetSelection();
    ASSERT_TRUE(actual_selection.has_value());
    const Selection& expected_selection = test_case.expected_result;
    EXPECT_EQ(actual_selection->start.page_index,
              expected_selection.start.page_index);
    EXPECT_EQ(actual_selection->start.char_index,
              expected_selection.start.char_index);
    EXPECT_EQ(actual_selection->end.page_index,
              expected_selection.end.page_index);
    EXPECT_EQ(actual_selection->end.char_index,
              expected_selection.end.char_index);
    const gfx::Vector2d expected_scroll_offset =
        test_case.expect_scroll ? action_data.target_rect.OffsetFromOrigin()
                                : gfx::Vector2d();
    if (test_case.expect_scroll && UsingTestFonts()) {
      EXPECT_EQ(gfx::Vector2d(27, 517), expected_scroll_offset);
    }
    EXPECT_EQ(expected_scroll_offset, client.GetScrollRequestDelta());
    index++;
  }
}

INSTANTIATE_TEST_SUITE_P(All, AccessibilityTest, testing::Bool());

}  // namespace chrome_pdf
