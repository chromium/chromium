// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/printing/browser/print_to_pdf/pdf_print_utils.h"

#include <limits>
#include <optional>
#include <string>
#include <variant>

#include "components/printing/browser/print_to_pdf/pdf_print_result.h"
#include "components/printing/common/print.mojom.h"
#include "printing/page_number.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace print_to_pdf {

namespace {

using printing::PageRange;
using printing::PageRanges;
using testing::ElementsAre;
using testing::ElementsAreArray;
using testing::VariantWith;

TEST(PageRangeTextToPagesTest, General) {
  EXPECT_THAT(
      TextPageRangesToPageRanges("-"),
      VariantWith<PageRanges>(ElementsAre(PageRange{0, PageRange::kMaxPage})));

  // If no start page is specified, we start at the first page.
  EXPECT_THAT(TextPageRangesToPageRanges("-5"),
              VariantWith<PageRanges>(ElementsAre(PageRange{0, 4})));

  // If no end page is specified, we end at the last page.
  EXPECT_THAT(
      TextPageRangesToPageRanges("5-"),
      VariantWith<PageRanges>(ElementsAre(PageRange{4, PageRange::kMaxPage})));

  // Multiple ranges are separated by commas.
  EXPECT_THAT(TextPageRangesToPageRanges("1-3,9-10,4-6"),
              VariantWith<PageRanges>(
                  ElementsAreArray<PageRange>({{0, 2}, {8, 9}, {3, 5}})));

  // White space is ignored.
  EXPECT_THAT(TextPageRangesToPageRanges("1- 3, 9-10,4 -6"),
              VariantWith<PageRanges>(
                  ElementsAreArray<PageRange>({{0, 2}, {8, 9}, {3, 5}})));

  // Range with a start page greater than the end page results in an error.
  EXPECT_THAT(
      TextPageRangesToPageRanges("6-4"),
      VariantWith<PdfPrintResult>(PdfPrintResult::kPageRangeInvalidRange));

  // Invalid input results in an error.
  EXPECT_THAT(
      TextPageRangesToPageRanges("abcd"),
      VariantWith<PdfPrintResult>(PdfPrintResult::kPageRangeSyntaxError));

  // Invalid input results in an error.
  EXPECT_THAT(
      TextPageRangesToPageRanges("1-3,9-a10,4-6"),
      VariantWith<PdfPrintResult>(PdfPrintResult::kPageRangeSyntaxError));
}

std::variant<printing::mojom::PrintPagesParamsPtr, std::string>
GetPrintPagesParamsForTesting(std::optional<double> scale,
                              std::optional<double> paper_width,
                              std::optional<double> paper_height,
                              std::optional<double> margin) {
  return GetPrintPagesParams(
      GURL(), /*landscape=*/std::nullopt,
      /*display_header_footer=*/std::nullopt,
      /*print_background=*/std::nullopt, scale, paper_width, paper_height,
      /*margin_top=*/margin, /*margin_bottom=*/margin, /*margin_left=*/margin,
      /*margin_right=*/margin, /*header_template=*/std::nullopt,
      /*footer_template=*/std::nullopt, /*prefer_css_page_size=*/std::nullopt,
      /*generate_tagged_pdf=*/std::nullopt,
      /*generate_document_outline=*/std::nullopt);
}

TEST(GetPrintPagesParamsTest, Defaults) {
  EXPECT_THAT(GetPrintPagesParamsForTesting(std::nullopt, std::nullopt,
                                            std::nullopt, std::nullopt),
              VariantWith<printing::mojom::PrintPagesParamsPtr>(testing::_));
}

TEST(GetPrintPagesParamsTest, TooSmallPaperSize) {
  EXPECT_THAT(GetPrintPagesParamsForTesting(std::nullopt, std::nullopt,
                                            1.0e-308, std::nullopt),
              VariantWith<std::string>("paper height is too small"));
  EXPECT_THAT(GetPrintPagesParamsForTesting(std::nullopt, 1.0e-308,
                                            std::nullopt, std::nullopt),
              VariantWith<std::string>("paper width is too small"));
  EXPECT_THAT(GetPrintPagesParamsForTesting(
                  std::nullopt, std::numeric_limits<double>::denorm_min(),
                  std::nullopt, std::nullopt),
              VariantWith<std::string>("paper width is too small"));
}

TEST(GetPrintPagesParamsTest, NonFiniteValues) {
  constexpr double kInf = std::numeric_limits<double>::infinity();
  constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
  EXPECT_THAT(GetPrintPagesParamsForTesting(std::nullopt, kInf, std::nullopt,
                                            std::nullopt),
              VariantWith<std::string>("paper width must be finite"));
  EXPECT_THAT(GetPrintPagesParamsForTesting(std::nullopt, kNaN, std::nullopt,
                                            std::nullopt),
              VariantWith<std::string>("paper width must be finite"));
  EXPECT_THAT(GetPrintPagesParamsForTesting(std::nullopt, std::nullopt, kInf,
                                            std::nullopt),
              VariantWith<std::string>("paper height must be finite"));
  EXPECT_THAT(GetPrintPagesParamsForTesting(std::nullopt, std::nullopt, kNaN,
                                            std::nullopt),
              VariantWith<std::string>("paper height must be finite"));
  EXPECT_THAT(GetPrintPagesParamsForTesting(std::nullopt, std::nullopt,
                                            std::nullopt, kInf),
              VariantWith<std::string>("margins must be finite"));
  EXPECT_THAT(GetPrintPagesParamsForTesting(std::nullopt, std::nullopt,
                                            std::nullopt, kNaN),
              VariantWith<std::string>("margins must be finite"));
  EXPECT_THAT(GetPrintPagesParamsForTesting(kNaN, std::nullopt, std::nullopt,
                                            std::nullopt),
              VariantWith<std::string>("scale is outside of [0.1 - 2] range"));
}

}  // namespace

}  // namespace print_to_pdf
