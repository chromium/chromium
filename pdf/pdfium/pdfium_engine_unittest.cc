// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "pdf/pdfium/pdfium_engine.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/callback.h"
#include "base/functional/function_ref.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/string_search.h"
#include "base/i18n/tag_converters.h"
#include "base/memory/weak_ptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_move_support.h"
#include "base/test/gtest_util.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/shared_highlighting/core/common/fragment_directives_constants.h"
#include "crypto/hash.h"
#include "pdf/accessibility_structs.h"
#include "pdf/buildflags.h"
#include "pdf/document_attachment_info.h"
#include "pdf/document_layout.h"
#include "pdf/document_metadata.h"
#include "pdf/page_character_index.h"
#include "pdf/page_orientation.h"
#include "pdf/pdf_features.h"
#include "pdf/pdfium/pdfium_api_wrappers.h"
#include "pdf/pdfium/pdfium_draw_selection_test_base.h"
#include "pdf/pdfium/pdfium_engine_client.h"
#include "pdf/pdfium/pdfium_page.h"
#include "pdf/pdfium/pdfium_test_base.h"
#include "pdf/pdfium/pdfium_test_helpers.h"
#include "pdf/test/input_event_util.h"
#include "pdf/test/mouse_event_builder.h"
#include "pdf/test/test_client.h"
#include "pdf/test/test_document_loader.h"
#include "pdf/test/test_helpers.h"
#include "pdf/text_search.h"
#include "pdf/ui/thumbnail.h"
#include "skia/ext/font_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_keyboard_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/input/web_pointer_properties.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkFont.h"
#include "third_party/skia/include/core/SkFontMgr.h"
#include "third_party/skia/include/core/SkFontTypes.h"
#include "third_party/skia/include/core/SkRefCnt.h"
#include "third_party/skia/include/core/SkTypeface.h"
#include "third_party/skia/include/core/SkTypes.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/skia_span_util.h"

#if BUILDFLAG(ENABLE_PDF_INK2)
#include <array>

#include "base/base_paths.h"
#include "base/containers/span.h"
#include "base/numerics/byte_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "pdf/pdf_ink_brush.h"
#include "pdf/pdf_ink_constants.h"
#include "pdf/pdf_ink_metrics_handler.h"
#include "pdf/test/pdf_ink_test_helpers.h"
#include "third_party/ink/src/ink/strokes/input/stroke_input_batch.h"
#include "third_party/ink/src/ink/strokes/stroke.h"
#include "third_party/pdfium/public/fpdf_edit.h"
#include "third_party/skia/include/core/SkData.h"
#include "third_party/skia/include/ports/SkFontMgr_Fontations.h"
#endif

namespace chrome_pdf {

namespace {

using ::testing::_;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::InSequence;
using ::testing::IsEmpty;
using ::testing::Mock;
using ::testing::NiceMock;
using ::testing::Optional;
using ::testing::Pair;
using ::testing::ResultOf;
using ::testing::Return;
using ::testing::SizeIs;
using ::testing::StrictMock;

constexpr uint32_t kMaxImageDimension = 4096;

constexpr char kSelectTextExpectedText[] =
    "Hello, world!\nGoodbye, world!\nHello, world!\nGoodbye, world!";

constexpr gfx::PointF kHelloWorldStartPosition{35.0f, 110.0f};
constexpr gfx::PointF kHelloWorldEndPosition{100.0f, 110.0f};

const base::FilePath kBlankPngFilePath(FILE_PATH_LITERAL("blank.png"));
#if BUILDFLAG(ENABLE_PDF_INK2)
constexpr gfx::Size kBlankPageSizeInPoints(200, 200);
#endif  // BUILDFLAG(ENABLE_PDF_INK2)

MATCHER_P2(LayoutWithSize, width, height, "") {
  return arg.size() == gfx::Size(width, height);
}

MATCHER_P(LayoutWithOptions, options, "") {
  return arg.options() == options;
}

blink::WebMouseEvent CreateRightClickWebMouseEventAtPosition(
    const gfx::PointF& position) {
  return MouseEventBuilder()
      .SetType(blink::WebInputEvent::Type::kMouseDown)
      .SetPosition(position)
      .SetButton(blink::WebPointerProperties::Button::kRight)
      .SetClickCount(1)
      .Build();
}

std::string GetPlatformTextExpectation(std::string expectation) {
#if BUILDFLAG(IS_WIN)
  base::ReplaceSubstringsAfterOffset(&expectation, /*start_offset=*/0, "\n",
                                     "\r\n");
#endif
  return expectation;
}

#if BUILDFLAG(ENABLE_PDF_INK2)
void CheckPdfRenderingIsBlank200x200(FPDF_PAGE page) {
  CheckPdfRendering(page, kBlankPageSizeInPoints, kBlankPngFilePath);
}

void CheckSavedPdfRenderingIsBlank200x200(PDFiumEngine* engine) {
  constexpr int kPageIndex = 0;
  std::vector<uint8_t> saved_pdf_data = engine->GetSaveData();
  ASSERT_FALSE(saved_pdf_data.empty());
  CheckPdfRendering(saved_pdf_data, kPageIndex, kBlankPageSizeInPoints,
                    kBlankPngFilePath);
}

#endif  // BUILDFLAG(ENABLE_PDF_INK2)

class MockTestClient : public TestClient {
 public:
  explicit MockTestClient(bool use_skia_renderer)
      : TestClient(use_skia_renderer) {
    ON_CALL(*this, ProposeDocumentLayout)
        .WillByDefault([this](const DocumentLayout& layout) {
          TestClient::ProposeDocumentLayout(layout);
        });
  }

  MOCK_METHOD(void, ProposeDocumentLayout, (const DocumentLayout&), (override));
  MOCK_METHOD(void, Invalidate, (const gfx::Rect&), (override));
  MOCK_METHOD(void, ScrollToPage, (int), (override));
  MOCK_METHOD(void,
              NavigateTo,
              (const std::string&, ui::mojom::WindowOpenDisposition),
              (override));
  MOCK_METHOD(void,
              FormFieldFocusChange,
              (PDFiumEngineClient::FocusFieldType),
              (override));
  MOCK_METHOD(bool, IsPrintPreview, (), (const override));
  MOCK_METHOD(void, DocumentFocusChanged, (bool), (override));
  MOCK_METHOD(void, SetSelectedText, (const std::string&), (override));
  MOCK_METHOD(void,
              SelectionChanged,
              (const gfx::Rect&, const gfx::Rect&, const gfx::Rect&),
              (override));
  MOCK_METHOD(void, SetLinkUnderCursor, (const std::string&), (override));
  MOCK_METHOD(void, ScrollToX, (int, bool), (override));
  MOCK_METHOD(void, ScrollToY, (int, bool), (override));
  MOCK_METHOD(void,
              GetDocumentPassword,
              (base::OnceCallback<void(const std::string&)>),
              (override));
  MOCK_METHOD(void, DocumentLoadFailed, (), (override));
  MOCK_METHOD(void, OnFirstContentPainted, (), (override));
#if BUILDFLAG(ENABLE_PDF_INK2)
  MOCK_METHOD(bool, IsInAnnotationMode, (), (const override));
#endif  // BUILDFLAG(ENABLE_PDF_INK2)
};

// Returns the middle of the character at `offset` in the first `text` on the
// first page.
gfx::PointF PointOnText(PDFiumEngine& engine,
                        std::u16string_view text,
                        size_t offset) {
  std::u16string page_text;
  for (uint32_t i = 0; i < engine.GetCharCount(0); ++i) {
    page_text.push_back(
        static_cast<char16_t>(engine.GetCharUnicode(PageCharacterIndex{0, i})));
  }
  const size_t index = page_text.find(text);
  if (index == std::u16string::npos) {
    ADD_FAILURE() << "No such text on the page: " << text;
    return gfx::PointF();
  }
  const std::vector<gfx::Rect> rects = engine.GetScreenRectsForCaret(
      {0, base::checked_cast<uint32_t>(index + offset)});
  EXPECT_THAT(rects, SizeIs(1));
  return rects.empty() ? gfx::PointF() : gfx::PointF(rects[0].CenterPoint());
}

// Returns the word at that character, or an empty string if it has none.
std::u16string WordAtText(PDFiumEngine& engine,
                          std::u16string_view text,
                          size_t offset) {
  const std::optional<PDFiumEngine::TextInfo> word =
      engine.GetWordAtPoint(PointOnText(engine, text, offset));
  return word ? word->text : std::u16string();
}

void SimulateMultiClick(PDFiumEngine& engine,
                        const gfx::PointF& position,
                        int click_count) {
  for (int i = 0, click = 1; i < click_count; ++i, ++click) {
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
    // On both Linux and ChromeOS `click_count` is only 1, 2 or 3. On MacOS and
    // Windows `click_count` just keeps increasing as the user keeps clicking.
    if (click > 3) {
      click = 1;
    }
#endif
    EXPECT_TRUE(engine.HandleInputEvent(MouseEventBuilder()
                                            .CreateLeftClickAtPosition(position)
                                            .SetClickCount(click)
                                            .Build()));
  }
}

// Returns what a double click on the character at `offset` in the first `text`
// on the first page selects.
std::u16string DoubleClickOnText(PDFiumEngine& engine,
                                 std::u16string_view text,
                                 size_t offset) {
  SimulateMultiClick(engine, PointOnText(engine, text, offset), 2);
  return base::UTF8ToUTF16(engine.GetSelectedText());
}

#if BUILDFLAG(ENABLE_PDF_INK2)
std::u16string UTF16BEBlobToString(base::span<const unsigned char> blob) {
  if (blob.empty()) {
    return u"";
  }
  CHECK_EQ(blob.size() % 2, 0u);

  // Consume the required BOM
  CHECK_EQ(base::U16FromBigEndian(blob.take_first<2>()), 0xFEFF);

  std::u16string result(blob.size() / 2, 0);
  for (char16_t& c : result) {
    c = base::strict_cast<char16_t>(
        base::U16FromBigEndian(blob.take_first<2>()));
  }
  return result;
}

struct TestFont {
  sk_sp<SkData> serialized_font;
  FontId font_id;
};

// Returns the font data for Noto Color Emoji.
TestFont GetTestEmojiFont() {
  base::FilePath assets_dir;
  CHECK(base::PathService::Get(base::DIR_ASSETS, &assets_dir));
  base::FilePath font_path =
      assets_dir.AppendASCII("test_fonts").AppendASCII("NotoColorEmoji.ttf");
  std::optional<std::vector<uint8_t>> font_data =
      base::ReadFileToBytes(font_path);
  CHECK(font_data.has_value());

  sk_sp<SkFontMgr> font_mgr = SkFontMgr_New_Fontations_Empty();
  sk_sp<SkTypeface> typeface = font_mgr->makeFromData(
      SkData::MakeWithCopy(font_data.value().data(), font_data.value().size()));
  CHECK(typeface);
  return TestFont{
      .serialized_font = typeface->serialize(),
      .font_id = static_cast<FontId>(typeface->uniqueID()),
  };
}
#endif  // BUILDFLAG(ENABLE_PDF_INK2)

// Counts pixels in `bitmap` matching each non-white color.
base::flat_map<SkColor, int> CountNonWhiteColors(const SkBitmap& bitmap) {
  base::flat_map<SkColor, int> counts;
  for (int y = 0; y < bitmap.height(); ++y) {
    for (int x = 0; x < bitmap.width(); ++x) {
      SkColor color = bitmap.getColor(x, y);
      if (color != SK_ColorWHITE) {
        ++counts[color];
      }
    }
  }
  return counts;
}

// Returns the bounding box of all non-white pixels in `bitmap`.
gfx::Rect GetNonWhiteBounds(const SkBitmap& bitmap) {
  gfx::Rect bounds;
  for (int y = 0; y < bitmap.height(); ++y) {
    for (int x = 0; x < bitmap.width(); ++x) {
      if (bitmap.getColor(x, y) != SK_ColorWHITE) {
        bounds.Union(gfx::Rect(x, y, 1, 1));
      }
    }
  }
  return bounds;
}

}  // namespace

class PDFiumEngineTest : public PDFiumTestBase {
 protected:
  void ExpectPageRect(const PDFiumEngine& engine,
                      size_t page_index,
                      const gfx::Rect& expected_rect) {
    const PDFiumPage& page = GetPDFiumPage(engine, page_index);
    EXPECT_EQ(expected_rect, page.rect());
  }

  // Tries to load a PDF incrementally, returning `true` if the PDF actually was
  // loaded incrementally. Note that this function will return `false` if
  // incremental loading fails, but also if incremental loading is disabled.
  bool TryLoadIncrementally() {
    TestClient client(/*use_skia_renderer=*/GetParam());
    InitializeEngineResult initialize_result = InitializeEngineWithoutLoading(
        &client, FILE_PATH_LITERAL("linearized.pdf"));
    if (!initialize_result.engine) {
      ADD_FAILURE();
      return false;
    }
    PDFiumEngine& engine = *initialize_result.engine;

    // Load enough for the document to become partially available.
    initialize_result.document_loader->SimulateLoadData(8192);

    bool loaded_incrementally;
    if (engine.GetNumberOfPages() == 0) {
      // This is not necessarily a test failure; it just indicates incremental
      // loading is not occurring.
      engine.PluginSizeUpdated({});
      loaded_incrementally = false;
    } else {
      // Note: Plugin size chosen so all pages of the document are visible. The
      // engine only updates availability incrementally for visible pages.
      EXPECT_EQ(0, CountAvailablePages(engine));
      engine.PluginSizeUpdated({1024, 4096});
      int available_pages = CountAvailablePages(engine);
      loaded_incrementally =
          0 < available_pages && available_pages < engine.GetNumberOfPages();
    }

    // Verify that loading can finish.
    initialize_result.FinishLoading();
    EXPECT_EQ(engine.GetNumberOfPages(), CountAvailablePages(engine));

    return loaded_incrementally;
  }

  void FinishWithPluginSizeUpdated(PDFiumEngine& engine) {
    engine.PluginSizeUpdated({});

    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  // Counts the number of available pages. Returns `int` instead of `size_t` for
  // consistency with `PDFiumEngine::GetNumberOfPages()`.
  int CountAvailablePages(const PDFiumEngine& engine) {
    int available_pages = 0;
    for (int i = 0; i < engine.GetNumberOfPages(); ++i) {
      if (GetPDFiumPage(engine, i).available()) {
        ++available_pages;
      }
    }
    return available_pages;
  }
};

TEST_P(PDFiumEngineTest, InitializeWithRectanglesMultiPagesPdf) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());

  // ProposeDocumentLayout() gets called twice during loading because
  // PDFiumEngine::ContinueLoadingDocument() calls LoadBody() (which eventually
  // triggers a layout proposal), and then calls FinishLoadingDocument() (since
  // the document is complete), which calls LoadBody() again. Coalescing these
  // proposals is not correct unless we address the issue covered by
  // PDFiumEngineTest.ProposeDocumentLayoutWithOverlap.
  EXPECT_CALL(client, ProposeDocumentLayout(LayoutWithSize(343, 1664)))
      .Times(2);

  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("rectangles_multi_pages.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(5, engine->GetNumberOfPages());

  ExpectPageRect(*engine, 0, {38, 3, 266, 333});
  ExpectPageRect(*engine, 1, {5, 350, 333, 266});
  ExpectPageRect(*engine, 2, {38, 630, 266, 333});
  ExpectPageRect(*engine, 3, {38, 977, 266, 333});
  ExpectPageRect(*engine, 4, {38, 1324, 266, 333});
}

TEST_P(PDFiumEngineTest, InitializeWithRectanglesMultiPagesPdfInTwoUpView) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("rectangles_multi_pages.pdf"));
  ASSERT_TRUE(engine);

  DocumentLayout::Options options;
  options.set_page_spread(DocumentLayout::PageSpread::kTwoUpOdd);
  EXPECT_CALL(client, ProposeDocumentLayout(LayoutWithOptions(options)))
      .WillOnce(Return());
  engine->SetDocumentLayout(DocumentLayout::PageSpread::kTwoUpOdd);

  engine->ApplyDocumentLayout(options);

  ASSERT_EQ(5, engine->GetNumberOfPages());

  ExpectPageRect(*engine, 0, {72, 3, 266, 333});
  ExpectPageRect(*engine, 1, {340, 3, 333, 266});
  ExpectPageRect(*engine, 2, {72, 346, 266, 333});
  ExpectPageRect(*engine, 3, {340, 346, 266, 333});
  ExpectPageRect(*engine, 4, {68, 689, 266, 333});
}

TEST_P(PDFiumEngineTest, AppendBlankPagesWithFewerPages) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  {
    InSequence normal_then_append;
    EXPECT_CALL(client, ProposeDocumentLayout(LayoutWithSize(343, 1664)))
        .Times(2);
    EXPECT_CALL(client, ProposeDocumentLayout(LayoutWithSize(276, 1037)));
  }

  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("rectangles_multi_pages.pdf"));
  ASSERT_TRUE(engine);

  engine->AppendBlankPages(3);
  ASSERT_EQ(3, engine->GetNumberOfPages());

  ExpectPageRect(*engine, 0, {5, 3, 266, 333});
  ExpectPageRect(*engine, 1, {5, 350, 266, 333});
  ExpectPageRect(*engine, 2, {5, 697, 266, 333});
}

TEST_P(PDFiumEngineTest, AppendBlankPagesWithMorePages) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  {
    InSequence normal_then_append;
    EXPECT_CALL(client, ProposeDocumentLayout(LayoutWithSize(343, 1664)))
        .Times(2);
    EXPECT_CALL(client, ProposeDocumentLayout(LayoutWithSize(276, 2425)));
  }

  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("rectangles_multi_pages.pdf"));
  ASSERT_TRUE(engine);

  engine->AppendBlankPages(7);
  ASSERT_EQ(7, engine->GetNumberOfPages());

  ExpectPageRect(*engine, 0, {5, 3, 266, 333});
  ExpectPageRect(*engine, 1, {5, 350, 266, 333});
  ExpectPageRect(*engine, 2, {5, 697, 266, 333});
  ExpectPageRect(*engine, 3, {5, 1044, 266, 333});
  ExpectPageRect(*engine, 4, {5, 1391, 266, 333});
  ExpectPageRect(*engine, 5, {5, 1738, 266, 333});
  ExpectPageRect(*engine, 6, {5, 2085, 266, 333});
}

TEST_P(PDFiumEngineTest, ProposeDocumentLayoutWithOverlap) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("rectangles_multi_pages.pdf"));
  ASSERT_TRUE(engine);

  EXPECT_CALL(client, ProposeDocumentLayout(LayoutWithSize(343, 1463)))
      .WillOnce(Return());
  engine->RotateClockwise();

  EXPECT_CALL(client, ProposeDocumentLayout(LayoutWithSize(343, 1664)))
      .WillOnce(Return());
  engine->RotateCounterclockwise();
}

TEST_P(PDFiumEngineTest, ApplyDocumentLayoutBeforePluginSizeUpdated) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  InitializeEngineResult initialize_result = InitializeEngineWithoutLoading(
      &client, FILE_PATH_LITERAL("rectangles_multi_pages.pdf"));
  ASSERT_TRUE(initialize_result.engine);
  initialize_result.FinishLoading();
  PDFiumEngine& engine = *initialize_result.engine;

  DocumentLayout::Options options;
  options.RotatePagesClockwise();
  EXPECT_CALL(client, ScrollToPage(-1)).Times(0);
  EXPECT_EQ(gfx::Size(343, 1664), engine.ApplyDocumentLayout(options));

  EXPECT_CALL(client, ScrollToPage(-1));
  FinishWithPluginSizeUpdated(engine);
}

TEST_P(PDFiumEngineTest, ApplyDocumentLayoutAvoidsInfiniteLoop) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("rectangles_multi_pages.pdf"));
  ASSERT_TRUE(engine);

  DocumentLayout::Options options;
  EXPECT_CALL(client, ScrollToPage(-1)).Times(0);
  EXPECT_EQ(gfx::Size(343, 1664), engine->ApplyDocumentLayout(options));

  options.RotatePagesClockwise();
  EXPECT_CALL(client, ScrollToPage(-1));
  EXPECT_EQ(gfx::Size(343, 1463), engine->ApplyDocumentLayout(options));
  EXPECT_EQ(gfx::Size(343, 1463), engine->ApplyDocumentLayout(options));
}

TEST_P(PDFiumEngineTest, GetDocumentAttachments) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("embedded_attachments.pdf"));
  ASSERT_TRUE(engine);

  const std::vector<DocumentAttachmentInfo>& attachments =
      engine->GetDocumentAttachmentInfoList();
  ASSERT_EQ(3u, attachments.size());

  {
    const DocumentAttachmentInfo& attachment = attachments[0];
    EXPECT_EQ("1.txt", base::UTF16ToUTF8(attachment.name));
    EXPECT_TRUE(attachment.is_readable);
    EXPECT_EQ(4u, attachment.size_bytes);
    EXPECT_EQ("D:20170712214438-07'00'",
              base::UTF16ToUTF8(attachment.creation_date));
    EXPECT_EQ("D:20160115091400", base::UTF16ToUTF8(attachment.modified_date));

    std::vector<uint8_t> content = engine->GetAttachmentData(0);
    ASSERT_EQ(attachment.size_bytes, content.size());
    std::string content_str(content.begin(), content.end());
    EXPECT_EQ("test", content_str);
  }

  {
    static constexpr char kCheckSum[] =
        "137F774765ABC1E8D6E650DB560F5EBBBC1603664BF34D21A6AD846BB26E2165";
    const DocumentAttachmentInfo& attachment = attachments[1];
    EXPECT_EQ("attached.pdf", base::UTF16ToUTF8(attachment.name));
    EXPECT_TRUE(attachment.is_readable);
    EXPECT_EQ(5869u, attachment.size_bytes);
    EXPECT_EQ("D:20170712214443-07'00'",
              base::UTF16ToUTF8(attachment.creation_date));
    EXPECT_EQ("D:20170712214410", base::UTF16ToUTF8(attachment.modified_date));

    std::vector<uint8_t> content = engine->GetAttachmentData(1);
    ASSERT_EQ(attachment.size_bytes, content.size());
    // The whole attachment content is too long to do string comparison.
    // Instead, we only verify the checksum value here.
    EXPECT_EQ(kCheckSum, base::HexEncode(crypto::hash::Sha256(content)));
  }

  {
    // Test attachments with no creation date or last modified date.
    const DocumentAttachmentInfo& attachment = attachments[2];
    EXPECT_EQ("附錄.txt", base::UTF16ToUTF8(attachment.name));
    EXPECT_TRUE(attachment.is_readable);
    EXPECT_EQ(5u, attachment.size_bytes);
    EXPECT_THAT(attachment.creation_date, IsEmpty());
    EXPECT_THAT(attachment.modified_date, IsEmpty());

    std::vector<uint8_t> content = engine->GetAttachmentData(2);
    ASSERT_EQ(attachment.size_bytes, content.size());
    std::string content_str(content.begin(), content.end());
    EXPECT_EQ("test\n", content_str);
  }
}

TEST_P(PDFiumEngineTest, GetInvalidDocumentAttachment) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("invalid_attachment.pdf"));
  ASSERT_TRUE(engine);

  // Test on a document with one invalid attachment, which can make
  // FPDFDoc_GetAttachment() fail. This particular attachment is invalid due
  // to its key value violating the `Limits` entry.
  const std::vector<DocumentAttachmentInfo>& attachments =
      engine->GetDocumentAttachmentInfoList();
  ASSERT_EQ(1u, attachments.size());

  const DocumentAttachmentInfo& attachment = attachments[0];
  EXPECT_THAT(attachment.name, IsEmpty());
  EXPECT_FALSE(attachment.is_readable);
  EXPECT_EQ(0u, attachment.size_bytes);
  EXPECT_THAT(attachment.creation_date, IsEmpty());
  EXPECT_THAT(attachment.modified_date, IsEmpty());
}

TEST_P(PDFiumEngineTest, GetDocumentAttachmentWithInvalidData) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("embedded_attachments_invalid_data.pdf"));
  ASSERT_TRUE(engine);

  const std::vector<DocumentAttachmentInfo>& attachments =
      engine->GetDocumentAttachmentInfoList();
  ASSERT_EQ(1u, attachments.size());

  // Test on an attachment which FPDFAttachment_GetFile() fails to retrieve data
  // from.
  const DocumentAttachmentInfo& attachment = attachments[0];
  EXPECT_EQ("1.txt", base::UTF16ToUTF8(attachment.name));
  EXPECT_FALSE(attachment.is_readable);
  EXPECT_EQ(0u, attachment.size_bytes);
  EXPECT_THAT(attachment.creation_date, IsEmpty());
  EXPECT_THAT(attachment.modified_date, IsEmpty());
}

TEST_P(PDFiumEngineTest, NoDocumentAttachmentInfo) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  EXPECT_EQ(0u, engine->GetDocumentAttachmentInfoList().size());
}

TEST_P(PDFiumEngineTest, GetDocumentMetadata) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("document_info.pdf"));
  ASSERT_TRUE(engine);

  const DocumentMetadata& doc_metadata = engine->GetDocumentMetadata();

  EXPECT_EQ(PdfVersion::k1_7, doc_metadata.version);
  EXPECT_EQ(714u, doc_metadata.size_bytes);
  EXPECT_FALSE(doc_metadata.linearized);
  EXPECT_EQ("Sample PDF Document Info", doc_metadata.title);
  EXPECT_EQ("Chromium Authors", doc_metadata.author);
  EXPECT_EQ("Testing", doc_metadata.subject);
  EXPECT_EQ("testing,chromium,pdfium,document,info", doc_metadata.keywords);
  EXPECT_EQ("Your Preferred Text Editor", doc_metadata.creator);
  EXPECT_EQ("fixup_pdf_template.py", doc_metadata.producer);

  base::Time expected_creation_date;
  ASSERT_TRUE(base::Time::FromUTCString("2020-02-05 15:39:12",
                                        &expected_creation_date));
  EXPECT_EQ(expected_creation_date, doc_metadata.creation_date);

  base::Time expected_mod_date;
  ASSERT_TRUE(
      base::Time::FromUTCString("2020-02-06 09:42:34", &expected_mod_date));
  EXPECT_EQ(expected_mod_date, doc_metadata.mod_date);
  EXPECT_EQ(std::nullopt, doc_metadata.language_tag);
}

TEST_P(PDFiumEngineTest, GetEmptyDocumentMetadata) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  const DocumentMetadata& doc_metadata = engine->GetDocumentMetadata();

  EXPECT_EQ(PdfVersion::k1_7, doc_metadata.version);
  EXPECT_EQ(786u, doc_metadata.size_bytes);
  EXPECT_FALSE(doc_metadata.linearized);
  EXPECT_THAT(doc_metadata.title, IsEmpty());
  EXPECT_THAT(doc_metadata.author, IsEmpty());
  EXPECT_THAT(doc_metadata.subject, IsEmpty());
  EXPECT_THAT(doc_metadata.keywords, IsEmpty());
  EXPECT_THAT(doc_metadata.creator, IsEmpty());
  EXPECT_THAT(doc_metadata.producer, IsEmpty());
  EXPECT_TRUE(doc_metadata.creation_date.is_null());
  EXPECT_TRUE(doc_metadata.mod_date.is_null());
  EXPECT_EQ(std::nullopt, doc_metadata.language_tag);
}

TEST_P(PDFiumEngineTest, GetLanguageTagFromDocumentMetadata) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("tags.pdf"));
  ASSERT_TRUE(engine);

  const DocumentMetadata& doc_metadata = engine->GetDocumentMetadata();
  EXPECT_EQ(base::i18n::GetKnownLanguageTag("en-US"),
            doc_metadata.language_tag);
}

TEST_P(PDFiumEngineTest, HasMeaningfulText) {
  NiceMock<MockTestClient> client(GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  EXPECT_FALSE(engine->HasMeaningfulText());
}

TEST_P(PDFiumEngineTest, HasMeaningfulTextBlank) {
  NiceMock<MockTestClient> client(GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  EXPECT_FALSE(engine->HasMeaningfulText());
}

// Tests that a document containing an image but having at least 100 characters
// of native text (such as `image_with_text_101.pdf`) is considered to have
// meaningful text.
TEST_P(PDFiumEngineTest, HasMeaningfulTextWithImageAndTooMuchText) {
  NiceMock<MockTestClient> client(GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("image_with_text_101.pdf"));
  ASSERT_TRUE(engine);
  EXPECT_TRUE(engine->HasMeaningfulText());
}

TEST_P(PDFiumEngineTest, HasMeaningfulTextTooMuchText) {
  NiceMock<MockTestClient> client(GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("text_long.pdf"));
  ASSERT_TRUE(engine);
  EXPECT_TRUE(engine->HasMeaningfulText());
}

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
// Tests that a document where all pages are searchified (meaning they consist
// entirely of OCR-ed image text) is not considered to have meaningful native
// text.
TEST_P(PDFiumEngineTest, HasMeaningfulTextWhenAllPagesSearchified) {
  NiceMock<MockTestClient> client(GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("image_with_text_101.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  // Initially, it has 101 characters of native text and has images.
  // It is considered to have meaningful text because native text >= 100
  // characters.
  EXPECT_TRUE(engine->HasMeaningfulText());

  // Mark the page as searchified.
  PDFiumPage* page = engine->GetPage(0);
  ASSERT_TRUE(page);
  page->OnSearchifyGotOcrResult(/*added_text=*/true);

  // Now, all pages are searchified (meaning they consist entirely of images).
  // Under the new heuristic, the document should NOT be categorized as having
  // meaningful text.
  EXPECT_FALSE(engine->HasMeaningfulText());
}
#endif  // BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)

TEST_P(PDFiumEngineTest, HasMeaningfulTextNotLoaded) {
  NiceMock<MockTestClient> client(GetParam());
  InitializeEngineResult initialize_result = InitializeEngineWithoutLoading(
      &client, FILE_PATH_LITERAL("image_with_text_101.pdf"));
  ASSERT_TRUE(initialize_result.engine);
  PDFiumEngine& engine = *initialize_result.engine;

  // Before loading any data, the page count should be 0.
  ASSERT_EQ(0, engine.GetNumberOfPages());
  EXPECT_FALSE(engine.HasMeaningfulText());
}

TEST_P(PDFiumEngineTest, HasNoJavaScript) {
  NiceMock<MockTestClient> client(GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  EXPECT_FALSE(engine->HasJavaScript());
}

TEST_P(PDFiumEngineTest, HasJavaScript) {
  NiceMock<MockTestClient> client(GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("js_actions.pdf"));
  ASSERT_TRUE(engine);
  EXPECT_TRUE(engine->HasJavaScript());
}

TEST_P(PDFiumEngineTest, HasJavaScriptNotLoaded) {
  NiceMock<MockTestClient> client(GetParam());
  InitializeEngineResult initialize_result =
      InitializeEngineWithoutLoading(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(initialize_result.engine);
  PDFiumEngine& engine = *initialize_result.engine;

  ASSERT_EQ(0, engine.GetNumberOfPages());
  EXPECT_FALSE(engine.HasJavaScript());
}

TEST_P(PDFiumEngineTest, IsNotPasswordProtected) {
  NiceMock<MockTestClient> client(GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  EXPECT_FALSE(engine->IsPasswordProtected());
}

TEST_P(PDFiumEngineTest, IsNotPasswordProtectedWithCopyRestriction) {
  NiceMock<MockTestClient> client(GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("hello_world2_with_copy_restriction.pdf"));
  ASSERT_TRUE(engine);
  EXPECT_FALSE(engine->IsPasswordProtected());
}

TEST_P(PDFiumEngineTest, IsPasswordProtected) {
  NiceMock<MockTestClient> client(GetParam());
  ON_CALL(client, GetDocumentPassword)
      .WillByDefault([](base::OnceCallback<void(const std::string&)> callback) {
        std::move(callback).Run("userpass");
      });
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("encrypted.pdf"));
  ASSERT_TRUE(engine);
  EXPECT_TRUE(engine->IsPasswordProtected());
}

TEST_P(PDFiumEngineTest, IsPasswordProtectedWithWrongPassword) {
  NiceMock<MockTestClient> client(GetParam());
  EXPECT_CALL(client, GetDocumentPassword)
      .WillRepeatedly(
          [](base::OnceCallback<void(const std::string&)> callback) {
            std::move(callback).Run("wrongpass");
          });
  EXPECT_CALL(client, DocumentLoadFailed);

  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("encrypted.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(0, engine->GetNumberOfPages());
  EXPECT_FALSE(engine->IsPasswordProtected());
}

TEST_P(PDFiumEngineTest, IsPasswordProtectedNotLoaded) {
  NiceMock<MockTestClient> client(GetParam());
  InitializeEngineResult initialize_result = InitializeEngineWithoutLoading(
      &client, FILE_PATH_LITERAL("encrypted.pdf"));
  ASSERT_TRUE(initialize_result.engine);
  PDFiumEngine& engine = *initialize_result.engine;

  ASSERT_EQ(0, engine.GetNumberOfPages());
  EXPECT_FALSE(engine.IsPasswordProtected());
}

TEST_P(PDFiumEngineTest, GetLinearizedDocumentMetadata) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("linearized.pdf"));
  ASSERT_TRUE(engine);
  EXPECT_TRUE(engine->GetDocumentMetadata().linearized);
}

TEST_P(PDFiumEngineTest, GetBadPdfVersion) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("bad_version.pdf"));
  ASSERT_TRUE(engine);

  const DocumentMetadata& doc_metadata = engine->GetDocumentMetadata();
  EXPECT_EQ(PdfVersion::kUnknown, doc_metadata.version);
}

TEST_P(PDFiumEngineTest, GetNamedDestination) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("named_destinations.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());

  // A destination with a valid page object
  std::optional<PDFiumEngine::NamedDestination> valid_page_obj =
      engine->GetNamedDestination("ValidPageObj");
  ASSERT_TRUE(valid_page_obj.has_value());
  EXPECT_EQ(0u, valid_page_obj->page_index);
  EXPECT_EQ("XYZ", valid_page_obj->view);
  ASSERT_EQ(3u, valid_page_obj->num_params);
  EXPECT_EQ(1.2f, valid_page_obj->params[2]);

  // A destination with an invalid page object
  std::optional<PDFiumEngine::NamedDestination> invalid_page_obj =
      engine->GetNamedDestination("InvalidPageObj");
  ASSERT_FALSE(invalid_page_obj.has_value());

  // A destination with a valid page number
  std::optional<PDFiumEngine::NamedDestination> valid_page_number =
      engine->GetNamedDestination("ValidPageNumber");
  ASSERT_TRUE(valid_page_number.has_value());
  EXPECT_EQ(1u, valid_page_number->page_index);

  // A destination with an out-of-range page number
  std::optional<PDFiumEngine::NamedDestination> invalid_page_number =
      engine->GetNamedDestination("OutOfRangePageNumber");
  EXPECT_FALSE(invalid_page_number.has_value());
}

TEST_P(PDFiumEngineTest, PluginSizeUpdatedBeforeLoad) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  InitializeEngineResult initialize_result = InitializeEngineWithoutLoading(
      &client, FILE_PATH_LITERAL("rectangles_multi_pages.pdf"));
  ASSERT_TRUE(initialize_result.engine);
  PDFiumEngine& engine = *initialize_result.engine;

  engine.PluginSizeUpdated({});
  initialize_result.FinishLoading();

  EXPECT_EQ(engine.GetNumberOfPages(), CountAvailablePages(engine));
}

TEST_P(PDFiumEngineTest, PluginSizeUpdatedDuringLoad) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  InitializeEngineResult initialize_result = InitializeEngineWithoutLoading(
      &client, FILE_PATH_LITERAL("rectangles_multi_pages.pdf"));
  ASSERT_TRUE(initialize_result.engine);
  PDFiumEngine& engine = *initialize_result.engine;

  EXPECT_TRUE(initialize_result.document_loader->SimulateLoadData(1024));
  engine.PluginSizeUpdated({});
  initialize_result.FinishLoading();

  EXPECT_EQ(engine.GetNumberOfPages(), CountAvailablePages(engine));
}

TEST_P(PDFiumEngineTest, PluginSizeUpdatedAfterLoad) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  InitializeEngineResult initialize_result = InitializeEngineWithoutLoading(
      &client, FILE_PATH_LITERAL("rectangles_multi_pages.pdf"));
  ASSERT_TRUE(initialize_result.engine);
  PDFiumEngine& engine = *initialize_result.engine;

  initialize_result.FinishLoading();
  FinishWithPluginSizeUpdated(engine);

  EXPECT_EQ(engine.GetNumberOfPages(), CountAvailablePages(engine));
}

TEST_P(PDFiumEngineTest, OnLeftMouseDownBeforePluginSizeUpdated) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  InitializeEngineResult initialize_result = InitializeEngineWithoutLoading(
      &client, FILE_PATH_LITERAL("rectangles_multi_pages.pdf"));
  ASSERT_TRUE(initialize_result.engine);
  initialize_result.FinishLoading();
  PDFiumEngine& engine = *initialize_result.engine;

  EXPECT_TRUE(engine.HandleInputEvent(blink::WebMouseEvent(
      blink::WebInputEvent::Type::kMouseDown, {0, 0}, {100, 200},
      blink::WebPointerProperties::Button::kLeft, /*click_count_param=*/1,
      blink::WebInputEvent::Modifiers::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests())));
}

