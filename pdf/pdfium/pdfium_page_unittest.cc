// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "pdf/pdfium/pdfium_page.h"

#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/files/file_path.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "pdf/accessibility_structs.h"
#include "pdf/buildflags.h"
#include "pdf/pdf_features.h"
#include "pdf/pdf_rect.h"
#include "pdf/pdfium/pdfium_api_wrappers.h"
#include "pdf/pdfium/pdfium_engine.h"
#include "pdf/pdfium/pdfium_test_base.h"
#include "pdf/test/test_client.h"
#include "pdf/test/test_helpers.h"
#include "pdf/ui/thumbnail.h"
#include "printing/units.h"
#include "services/screen_ai/buildflags/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/pdfium/public/fpdf_edit.h"
#include "third_party/pdfium/public/fpdf_formfill.h"
#include "third_party/pdfium/public/fpdf_transformpage.h"
#include "third_party/skia/include/core/SkAlphaType.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkColorType.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "third_party/skia/include/core/SkRefCnt.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size_f.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/geometry/test/geometry_util.h"
#include "ui/gfx/range/range.h"

#if BUILDFLAG(IS_WIN)
#include "base/win/windows_version.h"
#endif

namespace chrome_pdf {

namespace {

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
// The maximum image dimension which is processed without downsampling by OCR.
constexpr uint32_t kMaxImageDimensionForOcr = 2048;
#endif

constexpr uint32_t kMaxImageDimension = 4096;

void CompareTextRuns(const AccessibilityTextRunInfo& expected_text_run,
                     const AccessibilityTextRunInfo& actual_text_run) {
  EXPECT_EQ(expected_text_run.start_index, actual_text_run.start_index);
  EXPECT_EQ(expected_text_run.len, actual_text_run.len);
  // Native platform fonts have sub-point differences without rounding.
  EXPECT_RECTF_NEAR(expected_text_run.bounds, actual_text_run.bounds,
                    PDFiumTestBase::UsingTestFonts() ? 0.001f : 1.5f);
  EXPECT_EQ(expected_text_run.direction, actual_text_run.direction);

  const AccessibilityTextStyleInfo& expected_style = expected_text_run.style;
  const AccessibilityTextStyleInfo& actual_style = actual_text_run.style;

  EXPECT_EQ(expected_style.font_name, actual_style.font_name);
  EXPECT_EQ(expected_style.font_weight, actual_style.font_weight);
  EXPECT_EQ(expected_style.render_mode, actual_style.render_mode);
  EXPECT_FLOAT_EQ(expected_style.font_size, actual_style.font_size);
  EXPECT_EQ(expected_style.fill_color, actual_style.fill_color);
  EXPECT_EQ(expected_style.stroke_color, actual_style.stroke_color);
  EXPECT_EQ(expected_style.is_italic, actual_style.is_italic);
}

// Returns the page size for a `PDFiumPage`. The caller must make sure that
// `pdfium_page` is available.
gfx::SizeF GetPageSizeHelper(PDFiumPage& pdfium_page) {
  FPDF_PAGE page = pdfium_page.GetPage();
  return gfx::SizeF(FPDF_GetPageWidthF(page), FPDF_GetPageHeightF(page));
}

// Generates relative paths in thumbnail/1.0x when `device_pixel_ratio` = 1.0.
//
// The file names use the same format as PDFium pixel / corpus tests.
// e.g. On Windows with `expectation_file_prefix` = "foo", `page_index` = 0,
// and all combinations of `use_skia` and `use_platform_suffix`, the file names
// are:
//
// - foo_expected.pdf.0.png
// - foo_expected_win.pdf.0.png
// - foo_expected_skia.pdf.0.png
// - foo_expected_skia_win.pdf.0.png
base::FilePath GetThumbnailTestData(const std::string& expectation_file_prefix,
                                    size_t page_index,
                                    float device_pixel_ratio,
                                    bool use_skia,
                                    bool use_platform_suffix) {
  base::FilePath thumbnail_dir =
      base::FilePath(FILE_PATH_LITERAL("thumbnail"))
          .AppendASCII(base::StringPrintf("%.1fx", device_pixel_ratio));
  std::string file_name =
      base::StringPrintf("%s_expected%s.pdf", expectation_file_prefix.c_str(),
                         use_skia ? "_skia" : "");
  base::FilePath result = GetReferenceFilePath(thumbnail_dir.value(), file_name,
                                               use_platform_suffix);
  return result.AddExtensionASCII(base::StringPrintf(".%zu", page_index))
      .AddExtensionASCII(".png");
}

constexpr struct {
  size_t page_index;
  float device_pixel_ratio;
  gfx::Size expected_thumbnail_size;
} kGenerateThumbnailTestParams[] = {
    {0, 1, {108, 140}},  // ANSI Letter
    {1, 1, {108, 152}},  // ISO 216 A4
    {2, 1, {140, 140}},  // Square
    {3, 1, {540, 108}},  // Wide
    {4, 1, {108, 540}},  // Tall
    {5, 1, {1399, 46}},  // Super wide
    {6, 1, {46, 1399}},  // Super tall
    {0, 2, {216, 280}},  // ANSI Letter
    {1, 2, {214, 303}},  // ISO 216 A4
    {2, 2, {255, 255}},  // Square
    {3, 2, {571, 114}},  // Wide
    {4, 2, {114, 571}},  // Tall
    {5, 2, {1399, 46}},  // Super wide
    {6, 2, {46, 1399}},  // Super tall
};

// Expects `actual` to match `expected`, comparing points within 1 px.
void ExpectLineSegmentsNear(base::span<const AccessibilityLineSegment> expected,
                            base::span<const AccessibilityLineSegment> actual) {
  ASSERT_EQ(expected.size(), actual.size());
  for (size_t i = 0; i < expected.size(); ++i) {
    SCOPED_TRACE(testing::Message() << "at index " << i);
    EXPECT_NEAR(expected[i].start.x(), actual[i].start.x(), 1.0f);
    EXPECT_NEAR(expected[i].start.y(), actual[i].start.y(), 1.0f);
    EXPECT_NEAR(expected[i].end.x(), actual[i].end.x(), 1.0f);
    EXPECT_NEAR(expected[i].end.y(), actual[i].end.y(), 1.0f);
  }
}

// Adds a stroked zigzag path to `page`, made of a starting point and
// `line_count` lines, so it has `line_count + 1` segments.
void AddStrokedPath(FPDF_PAGE page, int line_count) {
  FPDF_PAGEOBJECT path = FPDFPageObj_CreateNewPath(0, 0);
  for (int i = 1; i <= line_count; ++i) {
    FPDFPath_LineTo(path, i % 2 == 0 ? 0 : 10, i);
  }
  FPDFPageObj_SetStrokeColor(path, 0, 0, 0, 255);
  FPDFPath_SetDrawMode(path, FPDF_FILLMODE_NONE, /*stroke=*/true);
  FPDFPage_InsertObject(page, path);
}

void ExpectQuadrantColors(const SkBitmap& bitmap,
                          SkColor tl,
                          SkColor tr,
                          SkColor bl,
                          SkColor br) {
  const int w = bitmap.width();
  const int h = bitmap.height();
  EXPECT_EQ(bitmap.getColor(w / 4, h / 4), tl);
  EXPECT_EQ(bitmap.getColor(3 * w / 4, h / 4), tr);
  EXPECT_EQ(bitmap.getColor(w / 4, 3 * h / 4), bl);
  EXPECT_EQ(bitmap.getColor(3 * w / 4, 3 * h / 4), br);
}

}  // namespace

TEST(PDFiumPageHelperTest, ScopedPageUnloadPreventer) {
  // Should not DCHECK in its dtor due to ScopedPageUnloadPreventer usage.
  PDFiumPage page1(/*engine=*/nullptr, 1u);
  PDFiumPage page2(/*engine=*/nullptr, 2u);
  PDFiumPage::ScopedPageUnloadPreventer prevent_unload1(&page1);
  PDFiumPage::ScopedPageUnloadPreventer prevent_unload2(&page2);
  PDFiumPage::ScopedPageUnloadPreventer prevent_unload3(prevent_unload2);
  PDFiumPage::ScopedPageUnloadPreventer prevent_unload4(&page2);
  prevent_unload2 = prevent_unload1;
  prevent_unload1 = prevent_unload2;
  prevent_unload1 = prevent_unload4;
  prevent_unload4 = prevent_unload1;
  prevent_unload3 = prevent_unload4;
}

TEST(PDFiumPageHelperTest, ScopedPageUnloadPreventerBlocksUnload) {
  PDFiumPage page(/*engine=*/nullptr, 1u);
  {
    PDFiumPage::ScopedPageUnloadPreventer prevent_unload(&page);
    EXPECT_FALSE(page.Unload());
  }
  EXPECT_TRUE(page.Unload());
}

TEST(PDFiumPageHelperTest, ScopedTextPageUnloadPreventerBlocksUnload) {
  PDFiumPage page(/*engine=*/nullptr, 1u);
  {
    PDFiumPage::ScopedTextPageUnloadPreventer prevent_unload(&page);
    EXPECT_FALSE(page.Unload());
  }
  EXPECT_TRUE(page.Unload());
}

using PDFiumPageTest = PDFiumTestBase;

TEST_P(PDFiumPageTest, Constructor) {
  PDFiumPage page(/*engine=*/nullptr, 2u);
  EXPECT_EQ(page.index(), 2u);
  EXPECT_TRUE(page.rect().IsEmpty());
  EXPECT_FALSE(page.available());
}

TEST_P(PDFiumPageTest, NonTextPage) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("rectangles.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  PDFiumPage page(engine.get(), 0);
  EXPECT_FALSE(page.available());
  EXPECT_FALSE(page.GetTextPage());
  EXPECT_EQ(page.GetCharCount(), 0);

  page.MarkAvailable();
  EXPECT_TRUE(page.available());
  EXPECT_TRUE(page.GetTextPage());
  EXPECT_EQ(page.GetCharCount(), 0);
}

TEST_P(PDFiumPageTest, BadPage) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("bad_page.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  PDFiumPage page(engine.get(), 0);
  EXPECT_FALSE(page.available());
  EXPECT_FALSE(page.GetTextPage());
  EXPECT_EQ(page.GetCharCount(), 0);

  page.MarkAvailable();
  EXPECT_TRUE(page.available());
  EXPECT_FALSE(page.GetTextPage());
  EXPECT_EQ(page.GetCharCount(), -1);
}

TEST_P(PDFiumPageTest, IsCharInPageBounds) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world_cropped.pdf"));
  ASSERT_TRUE(engine);

