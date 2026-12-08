// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "pdf/pdfium/pdfium_range.h"

#include <memory>

#include "pdf/pdfium/pdfium_engine.h"
#include "pdf/pdfium/pdfium_page.h"
#include "pdf/pdfium/pdfium_test_base.h"
#include "pdf/test/test_client.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace chrome_pdf {

class PDFiumRangeTest : public PDFiumTestBase {
 public:
  PDFiumRangeTest() : client_(/*use_skia_renderer=*/GetParam()) {}

  void SetUp() override {
    PDFiumTestBase::SetUp();
    engine_ = InitializeEngine(&client_, FILE_PATH_LITERAL("hello_world2.pdf"));
    ASSERT_TRUE(engine_);
  }

  void TearDown() override {
    // Must reset the PDFiumEngine before PDFiumTestBase uninitializes PDFium
    // altogether.
    engine_.reset();
    PDFiumTestBase::TearDown();
  }

  PDFiumEngine* engine() { return engine_.get(); }

 private:
  TestClient client_;
  std::unique_ptr<PDFiumEngine> engine_;
};

TEST_P(PDFiumRangeTest, Empty) {
  PDFiumPage page(engine(), 0);
  page.MarkAvailable();
  {
    PDFiumRange range(&page, /*char_index=*/0, /*char_count=*/0);
    EXPECT_EQ(0, range.char_index());
    EXPECT_EQ(0, range.char_count());
    EXPECT_EQ(u"", range.GetText());
  }
  {
    PDFiumRange range(&page, /*char_index=*/1, /*char_count=*/0);
    EXPECT_EQ(1, range.char_index());
    EXPECT_EQ(0, range.char_count());
    EXPECT_EQ(u"", range.GetText());
  }
}

TEST_P(PDFiumRangeTest, Forward) {
  PDFiumPage page(engine(), 0);
  page.MarkAvailable();
  {
    PDFiumRange range(&page, /*char_index=*/0, /*char_count=*/2);
    EXPECT_EQ(0, range.char_index());
    EXPECT_EQ(2, range.char_count());
    EXPECT_EQ(u"He", range.GetText());
  }
  {
    PDFiumRange range(&page, /*char_index=*/15, /*char_count=*/3);
    EXPECT_EQ(15, range.char_index());
    EXPECT_EQ(3, range.char_count());
    EXPECT_EQ(u"Goo", range.GetText());
  }
  {
    PDFiumRange range(&page, /*char_index=*/28, /*char_count=*/2);
    EXPECT_EQ(28, range.char_index());
    EXPECT_EQ(2, range.char_count());
    EXPECT_EQ(u"d!", range.GetText());
  }
  {
    PDFiumRange range(&page, /*char_index=*/29, /*char_count=*/1);
    EXPECT_EQ(29, range.char_index());
    EXPECT_EQ(1, range.char_count());
    EXPECT_EQ(u"!", range.GetText());
  }
}

TEST_P(PDFiumRangeTest, Backward) {
  PDFiumPage page(engine(), 0);
  page.MarkAvailable();
  {
    PDFiumRange range(&page, /*char_index=*/2, /*char_count=*/-2);
    EXPECT_EQ(2, range.char_index());
    EXPECT_EQ(-2, range.char_count());
    EXPECT_EQ(u"He", range.GetText());
  }
  {
    PDFiumRange range(&page, /*char_index=*/18, /*char_count=*/-3);
    EXPECT_EQ(18, range.char_index());
    EXPECT_EQ(-3, range.char_count());
    EXPECT_EQ(u"Goo", range.GetText());
  }
  {
    PDFiumRange range(&page, /*char_index=*/30, /*char_count=*/-2);
    EXPECT_EQ(30, range.char_index());
    EXPECT_EQ(-2, range.char_count());
    EXPECT_EQ(u"d!", range.GetText());
  }
  {
    PDFiumRange range(&page, /*char_index=*/30, /*char_count=*/-1);
    EXPECT_EQ(30, range.char_index());
    EXPECT_EQ(-1, range.char_count());
    EXPECT_EQ(u"!", range.GetText());
  }
}

TEST_P(PDFiumRangeTest, CreateBackwards) {
  PDFiumPage page(engine(), 0);
  page.MarkAvailable();
  {
    auto range =
        PDFiumRange::CreateBackwards(&page, /*char_index=*/1, /*char_count=*/0);
    EXPECT_EQ(1, range.char_index());
    EXPECT_EQ(0, range.char_count());
    EXPECT_EQ(u"", range.GetText());
  }
  {
    auto range =
        PDFiumRange::CreateBackwards(&page, /*char_index=*/0, /*char_count=*/2);
    EXPECT_EQ(2, range.char_index());
    EXPECT_EQ(-2, range.char_count());
    EXPECT_EQ(u"He", range.GetText());
  }
  {
    auto range = PDFiumRange::CreateBackwards(&page, /*char_index=*/15,
                                              /*char_count=*/3);
    EXPECT_EQ(18, range.char_index());
    EXPECT_EQ(-3, range.char_count());
    EXPECT_EQ(u"Goo", range.GetText());
  }
}

TEST_P(PDFiumRangeTest, GetFirstDrawnCharIndex) {
  PDFiumPage page(engine(), 0);
  page.MarkAvailable();

  // The text is "Hello, world!\r\nGoodbye, world!". The document has no
  // characters for the line break.
  EXPECT_EQ(0, PDFiumRange(&page, /*char_index=*/0, /*char_count=*/5)
                   .GetFirstDrawnCharIndex());
  EXPECT_EQ(15, PDFiumRange(&page, /*char_index=*/15, /*char_count=*/3)
                    .GetFirstDrawnCharIndex());
  EXPECT_EQ(15, PDFiumRange(&page, /*char_index=*/13, /*char_count=*/5)
                    .GetFirstDrawnCharIndex());

  // The space after the comma is drawn, but it is not a character with a
  // glyph.
  EXPECT_EQ(7, PDFiumRange(&page, /*char_index=*/6, /*char_count=*/3)
                   .GetFirstDrawnCharIndex());

  // A backward range starts at the same character as the forward one.
  EXPECT_EQ(15, PDFiumRange::CreateBackwards(&page, /*char_index=*/13,
                                             /*char_count=*/5)
                    .GetFirstDrawnCharIndex());

  // A range without such a character.
  EXPECT_EQ(13, PDFiumRange(&page, /*char_index=*/13, /*char_count=*/2)
                    .GetFirstDrawnCharIndex());
}

INSTANTIATE_TEST_SUITE_P(All, PDFiumRangeTest, testing::Bool());

using PDFiumRangeBadPageTest = PDFiumTestBase;

TEST_P(PDFiumRangeBadPageTest, AllTextOnPage) {
  TestClient client(/*use_skia_renderer=*/GetParam());
  std::unique_ptr<PDFiumEngine> engine =
      InitializeEngine(&client, FILE_PATH_LITERAL("bad_page.pdf"));
  ASSERT_TRUE(engine);

  PDFiumPage page(engine.get(), 0);
  page.MarkAvailable();

  PDFiumRange range = PDFiumRange::AllTextOnPage(&page);
  EXPECT_EQ(0, range.char_index());
  EXPECT_EQ(0, range.char_count());
  EXPECT_EQ(u"", range.GetText());
}

INSTANTIATE_TEST_SUITE_P(All, PDFiumRangeBadPageTest, testing::Bool());

}  // namespace chrome_pdf