TEST_P(PDFiumEngineTest, OnLeftMouseDownAfterPluginSizeUpdated) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  InitializeEngineResult initialize_result = InitializeEngineWithoutLoading(
      &client, FILE_PATH_LITERAL("rectangles_multi_pages.pdf"));
  ASSERT_TRUE(initialize_result.engine);
  initialize_result.FinishLoading();
  PDFiumEngine& engine = *initialize_result.engine;

  engine.PluginSizeUpdated({300, 400});
  EXPECT_TRUE(engine.HandleInputEvent(blink::WebMouseEvent(
      blink::WebInputEvent::Type::kMouseDown, {0, 0}, {100, 200},
      blink::WebPointerProperties::Button::kLeft, /*click_count_param=*/1,
      blink::WebInputEvent::Modifiers::kLeftButtonDown,
      blink::WebInputEvent::GetStaticTimeStampForTests())));
}

TEST_P(PDFiumEngineTest, IncrementalLoadingFeatureDefault) {
  EXPECT_FALSE(TryLoadIncrementally());
}

TEST_P(PDFiumEngineTest, IncrementalLoadingFeatureEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kPdfIncrementalLoading);
  EXPECT_TRUE(TryLoadIncrementally());
}

TEST_P(PDFiumEngineTest, IncrementalLoadingFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(features::kPdfIncrementalLoading);
  EXPECT_FALSE(TryLoadIncrementally());
}

TEST_P(PDFiumEngineTest, GetPageSizeInPoints) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  InitializeEngineResult initialize_result = InitializeEngineWithoutLoading(
      &client, FILE_PATH_LITERAL("variable_page_sizes.pdf"));
  ASSERT_TRUE(initialize_result.engine);
  PDFiumEngine& engine = *initialize_result.engine;

  engine.PluginSizeUpdated({});
  initialize_result.FinishLoading();

  ASSERT_EQ(engine.GetNumberOfPages(), 7);
  EXPECT_THAT(engine.GetPageSizeInPoints(/*page_index=*/0),
              Optional(gfx::SizeF(612.0f, 792.0f)));
  EXPECT_THAT(engine.GetPageSizeInPoints(/*page_index=*/1),
              Optional(gfx::SizeF(595.0f, 842.0f)));
  EXPECT_THAT(engine.GetPageSizeInPoints(/*page_index=*/2),
              Optional(gfx::SizeF(200.0f, 200.0f)));
  EXPECT_THAT(engine.GetPageSizeInPoints(/*page_index=*/3),
              Optional(gfx::SizeF(1000.0f, 200.0f)));
  EXPECT_THAT(engine.GetPageSizeInPoints(/*page_index=*/4),
              Optional(gfx::SizeF(200.0f, 1000.0f)));
  EXPECT_THAT(engine.GetPageSizeInPoints(/*page_index=*/5),
              Optional(gfx::SizeF(1500.0f, 50.0f)));
  EXPECT_THAT(engine.GetPageSizeInPoints(/*page_index=*/6),
              Optional(gfx::SizeF(50.0f, 1500.0f)));
  EXPECT_THAT(engine.GetPageSizeInPoints(/*page_index=*/7), std::nullopt);
}

TEST_P(PDFiumEngineTest, RequestThumbnail) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("rectangles_multi_pages.pdf"));
  ASSERT_TRUE(engine);

  const int num_pages = engine->GetNumberOfPages();
  ASSERT_EQ(5, num_pages);
  ASSERT_EQ(num_pages, CountAvailablePages(*engine));

  // Each page should immediately return a thumbnail.
  for (int i = 0; i < num_pages; ++i) {
    base::MockCallback<SendThumbnailCallback> send_callback;
    EXPECT_CALL(send_callback, Run);
    engine->RequestThumbnail(/*page_index=*/i, /*device_pixel_ratio=*/1,
                             send_callback.Get());
  }
}

TEST_P(PDFiumEngineTest, RequestThumbnailLinearized) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kPdfIncrementalLoading);

  TestClient client(/*use_skia_renderer=*/GetParam());
  InitializeEngineResult initialize_result = InitializeEngineWithoutLoading(
      &client, FILE_PATH_LITERAL("linearized.pdf"));
  ASSERT_TRUE(initialize_result.engine);
  PDFiumEngine& engine = *initialize_result.engine;

  // Load only some pages.
  initialize_result.document_loader->SimulateLoadData(8192);

  // Note: Plugin size chosen so all pages of the document are visible. The
  // engine only updates availability incrementally for visible pages.
  engine.PluginSizeUpdated({1024, 4096});

  const int num_pages = engine.GetNumberOfPages();
  ASSERT_EQ(3, num_pages);
  const int available_pages = CountAvailablePages(engine);
  ASSERT_LT(0, available_pages);
  ASSERT_GT(num_pages, available_pages);

  // Initialize callbacks for first and last pages.
  base::MockCallback<SendThumbnailCallback> first_loaded;
  base::MockCallback<SendThumbnailCallback> last_loaded;

  // When the document is partially loaded, `SendThumbnailCallback` is only run
  // for the loaded page even though `RequestThumbnail()` gets called for both
  // pages.
  EXPECT_CALL(first_loaded, Run);
  engine.RequestThumbnail(/*page_index=*/0, /*device_pixel_ratio=*/1,
                          first_loaded.Get());
  engine.RequestThumbnail(/*page_index=*/num_pages - 1,
                          /*device_pixel_ratio=*/1, last_loaded.Get());

  // Finish loading the document. `SendThumbnailCallback` should be run for the
  // last page.
  EXPECT_CALL(last_loaded, Run);
  initialize_result.FinishLoading();
}

TEST_P(PDFiumEngineTest, HandleInputEventKeyDown) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  EXPECT_CALL(client, DocumentFocusChanged(true));

  blink::WebKeyboardEvent key_down_event(
      blink::WebInputEvent::Type::kKeyDown, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  key_down_event.windows_key_code = ui::VKEY_TAB;
  EXPECT_TRUE(engine->HandleInputEvent(key_down_event));
}

TEST_P(PDFiumEngineTest, HandleInputEventRawKeyDown) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  EXPECT_CALL(client, DocumentFocusChanged(true));

  blink::WebKeyboardEvent raw_key_down_event(
      blink::WebInputEvent::Type::kRawKeyDown,
      blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  raw_key_down_event.windows_key_code = ui::VKEY_TAB;
  EXPECT_TRUE(engine->HandleInputEvent(raw_key_down_event));
}

TEST_P(PDFiumEngineTest, GetPageText) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  static constexpr char16_t kExpectedPageText[] =
      u"Hello, world!\r\nGoodbye, world!";

  EXPECT_EQ(kExpectedPageText, engine->GetPageText(/*page_index=*/0));
  EXPECT_EQ(kExpectedPageText, engine->GetPageText(/*page_index=*/1));
}

TEST_P(PDFiumEngineTest, LinkNavigates) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("link_annots.pdf"));
  ASSERT_TRUE(engine);

  // Plugin size chosen so all pages of the document are visible.
  engine->PluginSizeUpdated({1024, 4096});

  EXPECT_CALL(client,
              NavigateTo("", ui::mojom::WindowOpenDisposition::kCurrentTab));
  constexpr gfx::PointF kMiddlePosition(100, 230);
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateLeftClickWebMouseEventAtPosition(kMiddlePosition)));
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateLeftClickWebMouseUpEventAtPosition(kMiddlePosition)));
}

// Test case for crbug.com/699000
TEST_P(PDFiumEngineTest, LinkDisabledInPrintPreview) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("link_annots.pdf"));
  ASSERT_TRUE(engine);
  EXPECT_CALL(client, IsPrintPreview()).WillRepeatedly(Return(true));

  // Plugin size chosen so all pages of the document are visible.
  engine->PluginSizeUpdated({1024, 4096});

  EXPECT_CALL(client, NavigateTo(_, _)).Times(0);
  constexpr gfx::PointF kMiddlePosition(100, 230);
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateLeftClickWebMouseEventAtPosition(kMiddlePosition)));
  EXPECT_FALSE(engine->HandleInputEvent(
      CreateLeftClickWebMouseUpEventAtPosition(kMiddlePosition)));
}

TEST_P(PDFiumEngineTest, RotateAfterSelectedText) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  // Plugin size chosen so all pages of the document are visible.
  engine->PluginSizeUpdated({1024, 4096});

  EXPECT_THAT(engine->GetSelectedText(), IsEmpty());

  constexpr gfx::PointF kPosition(100, 120);
  EXPECT_TRUE(engine->HandleInputEvent(MouseEventBuilder()
                                           .CreateLeftClickAtPosition(kPosition)
                                           .SetClickCount(2)
                                           .Build()));
  EXPECT_EQ("Goodbye", engine->GetSelectedText());

  DocumentLayout::Options options;
  EXPECT_CALL(client, ProposeDocumentLayout(LayoutWithSize(276, 556)))
      .WillOnce(Return());
  engine->RotateClockwise();
  options.RotatePagesClockwise();
  engine->ApplyDocumentLayout(options);
  EXPECT_EQ("Goodbye", engine->GetSelectedText());

  EXPECT_CALL(client, ProposeDocumentLayout(LayoutWithSize(276, 556)))
      .WillOnce(Return());
  engine->RotateCounterclockwise();
  options.RotatePagesCounterclockwise();
  engine->ApplyDocumentLayout(options);
  EXPECT_EQ("Goodbye", engine->GetSelectedText());
}

TEST_P(PDFiumEngineTest, MultiPagesPdfInTwoUpViewAfterSelectedText) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  // Plugin size chosen so all pages of the document are visible.
  engine->PluginSizeUpdated({1024, 4096});

  EXPECT_THAT(engine->GetSelectedText(), IsEmpty());

  constexpr gfx::PointF kPosition(100, 120);
  EXPECT_TRUE(engine->HandleInputEvent(MouseEventBuilder()
                                           .CreateLeftClickAtPosition(kPosition)
                                           .SetClickCount(2)
                                           .Build()));
  EXPECT_EQ("Goodbye", engine->GetSelectedText());

  DocumentLayout::Options options;
  options.set_page_spread(DocumentLayout::PageSpread::kTwoUpOdd);
  EXPECT_CALL(client, ProposeDocumentLayout(LayoutWithOptions(options)))
      .WillOnce(Return());
  engine->SetDocumentLayout(DocumentLayout::PageSpread::kTwoUpOdd);
  engine->ApplyDocumentLayout(options);
  EXPECT_EQ("Goodbye", engine->GetSelectedText());

  options.set_page_spread(DocumentLayout::PageSpread::kOneUp);
  EXPECT_CALL(client, ProposeDocumentLayout(LayoutWithOptions(options)))
      .WillOnce(Return());
  engine->SetDocumentLayout(DocumentLayout::PageSpread::kOneUp);
  engine->ApplyDocumentLayout(options);
  EXPECT_EQ("Goodbye", engine->GetSelectedText());
}

TEST_P(PDFiumEngineTest, MoveRangeSelectionExtentInvalidBase) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({300, 300});

  // Base is out of page bounds while extent is on "Goodbye" on page 0.
  constexpr gfx::Point kPage0GoodbyePosition(100, 125);
  engine->SetSelectionBase(gfx::Point(-50, -50));
  engine->MoveRangeSelectionExtent(kPage0GoodbyePosition);

  // Selection between "Goodbye" on page 0 and "Goodbye" on page 1.
  constexpr gfx::Point kPage0TextPosition(85, 125);
  constexpr gfx::Point kPage1TextPosition(105, 410);
  engine->SetSelectionBase(kPage0TextPosition);
  engine->MoveRangeSelectionExtent(kPage1TextPosition);

  // Scroll shifts page 0 offscreen so its original viewport position is in the
  // margin (char_index = -1).
  engine->ScrolledToYPosition(250);

  // Drag extent handle on "Goodbye" on page 1 (410 - 250 = 160).
  constexpr gfx::Point kPage1ScrolledTextPosition(105, 160);
  engine->MoveRangeSelectionExtent(kPage1ScrolledTextPosition);
}

TEST_P(PDFiumEngineTest, GetCharUnicode) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());
  ASSERT_EQ(30u, engine->GetCharCount(0));
  ASSERT_EQ(30u, engine->GetCharCount(1));

  // "H" on page 0.
  EXPECT_EQ(72u, engine->GetCharUnicode({0, 0}));
  // "," on page 0.
  EXPECT_EQ(44u, engine->GetCharUnicode({0, 5}));
  // " " on page 1.
  EXPECT_EQ(32u, engine->GetCharUnicode({1, 6}));
  // Line feed on page 1.
  EXPECT_EQ(10u, engine->GetCharUnicode({1, 14}));
}

TEST_P(PDFiumEngineTest, GetScreenRectsForCaret) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());
  ASSERT_EQ(30u, engine->GetCharCount(0));
  ASSERT_EQ(30u, engine->GetCharCount(1));

  constexpr gfx::Rect kExpectedRect1{32, 188, 12, 19};
  constexpr gfx::Rect kExpectedRect2{67, 188, 5, 19};
  constexpr gfx::Rect kExpectedRect3{43, 468, 8, 19};
  EXPECT_THAT(engine->GetScreenRectsForCaret({0, 0}),
              ElementsAre(kExpectedRect1));
  EXPECT_THAT(engine->GetScreenRectsForCaret({0, 5}),
              ElementsAre(kExpectedRect2));
  EXPECT_THAT(engine->GetScreenRectsForCaret({1, 1}),
              ElementsAre(kExpectedRect3));
}

TEST_P(PDFiumEngineTest, GetScreenRectsForCaretBlankPage) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());
  ASSERT_EQ(0u, engine->GetCharCount(0));

  EXPECT_THAT(engine->GetScreenRectsForCaret({0, 0}),
              ElementsAre(gfx::Rect(18, 16, 17, 17)));
}

TEST_P(PDFiumEngineTest, GetScreenRectsForCaretMiniBlankPage) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank_mini.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());
  ASSERT_EQ(0u, engine->GetCharCount(0));

  // Page is too small to fit a caret.
  EXPECT_THAT(engine->GetScreenRectsForCaret({0, 0}), IsEmpty());
}

TEST_P(PDFiumEngineTest, GetTextRunInfoAt) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());
  ASSERT_EQ(30u, engine->GetCharCount(0));

  EXPECT_FALSE(engine->GetTextRunInfoAt({0, 31}).has_value());
  EXPECT_TRUE(engine->GetTextRunInfoAt({0, 10}).has_value());
}

TEST_P(PDFiumEngineTest, GetTextRunInfoAtBlankPage) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());
  ASSERT_EQ(0u, engine->GetCharCount(0));

  EXPECT_FALSE(engine->GetTextRunInfoAt({0, 0}).has_value());
}

TEST_P(PDFiumEngineTest, InvalidateRect) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  EXPECT_CALL(client, Invalidate(gfx::Rect(1, 2, 3, 4)));
  engine->InvalidateRect(gfx::Rect(1, 2, 3, 4));
}

TEST_P(PDFiumEngineTest, IsSynthesizedNewline) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("text_newlines.pdf"));
  ASSERT_TRUE(engine);

  // 'L'.
  EXPECT_FALSE(engine->IsSynthesizedNewline({0, 0}));

  // '\n' non-synthesized.
  EXPECT_FALSE(engine->IsSynthesizedNewline({0, 6}));

  // '\r' non-synthesized.
  EXPECT_FALSE(engine->IsSynthesizedNewline({0, 13}));

  // '\r' synthesized.
  EXPECT_TRUE(engine->IsSynthesizedNewline({0, 21}));

  // '\n' synthesized.
  EXPECT_TRUE(engine->IsSynthesizedNewline({0, 22}));
}

// Paints repeatedly until the engine reports a rect as ready, mimicking the
// progressive painting loop `PdfViewWebPlugin` drives. Returns whether any
// content became ready.
bool PaintUntilReady(PDFiumEngine& engine, const gfx::Rect& rect) {
  SkBitmap image_data;
  image_data.allocN32Pixels(rect.width(), rect.height());

  // Generous but bounded: a small local document finishes in far fewer passes.
  constexpr int kMaxPasses = 100;
  for (int i = 0; i < kMaxPasses; ++i) {
    std::vector<gfx::Rect> ready;
    std::vector<gfx::Rect> pending;
    engine.PrePaint();
    engine.Paint(rect, image_data, ready, pending);
    engine.PostPaint();
    if (!ready.empty()) {
      return true;
    }
  }
  return false;
}

TEST_P(PDFiumEngineTest, OnFirstContentPaintedFiresOnceForAvailablePage) {
  NiceMock<MockTestClient> client(GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("rectangles_multi_pages.pdf"));
  ASSERT_TRUE(engine);

  ON_CALL(client, IsPrintPreview()).WillByDefault(Return(false));

  // Fires once even though painting continues afterwards.
  EXPECT_CALL(client, OnFirstContentPainted()).Times(1);

  // Plugin size chosen so pages of the document are visible.
  constexpr gfx::Rect kPaintRect(0, 0, 343, 1664);
  engine->PluginSizeUpdated(kPaintRect.size());

  ASSERT_TRUE(PaintUntilReady(*engine, kPaintRect));
  ASSERT_TRUE(PaintUntilReady(*engine, kPaintRect));
}

TEST_P(PDFiumEngineTest, OnFirstContentPaintedNotFiredForPrintPreview) {
  NiceMock<MockTestClient> client(GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("rectangles_multi_pages.pdf"));
  ASSERT_TRUE(engine);

  ON_CALL(client, IsPrintPreview()).WillByDefault(Return(true));

  // Print preview is not a startup surface, so it must not report a paint.
  EXPECT_CALL(client, OnFirstContentPainted()).Times(0);

  constexpr gfx::Rect kPaintRect(0, 0, 343, 1664);
  engine->PluginSizeUpdated(kPaintRect.size());

  ASSERT_TRUE(PaintUntilReady(*engine, kPaintRect));
}

TEST_P(PDFiumEngineTest, GetImageBitmap) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("text_with_image.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  // Out-of-bounds page index returns an empty bitmap.
  EXPECT_TRUE(engine->GetImageBitmap(1, 1, kMaxImageDimension).drawsNothing());

  // Non-image object (index 0) and out-of-bounds object index return an empty
  // bitmap.
  EXPECT_TRUE(engine->GetImageBitmap(0, 0, kMaxImageDimension).drawsNothing());
  EXPECT_TRUE(
      engine->GetImageBitmap(0, 1000, kMaxImageDimension).drawsNothing());

  // Valid image object (index 1) has a 49.9x50 PDF transform on a 50x50 image.
  // Uniform scaling by `50 / 49.9` pushes both dimensions just past 50 in
  // float, so PDFium's `ceil()` produces 51x51.
  SkBitmap bitmap = engine->GetImageBitmap(0, 1, kMaxImageDimension);
  EXPECT_FALSE(bitmap.drawsNothing());
  EXPECT_EQ(51, bitmap.width());
  EXPECT_EQ(51, bitmap.height());

  // Smaller `max_image_dimension` downscales the returned bitmap.
  SkBitmap downscaled_bitmap =
      engine->GetImageBitmap(0, 1, /*max_image_dimension=*/25);
  EXPECT_FALSE(downscaled_bitmap.drawsNothing());
  EXPECT_EQ(25, downscaled_bitmap.width());
  EXPECT_EQ(25, downscaled_bitmap.height());
}

TEST_P(PDFiumEngineTest, GetImageBitmapRotatedPage) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("image_transforms.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(4, engine->GetNumberOfPages());

  // Page 3 of `image_transforms.pdf` has `/Rotate 270` and a 100x50 image, so
  // the rendered bitmap is rotated 270 degrees clockwise (50x100).
  SkBitmap bitmap = engine->GetImageBitmap(3, 0, kMaxImageDimension);
  ASSERT_FALSE(bitmap.drawsNothing());
  EXPECT_EQ(50, bitmap.width());
  EXPECT_EQ(100, bitmap.height());
}

INSTANTIATE_TEST_SUITE_P(All, PDFiumEngineTest, testing::Bool());

class PDFiumEngineSelectionTest : public PDFiumEngineTest {
 public:
  PDFiumEngineSelectionTest() : client_(/*use_skia_renderer=*/GetParam()) {}

  void TearDown() override {
    // Reset `engine_` before PDFium gets uninitialized.
    engine_.reset();
    PDFiumEngineTest::TearDown();
  }

  [[nodiscard]] PDFiumEngine* CreateEngine(
      const base::FilePath::CharType* test_filename) {
    engine_ = InitializeEngine(&client_, test_filename);
    if (engine_) {
      // Plugin size chosen so all pages of the document are visible.
      engine_->PluginSizeUpdated({1024, 4096});

      EXPECT_THAT(engine_->GetSelectedText(), IsEmpty());
    }
    return engine_.get();
  }

  // Select from `point1` to `point2` and then select in the reverse order.
  // Only returns one of the two selection results since they should be the
  // same.
  std::string DoForwardBackwardSelections(const gfx::PointF& point1,
                                          const gfx::PointF& point2) {
    EXPECT_TRUE(engine_->HandleInputEvent(
        CreateLeftClickWebMouseEventAtPosition(point1)));
    EXPECT_TRUE(
        engine_->HandleInputEvent(CreateMoveWebMouseEventToPosition(point2)));
    std::string direction1_text = engine_->GetSelectedText();

    EXPECT_TRUE(engine_->HandleInputEvent(
        CreateLeftClickWebMouseEventAtPosition(point2)));
    EXPECT_TRUE(
        engine_->HandleInputEvent(CreateMoveWebMouseEventToPosition(point1)));
    std::string direction2_text = engine_->GetSelectedText();
    EXPECT_EQ(direction1_text, direction2_text);
    return direction1_text;
  }

 private:
  std::unique_ptr<PDFiumEngine> engine_;
  TestClient client_;
};

TEST_P(PDFiumEngineSelectionTest, SelectText) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  EXPECT_TRUE(engine->HasPermission(DocumentPermission::kCopy));

  engine->SelectAll();
  EXPECT_EQ(GetPlatformTextExpectation(kSelectTextExpectedText),
            engine->GetSelectedText());
}

TEST_P(PDFiumEngineSelectionTest, SelectTextBackwards) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  constexpr gfx::PointF kSecondPageBeginPosition(105, 420);
  constexpr gfx::PointF kFirstPageEndPosition(85, 120);
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateLeftClickWebMouseEventAtPosition(kSecondPageBeginPosition)));
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateMoveWebMouseEventToPosition(kFirstPageEndPosition)));

  constexpr char kExpectedText[] = "bye, world!\nHello, world!\nGoodby";
  EXPECT_EQ(GetPlatformTextExpectation(kExpectedText),
            engine->GetSelectedText());
}

// A selection does not start or end between a letter and its combining mark.
TEST_P(PDFiumEngineSelectionTest, SelectTextWithCombiningMark) {
  // The text is "cafe\u0300s ok": an "e" and a combining grave accent, which
  // is drawn above the right half of the "e".
  ASSERT_TRUE(CreateEngine(FILE_PATH_LITERAL("combining_mark.pdf")));

  constexpr gfx::PointF kLeftHalfOfF(107, 115);
  constexpr gfx::PointF kLeftHalfOfE(118, 115);
  constexpr gfx::PointF kRightHalfOfE(129, 115);
  constexpr gfx::PointF kLeftHalfOfS(136, 115);

  EXPECT_EQ("f", DoForwardBackwardSelections(kLeftHalfOfF, kLeftHalfOfE));
  EXPECT_EQ("fe\u0300",
            DoForwardBackwardSelections(kLeftHalfOfF, kRightHalfOfE));
  EXPECT_EQ("e\u0300",
            DoForwardBackwardSelections(kLeftHalfOfE, kRightHalfOfE));
  EXPECT_EQ("e\u0300", DoForwardBackwardSelections(kLeftHalfOfE, kLeftHalfOfS));
  EXPECT_EQ("", DoForwardBackwardSelections(kRightHalfOfE, kLeftHalfOfS));

  // This is on the accent itself: in its left half, but in the right half of
  // the "e" and the accent together.
  constexpr gfx::PointF kLeftHalfOfAccent(127, 105);
  EXPECT_EQ("fe\u0300",
            DoForwardBackwardSelections(kLeftHalfOfF, kLeftHalfOfAccent));
  EXPECT_EQ("", DoForwardBackwardSelections(kLeftHalfOfAccent, kLeftHalfOfS));
}

TEST_P(PDFiumEngineSelectionTest, SelectTextWithCombiningMarkRtl) {
  // The second line is "\u05E9\u05DC\u05D5\u05B9\u05DD", from right to left:
  // the letters shin, lamed, vav and mem, with a combining holam that is drawn
  // above the left part of the vav. The holam on its own has no direction.
  ASSERT_TRUE(CreateEngine(FILE_PATH_LITERAL("combining_mark.pdf")));

  constexpr gfx::PointF kLeftHalfOfShin(125, 182);
  constexpr gfx::PointF kRightHalfOfVav(111, 182);
  constexpr gfx::PointF kLeftHalfOfVav(102, 182);
  constexpr gfx::PointF kRightHalfOfMem(92, 182);

  EXPECT_EQ("\u05DC",
            DoForwardBackwardSelections(kLeftHalfOfShin, kRightHalfOfVav));
  EXPECT_EQ("\u05DC\u05D5\u05B9",
            DoForwardBackwardSelections(kLeftHalfOfShin, kLeftHalfOfVav));
  EXPECT_EQ("\u05D5\u05B9",
            DoForwardBackwardSelections(kRightHalfOfVav, kLeftHalfOfVav));
  EXPECT_EQ("", DoForwardBackwardSelections(kLeftHalfOfVav, kRightHalfOfMem));

  // This is on the holam itself: in its right half, but in the left half of the
  // vav and the holam together.
  constexpr gfx::PointF kRightHalfOfHolam(105, 172);
  EXPECT_EQ("\u05DC\u05D5\u05B9",
            DoForwardBackwardSelections(kLeftHalfOfShin, kRightHalfOfHolam));
  EXPECT_EQ("",
            DoForwardBackwardSelections(kRightHalfOfHolam, kRightHalfOfMem));
}

TEST_P(PDFiumEngineSelectionTest, SelectionBoundingBoxIncludesAllLines) {
  NiceMock<MockTestClient> mock_client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&mock_client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({1024, 4096});

  gfx::Rect last_left;
  gfx::Rect last_right;
  gfx::Rect last_bounding_box;
  ON_CALL(mock_client, SelectionChanged)
      .WillByDefault([&](const gfx::Rect& left, const gfx::Rect& right,
                         const gfx::Rect& bounding_box) {
        last_left = left;
        last_right = right;
        last_bounding_box = bounding_box;
      });

  // Select from the middle of the first line ("world!") to the start of the
  // second line ("Good"), so `last_left.x()` is to the right of the second
  // line's left edge and `last_right.x()` is to the left of the first line's
  // right edge.
  constexpr gfx::PointF kFirstLineMiddle(85, 120);
  constexpr gfx::PointF kSecondLineStart(75, 420);
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateLeftClickWebMouseEventAtPosition(kFirstLineMiddle)));
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateMoveWebMouseEventToPosition(kSecondLineStart)));

  EXPECT_FALSE(last_bounding_box.IsEmpty());
  EXPECT_LT(last_bounding_box.x(), last_left.x());
  EXPECT_GT(last_bounding_box.right(), last_right.x());
}

TEST_P(PDFiumEngineSelectionTest, SelectTextWithCopyRestriction) {
  PDFiumEngine* engine =
      CreateEngine(FILE_PATH_LITERAL("hello_world2_with_copy_restriction.pdf"));
  ASSERT_TRUE(engine);

  // The copy restriction should not affect the text selection hehavior.
  EXPECT_FALSE(engine->HasPermission(DocumentPermission::kCopy));

  engine->SelectAll();
  EXPECT_EQ(GetPlatformTextExpectation(kSelectTextExpectedText),
            engine->GetSelectedText());
}

TEST_P(PDFiumEngineSelectionTest, SelectCroppedText) {
  PDFiumEngine* engine =
      CreateEngine(FILE_PATH_LITERAL("hello_world_cropped.pdf"));
  ASSERT_TRUE(engine);

  engine->SelectAll();
  // 'y' is included because its descender overlaps /CropBox [55 7 190 97].
  constexpr char kExpectedText[] = "world!\ny";
  EXPECT_EQ(GetPlatformTextExpectation(kExpectedText),
            engine->GetSelectedText());
}

TEST_P(PDFiumEngineSelectionTest, SelectActualTextRtl) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("actual_text_rtl.pdf"));
  ASSERT_TRUE(engine);

  engine->SelectAll();
  constexpr char kExpectedText[] = "Hello is שלום\nWater is water מים";
  EXPECT_EQ(GetPlatformTextExpectation(kExpectedText),
            engine->GetSelectedText());
}

TEST_P(PDFiumEngineSelectionTest, SelectTextWithDoubleClick) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  constexpr gfx::PointF kPosition(100, 120);
  SimulateMultiClick(*engine, kPosition, 2);
  EXPECT_EQ("Goodbye", engine->GetSelectedText());
}

TEST_P(PDFiumEngineSelectionTest, GetWordAtPoint) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  // The same position as in SelectTextWithDoubleClick.
  constexpr gfx::PointF kPosition(100, 120);
  std::optional<PDFiumEngine::TextInfo> word =
      engine->GetWordAtPoint(kPosition);
  ASSERT_TRUE(word);
  EXPECT_EQ(u"Goodbye", word->text);
  EXPECT_EQ("Helvetica", word->placement.font_name);
  EXPECT_NEAR(21.3f, word->placement.font_size, 0.1f);
  EXPECT_EQ(gfx::PointF(32, 136), word->placement.baseline_origin);

  // Getting the word does not select it.
  EXPECT_THAT(engine->GetSelectedText(), IsEmpty());

  // The second character of the word gives the same result.
  const std::vector<gfx::Rect> o_rects =
      engine->GetScreenRectsForCaret({0, 16});
  ASSERT_THAT(o_rects, SizeIs(1));
  std::optional<PDFiumEngine::TextInfo> same_word =
      engine->GetWordAtPoint(gfx::PointF(o_rects[0].CenterPoint()));
  ASSERT_TRUE(same_word);
  EXPECT_EQ(u"Goodbye", same_word->text);
  EXPECT_EQ(word->placement.baseline_origin,
            same_word->placement.baseline_origin);

  // A double click selects the same word.
  SimulateMultiClick(*engine, kPosition, 2);
  EXPECT_EQ(base::UTF16ToUTF8(word->text), engine->GetSelectedText());

  // There is no word at punctuation, or where there is no text.
  const std::vector<gfx::Rect> exclamation_mark_rects =
      engine->GetScreenRectsForCaret({0, 12});
  ASSERT_THAT(exclamation_mark_rects, SizeIs(1));
  EXPECT_FALSE(engine->GetWordAtPoint(
      gfx::PointF(exclamation_mark_rects[0].CenterPoint())));
  EXPECT_FALSE(engine->GetWordAtPoint(gfx::PointF(100, 20)));
}

TEST_P(PDFiumEngineSelectionTest, GetWordAtPointZoomed) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  constexpr gfx::PointF kPosition(100, 120);
  std::optional<PDFiumEngine::TextInfo> word =
      engine->GetWordAtPoint(kPosition);
  ASSERT_TRUE(word);

  engine->ZoomUpdated(2.0);
  std::optional<PDFiumEngine::TextInfo> zoomed_word =
      engine->GetWordAtPoint(gfx::ScalePoint(kPosition, 2.0f));
  ASSERT_TRUE(zoomed_word);
  EXPECT_EQ(word->text, zoomed_word->text);
  EXPECT_NEAR(word->placement.font_size * 2, zoomed_word->placement.font_size,
              0.1f);
  EXPECT_NEAR(word->placement.baseline_origin.x() * 2,
              zoomed_word->placement.baseline_origin.x(), 2.0f);
  EXPECT_NEAR(word->placement.baseline_origin.y() * 2,
              zoomed_word->placement.baseline_origin.y(), 2.0f);
}

TEST_P(PDFiumEngineSelectionTest, GetSelectionPlacement) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  EXPECT_FALSE(engine->GetSelectionPlacement());

  // A selected word has the placement that GetWordAtPoint() returns for it.
  constexpr gfx::PointF kPosition(100, 120);
  SimulateMultiClick(*engine, kPosition, 2);
  EXPECT_EQ("Goodbye", engine->GetSelectedText());
  std::optional<PDFiumEngine::TextPlacement> word =
      engine->GetSelectionPlacement();
  ASSERT_TRUE(word);
  EXPECT_EQ("Helvetica", word->font_name);
  EXPECT_NEAR(21.3f, word->font_size, 0.1f);
  EXPECT_EQ(gfx::PointF(32, 136), word->baseline_origin);

  // So does the line that starts with that word.
  SimulateMultiClick(*engine, kPosition, 3);
  EXPECT_EQ("Goodbye, world!", engine->GetSelectedText());
  std::optional<PDFiumEngine::TextPlacement> line =
      engine->GetSelectionPlacement();
  ASSERT_TRUE(line);
  EXPECT_EQ(word->baseline_origin, line->baseline_origin);

  // With several lines selected, the placement is the one of the line the
  // text starts with. That is "Hello, world!", which is in a different font
  // and drawn below the other line.
  engine->SelectAll();
  EXPECT_TRUE(engine->GetSelectedText().starts_with("Hello, world!"));
  std::optional<PDFiumEngine::TextPlacement> all =
      engine->GetSelectionPlacement();
  ASSERT_TRUE(all);
  EXPECT_EQ("Times-Roman", all->font_name);

  const std::vector<gfx::Rect> e_rects = engine->GetScreenRectsForCaret({0, 1});
  ASSERT_THAT(e_rects, SizeIs(1));
  std::optional<PDFiumEngine::TextInfo> hello =
      engine->GetWordAtPoint(gfx::PointF(e_rects[0].CenterPoint()));
  ASSERT_TRUE(hello);
  EXPECT_EQ(u"Hello", hello->text);
  EXPECT_EQ(hello->placement.baseline_origin, all->baseline_origin);
  EXPECT_EQ(hello->placement.font_size, all->font_size);
}

TEST_P(PDFiumEngineSelectionTest, GetSelectionPlacementBackwards) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  // Select from the second page back to the first page, as in
  // SelectTextBackwards. The selection starts on the first page, at "bye".
  constexpr gfx::PointF kSecondPageBeginPosition(105, 420);
  constexpr gfx::PointF kFirstPageEndPosition(85, 120);
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateLeftClickWebMouseEventAtPosition(kSecondPageBeginPosition)));
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateMoveWebMouseEventToPosition(kFirstPageEndPosition)));

  EXPECT_TRUE(engine->GetSelectedText().starts_with("bye, world!"));
  std::optional<PDFiumEngine::TextPlacement> selection =
      engine->GetSelectionPlacement();
  ASSERT_TRUE(selection);
  EXPECT_EQ("Helvetica", selection->font_name);

  // "bye" is on the same line as "Goodbye", right of its start.
  std::optional<PDFiumEngine::TextInfo> word =
      engine->GetWordAtPoint(gfx::PointF(100, 120));
  ASSERT_TRUE(word);
  EXPECT_EQ(word->placement.baseline_origin.y(),
            selection->baseline_origin.y());
  EXPECT_GT(selection->baseline_origin.x(),
            word->placement.baseline_origin.x());
}

TEST_P(PDFiumEngineSelectionTest, SelectTextWithTripleClick) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  constexpr gfx::PointF kPosition(100, 120);
  SimulateMultiClick(*engine, kPosition, 3);
  EXPECT_EQ("Goodbye, world!", engine->GetSelectedText());
}

TEST_P(PDFiumEngineSelectionTest, SelectTextWithFourClicks) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  constexpr gfx::PointF kPosition(100, 120);
  SimulateMultiClick(*engine, kPosition, 4);
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  EXPECT_THAT(engine->GetSelectedText(), IsEmpty());
#else
  EXPECT_EQ("Goodbye, world!", engine->GetSelectedText());
#endif
}

TEST_P(PDFiumEngineSelectionTest, SelectTextFiveClicks) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  constexpr gfx::PointF kPosition(100, 120);
  SimulateMultiClick(*engine, kPosition, 5);
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  EXPECT_EQ("Goodbye", engine->GetSelectedText());
#else
  EXPECT_EQ("Goodbye, world!", engine->GetSelectedText());
#endif
}

TEST_P(PDFiumEngineSelectionTest, SelectTextWithSixClicks) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  constexpr gfx::PointF kPosition(100, 120);
  SimulateMultiClick(*engine, kPosition, 6);
  EXPECT_EQ("Goodbye, world!", engine->GetSelectedText());
}

TEST_P(PDFiumEngineSelectionTest, SelectTextWithMouse) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  EXPECT_TRUE(engine->HandleInputEvent(
      CreateLeftClickWebMouseEventAtPosition(kHelloWorldStartPosition)));

  EXPECT_TRUE(engine->HandleInputEvent(
      CreateMoveWebMouseEventToPosition(kHelloWorldEndPosition)));

  EXPECT_EQ("Goodb", engine->GetSelectedText());
}