  PDFiumPage page(engine.get(), 0);
  EXPECT_FALSE(page.available());
  EXPECT_EQ(page.GetCharCount(), 0);

  page.MarkAvailable();
  EXPECT_TRUE(page.available());
  EXPECT_EQ(page.GetCharCount(), 30);

  const gfx::RectF page_bounds = page.GetCroppedRect();
  EXPECT_RECTF_NEAR(page_bounds, gfx::RectF(180.0f, 120.0f), 0.001f);

  EXPECT_EQ(page.GetCharUnicode(0), static_cast<uint32_t>('H'));
  EXPECT_FALSE(page.IsCharInPageBounds(0, page_bounds));
  EXPECT_EQ(page.GetCharUnicode(12), static_cast<uint32_t>('!'));
  EXPECT_TRUE(page.IsCharInPageBounds(12, page_bounds));
  EXPECT_EQ(page.GetCharUnicode(13), static_cast<uint32_t>('\r'));
  EXPECT_TRUE(page.IsCharInPageBounds(13, page_bounds));
  EXPECT_EQ(page.GetCharUnicode(14), static_cast<uint32_t>('\n'));
  EXPECT_TRUE(page.IsCharInPageBounds(14, page_bounds));
  EXPECT_EQ(page.GetCharUnicode(15), static_cast<uint32_t>('G'));
  EXPECT_FALSE(page.IsCharInPageBounds(15, page_bounds));
  EXPECT_EQ(page.GetCharUnicode(29), static_cast<uint32_t>('!'));
  EXPECT_FALSE(page.IsCharInPageBounds(29, page_bounds));
}