#if BUILDFLAG(IS_MAC)
TEST_P(PDFiumEngineSelectionTest, CtrlLeftClickShouldNotSelectTextOnMac) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  // In https://crbug.com/339681892, these are the events PDFiumEngine sees.
  MouseEventBuilder builder;
  builder.CreateLeftClickAtPosition(kHelloWorldStartPosition)
      .SetModifiers(blink::WebInputEvent::Modifiers::kControlKey);
  EXPECT_FALSE(engine->HandleInputEvent(builder.Build()));

  EXPECT_FALSE(engine->HandleInputEvent(
      CreateMoveWebMouseEventToPosition(kHelloWorldEndPosition)));

  EXPECT_EQ("", engine->GetSelectedText());
}
#else
TEST_P(PDFiumEngineSelectionTest, CtrlLeftClickSelectTextOnNonMac) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  MouseEventBuilder builder;
  builder.CreateLeftClickAtPosition(kHelloWorldStartPosition)
      .SetModifiers(blink::WebInputEvent::Modifiers::kControlKey);
  EXPECT_TRUE(engine->HandleInputEvent(builder.Build()));

  EXPECT_TRUE(engine->HandleInputEvent(
      CreateMoveWebMouseEventToPosition(kHelloWorldEndPosition)));

  EXPECT_EQ("Goodb", engine->GetSelectedText());
}
#endif  // BUILDFLAG(IS_MAC)

TEST_P(PDFiumEngineSelectionTest, SelectLinkAreaWithNoText) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("link_annots.pdf"));
  ASSERT_TRUE(engine);

  constexpr gfx::PointF kStartPosition(90, 120);
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateLeftClickWebMouseEventAtPosition(kStartPosition)));

  constexpr gfx::PointF kMiddlePosition(120, 230);
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateMoveWebMouseEventToPosition(kMiddlePosition)));

  constexpr char kExpectedText[] = "Link Annotations - Page 1\nL";
  EXPECT_EQ(GetPlatformTextExpectation(kExpectedText),
            engine->GetSelectedText());

  constexpr gfx::PointF kEndPosition(430, 230);
  EXPECT_FALSE(engine->HandleInputEvent(
      CreateMoveWebMouseEventToPosition(kEndPosition)));

  // This is still `kExpectedText` because of the unit test's uncanny ability to
  // move the mouse to `kEndPosition` in one move.
  EXPECT_EQ(GetPlatformTextExpectation(kExpectedText),
            engine->GetSelectedText());
}

TEST_P(PDFiumEngineSelectionTest, SelectTextOneChar) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  static constexpr gfx::PointF kStartPosition(158, 120);
  static constexpr gfx::PointF kEndPosition(161, 120);
  std::string result =
      DoForwardBackwardSelections(kStartPosition, kEndPosition);
  EXPECT_EQ("r", result);
}

TEST_P(PDFiumEngineSelectionTest, SelectTextTwoChar) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  static constexpr gfx::PointF kStartPosition(158, 120);
  static constexpr gfx::PointF kEndPosition(167, 120);
  std::string result =
      DoForwardBackwardSelections(kStartPosition, kEndPosition);
  EXPECT_EQ("rl", result);
}

TEST_P(PDFiumEngineSelectionTest, SelectTextAcrossLine) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  // Click and drag to the right.
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateLeftClickWebMouseEventAtPosition({159, 120})));
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateMoveWebMouseEventToPosition({159.5f, 120.0f})));
  EXPECT_THAT(engine->GetSelectedText(), IsEmpty());

  EXPECT_TRUE(
      engine->HandleInputEvent(CreateMoveWebMouseEventToPosition({163, 120})));
  EXPECT_EQ("r", engine->GetSelectedText());

  EXPECT_TRUE(
      engine->HandleInputEvent(CreateMoveWebMouseEventToPosition({167, 120})));
  EXPECT_EQ("rl", engine->GetSelectedText());

  EXPECT_TRUE(
      engine->HandleInputEvent(CreateMoveWebMouseEventToPosition({172, 120})));
  EXPECT_EQ("rl", engine->GetSelectedText());

  EXPECT_TRUE(
      engine->HandleInputEvent(CreateMoveWebMouseEventToPosition({176, 120})));
  EXPECT_EQ("rld", engine->GetSelectedText());

  // Click and drag to the left.
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateLeftClickWebMouseEventAtPosition({159.5f, 120.0f})));
  EXPECT_TRUE(
      engine->HandleInputEvent(CreateMoveWebMouseEventToPosition({159, 120})));
  EXPECT_THAT(engine->GetSelectedText(), IsEmpty());

  EXPECT_TRUE(
      engine->HandleInputEvent(CreateMoveWebMouseEventToPosition({146, 120})));
  EXPECT_EQ("o", engine->GetSelectedText());

  EXPECT_TRUE(
      engine->HandleInputEvent(CreateMoveWebMouseEventToPosition({145, 120})));
  EXPECT_EQ("o", engine->GetSelectedText());

  EXPECT_TRUE(
      engine->HandleInputEvent(CreateMoveWebMouseEventToPosition({137, 120})));
  EXPECT_EQ("wo", engine->GetSelectedText());

  EXPECT_TRUE(
      engine->HandleInputEvent(CreateMoveWebMouseEventToPosition({130, 120})));
  EXPECT_EQ("wo", engine->GetSelectedText());
}

TEST_P(PDFiumEngineSelectionTest, SelectTextAcrossLineRtl) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hebrew_mirrored.pdf"));
  ASSERT_TRUE(engine);

  // Click and drag to the right.
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateLeftClickWebMouseEventAtPosition({220, 50})));
  EXPECT_TRUE(
      engine->HandleInputEvent(CreateMoveWebMouseEventToPosition({225, 50})));
  EXPECT_THAT(engine->GetSelectedText(), IsEmpty());

  EXPECT_TRUE(
      engine->HandleInputEvent(CreateMoveWebMouseEventToPosition({230, 50})));
  EXPECT_EQ("י", engine->GetSelectedText());

  EXPECT_TRUE(
      engine->HandleInputEvent(CreateMoveWebMouseEventToPosition({235, 50})));
  EXPECT_EQ("ני", engine->GetSelectedText());

  EXPECT_TRUE(
      engine->HandleInputEvent(CreateMoveWebMouseEventToPosition({240, 50})));
  EXPECT_EQ("בני", engine->GetSelectedText());

  // Click and drag to the left.
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateLeftClickWebMouseEventAtPosition({225, 50})));
  EXPECT_TRUE(
      engine->HandleInputEvent(CreateMoveWebMouseEventToPosition({220, 50})));
  EXPECT_THAT(engine->GetSelectedText(), IsEmpty());

  EXPECT_TRUE(
      engine->HandleInputEvent(CreateMoveWebMouseEventToPosition({215, 50})));
  EXPECT_EQ("מ", engine->GetSelectedText());

  EXPECT_TRUE(
      engine->HandleInputEvent(CreateMoveWebMouseEventToPosition({210, 50})));
  EXPECT_EQ("מי", engine->GetSelectedText());

  EXPECT_TRUE(
      engine->HandleInputEvent(CreateMoveWebMouseEventToPosition({205, 50})));
  EXPECT_EQ("מין", engine->GetSelectedText());
}

TEST_P(PDFiumEngineSelectionTest, SelectTextAcrossEmptyPage) {
  PDFiumEngine* engine = CreateEngine(
      FILE_PATH_LITERAL("multi_page_hello_world_with_empty_page.pdf"));
  ASSERT_TRUE(engine);

  static constexpr gfx::PointF kStartPosition(80, 200);
  static constexpr gfx::PointF kEndPosition(95, 765);
  std::string result =
      DoForwardBackwardSelections(kStartPosition, kEndPosition);
  EXPECT_EQ(GetPlatformTextExpectation("world!\nGoodbye,"), result);

  // Select all.
  engine->SelectAll();
  static constexpr char kExpectedAllSelection[] =
      "Hello, world!\nGoodbye, world!";
  EXPECT_EQ(GetPlatformTextExpectation(kExpectedAllSelection),
            engine->GetSelectedText());
}

TEST_P(PDFiumEngineSelectionTest, SelectTextWithDoubleClickOnEmptyPage) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);

  constexpr gfx::PointF kPosition(100, 100);
  EXPECT_TRUE(engine->HandleInputEvent(MouseEventBuilder()
                                           .CreateLeftClickAtPosition(kPosition)
                                           .SetClickCount(2)
                                           .Build()));
  EXPECT_THAT(engine->GetSelectedText(), IsEmpty());
}

TEST_P(PDFiumEngineSelectionTest, SelectTextWithDoubleClickAtEndOfPage) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  // On the "!" that the page's text ends with. Punctuation is a segment of its
  // own.
  constexpr gfx::PointF kPosition(195, 130);
  EXPECT_TRUE(engine->HandleInputEvent(MouseEventBuilder()
                                           .CreateLeftClickAtPosition(kPosition)
                                           .SetClickCount(2)
                                           .Build()));
  EXPECT_EQ("!", engine->GetSelectedText());
}

TEST_P(PDFiumEngineSelectionTest,
       SelectTextWithDoubleClickAtEndOfPageWithoutIcu) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(features::kPdfIcuWordBreak);

  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  // The same position as in SelectTextWithDoubleClickAtEndOfPage. The old rule
  // selects nothing on a word boundary that is the last character of a page.
  constexpr gfx::PointF kPosition(195, 130);
  EXPECT_TRUE(engine->HandleInputEvent(MouseEventBuilder()
                                           .CreateLeftClickAtPosition(kPosition)
                                           .SetClickCount(2)
                                           .Build()));
  EXPECT_THAT(engine->GetSelectedText(), IsEmpty());
}

// Words are what ICU's word break iterator finds, for a double click and for
// the word at a point.
TEST_P(PDFiumEngineSelectionTest, SelectTextWithDoubleClickWordBoundaries) {
  // The text is these three lines, with a no-break space in "tin can":
  //   Don't pay 3.14 for it
  //   “jam”—kite… naïve
  //   tin can cafés
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("word_boundaries.pdf"));
  ASSERT_TRUE(engine);

  // An apostrophe and a period are part of a word when they are inside it.
  EXPECT_EQ(u"Don't", DoubleClickOnText(*engine, u"Don't", 0));
  EXPECT_EQ(u"Don't", DoubleClickOnText(*engine, u"Don't", 4));
  EXPECT_EQ(u"Don't", WordAtText(*engine, u"Don't", 3));
  EXPECT_EQ(u"Don't", WordAtText(*engine, u"Don't", 4));
  EXPECT_EQ(u"3.14", DoubleClickOnText(*engine, u"3.14", 2));
  EXPECT_EQ(u"3.14", WordAtText(*engine, u"3.14", 2));

  // Punctuation that is not ASCII is not part of a word.
  EXPECT_EQ(u"jam", DoubleClickOnText(*engine, u"jam", 1));
  EXPECT_EQ(u"jam", WordAtText(*engine, u"jam", 1));
  EXPECT_EQ(u"kite", DoubleClickOnText(*engine, u"kite", 0));
  EXPECT_EQ(u"kite", WordAtText(*engine, u"kite", 3));
  EXPECT_EQ(u"“", DoubleClickOnText(*engine, u"“jam", 0));
  EXPECT_EQ(u"", WordAtText(*engine, u"“jam", 0));
  EXPECT_EQ(u"—", DoubleClickOnText(*engine, u"—kite", 0));
  EXPECT_EQ(u"", WordAtText(*engine, u"—kite", 0));

  // Neither is a no-break space.
  EXPECT_EQ(u"tin", DoubleClickOnText(*engine, u"tin", 1));
  EXPECT_EQ(u"tin", WordAtText(*engine, u"tin", 1));
  EXPECT_EQ(u"can", DoubleClickOnText(*engine, u"can caf", 1));
  EXPECT_EQ(u"can", WordAtText(*engine, u"can caf", 1));

  // Letters that are not ASCII are.
  EXPECT_EQ(u"naïve", DoubleClickOnText(*engine, u"naïve", 2));
  EXPECT_EQ(u"cafés", WordAtText(*engine, u"cafés", 3));
}

// Without the feature, a word ends at an ASCII character that is not a letter,
// a digit or an underscore, as it did before ICU found the words.
TEST_P(PDFiumEngineSelectionTest,
       SelectTextWithDoubleClickWordBoundariesWithoutIcu) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(features::kPdfIcuWordBreak);

  // The same file as in SelectTextWithDoubleClickWordBoundaries.
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("word_boundaries.pdf"));
  ASSERT_TRUE(engine);

  // An apostrophe and a period end a word.
  EXPECT_EQ(u"Don", DoubleClickOnText(*engine, u"Don't", 0));
  EXPECT_EQ(u"t", DoubleClickOnText(*engine, u"Don't", 4));
  EXPECT_EQ(u"t", WordAtText(*engine, u"Don't", 4));
  EXPECT_EQ(u"", WordAtText(*engine, u"Don't", 3));
  EXPECT_EQ(u"14", DoubleClickOnText(*engine, u"3.14", 2));
  EXPECT_EQ(u"14", WordAtText(*engine, u"3.14", 2));

  // Punctuation that is not ASCII and no-break spaces do not.
  constexpr char16_t kQuotedWords[] = u"“jam”—kite…";
  EXPECT_EQ(kQuotedWords, DoubleClickOnText(*engine, u"jam", 1));
  EXPECT_EQ(kQuotedWords, WordAtText(*engine, u"kite", 3));
  EXPECT_EQ(kQuotedWords, WordAtText(*engine, u"“jam", 0));
  EXPECT_EQ(u"tin\u00A0can", DoubleClickOnText(*engine, u"tin", 1));
  EXPECT_EQ(u"tin\u00A0can", WordAtText(*engine, u"can caf", 1));

  // Neither do letters that are not ASCII.
  EXPECT_EQ(u"naïve", DoubleClickOnText(*engine, u"naïve", 2));
  EXPECT_EQ(u"cafés", WordAtText(*engine, u"cafés", 3));
}

TEST_P(PDFiumEngineSelectionTest, SelectTextWithNonPrintableCharacter) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("bug_1357385.pdf"));
  ASSERT_TRUE(engine);

  engine->SelectAll();
  EXPECT_EQ("Hello, world!", engine->GetSelectedText());
}

TEST_P(PDFiumEngineSelectionTest, ClearTextSelection) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  // Select text.
  engine->SelectAll();
  EXPECT_EQ(GetPlatformTextExpectation(kSelectTextExpectedText),
            engine->GetSelectedText());

  // Clear selected text.
  engine->ClearTextSelection();
  EXPECT_THAT(engine->GetSelectedText(), IsEmpty());
}

TEST_P(PDFiumEngineSelectionTest, StartExtendAndInvalidateSelectionByChar) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  // Cannot extend selection without starting a selection first.
  engine->ExtendAndInvalidateSelectionByChar({1, 5});
  EXPECT_THAT(engine->GetSelectedText(), IsEmpty());
  EXPECT_FALSE(engine->IsSelecting());

  engine->StartSelection({0, 21});
  EXPECT_THAT(engine->GetSelectedText(), IsEmpty());
  EXPECT_FALSE(engine->IsSelecting());

  engine->ExtendAndInvalidateSelectionByChar({0, 22});
  EXPECT_EQ("e", engine->GetSelectedText());
  EXPECT_TRUE(engine->IsSelecting());

  engine->ExtendAndInvalidateSelectionByChar({1, 5});
  constexpr char kExpectedText[] = "e, world!\nHello";
  EXPECT_EQ(GetPlatformTextExpectation(kExpectedText),
            engine->GetSelectedText());
  EXPECT_TRUE(engine->IsSelecting());

  // Start another selection while one is active. This should be a no-op.
  engine->StartSelection({0, 0});
  EXPECT_EQ(GetPlatformTextExpectation(kExpectedText),
            engine->GetSelectedText());
  EXPECT_TRUE(engine->IsSelecting());
}

INSTANTIATE_TEST_SUITE_P(All, PDFiumEngineSelectionTest, testing::Bool());

using PDFiumEngineDrawSelectionTest = PDFiumDrawSelectionTestBase;

TEST_P(PDFiumEngineDrawSelectionTest, DrawTextSelectionsHelloWorld) {
  constexpr int kPageIndex = 0;
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  // Update the plugin size so that all the text is visible by
  // `SelectionChangeInvalidator`.
  engine->PluginSizeUpdated({500, 500});

  EXPECT_THAT(engine->GetSelectedText(), IsEmpty());
  DrawAndExpectBlank(*engine, kPageIndex,
                     /*expected_visible_page_size=*/gfx::Size(266, 266));

  SetSelection(*engine, /*start_page_index=*/kPageIndex, /*start_char_index=*/1,
               /*end_page_index=*/kPageIndex, /*end_char_index=*/2);
  EXPECT_EQ("e", engine->GetSelectedText());
  DrawSelectionAndCompareWithPlatformExpectations(
      *engine, kPageIndex, "hello_world_selection_1.png");

  SetSelection(*engine, /*start_page_index=*/kPageIndex, /*start_char_index=*/0,
               /*end_page_index=*/kPageIndex, /*end_char_index=*/3);
  EXPECT_EQ("Hel", engine->GetSelectedText());
  DrawSelectionAndCompareWithPlatformExpectations(
      *engine, kPageIndex, "hello_world_selection_2.png");

  SetSelection(*engine, /*start_page_index=*/kPageIndex, /*start_char_index=*/0,
               /*end_page_index=*/kPageIndex, /*end_char_index=*/6);
  EXPECT_EQ("Hello,", engine->GetSelectedText());
  DrawSelectionAndCompareWithPlatformExpectations(
      *engine, kPageIndex, "hello_world_selection_3.png");
}

TEST_P(PDFiumEngineDrawSelectionTest, DrawTextSelectionsMultipage) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  // Update the plugin size so that all the text is visible by
  // `SelectionChangeInvalidator`.
  engine->PluginSizeUpdated({500, 1000});

  // Select text across pages.
  // - Page 0 selection starts at "Goodbye, world!" (char index 15).
  // - Page 1 selection ends at "Hello, world!" (char index 13).
  SetSelection(*engine, /*start_page_index=*/0, /*start_char_index=*/15,
               /*end_page_index=*/1, /*end_char_index=*/13);
  EXPECT_EQ(GetPlatformTextExpectation("Goodbye, world!\nHello, world!"),
            engine->GetSelectedText());

  DrawSelectionAndCompareWithPlatformExpectations(
      *engine, /*page_index=*/0, "hello_world_multipage_selection_page0.png");
  DrawSelectionAndCompare(*engine, /*page_index=*/1,
                          "hello_world_multipage_selection_page1.png");
}

TEST_P(PDFiumEngineDrawSelectionTest, DrawTextSelectionsBigtableMicro) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("bigtable_micro.pdf"));
  ASSERT_TRUE(engine);

  // Update the plugin size so that all the text is visible by
  // `SelectionChangeInvalidator`.
  engine->PluginSizeUpdated({500, 500});

  engine->SelectAll();
  EXPECT_EQ("{fay,jeff,sanjay,wilsonh,kerr,m3b,tushar,k es,gruber}@google.com",
            engine->GetSelectedText());
  DrawSelectionAndCompareWithPlatformExpectations(
      *engine, /*page_index=*/0, "bigtable_micro_selection.png");
}

// A block highlight is drawn exactly like a selection of the same text, so the
// selection expectations are reused.
TEST_P(PDFiumEngineDrawSelectionTest, DrawBlockHighlightLikeSelection) {
  constexpr int kPageIndex = 0;
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({500, 500});

  engine->SetBlockHighlight({kPageIndex, 0}, {kPageIndex, 3});

  // The selection isn't changed.
  EXPECT_THAT(engine->GetSelectedText(), IsEmpty());
  DrawSelectionAndCompareWithPlatformExpectations(
      *engine, kPageIndex, "hello_world_selection_2.png");
}

TEST_P(PDFiumEngineDrawSelectionTest, DrawBlockHighlightBackward) {
  constexpr int kPageIndex = 0;
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({500, 500});

  engine->SetBlockHighlight({kPageIndex, 3}, {kPageIndex, 0});

  DrawSelectionAndCompareWithPlatformExpectations(
      *engine, kPageIndex, "hello_world_selection_2.png");
}

TEST_P(PDFiumEngineDrawSelectionTest, DrawBlockHighlightMultipage) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({500, 1000});

  engine->SetBlockHighlight({0, 15}, {1, 13});

  DrawSelectionAndCompareWithPlatformExpectations(
      *engine, /*page_index=*/0, "hello_world_multipage_selection_page0.png");
  DrawSelectionAndCompare(*engine, /*page_index=*/1,
                          "hello_world_multipage_selection_page1.png");
}

TEST_P(PDFiumEngineDrawSelectionTest, DrawBlockHighlightSameAsSelection) {
  constexpr int kPageIndex = 0;
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({500, 500});

  // The selection and the highlight are the same text. The highlight isn't
  // drawn on top of the selection, so it looks the same as only selecting the
  // text, rather than darker.
  SetSelection(*engine, /*start_page_index=*/kPageIndex, /*start_char_index=*/0,
               /*end_page_index=*/kPageIndex, /*end_char_index=*/3);
  engine->SetBlockHighlight({kPageIndex, 0}, {kPageIndex, 3});

  EXPECT_EQ("Hel", engine->GetSelectedText());
  DrawSelectionAndCompareWithPlatformExpectations(
      *engine, kPageIndex, "hello_world_selection_2.png");
}

TEST_P(PDFiumEngineDrawSelectionTest, DrawBlockHighlightContainingSelection) {
  constexpr int kPageIndex = 0;
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({500, 500});

  // The highlight contains the selection, as when Reading mode highlights the
  // whole block containing the selection. The highlight isn't drawn on top of
  // the selection, so it looks the same as only highlighting the block.
  SetSelection(*engine, /*start_page_index=*/kPageIndex, /*start_char_index=*/1,
               /*end_page_index=*/kPageIndex, /*end_char_index=*/2);
  engine->SetBlockHighlight({kPageIndex, 0}, {kPageIndex, 3});

  EXPECT_EQ("e", engine->GetSelectedText());
  DrawSelectionAndCompareWithPlatformExpectations(
      *engine, kPageIndex, "hello_world_selection_2.png");
}

TEST_P(PDFiumEngineDrawSelectionTest, ClearBlockHighlight) {
  constexpr int kPageIndex = 0;
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({500, 500});
  engine->SetBlockHighlight({kPageIndex, 0}, {kPageIndex, 3});

  engine->ClearBlockHighlight();

  DrawAndExpectBlank(*engine, kPageIndex,
                     /*expected_visible_page_size=*/gfx::Size(266, 266));
}

TEST_P(PDFiumEngineDrawSelectionTest, EmptyBlockHighlightClearsBlockHighlight) {
  constexpr int kPageIndex = 0;
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({500, 500});
  engine->SetBlockHighlight({kPageIndex, 0}, {kPageIndex, 3});

  engine->SetBlockHighlight({kPageIndex, 2}, {kPageIndex, 2});

  DrawAndExpectBlank(*engine, kPageIndex,
                     /*expected_visible_page_size=*/gfx::Size(266, 266));
}

TEST_P(PDFiumEngineDrawSelectionTest, DrawBlockHighlightAfterRotation) {
  constexpr int kPageIndex = 0;
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({500, 500});
  engine->SetBlockHighlight({kPageIndex, 0}, {kPageIndex, 3});
  // Drawing caches the screen rects of the ranges.
  gfx::Rect before_bounds =
      GetNonWhiteBounds(DrawVisibleSelections(*engine, kPageIndex));
  ASSERT_FALSE(before_bounds.IsEmpty());

  // Rotating doesn't change the scroll position or the zoom, so the block
  // highlight must not be drawn with the screen rects cached before rotating.
  DocumentLayout::Options options;
  options.RotatePagesClockwise();
  engine->RotateClockwise();
  engine->ApplyDocumentLayout(options);

  gfx::Rect after_bounds =
      GetNonWhiteBounds(DrawVisibleSelections(*engine, kPageIndex));
  EXPECT_FALSE(after_bounds.IsEmpty());
  EXPECT_FALSE(before_bounds.Intersects(after_bounds));
}

TEST_P(PDFiumEngineDrawSelectionTest, BlockHighlightOutOfBoundsDoesNothing) {
  constexpr int kPageIndex = 0;
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({500, 500});

  // There are only 2 pages.
  engine->SetBlockHighlight({kPageIndex, 0}, {2, 0});
  // Past the end of the page's text.
  engine->SetBlockHighlight({kPageIndex, 0}, {kPageIndex, 1000});

  DrawAndExpectBlank(*engine, kPageIndex,
                     /*expected_visible_page_size=*/gfx::Size(266, 266));
}

INSTANTIATE_TEST_SUITE_P(All, PDFiumEngineDrawSelectionTest, testing::Bool());

using PDFiumEngineDeathTest = PDFiumEngineTest;

TEST_P(PDFiumEngineDeathTest, RequestThumbnailRedundant) {
  GTEST_FLAG_SET(death_test_style, "threadsafe");
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kPdfIncrementalLoading);

  TestClient client(/*use_skia_renderer=*/GetParam());
  InitializeEngineResult initialize_result = InitializeEngineWithoutLoading(
      &client, FILE_PATH_LITERAL("linearized.pdf"));
  ASSERT_TRUE(initialize_result.engine);
  PDFiumEngine& engine = *initialize_result.engine;

  // Load only some pages.
  initialize_result.document_loader->SimulateLoadData(8192);

  // Twice request a thumbnail for the second page, which is not loaded. The
  // second call should crash.
  base::MockCallback<SendThumbnailCallback> mock_callback;
  engine.RequestThumbnail(/*page_index=*/1, /*device_pixel_ratio=*/1,
                          mock_callback.Get());
  EXPECT_DCHECK_DEATH(engine.RequestThumbnail(
      /*page_index=*/1, /*device_pixel_ratio=*/1, mock_callback.Get()));
}

INSTANTIATE_TEST_SUITE_P(All, PDFiumEngineDeathTest, testing::Bool());

class PDFiumEnginePageMutationTest : public PDFiumEngineTest {
 protected:
  using ProgressivePaint = PDFiumEngine::ProgressivePaint;

  FPDF_FORMHANDLE GetFormHandle(PDFiumEngine* engine) { return engine->form(); }

  FPDF_DOCUMENT GetDoc(PDFiumEngine* engine) { return engine->doc(); }

  void InvalidateAllPages(PDFiumEngine* engine) {
    engine->InvalidateAllPages();
  }

  void LoadPageSizes(PDFiumEngine* engine,
                     const DocumentLayout::Options& options) {
    engine->LoadPageSizes(options);
  }

  int GetVisiblePageIndex(PDFiumEngine* engine, FPDF_PAGE page) {
    return engine->GetVisiblePageIndex(page);
  }

  const std::vector<uint32_t>& GetVisiblePages(PDFiumEngine* engine) const {
    return engine->visible_pages_;
  }

  base::WeakPtr<ProgressivePaint> StartPaint(PDFiumEngine* engine,
                                             uint32_t page_index,
                                             const gfx::Rect& dirty) {
    return engine->StartPaint(page_index, dirty);
  }

  bool ContinuePaint(PDFiumEngine* engine,
                     base::WeakPtr<ProgressivePaint> paint,
                     SkBitmap& image_data) {
    return engine->ContinuePaint(std::move(paint), image_data);
  }

  bool FinishPaint(PDFiumEngine* engine,
                   base::WeakPtr<ProgressivePaint> paint,
                   SkBitmap& image_data) {
    return engine->FinishPaint(std::move(paint), image_data);
  }

  base::WeakPtr<ProgressivePaint> GetProgressiveForPage(
      PDFiumEngine* engine,
      uint32_t page_index) const {
    return engine->GetProgressiveForPage(page_index);
  }

  bool IsPageScheduledForPaint(const PDFiumEngine* engine,
                               uint32_t page_index) const {
    return engine->IsPageScheduledForPaint(page_index);
  }

  std::vector<gfx::Rect> CancelPaints(PDFiumEngine* engine) {
    return engine->CancelPaints();
  }

  void SetLastFocusedPage(PDFiumEngine* engine, int page_index) {
    engine->last_focused_page_ = page_index;
  }

  void ForEachPage(PDFiumEngine* engine,
                   base::FunctionRef<void(PDFiumPage*)> callback) {
    engine->ForEachPage(callback);
  }

  bool ForEachPageUntilTrue(PDFiumEngine* engine,
                            base::FunctionRef<bool(PDFiumPage*)> callback) {
    return engine->ForEachPageUntilTrue(callback);
  }
};

// Simulates an XFA page deletion when handling a char event.
TEST_P(PDFiumEnginePageMutationTest, PageCountShrinkOnHandleInputEvent) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());
  ASSERT_TRUE(GetFormHandle(engine.get()));

  bool test_triggered = false;
  bool in_on_char = false;

  // Invalidate() is called during form changes.
  EXPECT_CALL(client, Invalidate(_)).WillRepeatedly([&](const gfx::Rect& rect) {
    if (in_on_char && !test_triggered) {
      test_triggered = true;
      FPDFPage_Delete(GetDoc(engine.get()), 1);
      InvalidateAllPages(engine.get());
    }
  });

  engine->PluginSizeUpdated({1024, 4096});

  // Put focus on an annotation on page 2.
  {
    constexpr int kPageIndex = 1;
    constexpr int kAnnotIndex = 0;
    PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);
    ScopedFPDFAnnotation annot(FPDFPage_GetAnnot(page.GetPage(), kAnnotIndex));
    ASSERT_TRUE(annot);
    engine->UpdateFocus(/*has_focus=*/true);
    ASSERT_TRUE(FORM_SetFocusedAnnot(GetFormHandle(engine.get()), annot.get()));
    SetLastFocusedPage(engine.get(), kPageIndex);
  }

  // Trigger OnChar() on page 2. This executes FORM_OnChar().
  blink::WebKeyboardEvent char_event(
      blink::WebInputEvent::Type::kChar, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  char_event.text[0] = 'a';

  // HandleInputEvent() should complete without crashing.
  in_on_char = true;
  engine->HandleInputEvent(char_event);
  in_on_char = false;

  EXPECT_TRUE(test_triggered);
}

TEST_P(PDFiumEnginePageMutationTest, DeferPageDestructionWithPreventer) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());

  {
    // Get page 2.
    constexpr int kPageIndex = 1;
    PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);
    PDFiumPage::ScopedPageUnloadPreventer preventer(&page);

    // Delete page 2 in the document.
    FPDFPage_Delete(GetDoc(engine.get()), kPageIndex);

    // Trigger a layout update. Since the preventer is active, page 2's
    // destruction must be deferred.
    InvalidateAllPages(engine.get());

    // Page 2 is removed from engine's active pages list.
    EXPECT_EQ(1, engine->GetNumberOfPages());

    // `preventer` is still holding a raw pointer to `page`. `page` should be
    // kept alive, and its destruction should be deferred. This should complete
    // without crashing.
  }
}

TEST_P(PDFiumEnginePageMutationTest, ForEachPage) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());

  int visited_count = 0;
  ForEachPage(engine.get(), [&](PDFiumPage* page) {
    EXPECT_TRUE(page);
    ++visited_count;
  });
  EXPECT_EQ(2, visited_count);
}

TEST_P(PDFiumEnginePageMutationTest, ForEachPageUntilTrue) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());

  int visited_count = 0;
  const bool stopped_early =
      ForEachPageUntilTrue(engine.get(), [&](PDFiumPage* page) {
        EXPECT_TRUE(page);
        ++visited_count;
        return true;
      });
  EXPECT_TRUE(stopped_early);
  EXPECT_EQ(1, visited_count);

  visited_count = 0;
  const bool completed_all =
      ForEachPageUntilTrue(engine.get(), [&](PDFiumPage* page) {
        EXPECT_TRUE(page);
        ++visited_count;
        return false;
      });
  EXPECT_FALSE(completed_all);
  EXPECT_EQ(2, visited_count);
}

TEST_P(PDFiumEnginePageMutationTest, ForEachPageMidIterationPageDeletion) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());

  int visited_count = 0;
  ForEachPage(engine.get(), [&](PDFiumPage* page) {
    ++visited_count;
    if (visited_count == 1) {
      // Delete page 2 in the document and update layout mid-iteration.
      FPDFPage_Delete(GetDoc(engine.get()), 1);
      InvalidateAllPages(engine.get());
    }
  });

  // Iteration should complete safely without crashing or accessing deleted
  // page.
  EXPECT_EQ(1, visited_count);
}

TEST_P(PDFiumEnginePageMutationTest, CancelPaintsDoesNotLoadPage) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());
  ASSERT_FALSE(GetPDFiumPage(*engine, 0).page());

  constexpr gfx::Rect kDirtyRect(0, 0, 100, 100);
  StartPaint(engine.get(), 0, kDirtyRect);
  EXPECT_THAT(CancelPaints(engine.get()), ElementsAre(kDirtyRect));
  EXPECT_FALSE(GetPDFiumPage(*engine, 0).page());
}

TEST_P(PDFiumEnginePageMutationTest, PostPaintDoesNotLoadPage) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());
  ASSERT_FALSE(GetPDFiumPage(*engine, 0).page());

  StartPaint(engine.get(), 0, gfx::Rect(0, 0, 100, 100));
  engine->PostPaint();
  EXPECT_FALSE(GetPDFiumPage(*engine, 0).page());
  EXPECT_TRUE(CancelPaints(engine.get()).empty());
}

TEST_P(PDFiumEnginePageMutationTest, CancelPaintsAndPostPaintOutOfBounds) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());

  constexpr gfx::Rect kDirtyRect(0, 0, 100, 100);
  StartPaint(engine.get(), 1, kDirtyRect);

  // Shrink `pages_` without canceling paints first, leaving an out-of-bounds
  // page index in `progressive_paints_`.
  FPDFPage_Delete(GetDoc(engine.get()), 1);
  engine->RotateClockwise();
  ASSERT_EQ(1, engine->GetNumberOfPages());

  engine->PostPaint();
  EXPECT_TRUE(CancelPaints(engine.get()).empty());

  // Also test `CancelPaints()` directly with an out-of-bounds page index.
  StartPaint(engine.get(), 1, kDirtyRect);
  EXPECT_THAT(CancelPaints(engine.get()), ElementsAre(kDirtyRect));
}

TEST_P(PDFiumEnginePageMutationTest, GetVisiblePageIndexDoesNotLoadPages) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());

  engine->PluginSizeUpdated({1024, 4096});
  ASSERT_TRUE(engine->IsPageVisible(0));
  ASSERT_TRUE(engine->IsPageVisible(1));
  // `SetCurrentPage(0)` loads page 0; unload it so an earlier visible page is
  // unloaded before looking up page 1.
  ASSERT_TRUE(GetPDFiumPage(*engine, 0).Unload());
  ASSERT_FALSE(GetPDFiumPage(*engine, 0).page());

  // Load only page 1; looking it up must not load page 0.
  FPDF_PAGE page1 = GetPDFiumPage(*engine, 1).GetPage();
  ASSERT_TRUE(page1);
  EXPECT_EQ(1, GetVisiblePageIndex(engine.get(), page1));
  EXPECT_FALSE(GetPDFiumPage(*engine, 0).page());
  EXPECT_EQ(-1, GetVisiblePageIndex(engine.get(), nullptr));
  EXPECT_FALSE(GetPDFiumPage(*engine, 0).page());
}

TEST_P(PDFiumEnginePageMutationTest, LoadPageSizesPrunesVisiblePages) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());

  engine->PluginSizeUpdated({1024, 4096});
  ASSERT_THAT(GetVisiblePages(engine.get()), ElementsAre(0, 1));

  // Deleting page 1 and calling `LoadPageSizes()` directly should prune
  // out-of-bounds indices from `visible_pages_` immediately.
  FPDFPage_Delete(GetDoc(engine.get()), 1);
  LoadPageSizes(engine.get(), DocumentLayout::Options());
  ASSERT_EQ(1, engine->GetNumberOfPages());
  EXPECT_THAT(GetVisiblePages(engine.get()), ElementsAre(0));
  EXPECT_TRUE(engine->IsPageVisible(0));
  EXPECT_FALSE(engine->IsPageVisible(1));

  // Deleting the remaining page should empty `visible_pages_`.
  FPDFPage_Delete(GetDoc(engine.get()), 0);
  LoadPageSizes(engine.get(), DocumentLayout::Options());
  ASSERT_EQ(0, engine->GetNumberOfPages());
  EXPECT_THAT(GetVisiblePages(engine.get()), IsEmpty());
  EXPECT_FALSE(engine->IsPageVisible(0));
}