TEST_P(PDFiumPageTest, GetBoundingBoxRotatedMultipage) {
  // Check getting bounding box for multiple rotated pages.
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("rotated_multi_page.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(4, engine->GetNumberOfPages());

  // Rotation 0 degrees clockwise.
  {
    PDFiumPage& page = GetPDFiumPage(*engine, 0);
    const gfx::RectF bounding_box = page.GetBoundingBox();
    EXPECT_FLOAT_EQ(0.0f, bounding_box.x());
    EXPECT_FLOAT_EQ(266.66669f, bounding_box.y());
    EXPECT_FLOAT_EQ(133.33334f, bounding_box.width());
    EXPECT_FLOAT_EQ(400.0f, bounding_box.height());
  }

  // Rotation 90 degrees clockwise.
  {
    PDFiumPage& page = GetPDFiumPage(*engine, 1);
    const gfx::RectF bounding_box = page.GetBoundingBox();
    EXPECT_FLOAT_EQ(266.66669f, bounding_box.x());
    EXPECT_FLOAT_EQ(666.66669f, bounding_box.y());
    EXPECT_FLOAT_EQ(400.0f, bounding_box.width());
    EXPECT_FLOAT_EQ(133.33334f, bounding_box.height());
  }
  // Rotation 180 degrees clockwise.
  {
    PDFiumPage& page = GetPDFiumPage(*engine, 2);
    const gfx::RectF bounding_box = page.GetBoundingBox();
    EXPECT_FLOAT_EQ(666.66669f, bounding_box.x());
    EXPECT_FLOAT_EQ(933.33337f, bounding_box.y());
    EXPECT_FLOAT_EQ(133.33334f, bounding_box.width());
    EXPECT_FLOAT_EQ(400.0f, bounding_box.height());
  }
  // Rotation 270 degrees clockwise.
  {
    PDFiumPage& page = GetPDFiumPage(*engine, 3);
    const gfx::RectF bounding_box = page.GetBoundingBox();
    EXPECT_FLOAT_EQ(933.33337f, bounding_box.x());
    EXPECT_FLOAT_EQ(0.0f, bounding_box.y());
    EXPECT_FLOAT_EQ(400.0f, bounding_box.width());
    EXPECT_FLOAT_EQ(133.33334f, bounding_box.height());
  }
}

TEST_P(PDFiumPageTest, GetBoundingBoxAnnotations) {
  // Check getting the bounding box for annotations.
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("annots.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  const gfx::RectF bounding_box = page.GetBoundingBox();
  EXPECT_FLOAT_EQ(92.0f, bounding_box.x());
  EXPECT_FLOAT_EQ(450.66669, bounding_box.y());
  EXPECT_FLOAT_EQ(201.33334f, bounding_box.width());
  EXPECT_FLOAT_EQ(469.33334f, bounding_box.height());
}

TEST_P(PDFiumPageTest, GetBoundingBoxBlankPage) {
  // Check getting the bounding box for a blank page. The bounding box should be
  // the crop box scaled to page pixels.
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  // The crop box is 200x200 in points.
  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  const gfx::RectF bounding_box = page.GetBoundingBox();
  EXPECT_FLOAT_EQ(0.0f, bounding_box.x());
  EXPECT_FLOAT_EQ(0.0f, bounding_box.y());
  EXPECT_FLOAT_EQ(266.66669f, bounding_box.width());
  EXPECT_FLOAT_EQ(266.66669f, bounding_box.height());
}

TEST_P(PDFiumPageTest, GetBoundingBoxCropped) {
  // Check getting the bounding box for a page with a crop box different than
  // the media box.
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("landscape_rectangles.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  const gfx::RectF bounding_box = page.GetBoundingBox();
  EXPECT_FLOAT_EQ(0.0f, bounding_box.x());
  EXPECT_FLOAT_EQ(0.0f, bounding_box.y());
  EXPECT_FLOAT_EQ(800.0f, bounding_box.width());
  EXPECT_FLOAT_EQ(533.33337f, bounding_box.height());
}

TEST_P(PDFiumPageTest, GetBoundingBoxRotatedMultipageCropped) {
  // Check getting the bounding box for a multiple rotated pages with a crop
  // box.
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("rotated_multi_page_cropped.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(4, engine->GetNumberOfPages());

  // Rotation 0 degrees clockwise.
  {
    PDFiumPage& page = GetPDFiumPage(*engine, 0);
    const gfx::RectF bounding_box = page.GetBoundingBox();
    EXPECT_FLOAT_EQ(0.0f, bounding_box.x());
    EXPECT_FLOAT_EQ(133.33334f, bounding_box.y());
    EXPECT_FLOAT_EQ(66.666672f, bounding_box.width());
    EXPECT_FLOAT_EQ(400.0f, bounding_box.height());
  }

  // Rotation 90 degrees clockwise.
  {
    PDFiumPage& page = GetPDFiumPage(*engine, 1);
    const gfx::RectF bounding_box = page.GetBoundingBox();
    EXPECT_FLOAT_EQ(133.33334f, bounding_box.x());
    EXPECT_FLOAT_EQ(400.0f, bounding_box.y());
    EXPECT_FLOAT_EQ(400.0f, bounding_box.width());
    EXPECT_FLOAT_EQ(66.666672f, bounding_box.height());
  }
  // Rotation 180 degrees clockwise.
  {
    PDFiumPage& page = GetPDFiumPage(*engine, 2);
    const gfx::RectF bounding_box = page.GetBoundingBox();
    EXPECT_FLOAT_EQ(400.0f, bounding_box.x());
    EXPECT_FLOAT_EQ(133.33334f, bounding_box.y());
    EXPECT_FLOAT_EQ(66.666672f, bounding_box.width());
    EXPECT_FLOAT_EQ(400.0f, bounding_box.height());
  }
  // Rotation 270 degrees clockwise.
  {
    PDFiumPage& page = GetPDFiumPage(*engine, 3);
    const gfx::RectF bounding_box = page.GetBoundingBox();
    EXPECT_FLOAT_EQ(133.33334f, bounding_box.x());
    EXPECT_FLOAT_EQ(0.0f, bounding_box.y());
    EXPECT_FLOAT_EQ(400.0f, bounding_box.width());
    EXPECT_FLOAT_EQ(66.666672f, bounding_box.height());
  }
}

INSTANTIATE_TEST_SUITE_P(All, PDFiumPageTest, testing::Bool());

class PDFiumPageLinkTest : public PDFiumTestBase {
 public:
  PDFiumPageLinkTest() = default;
  PDFiumPageLinkTest(const PDFiumPageLinkTest&) = delete;
  PDFiumPageLinkTest& operator=(const PDFiumPageLinkTest&) = delete;
  ~PDFiumPageLinkTest() override = default;

  const std::vector<PDFiumPage::Link>& GetLinks(PDFiumEngine& engine,
                                                int page_index) {
    PDFiumPage& page = GetPDFiumPage(engine, page_index);
    page.CalculateLinks();
    return page.links_;
  }
};

TEST_P(PDFiumPageLinkTest, LinkGeneration) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("weblinks.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  bool using_test_fonts = UsingTestFonts();

  const std::vector<PDFiumPage::Link>& links = GetLinks(*engine, 0);
  ASSERT_EQ(3u, links.size());

  const PDFiumPage::Link& link = links[0];
  EXPECT_EQ("http://yahoo.com", link.target.url);
  EXPECT_EQ(7, link.start_char_index);
  EXPECT_EQ(16, link.char_count);
  ASSERT_EQ(1u, link.bounding_rects.size());
  if (using_test_fonts) {
    EXPECT_EQ(gfx::Rect(75, 192, 110, 15), link.bounding_rects[0]);
  } else {
    EXPECT_EQ(gfx::Rect(75, 191, 110, 16), link.bounding_rects[0]);
  }

  const PDFiumPage::Link& second_link = links[1];
  EXPECT_EQ("http://bing.com", second_link.target.url);
  EXPECT_EQ(52, second_link.start_char_index);
  EXPECT_EQ(15, second_link.char_count);
  ASSERT_EQ(1u, second_link.bounding_rects.size());
  if (using_test_fonts) {
    EXPECT_EQ(gfx::Rect(131, 120, 138, 22), second_link.bounding_rects[0]);
  } else {
    EXPECT_EQ(gfx::Rect(131, 121, 138, 20), second_link.bounding_rects[0]);
  }

  const PDFiumPage::Link& third_link = links[2];
  EXPECT_EQ("http://google.com", third_link.target.url);
  EXPECT_EQ(92, third_link.start_char_index);
  EXPECT_EQ(17, third_link.char_count);
  ASSERT_EQ(1u, third_link.bounding_rects.size());
  EXPECT_EQ(gfx::Rect(82, 67, 161, 21), third_link.bounding_rects[0]);
}

TEST_P(PDFiumPageLinkTest, AnnotLinkGeneration) {
  struct ExpectedLink {
    int32_t start_char_index;
    int32_t char_count;
    std::vector<gfx::Rect> bounding_rects;
    std::string url;
    int page;
    float y_in_pixels;
  };
  static auto expected_links = std::to_array<ExpectedLink>({
      {144, 38, {{99, 436, 236, 13}}, "https://pdfium.googlesource.com/pdfium"},
      {27, 38, {{112, 215, 617, 28}}, "", 1, 89.333336},
      {65, 27, {{93, 334, 174, 21}}, "https://www.adobe.com"},
      {253,
       18,
       {{242, 455, 1, 18}, {242, 472, 1, 15}},
       "https://cs.chromium.org"},
      {-1, 0, {{58, 926, 28, 27}}, "https://www.google.com"},
  });
  if (UsingTestFonts()) {
    expected_links[0].bounding_rects[0] = {99, 436, 236, 14};
  }
  static constexpr size_t kExpectedLinkCount = std::size(expected_links);

  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("link_annots.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());

  const std::vector<PDFiumPage::Link>& links = GetLinks(*engine, 0);
  ASSERT_EQ(kExpectedLinkCount, links.size());

  for (size_t i = 0; i < kExpectedLinkCount; ++i) {
    const PDFiumPage::Link& actual_current_link = links[i];
    const ExpectedLink& expected_current_link = expected_links[i];
    EXPECT_EQ(expected_current_link.start_char_index,
              actual_current_link.start_char_index);
    EXPECT_EQ(expected_current_link.char_count, actual_current_link.char_count);
    size_t bounds_size = actual_current_link.bounding_rects.size();
    ASSERT_EQ(expected_current_link.bounding_rects.size(), bounds_size);
    for (size_t bounds_index = 0; bounds_index < bounds_size; ++bounds_index) {
      EXPECT_EQ(expected_current_link.bounding_rects[bounds_index],
                actual_current_link.bounding_rects[bounds_index]);
    }
    EXPECT_EQ(expected_current_link.url, actual_current_link.target.url);
    if (actual_current_link.target.url.empty()) {
      EXPECT_EQ(expected_current_link.page, actual_current_link.target.page);
      ASSERT_TRUE(actual_current_link.target.y_in_pixels.has_value());
      EXPECT_FLOAT_EQ(expected_current_link.y_in_pixels,
                      actual_current_link.target.y_in_pixels.value());
    }
  }
}

TEST_P(PDFiumPageLinkTest, GetLinkTarget) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("in_doc_link_with_various_page_sizes.pdf"));
  ASSERT_EQ(3, engine->GetNumberOfPages());

  const std::vector<PDFiumPage::Link>& links = GetLinks(*engine, 0);
  ASSERT_EQ(1u, links.size());

  // Get the destination link that exists in the first page.
  PDFiumPage& first_page = GetPDFiumPage(*engine, 0);
  FPDF_LINK link = FPDFLink_GetLinkAtPoint(first_page.GetPage(), 70, 740);
  ASSERT_TRUE(link);
  FPDF_DEST dest_link = FPDFLink_GetDest(engine->doc(), link);
  ASSERT_TRUE(dest_link);

  PDFiumPage::LinkTarget target;
  PDFiumPage::Area area = first_page.GetLinkTarget(link, &target);

  EXPECT_EQ(PDFiumPage::Area::DOCLINK_AREA, area);
  EXPECT_TRUE(target.url.empty());
  ASSERT_EQ(1, target.page);

  // Make sure the target page's size is different from the first page's. This
  // guarantees that the screen coordinates are calculated based on the target
  // page's dimension.
  PDFiumPage& target_page = GetPDFiumPage(*engine, target.page);
  ASSERT_TRUE(target_page.available());
  ASSERT_TRUE(first_page.available());
  EXPECT_NE(GetPageSizeHelper(first_page), GetPageSizeHelper(target_page));

  ASSERT_TRUE(target.x_in_pixels.has_value());
  ASSERT_TRUE(target.y_in_pixels.has_value());
  EXPECT_FLOAT_EQ(74.666664f, target.x_in_pixels.value());
  EXPECT_FLOAT_EQ(120.f, target.y_in_pixels.value());
  EXPECT_FALSE(target.zoom.has_value());
}

// Regression test for crbug.com/1396248
TEST_P(PDFiumPageLinkTest, GetUTF8LinkTarget) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("uri_action_utf8.pdf"));
  ASSERT_EQ(1, engine->GetNumberOfPages());

  const std::vector<PDFiumPage::Link>& links = GetLinks(*engine, 0);
  ASSERT_EQ(1u, links.size());

  // Get the only link in the document.
  PDFiumPage& first_page = GetPDFiumPage(*engine, 0);
  FPDF_LINK link = FPDFLink_GetLinkAtPoint(first_page.GetPage(), 100, 100);
  ASSERT_TRUE(link);
  FPDF_DEST dest_link = FPDFLink_GetDest(engine->doc(), link);
  EXPECT_FALSE(dest_link);

  PDFiumPage::LinkTarget target;
  PDFiumPage::Area area = first_page.GetLinkTarget(link, &target);

  EXPECT_EQ(PDFiumPage::Area::WEBLINK_AREA, area);
  EXPECT_EQ("https://site.test/hello_你好.html", target.url);
  EXPECT_EQ(-1, target.page);

  EXPECT_FALSE(target.x_in_pixels.has_value());
  EXPECT_FALSE(target.y_in_pixels.has_value());
  EXPECT_FALSE(target.zoom.has_value());
}

INSTANTIATE_TEST_SUITE_P(All, PDFiumPageLinkTest, testing::Bool());

// PDFiumTestBase's parameter selects the renderer, which makes no difference
// to link generation. Reuse it to toggle
// kPdfAccessibilityHeuristicEnhancements instead.
class PDFiumPageHeuristicEnhancementsTest : public PDFiumTestBase {
 public:
  PDFiumPageHeuristicEnhancementsTest() {
    scoped_feature_list_.InitWithFeatureState(
        ::features::kPdfAccessibilityHeuristicEnhancements,
        HeuristicEnhancementsEnabled());
  }

 protected:
  bool HeuristicEnhancementsEnabled() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Some PDFs both print a URL as visible text and wrap that text in a /Link
// annotation. PDFium's text scanner and its annotation pass then each produce
// a link for the same span, so the URL would show up twice.
TEST_P(PDFiumPageHeuristicEnhancementsTest, AnnotLinkReplacesDuplicateWebLink) {
  // `weblink_with_annot.pdf` prints one URL per line:
  //   http://example.com/a  covered by an annotation with the same URI
  //   http://example.com/b  not covered by any annotation
  //   http://example.com/c  covered by an annotation with a different URI
  //   http://example.com    covered by an annotation with URI
  //                         "http://example.com/", which is the same URL
  //                         spelled differently
  // Only the first and last lines are genuine duplicates.
  TestClient client(/*use_skia_renderer=*/false);
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("weblink_with_annot.pdf"));
  ASSERT_TRUE(engine);

  // The web links on the second and third lines always survive: no annotation
  // covers the second, and the annotation covering the third points somewhere
  // else, so the two are not interchangeable.
  std::vector<std::string> expected_urls = {
      "http://example.com/a", "http://example.com/b", "http://example.com/c",
      "http://example.com/", "http://other.test/"};
  if (!HeuristicEnhancementsEnabled()) {
    // Without deduplication, each pass reports the duplicated links.
    expected_urls.push_back("http://example.com/a");
    expected_urls.push_back("http://example.com");
  }

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  page.CalculateLinks();
  const std::vector<std::string> actual_urls = base::ToVector(
      page.links_,
      [](const PDFiumPage::Link& link) { return link.target.url; });
  EXPECT_THAT(actual_urls, testing::UnorderedElementsAreArray(expected_urls));
}

TEST_P(PDFiumPageHeuristicEnhancementsTest, GetGraphicInfo) {
  TestClient client(/*use_skia_renderer=*/false);
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("graphic_with_text.pdf"));
  ASSERT_TRUE(engine);

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  std::vector<AccessibilityFormGraphicInfo> graphics =
      page.GetFormGraphicInfo();
  if (!HeuristicEnhancementsEnabled()) {
    EXPECT_TRUE(graphics.empty());
    return;
  }

  // Only /Fm1 (combining a nested path form and visible text) is returned;
  // /Fm2 (text-only) and /Fm3 (invisible text) are excluded.
  ASSERT_EQ(1u, graphics.size());
  EXPECT_EQ(1u, graphics[0].text_range.index);
  EXPECT_EQ(1u, graphics[0].text_range.count);
  EXPECT_EQ(gfx::RectF(70.0f, 188.0f, 164.0f, 84.0f), graphics[0].bounds);

  std::vector<AccessibilityTextRunInfo> text_runs = page.GetTextRunInfo();
  ASSERT_GE(text_runs.size(), 2u);
  EXPECT_EQ(0u, text_runs[0].start_index);
  EXPECT_EQ(16u, text_runs[0].len);
  EXPECT_EQ(16u, text_runs[1].start_index);
  EXPECT_EQ(16u, text_runs[1].len);
}

// Malformed PDFs can nest Form XObjects arbitrarily deep or have them invoke
// themselves. Neither should hang or crash graphic detection.
TEST_P(PDFiumPageHeuristicEnhancementsTest, GetGraphicInfoWithRecursiveForms) {
  TestClient client(/*use_skia_renderer=*/false);
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("graphic_with_recursive_forms.pdf"));
  ASSERT_TRUE(engine);

  EXPECT_EQ(
      u"Before graphic\r\nToo deep graphic\r\nDeep graphic\r\nAfter graphic",
      engine->GetPageText(/*page_index=*/0));

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  std::vector<AccessibilityFormGraphicInfo> graphics =
      page.GetFormGraphicInfo();
  if (!HeuristicEnhancementsEnabled()) {
    EXPECT_TRUE(graphics.empty());
    return;
  }

  // /FmDeep and /FmTooDeep both have visible text and reach the same path
  // through a chain of nested forms, 31 and 32 levels down respectively. Only
  // the former is within the maximum form depth. /FmLoop (self-referencing)
  // has no text.
  ASSERT_EQ(1u, graphics.size());
  EXPECT_EQ(2u, graphics[0].text_range.index);
  EXPECT_EQ(1u, graphics[0].text_range.count);
  EXPECT_EQ(gfx::RectF(70.0f, 321.0f, 164.0f, 84.0f), graphics[0].bounds);
}