TEST_P(PDFiumEnginePageMutationTest, InvalidateAllPagesWithZeroPages) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());

  engine->PluginSizeUpdated({1024, 4096});
  ASSERT_THAT(GetVisiblePages(engine.get()), ElementsAre(0, 1));

  // Delete all pages and trigger `InvalidateAllPages()`. Even though
  // `CalculateVisiblePages()` returns early when `pages_` is empty,
  // `LoadPageSizes()` must still have cleared `visible_pages_`.
  FPDFPage_Delete(GetDoc(engine.get()), 1);
  FPDFPage_Delete(GetDoc(engine.get()), 0);
  InvalidateAllPages(engine.get());
  ASSERT_EQ(0, engine->GetNumberOfPages());
  EXPECT_THAT(GetVisiblePages(engine.get()), IsEmpty());
}

TEST_P(PDFiumEnginePageMutationTest, ProgressivePaintWeakPtrInvalidation) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());

  constexpr gfx::Rect kDirtyRect(0, 0, 100, 100);
  EXPECT_FALSE(IsPageScheduledForPaint(engine.get(), 0));
  EXPECT_FALSE(GetProgressiveForPage(engine.get(), 0));

  base::WeakPtr<ProgressivePaint> paint =
      StartPaint(engine.get(), 0, kDirtyRect);
  ASSERT_TRUE(paint);
  EXPECT_TRUE(IsPageScheduledForPaint(engine.get(), 0));
  EXPECT_EQ(paint.get(), GetProgressiveForPage(engine.get(), 0).get());

  // Cancelling paints destroys `ProgressivePaint` and invalidates `WeakPtr`s.
  EXPECT_THAT(CancelPaints(engine.get()), ElementsAre(kDirtyRect));
  EXPECT_FALSE(paint);
  EXPECT_FALSE(IsPageScheduledForPaint(engine.get(), 0));
  EXPECT_FALSE(GetProgressiveForPage(engine.get(), 0));

  // Unpainted entries discarded by `PostPaint()` also invalidate `WeakPtr`s.
  paint = StartPaint(engine.get(), 0, kDirtyRect);
  ASSERT_TRUE(paint);
  engine->PostPaint();
  EXPECT_FALSE(paint);
  EXPECT_FALSE(IsPageScheduledForPaint(engine.get(), 0));

  // Completing a paint via `ContinuePaint()` + `FinishPaint()` removes the
  // entry and invalidates the `WeakPtr`.
  engine->PluginSizeUpdated({1024, 4096});
  SkBitmap image_data;
  image_data.allocN32Pixels(1024, 4096);
  paint = StartPaint(engine.get(), 0, engine->GetPageScreenRect(0));
  ASSERT_TRUE(paint);
  ASSERT_TRUE(ContinuePaint(engine.get(), paint, image_data));
  ASSERT_TRUE(paint);
  EXPECT_TRUE(FinishPaint(engine.get(), paint, image_data));
  EXPECT_FALSE(paint);
  EXPECT_FALSE(IsPageScheduledForPaint(engine.get(), 0));

  // `FinishPaint()` with an already-invalidated `WeakPtr` safely returns false.
  EXPECT_FALSE(FinishPaint(engine.get(), paint, image_data));

  // Invalidating all pages after `ContinuePaint()` (while `ProgressivePaint`
  // owns its bitmap/render state) destroys the pending paint, invalidates the
  // `WeakPtr`, and causes `FinishPaint()` to return false.
  paint = StartPaint(engine.get(), 0, engine->GetPageScreenRect(0));
  ASSERT_TRUE(paint);
  ASSERT_TRUE(ContinuePaint(engine.get(), paint, image_data));
  ASSERT_TRUE(paint);
  InvalidateAllPages(engine.get());
  EXPECT_FALSE(paint);
  EXPECT_FALSE(IsPageScheduledForPaint(engine.get(), 0));
  EXPECT_FALSE(FinishPaint(engine.get(), paint, image_data));
}

INSTANTIATE_TEST_SUITE_P(All, PDFiumEnginePageMutationTest, testing::Bool());

class PDFiumEngineTabbingTest : public PDFiumTestBase {
 public:
  PDFiumEngineTabbingTest() = default;
  ~PDFiumEngineTabbingTest() override = default;
  PDFiumEngineTabbingTest(const PDFiumEngineTabbingTest&) = delete;
  PDFiumEngineTabbingTest& operator=(const PDFiumEngineTabbingTest&) = delete;

  bool HandleTabEvent(PDFiumEngine* engine, int modifiers) {
    return engine->HandleTabEvent(modifiers);
  }

  PDFiumEngine::FocusElementType GetFocusedElementType(PDFiumEngine* engine) {
    return engine->focus_element_type_;
  }

  int GetLastFocusedPage(PDFiumEngine* engine) {
    return engine->last_focused_page_;
  }

  PDFiumEngine::FocusElementType GetLastFocusedElementType(
      PDFiumEngine* engine) {
    return engine->last_focused_element_type_;
  }

  int GetLastFocusedAnnotationIndex(PDFiumEngine* engine) {
    return engine->last_focused_annot_index_;
  }

  PDFiumEngineClient::FocusFieldType FormFocusFieldType(PDFiumEngine* engine) {
    return engine->focus_field_type_;
  }

  size_t GetSelectionSize(PDFiumEngine* engine) {
    return engine->selection_.size();
  }

  void ScrollFocusedAnnotationIntoView(PDFiumEngine* engine) {
    engine->ScrollFocusedAnnotationIntoView();
  }
};

TEST_P(PDFiumEngineTabbingTest, LinkUnderCursor) {
  /*
   * Document structure
   * Document
   * ++ Page 1
   * ++++ Widget annotation
   * ++++ Widget annotation
   * ++++ Highlight annotation
   * ++++ Link annotation
   */
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("annots.pdf"));
  ASSERT_TRUE(engine);

  // Tab to right before the first non-link annotation.
  EXPECT_CALL(client, DocumentFocusChanged(true));
  ASSERT_TRUE(HandleTabEvent(engine.get(), /*modifiers=*/0));

  // Tab through non-link annotations and validate link under cursor.
  {
    InSequence sequence;
    EXPECT_CALL(client, SetLinkUnderCursor(""));
    EXPECT_CALL(client, DocumentFocusChanged(false));
    EXPECT_CALL(client, SetLinkUnderCursor("")).Times(2);
  }

  for (int i = 0; i < 3; i++) {
    ASSERT_TRUE(HandleTabEvent(engine.get(), /*modifiers=*/0));
  }

  // Tab to Link annotation.
  EXPECT_CALL(client, SetLinkUnderCursor("https://www.google.com/"));
  ASSERT_TRUE(HandleTabEvent(engine.get(), /*modifiers=*/0));

  // Tab to previous annotation.
  EXPECT_CALL(client, SetLinkUnderCursor(""));
  ASSERT_TRUE(
      HandleTabEvent(engine.get(), blink::WebInputEvent::Modifiers::kShiftKey));
}

// Test case for crbug.com/1088296
TEST_P(PDFiumEngineTabbingTest, LinkUnderCursorAfterTabAndRightClick) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("annots.pdf"));
  ASSERT_TRUE(engine);

  // Ensure the plugin has a pre-determined size, to enable the hit tests below.
  engine->PluginSizeUpdated({612, 792});

  // Tab to right before the first non-link annotation.
  EXPECT_CALL(client, DocumentFocusChanged(true));
  ASSERT_TRUE(HandleTabEvent(engine.get(), /*modifiers=*/0));

  // Tab through non-link annotations and validate link under cursor.
  {
    InSequence sequence;
    EXPECT_CALL(client, SetLinkUnderCursor(""));
    EXPECT_CALL(client, DocumentFocusChanged(false));
  }

  ASSERT_TRUE(HandleTabEvent(engine.get(), /*modifiers=*/0));
  EXPECT_CALL(client, SetLinkUnderCursor(""));
  ASSERT_TRUE(HandleTabEvent(engine.get(), /*modifiers=*/0));
  EXPECT_CALL(client, SetLinkUnderCursor(""));
  ASSERT_TRUE(HandleTabEvent(engine.get(), /*modifiers=*/0));

  // Tab to Link annotation.
  EXPECT_CALL(client, SetLinkUnderCursor("https://www.google.com/"));
  ASSERT_TRUE(HandleTabEvent(engine.get(), /*modifiers=*/0));

  // Right click somewhere far away should reset the link.
  constexpr gfx::PointF kOffScreenPosition(0, 0);
  EXPECT_CALL(client, SetLinkUnderCursor(""));
  EXPECT_FALSE(engine->HandleInputEvent(
      CreateRightClickWebMouseEventAtPosition(kOffScreenPosition)));

  // Right click on the link should set it again.
  constexpr gfx::PointF kLinkPosition(170, 595);
  EXPECT_CALL(client, SetLinkUnderCursor("https://www.google.com/"));
  EXPECT_FALSE(engine->HandleInputEvent(
      CreateRightClickWebMouseEventAtPosition(kLinkPosition)));
}

TEST_P(PDFiumEngineTabbingTest, TabbingSupportedAnnots) {
  /*
   * Document structure
   * Document
   * ++ Page 1
   * ++++ Widget annotation
   * ++++ Widget annotation
   * ++++ Highlight annotation
   * ++++ Link annotation
   */
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("annots.pdf"));
  ASSERT_TRUE(engine);

  ASSERT_EQ(1, engine->GetNumberOfPages());

  ASSERT_EQ(PDFiumEngine::FocusElementType::kNone,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(-1, GetLastFocusedPage(engine.get()));

  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kDocument,
            GetFocusedElementType(engine.get()));

  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(0, GetLastFocusedPage(engine.get()));

  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(0, GetLastFocusedPage(engine.get()));

  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(0, GetLastFocusedPage(engine.get()));

  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(0, GetLastFocusedPage(engine.get()));

  ASSERT_FALSE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kNone,
            GetFocusedElementType(engine.get()));
}

TEST_P(PDFiumEngineTabbingTest, TabbingForward) {
  /*
   * Document structure
   * Document
   * ++ Page 1
   * ++++ Annotation
   * ++++ Annotation
   * ++ Page 2
   * ++++ Annotation
   */
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);

  ASSERT_EQ(2, engine->GetNumberOfPages());

  static constexpr bool kExpectedFocusState[] = {true, false};
  {
    InSequence sequence;
    for (auto focused : kExpectedFocusState) {
      EXPECT_CALL(client, DocumentFocusChanged(focused));
    }
  }

  ASSERT_EQ(PDFiumEngine::FocusElementType::kNone,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(-1, GetLastFocusedPage(engine.get()));

  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kDocument,
            GetFocusedElementType(engine.get()));

  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(0, GetLastFocusedPage(engine.get()));

  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(0, GetLastFocusedPage(engine.get()));

  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(1, GetLastFocusedPage(engine.get()));

  ASSERT_FALSE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kNone,
            GetFocusedElementType(engine.get()));
}

TEST_P(PDFiumEngineTabbingTest, TabbingBackward) {
  /*
   * Document structure
   * Document
   * ++ Page 1
   * ++++ Annotation
   * ++++ Annotation
   * ++ Page 2
   * ++++ Annotation
   */
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);

  ASSERT_EQ(2, engine->GetNumberOfPages());

  static constexpr bool kExpectedFocusState[] = {true, false};
  {
    InSequence sequence;
    for (auto focused : kExpectedFocusState) {
      EXPECT_CALL(client, DocumentFocusChanged(focused));
    }
  }

  ASSERT_EQ(PDFiumEngine::FocusElementType::kNone,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(-1, GetLastFocusedPage(engine.get()));

  ASSERT_TRUE(
      HandleTabEvent(engine.get(), blink::WebInputEvent::Modifiers::kShiftKey));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(1, GetLastFocusedPage(engine.get()));

  ASSERT_TRUE(
      HandleTabEvent(engine.get(), blink::WebInputEvent::Modifiers::kShiftKey));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(0, GetLastFocusedPage(engine.get()));

  ASSERT_TRUE(
      HandleTabEvent(engine.get(), blink::WebInputEvent::Modifiers::kShiftKey));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(0, GetLastFocusedPage(engine.get()));

  ASSERT_TRUE(
      HandleTabEvent(engine.get(), blink::WebInputEvent::Modifiers::kShiftKey));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kDocument,
            GetFocusedElementType(engine.get()));

  ASSERT_FALSE(
      HandleTabEvent(engine.get(), blink::WebInputEvent::Modifiers::kShiftKey));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kNone,
            GetFocusedElementType(engine.get()));
}

TEST_P(PDFiumEngineTabbingTest, TabbingWithModifiers) {
  /*
   * Document structure
   * Document
   * ++ Page 1
   * ++++ Annotation
   * ++++ Annotation
   * ++ Page 2
   * ++++ Annotation
   */
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);

  ASSERT_EQ(2, engine->GetNumberOfPages());

  ASSERT_EQ(PDFiumEngine::FocusElementType::kNone,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(-1, GetLastFocusedPage(engine.get()));

  // Tabbing with ctrl modifier.
  ASSERT_FALSE(HandleTabEvent(engine.get(),
                              blink::WebInputEvent::Modifiers::kControlKey));
  // Tabbing with alt modifier.
  ASSERT_FALSE(
      HandleTabEvent(engine.get(), blink::WebInputEvent::Modifiers::kAltKey));

  // Tab to bring document into focus.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kDocument,
            GetFocusedElementType(engine.get()));

  // Tabbing with ctrl modifier.
  ASSERT_FALSE(HandleTabEvent(engine.get(),
                              blink::WebInputEvent::Modifiers::kControlKey));
  // Tabbing with alt modifier.
  ASSERT_FALSE(
      HandleTabEvent(engine.get(), blink::WebInputEvent::Modifiers::kAltKey));

  // Tab to bring first page into focus.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));

  // Tabbing with ctrl modifier.
  ASSERT_FALSE(HandleTabEvent(engine.get(),
                              blink::WebInputEvent::Modifiers::kControlKey));
  // Tabbing with alt modifier.
  ASSERT_FALSE(
      HandleTabEvent(engine.get(), blink::WebInputEvent::Modifiers::kAltKey));
}

TEST_P(PDFiumEngineTabbingTest, NoFocusableElementTabbing) {
  /*
   * Document structure
   * Document
   * ++ Page 1
   * ++ Page 2
   */
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  ASSERT_EQ(2, engine->GetNumberOfPages());

  static constexpr bool kExpectedFocusState[] = {true, false, true, false};
  {
    InSequence sequence;
    for (auto focused : kExpectedFocusState) {
      EXPECT_CALL(client, DocumentFocusChanged(focused));
    }
  }

  ASSERT_EQ(PDFiumEngine::FocusElementType::kNone,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(-1, GetLastFocusedPage(engine.get()));

  // Tabbing forward.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kDocument,
            GetFocusedElementType(engine.get()));

  ASSERT_FALSE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kNone,
            GetFocusedElementType(engine.get()));

  // Tabbing backward.
  ASSERT_TRUE(
      HandleTabEvent(engine.get(), blink::WebInputEvent::Modifiers::kShiftKey));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kDocument,
            GetFocusedElementType(engine.get()));

  ASSERT_FALSE(
      HandleTabEvent(engine.get(), blink::WebInputEvent::Modifiers::kShiftKey));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kNone,
            GetFocusedElementType(engine.get()));
}

TEST_P(PDFiumEngineTabbingTest, RestoringDocumentFocus) {
  /*
   * Document structure
   * Document
   * ++ Page 1
   * ++++ Annotation
   * ++++ Annotation
   * ++ Page 2
   * ++++ Annotation
   */
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);

  ASSERT_EQ(2, engine->GetNumberOfPages());

  static constexpr bool kExpectedFocusState[] = {true, false, true};
  {
    InSequence sequence;
    for (auto focused : kExpectedFocusState) {
      EXPECT_CALL(client, DocumentFocusChanged(focused));
    }
  }

  EXPECT_EQ(PDFiumEngine::FocusElementType::kNone,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(-1, GetLastFocusedPage(engine.get()));

  // Tabbing to bring the document into focus.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kDocument,
            GetFocusedElementType(engine.get()));

  engine->UpdateFocus(/*has_focus=*/false);
  EXPECT_EQ(PDFiumEngine::FocusElementType::kNone,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kDocument,
            GetLastFocusedElementType(engine.get()));
  EXPECT_EQ(-1, GetLastFocusedAnnotationIndex(engine.get()));

  engine->UpdateFocus(/*has_focus=*/true);
  EXPECT_EQ(PDFiumEngine::FocusElementType::kDocument,
            GetFocusedElementType(engine.get()));
}

TEST_P(PDFiumEngineTabbingTest, RestoringAnnotFocus) {
  /*
   * Document structure
   * Document
   * ++ Page 1
   * ++++ Annotation
   * ++++ Annotation
   * ++ Page 2
   * ++++ Annotation
   */
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);

  ASSERT_EQ(2, engine->GetNumberOfPages());

  static constexpr bool kExpectedFocusState[] = {true, false};
  {
    InSequence sequence;
    for (auto focused : kExpectedFocusState) {
      EXPECT_CALL(client, DocumentFocusChanged(focused));
    }
  }

  EXPECT_EQ(PDFiumEngine::FocusElementType::kNone,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(-1, GetLastFocusedPage(engine.get()));

  // Tabbing to bring last annotation of page 0 into focus.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));

  engine->UpdateFocus(/*has_focus=*/false);
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetLastFocusedElementType(engine.get()));
  EXPECT_EQ(0, GetLastFocusedPage(engine.get()));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(0, GetLastFocusedAnnotationIndex(engine.get()));

  engine->UpdateFocus(/*has_focus=*/true);
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(0, GetLastFocusedPage(engine.get()));

  // Tabbing now should bring the second page's annotation to focus.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(1, GetLastFocusedPage(engine.get()));
}

TEST_P(PDFiumEngineTabbingTest, VerifyFormFieldStatesOnTabbing) {
  /*
   * Document structure
   * Document
   * ++ Page 1
   * ++++ Annotation (Text Field)
   * ++++ Annotation (Radio Button)
   */
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("annots.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  // Bring focus to the document.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kDocument,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(PDFiumEngineClient::FocusFieldType::kNoFocus,
            FormFocusFieldType(engine.get()));
  EXPECT_FALSE(engine->CanEditText());

  // Bring focus to the text field on the page.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(0, GetLastFocusedPage(engine.get()));
  EXPECT_EQ(PDFiumEngineClient::FocusFieldType::kText,
            FormFocusFieldType(engine.get()));
  EXPECT_TRUE(engine->CanEditText());

  // Bring focus to the button on the page.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(0, GetLastFocusedPage(engine.get()));
  EXPECT_EQ(PDFiumEngineClient::FocusFieldType::kNonText,
            FormFocusFieldType(engine.get()));
  EXPECT_FALSE(engine->CanEditText());
}

TEST_P(PDFiumEngineTabbingTest, ClearSelectionOnFocusInFormTextArea) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("form_text_fields.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  EXPECT_EQ(PDFiumEngine::FocusElementType::kNone,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(-1, GetLastFocusedPage(engine.get()));

  // Select all text.
  engine->SelectAll();
  EXPECT_EQ(1u, GetSelectionSize(engine.get()));

  // Tab to bring focus to a form text area annotation.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(0, GetLastFocusedPage(engine.get()));
  EXPECT_EQ(0u, GetSelectionSize(engine.get()));
}

TEST_P(PDFiumEngineTabbingTest, RetainSelectionOnFocusNotInFormTextArea) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("annots.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  EXPECT_EQ(PDFiumEngine::FocusElementType::kNone,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(-1, GetLastFocusedPage(engine.get()));

  // Select all text.
  engine->SelectAll();
  EXPECT_EQ(1u, GetSelectionSize(engine.get()));

  // Tab to bring focus to a non form text area annotation (Button).
  ASSERT_TRUE(
      HandleTabEvent(engine.get(), blink::WebInputEvent::Modifiers::kShiftKey));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(0, GetLastFocusedPage(engine.get()));
  EXPECT_EQ(1u, GetSelectionSize(engine.get()));
}

TEST_P(PDFiumEngineTabbingTest, ReportFormTextSelectionOnDoubleClick) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("form_text_fields.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({1024, 4096});

  {
    InSequence sequence;
    EXPECT_CALL(client, SetSelectedText(""));
    EXPECT_CALL(client, SetSelectedText("Text"));
  }

  // Tab into the page's form fields.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  ASSERT_EQ(PDFiumEngineClient::FocusFieldType::kText,
            FormFocusFieldType(engine.get()));

  // Double click the "Text Box" widget, which holds "Text".
  constexpr gfx::PointF kTextBoxPosition(170, 250);
  SimulateMultiClick(*engine, kTextBoxPosition, 2);
}

TEST_P(PDFiumEngineTabbingTest, ReportSameFormTextSelectionAfterRefocus) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("form_text_fields.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({1024, 4096});

  {
    InSequence sequence;
    EXPECT_CALL(client, SetSelectedText(""));
    EXPECT_CALL(client, SetSelectedText("Text"));
    EXPECT_CALL(client, SetSelectedText("")).Times(2);
    EXPECT_CALL(client, SetSelectedText("Text"));
  }

  constexpr gfx::PointF kTextBoxPosition(170, 250);
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  SimulateMultiClick(*engine, kTextBoxPosition, 2);

  // Leave and re-enter the plugin, as switching browser tabs does.
  engine->UpdateFocus(/*has_focus=*/false);
  ASSERT_EQ(PDFiumEngineClient::FocusFieldType::kNoFocus,
            FormFocusFieldType(engine.get()));
  engine->UpdateFocus(/*has_focus=*/true);
  ASSERT_EQ(PDFiumEngineClient::FocusFieldType::kText,
            FormFocusFieldType(engine.get()));

  SimulateMultiClick(*engine, kTextBoxPosition, 2);
}

TEST_P(PDFiumEngineTabbingTest, TextDirectionOnFocusedFormField) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("form_text_fields.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  // Initially no focus.
  EXPECT_EQ(std::nullopt, engine->GetFocusedFormTextDirection());

  // Setting text direction when no form field is focused should not crash
  // and should be a no-op (i.e. direction remains unknown).
  EXPECT_FALSE(engine->SetFocusedFormTextDirection(base::i18n::RIGHT_TO_LEFT));
  EXPECT_EQ(std::nullopt, engine->GetFocusedFormTextDirection());

  // Tab to bring focus to a form text area annotation.
  // Tab into the document.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  // Tab into the page.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));

  // The default text direction for the field.
  EXPECT_THAT(engine->GetFocusedFormTextDirection(),
              Optional(base::i18n::UNKNOWN_DIRECTION));

  EXPECT_TRUE(engine->SetFocusedFormTextDirection(base::i18n::RIGHT_TO_LEFT));
  EXPECT_THAT(engine->GetFocusedFormTextDirection(),
              Optional(base::i18n::RIGHT_TO_LEFT));

  EXPECT_TRUE(engine->SetFocusedFormTextDirection(base::i18n::LEFT_TO_RIGHT));
  EXPECT_THAT(engine->GetFocusedFormTextDirection(),
              Optional(base::i18n::LEFT_TO_RIGHT));
}

TEST_P(PDFiumEngineTabbingTest, TextDirectionOnFocusedNonTextFormField) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("annots.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  // Bring focus to the document.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));

  // Bring focus to the text field.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  ASSERT_EQ(PDFiumEngineClient::FocusFieldType::kText,
            FormFocusFieldType(engine.get()));

  // Setting text direction should succeed on a text field.
  EXPECT_TRUE(engine->SetFocusedFormTextDirection(base::i18n::RIGHT_TO_LEFT));
  EXPECT_THAT(engine->GetFocusedFormTextDirection(),
              Optional(base::i18n::RIGHT_TO_LEFT));

  // Bring focus to the button.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  ASSERT_EQ(PDFiumEngineClient::FocusFieldType::kNonText,
            FormFocusFieldType(engine.get()));

  // Bring focus to the link.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  ASSERT_EQ(PDFiumEngineClient::FocusFieldType::kNoFocus,
            FormFocusFieldType(engine.get()));

  // Setting text direction should fail on a link.
  EXPECT_FALSE(engine->SetFocusedFormTextDirection(base::i18n::LEFT_TO_RIGHT));
  EXPECT_EQ(std::nullopt, engine->GetFocusedFormTextDirection());
}

TEST_P(PDFiumEngineTabbingTest, SetFormHighlight) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);

  InSequence sequence;
  EXPECT_CALL(client,
              FormFieldFocusChange(PDFiumEngineClient::FocusFieldType::kText));

  // Tab into the document.
  ASSERT_TRUE(HandleTabEvent(engine.get(), /*modifiers=*/0));
  // Tab into the page.
  ASSERT_TRUE(HandleTabEvent(engine.get(), /*modifiers=*/0));

  // Removing form highlights should remove focus.
  EXPECT_CALL(client, FormFieldFocusChange(
                          PDFiumEngineClient::FocusFieldType::kNoFocus));
  engine->SetFormHighlight(false);
}

class ScrollingTestClient : public TestClient {
 public:
  explicit ScrollingTestClient(bool use_skia_renderer)
      : TestClient(use_skia_renderer) {}
  ScrollingTestClient(const ScrollingTestClient&) = delete;
  ScrollingTestClient& operator=(const ScrollingTestClient&) = delete;
  ~ScrollingTestClient() override = default;

  // Mock PDFiumEngineClient methods.
  MOCK_METHOD(void, ScrollToX, (int, bool), (override));
  MOCK_METHOD(void, ScrollToY, (int, bool), (override));
};

TEST_P(PDFiumEngineTabbingTest, MaintainViewportWhenFocusIsUpdated) {
  StrictMock<ScrollingTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());
  engine->PluginSizeUpdated(gfx::Size(60, 40));

  {
    InSequence sequence;
    static constexpr gfx::Point kScrollValue = {510, 478};
    EXPECT_CALL(client,
                ScrollToY(kScrollValue.y(), /*force_smooth_scroll=*/false))
        .WillOnce(
            [&engine]() { engine->ScrolledToYPosition(kScrollValue.y()); });
    EXPECT_CALL(client,
                ScrollToX(kScrollValue.x(), /*force_smooth_scroll=*/false))
        .WillOnce(
            [&engine]() { engine->ScrolledToXPosition(kScrollValue.x()); });
  }

  EXPECT_EQ(PDFiumEngine::FocusElementType::kNone,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(-1, GetLastFocusedPage(engine.get()));

  // Tabbing to bring the document into focus.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kDocument,
            GetFocusedElementType(engine.get()));

  // Tab to an annotation.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));

  // Scroll focused annotation out of viewport.
  static constexpr gfx::Point kScrollPosition = {242, 746};
  engine->ScrolledToXPosition(kScrollPosition.x());
  engine->ScrolledToYPosition(kScrollPosition.y());

  engine->UpdateFocus(/*has_focus=*/false);
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetLastFocusedElementType(engine.get()));
  EXPECT_EQ(0, GetLastFocusedPage(engine.get()));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(1, GetLastFocusedAnnotationIndex(engine.get()));

  // Restore focus, we shouldn't have any calls to scroll viewport.
  engine->UpdateFocus(/*has_focus=*/true);
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(0, GetLastFocusedPage(engine.get()));
}

TEST_P(PDFiumEngineTabbingTest, ScrollFocusedAnnotationIntoView) {
  StrictMock<ScrollingTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());
  engine->PluginSizeUpdated(gfx::Size(60, 40));

  {
    InSequence sequence;
    static constexpr gfx::Point kScrollValues[] = {{510, 478}, {510, 478}};

    for (const auto& scroll_value : kScrollValues) {
      EXPECT_CALL(client,
                  ScrollToY(scroll_value.y(), /*force_smooth_scroll=*/false))
          .WillOnce([&engine, &scroll_value]() {
            engine->ScrolledToYPosition(scroll_value.y());
          });
      EXPECT_CALL(client,
                  ScrollToX(scroll_value.x(), /*force_smooth_scroll=*/false))
          .WillOnce([&engine, &scroll_value]() {
            engine->ScrolledToXPosition(scroll_value.x());
          });
    }
  }

  EXPECT_EQ(PDFiumEngine::FocusElementType::kNone,
            GetFocusedElementType(engine.get()));
  EXPECT_EQ(-1, GetLastFocusedPage(engine.get()));

  // Tabbing to bring the document into focus.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kDocument,
            GetFocusedElementType(engine.get()));

  // Tab to an annotation.
  ASSERT_TRUE(HandleTabEvent(engine.get(), 0));
  EXPECT_EQ(PDFiumEngine::FocusElementType::kPage,
            GetFocusedElementType(engine.get()));

  // Scroll focused annotation out of viewport.
  static constexpr gfx::Point kScrollPosition = {242, 746};
  engine->ScrolledToXPosition(kScrollPosition.x());
  engine->ScrolledToYPosition(kScrollPosition.y());

  // Scroll the focused annotation into view.
  ScrollFocusedAnnotationIntoView(engine.get());
}

INSTANTIATE_TEST_SUITE_P(All, PDFiumEngineTabbingTest, testing::Bool());

using PDFiumEngineReadOnlyTest = PDFiumEngineTabbingTest;

TEST_P(PDFiumEngineReadOnlyTest, KillFormFocus) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);

  InSequence sequence;
  EXPECT_CALL(client,
              FormFieldFocusChange(PDFiumEngineClient::FocusFieldType::kText));

  // Tab into the document.
  ASSERT_TRUE(HandleTabEvent(engine.get(), /*modifiers=*/0));
  // Tab into the page.
  ASSERT_TRUE(HandleTabEvent(engine.get(), /*modifiers=*/0));

  // Setting read-only mode should kill form focus.
  EXPECT_FALSE(engine->IsReadOnly());
  EXPECT_CALL(client, FormFieldFocusChange(
                          PDFiumEngineClient::FocusFieldType::kNoFocus));
  engine->SetReadOnly(true);
  EXPECT_TRUE(engine->IsReadOnly());

  // Attempting to focus during read-only mode should do nothing since there is
  // no form focus change.
  engine->UpdateFocus(true);
}

TEST_P(PDFiumEngineReadOnlyTest, UnselectText) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  EXPECT_THAT(engine->GetSelectedText(), IsEmpty());

  // Update the plugin size so that all the text is visible by
  // `SelectionChangeInvalidator`.
  engine->PluginSizeUpdated({500, 500});

  // Select text before going into read-only mode.
  EXPECT_FALSE(engine->IsReadOnly());
  engine->SelectAll();
  EXPECT_EQ(GetPlatformTextExpectation(kSelectTextExpectedText),
            engine->GetSelectedText());

  // Setting read-only mode should unselect the text.
  engine->SetReadOnly(true);
  EXPECT_THAT(engine->GetSelectedText(), IsEmpty());
}

INSTANTIATE_TEST_SUITE_P(All, PDFiumEngineReadOnlyTest, testing::Bool());

#if BUILDFLAG(ENABLE_PDF_INK2)
using PDFiumEngineInkTest = PDFiumEngineTabbingTest;

TEST_P(PDFiumEngineInkTest, KillFormFocusInAnnotationMode) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);

  InSequence sequence;
  EXPECT_CALL(client,
              FormFieldFocusChange(PDFiumEngineClient::FocusFieldType::kText));

  // Tab into the document.
  ASSERT_TRUE(HandleTabEvent(engine.get(), /*modifiers=*/0));
  // Tab into the page.
  ASSERT_TRUE(HandleTabEvent(engine.get(), /*modifiers=*/0));

  // Attempting to focus the PDF Viewer in annotation mode should kill form
  // focus.
  EXPECT_CALL(client, IsInAnnotationMode()).WillOnce(Return(true));
  EXPECT_CALL(client, FormFieldFocusChange(
                          PDFiumEngineClient::FocusFieldType::kNoFocus));
  engine->UpdateFocus(true);
}

TEST_P(PDFiumEngineInkTest, CannotSelectTextInAnnotationMode) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  EXPECT_THAT(engine->GetSelectedText(), IsEmpty());

  // Update the plugin size so that all the text is visible by
  // `SelectionChangeInvalidator`.
  engine->PluginSizeUpdated({500, 500});

  EXPECT_CALL(client, IsInAnnotationMode()).WillOnce(Return(true));

  // Attempting to select text should do nothing in annotation mode.
  engine->SelectAll();
  EXPECT_THAT(engine->GetSelectedText(), IsEmpty());
}

TEST_P(PDFiumEngineInkTest, ScanForInkAnnotations) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  constexpr base::TimeDelta kTimeout = base::Milliseconds(5000);

  // PDF with no annotations.
  {
    std::unique_ptr<PDFiumEngine> engine =
        InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
    ASSERT_TRUE(engine);
    ASSERT_EQ(1, engine->GetNumberOfPages());
    PDFiumEngine::InkIdentifiers result =
        engine->ScanForInkAnnotations(kTimeout);
    EXPECT_EQ(result.ink_text_annotations,
              PDFLoadedWithInkTextAnnotations::kFalse);
    EXPECT_EQ(result.v2_ink_path, PDFLoadedWithV2InkAnnotations::kFalse);
  }

  // PDF with "V2" Ink annotation.
  {
    std::unique_ptr<PDFiumEngine> engine =
        InitializeEngine(&client, FILE_PATH_LITERAL("ink_v2.pdf"));
    ASSERT_TRUE(engine);
    ASSERT_EQ(1, engine->GetNumberOfPages());
    PDFiumEngine::InkIdentifiers result =
        engine->ScanForInkAnnotations(kTimeout);
    EXPECT_EQ(result.ink_text_annotations,
              PDFLoadedWithInkTextAnnotations::kFalse);
    EXPECT_EQ(result.v2_ink_path, PDFLoadedWithV2InkAnnotations::kTrue);
  }

  // PDF with Ink text annotation.
  {
    std::unique_ptr<PDFiumEngine> engine =
        InitializeEngine(&client, FILE_PATH_LITERAL("ink_text.pdf"));
    ASSERT_TRUE(engine);
    ASSERT_EQ(1, engine->GetNumberOfPages());
    PDFiumEngine::InkIdentifiers result =
        engine->ScanForInkAnnotations(kTimeout);
    EXPECT_EQ(result.ink_text_annotations,
              PDFLoadedWithInkTextAnnotations::kTrue);
    EXPECT_EQ(result.v2_ink_path, PDFLoadedWithV2InkAnnotations::kFalse);
  }

  // PDF with Ink text and "V2" Ink annotation.
  {
    std::unique_ptr<PDFiumEngine> engine =
        InitializeEngine(&client, FILE_PATH_LITERAL("ink_v2_and_text.pdf"));
    ASSERT_TRUE(engine);
    ASSERT_EQ(1, engine->GetNumberOfPages());
    PDFiumEngine::InkIdentifiers result =
        engine->ScanForInkAnnotations(kTimeout);
    EXPECT_EQ(result.ink_text_annotations,
              PDFLoadedWithInkTextAnnotations::kTrue);
    EXPECT_EQ(result.v2_ink_path, PDFLoadedWithV2InkAnnotations::kTrue);
  }

  // Test timeout.
  {
    std::unique_ptr<PDFiumEngine> engine =
        InitializeEngine(&client, FILE_PATH_LITERAL("ink_v2.pdf"));
    ASSERT_TRUE(engine);
    ASSERT_EQ(1, engine->GetNumberOfPages());
    PDFiumEngine::InkIdentifiers result =
        engine->ScanForInkAnnotations(base::Milliseconds(0));
    EXPECT_EQ(result.ink_text_annotations,
              PDFLoadedWithInkTextAnnotations::kUnknown);
    EXPECT_EQ(result.v2_ink_path, PDFLoadedWithV2InkAnnotations::kUnknown);
  }
}

TEST_P(PDFiumEngineInkTest, LoadV2InkPathsForPage) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("ink_v2.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());
  EXPECT_TRUE(engine->ink_modeled_shape_map_for_testing().empty());

  constexpr int kPageIndex = 0;
  std::map<InkModeledShapeId, ink::PartitionedMesh> ink_shapes =
      engine->LoadV2InkPathsForPage(kPageIndex);
  ASSERT_EQ(1u, ink_shapes.size());
  const auto ink_shapes_it = ink_shapes.begin();

  const auto& pdf_shapes = engine->ink_modeled_shape_map_for_testing();
  ASSERT_EQ(1u, pdf_shapes.size());
  const auto pdf_shapes_it = pdf_shapes.begin();

  EXPECT_EQ(ink_shapes_it->first, pdf_shapes_it->first);
  EXPECT_EQ(1u, ink_shapes_it->second.Meshes().size());
  EXPECT_TRUE(pdf_shapes_it->second);

  EXPECT_TRUE(engine->edited_pages_unload_preventers_for_testing().contains(
      kPageIndex));
}

TEST_P(PDFiumEngineInkTest, GetCanonicalToPdfTransform) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(2, engine->GetNumberOfPages());

  static constexpr gfx::PointF kCanonicalTopLeftPoint(0.0f, 0.0f);
  static constexpr gfx::PointF kCanonicalMiddlePoint(100.0f, 50.0f);
  const gfx::Transform transform =
      engine->GetCanonicalToPdfTransform(/*page_index=*/0);
  EXPECT_EQ(gfx::PointF(0.0f, 200.0f),
            transform.MapPoint(kCanonicalTopLeftPoint));
  EXPECT_EQ(gfx::PointF(75.0f, 162.5f),
            transform.MapPoint(kCanonicalMiddlePoint));
}