TEST_P(PDFiumPageHeuristicEnhancementsTest, GetLineSegmentInfo) {
  TestClient client(/*use_skia_renderer=*/false);
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("table_lines.pdf"));
  ASSERT_TRUE(engine);

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  std::vector<AccessibilityLineSegment> line_segments =
      page.GetLineSegmentInfo();
  if (!HeuristicEnhancementsEnabled()) {
    EXPECT_TRUE(line_segments.empty());
    return;
  }

  // Converts PDF coordinates on the 400x400 pt page to pixels.
  auto to_pixel = [](float x, float y) {
    return gfx::PointF(x * 4.0f / 3.0f, (400.0f - y) * 4.0f / 3.0f);
  };

  // Segments appear in path order. The curve, the filled-only rectangle, and
  // the zero-length line are skipped.
  const auto kExpectedSegments = std::to_array<AccessibilityLineSegment>({
      // 3x3 grid.
      {to_pixel(50, 300), to_pixel(350, 300)},
      {to_pixel(50, 280), to_pixel(350, 280)},
      {to_pixel(50, 260), to_pixel(350, 260)},
      {to_pixel(50, 240), to_pixel(350, 240)},
      {to_pixel(50, 240), to_pixel(50, 300)},
      {to_pixel(150, 240), to_pixel(150, 300)},
      {to_pixel(250, 240), to_pixel(250, 300)},
      {to_pixel(350, 240), to_pixel(350, 300)},
      // Touching segments.
      {to_pixel(50, 200), to_pixel(200, 200)},
      {to_pixel(200, 200), to_pixel(350, 200)},
      // Stroked rectangle.
      {to_pixel(50, 120), to_pixel(350, 120)},
      {to_pixel(350, 120), to_pixel(350, 160)},
      {to_pixel(350, 160), to_pixel(50, 160)},
      {to_pixel(50, 160), to_pixel(50, 120)},
      // Transformed line.
      {to_pixel(50, 70), to_pixel(150, 70)},
      // Closed subpath starting with a curve.
      {to_pixel(360, 30), to_pixel(360, 10)},
      {to_pixel(360, 10), to_pixel(300, 10)},
      // Diagonal line.
      {to_pixel(50, 50), to_pixel(150, 90)},
      // Short line.
      {to_pixel(300, 50), to_pixel(305, 50)},
  });

  ExpectLineSegmentsNear(kExpectedSegments, line_segments);
}

TEST_P(PDFiumPageHeuristicEnhancementsTest, GetLineSegmentInfoCached) {
  TestClient client(/*use_skia_renderer=*/false);
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("table_lines.pdf"));
  ASSERT_TRUE(engine);

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  EXPECT_EQ(page.GetLineSegmentInfo(), page.GetLineSegmentInfo());
}

TEST_P(PDFiumPageHeuristicEnhancementsTest, GetLineSegmentInfoNoPaths) {
  TestClient client(/*use_skia_renderer=*/false);
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  EXPECT_TRUE(page.GetLineSegmentInfo().empty());
}

TEST_P(PDFiumPageHeuristicEnhancementsTest, GetFilledRectInfo) {
  TestClient client(/*use_skia_renderer=*/false);
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("thin_filled_rules.pdf"));
  ASSERT_TRUE(engine);

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  std::vector<gfx::RectF> filled_rects = page.GetFilledRectInfo();
  if (!HeuristicEnhancementsEnabled()) {
    EXPECT_TRUE(filled_rects.empty());
    return;
  }

  // Converts a rectangle on the 400x400 pt page to pixels.
  auto to_pixel = [](const PdfRect& rect) {
    return gfx::ScaleRect(gfx::RectF(rect.left(), 400.0f - rect.top(),
                                     rect.width(), rect.height()),
                          1.0f / printing::kUnitConversionFactorPixelsToPoints);
  };

  // Rectangles appear in path order. The curved subpath and the ignored shapes
  // are skipped.
  const auto kExpectedRects = std::to_array<gfx::RectF>({
      // Simple horizontal rules.
      to_pixel({50, 300, 350, 300.8f}),
      to_pixel({50, 280, 350, 280.5f}),
      to_pixel({50, 240, 350, 240.8f}),
      // Two rules in one path.
      to_pixel({50, 200, 350, 200.5f}),
      to_pixel({50, 180, 350, 180.5f}),
      // Skia-style closed and unclosed rectangles.
      to_pixel({50, 169.25f, 350, 170}),
      to_pixel({50, 154.25f, 350, 155}),
      // Unclosed rectangle with its last point on the closing edge.
      to_pixel({50, 100, 140, 100.8f}),
      // Vertical rule.
      to_pixel({149.6f, 125, 150.4f, 150}),
      // Rectangles of other sizes.
      to_pixel({300, 60, 340, 80}),
      to_pixel({50, 60, 55, 60.5f}),
      to_pixel({50, 80, 150, 83.6f}),
      // Rectangle in a path with a curved subpath.
      to_pixel({50, 10, 350, 10.5f}),
  });

  // Thin heights lose float precision when subtracting large coordinates.
  constexpr float kTolerancePx = 0.001f;
  ASSERT_EQ(kExpectedRects.size(), filled_rects.size());
  for (size_t i = 0; i < kExpectedRects.size(); ++i) {
    SCOPED_TRACE(testing::Message() << "at index " << i);
    EXPECT_RECTF_NEAR(kExpectedRects[i], filled_rects[i], kTolerancePx);
  }
}

TEST_P(PDFiumPageHeuristicEnhancementsTest, GetFilledRectInfoNoPaths) {
  TestClient client(/*use_skia_renderer=*/false);
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  EXPECT_TRUE(page.GetFilledRectInfo().empty());
}

TEST_P(PDFiumPageHeuristicEnhancementsTest, SegmentLimitsNotExceeded) {
  TestClient client(/*use_skia_renderer=*/false);
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("table_lines.pdf"));
  ASSERT_TRUE(engine);

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  page.GetLineSegmentInfo();
  page.GetFilledRectInfo();
  const AccessibilitySegmentLimitsExceeded limits_exceeded =
      page.GetSegmentLimitsExceeded();
  EXPECT_FALSE(limits_exceeded.per_path);
  EXPECT_FALSE(limits_exceeded.per_page);
}

TEST_P(PDFiumPageHeuristicEnhancementsTest, ExceedsPerPathSegmentLimit) {
  TestClient client(/*use_skia_renderer=*/false);
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  // 2,001 segments, 1 more than the per-path limit.
  AddStrokedPath(page.GetPage(), /*line_count=*/2000);
  EXPECT_TRUE(page.GetLineSegmentInfo().empty());
  EXPECT_TRUE(page.GetFilledRectInfo().empty());
  const AccessibilitySegmentLimitsExceeded limits_exceeded =
      page.GetSegmentLimitsExceeded();
  EXPECT_EQ(HeuristicEnhancementsEnabled(), limits_exceeded.per_path);
  EXPECT_FALSE(limits_exceeded.per_page);
}

TEST_P(PDFiumPageHeuristicEnhancementsTest, ExceedsPerPageSegmentLimit) {
  TestClient client(/*use_skia_renderer=*/false);
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  // 6 paths of 2,000 segments each, which is within the per-path limit but
  // 12,000 in total, over the per-page limit.
  for (int i = 0; i < 6; ++i) {
    AddStrokedPath(page.GetPage(), /*line_count=*/1999);
  }
  page.GetLineSegmentInfo();
  page.GetFilledRectInfo();
  const AccessibilitySegmentLimitsExceeded limits_exceeded =
      page.GetSegmentLimitsExceeded();
  EXPECT_FALSE(limits_exceeded.per_path);
  EXPECT_EQ(HeuristicEnhancementsEnabled(), limits_exceeded.per_page);
}

INSTANTIATE_TEST_SUITE_P(All,
                         PDFiumPageHeuristicEnhancementsTest,
                         testing::Bool());

// PDFiumTestBase's parameter selects the renderer, which makes no difference
// here. Reuse it to toggle `kPdfExactPageToPixelTransform` instead.
class PDFiumPageExactTransformTest : public PDFiumTestBase {
 public:
  PDFiumPageExactTransformTest() {
    scoped_feature_list_.InitWithFeatureState(
        features::kPdfExactPageToPixelTransform, ExactTransformEnabled());
  }

 protected:
  bool ExactTransformEnabled() const { return GetParam(); }

  void ExpectFirstCharBounds(PDFiumPage& page,
                             const gfx::RectF& unrounded_bounds) {
    const gfx::RectF actual_bounds = page.GetCharBounds(0);
    if (!ExactTransformEnabled()) {
      // The first character doesn't sit on whole points, so rounding moves it.
      // This also checks that the test PDF exercises the rounding.
      EXPECT_NE(unrounded_bounds, actual_bounds);
      return;
    }

    EXPECT_RECTF_NEAR(unrounded_bounds, actual_bounds, 0.001f);
  }

  void CheckCharBounds(const base::FilePath::CharType* pdf_name,
                       const gfx::PointF& crop_top_left_in_points) {
    TestClient client(/*use_skia_renderer=*/false);
    std::unique_ptr<PDFiumEngine> engine = InitializeEngine(&client, pdf_name);
    ASSERT_TRUE(engine);

    PDFiumPage& page = GetPDFiumPage(*engine, 0);
    ASSERT_GT(page.GetCharCount(), 0);
    std::optional<PdfRect> char_box =
        GetTextCharBox(page.GetTextPage(), /*index=*/0);
    ASSERT_TRUE(char_box.has_value());
    char_box->Normalize();

    const gfx::RectF unrounded_bounds = gfx::ScaleRect(
        gfx::RectF(char_box->left() - crop_top_left_in_points.x(),
                   crop_top_left_in_points.y() - char_box->top(),
                   char_box->width(), char_box->height()),
        1.0f / printing::kUnitConversionFactorPixelsToPoints);

    ExpectFirstCharBounds(page, unrounded_bounds);
    std::optional<AccessibilityTextRunInfo> text_run = page.GetTextRunInfoAt(0);
    ASSERT_TRUE(text_run.has_value());
    EXPECT_FLOAT_EQ(page.GetCharBounds(0).x(), text_run->bounds.x());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_P(PDFiumPageExactTransformTest, GetCharBounds) {
  // `weblinks.pdf` has `/MediaBox [0 0 400 200]` and no `/CropBox`.
  CheckCharBounds(FILE_PATH_LITERAL("weblinks.pdf"),
                  /*crop_top_left_in_points=*/{0.0f, 200.0f});
}

TEST_P(PDFiumPageExactTransformTest, GetCharBoundsCropped) {
  // `hello_world_cropped.pdf` has `/CropBox [55 7 190 97]`.
  CheckCharBounds(FILE_PATH_LITERAL("hello_world_cropped.pdf"),
                  /*crop_top_left_in_points=*/{55.0f, 97.0f});
}

TEST_P(PDFiumPageExactTransformTest, GetCharBoundsRotated) {
  TestClient client(/*use_skia_renderer=*/false);
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("weblinks.pdf"));
  ASSERT_TRUE(engine);

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  FPDFPage_SetRotation(page.GetPage(), /*rotate=*/1);
  ASSERT_GT(page.GetCharCount(), 0);
  std::optional<PdfRect> char_box =
      GetTextCharBox(page.GetTextPage(), /*index=*/0);
  ASSERT_TRUE(char_box.has_value());
  char_box->Normalize();

  // Rotating `/MediaBox [0 0 400 200]` by 90 degrees clockwise maps PDF
  // `(left, bottom)` to `(bottom, left)` from the top-left of the rotated page.
  const gfx::RectF unrounded_bounds =
      gfx::ScaleRect(gfx::RectF(char_box->bottom(), char_box->left(),
                                char_box->height(), char_box->width()),
                     1.0f / printing::kUnitConversionFactorPixelsToPoints);

  ExpectFirstCharBounds(page, unrounded_bounds);
  std::optional<AccessibilityTextRunInfo> text_run = page.GetTextRunInfoAt(0);
  ASSERT_TRUE(text_run.has_value());
  EXPECT_FLOAT_EQ(page.GetCharBounds(0).y(), text_run->bounds.y());
}

TEST_P(PDFiumPageExactTransformTest, IsCharInPageBoundsNearCropEdge) {
  TestClient client(/*use_skia_renderer=*/false);
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world_cropped.pdf"));
  ASSERT_TRUE(engine);

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  ASSERT_GT(page.GetCharCount(), 0);
  std::optional<PdfRect> char_box =
      GetTextCharBox(page.GetTextPage(), /*index=*/0);
  ASSERT_TRUE(char_box.has_value());
  char_box->Normalize();

  // Moves the crop box's left edge to 0.4 points left of the first
  // character's right edge, keeping `/CropBox [55 7 190 97]`'s size. Rounding
  // to whole points moves the character's right edge onto the page's left
  // edge, so only the unrounded character overlaps the page.
  const float crop_left = char_box->right() - 0.4f;
  FPDFPage_SetCropBox(page.GetPage(), crop_left, /*bottom=*/7.0f,
                      /*right=*/crop_left + 135.0f, /*top=*/97.0f);

  EXPECT_EQ(ExactTransformEnabled(),
            page.IsCharInPageBounds(0, page.GetCroppedRect()));
}

INSTANTIATE_TEST_SUITE_P(All, PDFiumPageExactTransformTest, testing::Bool());

using PDFiumPageImageTest = PDFiumTestBase;

TEST_P(PDFiumPageImageTest, ImagesWithAltText) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("image_alt_text.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  page.PopulateImageAltText();
  ASSERT_EQ(3u, page.images_.size());
  EXPECT_EQ(gfx::Rect(380, 78, 67, 68), page.images_[0].bounding_rect);
  EXPECT_EQ("Image 1", page.images_[0].alt_text);
  EXPECT_EQ(gfx::Rect(380, 385, 27, 28), page.images_[1].bounding_rect);
  EXPECT_EQ("Image 2", page.images_[1].alt_text);
  EXPECT_EQ(gfx::Rect(380, 678, 1, 1), page.images_[2].bounding_rect);
  EXPECT_EQ("Image 3", page.images_[2].alt_text);
}

TEST_P(PDFiumPageImageTest, TextAndImagesWithAltText) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("text_with_image.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  page.PopulateImageAltText();
  ASSERT_EQ(3u, page.images_.size());
  EXPECT_EQ(gfx::Rect(380, 78, 67, 68), page.images_[0].bounding_rect);
  EXPECT_EQ("Image 1", page.images_[0].alt_text);
  EXPECT_EQ(gfx::Rect(380, 385, 27, 28), page.images_[1].bounding_rect);
  EXPECT_EQ("", page.images_[1].alt_text);
  EXPECT_EQ(gfx::Rect(380, 678, 1, 1), page.images_[2].bounding_rect);
  EXPECT_EQ("", page.images_[2].alt_text);
}

INSTANTIATE_TEST_SUITE_P(All, PDFiumPageImageTest, testing::Bool());

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
using PDFiumPageImageForOcrTest = PDFiumPageImageTest;

TEST_P(PDFiumPageImageForOcrTest, LowResolutionImage) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("text_with_image.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  page.PopulateImageAltText();
  ASSERT_EQ(3u, page.images_.size());

  ASSERT_FALSE(page.images_[0].alt_text.empty());
  SkBitmap image_bitmap = page.GetImageForOcr(page.images_[0].page_object_index,
                                              kMaxImageDimensionForOcr);
  EXPECT_FALSE(image_bitmap.drawsNothing());
  EXPECT_EQ(image_bitmap.width(), 50);
  EXPECT_EQ(image_bitmap.height(), 50);

  ASSERT_TRUE(page.images_[1].alt_text.empty());
  image_bitmap = page.GetImageForOcr(page.images_[1].page_object_index,
                                     kMaxImageDimensionForOcr);
  EXPECT_FALSE(image_bitmap.drawsNothing());
  // While the scaled image size is 20x20, `image_data` has the same size as
  // the image in the PDF file, which is 50x50, and is not scaled.
  EXPECT_EQ(image_bitmap.width(), 50);
  EXPECT_EQ(image_bitmap.height(), 50);
}

TEST_P(PDFiumPageImageForOcrTest, HighResolutionImage) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("big_image.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  page.PopulateImageAltText();
  ASSERT_EQ(1u, page.images_.size());

  SkBitmap image_bitmap = page.GetImageForOcr(page.images_[0].page_object_index,
                                              kMaxImageDimensionForOcr);
  EXPECT_FALSE(image_bitmap.drawsNothing());
  // While the original image is 5000x5000, the returned image is
  // `kMaxImageDimensionForOcr` x `kMaxImageDimensionForOcr` which is the
  // highest optimal size for OCR.
  EXPECT_EQ(image_bitmap.width(), static_cast<float>(kMaxImageDimensionForOcr));
  EXPECT_EQ(image_bitmap.height(),
            static_cast<float>(kMaxImageDimensionForOcr));
}

TEST_P(PDFiumPageImageForOcrTest, RotatedPage) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("rotated_page.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  page.PopulateImageAltText();
  ASSERT_EQ(1u, page.images_.size());

  SkBitmap image_bitmap = page.GetImageForOcr(page.images_[0].page_object_index,
                                              kMaxImageDimensionForOcr);

  // Page rotation does not affect the images that are sent to OCR.
  EXPECT_EQ(image_bitmap.width(), 100);
  EXPECT_EQ(image_bitmap.height(), 25);
}

TEST_P(PDFiumPageImageForOcrTest, NonImage) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("text_with_image.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  page.PopulateImageAltText();
  ASSERT_EQ(3u, page.images_.size());
  ASSERT_EQ(1, page.images_[0].page_object_index);

  // Existing non-image object.
  SkBitmap image_bitmap = page.GetImageForOcr(
      /*page_object_index=*/0, kMaxImageDimensionForOcr);
  EXPECT_TRUE(image_bitmap.drawsNothing());
  EXPECT_EQ(image_bitmap.width(), 0);
  EXPECT_EQ(image_bitmap.height(), 0);

  // Out of range.
  image_bitmap =
      page.GetImageForOcr(/*page_object_index=*/1000, kMaxImageDimensionForOcr);
  EXPECT_TRUE(image_bitmap.drawsNothing());
  EXPECT_EQ(image_bitmap.width(), 0);
  EXPECT_EQ(image_bitmap.height(), 0);
}

INSTANTIATE_TEST_SUITE_P(All, PDFiumPageImageForOcrTest, testing::Bool());
#endif  // BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)

using PDFiumPageImageBitmapTest = PDFiumPageImageTest;

TEST_P(PDFiumPageImageBitmapTest, NonUniformScaling) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("image_transforms.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(4, engine->GetNumberOfPages());

  // Object 0 on page 0 is a 50x200 raw image displayed wide (200x50 pts):
  // rendered preserves the 4:1 aspect ratio at native pixel density (800x200),
  // or 100x25 when capped to 100.
  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  SkBitmap rendered = page.GetImageBitmap(0, kMaxImageDimension);
  ASSERT_FALSE(rendered.drawsNothing());
  EXPECT_EQ(rendered.alphaType(), kUnpremul_SkAlphaType);
  ASSERT_EQ(rendered.width(), 800);
  ASSERT_EQ(rendered.height(), 200);
  ExpectQuadrantColors(rendered, SK_ColorRED, SK_ColorGREEN, SK_ColorBLUE,
                       SK_ColorYELLOW);

  // Verify the image's original matrix is restored after rendering.
  FS_MATRIX restored_matrix;
  ASSERT_TRUE(FPDFPageObj_GetMatrix(FPDFPage_GetObject(page.GetPage(), 0),
                                    &restored_matrix));
  EXPECT_FLOAT_EQ(restored_matrix.a, 200.0f);
  EXPECT_FLOAT_EQ(restored_matrix.b, 0.0f);
  EXPECT_FLOAT_EQ(restored_matrix.c, 0.0f);
  EXPECT_FLOAT_EQ(restored_matrix.d, 50.0f);
  EXPECT_FLOAT_EQ(restored_matrix.e, 10.0f);
  EXPECT_FLOAT_EQ(restored_matrix.f, 20.0f);

  SkBitmap capped = page.GetImageBitmap(0, /*max_image_dimension=*/100);
  EXPECT_EQ(capped.width(), 100);
  EXPECT_EQ(capped.height(), 25);

  EXPECT_TRUE(page.GetImageBitmap(0, /*max_image_dimension=*/0).drawsNothing());
}

TEST_P(PDFiumPageImageBitmapTest, MaxImageDimensionRounding) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("image_transforms.pdf"));
  ASSERT_TRUE(engine);

  // Object 1 on page 0 is 149x50. `149.0f * (100.0f / 149.0f)` rounds above
  // `100.0f` in float, so without the rounding guard PDFium's `ceil()` would
  // return width 101.
  SkBitmap capped =
      GetPDFiumPage(*engine, 0).GetImageBitmap(1, /*max_image_dimension=*/100);
  ASSERT_FALSE(capped.drawsNothing());
  EXPECT_EQ(capped.width(), 100);
  EXPECT_EQ(capped.height(), 34);
}