TEST_P(PDFiumEngineInkTest, AddFont) {
  base::HistogramTester histograms;
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  sk_sp<SkTypeface> default_font = skia::DefaultTypeface();
  sk_sp<SkData> serialized_font = default_font->serialize();
  FontId id = static_cast<FontId>(default_font->uniqueID());

  engine->AddFont(id, "test", gfx::SkDataToSpan(serialized_font));
  FPDF_FONT font = engine->GetAddedFont(id);
  ASSERT_TRUE(font);

  float ascent = 0;
  EXPECT_TRUE(FPDFFont_GetAscent(font, 12, &ascent));
  EXPECT_GT(ascent, 0);

  histograms.ExpectUniqueSample("PDF.Ink2FontLoaded", true, 1);
  histograms.ExpectTotalCount("PDF.Ink2EmojiFontLoadFailed", 0);
}

TEST_P(PDFiumEngineInkTest, AddFontEmojiLoadFailure) {
  base::HistogramTester histograms;
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  TestFont emoji_font = GetTestEmojiFont();
  ASSERT_TRUE(emoji_font.serialized_font);
  FontId id = emoji_font.font_id;

  // Attempting to add Noto Color Emoji font should not crash. It will fail to
  // load in PDFium due to missing PNG support, and return gracefully. The
  // font should be set as nullptr.
  engine->AddFont(id, "NotoColorEmoji",
                  gfx::SkDataToSpan(emoji_font.serialized_font));
  FPDF_FONT font = engine->GetAddedFont(id);
  EXPECT_FALSE(font);

  histograms.ExpectUniqueSample("PDF.Ink2FontLoaded", false, 1);
  histograms.ExpectUniqueSample("PDF.Ink2EmojiFontLoadFailed", true, 1);
}

INSTANTIATE_TEST_SUITE_P(All, PDFiumEngineInkTest, testing::Bool());

class PDFiumEngineInkTextSelectionTest : public PDFiumEngineInkTest {
 public:
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  static constexpr PdfRect kGoodbyeWorldExpectedRectPage0{20.0f, 96.656f,
                                                          136.496f, 111.648f};
#else
  static constexpr PdfRect kGoodbyeWorldExpectedRectPage0{20.0f, 96.592f,
                                                          136.496f, 111.792f};
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  static constexpr gfx::PointF kNonTextPositionPage0{5.0f, 5.0f};

  PDFiumEngineInkTextSelectionTest()
      : client_(/*use_skia_renderer=*/GetParam()) {}

  void TearDown() override {
    // Reset `engine_` before PDFium gets uninitialized.
    engine_.reset();
    PDFiumEngineInkTest::TearDown();
  }

  [[nodiscard]] PDFiumEngine* CreateEngine(
      const base::FilePath::CharType* test_filename) {
    engine_ = InitializeEngine(&client_, test_filename);
    if (engine_) {
      // Plugin size chosen so all pages of the document are visible.
      engine_->PluginSizeUpdated({1024, 4096});

      EXPECT_THAT(engine_->GetSelectedText(), IsEmpty());
      EXPECT_THAT(engine_->GetSelectionRectMap(), IsEmpty());
    }
    return engine_.get();
  }

 private:
  std::unique_ptr<PDFiumEngine> engine_;
  TestClient client_;
};

TEST_P(PDFiumEngineInkTextSelectionTest, ExtendSelectionByNonTextPoint) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  // Test point not on a page.
  EXPECT_FALSE(engine->ExtendSelectionByPoint({-30.0f, -30.0f}));

  // Test point not on any text.
  EXPECT_FALSE(engine->ExtendSelectionByPoint(kNonTextPositionPage0));
}

TEST_P(PDFiumEngineInkTextSelectionTest, ExtendSelectionByPoint) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  engine->OnTextOrLinkAreaClick(kHelloWorldStartPosition, /*click_count=*/1);

  EXPECT_TRUE(engine->ExtendSelectionByPoint(kHelloWorldEndPosition));

  EXPECT_EQ("Goodb", engine->GetSelectedText());
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  constexpr PdfRect kExpectedRect{20.0f, 99.824f, 68.032f, 111.648f};
#else
  constexpr PdfRect kExpectedRect{20.0f, 99.712f, 68.032f, 111.792f};
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  EXPECT_THAT(engine->GetSelectionRectMap(),
              ElementsAre(Pair(0, ElementsAre(kExpectedRect))));
}

TEST_P(PDFiumEngineInkTextSelectionTest, ExtendSelectionByPointMultiPage) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  engine->OnTextOrLinkAreaClick(kHelloWorldStartPosition, /*click_count=*/1);

  constexpr gfx::PointF kEndPosition(75.0f, 480.0f);
  EXPECT_TRUE(engine->ExtendSelectionByPoint(kEndPosition));

  constexpr char kExpectedText[] = "Goodbye, world!\nHello, ";
  EXPECT_EQ(GetPlatformTextExpectation(kExpectedText),
            engine->GetSelectedText());

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  constexpr PdfRect kExpectedRectPage1{20.0f, 48.008f, 52.664f, 58.328f};
#else
  constexpr PdfRect kExpectedRectPage1{20.0f, 48.32f, 52.664f, 58.196f};
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  EXPECT_THAT(engine->GetSelectionRectMap(),
              ElementsAre(Pair(0, ElementsAre(kGoodbyeWorldExpectedRectPage0)),
                          Pair(1, ElementsAre(kExpectedRectPage1))));
}

TEST_P(PDFiumEngineInkTextSelectionTest, OnTextOrLinkAreaClickWithSingleClick) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  engine->OnTextOrLinkAreaClick(kHelloWorldStartPosition, /*click_count=*/1);

  EXPECT_THAT(engine->GetSelectedText(), IsEmpty());
  EXPECT_THAT(engine->GetSelectionRectMap(), IsEmpty());
}

TEST_P(PDFiumEngineInkTextSelectionTest, OnTextOrLinkAreaClickWithDoubleClick) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  engine->OnTextOrLinkAreaClick(kHelloWorldStartPosition, /*click_count=*/2);

  EXPECT_EQ("Goodbye", engine->GetSelectedText());
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  constexpr PdfRect kExpectedRect{20.0f, 96.656f, 84.928f, 111.648f};
#else
  constexpr PdfRect kExpectedRect{20.0f, 96.592f, 84.928f, 111.792f};
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  EXPECT_THAT(engine->GetSelectionRectMap(),
              ElementsAre(Pair(0, ElementsAre(kExpectedRect))));
}

TEST_P(PDFiumEngineInkTextSelectionTest, IsSelectableTextOrLinkAreaText) {
  PDFiumEngine* engine =
      CreateEngine(FILE_PATH_LITERAL("form_text_fields.pdf"));
  ASSERT_TRUE(engine);

  // Non-text position.
  EXPECT_FALSE(engine->IsSelectableTextOrLinkArea(kNonTextPositionPage0));

  // Form field position.
  EXPECT_FALSE(engine->IsSelectableTextOrLinkArea({155.0f, 250.0f}));

  // Text position.
  EXPECT_TRUE(engine->IsSelectableTextOrLinkArea({160.0f, 145.0f}));
}

TEST_P(PDFiumEngineInkTextSelectionTest, IsSelectableTextOrLinkAreaLink) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("link_annots.pdf"));
  ASSERT_TRUE(engine);

  // Link position.
  EXPECT_TRUE(engine->IsSelectableTextOrLinkArea({155.0f, 230.0f}));
}

TEST_P(PDFiumEngineInkTextSelectionTest, OnTextOrLinkAreaClickWithTripleClick) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  engine->OnTextOrLinkAreaClick(kHelloWorldStartPosition, /*click_count=*/3);

  EXPECT_EQ("Goodbye, world!", engine->GetSelectedText());
  EXPECT_THAT(
      engine->GetSelectionRectMap(),
      ElementsAre(Pair(0, ElementsAre(kGoodbyeWorldExpectedRectPage0))));
}

INSTANTIATE_TEST_SUITE_P(All,
                         PDFiumEngineInkTextSelectionTest,
                         testing::Bool());

using PDFiumEngineInkDrawTest = PDFiumTestBase;

TEST_P(PDFiumEngineInkDrawTest, NoStrokeData) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);

  EXPECT_EQ(GetPdfMarkObjCountForTesting(engine->doc(),
                                         kInkAnnotationIdentifierKeyV2),
            0);
}

TEST_P(PDFiumEngineInkDrawTest, StrokeData) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  int page_count = FPDF_GetPageCount(engine->doc());
  ASSERT_EQ(page_count, 1);

  // Original document drawn on has no stroke data.
  EXPECT_EQ(GetPdfMarkObjCountForTesting(engine->doc(),
                                         kInkAnnotationIdentifierKeyV2),
            0);

  ASSERT_NO_FATAL_FAILURE(CheckSavedPdfRenderingIsBlank200x200(engine.get()));

  // Draw 2 strokes.
  auto pen_brush = std::make_unique<PdfInkBrush>(PdfInkBrush::Type::kPen,
                                                 SK_ColorRED, /*size=*/4.0f);
  constexpr auto kPenInputs = std::to_array<PdfInkInputData>({
      {{5.0f, 5.0f}, base::Seconds(0.0f)},
      {{50.0f, 5.0f}, base::Seconds(0.1f)},
  });
  auto highlighter_brush = std::make_unique<PdfInkBrush>(
      PdfInkBrush::Type::kHighlighter, SK_ColorCYAN, /*size=*/6.0f);
  constexpr auto kHighlighterInputs = std::to_array<PdfInkInputData>({
      {{75.0f, 5.0f}, base::Seconds(0.0f)},
      {{75.0f, 60.0f}, base::Seconds(0.1f)},
  });
  std::optional<ink::StrokeInputBatch> pen_inputs =
      CreateInkInputBatch(kPenInputs);
  ASSERT_TRUE(pen_inputs.has_value());
  std::optional<ink::StrokeInputBatch> highlighter_inputs =
      CreateInkInputBatch(kHighlighterInputs);
  ASSERT_TRUE(highlighter_inputs.has_value());
  ink::Stroke pen_stroke(pen_brush->ink_brush(), pen_inputs.value());
  ink::Stroke highlighter_stroke(highlighter_brush->ink_brush(),
                                 highlighter_inputs.value());
  constexpr InkStrokeId kPenStrokeId(1);
  constexpr InkStrokeId kHighlighterStrokeId(2);
  constexpr int kPageIndex = 0;
  engine->ApplyStroke(kPageIndex, kPenStrokeId, pen_stroke);
  engine->ApplyStroke(kPageIndex, kHighlighterStrokeId, highlighter_stroke);

  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  // Verify the visibility of strokes for in-memory PDF.
  const gfx::Size& kPageSizeInPoints = kBlankPageSizeInPoints;
  const base::FilePath kAppliedStroke2FilePath(
      GetInkTestDataFilePath(FILE_PATH_LITERAL("applied_stroke2.png")));
  CheckPdfRendering(page.GetPage(), kPageSizeInPoints, kAppliedStroke2FilePath);
  EXPECT_TRUE(engine->edited_pages_unload_preventers_for_testing().contains(
      kPageIndex));

  // Getting the save data should now have the new strokes.
  // Verify visibility of strokes in that copy.  Must call GetSaveData()
  // before checking mark objects count, so that the PDF gets regenerated.
  std::vector<uint8_t> saved_pdf_data = engine->GetSaveData();
  ASSERT_FALSE(saved_pdf_data.empty());
  CheckPdfRendering(saved_pdf_data, kPageIndex, kPageSizeInPoints,
                    kAppliedStroke2FilePath);
  EXPECT_EQ(GetPdfMarkObjCountForTesting(engine->doc(),
                                         kInkAnnotationIdentifierKeyV2),
            2);

  // Set the highlighter stroke as inactive, to perform the equivalent of an
  // "undo" action. The affected stroke should no longer be included in the
  // saved PDF data.
  engine->UpdateStrokeActive(kPageIndex, kHighlighterStrokeId,
                             /*active=*/false);
  const base::FilePath kAppliedStroke1FilePath(
      GetInkTestDataFilePath(FILE_PATH_LITERAL("applied_stroke1.png")));
  CheckPdfRendering(page.GetPage(), kPageSizeInPoints, kAppliedStroke1FilePath);
  saved_pdf_data = engine->GetSaveData();
  ASSERT_FALSE(saved_pdf_data.empty());
  CheckPdfRendering(saved_pdf_data, kPageIndex, kPageSizeInPoints,
                    kAppliedStroke1FilePath);
  EXPECT_EQ(GetPdfMarkObjCountForTesting(engine->doc(),
                                         kInkAnnotationIdentifierKeyV2),
            1);
  EXPECT_TRUE(engine->edited_pages_unload_preventers_for_testing().contains(
      kPageIndex));

  // Set the highlighter stroke as active again, to perform the equivalent of an
  // "redo" action. The affected stroke should be included in the saved PDF data
  // again.
  engine->UpdateStrokeActive(kPageIndex, kHighlighterStrokeId, /*active=*/true);
  CheckPdfRendering(page.GetPage(), kPageSizeInPoints, kAppliedStroke2FilePath);
  saved_pdf_data = engine->GetSaveData();
  ASSERT_FALSE(saved_pdf_data.empty());
  CheckPdfRendering(saved_pdf_data, kPageIndex, kPageSizeInPoints,
                    kAppliedStroke2FilePath);
  EXPECT_EQ(GetPdfMarkObjCountForTesting(engine->doc(),
                                         kInkAnnotationIdentifierKeyV2),
            2);
  EXPECT_TRUE(engine->edited_pages_unload_preventers_for_testing().contains(
      kPageIndex));
}

TEST_P(PDFiumEngineInkDrawTest, StrokeDiscardStroke) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  int page_count = FPDF_GetPageCount(engine->doc());
  ASSERT_EQ(page_count, 1);

  // Original document drawn on has no stroke data.
  EXPECT_EQ(GetPdfMarkObjCountForTesting(engine->doc(),
                                         kInkAnnotationIdentifierKeyV2),
            0);

  ASSERT_NO_FATAL_FAILURE(CheckSavedPdfRenderingIsBlank200x200(engine.get()));

  // Draw a stroke.
  auto brush = std::make_unique<PdfInkBrush>(PdfInkBrush::Type::kPen,
                                             SK_ColorRED, /*size=*/4.0f);
  constexpr auto kInputs0 = std::to_array<PdfInkInputData>({
      {{5.0f, 5.0f}, base::Seconds(0.0f)},
      {{50.0f, 5.0f}, base::Seconds(0.1f)},
  });
  std::optional<ink::StrokeInputBatch> batch = CreateInkInputBatch(kInputs0);
  ASSERT_TRUE(batch.has_value());
  ink::Stroke stroke0(brush->ink_brush(), batch.value());
  constexpr InkStrokeId kStrokeId(0);
  constexpr int kPageIndex = 0;
  engine->ApplyStroke(kPageIndex, kStrokeId, stroke0);

  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  // Verify the visibility of strokes for in-memory PDF.
  const gfx::Size& kPageSizeInPoints = kBlankPageSizeInPoints;
  const base::FilePath kAppliedStroke1FilePath(
      GetInkTestDataFilePath(FILE_PATH_LITERAL("applied_stroke1.png")));
  CheckPdfRendering(page.GetPage(), kPageSizeInPoints, kAppliedStroke1FilePath);
  EXPECT_TRUE(engine->edited_pages_unload_preventers_for_testing().contains(
      kPageIndex));

  // Set the stroke as inactive, to perform the equivalent of an "undo" action.
  engine->UpdateStrokeActive(kPageIndex, kStrokeId, /*active=*/false);

  // The document should not have any stroke data.
  ASSERT_NO_FATAL_FAILURE(CheckSavedPdfRenderingIsBlank200x200(engine.get()));
  EXPECT_EQ(GetPdfMarkObjCountForTesting(engine->doc(),
                                         kInkAnnotationIdentifierKeyV2),
            0);
  EXPECT_EQ(FPDFPage_CountObjects(page.GetPage()), 1);
  EXPECT_TRUE(engine->edited_pages_unload_preventers_for_testing().contains(
      kPageIndex));

  // Discard the stroke.
  engine->DiscardStroke(kPageIndex, kStrokeId);

  EXPECT_EQ(FPDFPage_CountObjects(page.GetPage()), 0);
  EXPECT_FALSE(engine->edited_pages_unload_preventers_for_testing().contains(
      kPageIndex));

  // Draw a new stroke, reusing the same InkStrokeId. This can occur after an
  // undo action.
  constexpr auto kInputs1 = std::to_array<PdfInkInputData>({
      {{75.0f, 5.0f}, base::Seconds(0.0f)},
      {{75.0f, 60.0f}, base::Seconds(0.1f)},
  });
  batch = CreateInkInputBatch(kInputs1);
  ASSERT_TRUE(batch.has_value());
  ink::Stroke stroke1(brush->ink_brush(), batch.value());
  engine->ApplyStroke(kPageIndex, kStrokeId, stroke1);

  // Verify the visibility of strokes for in-memory PDF.
  const base::FilePath kAppliedStroke3FilePath(
      GetInkTestDataFilePath(FILE_PATH_LITERAL("applied_stroke3.png")));
  CheckPdfRendering(page.GetPage(), kPageSizeInPoints, kAppliedStroke3FilePath);
  EXPECT_EQ(FPDFPage_CountObjects(page.GetPage()), 1);
  EXPECT_TRUE(engine->edited_pages_unload_preventers_for_testing().contains(
      kPageIndex));
}

TEST_P(PDFiumEngineInkDrawTest, LoadedV2InkPathsAndUpdateShapeActive) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("ink_v2.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  // Check the initial loaded PDF.
  constexpr int kPageIndex = 0;
  constexpr gfx::Size kPageSizeInPoints(200, 200);
  const base::FilePath kInkV2PngPath =
      GetInkTestDataFilePath(FILE_PATH_LITERAL("ink_v2.png"));
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);
  CheckPdfRendering(page.GetPage(), kPageSizeInPoints, kInkV2PngPath);
  EXPECT_EQ(GetPdfMarkObjCountForTesting(engine->doc(),
                                         kInkAnnotationIdentifierKeyV2),
            1);

  // Check the LoadV2InkPathsForPage() call does not change the rendering.
  std::map<InkModeledShapeId, ink::PartitionedMesh> ink_shapes =
      engine->LoadV2InkPathsForPage(kPageIndex);
  ASSERT_EQ(1u, ink_shapes.size());
  CheckPdfRendering(page.GetPage(), kPageSizeInPoints, kInkV2PngPath);
  EXPECT_EQ(GetPdfMarkObjCountForTesting(engine->doc(),
                                         kInkAnnotationIdentifierKeyV2),
            1);

  // Attempt to unload the page before erasing, which is expected to fail. This
  // would have caught https://crbug.com/402364794.
  EXPECT_TRUE(engine->edited_pages_unload_preventers_for_testing().contains(
      kPageIndex));
  ASSERT_FALSE(page.Unload());

  // Erase the shape and check the rendering. Also check the save version.
  const auto ink_shapes_it = ink_shapes.begin();
  const InkModeledShapeId& shape_id = ink_shapes_it->first;
  engine->UpdateShapeActive(kPageIndex, shape_id, /*active=*/false);
  CheckPdfRenderingIsBlank200x200(page.GetPage());
  ASSERT_NO_FATAL_FAILURE(CheckSavedPdfRenderingIsBlank200x200(engine.get()));
  EXPECT_EQ(GetPdfMarkObjCountForTesting(engine->doc(),
                                         kInkAnnotationIdentifierKeyV2),
            0);

  // Attempt to unload the page before undoing, which is expected to fail. This
  // would have caught https://crbug.com/402454523.
  EXPECT_TRUE(engine->edited_pages_unload_preventers_for_testing().contains(
      kPageIndex));
  ASSERT_FALSE(page.Unload());

  // Undo the erasure and check the rendering.
  engine->UpdateShapeActive(kPageIndex, shape_id, /*active=*/true);
  CheckPdfRendering(page.GetPage(), kPageSizeInPoints, kInkV2PngPath);
  std::vector<uint8_t> saved_pdf_data = engine->GetSaveData();
  ASSERT_FALSE(saved_pdf_data.empty());
  CheckPdfRendering(saved_pdf_data, kPageIndex, kPageSizeInPoints,
                    kInkV2PngPath);
  EXPECT_EQ(GetPdfMarkObjCountForTesting(engine->doc(),
                                         kInkAnnotationIdentifierKeyV2),
            1);
}

TEST_P(PDFiumEngineInkDrawTest, LoadedV2InkPathsAndApplyAndDiscardStroke) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("ink_v2.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(1, engine->GetNumberOfPages());

  // Check the initial loaded PDF.
  constexpr int kPageIndex = 0;
  std::map<InkModeledShapeId, ink::PartitionedMesh> ink_shapes =
      engine->LoadV2InkPathsForPage(kPageIndex);
  ASSERT_EQ(1u, ink_shapes.size());
  ASSERT_EQ(GetPdfMarkObjCountForTesting(engine->doc(),
                                         kInkAnnotationIdentifierKeyV2),
            1);
  ASSERT_TRUE(engine->edited_pages_unload_preventers_for_testing().contains(
      kPageIndex));

  // Draw a stroke and immediately discard the stroke to undo.
  auto brush = std::make_unique<PdfInkBrush>(PdfInkBrush::Type::kPen,
                                             SK_ColorRED, /*size=*/4.0f);
  constexpr auto kInputs0 = std::to_array<PdfInkInputData>({
      {{5.0f, 5.0f}, base::Seconds(0.0f)},
      {{50.0f, 5.0f}, base::Seconds(0.1f)},
  });
  std::optional<ink::StrokeInputBatch> batch = CreateInkInputBatch(kInputs0);
  ASSERT_TRUE(batch.has_value());
  ink::Stroke stroke0(brush->ink_brush(), batch.value());
  constexpr InkStrokeId kStrokeId(1);
  engine->ApplyStroke(kPageIndex, kStrokeId, stroke0);
  engine->DiscardStroke(kPageIndex, kStrokeId);

  // The page at `kPageIndex` should still not be allowed to unload, since
  // `engine` is holding onto page objects within that page.
  EXPECT_TRUE(engine->edited_pages_unload_preventers_for_testing().contains(
      kPageIndex));
}

TEST_P(PDFiumEngineInkDrawTest, ThumbnailsContainStrokes) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);

  static constexpr int kPageIndex = 0;
  static constexpr float kDevicePixelRatio = 1;
  // Note that this is not the same size as pdf/test/data/blank.png.
  static constexpr gfx::Size kExpectedImageSize(140, 140);
  // Since blank.pdf renders at all white pixels, check by just counting the
  // pixels. The raw image data has 4 components per pixel.
  const size_t kExpectedWhiteComponentCount = kExpectedImageSize.GetArea() * 4;
  {
    base::test::TestFuture<Thumbnail> future;
    engine->RequestThumbnail(kPageIndex, kDevicePixelRatio,
                             future.GetCallback());
    ASSERT_TRUE(future.Wait());

    Thumbnail thumbnail = future.Take();
    ASSERT_EQ(kExpectedImageSize, thumbnail.image_size());
    EXPECT_THAT(thumbnail.GetImageData(),
                Contains(0xFF).Times(kExpectedWhiteComponentCount));
  }

  // Draw 2 strokes.
  auto pen_brush = std::make_unique<PdfInkBrush>(PdfInkBrush::Type::kPen,
                                                 SK_ColorRED, /*size=*/4.0f);
  static constexpr auto kPenInputs = std::to_array<PdfInkInputData>({
      {{5.0f, 5.0f}, base::Seconds(0.0f)},
      {{50.0f, 5.0f}, base::Seconds(0.1f)},
  });
  auto highlighter_brush = std::make_unique<PdfInkBrush>(
      PdfInkBrush::Type::kHighlighter, SK_ColorCYAN, /*size=*/6.0f);
  static constexpr auto kHighlighterInputs = std::to_array<PdfInkInputData>({
      {{75.0f, 5.0f}, base::Seconds(0.0f)},
      {{75.0f, 60.0f}, base::Seconds(0.1f)},
  });
  std::optional<ink::StrokeInputBatch> pen_inputs =
      CreateInkInputBatch(kPenInputs);
  ASSERT_TRUE(pen_inputs.has_value());
  std::optional<ink::StrokeInputBatch> highlighter_inputs =
      CreateInkInputBatch(kHighlighterInputs);
  ASSERT_TRUE(highlighter_inputs.has_value());
  ink::Stroke pen_stroke(pen_brush->ink_brush(), pen_inputs.value());
  ink::Stroke highlighter_stroke(highlighter_brush->ink_brush(),
                                 highlighter_inputs.value());
  static constexpr InkStrokeId kPenStrokeId(1);
  static constexpr InkStrokeId kHighlighterStrokeId(2);
  engine->ApplyStroke(kPageIndex, kPenStrokeId, pen_stroke);
  engine->ApplyStroke(kPageIndex, kHighlighterStrokeId, highlighter_stroke);

  {
    base::test::TestFuture<Thumbnail> future;
    engine->RequestThumbnail(kPageIndex, kDevicePixelRatio,
                             future.GetCallback());
    ASSERT_TRUE(future.Wait());

    Thumbnail thumbnail = future.Take();
    ASSERT_EQ(kExpectedImageSize, thumbnail.image_size());
    // The thumbnail should now contain the strokes, so it should contain
    // non-white pixels.
    EXPECT_THAT(thumbnail.GetImageData(), Contains(testing::Ne(0xFF)));
  }
}

TEST_P(PDFiumEngineInkDrawTest, RotatedPdf) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("rotated_multi_page_cropped.pdf"));
  ASSERT_TRUE(engine);

  // Draw 2 strokes.
  auto pen_brush = std::make_unique<PdfInkBrush>(PdfInkBrush::Type::kPen,
                                                 SK_ColorRED, /*size=*/4.0f);
  constexpr auto kPenInputs = std::to_array<PdfInkInputData>({
      {{5.0f, 5.0f}, base::Seconds(0.0f)},
      {{50.0f, 5.0f}, base::Seconds(0.1f)},
  });
  auto highlighter_brush = std::make_unique<PdfInkBrush>(
      PdfInkBrush::Type::kHighlighter, SK_ColorCYAN, /*size=*/6.0f);
  constexpr auto kHighlighterInputs = std::to_array<PdfInkInputData>({
      {{75.0f, 5.0f}, base::Seconds(0.0f)},
      {{75.0f, 60.0f}, base::Seconds(0.1f)},
  });
  std::optional<ink::StrokeInputBatch> pen_inputs =
      CreateInkInputBatch(kPenInputs);
  ASSERT_TRUE(pen_inputs.has_value());
  std::optional<ink::StrokeInputBatch> highlighter_inputs =
      CreateInkInputBatch(kHighlighterInputs);
  ASSERT_TRUE(highlighter_inputs.has_value());
  ink::Stroke pen_stroke(pen_brush->ink_brush(), pen_inputs.value());
  ink::Stroke highlighter_stroke(highlighter_brush->ink_brush(),
                                 highlighter_inputs.value());
  constexpr InkStrokeId kPenStrokeId(1);
  constexpr InkStrokeId kHighlighterStrokeId(2);
  constexpr int kPageIndex = 1;
  engine->ApplyStroke(kPageIndex, kPenStrokeId, pen_stroke);
  engine->ApplyStroke(kPageIndex, kHighlighterStrokeId, highlighter_stroke);

  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  // Verify the visibility of strokes for in-memory PDF.
  constexpr gfx::Size kPageSizeInPoints(500, 350);
  const base::FilePath kExpectedFilePath(GetInkTestDataFilePath(
      FILE_PATH_LITERAL("rotated_multi_page_cropped1.png")));
  CheckPdfRendering(page.GetPage(), kPageSizeInPoints, kExpectedFilePath);

  // Getting the save data should now have the new strokes.
  // Verify visibility of strokes in that copy.  Must call GetSaveData()
  // before checking mark objects count, so that the PDF gets regenerated.
  std::vector<uint8_t> saved_pdf_data = engine->GetSaveData();
  ASSERT_FALSE(saved_pdf_data.empty());
  CheckPdfRendering(saved_pdf_data, kPageIndex, kPageSizeInPoints,
                    kExpectedFilePath);
}

// Don't be concerned about any slight rendering differences in AGG vs. Skia,
// covering one of these is sufficient for checking how data is written out.
INSTANTIATE_TEST_SUITE_P(All, PDFiumEngineInkDrawTest, testing::Values(false));

class PDFiumEngineInkDrawTextTest : public PDFiumTestBase {
 protected:
  static FontId AddDefaultFont(PDFiumEngine* engine) {
    sk_sp<SkTypeface> default_font = skia::DefaultTypeface();
    sk_sp<SkData> serialized_font = default_font->serialize();
    FontId font_id = static_cast<FontId>(default_font->uniqueID());
    engine->AddFont(font_id, "default", gfx::SkDataToSpan(serialized_font));
    return font_id;
  }

  struct DrawTextData {
    std::vector<uint32_t> glyphs;
    std::vector<float> glyph_positions;
    std::u16string text;
  };

  static DrawTextData GetGlyphsForText(std::string_view text, float font_size) {
    CHECK(!text.empty());
    SkFont default_font(skia::DefaultTypeface(), font_size);

    size_t glyph_count =
        default_font.countText(text.data(), text.size(), SkTextEncoding::kUTF8);
    CHECK_GT(glyph_count, 0u);

    std::vector<SkGlyphID> sk_glyphs(glyph_count);
    size_t actual_glyph_count = default_font.textToGlyphs(
        text.data(), text.size(), SkTextEncoding::kUTF8, sk_glyphs);
    CHECK_EQ(glyph_count, actual_glyph_count);

    std::vector<SkScalar> sk_xpos(sk_glyphs.size());
    default_font.getXPos(sk_glyphs, sk_xpos);

    return DrawTextData{
        .glyphs = std::vector<uint32_t>(sk_glyphs.begin(), sk_glyphs.end()),
        .glyph_positions = std::vector<float>(sk_xpos.begin(), sk_xpos.end()),
        .text = base::UTF8ToUTF16(text),
    };
  }

  static InkTextBoxAttributes SampleInkTextBoxAttributes() {
    return InkTextBoxAttributes{
        .rect = gfx::RectF(20.0f, 20.0f, 100.0f, 100.0f),
        .color = SK_ColorBLACK,
        .css_font_size = 10.0f,
        .typeface = TextTypeface::kSansSerif,
        .alignment = TextAlignment::kLeft,
        .orientation = 0,
        .viewport_orientation = PageOrientation::kOriginal,
        .styles =
            {
                .is_bold = false,
                .is_italic = false,
            },
        .text = "Hello!",
    };
  }

  float FontAscent(PDFiumEngine* engine, FontId font_id, float css_font_size) {
    FPDF_FONT font = engine->GetAddedFont(font_id);
    CHECK(font);
    float ascent;
    CHECK(FPDFFont_GetAscent(font, css_font_size, &ascent));
    return ascent;
  }

  void DrawAndVerifyMarks(PDFiumEngine* engine,
                          PDFiumPage& page,
                          FontId font_id,
                          const DrawTextData& text_data,
                          InkTextId ink_text_id,
                          int expected_textbox_id) {
    int initial_obj_count = FPDFPage_CountObjects(page.GetPage());

    const InkTextBoxAttributes attributes = SampleInkTextBoxAttributes();
    engine->DrawText(page.index(), ink_text_id,
                     {InkTextLine(InkTextInfo(
                         font_id, text_data.glyphs, text_data.glyph_positions,
                         /*location=*/gfx::RectF(0.0f, 0.0f, 100.0f, 20.0f),
                         /*is_horizontal=*/true, text_data.text))},
                     FontAscent(engine, font_id, attributes.css_font_size),
                     /*pdf_zoom=*/1.0, attributes);

    int new_obj_count = FPDFPage_CountObjects(page.GetPage());
    ASSERT_EQ(new_obj_count, initial_obj_count + 1);

    // The new object should be at the end.
    FPDF_PAGEOBJECT new_obj =
        FPDFPage_GetObject(page.GetPage(), new_obj_count - 1);

    const bool is_ascii = base::IsStringASCII(text_data.text);
    ASSERT_EQ(is_ascii ? 1 : 2, FPDFPageObj_CountMarks(new_obj));

    FPDF_PAGEOBJECTMARK mark1 = FPDFPageObj_GetMark(new_obj, 0);
    ASSERT_EQ(kInkTextAnnotationIdentifierKey,
              base::UTF16ToUTF8(GetPageObjectMarkName(mark1)));
    EXPECT_THAT(GetPageObjectMarkIntParam(mark1, "TextboxId"),
                Optional(expected_textbox_id));

    if (!is_ascii) {
      FPDF_PAGEOBJECTMARK mark2 = FPDFPageObj_GetMark(new_obj, 1);
      ASSERT_EQ("Span", base::UTF16ToUTF8(GetPageObjectMarkName(mark2)));
      EXPECT_THAT(GetPageObjectMarkBlobParam(mark2, "ActualText"),
                  Optional(ResultOf(UTF16BEBlobToString, text_data.text)));
    }
  }
};

TEST_P(PDFiumEngineInkDrawTextTest, DrawText) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  int page_count = FPDF_GetPageCount(engine->doc());
  ASSERT_EQ(page_count, 1);

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);
  CheckPdfRenderingIsBlank200x200(page.GetPage());

  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kTextToDraw = "Hello!";
  DrawTextData text_data = GetGlyphsForText(kTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());
  ASSERT_FALSE(text_data.glyph_positions.empty());

  // Draw some text.
  const InkTextBoxAttributes attributes = SampleInkTextBoxAttributes();
  engine->DrawText(kPageIndex, InkTextId(0),
                   {InkTextLine(InkTextInfo(
                       font_id, text_data.glyphs, text_data.glyph_positions,
                       /*location=*/gfx::RectF(0.0f, 0.0f, 100.0f, 20.0f),
                       /*is_horizontal=*/true, text_data.text))},
                   FontAscent(engine.get(), font_id, attributes.css_font_size),
                   /*pdf_zoom=*/1.0, attributes);

  // Verify the rendering of text for in-memory PDF.
  const gfx::Size& kPageSizeInPoints = kBlankPageSizeInPoints;
  const base::FilePath kAppliedTextFilePath(GetInkTestDataFilePath(
      GetTestDataPathWithPlatformSuffix("applied_text_hello.png")));
  CheckPdfRendering(page.GetPage(), kPageSizeInPoints, kAppliedTextFilePath);
}

TEST_P(PDFiumEngineInkDrawTextTest, DiscardTextClearsBlockHighlight) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({500, 500});

  constexpr int kPageIndex = 0;
  FontId font_id = AddDefaultFont(engine.get());
  DrawTextData text_data = GetGlyphsForText("Hello!", /*font_size=*/10.0f);
  const InkTextBoxAttributes attributes = SampleInkTextBoxAttributes();
  engine->DrawText(kPageIndex, InkTextId(0),
                   {InkTextLine(InkTextInfo(
                       font_id, text_data.glyphs, text_data.glyph_positions,
                       /*location=*/gfx::RectF(0.0f, 0.0f, 100.0f, 20.0f),
                       /*is_horizontal=*/true, text_data.text))},
                   FontAscent(engine.get(), font_id, attributes.css_font_size),
                   /*pdf_zoom=*/1.0, attributes);
  ASSERT_EQ(u"Hello!", engine->GetPageText(kPageIndex));
  engine->SetBlockHighlight({kPageIndex, 0}, {kPageIndex, 6});

  // Discarding the text removes the characters that the block highlight refers
  // to, so the block highlight must be cleared.
  engine->DiscardText(InkTextId(0));
  ASSERT_THAT(engine->GetPageText(kPageIndex), IsEmpty());

  // Changing the zoom makes highlights recalculate their screen rects, which
  // would crash for ranges of removed characters.
  engine->ZoomUpdated(2.0);
  engine->ClearBlockHighlight();
}

TEST_P(PDFiumEngineInkDrawTextTest, DrawTextSyntheticBoldItalic) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  int page_count = FPDF_GetPageCount(engine->doc());
  ASSERT_EQ(page_count, 1);

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kTextToDraw = "Hello!";
  constexpr float kFontSize = 24.0f;
  DrawTextData text_data =
      GetGlyphsForText(kTextToDraw, /*font_size=*/kFontSize);
  ASSERT_FALSE(text_data.glyphs.empty());

  // Draw some text with synthetic bold and italic.
  InkTextBoxAttributes attribute = SampleInkTextBoxAttributes();
  attribute.css_font_size = kFontSize;
  engine->DrawText(kPageIndex, InkTextId(0),
                   {InkTextLine(InkTextInfo(
                       font_id, text_data.glyphs, text_data.glyph_positions,
                       /*location=*/gfx::RectF(0.0f, 0.0f, 100.0f, 20.0f),
                       /*is_horizontal=*/true,
                       /*is_synthetic_bold=*/true,
                       /*is_synthetic_italic=*/true, text_data.text,
                       /*join_prev_actualtext=*/false))},
                   FontAscent(engine.get(), font_id, attribute.css_font_size),
                   /*pdf_zoom=*/1.0, attribute);

  // Verify the rendering of text with synthetic bold and italic.
  const gfx::Size& kPageSizeInPoints = kBlankPageSizeInPoints;
  const base::FilePath kExpectedFilePath(GetInkTestDataFilePath(
      GetTestDataPathWithPlatformSuffix("applied_text_bold_italic.png")));
  CheckPdfRendering(page.GetPage(), kPageSizeInPoints, kExpectedFilePath);
}

TEST_P(PDFiumEngineInkDrawTextTest, DrawTextEmojiWithoutFontDoesNotCrash) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  int page_count = FPDF_GetPageCount(engine->doc());
  ASSERT_EQ(page_count, 1);

  TestFont emoji_font = GetTestEmojiFont();
  ASSERT_TRUE(emoji_font.serialized_font);
  FontId id = emoji_font.font_id;

  // Attempting to add Noto Color Emoji font should not crash. It will fail to
  // load in PDFium due to missing PNG support, and return gracefully.
  engine->AddFont(id, "NotoColorEmoji",
                  gfx::SkDataToSpan(emoji_font.serialized_font));

  // Draw emoji with the failed font. It should not crash.
  std::u16string emoji_text = u"\U0001F603";
  // Placeholder glyphs.
  DrawTextData text_data = GetGlyphsForText("?", /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());

  constexpr int kPageIndex = 0;
  const InkTextBoxAttributes attributes = SampleInkTextBoxAttributes();
  engine->DrawText(kPageIndex, InkTextId(0),
                   {InkTextLine(InkTextInfo(
                       id, text_data.glyphs, text_data.glyph_positions,
                       /*location=*/gfx::RectF(0.0f, 0.0f, 100.0f, 20.0f),
                       /*is_horizontal=*/true, emoji_text))},
                   /*ascent=*/8.0f,
                   /*pdf_zoom=*/1.0, attributes);
}

TEST_P(PDFiumEngineInkDrawTextTest, StrokeTextStrokeOverlap) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  // 1. Draw a red stroke.
  auto pen_brush1 = std::make_unique<PdfInkBrush>(PdfInkBrush::Type::kPen,
                                                  SK_ColorRED, /*size=*/5.0f);
  static constexpr auto kPenInputs1 = std::to_array<PdfInkInputData>({
      {{10.0f, 25.0f}, base::Seconds(0.0f)},
      {{90.0f, 25.0f}, base::Seconds(0.1f)},
  });
  std::optional<ink::StrokeInputBatch> pen_inputs1 =
      CreateInkInputBatch(kPenInputs1);
  ASSERT_TRUE(pen_inputs1.has_value());
  ink::Stroke stroke1(pen_brush1->ink_brush(), pen_inputs1.value());
  constexpr InkStrokeId kStrokeId1(1);
  engine->ApplyStroke(kPageIndex, kStrokeId1, stroke1);

  // 2. Draw text that overlaps the first stroke.
  FontId font_id = AddDefaultFont(engine.get());
  static constexpr char kTextToDraw[] = "Overlap";
  DrawTextData text_data = GetGlyphsForText(kTextToDraw, /*font_size=*/20.0f);
  ASSERT_FALSE(text_data.glyphs.empty());
  ASSERT_FALSE(text_data.glyph_positions.empty());

  // Place the text box such that it overlaps the first stroke (which is at
  // y=25). The text box rect will be from y=15 to y=35.
  InkTextBoxAttributes attributes{
      .rect = gfx::RectF(10.0f, 15.0f, 80.0f, 20.0f),
      .color = SK_ColorBLACK,
      .css_font_size = 20.0f,
      .typeface = TextTypeface::kSansSerif,
      .alignment = TextAlignment::kLeft,
      .orientation = 0,
      .viewport_orientation = PageOrientation::kOriginal,
      .styles =
          {
              .is_bold = false,
              .is_italic = false,
          },
      .text = kTextToDraw,
  };
  engine->DrawText(kPageIndex, InkTextId(0),
                   {InkTextLine(InkTextInfo(
                       font_id, text_data.glyphs, text_data.glyph_positions,
                       /*location=*/gfx::RectF(0.0f, 0.0f, 80.0f, 20.0f),
                       /*is_horizontal=*/true, text_data.text))},
                   FontAscent(engine.get(), font_id, attributes.css_font_size),
                   /*pdf_zoom=*/1.0, attributes);

  // 3. Draw a blue stroke that overlaps both the first stroke and the text.
  // Draw it vertically from y=5 to y=45, crossing y=25 (stroke1) and the text
  // box (y=15 to 35).
  auto pen_brush2 = std::make_unique<PdfInkBrush>(PdfInkBrush::Type::kPen,
                                                  SK_ColorBLUE, /*size=*/5.0f);
  static constexpr auto kPenInputs2 = std::to_array<PdfInkInputData>({
      {{18.0f, 5.0f}, base::Seconds(0.0f)},
      {{18.0f, 45.0f}, base::Seconds(0.1f)},
  });
  std::optional<ink::StrokeInputBatch> pen_inputs2 =
      CreateInkInputBatch(kPenInputs2);
  ASSERT_TRUE(pen_inputs2.has_value());
  ink::Stroke stroke2(pen_brush2->ink_brush(), pen_inputs2.value());
  constexpr InkStrokeId kStrokeId2(2);
  engine->ApplyStroke(kPageIndex, kStrokeId2, stroke2);

  // Verify the rendering of stroke text stroke overlaps.
  const gfx::Size& kPageSizeInPoints = kBlankPageSizeInPoints;
  const base::FilePath kExpectedFilePath(GetInkTestDataFilePath(
      GetTestDataPathWithPlatformSuffix("stroke_text_stroke_overlap.png")));
  CheckPdfRendering(page.GetPage(), kPageSizeInPoints, kExpectedFilePath);
}

TEST_P(PDFiumEngineInkDrawTextTest, RotatedTextbox90Degrees) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kTextToDraw = "Hello!";
  DrawTextData text_data = GetGlyphsForText(kTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());

  InkTextBoxAttributes attribute = SampleInkTextBoxAttributes();
  attribute.rect = gfx::RectF(10.0f, 20.0f, 100.0f, 30.0f);
  // Rotate 90 degrees clockwise.
  attribute.orientation = 1;
  engine->DrawText(kPageIndex, InkTextId(0),
                   {InkTextLine(InkTextInfo(
                       font_id, text_data.glyphs, text_data.glyph_positions,
                       /*location=*/gfx::RectF(0.0f, 0.0f, 100.0f, 20.0f),
                       /*is_horizontal=*/true, text_data.text))},
                   FontAscent(engine.get(), font_id, attribute.css_font_size),
                   /*pdf_zoom=*/1.0, attribute);

  int obj_count = FPDFPage_CountObjects(page.GetPage());
  ASSERT_EQ(1, obj_count);
  FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page.GetPage(), 0);

  FS_MATRIX matrix;
  ASSERT_TRUE(FPDFPageObj_GetMatrix(obj, &matrix));
  // Reading direction (a, b) points down in PDF space (0, -1).
  EXPECT_FLOAT_EQ(matrix.a, 0.0f);
  EXPECT_FLOAT_EQ(matrix.b, -1.0f);
  EXPECT_FLOAT_EQ(matrix.c, 1.0f);
  EXPECT_FLOAT_EQ(matrix.d, 0.0f);
#if BUILDFLAG(IS_WIN)
  constexpr float kExpectedE = 74.407501f;
#elif BUILDFLAG(IS_MAC)
  constexpr float kExpectedE = 76.724998f;
#else
  constexpr float kExpectedE = 75.540001f;
#endif
  EXPECT_FLOAT_EQ(matrix.e, kExpectedE);
  EXPECT_FLOAT_EQ(matrix.f, 185.0f);

  const gfx::Size& kPageSizeInPoints = kBlankPageSizeInPoints;
  const base::FilePath kAppliedTextFilePath(
      GetInkTestDataFilePath(GetTestDataPathWithPlatformSuffix(
          "applied_text_hello_rotated_textbox_90.png")));
  CheckPdfRendering(page.GetPage(), kPageSizeInPoints, kAppliedTextFilePath);
}

TEST_P(PDFiumEngineInkDrawTextTest, RotatedTextbox180Degrees) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kTextToDraw = "Hello!";
  DrawTextData text_data = GetGlyphsForText(kTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());

  InkTextBoxAttributes attribute = SampleInkTextBoxAttributes();
  attribute.rect = gfx::RectF(10.0f, 20.0f, 100.0f, 30.0f);
  // Rotate 180 degrees clockwise.
  attribute.orientation = 2;
  engine->DrawText(kPageIndex, InkTextId(0),
                   {InkTextLine(InkTextInfo(
                       font_id, text_data.glyphs, text_data.glyph_positions,
                       /*location=*/gfx::RectF(0.0f, 0.0f, 80.0f, 10.0f),
                       /*is_horizontal=*/true, text_data.text))},
                   FontAscent(engine.get(), font_id, attribute.css_font_size),
                   /*pdf_zoom=*/1.0, attribute);

  int obj_count = FPDFPage_CountObjects(page.GetPage());
  ASSERT_EQ(1, obj_count);
  FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page.GetPage(), 0);

  FS_MATRIX matrix;
  ASSERT_TRUE(FPDFPageObj_GetMatrix(obj, &matrix));
  // Reading direction (a, b) points left in PDF space (-1, 0).
  EXPECT_FLOAT_EQ(matrix.a, -1.0f);
  EXPECT_FLOAT_EQ(matrix.b, 0.0f);
  EXPECT_FLOAT_EQ(matrix.c, 0.0f);
  EXPECT_FLOAT_EQ(matrix.d, -1.0f);
  EXPECT_FLOAT_EQ(matrix.e, 82.5f);
#if BUILDFLAG(IS_WIN)
  constexpr float kExpectedF = 170.5925f;
#elif BUILDFLAG(IS_MAC)
  constexpr float kExpectedF = 168.27499f;
#else
  constexpr float kExpectedF = 169.46001f;
#endif
  EXPECT_FLOAT_EQ(matrix.f, kExpectedF);

  const gfx::Size& kPageSizeInPoints = kBlankPageSizeInPoints;
  const base::FilePath kAppliedTextFilePath(
      GetInkTestDataFilePath(GetTestDataPathWithPlatformSuffix(
          "applied_text_hello_rotated_textbox_180.png")));
  CheckPdfRendering(page.GetPage(), kPageSizeInPoints, kAppliedTextFilePath);
}

TEST_P(PDFiumEngineInkDrawTextTest, RotatedTextbox270Degrees) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kTextToDraw = "Hello!";
  DrawTextData text_data = GetGlyphsForText(kTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());

  InkTextBoxAttributes attribute = SampleInkTextBoxAttributes();
  attribute.rect = gfx::RectF(10.0f, 20.0f, 30.0f, 100.0f);
  // Rotate 270 degrees clockwise.
  attribute.orientation = 3;
  engine->DrawText(kPageIndex, InkTextId(0),
                   {InkTextLine(InkTextInfo(
                       font_id, text_data.glyphs, text_data.glyph_positions,
                       /*location=*/gfx::RectF(10.0f, 0.0f, 10.0f, 80.0f),
                       /*is_horizontal=*/true, text_data.text))},
                   FontAscent(engine.get(), font_id, attribute.css_font_size),
                   /*pdf_zoom=*/1.0, attribute);

  int obj_count = FPDFPage_CountObjects(page.GetPage());
  ASSERT_EQ(1, obj_count);
  FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page.GetPage(), 0);

  FS_MATRIX matrix;
  ASSERT_TRUE(FPDFPageObj_GetMatrix(obj, &matrix));
  // Reading direction (a, b) points up in PDF space (0, 1).
  EXPECT_FLOAT_EQ(matrix.a, 0.0f);
  EXPECT_FLOAT_EQ(matrix.b, 1.0f);
  EXPECT_FLOAT_EQ(matrix.c, -1.0f);
  EXPECT_FLOAT_EQ(matrix.d, 0.0f);
#if BUILDFLAG(IS_WIN)
  constexpr float kExpectedE = 23.092501f;
#elif BUILDFLAG(IS_MAC)
  constexpr float kExpectedE = 20.775002f;
#else
  constexpr float kExpectedE = 21.96f;
#endif
  EXPECT_FLOAT_EQ(matrix.e, kExpectedE);
  EXPECT_FLOAT_EQ(matrix.f, 125.0f);

  const gfx::Size& kPageSizeInPoints = kBlankPageSizeInPoints;
  const base::FilePath kAppliedTextFilePath(
      GetInkTestDataFilePath(GetTestDataPathWithPlatformSuffix(
          "applied_text_hello_rotated_textbox_270.png")));
  CheckPdfRendering(page.GetPage(), kPageSizeInPoints, kAppliedTextFilePath);
}

TEST_P(PDFiumEngineInkDrawTextTest, DrawTextRotatedViewport90) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);

  // Rotate viewport once (90 degrees).
  engine->RotateClockwise();

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kTextToDraw = "Hello!";
  DrawTextData text_data = GetGlyphsForText(kTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());

  // Canonical box is horizontal (width 100, height 30), with no rotations.
  InkTextBoxAttributes attribute = SampleInkTextBoxAttributes();
  attribute.rect = gfx::RectF(10.0f, 20.0f, 100.0f, 30.0f);
  attribute.orientation = 0;
  attribute.viewport_orientation = PageOrientation::kClockwise90;

  // On screen, text_rotations = (1 + 0) % 4 = 1 (vertical-rl).
  // In vertical writing modes, Blink returns location with width representing
  // line height / font size, and height representing text length.
  engine->DrawText(kPageIndex, InkTextId(0),
                   {InkTextLine(InkTextInfo(
                       font_id, text_data.glyphs, text_data.glyph_positions,
                       /*location=*/gfx::RectF(20.0f, 0.0f, 10.0f, 80.0f),
                       /*is_horizontal=*/true, text_data.text))},
                   FontAscent(engine.get(), font_id, attribute.css_font_size),
                   /*pdf_zoom=*/1.0, attribute);

  int obj_count = FPDFPage_CountObjects(page.GetPage());
  ASSERT_EQ(1, obj_count);
  FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page.GetPage(), 0);

  FS_MATRIX matrix;
  ASSERT_TRUE(FPDFPageObj_GetMatrix(obj, &matrix));
  // Reading direction (a, b) points right in PDF space (1, 0).
  EXPECT_FLOAT_EQ(matrix.a, 1.0f);
  EXPECT_FLOAT_EQ(matrix.b, 0.0f);
  EXPECT_FLOAT_EQ(matrix.c, 0.0f);
  EXPECT_FLOAT_EQ(matrix.d, 1.0f);
  EXPECT_FLOAT_EQ(matrix.e, 7.5f);
#if BUILDFLAG(IS_WIN)
  constexpr float kExpectedF = 176.9075f;
#elif BUILDFLAG(IS_MAC)
  constexpr float kExpectedF = 179.22501f;
#else
  constexpr float kExpectedF = 178.03999f;
#endif
  EXPECT_FLOAT_EQ(matrix.f, kExpectedF);
}

TEST_P(PDFiumEngineInkDrawTextTest, DrawTextRotatedViewport180) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);

  // Rotate viewport twice (180 degrees).
  engine->RotateClockwise();
  engine->RotateClockwise();

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kTextToDraw = "Hello!";
  DrawTextData text_data = GetGlyphsForText(kTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());

  // Canonical box is horizontal (width 100, height 30), with no rotations.
  InkTextBoxAttributes attribute = SampleInkTextBoxAttributes();
  attribute.rect = gfx::RectF(10.0f, 20.0f, 100.0f, 30.0f);
  attribute.orientation = 0;
  attribute.viewport_orientation = PageOrientation::kClockwise180;

  // On screen, text_rotations = (2 + 0) % 4 = 2 (transform: rotate(180deg)).
  // Layout coordinates are unrotated, so text run is at (0,0).
  engine->DrawText(kPageIndex, InkTextId(0),
                   {InkTextLine(InkTextInfo(
                       font_id, text_data.glyphs, text_data.glyph_positions,
                       /*location=*/gfx::RectF(0.0f, 0.0f, 80.0f, 10.0f),
                       /*is_horizontal=*/true, text_data.text))},
                   FontAscent(engine.get(), font_id, attribute.css_font_size),
                   /*pdf_zoom=*/1.0, attribute);

  int obj_count = FPDFPage_CountObjects(page.GetPage());
  ASSERT_EQ(1, obj_count);
  FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page.GetPage(), 0);

  FS_MATRIX matrix;
  ASSERT_TRUE(FPDFPageObj_GetMatrix(obj, &matrix));
  // Reading direction (a, b) points right in PDF space (1, 0).
  EXPECT_FLOAT_EQ(matrix.a, 1.0f);
  EXPECT_FLOAT_EQ(matrix.b, 0.0f);
  EXPECT_FLOAT_EQ(matrix.c, 0.0f);
  EXPECT_FLOAT_EQ(matrix.d, 1.0f);
  EXPECT_FLOAT_EQ(matrix.e, 7.5f);
#if BUILDFLAG(IS_WIN)
  constexpr float kExpectedF = 176.9075f;
#elif BUILDFLAG(IS_MAC)
  constexpr float kExpectedF = 179.22501f;
#else
  constexpr float kExpectedF = 178.03999f;
#endif
  EXPECT_FLOAT_EQ(matrix.f, kExpectedF);
}

TEST_P(PDFiumEngineInkDrawTextTest, DrawTextRotatedViewport270) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);

  // Rotate viewport 3 times (270 degrees).
  engine->RotateClockwise();
  engine->RotateClockwise();
  engine->RotateClockwise();

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kTextToDraw = "Hello!";
  DrawTextData text_data = GetGlyphsForText(kTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());

  // Canonical box is horizontal (width 100, height 30), with no rotations.
  InkTextBoxAttributes attribute = SampleInkTextBoxAttributes();
  attribute.rect = gfx::RectF(10.0f, 20.0f, 100.0f, 30.0f);
  attribute.orientation = 0;
  attribute.viewport_orientation = PageOrientation::kClockwise270;

  // On screen, text_rotations = (3 + 0) % 4 = 3 (sideways-lr).
  // In vertical writing modes, Blink returns location with width representing
  // line height / font size, and height representing text length.
  engine->DrawText(kPageIndex, InkTextId(0),
                   {InkTextLine(InkTextInfo(
                       font_id, text_data.glyphs, text_data.glyph_positions,
                       /*location=*/gfx::RectF(10.0f, 0.0f, 10.0f, 80.0f),
                       /*is_horizontal=*/true, text_data.text))},
                   FontAscent(engine.get(), font_id, attribute.css_font_size),
                   /*pdf_zoom=*/1.0, attribute);

  int obj_count = FPDFPage_CountObjects(page.GetPage());
  ASSERT_EQ(1, obj_count);
  FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page.GetPage(), 0);

  FS_MATRIX matrix;
  ASSERT_TRUE(FPDFPageObj_GetMatrix(obj, &matrix));
  // Reading direction (a, b) points right in PDF space (1, 0).
  EXPECT_FLOAT_EQ(matrix.a, 1.0f);
  EXPECT_FLOAT_EQ(matrix.b, 0.0f);
  EXPECT_FLOAT_EQ(matrix.c, 0.0f);
  EXPECT_FLOAT_EQ(matrix.d, 1.0f);
  EXPECT_FLOAT_EQ(matrix.e, 22.5f);
#if BUILDFLAG(IS_WIN)
  constexpr float kExpectedF = 169.4075f;
#elif BUILDFLAG(IS_MAC)
  constexpr float kExpectedF = 171.72501f;
#else
  constexpr float kExpectedF = 170.54001f;
#endif
  EXPECT_FLOAT_EQ(matrix.f, kExpectedF);
}

TEST_P(PDFiumEngineInkDrawTextTest, RotatedViewport180RotatedTextbox270) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);

  // Rotate viewport twice (180 degrees).
  engine->RotateClockwise();
  engine->RotateClockwise();

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kTextToDraw = "Hello!";
  DrawTextData text_data = GetGlyphsForText(kTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());

  // Canonical box is vertical (width 30, height 100), rotated 270 degrees
  // clockwise.
  InkTextBoxAttributes attribute = SampleInkTextBoxAttributes();
  attribute.rect = gfx::RectF(10.0f, 20.0f, 30.0f, 100.0f);
  attribute.orientation = 3;
  attribute.viewport_orientation = PageOrientation::kClockwise180;

  // On screen, text_rotations = (2 + 3) % 4 = 1 (vertical-rl).
  // In vertical writing modes, Blink returns location with width representing
  // line height / font size, and height representing text length.
  engine->DrawText(kPageIndex, InkTextId(0),
                   {InkTextLine(InkTextInfo(
                       font_id, text_data.glyphs, text_data.glyph_positions,
                       /*location=*/gfx::RectF(20.0f, 0.0f, 10.0f, 80.0f),
                       /*is_horizontal=*/true, text_data.text))},
                   FontAscent(engine.get(), font_id, attribute.css_font_size),
                   /*pdf_zoom=*/1.0, attribute);

  int obj_count = FPDFPage_CountObjects(page.GetPage());
  ASSERT_EQ(1, obj_count);
  FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page.GetPage(), 0);

  FS_MATRIX matrix;
  ASSERT_TRUE(FPDFPageObj_GetMatrix(obj, &matrix));
  // Reading direction (a, b) points up in PDF space (0, 1).
  EXPECT_FLOAT_EQ(matrix.a, 0.0f);
  EXPECT_FLOAT_EQ(matrix.b, 1.0f);
  EXPECT_FLOAT_EQ(matrix.c, -1.0f);
  EXPECT_FLOAT_EQ(matrix.d, 0.0f);
#if BUILDFLAG(IS_WIN)
  constexpr float kExpectedE = 15.5925f;
#elif BUILDFLAG(IS_MAC)
  constexpr float kExpectedE = 13.275f;
#else
  constexpr float kExpectedE = 14.46f;
#endif
  EXPECT_FLOAT_EQ(matrix.e, kExpectedE);
  EXPECT_FLOAT_EQ(matrix.f, 110.0f);
}

TEST_P(PDFiumEngineInkDrawTextTest,
       DrawTextWithMismatchingViewportOrientation) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kTextToDraw = "Hello!";
  DrawTextData text_data = GetGlyphsForText(kTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());

  // Draw text when current viewport is 180 degrees and commit viewport is 0.
  {
    engine->RotateClockwise();
    engine->RotateClockwise();

    InkTextBoxAttributes attribute = SampleInkTextBoxAttributes();
    attribute.rect = gfx::RectF(10.0f, 20.0f, 100.0f, 30.0f);
    attribute.orientation = 0;
    attribute.viewport_orientation = PageOrientation::kOriginal;

    engine->DrawText(kPageIndex, InkTextId(0),
                     {InkTextLine(InkTextInfo(
                         font_id, text_data.glyphs, text_data.glyph_positions,
                         /*location=*/gfx::RectF(0.0f, 0.0f, 80.0f, 10.0f),
                         /*is_horizontal=*/true, text_data.text))},
                     FontAscent(engine.get(), font_id, attribute.css_font_size),
                     /*pdf_zoom=*/1.0, attribute);

    ASSERT_EQ(1, FPDFPage_CountObjects(page.GetPage()));
    FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page.GetPage(), 0);

    FS_MATRIX matrix;
    ASSERT_TRUE(FPDFPageObj_GetMatrix(obj, &matrix));
    EXPECT_FLOAT_EQ(matrix.a, 1.0f);
    EXPECT_FLOAT_EQ(matrix.b, 0.0f);
    EXPECT_FLOAT_EQ(matrix.c, 0.0f);
    EXPECT_FLOAT_EQ(matrix.d, 1.0f);
    EXPECT_FLOAT_EQ(matrix.e, 7.5f);
#if BUILDFLAG(IS_WIN)
    constexpr float kExpectedF = 176.9075f;
#elif BUILDFLAG(IS_MAC)
    constexpr float kExpectedF = 179.22501f;
#else
    constexpr float kExpectedF = 178.04f;
#endif
    EXPECT_FLOAT_EQ(matrix.f, kExpectedF);
  }

  // Draw text when current viewport is 90 degrees CCW and commit viewport is
  // 180 degrees.
  {
    // Engine is at 180 degrees. Rotate to 90 degrees CCW.
    engine->RotateCounterclockwise();

    InkTextBoxAttributes attribute = SampleInkTextBoxAttributes();
    attribute.rect = gfx::RectF(10.0f, 20.0f, 100.0f, 15.0f);
    attribute.orientation = 2;
    attribute.viewport_orientation = PageOrientation::kClockwise180;

    engine->DrawText(kPageIndex, InkTextId(1),
                     {InkTextLine(InkTextInfo(
                         font_id, text_data.glyphs, text_data.glyph_positions,
                         /*location=*/gfx::RectF(5.0f, 20.0f, 10.0f, 80.0f),
                         /*is_horizontal=*/false, text_data.text))},
                     FontAscent(engine.get(), font_id, attribute.css_font_size),
                     /*pdf_zoom=*/1.0, attribute);

    ASSERT_EQ(2, FPDFPage_CountObjects(page.GetPage()));
    FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page.GetPage(), 1);

    FS_MATRIX matrix;
    ASSERT_TRUE(FPDFPageObj_GetMatrix(obj, &matrix));
    EXPECT_FLOAT_EQ(matrix.a, -1.0f);
    EXPECT_FLOAT_EQ(matrix.b, 0.0f);
    EXPECT_FLOAT_EQ(matrix.c, 0.0f);
    EXPECT_FLOAT_EQ(matrix.d, -1.0f);
    EXPECT_FLOAT_EQ(matrix.e, 78.75f);
#if BUILDFLAG(IS_WIN)
    constexpr float kExpectedF = 196.8425f;
#elif BUILDFLAG(IS_MAC)
    constexpr float kExpectedF = 194.52499f;
#else
    constexpr float kExpectedF = 195.71f;
#endif
    EXPECT_FLOAT_EQ(matrix.f, kExpectedF);
  }
}

TEST_P(PDFiumEngineInkDrawTextTest, DrawTextViewportRotationPersistence) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kTextToDraw = "Hello!";
  DrawTextData text_data = GetGlyphsForText(kTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());

  // Rotate viewport 90 degrees CW once.
  engine->RotateClockwise();

  // Canonical box is horizontal (width 100, height 30), rotated 90 degrees
  // clockwise.
  InkTextBoxAttributes attributes = SampleInkTextBoxAttributes();
  attributes.rect = gfx::RectF(10.0f, 20.0f, 100.0f, 30.0f);
  attributes.orientation = 1;
  attributes.viewport_orientation = PageOrientation::kClockwise90;

  // On screen, text_rotations = (viewport(1) + orientation(1)) % 4 = 2.
  // Layout coordinates are unrotated, so text run is at (0,0).
  std::vector<InkTextLine> text_lines;
  text_lines.push_back(InkTextLine(
      InkTextInfo(font_id, text_data.glyphs, text_data.glyph_positions,
                  /*location=*/gfx::RectF(0.0f, 0.0f, 100.0f, 20.0f),
                  /*is_horizontal=*/true, text_data.text)));

  // Draw text with viewport at 90 degrees CW.
  engine->DrawText(kPageIndex, InkTextId(0), text_lines,
                   FontAscent(engine.get(), font_id, attributes.css_font_size),
                   /*pdf_zoom=*/1.0, attributes);

  const gfx::Size& kPageSizeInPoints = kBlankPageSizeInPoints;
  const base::FilePath kAppliedTextFilePath(
      GetInkTestDataFilePath(GetTestDataPathWithPlatformSuffix(
          "applied_text_hello_rotated_textbox_90.png")));
  CheckPdfRendering(page.GetPage(), kPageSizeInPoints, kAppliedTextFilePath);

  // Discard the text annotation.
  engine->DiscardText(InkTextId(0));

  // Rotate viewport back to 0 degrees.
  engine->RotateCounterclockwise();

  // Draw text again with viewport at 0 degrees.
  engine->DrawText(kPageIndex, InkTextId(0), text_lines,
                   FontAscent(engine.get(), font_id, attributes.css_font_size),
                   /*pdf_zoom=*/1.0, attributes);

  // Check rendering again to verify correct persistence across viewport
  // rotation changes.
  CheckPdfRendering(page.GetPage(), kPageSizeInPoints, kAppliedTextFilePath);
}

TEST_P(PDFiumEngineInkDrawTextTest, DrawOrangeText) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  int page_count = FPDF_GetPageCount(engine->doc());
  ASSERT_EQ(page_count, 1);

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);
  CheckPdfRenderingIsBlank200x200(page.GetPage());

  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kTextToDraw = "orange";
  DrawTextData text_data = GetGlyphsForText(kTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());
  ASSERT_FALSE(text_data.glyph_positions.empty());

  // Draw some orange text.
  InkTextBoxAttributes attribute = SampleInkTextBoxAttributes();
  attribute.color = SkColorSetRGB(0xFF, 0x63, 0x0C);
  engine->DrawText(kPageIndex, InkTextId(0),
                   {InkTextLine(InkTextInfo(
                       font_id, text_data.glyphs, text_data.glyph_positions,
                       /*location=*/gfx::RectF(0.0f, 0.0f, 100.0f, 20.0f),
                       /*is_horizontal=*/true, text_data.text))},
                   FontAscent(engine.get(), font_id, attribute.css_font_size),
                   /*pdf_zoom=*/1.0, attribute);

  // Verify the rendering of orange text for in-memory PDF.
  const gfx::Size& kPageSizeInPoints = kBlankPageSizeInPoints;
  const base::FilePath kAppliedTextFilePath(GetInkTestDataFilePath(
      GetTestDataPathWithPlatformSuffix("applied_text_orange.png")));
  CheckPdfRendering(page.GetPage(), kPageSizeInPoints, kAppliedTextFilePath);
}

TEST_P(PDFiumEngineInkDrawTextTest, DrawTextSavesMetadata) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  int page_count = FPDF_GetPageCount(engine->doc());
  ASSERT_EQ(page_count, 1);

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);
  CheckPdfRenderingIsBlank200x200(page.GetPage());

  constexpr char kExpectedText[] = "Hello!";
  constexpr char16_t kExpectedText16[] = u"Hello!";

  FontId font_id = AddDefaultFont(engine.get());
  DrawTextData text_data1 = GetGlyphsForText("Hello", /*font_size=*/10.0f);
  DrawTextData text_data2 = GetGlyphsForText("!", /*font_size=*/10.0f);
  ASSERT_FALSE(text_data1.glyphs.empty());
  ASSERT_FALSE(text_data1.glyph_positions.empty());
  ASSERT_FALSE(text_data2.glyphs.empty());
  ASSERT_FALSE(text_data2.glyph_positions.empty());

  // Draw some text with two runs to force multiple text objects.
  InkTextBoxAttributes attribute = SampleInkTextBoxAttributes();
  attribute.styles.is_bold = true;
  attribute.text = kExpectedText;
  engine->set_next_textbox_id_for_testing(1);
  engine->DrawText(
      kPageIndex, InkTextId(1),
      {InkTextLine(InkTextInfo(
           font_id, text_data1.glyphs, text_data1.glyph_positions,
           gfx::RectF(0.0f, 0.0f, 80.0f, 20.0f), true, text_data1.text)),
       InkTextLine(InkTextInfo(
           font_id, text_data2.glyphs, text_data2.glyph_positions,
           gfx::RectF(80.0f, 0.0f, 20.0f, 20.0f), true, text_data2.text))},
      FontAscent(engine.get(), font_id, attribute.css_font_size),
      /*pdf_zoom=*/1.0, attribute);

  FPDF_PAGE pdf_page = page.GetPage();
  int obj_count = FPDFPage_CountObjects(pdf_page);
  ASSERT_EQ(2, obj_count);

  // Verify all text objects have a mark with the same textbox ID.
  for (int i = 0; i < obj_count; ++i) {
    FPDF_PAGEOBJECT obj = FPDFPage_GetObject(pdf_page, i);
    ASSERT_EQ(1, FPDFPageObj_CountMarks(obj));

    FPDF_PAGEOBJECTMARK mark = FPDFPageObj_GetMark(obj, 0);
    EXPECT_EQ(kInkTextAnnotationIdentifierKey,
              base::UTF16ToUTF8(GetPageObjectMarkName(mark)));
    EXPECT_THAT(GetPageObjectMarkIntParam(mark, "TextboxId"), Optional(1));

    EXPECT_THAT(GetPageObjectMarkIntParam(mark, "Version"),
                Optional(kInkTextAnnotationVersion));
    // Bounds are converted from CSS pixels to PDF points.
    EXPECT_THAT(GetPageObjectMarkFloatParam(mark, "BoundsX"), Optional(15.0f));
    EXPECT_THAT(GetPageObjectMarkFloatParam(mark, "BoundsY"), Optional(15.0f));
    EXPECT_THAT(GetPageObjectMarkFloatParam(mark, "BoundsWidth"),
                Optional(75.0f));
    EXPECT_THAT(GetPageObjectMarkFloatParam(mark, "BoundsHeight"),
                Optional(75.0f));
    EXPECT_THAT(GetPageObjectMarkIntParam(mark, "Typeface"),
                Optional(static_cast<int>(TextTypeface::kSansSerif)));
    EXPECT_THAT(GetPageObjectMarkIntParam(mark, "Alignment"),
                Optional(static_cast<int>(TextAlignment::kLeft)));
    EXPECT_THAT(GetPageObjectMarkIntParam(mark, "Orientation"), Optional(0));
    EXPECT_THAT(GetPageObjectMarkIntParam(mark, "IsBold"), Optional(1));
    EXPECT_THAT(GetPageObjectMarkIntParam(mark, "IsItalic"), Optional(0));
    EXPECT_THAT(GetPageObjectMarkStringParam(mark, "Text"),
                Optional(std::u16string(kExpectedText16)));
  }
}

TEST_P(PDFiumEngineInkDrawTextTest, DrawTextSaveAndLoad) {
  NiceMock<TestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  int page_count = FPDF_GetPageCount(engine->doc());
  ASSERT_EQ(page_count, 1);

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);
  CheckPdfRenderingIsBlank200x200(page.GetPage());

  // Set up default font and mock text data.
  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kTextToDraw = "Hello!";
  DrawTextData text_data = GetGlyphsForText(kTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());
  ASSERT_FALSE(text_data.glyph_positions.empty());

  // Create a text box offset from the top-left corner in CSS page pixels.
  constexpr gfx::RectF kOriginalRect(20.0f, 30.0f, 100.0f, 20.0f);

  InkTextBoxAttributes attribute = SampleInkTextBoxAttributes();
  attribute.rect = kOriginalRect;
  attribute.text = kTextToDraw;

  // Draw the text annotation.
  engine->DrawText(kPageIndex, InkTextId(0),
                   {InkTextLine(InkTextInfo(
                       font_id, text_data.glyphs, text_data.glyph_positions,
                       /*location=*/gfx::RectF(0.0f, 0.0f, 100.0f, 20.0f),
                       /*is_horizontal=*/true, text_data.text))},
                   FontAscent(engine.get(), font_id, attribute.css_font_size),
                   /*pdf_zoom=*/1.0, attribute);

  // Save the PDF data.
  std::vector<uint8_t> saved_pdf_data = engine->GetSaveData();
  ASSERT_FALSE(saved_pdf_data.empty());

  // The size should be small due to font subsetting.
  constexpr size_t kMaxFileSizeWithSubsettedFont = 15 * 1024;
  EXPECT_LT(saved_pdf_data.size(), kMaxFileSizeWithSubsettedFont);

  // Load the saved PDF data into a new engine.
  NiceMock<TestClient> saved_client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> saved_engine =
      InitializeEngineFromData(&saved_client, std::move(saved_pdf_data));
  ASSERT_TRUE(saved_engine);

  // Load text annotations from the reloaded PDF.
  DocumentInkTextBoxesMap document_textboxes =
      saved_engine->LoadTextAnnotationsFromPdf();
  ASSERT_EQ(1u, document_textboxes.size());

  auto itr = document_textboxes.find(kPageIndex);
  ASSERT_NE(itr, document_textboxes.end());

  const auto& page_boxes = itr->second;
  ASSERT_EQ(1u, page_boxes.size());
  EXPECT_EQ(0u, page_boxes[0].ink_loaded_text_id.value());

  // Verify the loaded attributes have the exact same bounds and properties
  // as the original drawn annotation.
  EXPECT_EQ(page_boxes[0].attributes, attribute);
}

TEST_P(PDFiumEngineInkDrawTextTest, LoadTextAnnotationsFromPdfMultiPages) {
  NiceMock<TestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("ink_text_multi_pages.pdf"));
  ASSERT_TRUE(engine);
  ASSERT_EQ(3, engine->GetNumberOfPages());

  DocumentInkTextBoxesMap document_textboxes =
      engine->LoadTextAnnotationsFromPdf();
  ASSERT_EQ(2u, document_textboxes.size());

  // Page 0 and Page 2 have text annotations; Page 1 is empty and should be
  // skipped.
  constexpr int kPageIndex0 = 0;
  constexpr int kPageIndex1 = 1;
  constexpr int kPageIndex2 = 2;

  // Page 0 and Page 2 have text annotations; Page 1 is empty and should be
  // skipped.
  ASSERT_EQ(2u, document_textboxes.size());
  auto itr0 = document_textboxes.find(kPageIndex0);
  ASSERT_NE(itr0, document_textboxes.end());
  EXPECT_FALSE(document_textboxes.contains(kPageIndex1));
  auto itr2 = document_textboxes.find(kPageIndex2);
  ASSERT_NE(itr2, document_textboxes.end());

  // Page 0 annotation.
  const auto& page0_boxes = itr0->second;
  ASSERT_EQ(1u, page0_boxes.size());
  EXPECT_EQ(0, page0_boxes[0].id);
  EXPECT_EQ("Hello Page 0", page0_boxes[0].attributes.text);

  // Page 2 annotation.
  const auto& page2_boxes = itr2->second;
  ASSERT_EQ(1u, page2_boxes.size());
  EXPECT_EQ(42, page2_boxes[0].id);
  EXPECT_EQ("Hello Page 2", page2_boxes[0].attributes.text);
}