TEST_P(PDFiumPageImageBitmapTest, ClipPath) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("image_transforms.pdf"));
  ASSERT_TRUE(engine);

  // Object 2 on page 0 is a 2x2 image translated to (30, 40), stretched to
  // 200x50, and clipped to its right half [130, 230] x [40, 90].
  SkBitmap rendered =
      GetPDFiumPage(*engine, 0).GetImageBitmap(2, kMaxImageDimension);
  ASSERT_FALSE(rendered.drawsNothing());
  ASSERT_EQ(rendered.width(), 200);
  ASSERT_EQ(rendered.height(), 50);
  EXPECT_EQ(SkColorGetA(rendered.getColor(25, 25)), 0u);
  EXPECT_EQ(rendered.getColor(150, 12), SK_ColorGREEN);
  EXPECT_EQ(rendered.getColor(150, 37), SK_ColorYELLOW);
}

TEST_P(PDFiumPageImageBitmapTest, EmptyBounds) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("image_transforms.pdf"));
  ASSERT_TRUE(engine);

  // Object 3 on page 0 has an all-zero scale matrix and returns an empty
  // bitmap.
  EXPECT_TRUE(GetPDFiumPage(*engine, 0)
                  .GetImageBitmap(3, kMaxImageDimension)
                  .drawsNothing());
}

TEST_P(PDFiumPageImageBitmapTest, RotatedFlippedAndPageRotation) {
  struct RotationTestCase {
    const char* label;
    size_t page_index;
    int page_object_index;
    int width;
    int height;
    SkColor tl;
    SkColor tr;
    SkColor bl;
    SkColor br;
  };

  static constexpr std::array<RotationTestCase, 6> kTestCases = {{
      {"matrix 90 CW", 0, 4, 50, 100, SK_ColorBLUE, SK_ColorRED, SK_ColorYELLOW,
       SK_ColorGREEN},
      {"horizontal flip", 0, 5, 100, 50, SK_ColorGREEN, SK_ColorRED,
       SK_ColorYELLOW, SK_ColorBLUE},
      {"vertical flip", 0, 6, 100, 50, SK_ColorBLUE, SK_ColorYELLOW,
       SK_ColorRED, SK_ColorGREEN},
      {"page rotate 90", 1, 0, 50, 100, SK_ColorBLUE, SK_ColorRED,
       SK_ColorYELLOW, SK_ColorGREEN},
      {"page rotate 180", 2, 0, 100, 50, SK_ColorYELLOW, SK_ColorBLUE,
       SK_ColorGREEN, SK_ColorRED},
      {"page rotate 270", 3, 0, 50, 100, SK_ColorGREEN, SK_ColorYELLOW,
       SK_ColorRED, SK_ColorBLUE},
  }};

  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("image_transforms.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(4, engine->GetNumberOfPages());

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.label);
    PDFiumPage& page = GetPDFiumPage(*engine, test_case.page_index);
    SkBitmap rendered =
        page.GetImageBitmap(test_case.page_object_index, kMaxImageDimension);
    ASSERT_FALSE(rendered.drawsNothing());
    ASSERT_EQ(rendered.width(), test_case.width);
    ASSERT_EQ(rendered.height(), test_case.height);
    ExpectQuadrantColors(rendered, test_case.tl, test_case.tr, test_case.bl,
                         test_case.br);
  }
}

INSTANTIATE_TEST_SUITE_P(All, PDFiumPageImageBitmapTest, testing::Bool());

class PDFiumPageTextTest : public PDFiumTestBase {
 protected:
  std::optional<AccessibilityTextRunInfo> GetFirstPageTextRunInfoAt(
      const base::FilePath::CharType* pdf_name,
      int char_index) {
    TestClient client(/*use_skia_renderer=*/GetParam());
    std::unique_ptr<PDFiumEngine> engine = InitializeEngine(&client, pdf_name);
    if (!engine) {
      return std::nullopt;
    }
    PDFiumPage& page = GetPDFiumPage(*engine, 0);
    if (page.GetCharCount() <= 0) {
      return std::nullopt;
    }
    return page.GetTextRunInfoAt(char_index);
  }

  std::optional<AccessibilityTextRunInfo> GetFontMatrixPDFTextRunInfo(
      int char_index) {
    return GetFirstPageTextRunInfoAt(FILE_PATH_LITERAL("font_matrix.pdf"),
                                     char_index);
  }
};

TEST_P(PDFiumPageTextTest, TextRunBounds) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("leading_trailing_spaces_per_text_run.pdf"));
  ASSERT_TRUE(engine);

  constexpr int kFirstRunStartIndex = 0;
  constexpr int kFirstRunEndIndex = 20;
  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  std::optional<AccessibilityTextRunInfo> text_run_info_1 =
      page.GetTextRunInfoAt(kFirstRunStartIndex);
  ASSERT_TRUE(text_run_info_1.has_value());

  const auto& actual_text_run_1 = text_run_info_1.value();
  EXPECT_EQ(21u, actual_text_run_1.len);

  EXPECT_TRUE(
      base::IsUnicodeWhitespace(page.GetCharUnicode(kFirstRunStartIndex)));
  gfx::RectF text_run_bounds = actual_text_run_1.bounds;
  EXPECT_TRUE(
      text_run_bounds.Contains(page.GetCharBounds(kFirstRunStartIndex)));

  // Last non-space character should fall in the bounding box of the text run.
  // Text run looks like this:
  // " Hello, world! \r\n "<17 characters><first Tj>
  // " \r\n "<4 characters><second Tj>
  // " "<1 character><third Tj starting spaces>
  // Finally generated text run: " Hello, world! \r\n \r\n "
  constexpr int kFirstRunLastNonSpaceCharIndex = 13;
  EXPECT_FALSE(base::IsUnicodeWhitespace(
      page.GetCharUnicode(kFirstRunLastNonSpaceCharIndex)));
  EXPECT_TRUE(text_run_bounds.Contains(
      page.GetCharBounds(kFirstRunLastNonSpaceCharIndex)));

  EXPECT_TRUE(
      base::IsUnicodeWhitespace(page.GetCharUnicode(kFirstRunEndIndex)));
  gfx::RectF end_char_rect = page.GetCharBounds(kFirstRunEndIndex);
  EXPECT_FALSE(text_run_bounds.Contains(end_char_rect));
  // Equals to the length of the previous text run.
  constexpr int kSecondRunStartIndex = 21;
  constexpr int kSecondRunEndIndex = 36;
  // Test the properties of second text run.
  // Note: The leading spaces in second text run are accounted for in the end
  // of first text run. Hence we won't see a space leading the second text run.
  std::optional<AccessibilityTextRunInfo> text_run_info_2 =
      page.GetTextRunInfoAt(kSecondRunStartIndex);
  ASSERT_TRUE(text_run_info_2.has_value());

  const auto& actual_text_run_2 = text_run_info_2.value();
  EXPECT_EQ(16u, actual_text_run_2.len);

  EXPECT_FALSE(
      base::IsUnicodeWhitespace(page.GetCharUnicode(kSecondRunStartIndex)));
  text_run_bounds = actual_text_run_2.bounds;
  EXPECT_TRUE(
      text_run_bounds.Contains(page.GetCharBounds(kSecondRunStartIndex)));

  // Last non-space character should fall in the bounding box of the text run.
  // Text run looks like this:
  // "Goodbye, world! "<19 characters><first Tj>
  // Finally generated text run: "Goodbye, world! "
  constexpr int kSecondRunLastNonSpaceCharIndex = 35;
  EXPECT_FALSE(base::IsUnicodeWhitespace(
      page.GetCharUnicode(kSecondRunLastNonSpaceCharIndex)));
  EXPECT_TRUE(text_run_bounds.Contains(
      page.GetCharBounds(kSecondRunLastNonSpaceCharIndex)));

  EXPECT_TRUE(
      base::IsUnicodeWhitespace(page.GetCharUnicode(kSecondRunEndIndex)));
  EXPECT_FALSE(
      text_run_bounds.Contains(page.GetCharBounds(kSecondRunEndIndex)));
}

TEST_P(PDFiumPageTextTest, GetTextRunInfoAt) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("weblinks.pdf"));
  ASSERT_TRUE(engine);

  int current_char_index = 0;

  AccessibilityTextStyleInfo expected_style_1 = {
      "Times-Roman", 0,    AccessibilityTextRenderMode::kFill, 12, 0xff000000,
      0xff000000,    false};
  AccessibilityTextStyleInfo expected_style_2 = {
      "Helvetica", 0,    AccessibilityTextRenderMode::kFill, 16, 0xff000000,
      0xff000000,  false};
  // The links span from [7, 22], [52, 66] and [92, 108] with 16, 15 and 17
  // text run lengths respectively. There are text runs preceding and
  // succeeding them.
  auto expected_text_runs = std::to_array<AccessibilityTextRunInfo>({
      {/*start_index=*/0, /*len=*/7,
       gfx::RectF(26.666666f, 189.333333f, 38.666672f, 13.333344f),
       AccessibilityTextDirection::kLeftToRight, expected_style_1},
      {/*start_index=*/7, /*len=*/16,
       gfx::RectF(70.666664f, 189.333333f, 108.0f, 14.666672f),
       AccessibilityTextDirection::kLeftToRight, expected_style_1},
      {/*start_index=*/23, /*len=*/20,
       gfx::RectF(181.333333f, 189.333333f, 117.333333f, 14.666672f),
       AccessibilityTextDirection::kLeftToRight, expected_style_1},
      {/*start_index=*/43, /*len=*/9,
       gfx::RectF(28.0f, 117.33334f, 89.333328f, 20.0f),
       AccessibilityTextDirection::kLeftToRight, expected_style_2},
      {/*start_index=*/52, /*len=*/15,
       gfx::RectF(126.66666f, 117.33334f, 137.33334f, 20.0f),
       AccessibilityTextDirection::kLeftToRight, expected_style_2},
      {/*start_index=*/67, /*len=*/20,
       gfx::RectF(266.66666f, 118.66666f, 169.33334f, 18.666664f),
       AccessibilityTextDirection::kLeftToRight, expected_style_2},
      {/*start_index=*/87, /*len=*/5,
       gfx::RectF(28.0f, 65.333336f, 40.0f, 18.666664f),
       AccessibilityTextDirection::kLeftToRight, expected_style_2},
      {/*start_index=*/92, /*len=*/17,
       gfx::RectF(77.333336f, 64.0f, 160.0f, 20.0f),
       AccessibilityTextDirection::kLeftToRight, expected_style_2},
  });

  if (UsingTestFonts()) {
    expected_text_runs[0].bounds =
        gfx::RectF(26.9707f, 189.072f, 38.368f, 13.168f);
    expected_text_runs[1].bounds =
        gfx::RectF(70.3627f, 189.072f, 108.704f, 14.4f);
    expected_text_runs[2].bounds =
        gfx::RectF(181.195f, 189.072f, 117.12f, 14.4f);
    expected_text_runs[3].bounds =
        gfx::RectF(27.6907f, 117.611f, 89.6f, 20.2667f);
    expected_text_runs[4].bounds =
        gfx::RectF(126.485f, 117.611f, 137.173f, 20.3947f);
    expected_text_runs[5].bounds =
        gfx::RectF(266.944f, 118.016f, 169.771f, 19.9893f);
    expected_text_runs[6].bounds =
        gfx::RectF(28.2453f, 64.6827f, 39.232f, 19.8613f);
    expected_text_runs[7].bounds =
        gfx::RectF(76.672f, 64.2773f, 160.896f, 20.3947f);
  }

  // Test negative char index returns nullopt
  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  std::optional<AccessibilityTextRunInfo> text_run_info_result =
      page.GetTextRunInfoAt(-1);
  ASSERT_FALSE(text_run_info_result.has_value());

  // Test valid char index returns expected text run info and expected text
  // style info
  for (const auto& expected_text_run : expected_text_runs) {
    text_run_info_result = page.GetTextRunInfoAt(current_char_index);
    ASSERT_TRUE(text_run_info_result.has_value());
    const auto& actual_text_run = text_run_info_result.value();
    CompareTextRuns(expected_text_run, actual_text_run);
    current_char_index += actual_text_run.len;
  }

  // Test char index outside char range returns nullopt
  EXPECT_EQ(page.GetCharCount(), current_char_index);
  text_run_info_result = page.GetTextRunInfoAt(current_char_index);
  ASSERT_FALSE(text_run_info_result.has_value());

  // Test a char index that is not at the start of a text run.
  text_run_info_result = page.GetTextRunInfoAt(1);
  ASSERT_TRUE(text_run_info_result.has_value());
  const auto& actual_text_run = text_run_info_result.value();
  CompareTextRuns(expected_text_runs[0], actual_text_run);
}

TEST_P(PDFiumPageTextTest, GetTextRunInfoAtBlankPage) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  EXPECT_FALSE(page.GetTextRunInfoAt(0).has_value());
  EXPECT_FALSE(page.GetTextRunInfoAt(1).has_value());
}

TEST_P(PDFiumPageTextTest, HighlightTextRunInfo) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("highlights.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  // Highlights span across text run indices 0, 2 and 3.
  static const AccessibilityTextStyleInfo kExpectedStyle = {
      "Helvetica", 0,    AccessibilityTextRenderMode::kFill, 16, 0xff000000,
      0xff000000,  false};
  auto expected_text_runs = std::to_array<AccessibilityTextRunInfo>(
      {{/*start_index=*/0, /*len=*/5,
        gfx::RectF(1.3333334f, 198.66667f, 46.666668f, 14.666672f),
        AccessibilityTextDirection::kLeftToRight, kExpectedStyle},
       {/*start_index=*/5, /*len=*/7,
        gfx::RectF(50.666668f, 198.66667f, 47.999996f, 17.333328f),
        AccessibilityTextDirection::kLeftToRight, kExpectedStyle},
       {/*start_index=*/12, /*len=*/7,
        gfx::RectF(106.66666f, 198.66667f, 73.333336f, 18.666672f),
        AccessibilityTextDirection::kLeftToRight, kExpectedStyle},
       {/*start_index=*/19, /*len=*/2,
        gfx::RectF(181.33333f, 202.66667f, 16.0f, 14.66667f),
        AccessibilityTextDirection::kNone, kExpectedStyle},
       {/*start_index=*/21, /*len=*/2,
        gfx::RectF(198.66667f, 202.66667f, 21.333328f, 10.666672f),
        AccessibilityTextDirection::kLeftToRight, kExpectedStyle}});

  if (UsingTestFonts()) {
    expected_text_runs[0].bounds =
        gfx::RectF(1.64267f, 198.016f, 46.208f, 15.616f);
    expected_text_runs[1].bounds =
        gfx::RectF(50.4533f, 198.016f, 48.2773f, 18.432f);
    expected_text_runs[2].bounds =
        gfx::RectF(106.901f, 198.016f, 73.28f, 19.9893f);
    expected_text_runs[3].bounds =
        gfx::RectF(181.397f, 202.176f, 16.3627f, 15.7013f);
    expected_text_runs[4].bounds =
        gfx::RectF(198.741f, 201.856f, 21.5467f, 11.776f);
  }

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  int current_char_index = 0;
  for (const auto& expected_text_run : expected_text_runs) {
    std::optional<AccessibilityTextRunInfo> text_run_info_result =
        page.GetTextRunInfoAt(current_char_index);
    ASSERT_TRUE(text_run_info_result.has_value());
    const auto& actual_text_run = text_run_info_result.value();
    CompareTextRuns(expected_text_run, actual_text_run);
    current_char_index += actual_text_run.len;
  }
}

TEST_P(PDFiumPageTextTest, GetTextRunInfoAtWithHeuristicEnhancements) {
  constexpr int kDirectionRunCharIndex = 16;
  float font_size_disabled;
  AccessibilityTextDirection direction_disabled;
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(
        ::features::kPdfAccessibilityHeuristicEnhancements);
    std::optional<AccessibilityTextRunInfo> text_run_info =
        GetFontMatrixPDFTextRunInfo(0);
    ASSERT_TRUE(text_run_info.has_value());
    font_size_disabled = text_run_info->style.font_size;

    std::optional<AccessibilityTextRunInfo> direction_run_info =
        GetFontMatrixPDFTextRunInfo(kDirectionRunCharIndex);
    ASSERT_TRUE(direction_run_info.has_value());
    direction_disabled = direction_run_info->direction;
  }

  float font_size_enabled;
  AccessibilityTextDirection direction_enabled;
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeature(
        ::features::kPdfAccessibilityHeuristicEnhancements);
    std::optional<AccessibilityTextRunInfo> text_run_info =
        GetFontMatrixPDFTextRunInfo(0);
    ASSERT_TRUE(text_run_info.has_value());
    font_size_enabled = text_run_info->style.font_size;

    std::optional<AccessibilityTextRunInfo> direction_run_info =
        GetFontMatrixPDFTextRunInfo(kDirectionRunCharIndex);
    ASSERT_TRUE(direction_run_info.has_value());
    direction_enabled = direction_run_info->direction;
  }

  // For "A1", the base font size is 1.0, and the vertical scale of the matrix
  // is 10.0.
  // - With heuristic enhancements disabled, the nominal font size is 1.0. Since
  //   this is <= 1.0, it triggers the fallback to the estimated character box
  //   size, yielding ~11.056 with test fonts on Linux/ChromeOS and ~12.0 with
  //   native fonts on Mac/Windows.
  // - With heuristic enhancements enabled, the font size is scaled by 10.0 to
  //   equal 10.0. Since this is > 1.0, it bypasses the fallback on all
  //   platforms.
  if (UsingTestFonts()) {
    EXPECT_NEAR(font_size_disabled, 11.056f, 0.001f);
  } else {
    EXPECT_GT(font_size_disabled, 10.5f);
    EXPECT_NEAR(font_size_disabled, 12.0f, 1.5f);
  }
  EXPECT_NEAR(font_size_enabled, 10.0f, 0.001f);
  EXPECT_EQ(direction_disabled, AccessibilityTextDirection::kTopToBottom);
  EXPECT_EQ(direction_enabled, AccessibilityTextDirection::kLeftToRight);
}

TEST_P(PDFiumPageTextTest,
       TextRunBoundsAfterLinkAtLineEndWithHeuristicEnhancements) {
  base::test::ScopedFeatureList scoped_feature_list(
      ::features::kPdfAccessibilityHeuristicEnhancements);
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("whitespace_after_link.pdf"));
  ASSERT_TRUE(engine);

  // The link "http://example.com" ends the first line, so the next run starts
  // with the trailing space and line break: " \r\nNext line".
  constexpr int kNextRunStartIndex = 24;
  constexpr int kNextLineStartIndex = 27;
  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  std::optional<AccessibilityTextRunInfo> text_run =
      page.GetTextRunInfoAt(kNextRunStartIndex);
  ASSERT_TRUE(text_run.has_value());
  EXPECT_EQ(static_cast<uint32_t>(kNextRunStartIndex), text_run->start_index);
  EXPECT_EQ(12u, text_run->len);

  // The run's bounds must cover only the second line, not reach back up to the
  // trailing space on the first line.
  const gfx::RectF next_line_char_bounds =
      page.GetCharBounds(kNextLineStartIndex);
  EXPECT_TRUE(text_run->bounds.Contains(next_line_char_bounds));
  EXPECT_LT(text_run->bounds.height(), 2 * next_line_char_bounds.height());
}

TEST_P(PDFiumPageTextTest,
       TextRunBoundsAfterLinkBeforeIndentedLineWithHeuristicEnhancements) {
  base::test::ScopedFeatureList scoped_feature_list(
      ::features::kPdfAccessibilityHeuristicEnhancements);
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("whitespace_after_link.pdf"));
  ASSERT_TRUE(engine);

  // The link "http://example.com" ends the first line, and the second line
  // starts with whitespace, so the next run is " \r\n \t Next line".
  constexpr int kNextRunStartIndex = 24;
  constexpr int kIndentStartIndex = 27;
  constexpr int kNextLineTextStartIndex = 30;
  PDFiumPage& page = GetPDFiumPage(*engine, 1);
  std::optional<AccessibilityTextRunInfo> text_run =
      page.GetTextRunInfoAt(kNextRunStartIndex);
  ASSERT_TRUE(text_run.has_value());
  EXPECT_EQ(static_cast<uint32_t>(kNextRunStartIndex), text_run->start_index);
  EXPECT_EQ(15u, text_run->len);

  // The run's bounds must cover only the text on the second line. Like a run
  // that starts a line without a link before it, the bounds skip the leading
  // whitespace.
  const gfx::RectF next_line_char_bounds =
      page.GetCharBounds(kNextLineTextStartIndex);
  EXPECT_TRUE(text_run->bounds.Contains(next_line_char_bounds));
  EXPECT_FALSE(
      text_run->bounds.Contains(page.GetCharBounds(kIndentStartIndex)));
  EXPECT_LT(text_run->bounds.height(), 2 * next_line_char_bounds.height());
}