TEST_P(PDFiumEngineInkDrawTextTest, DrawTextAvoidsTextboxIdCollisions) {
  NiceMock<TestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeEngine(
      &client, FILE_PATH_LITERAL("ink_text_multi_textboxes.pdf"));
  ASSERT_TRUE(engine);

  // Load existing annotations to populate `existing_textbox_ids_`.
  // ink_text_multi_textboxes.pdf has textbox IDs 0 and 42.
  engine->LoadTextAnnotationsFromPdf();

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kTextToDraw = "New!";
  DrawTextData text_data = GetGlyphsForText(kTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());

  engine->set_next_textbox_id_for_testing(0);

  // Draw text. The next ID should be 1, because 0 is already taken.
  DrawAndVerifyMarks(engine.get(), page, font_id, text_data, InkTextId(100),
                     /*expected_textbox_id=*/1);

  // Draw text again. The next ID should be 2.
  DrawAndVerifyMarks(engine.get(), page, font_id, text_data, InkTextId(101),
                     /*expected_textbox_id=*/2);
}

TEST_P(PDFiumEngineInkDrawTextTest, DrawTextWrapsTextboxId) {
  NiceMock<TestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kTextToDraw = "Test";
  DrawTextData text_data = GetGlyphsForText(kTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());

  constexpr int kMaxId = std::numeric_limits<int>::max();
  engine->set_next_textbox_id_for_testing(kMaxId - 1);
  engine->set_existing_textbox_ids_for_testing({kMaxId - 1});

  // First draw: Should skip `kMaxId` - 1, wrap to 0, and use `kMaxId`.
  DrawAndVerifyMarks(engine.get(), page, font_id, text_data, InkTextId(100),
                     /*expected_textbox_id=*/kMaxId);

  // Second draw: Should use 0.
  DrawAndVerifyMarks(engine.get(), page, font_id, text_data, InkTextId(101),
                     /*expected_textbox_id=*/0);

  // Third draw: Should use 1.
  DrawAndVerifyMarks(engine.get(), page, font_id, text_data, InkTextId(102),
                     /*expected_textbox_id=*/1);
}

TEST_P(PDFiumEngineInkDrawTextTest, DrawTextNonASCII) {
  NiceMock<TestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  int page_count = FPDF_GetPageCount(engine->doc());
  ASSERT_EQ(page_count, 1);

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kNonAsciiTextToDraw = "Héllo!";
  DrawTextData text_data =
      GetGlyphsForText(kNonAsciiTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());
  ASSERT_FALSE(text_data.glyph_positions.empty());

  engine->set_next_textbox_id_for_testing(0);

  DrawAndVerifyMarks(engine.get(), page, font_id, text_data, InkTextId(100),
                     /*expected_textbox_id=*/0);
}

TEST_P(PDFiumEngineInkDrawTextTest, DrawTextNonASCIIJoinActualText) {
  NiceMock<TestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  int page_count = FPDF_GetPageCount(engine->doc());
  ASSERT_EQ(page_count, 1);

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kNonAsciiTextToDraw = "Héllo!";
  DrawTextData text_data =
      GetGlyphsForText(kNonAsciiTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());
  ASSERT_FALSE(text_data.glyph_positions.empty());

  const int expected_textbox_id = 0;
  engine->set_next_textbox_id_for_testing(expected_textbox_id);

  const InkTextId ink_text_id(100);
  int initial_obj_count = FPDFPage_CountObjects(page.GetPage());

  // Separate the last glyph into separate vectors
  std::vector<uint32_t> glyphs2 = {text_data.glyphs.back()};
  std::vector<float> glyph_positions2 = {0};
  text_data.glyphs.pop_back();
  text_data.glyph_positions.pop_back();

  std::vector<InkTextInfo> infos;
  infos.emplace_back(font_id, text_data.glyphs, text_data.glyph_positions,
                     /*location=*/gfx::RectF(0.0f, 0.0f, 90.0f, 20.0f),
                     /*is_horizontal=*/true, text_data.text);
  infos.emplace_back(font_id, glyphs2, glyph_positions2,
                     /*location=*/
                     gfx::RectF(90.0f, 0.0f, 10.0f, 20.0f),
                     /*is_horizontal=*/true, /*is_synthetic_bold=*/false,
                     /*is_synthetic_italic=*/false, u"",
                     /*join_prev_actualtext=*/true);

  const InkTextBoxAttributes attributes = SampleInkTextBoxAttributes();
  engine->DrawText(
      page.index(), ink_text_id,
      {InkTextLine(gfx::RectF(0.0f, 0.0f, 100.0f, 20.0f), std::move(infos))},
      FontAscent(engine.get(), font_id, attributes.css_font_size),
      /*pdf_zoom=*/1.0, attributes);

  int new_obj_count = FPDFPage_CountObjects(page.GetPage());
  ASSERT_EQ(new_obj_count, initial_obj_count + 2);

  // The new text objects should be at the end.
  FPDF_PAGEOBJECT new_obj1 =
      FPDFPage_GetObject(page.GetPage(), new_obj_count - 2);
  FPDF_PAGEOBJECT new_obj2 =
      FPDFPage_GetObject(page.GetPage(), new_obj_count - 1);

  // The two text objects should have one mark for both
  ASSERT_EQ(2, FPDFPageObj_CountMarks(new_obj2));

  FPDF_PAGEOBJECTMARK mark1 = FPDFPageObj_GetMark(new_obj2, 0);
  ASSERT_EQ(kInkTextAnnotationIdentifierKey,
            base::UTF16ToUTF8(GetPageObjectMarkName(mark1)));
  EXPECT_THAT(GetPageObjectMarkIntParam(mark1, "TextboxId"),
              Optional(expected_textbox_id));

  FPDF_PAGEOBJECTMARK mark2 = FPDFPageObj_GetMark(new_obj2, 1);
  FPDF_PAGEOBJECTMARK mark3 = FPDFPageObj_GetMark(new_obj1, 1);
  EXPECT_EQ(mark2, mark3);  // The same mark should be joined across both objs
  ASSERT_EQ("Span", base::UTF16ToUTF8(GetPageObjectMarkName(mark2)));
  EXPECT_THAT(GetPageObjectMarkBlobParam(mark2, "ActualText"),
              Optional(ResultOf(UTF16BEBlobToString, text_data.text)));
}

TEST_P(PDFiumEngineInkDrawTextTest, DrawTextASCIIJoinActualText) {
  NiceMock<TestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  int page_count = FPDF_GetPageCount(engine->doc());
  ASSERT_EQ(page_count, 1);

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kAsciiTextToDraw = "Hello!";
  DrawTextData text_data =
      GetGlyphsForText(kAsciiTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());
  ASSERT_FALSE(text_data.glyph_positions.empty());

  const int expected_textbox_id = 0;
  engine->set_next_textbox_id_for_testing(expected_textbox_id);

  const InkTextId ink_text_id(100);
  int initial_obj_count = FPDFPage_CountObjects(page.GetPage());

  // Separate the last glyph into separate vectors
  std::vector<uint32_t> glyphs2 = {text_data.glyphs.back()};
  std::vector<float> glyph_positions2 = {0};
  text_data.glyphs.pop_back();
  text_data.glyph_positions.pop_back();

  std::vector<InkTextInfo> infos;
  infos.emplace_back(font_id, text_data.glyphs, text_data.glyph_positions,
                     /*location=*/gfx::RectF(0.0f, 0.0f, 90.0f, 20.0f),
                     /*is_horizontal=*/true, text_data.text);
  infos.emplace_back(font_id, glyphs2, glyph_positions2,
                     /*location=*/gfx::RectF(90.0f, 0.0f, 10.0f, 20.0f),
                     /*is_horizontal=*/true, /*is_synthetic_bold=*/false,
                     /*is_synthetic_italic=*/false, u"",
                     /*join_prev_actualtext=*/true);

  const InkTextBoxAttributes attributes = SampleInkTextBoxAttributes();
  engine->DrawText(
      page.index(), ink_text_id,
      {InkTextLine(gfx::RectF(0.0f, 0.0f, 100.0f, 20.0f), std::move(infos))},
      FontAscent(engine.get(), font_id, attributes.css_font_size),
      /*pdf_zoom=*/1.0, attributes);

  int new_obj_count = FPDFPage_CountObjects(page.GetPage());
  ASSERT_EQ(new_obj_count, initial_obj_count + 2);

  // The new text objects should be at the end.
  FPDF_PAGEOBJECT new_obj1 =
      FPDFPage_GetObject(page.GetPage(), new_obj_count - 2);
  FPDF_PAGEOBJECT new_obj2 =
      FPDFPage_GetObject(page.GetPage(), new_obj_count - 1);

  // The two text objects should not have /ActualText
  ASSERT_EQ(1, FPDFPageObj_CountMarks(new_obj1));
  ASSERT_EQ(1, FPDFPageObj_CountMarks(new_obj2));

  FPDF_PAGEOBJECTMARK mark1 = FPDFPageObj_GetMark(new_obj1, 0);
  FPDF_PAGEOBJECTMARK mark2 = FPDFPageObj_GetMark(new_obj2, 0);
  ASSERT_EQ(kInkTextAnnotationIdentifierKey,
            base::UTF16ToUTF8(GetPageObjectMarkName(mark1)));
  EXPECT_THAT(GetPageObjectMarkIntParam(mark1, "TextboxId"),
              Optional(expected_textbox_id));
  EXPECT_EQ(mark1, mark2);  // Both objects should share the metadata mark
}

TEST_P(PDFiumEngineInkDrawTextTest, DrawTextAndDiscardStrokes) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  int page_count = FPDF_GetPageCount(engine->doc());
  ASSERT_EQ(page_count, 1);

  constexpr int kPageIndex = 0;
  EXPECT_FALSE(engine->edited_pages_unload_preventers_for_testing().contains(
      kPageIndex));

  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kTextToDraw = "Hello!";
  DrawTextData text_data = GetGlyphsForText(kTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());
  ASSERT_FALSE(text_data.glyph_positions.empty());

  // Draw some text. The page should not be able to unload after this.
  const InkTextBoxAttributes attributes = SampleInkTextBoxAttributes();
  engine->DrawText(kPageIndex, InkTextId(0),
                   {InkTextLine(InkTextInfo(
                       font_id, text_data.glyphs, text_data.glyph_positions,
                       /*location=*/gfx::RectF(0.0f, 0.0f, 100.0f, 20.0f),
                       /*is_horizontal=*/true, text_data.text))},
                   FontAscent(engine.get(), font_id, attributes.css_font_size),
                   /*pdf_zoom=*/1.0, attributes);

  EXPECT_TRUE(engine->edited_pages_unload_preventers_for_testing().contains(
      kPageIndex));

  // Draw a stroke and discard it.
  auto brush = std::make_unique<PdfInkBrush>(PdfInkBrush::Type::kPen,
                                             SK_ColorRED, /*size=*/4.0f);
  constexpr auto kInputs0 = std::to_array<PdfInkInputData>({
      {{5.0f, 5.0f}, base::Seconds(0.0f)},
      {{50.0f, 5.0f}, base::Seconds(0.1f)},
  });
  std::optional<ink::StrokeInputBatch> batch = CreateInkInputBatch(kInputs0);
  ASSERT_TRUE(batch.has_value());
  ink::Stroke stroke0(brush->ink_brush(), batch.value());
  constexpr InkStrokeId kStrokeId(0);
  engine->ApplyStroke(kPageIndex, kStrokeId, stroke0);
  engine->DiscardStroke(kPageIndex, kStrokeId);

  EXPECT_TRUE(engine->edited_pages_unload_preventers_for_testing().contains(
      kPageIndex));
}

TEST_P(PDFiumEngineInkDrawTextTest, DrawTextAndDiscardText) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  int page_count = FPDF_GetPageCount(engine->doc());
  ASSERT_EQ(page_count, 1);

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kTextToDraw = "Hello!";
  DrawTextData text_data = GetGlyphsForText(kTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());
  ASSERT_FALSE(text_data.glyph_positions.empty());

  // Draw some text.
  constexpr InkTextId kTextId(0);
  const InkTextBoxAttributes attributes = SampleInkTextBoxAttributes();
  engine->DrawText(kPageIndex, kTextId,
                   {InkTextLine(InkTextInfo(
                       font_id, text_data.glyphs, text_data.glyph_positions,
                       /*location=*/gfx::RectF(0.0f, 0.0f, 100.0f, 20.0f),
                       /*is_horizontal=*/true, text_data.text))},
                   FontAscent(engine.get(), font_id, attributes.css_font_size),
                   /*pdf_zoom=*/1.0, attributes);

  // Discard the text.
  engine->DiscardText(kTextId);

  // The document should not have any text data.
  CheckPdfRenderingIsBlank200x200(page.GetPage());
  ASSERT_NO_FATAL_FAILURE(CheckSavedPdfRenderingIsBlank200x200(engine.get()));
  EXPECT_FALSE(engine->edited_pages_unload_preventers_for_testing().contains(
      kPageIndex));
}

TEST_P(PDFiumEngineInkDrawTextTest, UpdateTextActiveAndInvalidate) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({500, 500});

  int page_count = FPDF_GetPageCount(engine->doc());
  ASSERT_EQ(page_count, 1);

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);
  CheckPdfRenderingIsBlank200x200(page.GetPage());

  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kTextToDraw = "Hello!";
  DrawTextData text_data = GetGlyphsForText(kTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());
  ASSERT_FALSE(text_data.glyph_positions.empty());

  static constexpr InkTextId kTextId(0);

  // Draw some text. Use the same inputs as the DrawText test case to reuse the
  // `kAppliedTextFilePath` expectation files.
  const InkTextBoxAttributes attributes = SampleInkTextBoxAttributes();
  engine->DrawText(kPageIndex, kTextId,
                   {InkTextLine(InkTextInfo(
                       font_id, text_data.glyphs, text_data.glyph_positions,
                       /*location=*/gfx::RectF(0.0f, 0.0f, 100.0f, 20.0f),
                       /*is_horizontal=*/true, text_data.text))},
                   FontAscent(engine.get(), font_id, attributes.css_font_size),
                   /*pdf_zoom=*/1.0, attributes);

  // Verify the rendering of text for in-memory PDF.
  const gfx::Size& kPageSizeInPoints = kBlankPageSizeInPoints;
  const base::FilePath kAppliedTextFilePath(GetInkTestDataFilePath(
      GetTestDataPathWithPlatformSuffix("applied_text_hello.png")));
  CheckPdfRendering(page.GetPage(), kPageSizeInPoints, kAppliedTextFilePath);

  // Set the text as inactive. This should invalidate the area for the text.
  // The font metrics differ slightly depending on platform.
#if BUILDFLAG(IS_WIN)
  static constexpr gfx::Rect kTextInvalidationRect(25, 25, 27, 11);
#elif BUILDFLAG(IS_MAC)
  static constexpr gfx::Rect kTextInvalidationRect(25, 22, 27, 11);
#else
  static constexpr gfx::Rect kTextInvalidationRect(25, 24, 30, 10);
#endif
  EXPECT_CALL(client, Invalidate(kTextInvalidationRect));

  engine->UpdateTextActiveAndInvalidate(kTextId, /*active=*/false);
  CheckPdfRenderingIsBlank200x200(page.GetPage());
  ASSERT_NO_FATAL_FAILURE(CheckSavedPdfRenderingIsBlank200x200(engine.get()));

  // Set the text as active again. This should invalidate the same text area.
  EXPECT_CALL(client, Invalidate(kTextInvalidationRect));

  engine->UpdateTextActiveAndInvalidate(kTextId, /*active=*/true);
  CheckPdfRendering(page.GetPage(), kPageSizeInPoints, kAppliedTextFilePath);
  std::vector<uint8_t> saved_pdf_data = engine->GetSaveData();
  ASSERT_FALSE(saved_pdf_data.empty());
  CheckPdfRendering(saved_pdf_data, kPageIndex, kPageSizeInPoints,
                    kAppliedTextFilePath);
}

TEST_P(PDFiumEngineInkDrawTextTest, ActualText) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  int page_count = FPDF_GetPageCount(engine->doc());
  ASSERT_EQ(page_count, 1);

  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);
  CheckPdfRenderingIsBlank200x200(page.GetPage());

  // Note: GetGlyphsForText() currently only works with ASCII text. If
  // kTextToDraw was set to the Bengali string then it would crash on the CHECK
  // that the chars have the same length as the glyphs. Also this test just
  // wants to check that the ActualText override works so the displayed text
  // doesn't matter.
  FontId font_id = AddDefaultFont(engine.get());
  constexpr std::string_view kTextToDraw = "Hello!";
  DrawTextData text_data = GetGlyphsForText(kTextToDraw, /*font_size=*/10.0f);
  ASSERT_FALSE(text_data.glyphs.empty());
  ASSERT_FALSE(text_data.glyph_positions.empty());

  // Override the text to a unicode string
  InkTextBoxAttributes attributes = SampleInkTextBoxAttributes();
  engine->DrawText(kPageIndex, InkTextId(0),
                   {InkTextLine(InkTextInfo(
                       font_id, text_data.glyphs, text_data.glyph_positions,
                       /*location=*/gfx::RectF(10.0f, 10.0f, 100.0f, 20.0f),
                       /*is_horizontal=*/true, u"পরিকল্পনা"))},
                   FontAscent(engine.get(), font_id, attributes.css_font_size),
                   /*pdf_zoom=*/1.0, attributes);

  // Check that the text comes back with the /ActualText override
  EXPECT_EQ(PDFiumRange::AllTextOnPage(&page).GetText(), u"পরিকল্পনা");
}

TEST_P(PDFiumEngineInkDrawTextTest, DrawTextUpdatesTextRunsAndSelection) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({500, 500});
  engine->set_next_textbox_id_for_testing(0);

  PDFiumPage& page = GetPDFiumPage(*engine, 0);
  FontId font_id = AddDefaultFont(engine.get());

  // Draw "a".
  DrawAndVerifyMarks(engine.get(), page, font_id,
                     GetGlyphsForText("a", /*font_size=*/10.0f), InkTextId(0),
                     /*expected_textbox_id=*/0);

  // Select all text before drawing additional text.
  engine->SelectAll();
  ASSERT_EQ(engine->GetSelectedText(), "a");
  engine->ClearTextSelection();

  // Draw "b".
  DrawAndVerifyMarks(engine.get(), page, font_id,
                     GetGlyphsForText("b", /*font_size=*/10.0f), InkTextId(1),
                     /*expected_textbox_id=*/1);

  // Selecting all text again should include the newly drawn "b" without
  // hanging.
  engine->SelectAll();
  EXPECT_EQ(engine->GetSelectedText(), "ab");
}

// Don't be concerned about any slight rendering differences in AGG vs. Skia,
// covering one of these is sufficient for checking how data is written out.
INSTANTIATE_TEST_SUITE_P(All,
                         PDFiumEngineInkDrawTextTest,
                         testing::Values(false));

class PDFiumEngineInkDrawTextLineDecorationTest
    : public PDFiumEngineInkDrawTextTest {
 protected:
  void TestDrawTextLineDecoration(bool is_strikethrough,
                                  int orientation,
                                  float font_size,
                                  float expected_stroke_width,
                                  float expected_line_y) {
    TestClient client(/*use_skia_renderer=*/GetParam());
    std::unique_ptr<PDFiumEngine> engine =
        InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
    ASSERT_TRUE(engine);
    int page_count = FPDF_GetPageCount(engine->doc());
    ASSERT_EQ(page_count, 1);

    constexpr int kPageIndex = 0;
    PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);
    int initial_obj_count = FPDFPage_CountObjects(page.GetPage());

    InkTextBoxAttributes attributes = SampleInkTextBoxAttributes();
    attributes.rect = gfx::RectF(20.0f, 20.0f, 100.0f, 100.0f);
    attributes.css_font_size = font_size;
    attributes.orientation = orientation;
    if (is_strikethrough) {
      attributes.styles.is_strikethrough = true;
    } else {
      attributes.styles.is_underline = true;
    }

    DrawSingleTextLine(engine.get(), kPageIndex, attributes);

    // Line decoration generates 2 page objects: text object and path object.
    int new_obj_count = FPDFPage_CountObjects(page.GetPage());
    ASSERT_EQ(new_obj_count, initial_obj_count + 2);

    FPDF_PAGEOBJECT text_obj =
        FPDFPage_GetObject(page.GetPage(), initial_obj_count);
    ASSERT_EQ(FPDF_PAGEOBJ_TEXT, FPDFPageObj_GetType(text_obj));

    FPDF_PAGEOBJECTMARK mark = FPDFPageObj_GetMark(text_obj, 0);
    ASSERT_EQ(kInkTextAnnotationIdentifierKey,
              base::UTF16ToUTF8(GetPageObjectMarkName(mark)));
    const std::string expected_mark_param =
        is_strikethrough ? "IsStrikethrough" : "IsUnderline";
    EXPECT_THAT(GetPageObjectMarkIntParam(mark, expected_mark_param),
                Optional(1));

    FPDF_PAGEOBJECT path_obj =
        FPDFPage_GetObject(page.GetPage(), initial_obj_count + 1);
    VerifyLineDecorationPath(path_obj, expected_stroke_width, expected_line_y);

    // Discarding the text annotation must remove both the text object and the
    // line decoration path object from the page.
    engine->DiscardText(InkTextId(0));
    EXPECT_EQ(initial_obj_count, FPDFPage_CountObjects(page.GetPage()));
  }

 private:
  void DrawSingleTextLine(PDFiumEngine* engine,
                          int page_index,
                          const InkTextBoxAttributes& attributes) {
    FontId font_id = AddDefaultFont(engine);
    constexpr std::string_view kTextToDraw = "Hello!";
    DrawTextData text_data =
        GetGlyphsForText(kTextToDraw, attributes.css_font_size);
    ASSERT_FALSE(text_data.glyphs.empty());
    ASSERT_FALSE(text_data.glyph_positions.empty());

    const gfx::RectF location = (attributes.orientation % 2 == 0)
                                    ? gfx::RectF(100.0f, 20.0f)
                                    : gfx::RectF(20.0f, 100.0f);
    engine->DrawText(
        page_index, InkTextId(0),
        {InkTextLine(InkTextInfo(font_id, text_data.glyphs,
                                 text_data.glyph_positions, location,
                                 /*is_horizontal=*/true, text_data.text))},
        FontAscent(engine, font_id, attributes.css_font_size),
        /*pdf_zoom=*/1.0, attributes);
  }

  void VerifyLineDecorationPath(FPDF_PAGEOBJECT path_obj,
                                float expected_stroke_width,
                                float expected_line_y) {
    ASSERT_EQ(FPDF_PAGEOBJ_PATH, FPDFPageObj_GetType(path_obj));

    // The mark must also be attached to the line decoration path object so that
    // it is tracked and cleaned up properly on reload or erase.
    ASSERT_EQ(1, FPDFPageObj_CountMarks(path_obj));
    FPDF_PAGEOBJECTMARK path_mark = FPDFPageObj_GetMark(path_obj, 0);
    ASSERT_EQ(kInkTextAnnotationIdentifierKey,
              base::UTF16ToUTF8(GetPageObjectMarkName(path_mark)));

    float stroke_width = 0.0f;
    EXPECT_TRUE(FPDFPageObj_GetStrokeWidth(path_obj, &stroke_width));
    EXPECT_FLOAT_EQ(expected_stroke_width, stroke_width);

    ASSERT_EQ(2, FPDFPath_CountSegments(path_obj));

    FPDF_PATHSEGMENT start_seg = FPDFPath_GetPathSegment(path_obj, 0);
    ASSERT_TRUE(start_seg);
    EXPECT_EQ(FPDF_SEGMENT_MOVETO, FPDFPathSegment_GetType(start_seg));
    float start_x = 0.0f;
    float start_y = 0.0f;
    EXPECT_TRUE(FPDFPathSegment_GetPoint(start_seg, &start_x, &start_y));

    FPDF_PATHSEGMENT end_seg = FPDFPath_GetPathSegment(path_obj, 1);
    ASSERT_TRUE(end_seg);
    EXPECT_EQ(FPDF_SEGMENT_LINETO, FPDFPathSegment_GetType(end_seg));
    float end_x = 0.0f;
    float end_y = 0.0f;
    EXPECT_TRUE(FPDFPathSegment_GetPoint(end_seg, &end_x, &end_y));

    EXPECT_FLOAT_EQ(expected_line_y, start_y);
    EXPECT_FLOAT_EQ(expected_line_y, end_y);

    constexpr float kExpectedRunWidth = 75.0f;
    EXPECT_FLOAT_EQ(kExpectedRunWidth, end_x - start_x);
  }
};

TEST_P(PDFiumEngineInkDrawTextLineDecorationTest, StrikethroughBasic) {
#if BUILDFLAG(IS_WIN)
  constexpr float kExpectedLineY = 2.6975f;
#elif BUILDFLAG(IS_MAC)
  constexpr float kExpectedLineY = 1.925f;
#else
  constexpr float kExpectedLineY = 2.32f;
#endif
  TestDrawTextLineDecoration(/*is_strikethrough=*/true, /*orientation=*/0,
                             /*font_size=*/10.0f,
                             /*expected_stroke_width=*/0.75f, kExpectedLineY);
}

TEST_P(PDFiumEngineInkDrawTextLineDecorationTest, StrikethroughRotated) {
#if BUILDFLAG(IS_WIN)
  constexpr float kExpectedLineY = 2.6975f;
#elif BUILDFLAG(IS_MAC)
  constexpr float kExpectedLineY = 1.925f;
#else
  constexpr float kExpectedLineY = 2.32f;
#endif
  TestDrawTextLineDecoration(/*is_strikethrough=*/true, /*orientation=*/1,
                             /*font_size=*/10.0f,
                             /*expected_stroke_width=*/0.75f, kExpectedLineY);
}

TEST_P(PDFiumEngineInkDrawTextLineDecorationTest, StrikethroughSmallFontSize) {
#if BUILDFLAG(IS_WIN)
  constexpr float kExpectedLineY = 1.6185f;
#elif BUILDFLAG(IS_MAC)
  constexpr float kExpectedLineY = 1.155f;
#else
  constexpr float kExpectedLineY = 1.392f;
#endif
  TestDrawTextLineDecoration(/*is_strikethrough=*/true, /*orientation=*/0,
                             /*font_size=*/6.0f,
                             /*expected_stroke_width=*/0.45f, kExpectedLineY);
}

TEST_P(PDFiumEngineInkDrawTextLineDecorationTest, StrikethroughLargeFontSize) {
#if BUILDFLAG(IS_WIN)
  constexpr float kExpectedLineY = 12.948f;
#elif BUILDFLAG(IS_MAC)
  constexpr float kExpectedLineY = 9.24f;
#else
  constexpr float kExpectedLineY = 11.136f;
#endif
  TestDrawTextLineDecoration(/*is_strikethrough=*/true, /*orientation=*/0,
                             /*font_size=*/48.0f,
                             /*expected_stroke_width=*/3.60f, kExpectedLineY);
}

TEST_P(PDFiumEngineInkDrawTextLineDecorationTest,
       StrikethroughEmptyLineSkipped) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  FontId font_id = AddDefaultFont(engine.get());
  DrawTextData text_data = GetGlyphsForText("Hello!", /*font_size=*/10.0f);

  InkTextBoxAttributes attributes = SampleInkTextBoxAttributes();
  attributes.styles.is_strikethrough = true;

  // 1 line with text, 1 line without text.
  std::vector<InkTextLine> lines;
  lines.push_back(InkTextLine(InkTextInfo(
      font_id, text_data.glyphs, text_data.glyph_positions,
      gfx::RectF(100.0f, 20.0f), /*is_horizontal=*/true, text_data.text)));
  lines.push_back(InkTextLine(gfx::RectF(50.0f, 20.0f), /*text_info=*/{}));

  int initial_obj_count = FPDFPage_CountObjects(page.GetPage());
  engine->DrawText(kPageIndex, InkTextId(0), lines,
                   FontAscent(engine.get(), font_id, attributes.css_font_size),
                   /*pdf_zoom=*/1.0, attributes);

  // 2 objects added: 1 text object and 1 strikethrough path.
  EXPECT_EQ(initial_obj_count + 2, FPDFPage_CountObjects(page.GetPage()));
}

TEST_P(PDFiumEngineInkDrawTextLineDecorationTest,
       EmojiWithoutFontDoesNotDrawStrikethrough) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  TestFont emoji_font = GetTestEmojiFont();
  ASSERT_TRUE(emoji_font.serialized_font);
  FontId id = emoji_font.font_id;
  engine->AddFont(id, "NotoColorEmoji",
                  gfx::SkDataToSpan(emoji_font.serialized_font));

  DrawTextData text_data = GetGlyphsForText("?", /*font_size=*/10.0f);
  InkTextBoxAttributes attributes = SampleInkTextBoxAttributes();
  attributes.styles.is_strikethrough = true;

  int initial_obj_count = FPDFPage_CountObjects(page.GetPage());
  engine->DrawText(
      kPageIndex, InkTextId(0),
      {InkTextLine(InkTextInfo(id, text_data.glyphs, text_data.glyph_positions,
                               gfx::RectF(100.0f, 20.0f),
                               /*is_horizontal=*/true, u"\U0001F603"))},
      /*ascent=*/8.0f, /*pdf_zoom=*/1.0, attributes);

  EXPECT_EQ(initial_obj_count, FPDFPage_CountObjects(page.GetPage()));
}

TEST_P(PDFiumEngineInkDrawTextLineDecorationTest, UnderlineBasic) {
  TestDrawTextLineDecoration(/*is_strikethrough=*/false, /*orientation=*/0,
                             /*font_size=*/10.0f,
                             /*expected_stroke_width=*/0.75f,
                             /*expected_line_y=*/-0.75f);
}

TEST_P(PDFiumEngineInkDrawTextLineDecorationTest, UnderlineRotated) {
  TestDrawTextLineDecoration(/*is_strikethrough=*/false, /*orientation=*/1,
                             /*font_size=*/10.0f,
                             /*expected_stroke_width=*/0.75f,
                             /*expected_line_y=*/-0.75f);
}

TEST_P(PDFiumEngineInkDrawTextLineDecorationTest, UnderlineSmallFontSize) {
  TestDrawTextLineDecoration(/*is_strikethrough=*/false, /*orientation=*/0,
                             /*font_size=*/6.0f,
                             /*expected_stroke_width=*/0.45f,
                             /*expected_line_y=*/-0.45f);
}

TEST_P(PDFiumEngineInkDrawTextLineDecorationTest, UnderlineLargeFontSize) {
  TestDrawTextLineDecoration(/*is_strikethrough=*/false, /*orientation=*/0,
                             /*font_size=*/48.0f,
                             /*expected_stroke_width=*/3.60f,
                             /*expected_line_y=*/-3.60f);
}

TEST_P(PDFiumEngineInkDrawTextLineDecorationTest, UnderlineEmptyLineSkipped) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  FontId font_id = AddDefaultFont(engine.get());
  DrawTextData text_data = GetGlyphsForText("Hello!", /*font_size=*/10.0f);

  InkTextBoxAttributes attributes = SampleInkTextBoxAttributes();
  attributes.styles.is_underline = true;

  // 1 line with text, 1 line without text.
  std::vector<InkTextLine> lines;
  lines.push_back(InkTextLine(InkTextInfo(
      font_id, text_data.glyphs, text_data.glyph_positions,
      gfx::RectF(100.0f, 20.0f), /*is_horizontal=*/true, text_data.text)));
  lines.push_back(InkTextLine(gfx::RectF(50.0f, 20.0f), /*text_info=*/{}));

  int initial_obj_count = FPDFPage_CountObjects(page.GetPage());
  engine->DrawText(kPageIndex, InkTextId(0), lines,
                   FontAscent(engine.get(), font_id, attributes.css_font_size),
                   /*pdf_zoom=*/1.0, attributes);

  // 2 objects added: 1 text object and 1 underline path.
  EXPECT_EQ(initial_obj_count + 2, FPDFPage_CountObjects(page.GetPage()));
}

TEST_P(PDFiumEngineInkDrawTextLineDecorationTest,
       EmojiWithoutFontDoesNotDrawUnderline) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  TestFont emoji_font = GetTestEmojiFont();
  ASSERT_TRUE(emoji_font.serialized_font);
  FontId id = emoji_font.font_id;
  engine->AddFont(id, "NotoColorEmoji",
                  gfx::SkDataToSpan(emoji_font.serialized_font));

  DrawTextData text_data = GetGlyphsForText("?", /*font_size=*/10.0f);
  InkTextBoxAttributes attributes = SampleInkTextBoxAttributes();
  attributes.styles.is_underline = true;

  int initial_obj_count = FPDFPage_CountObjects(page.GetPage());
  engine->DrawText(
      kPageIndex, InkTextId(0),
      {InkTextLine(InkTextInfo(id, text_data.glyphs, text_data.glyph_positions,
                               gfx::RectF(100.0f, 20.0f),
                               /*is_horizontal=*/true, u"\U0001F603"))},
      /*ascent=*/8.0f, /*pdf_zoom=*/1.0, attributes);

  EXPECT_EQ(initial_obj_count, FPDFPage_CountObjects(page.GetPage()));
}

TEST_P(PDFiumEngineInkDrawTextLineDecorationTest,
       SimultaneousStrikethroughAndUnderline) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);
  constexpr int kPageIndex = 0;
  PDFiumPage& page = GetPDFiumPage(*engine, kPageIndex);

  FontId font_id = AddDefaultFont(engine.get());
  constexpr float kFontSize = 10.0f;
  DrawTextData text_data = GetGlyphsForText("Hello!", kFontSize);
  ASSERT_FALSE(text_data.glyphs.empty());
  ASSERT_FALSE(text_data.glyph_positions.empty());

  int initial_obj_count = FPDFPage_CountObjects(page.GetPage());

  const gfx::RectF location(100.0f, 20.0f);

  InkTextBoxAttributes attributes = SampleInkTextBoxAttributes();
  attributes.rect = gfx::RectF(20.0f, 20.0f, 100.0f, 100.0f);
  attributes.css_font_size = kFontSize;
  attributes.orientation = 0;
  attributes.styles.is_strikethrough = true;
  attributes.styles.is_underline = true;

  engine->DrawText(
      kPageIndex, InkTextId(0),
      {InkTextLine(InkTextInfo(font_id, text_data.glyphs,
                               text_data.glyph_positions, location,
                               /*is_horizontal=*/true, text_data.text))},
      FontAscent(engine.get(), font_id, attributes.css_font_size),
      /*pdf_zoom=*/1.0, attributes);

  // 3 page objects generated: 1 text object + 2 path objects (strikethrough and
  // underline).
  int new_obj_count = FPDFPage_CountObjects(page.GetPage());
  ASSERT_EQ(new_obj_count, initial_obj_count + 3);

  FPDF_PAGEOBJECT text_obj =
      FPDFPage_GetObject(page.GetPage(), initial_obj_count);
  ASSERT_EQ(FPDF_PAGEOBJ_TEXT, FPDFPageObj_GetType(text_obj));

  FPDF_PAGEOBJECTMARK mark = FPDFPageObj_GetMark(text_obj, 0);
  ASSERT_EQ(kInkTextAnnotationIdentifierKey,
            base::UTF16ToUTF8(GetPageObjectMarkName(mark)));
  EXPECT_THAT(GetPageObjectMarkIntParam(mark, "IsStrikethrough"), Optional(1));
  EXPECT_THAT(GetPageObjectMarkIntParam(mark, "IsUnderline"), Optional(1));

  FPDF_PAGEOBJECT path_obj1 =
      FPDFPage_GetObject(page.GetPage(), initial_obj_count + 1);
  ASSERT_EQ(FPDF_PAGEOBJ_PATH, FPDFPageObj_GetType(path_obj1));

  FPDF_PAGEOBJECT path_obj2 =
      FPDFPage_GetObject(page.GetPage(), initial_obj_count + 2);
  ASSERT_EQ(FPDF_PAGEOBJ_PATH, FPDFPageObj_GetType(path_obj2));

  // Both path objects must have the mark attached.
  ASSERT_EQ(1, FPDFPageObj_CountMarks(path_obj1));
  FPDF_PAGEOBJECTMARK path_mark1 = FPDFPageObj_GetMark(path_obj1, 0);
  ASSERT_EQ(kInkTextAnnotationIdentifierKey,
            base::UTF16ToUTF8(GetPageObjectMarkName(path_mark1)));

  ASSERT_EQ(1, FPDFPageObj_CountMarks(path_obj2));
  FPDF_PAGEOBJECTMARK path_mark2 = FPDFPageObj_GetMark(path_obj2, 0);
  ASSERT_EQ(kInkTextAnnotationIdentifierKey,
            base::UTF16ToUTF8(GetPageObjectMarkName(path_mark2)));

  // Discarding the annotation removes all 3 objects.
  engine->DiscardText(InkTextId(0));
  EXPECT_EQ(initial_obj_count, FPDFPage_CountObjects(page.GetPage()));
}

INSTANTIATE_TEST_SUITE_P(All,
                         PDFiumEngineInkDrawTextLineDecorationTest,
                         testing::Bool());

using PDFiumEngineInkPrintTest = PDFiumTestBase;

TEST_P(PDFiumEngineInkPrintTest, InkStrokes) {
  NiceMock<MockTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("blank.pdf"));
  ASSERT_TRUE(engine);

  // Draw a stroke.
  static constexpr auto kInputs = std::to_array<PdfInkInputData>({
      {{5.0f, 5.0f}, base::Seconds(0.0f)},
      {{50.0f, 5.0f}, base::Seconds(0.1f)},
  });
  std::optional<ink::StrokeInputBatch> batch = CreateInkInputBatch(kInputs);
  ASSERT_TRUE(batch.has_value());
  auto brush = std::make_unique<PdfInkBrush>(PdfInkBrush::Type::kPen,
                                             SK_ColorRED, /*size=*/4.0f);
  ink::Stroke stroke(brush->ink_brush(), batch.value());
  static constexpr std::array<int, 1> kPagesToPrint = {0};
  static constexpr InkStrokeId kStrokeId(0);
  engine->ApplyStroke(kPagesToPrint[0], kStrokeId, stroke);

  blink::WebPrintParams print_params = GetDefaultPrintParams();
  print_params.printable_area_in_css_pixels = kPrintableAreaRect;
  print_params.print_scaling_option =
      printing::mojom::PrintScalingOption::kFitToPaper;

  engine->PrintBegin();
  std::vector<uint8_t> pdf_data =
      engine->PrintPages(kPagesToPrint, print_params);
  engine->PrintEnd();

  base::FilePath expected_output = GetInkTestDataFilePath(
      FILE_PATH_LITERAL("applied_stroke_printed_fit_to_page.png"));
  CheckPdfRendering(pdf_data, kPagesToPrint[0], {612, 792}, expected_output);
}

// Don't be concerned about any slight rendering differences in AGG vs. Skia,
// covering one of these is sufficient for checking how data is written out.
INSTANTIATE_TEST_SUITE_P(All, PDFiumEngineInkPrintTest, testing::Values(false));

class PDFiumEngineCaretTest : public PDFiumDrawSelectionTestBase {
 public:
  static constexpr gfx::Size kAnnotationFormFieldsVisiblePageSize{816, 1056};
  static constexpr gfx::Size kHelloWorldExpectedVisiblePageSize{266, 266};
  static constexpr gfx::PointF kHelloWorldGoodbyeWorldCharB{85.0f, 118.0f};
  PDFiumEngineCaretTest() : client_(/*use_skia_renderer=*/GetParam()) {}
  PDFiumEngineCaretTest(const PDFiumEngineCaretTest&) = delete;
  PDFiumEngineCaretTest& operator=(const PDFiumEngineCaretTest&) = delete;
  ~PDFiumEngineCaretTest() override = default;

  MockTestClient& client() { return client_; }

  void TearDown() override {
    // Reset `engine_` before PDFium gets uninitialized.
    engine_.reset();
    PDFiumDrawSelectionTestBase::TearDown();
  }

  [[nodiscard]] PDFiumEngine* CreateEngine(
      const base::FilePath::CharType* test_filename) {
    engine_ = InitializeEngine(&client_, test_filename);
    return engine_.get();
  }

  [[nodiscard]] PDFiumEngine* CreateEngineWithCaret(
      const base::FilePath::CharType* test_filename) {
    engine_ = InitializeEngine(&client_, test_filename);
    if (engine_) {
      // Plugin size chosen so all pages of the document are visible.
      engine_->PluginSizeUpdated({1024, 4096});
      engine_->UpdateFocus(true);
      engine_->SetCaretBrowsingEnabled(true);
    }
    return engine_.get();
  }

  bool HandleKeyDownEvent(ui::KeyboardCode key) {
    blink::WebKeyboardEvent event(
        blink::WebInputEvent::Type::kKeyDown,
        blink::WebInputEvent::kNoModifiers,
        blink::WebInputEvent::GetStaticTimeStampForTests());
    event.windows_key_code = key;
    return engine_->HandleInputEvent(event);
  }

 private:
  std::unique_ptr<PDFiumEngine> engine_;
  NiceMock<MockTestClient> client_;
};

TEST_P(PDFiumEngineCaretTest, InitializeCaretWithoutFocus) {
  PDFiumEngine* engine = CreateEngine(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  // Plugin size chosen so all pages of the document are visible.
  engine->PluginSizeUpdated({1024, 4096});

  DrawCaretAndExpectBlank(*engine, /*page_index=*/0,
                          kHelloWorldExpectedVisiblePageSize);

  // Engine does not have focus, so enabling caret browsing still draws blank.
  engine->SetCaretBrowsingEnabled(true);

  DrawCaretAndExpectBlank(*engine, /*page_index=*/0,
                          kHelloWorldExpectedVisiblePageSize);
}

TEST_P(PDFiumEngineCaretTest, SetCaretBrowsingEnabled) {
  PDFiumEngine* engine =
      CreateEngineWithCaret(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  DrawCaretAndCompareWithPlatformExpectations(*engine, /*page_index=*/0,
                                              "hello_world_caret.png");

  engine->SetCaretBrowsingEnabled(false);

  DrawCaretAndExpectBlank(*engine, /*page_index=*/0,
                          kHelloWorldExpectedVisiblePageSize);

  engine->SetCaretBrowsingEnabled(true);

  DrawCaretAndCompareWithPlatformExpectations(*engine, /*page_index=*/0,
                                              "hello_world_caret.png");
}

TEST_P(PDFiumEngineCaretTest, SetCaretBrowsingEnabledNoOp) {
  PDFiumEngine* engine =
      CreateEngineWithCaret(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  DrawCaretAndCompareWithPlatformExpectations(*engine, /*page_index=*/0,
                                              "hello_world_caret.png");

  EXPECT_TRUE(engine->HandleInputEvent(
      CreateLeftClickWebMouseEventAtPosition(kHelloWorldGoodbyeWorldCharB)));

  DrawCaretAndCompareWithPlatformExpectations(*engine, /*page_index=*/0,
                                              "hello_world_caret_1.png");

  // Already enabled. Caret should not move.
  engine->SetCaretBrowsingEnabled(true);

  DrawCaretAndCompareWithPlatformExpectations(*engine, /*page_index=*/0,
                                              "hello_world_caret_1.png");
}

TEST_P(PDFiumEngineCaretTest,
       SetCaretBrowsingEnabledSetsCaretAtFirstVisibleTextRun) {
  PDFiumEngine* engine =
      CreateEngineWithCaret(FILE_PATH_LITERAL("link_annots.pdf"));
  ASSERT_TRUE(engine);

  // Starts at first text run.
  DrawCaretAndCompareWithPlatformExpectations(
      *engine, /*page_index=*/0, "link_annots_visible_text_run_0.png");

  // Scroll so that text on page 0 and page 1 are visible.
  constexpr gfx::Size kPluginSizeWithPage0AndPage1{617, 900};
  engine->PluginSizeUpdated(kPluginSizeWithPage0AndPage1);
  engine->ScrolledToYPosition(400);

  DrawCaretAndExpectBlank(*engine, /*page_index=*/0, {612, 659});
  DrawCaretAndExpectBlank(*engine, /*page_index=*/1, {612, 227});

  engine->SetCaretBrowsingEnabled(false);
  engine->SetCaretBrowsingEnabled(true);

  DrawCaretAndCompareWithPlatformExpectations(
      *engine, /*page_index=*/0, "link_annots_visible_text_run_1.png");
  DrawCaretAndExpectBlank(*engine, /*page_index=*/1, {612, 227});

  // Scroll so both pages are visible, but only text on page 1 is visible.
  engine->ScrolledToYPosition(800);

  engine->SetCaretBrowsingEnabled(false);
  engine->SetCaretBrowsingEnabled(true);

  constexpr gfx::Size kPage0ExpectedVisiblePageSize{612, 259};
  DrawCaretAndExpectBlank(*engine, /*page_index=*/0,
                          kPage0ExpectedVisiblePageSize);
  DrawCaretAndCompareWithPlatformExpectations(
      *engine, /*page_index=*/1, "link_annots_visible_text_run_2.png");

  // Shrink the plugin's size so that no text is visible.
  engine->PluginSizeUpdated({617, 300});

  engine->SetCaretBrowsingEnabled(false);
  engine->SetCaretBrowsingEnabled(true);

  DrawCaretAndExpectBlank(*engine, /*page_index=*/0,
                          kPage0ExpectedVisiblePageSize);
  DrawCaretAndExpectBlank(*engine, /*page_index=*/1, {612, 27});

  // Go back to the previous plugin size. The caret should still be at the
  // previous position.
  engine->PluginSizeUpdated(kPluginSizeWithPage0AndPage1);

  DrawCaretAndExpectBlank(*engine, /*page_index=*/0,
                          kPage0ExpectedVisiblePageSize);
  DrawCaretAndCompareWithPlatformExpectations(
      *engine, /*page_index=*/1, "link_annots_visible_text_run_2.png");
}

TEST_P(PDFiumEngineCaretTest, UpdateFocus) {
  PDFiumEngine* engine =
      CreateEngineWithCaret(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  DrawCaretAndCompareWithPlatformExpectations(*engine, /*page_index=*/0,
                                              "hello_world_caret.png");

  engine->UpdateFocus(false);

  DrawCaretAndExpectBlank(*engine, /*page_index=*/0,
                          kHelloWorldExpectedVisiblePageSize);

  engine->UpdateFocus(true);

  DrawCaretAndCompareWithPlatformExpectations(*engine, /*page_index=*/0,
                                              "hello_world_caret.png");
}

TEST_P(PDFiumEngineCaretTest, DrawOnGeometryChange) {
  PDFiumEngine* engine =
      CreateEngineWithCaret(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  engine->ScrolledToXPosition(20);

  DrawCaretAndCompareWithPlatformExpectations(
      *engine, /*page_index=*/0, "hello_world_caret_on_geometry_change_0.png");

  engine->ScrolledToYPosition(40);

  DrawCaretAndCompareWithPlatformExpectations(
      *engine, /*page_index=*/0, "hello_world_caret_on_geometry_change_1.png");
}

TEST_P(PDFiumEngineCaretTest, TextClick) {
  PDFiumEngine* engine =
      CreateEngineWithCaret(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  // The "b" in "Goodbye, world!".
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateLeftClickWebMouseEventAtPosition(kHelloWorldGoodbyeWorldCharB)));

  DrawCaretAndCompareWithPlatformExpectations(*engine, /*page_index=*/0,
                                              "hello_world_caret_1.png");

  // The newline after "Hello, world!".
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateLeftClickWebMouseEventAtPosition(gfx::PointF(130, 190))));

  DrawCaretAndCompareWithPlatformExpectations(*engine, /*page_index=*/0,
                                              "hello_world_caret_newline.png");
}

TEST_P(PDFiumEngineCaretTest, TextMultiClick) {
  PDFiumEngine* engine =
      CreateEngineWithCaret(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  EXPECT_TRUE(engine->HandleInputEvent(
      CreateLeftClickWebMouseEventAtPosition(kHelloWorldGoodbyeWorldCharB)));

  DrawCaretAndCompareWithPlatformExpectations(*engine, /*page_index=*/0,
                                              "hello_world_caret_1.png");

  SimulateMultiClick(*engine, kHelloWorldGoodbyeWorldCharB, /*click_count=*/2);

  // Caret should not be visible.
  DrawCaretAndCompareWithPlatformExpectations(
      *engine, /*page_index=*/0, "hello_world_caret_text_selection_word.png");

  SimulateMultiClick(*engine, kHelloWorldGoodbyeWorldCharB, /*click_count=*/3);

  // Caret should not be visible.
  DrawCaretAndCompareWithPlatformExpectations(
      *engine, /*page_index=*/0, "hello_world_caret_text_selection_line.png");

  SimulateMultiClick(*engine, kHelloWorldGoodbyeWorldCharB, /*click_count=*/4);

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  DrawCaretAndCompareWithPlatformExpectations(*engine, /*page_index=*/0,
                                              "hello_world_caret_1.png");
#else
  // Caret should not be visible.
  DrawCaretAndCompareWithPlatformExpectations(
      *engine, /*page_index=*/0, "hello_world_caret_text_selection_line.png");
#endif
}

TEST_P(PDFiumEngineCaretTest, TextClickSyntheticWhitespace) {
  PDFiumEngine* engine =
      CreateEngineWithCaret(FILE_PATH_LITERAL("text_synthetic_whitespace.pdf"));
  ASSERT_TRUE(engine);

  // The synthetic whitespace with an empty screen rect.
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateLeftClickWebMouseEventAtPosition(gfx::PointF(102, 130))));

  DrawCaretAndCompareWithPlatformExpectations(
      *engine, /*page_index=*/0, "text_synthetic_whitespace_caret_0.png");
}

TEST_P(PDFiumEngineCaretTest, TextClickMultiPage) {
  PDFiumEngine* engine = CreateEngineWithCaret(
      FILE_PATH_LITERAL("multi_page_hello_world_with_empty_page.pdf"));
  ASSERT_TRUE(engine);

  // First page. The first "l" in "Hello, world!".
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateLeftClickWebMouseEventAtPosition(gfx::PointF(52, 190))));

  DrawCaretAndCompareWithPlatformExpectations(
      *engine, /*page_index=*/0, "multi_page_hello_world_caret_0.png");

  // Second page. The "w" in "Goodbye, world!".
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateLeftClickWebMouseEventAtPosition(gfx::PointF(100, 750))));

  DrawCaretAndCompareWithPlatformExpectations(
      *engine, /*page_index=*/2, "multi_page_hello_world_caret_1.png");
}

TEST_P(PDFiumEngineCaretTest, TextSelectAndMove) {
  PDFiumEngine* engine =
      CreateEngineWithCaret(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  engine->OnTextOrLinkAreaClick(kHelloWorldStartPosition, /*click_count=*/1);

  DrawCaretAndCompareWithPlatformExpectations(*engine, /*page_index=*/0,
                                              "hello_world_caret_start.png");

  EXPECT_TRUE(engine->ExtendSelectionByPoint(kHelloWorldEndPosition));

  // Caret should not be visible when text selecting.
  DrawCaretAndCompareWithPlatformExpectations(
      *engine, /*page_index=*/0, "hello_world_caret_text_selection.png");

  EXPECT_TRUE(HandleKeyDownEvent(ui::KeyboardCode::VKEY_RIGHT));

  // TODO(crbug.com/446944878): Caret should appear at the end of the text
  // selection.
  DrawCaretAndCompareWithPlatformExpectations(
      *engine, /*page_index=*/0, "hello_world_caret_text_selection_end.png");
}

TEST_P(PDFiumEngineCaretTest, TextSelectAndBack) {
  PDFiumEngine* engine =
      CreateEngineWithCaret(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  engine->OnTextOrLinkAreaClick(kHelloWorldStartPosition, /*click_count=*/1);

  DrawCaretAndCompareWithPlatformExpectations(*engine, /*page_index=*/0,
                                              "hello_world_caret_start.png");

  EXPECT_TRUE(engine->ExtendSelectionByPoint(kHelloWorldEndPosition));
  EXPECT_TRUE(engine->ExtendSelectionByPoint(kHelloWorldStartPosition));

  DrawCaretAndCompareWithPlatformExpectations(*engine, /*page_index=*/0,
                                              "hello_world_caret_start.png");
}

TEST_P(PDFiumEngineCaretTest, SelectAll) {
  PDFiumEngine* engine =
      CreateEngineWithCaret(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  DrawCaretAndCompareWithPlatformExpectations(*engine, /*page_index=*/0,
                                              "hello_world_caret.png");

  engine->SelectAll();

  // Caret should not be visible.
  DrawCaretAndCompareWithPlatformExpectations(
      *engine, /*page_index=*/0, "hello_world_caret_text_selection_all.png");
  DrawCaretAndCompareWithPlatformExpectations(
      *engine, /*page_index=*/1, "hello_world_caret_text_selection_all.png");
}

TEST_P(PDFiumEngineCaretTest, FormFocus) {
  PDFiumEngine* engine =
      CreateEngineWithCaret(FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);

  // Focus onto a form field page element.
  EXPECT_CALL(client(),
              FormFieldFocusChange(PDFiumEngineClient::FocusFieldType::kText));
  EXPECT_TRUE(HandleKeyDownEvent(ui::KeyboardCode::VKEY_TAB));
  EXPECT_TRUE(HandleKeyDownEvent(ui::KeyboardCode::VKEY_TAB));

  // Caret should not be visible.
  DrawCaretAndExpectBlank(*engine, /*page_index=*/0,
                          kAnnotationFormFieldsVisiblePageSize);

  // Press an arrow key, which is a key event that the caret may handle.
  EXPECT_TRUE(HandleKeyDownEvent(ui::KeyboardCode::VKEY_DOWN));

  // Caret should not be visible.
  DrawCaretAndExpectBlank(*engine, /*page_index=*/0,
                          kAnnotationFormFieldsVisiblePageSize);

  // Press tab, which will update focus to a different form field.
  EXPECT_TRUE(HandleKeyDownEvent(ui::KeyboardCode::VKEY_TAB));

  // Caret should not be visible.
  DrawCaretAndExpectBlank(*engine, /*page_index=*/0,
                          kAnnotationFormFieldsVisiblePageSize);

  // Click outside the form field to kill focus.
  EXPECT_CALL(client(), FormFieldFocusChange(
                            PDFiumEngineClient::FocusFieldType::kNoFocus));
  EXPECT_TRUE(engine->HandleInputEvent(
      CreateLeftClickWebMouseEventAtPosition(gfx::PointF(1.0f, 1.0f))));

  // Caret should be visible.
  DrawCaretAndCompare(*engine, /*page_index=*/0,
                      "annotation_form_fields_caret.png");
}

TEST_P(PDFiumEngineCaretTest, FormFieldLoseFocusGainFocus) {
  PDFiumEngine* engine =
      CreateEngineWithCaret(FILE_PATH_LITERAL("annotation_form_fields.pdf"));
  ASSERT_TRUE(engine);

  // Focus onto a form field page element.
  EXPECT_CALL(client(),
              FormFieldFocusChange(PDFiumEngineClient::FocusFieldType::kText));
  EXPECT_TRUE(HandleKeyDownEvent(ui::KeyboardCode::VKEY_TAB));
  EXPECT_TRUE(HandleKeyDownEvent(ui::KeyboardCode::VKEY_TAB));

  // Caret should not be visible.
  DrawCaretAndExpectBlank(*engine, /*page_index=*/0,
                          kAnnotationFormFieldsVisiblePageSize);

  EXPECT_CALL(client(), FormFieldFocusChange(
                            PDFiumEngineClient::FocusFieldType::kNoFocus));
  engine->UpdateFocus(false);

  EXPECT_CALL(client(),
              FormFieldFocusChange(PDFiumEngineClient::FocusFieldType::kText));
  engine->UpdateFocus(true);

  // Form still has focus, so caret should not be visible.
  DrawCaretAndExpectBlank(*engine, /*page_index=*/0,
                          kAnnotationFormFieldsVisiblePageSize);
}

TEST_P(PDFiumEngineCaretTest, ScrollToChar) {
  PDFiumEngine* engine =
      CreateEngineWithCaret(FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);

  // Already visible.
  EXPECT_CALL(client(), ScrollToX(_, _)).Times(0);
  EXPECT_CALL(client(), ScrollToY(_, _)).Times(0);
  EXPECT_TRUE(HandleKeyDownEvent(ui::KeyboardCode::VKEY_RIGHT));
  Mock::VerifyAndClearExpectations(&client());

  // Shrink the plugin size so only a portion of the page is visible.
  engine->PluginSizeUpdated({35, 300});

  EXPECT_CALL(client(), ScrollToX(37, /*force_smooth_scroll=*/false));
  EXPECT_CALL(client(), ScrollToY(0, /*force_smooth_scroll=*/false));
  EXPECT_TRUE(HandleKeyDownEvent(ui::KeyboardCode::VKEY_DOWN));
  Mock::VerifyAndClearExpectations(&client());

  EXPECT_CALL(client(), ScrollToX(36, /*force_smooth_scroll=*/false));
  EXPECT_CALL(client(), ScrollToY(327, /*force_smooth_scroll=*/false));
  EXPECT_TRUE(HandleKeyDownEvent(ui::KeyboardCode::VKEY_DOWN));
}

INSTANTIATE_TEST_SUITE_P(All, PDFiumEngineCaretTest, testing::Bool());

#endif  // BUILDFLAG(ENABLE_PDF_INK2)

class SearchStringTestClient : public TestClient {
 public:
  explicit SearchStringTestClient(bool use_skia_renderer)
      : TestClient(use_skia_renderer) {}
  SearchStringTestClient(const SearchStringTestClient&) = delete;
  SearchStringTestClient& operator=(const SearchStringTestClient&) = delete;
  ~SearchStringTestClient() override = default;

  std::vector<SearchStringResult> SearchString(
      const std::u16string& needle,
      const std::u16string& haystack,
      base::i18n::StringSearchSensitivity sensitivity) override {
    EXPECT_FALSE(needle.empty());
    EXPECT_FALSE(haystack.empty());
    return TextSearch(/*needle=*/needle, /*haystack=*/haystack, sensitivity);
  }

  MOCK_METHOD(void, ScrollToX, (int, bool), (override));
  MOCK_METHOD(void, ScrollToY, (int, bool), (override));
  MOCK_METHOD(void, OnNewTextFragmentsSearchStarted, (), (override));
};

class PDFiumEngineHighlightTextFragmentTest
    : public PDFiumEngineDrawSelectionTest {
 public:
  static constexpr gfx::Size kSpannerExpectedVisiblePageSize{816, 1056};

  std::unique_ptr<PDFiumEngine> InitializePdfEngine(TestClient& client) {
    std::unique_ptr<PDFiumEngine> engine =
        InitializeEngine(&client, FILE_PATH_LITERAL("spanner.pdf"));
    // Update the plugin size so that all the text is visible by
    // `HighlightChangeInvalidator`.
    engine->PluginSizeUpdated({821, 1059});
    return engine;
  }
};

TEST_P(PDFiumEngineHighlightTextFragmentTest, OnlyTextStart) {
  NiceMock<SearchStringTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializePdfEngine(client);
  ASSERT_TRUE(engine);
  engine->FindAndHighlightTextFragments({"Spanner"});

  DrawHighlightsAndCompare(*engine, 0, "spanner_text_start_highlight.png");
}

TEST_P(PDFiumEngineHighlightTextFragmentTest, TextStartAndEnd) {
  NiceMock<SearchStringTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializePdfEngine(client);
  ASSERT_TRUE(engine);

  engine->FindAndHighlightTextFragments({"spanner,database"});

  DrawHighlightsAndCompare(*engine, 0, "spanner_text_start_end_highlight.png");
}

TEST_P(PDFiumEngineHighlightTextFragmentTest, TextStartAndTextSuffix) {
  NiceMock<SearchStringTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializePdfEngine(client);
  ASSERT_TRUE(engine);

  engine->FindAndHighlightTextFragments({"how,-many"});

  DrawHighlightsAndCompare(*engine, 0,
                           "spanner_text_start_suffix_highlight.png");
}

TEST_P(PDFiumEngineHighlightTextFragmentTest, TextStartEndAndSuffix) {
  NiceMock<SearchStringTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializePdfEngine(client);
  ASSERT_TRUE(engine);

  engine->FindAndHighlightTextFragments({"this,api,-and"});

  DrawHighlightsAndCompare(*engine, 0,
                           "spanner_text_start_end_suffix_highlight.png");
}

TEST_P(PDFiumEngineHighlightTextFragmentTest, TextPrefixAndTextStart) {
  NiceMock<SearchStringTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializePdfEngine(client);
  ASSERT_TRUE(engine);

  engine->FindAndHighlightTextFragments({"is-,Google"});

  DrawHighlightsAndCompare(*engine, 0,
                           "spanner_text_prefix_start_highlight.png");
}

TEST_P(PDFiumEngineHighlightTextFragmentTest, TextPrefixStartAndSuffix) {
  NiceMock<SearchStringTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializePdfEngine(client);
  ASSERT_TRUE(engine);

  engine->FindAndHighlightTextFragments({"of-,Google,-'s"});

  DrawHighlightsAndCompare(*engine, 0,
                           "spanner_text_prefix_start_suffix_highlight.png");
}

TEST_P(PDFiumEngineHighlightTextFragmentTest, TextPrefixStartEndAndSuffix) {
  NiceMock<SearchStringTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializePdfEngine(client);
  ASSERT_TRUE(engine);

  engine->FindAndHighlightTextFragments({"and-,applications,old,-timestamps"});

  DrawHighlightsAndCompare(
      *engine, 0, "spanner_text_prefix_start_end_suffix_highlight.png");
}

TEST_P(PDFiumEngineHighlightTextFragmentTest, MultipleTextFragments) {
  NiceMock<SearchStringTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializePdfEngine(client);
  ASSERT_TRUE(engine);

  engine->FindAndHighlightTextFragments({"Google", "is-,Google",
                                         "of-,Google,-'s",
                                         "and-,applications,old,-timestamps"});

  DrawHighlightsAndCompare(*engine, 0,
                           "spanner_multiple_fragments_highlight.png");
}

TEST_P(PDFiumEngineHighlightTextFragmentTest, FragmentNotInPDF) {
  NiceMock<SearchStringTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializePdfEngine(client);
  ASSERT_TRUE(engine);

  engine->FindAndHighlightTextFragments({});
  DrawAndExpectBlank(*engine, 0, kSpannerExpectedVisiblePageSize);

  engine->FindAndHighlightTextFragments({"apples"});
  DrawAndExpectBlank(*engine, 0, kSpannerExpectedVisiblePageSize);

  engine->FindAndHighlightTextFragments({"of-,Google,-random"});
  DrawAndExpectBlank(*engine, 0, kSpannerExpectedVisiblePageSize);

  engine->FindAndHighlightTextFragments({"of-,Google,random"});
  DrawAndExpectBlank(*engine, 0, kSpannerExpectedVisiblePageSize);

  engine->FindAndHighlightTextFragments({"and-,applications,old,-random"});
  DrawAndExpectBlank(*engine, 0, kSpannerExpectedVisiblePageSize);

  engine->FindAndHighlightTextFragments({"apples-,Google"});
  DrawAndExpectBlank(*engine, 0, kSpannerExpectedVisiblePageSize);

  engine->FindAndHighlightTextFragments({"Google,-random"});
  DrawAndExpectBlank(*engine, 0, kSpannerExpectedVisiblePageSize);

  engine->FindAndHighlightTextFragments({"applications,random"});
  DrawAndExpectBlank(*engine, 0, kSpannerExpectedVisiblePageSize);

  engine->FindAndHighlightTextFragments({"applications,old,-random"});
  DrawAndExpectBlank(*engine, 0, kSpannerExpectedVisiblePageSize);
}

// Assert that the second highlight should clear the existing highlight.
TEST_P(PDFiumEngineHighlightTextFragmentTest, ConsecutiveHighlights) {
  NiceMock<SearchStringTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializePdfEngine(client);
  ASSERT_TRUE(engine);

  engine->FindAndHighlightTextFragments({"Spanner"});
  DrawHighlightsAndCompare(*engine, 0, "spanner_text_start_highlight.png");

  engine->FindAndHighlightTextFragments({"spanner,database"});
  DrawHighlightsAndCompare(*engine, 0, "spanner_text_start_end_highlight.png");
}

// Assert that a failed text fragment search should also clear the existing
// highlight.
TEST_P(PDFiumEngineHighlightTextFragmentTest,
       ClearExistingHighlightOnFailedFind) {
  NiceMock<SearchStringTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializePdfEngine(client);
  ASSERT_TRUE(engine);

  engine->FindAndHighlightTextFragments({"Spanner"});
  DrawHighlightsAndCompare(*engine, 0, "spanner_text_start_highlight.png");

  engine->FindAndHighlightTextFragments({"does_not_exist"});
  DrawAndExpectBlank(*engine, 0, kSpannerExpectedVisiblePageSize);
}

TEST_P(PDFiumEngineHighlightTextFragmentTest, RemoveTextFragments) {
  NiceMock<SearchStringTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializePdfEngine(client);
  ASSERT_TRUE(engine);

  engine->FindAndHighlightTextFragments({"Spanner"});
  DrawHighlightsAndCompare(*engine, 0, "spanner_text_start_highlight.png");

  engine->RemoveTextFragments();
  DrawAndExpectBlank(*engine, 0, kSpannerExpectedVisiblePageSize);
}

TEST_P(PDFiumEngineHighlightTextFragmentTest, ScrollToFirstTextFragment) {
  NiceMock<SearchStringTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializePdfEngine(client);
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({200, 400});

  EXPECT_CALL(client, ScrollToX(424, /*force_smooth_scroll=*/true));
  EXPECT_CALL(client, ScrollToY(750, /*force_smooth_scroll=*/true));

  engine->FindAndHighlightTextFragments({"difficult to implement"});
  engine->ScrollToFirstTextFragment(/*force_smooth_scroll=*/true);
}

// Assert that OnNewTextFragmentsSearchStarted() is called for any text
// fragment search.
TEST_P(PDFiumEngineHighlightTextFragmentTest, OnNewTextFragmentsSearchStarted) {
  SearchStringTestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializePdfEngine(client);
  ASSERT_TRUE(engine);

  {
    EXPECT_CALL(client, OnNewTextFragmentsSearchStarted);
    engine->FindAndHighlightTextFragments({});
  }
  {
    EXPECT_CALL(client, OnNewTextFragmentsSearchStarted);
    engine->FindAndHighlightTextFragments({"not_found"});
  }
  {
    EXPECT_CALL(client, OnNewTextFragmentsSearchStarted);
    engine->FindAndHighlightTextFragments({"Google"});
  }
}

TEST_P(PDFiumEngineHighlightTextFragmentTest,
       DrawBlockHighlightOverlappingTextFragment) {
  constexpr int kPageIndex = 0;
  NiceMock<SearchStringTestClient> client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("hello_world2.pdf"));
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({500, 500});

  // First draw only the text fragment "Hello".
  ASSERT_TRUE(engine->FindAndHighlightTextFragments({"Hello"}));
  base::flat_map<SkColor, int> fragment_only_colors =
      CountNonWhiteColors(DrawVisibleSelections(*engine, kPageIndex));
  ASSERT_EQ(1u, fragment_only_colors.size());
  const auto [fragment_color, fragment_only_pixels] =
      *fragment_only_colors.begin();
  ASSERT_EQ(
      static_cast<SkColor>(
          shared_highlighting::kFragmentTextBackgroundColorARGB),
      fragment_color);
  ASSERT_GT(fragment_only_pixels, 400);

  // Now block-highlight "Hel", which partially overlaps "Hello".
  engine->SetBlockHighlight({kPageIndex, 0}, {kPageIndex, 3});
  base::flat_map<SkColor, int> overlapped_colors =
      CountNonWhiteColors(DrawVisibleSelections(*engine, kPageIndex));

  // Both highlight colors should be visible: the overlapping "Hel" is drawn in
  // the block highlight color instead of the text fragment color, while the
  // non-overlapping "lo" stays in the text fragment color.
  ASSERT_EQ(2u, overlapped_colors.size());
  auto it = overlapped_colors.find(fragment_color);
  ASSERT_NE(it, overlapped_colors.end());
  EXPECT_LT(it->second, fragment_only_pixels);
}

INSTANTIATE_TEST_SUITE_P(All,
                         PDFiumEngineHighlightTextFragmentTest,
                         testing::Bool());

class PDFiumEngineHighlightSearchTermsTest
    : public PDFiumEngineHighlightTextFragmentTest {
 public:
  std::unique_ptr<PDFiumEngine> InitializeMultiPagesPdfEngine(
      TestClient& client) {
    return InitializeEngine(&client,
                            FILE_PATH_LITERAL("ink_text_multi_pages.pdf"));
  }
};

TEST_P(PDFiumEngineHighlightSearchTermsTest, FindSortAndMergeTerms) {
  NiceMock<SearchStringTestClient> client(GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeMultiPagesPdfEngine(client);
  ASSERT_TRUE(engine);

  // Out-of-order terms sort by ascending (page_index, char_index).
  EXPECT_TRUE(engine->FindAndHighlightSearchTerms({"0", "Page", "Hello"}));
  ASSERT_EQ(5u, engine->text_fragment_highlights_for_testing().size());
  EXPECT_EQ(0u, engine->text_fragment_highlights_for_testing()[0].page_index());
  EXPECT_EQ(0, engine->text_fragment_highlights_for_testing()[0].char_index());
  EXPECT_EQ(0u, engine->text_fragment_highlights_for_testing()[1].page_index());
  EXPECT_EQ(6, engine->text_fragment_highlights_for_testing()[1].char_index());
  EXPECT_EQ(0u, engine->text_fragment_highlights_for_testing()[2].page_index());
  EXPECT_EQ(11, engine->text_fragment_highlights_for_testing()[2].char_index());
  EXPECT_EQ(2u, engine->text_fragment_highlights_for_testing()[3].page_index());
  EXPECT_EQ(2u, engine->text_fragment_highlights_for_testing()[4].page_index());

  // Overlapping/duplicate terms merge into one range per matching page.
  EXPECT_TRUE(engine->FindAndHighlightSearchTerms(
      {"Hello", "Hello Page", "Page", "Hello"}));
  ASSERT_EQ(2u, engine->text_fragment_highlights_for_testing().size());
  EXPECT_EQ(0, engine->text_fragment_highlights_for_testing()[0].char_index());
  EXPECT_EQ(10, engine->text_fragment_highlights_for_testing()[0].char_count());
  EXPECT_EQ(0, engine->text_fragment_highlights_for_testing()[1].char_index());
  EXPECT_EQ(10, engine->text_fragment_highlights_for_testing()[1].char_count());
}

TEST_P(PDFiumEngineHighlightSearchTermsTest, ScrollToFirstSearchResult) {
  NiceMock<SearchStringTestClient> client(GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializeMultiPagesPdfEngine(client);
  ASSERT_TRUE(engine);
  engine->PluginSizeUpdated({200, 200});

  // Matches on pages 0 and 2; starting at page 1 scrolls to page 2.
  EXPECT_TRUE(engine->FindAndHighlightSearchTerms({"Hello"}));
  int scroll_y_page2 = 0;
  EXPECT_CALL(client, ScrollToY(testing::_, /*force_smooth_scroll=*/false))
      .WillOnce(testing::SaveArg<0>(&scroll_y_page2));
  engine->ScrollToFirstSearchResult(/*start_page_index=*/1u);
  EXPECT_GT(scroll_y_page2, 400);
  testing::Mock::VerifyAndClearExpectations(&client);

  // Starting at page 2 for a match only on page 0 wraps around to page 0.
  engine->ScrolledToYPosition(scroll_y_page2);
  int scroll_y_page0 = 1000;
  EXPECT_CALL(client, ScrollToY(testing::_, /*force_smooth_scroll=*/false))
      .WillOnce(testing::SaveArg<0>(&scroll_y_page0));
  EXPECT_TRUE(engine->FindAndHighlightSearchTerms({"Page 0"}));
  engine->ScrollToFirstSearchResult(/*start_page_index=*/2u);
  EXPECT_LT(scroll_y_page0, 300);
}

TEST_P(PDFiumEngineHighlightSearchTermsTest, DrawAndClearHighlights) {
  NiceMock<SearchStringTestClient> client(GetParam());
  std::unique_ptr<PDFiumEngine> engine = InitializePdfEngine(client);
  ASSERT_TRUE(engine);

  engine->FindAndHighlightTextFragments({"Spanner"});
  EXPECT_CALL(client, OnNewTextFragmentsSearchStarted).Times(2);
  EXPECT_TRUE(engine->FindAndHighlightSearchTerms(
      {"Spanner: Google's Globally-Distributed Database"}));
  DrawHighlightsAndCompare(*engine, 0, "spanner_text_start_end_highlight.png");

  // Running a failed search clears existing highlights.
  EXPECT_FALSE(engine->FindAndHighlightSearchTerms({"does_not_exist"}));
  DrawAndExpectBlank(*engine, 0, kSpannerExpectedVisiblePageSize);
}

INSTANTIATE_TEST_SUITE_P(All,
                         PDFiumEngineHighlightSearchTermsTest,
                         testing::Bool());

}  // namespace chrome_pdf