TEST_P(PDFiumPageTextTest,
       TextRunBoundsAfterLinkMidLineWithHeuristicEnhancements) {
  base::test::ScopedFeatureList scoped_feature_list(
      ::features::kPdfAccessibilityHeuristicEnhancements);
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("whitespace_after_link.pdf"));
  ASSERT_TRUE(engine);

  // The link "http://example.com" is followed by " now" on the same line, so
  // the next run starts with a space that stays in its bounds.
  constexpr int kNextRunStartIndex = 24;
  PDFiumPage& page = GetPDFiumPage(*engine, 2);
  std::optional<AccessibilityTextRunInfo> text_run =
      page.GetTextRunInfoAt(kNextRunStartIndex);
  ASSERT_TRUE(text_run.has_value());
  EXPECT_EQ(static_cast<uint32_t>(kNextRunStartIndex), text_run->start_index);
  EXPECT_EQ(4u, text_run->len);
  EXPECT_TRUE(
      base::IsUnicodeWhitespace(page.GetCharUnicode(kNextRunStartIndex)));
  EXPECT_TRUE(
      text_run->bounds.Contains(page.GetCharBounds(kNextRunStartIndex)));
}

TEST_P(PDFiumPageTextTest, GetTextRunInfoFontWeight) {
  // Test invalid weight (FPDFFont_GetWeight returns -1, which is mapped to 0).
  {
    std::optional<AccessibilityTextRunInfo> text_run_info =
        GetFontMatrixPDFTextRunInfo(0);
    ASSERT_TRUE(text_run_info.has_value());
    EXPECT_EQ(text_run_info->style.font_weight, 0);
  }

  // Test valid weight.
  {
    constexpr int kHelveticaRunCharIndex = 12;
    std::optional<AccessibilityTextRunInfo> text_run_info =
        GetFontMatrixPDFTextRunInfo(kHelveticaRunCharIndex);
    ASSERT_TRUE(text_run_info.has_value());
    EXPECT_EQ(text_run_info->style.font_weight, 1340);
  }
}

INSTANTIATE_TEST_SUITE_P(All, PDFiumPageTextTest, testing::Bool());

using PDFiumPageHighlightTest = PDFiumTestBase;

TEST_P(PDFiumPageHighlightTest, PopulateHighlights) {
  struct ExpectedHighlight {
    int32_t start_char_index;
    int32_t char_count;
    gfx::Rect bounding_rect;
    uint32_t color;
  };

  constexpr uint32_t kHighlightDefaultColor = MakeARGB(255, 255, 255, 0);
  constexpr uint32_t kHighlightRedColor = MakeARGB(102, 230, 0, 0);
  constexpr uint32_t kHighlightNoColor = MakeARGB(0, 0, 0, 0);
  static const auto kExpectedHighlights = std::to_array<ExpectedHighlight>({
      {0, 5, {5, 196, 49, 26}, kHighlightDefaultColor},
      {12, 7, {110, 196, 77, 26}, kHighlightRedColor},
      {20, 1, {192, 196, 13, 26}, kHighlightNoColor},
  });

  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("highlights.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  page.PopulateAnnotations();
  ASSERT_EQ(std::size(kExpectedHighlights), page.highlights_.size());

  for (size_t i = 0; i < page.highlights_.size(); ++i) {
    ASSERT_EQ(kExpectedHighlights[i].start_char_index,
              page.highlights_[i].start_char_index);
    ASSERT_EQ(kExpectedHighlights[i].char_count,
              page.highlights_[i].char_count);
    EXPECT_EQ(kExpectedHighlights[i].bounding_rect,
              page.highlights_[i].bounding_rect);
    ASSERT_EQ(kExpectedHighlights[i].color, page.highlights_[i].color);
  }
}

INSTANTIATE_TEST_SUITE_P(All, PDFiumPageHighlightTest, testing::Bool());

class PDFiumPageThumbnailTest : public PDFiumTestBase {
 public:
  struct ComparisonOptions {
    bool use_platform_suffix;
    bool fuzzy_match;
  };

  PDFiumPageThumbnailTest() = default;
  PDFiumPageThumbnailTest(const PDFiumPageThumbnailTest&) = delete;
  PDFiumPageThumbnailTest& operator=(const PDFiumPageThumbnailTest&) = delete;
  ~PDFiumPageThumbnailTest() override = default;

  void TestGenerateThumbnail(PDFiumEngine& engine,
                             size_t page_index,
                             float device_pixel_ratio,
                             const gfx::Size& expected_thumbnail_size,
                             const std::string& expectation_file_prefix) {
    return TestGenerateThumbnailWithOptions(
        engine, page_index, device_pixel_ratio, expected_thumbnail_size,
        expectation_file_prefix,
        {.use_platform_suffix = false, .fuzzy_match = false});
  }

  void TestGenerateThumbnailWithOptions(
      PDFiumEngine& engine,
      size_t page_index,
      float device_pixel_ratio,
      const gfx::Size& expected_thumbnail_size,
      const std::string& expectation_file_prefix,
      const ComparisonOptions& options) {
    sk_sp<SkImage> image = GenerateThumbnailImage(
        engine, page_index, device_pixel_ratio, expected_thumbnail_size);
    ASSERT_TRUE(image);

    base::FilePath expectation_png_file_path = GetThumbnailTestData(
        expectation_file_prefix, page_index, device_pixel_ratio,
        /*use_skia=*/GetParam(), options.use_platform_suffix);

    if (options.fuzzy_match) {
      EXPECT_TRUE(FuzzyMatchesPngFile(*image, expectation_png_file_path));
    } else {
      EXPECT_TRUE(MatchesPngFile(*image, expectation_png_file_path));
    }
  }

  sk_sp<SkImage> GenerateThumbnailImage(
      PDFiumEngine& engine,
      size_t page_index,
      float device_pixel_ratio,
      const gfx::Size& expected_thumbnail_size) {
    PDFiumPage& page = GetPDFiumPage(engine, page_index);
    Thumbnail thumbnail = page.GenerateThumbnail(device_pixel_ratio);
    EXPECT_EQ(expected_thumbnail_size, thumbnail.image_size());
    EXPECT_EQ(device_pixel_ratio, thumbnail.device_pixel_ratio());

    auto image_info =
        SkImageInfo::Make(gfx::SizeToSkISize(thumbnail.image_size()),
                          kRGBA_8888_SkColorType, kPremul_SkAlphaType);
    int stride = thumbnail.stride();
    if (stride <= 0 ||
        static_cast<size_t>(stride) != image_info.minRowBytes()) {
      return nullptr;
    }
    std::vector<uint8_t> data = thumbnail.TakeData();
    return SkImages::RasterFromPixmapCopy(
        SkPixmap(image_info, data.data(), image_info.minRowBytes()));
  }
};

TEST_P(PDFiumPageThumbnailTest, GenerateThumbnail) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("variable_page_sizes.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(7, engine->GetNumberOfPages());

#if defined(ARCH_CPU_ARM64)
  std::string file_name =
      GetParam() ? "variable_page_sizes_arm64" : "variable_page_sizes";
#else
  std::string file_name = "variable_page_sizes";
#endif
  for (const auto& params : kGenerateThumbnailTestParams) {
    TestGenerateThumbnail(*engine, params.page_index, params.device_pixel_ratio,
                          params.expected_thumbnail_size, file_name);
  }
}

// For crbug.com/40197256
TEST_P(PDFiumPageThumbnailTest, GenerateThumbnailForAnnotation) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("signature_widget.pdf"));
  ASSERT_TRUE(engine);
  TestGenerateThumbnail(*engine, /*page_index=*/0, /*device_pixel_ratio=*/1,
                        /*expected_thumbnail_size=*/{140, 140},
                        "signature_widget");
  TestGenerateThumbnail(*engine, /*page_index=*/0, /*device_pixel_ratio=*/2,
                        /*expected_thumbnail_size=*/{255, 255},
                        "signature_widget");
}

TEST_P(PDFiumPageThumbnailTest, GenerateThumbnailWithTransparency) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("bug_40216952.pdf"));
  ASSERT_TRUE(engine);
  TestGenerateThumbnail(*engine, /*page_index=*/0, /*device_pixel_ratio=*/1,
                        /*expected_thumbnail_size=*/{140, 140}, "bug_40216952");
}

TEST_P(PDFiumPageThumbnailTest, GenerateThumbnailWithOverlapCropBox) {
#if BUILDFLAG(IS_WIN)
  // TODO(crbug.com/566174935): Re-enable once the Skia expectation matches
  // Win11 rendering after PDFium roll.
  if (GetParam() && base::win::GetVersion() >= base::win::Version::WIN11) {
    GTEST_SKIP() << "Skia rendering mismatch on Windows 11.";
  }
#endif
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world_cropped.pdf"));
  ASSERT_TRUE(engine);
  TestGenerateThumbnailWithOptions(
      *engine, /*page_index=*/0, /*device_pixel_ratio=*/1,
      /*expected_thumbnail_size=*/{162, 108}, "hello_world_cropped",
      {.use_platform_suffix = true, .fuzzy_match = true});
}

// For crbug.com/438884266
TEST_P(PDFiumPageThumbnailTest, GenerateThumbnailWithNoOverlapCropBox) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("cropped_no_overlap.pdf"));
  ASSERT_TRUE(engine);

  // Since the output is expected to be blank, do not bother checking in a
  // reference image.
  sk_sp<SkImage> image = GenerateThumbnailImage(
      *engine, /*page_index=*/0, /*device_pixel_ratio=*/1,
      /*expected_thumbnail_size=*/{140, 140});
  ASSERT_TRUE(image);
  EXPECT_TRUE(IsImageBlank(*image));
}

INSTANTIATE_TEST_SUITE_P(All, PDFiumPageThumbnailTest, testing::Bool());

}  // namespace chrome_pdf
