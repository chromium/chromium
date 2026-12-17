// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/ui/markdown_formatter.h"

#import <UIKit/UIKit.h>

#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

// Task plan from the Gemini web app's `browser_actuation_card_scuba_test.ts`.
NSString* const kCvsTaskPlan =
    @"1. Go to [cvs.com](https://www.cvs.com), log in using browser-saved "
    @"credentials if available.\n"
    @"2. Gather a list of prescriptions filled for the user over the past "
    @"**2 years** (from September 2024 to September 2026).\n"
    @"3. Then, navigate to [onemedical.com](https://onemedical.com), log in, "
    @"and **draft a message** to the user's primary care doctor/provider "
    @"containing the gathered prescription list **without sending it**.";

class MarkdownFormatterTest : public PlatformTest {
 protected:
  // Returns `markdown` formatted in the fixture's font and color, with its
  // links shown as `link_style`.
  NSAttributedString* Format(
      NSString* markdown,
      MarkdownLinkStyle link_style = MarkdownLinkStyle::kTappable) {
    return AttributedStringFromMarkdown(markdown, font_, text_color_,
                                        link_style);
  }

  // Returns the style of the paragraph of `text` containing `substring`.
  NSParagraphStyle* ParagraphStyleOf(NSAttributedString* text,
                                     NSString* substring) {
    return [text attribute:NSParagraphStyleAttributeName
                   atIndex:[text.string rangeOfString:substring].location
            effectiveRange:nullptr];
  }

  // Returns the substrings of `text` in the bold font, in order.
  NSArray<NSString*>* BoldSubstrings(NSAttributedString* text) {
    NSMutableArray<NSString*>* substrings = [NSMutableArray array];
    [text enumerateAttribute:NSFontAttributeName
                     inRange:NSMakeRange(0, text.length)
                     options:0
                  usingBlock:^(UIFont* font, NSRange range, BOOL* stop) {
                    if ([font isEqual:bold_font_]) {
                      [substrings
                          addObject:[text.string substringWithRange:range]];
                    }
                  }];
    return substrings;
  }

  // Returns the substrings of `text` with a link, in order.
  NSArray<NSString*>* LinkSubstrings(NSAttributedString* text) {
    NSMutableArray<NSString*>* substrings = [NSMutableArray array];
    [text enumerateAttribute:NSLinkAttributeName
                     inRange:NSMakeRange(0, text.length)
                     options:0
                  usingBlock:^(NSURL* link, NSRange range, BOOL* stop) {
                    if (link) {
                      [substrings
                          addObject:[text.string substringWithRange:range]];
                    }
                  }];
    return substrings;
  }

  // Returns the width of `text` in the fixture's font.
  CGFloat WidthOf(NSString* text) {
    return [text sizeWithAttributes:@{NSFontAttributeName : font_}].width;
  }

  UIFont* font_ = [UIFont systemFontOfSize:13];
  UIFont* bold_font_ = [UIFont
      fontWithDescriptor:[font_.fontDescriptor fontDescriptorWithSymbolicTraits:
                                                   UIFontDescriptorTraitBold]
                    size:13];
  UIColor* text_color_ = [UIColor colorNamed:kRedColor];
};

// Tests that numbered list items are laid out in two columns with space
// between them, bold text uses the bold font, HTTP(S) links keep their URLs in
// the bold font and all text has the given color.
TEST_F(MarkdownFormatterTest, FormatsNumberedStepsWithBoldAndLinks) {
  NSAttributedString* plan = Format(kCvsTaskPlan);

  EXPECT_NSEQ(@"\t1.\tGo to cvs.com, log in using browser-saved credentials "
              @"if available.\n"
              @"\t2.\tGather a list of prescriptions filled for the user over "
              @"the past 2 years (from September 2024 to September 2026).\n"
              @"\t3.\tThen, navigate to onemedical.com, log in, and draft a "
              @"message to the user's primary care doctor/provider containing "
              @"the gathered prescription list without sending it.",
              plan.string);
  EXPECT_NSEQ((@[
                @"cvs.com", @"2 years", @"onemedical.com", @"draft a message",
                @"without sending it"
              ]),
              BoldSubstrings(plan));
  NSArray<NSTextTab*>* tab_stops = ParagraphStyleOf(plan, @"Go to").tabStops;
  ASSERT_EQ(2u, tab_stops.count);
  EXPECT_EQ(NSTextAlignmentRight, tab_stops[0].alignment);
  EXPECT_EQ(tab_stops[1].location, ParagraphStyleOf(plan, @"Go to").headIndent);
  EXPECT_NSEQ(tab_stops, ParagraphStyleOf(plan, @"Gather").tabStops);
  EXPECT_NSEQ(tab_stops, ParagraphStyleOf(plan, @"Then").tabStops);
  EXPECT_EQ(0, ParagraphStyleOf(plan, @"Go to").paragraphSpacingBefore);
  EXPECT_GT(ParagraphStyleOf(plan, @"Gather").paragraphSpacingBefore, 0);
  EXPECT_NSEQ((@[ @"cvs.com", @"onemedical.com" ]), LinkSubstrings(plan));
  EXPECT_NSEQ([NSURL URLWithString:@"https://www.cvs.com"],
              [plan attribute:NSLinkAttributeName
                         atIndex:[plan.string rangeOfString:@"cvs.com"].location
                  effectiveRange:nullptr]);
  NSDictionary* regular_attributes =
      [plan attributesAtIndex:[plan.string rangeOfString:@"Then"].location
               effectiveRange:nullptr];
  EXPECT_NSEQ(font_, regular_attributes[NSFontAttributeName]);
  EXPECT_NSEQ(text_color_, regular_attributes[NSForegroundColorAttributeName]);
}

// Tests that a number in the middle of a line or after indentation isn't laid
// out as a list item.
TEST_F(MarkdownFormatterTest, KeepsNumbersWithinLinesAsText) {
  NSAttributedString* plan = Format(@"Step 1. Go\n  2. Indented");

  EXPECT_NSEQ(@"Step 1. Go\n  2. Indented", plan.string);
  EXPECT_NSEQ(nil, ParagraphStyleOf(plan, @"Step"));
  EXPECT_NSEQ(nil, ParagraphStyleOf(plan, @"Indented"));
}

// Tests that a bold number's column fits the number in the bold font.
TEST_F(MarkdownFormatterTest, FitsBoldNumbersInTheirColumn) {
  NSAttributedString* plan = Format(@"**1.** Step");

  EXPECT_NSEQ(@"\t1.\tStep", plan.string);
  NSArray<NSTextTab*>* tab_stops = ParagraphStyleOf(plan, @"Step").tabStops;
  ASSERT_EQ(2u, tab_stops.count);
  EXPECT_EQ(
      [@"1." sizeWithAttributes:@{NSFontAttributeName : bold_font_}].width,
      tab_stops[0].location);
}

// Tests that empty text stays empty.
TEST_F(MarkdownFormatterTest, FormatsEmptyText) {
  EXPECT_EQ(0u, Format(@"").length);
}

// Tests that only numbered list items get a hanging indent.
TEST_F(MarkdownFormatterTest, IndentsOnlyNumberedSteps) {
  NSAttributedString* plan = Format(@"Here's the plan:\n\n1. Do it");

  EXPECT_NSEQ(@"Here's the plan:\n\n\t1.\tDo it", plan.string);
  EXPECT_EQ(0, ParagraphStyleOf(plan, @"Here's").headIndent);
  EXPECT_GT(ParagraphStyleOf(plan, @"Do it").headIndent, 0);
  EXPECT_GT(ParagraphStyleOf(plan, @"Do it").paragraphSpacingBefore, 0);
}

// Tests that numbers with more digits don't push their item's text further,
// since all numbers fit in the widest one's column.
TEST_F(MarkdownFormatterTest, AlignsTextOfStepsWithLongerNumbers) {
  NSAttributedString* plan = Format(@"9. Short step\n10. Next step");

  NSParagraphStyle* short_style = ParagraphStyleOf(plan, @"Short");
  ASSERT_EQ(2u, short_style.tabStops.count);
  EXPECT_EQ(WidthOf(@"10."), short_style.tabStops[0].location);
  EXPECT_NSEQ(short_style.tabStops, ParagraphStyleOf(plan, @"Next").tabStops);
  EXPECT_EQ(short_style.headIndent, ParagraphStyleOf(plan, @"Next").headIndent);
}

// Tests that italics, inline code and strikethrough are shown as regular text,
// and bold labels and bold italics as bold.
TEST_F(MarkdownFormatterTest, ShowsOtherFormattingAsRegularText) {
  NSAttributedString* plan = Format(
      @"**Label:** Past *2 years* with `code`, ~~strike~~ and ***both***.");

  EXPECT_NSEQ(@"Label: Past 2 years with code, strike and both.", plan.string);
  EXPECT_NSEQ((@[ @"Label:", @"both" ]), BoldSubstrings(plan));
}

// Tests that links other than valid HTTP(S) ones are shown as plain text.
TEST_F(MarkdownFormatterTest, ShowsNonWebLinksAsPlainText) {
  NSAttributedString* plan =
      Format(@"[Run](javascript:alert(1)), [mail](mailto:a@example.com), "
             @"[broken](https://) or [open](HTTP://example.com).");

  EXPECT_NSEQ(@"Run, mail, broken or open.", plan.string);
  EXPECT_NSEQ(@[ @"open" ], LinkSubstrings(plan));
  EXPECT_NSEQ(@[ @"open" ], BoldSubstrings(plan));
}

// Tests that text the Markdown parser rejects, here because of an unpaired
// surrogate, is shown unparsed in the base style.
TEST_F(MarkdownFormatterTest, FallsBackToUnparsedText) {
  const unichar kUnpairedSurrogate = 0xD800;
  NSString* unparsable =
      [NSString stringWithFormat:@"%C **bold**", kUnpairedSurrogate];

  NSAttributedString* plan = Format(unparsable);

  EXPECT_NSEQ(unparsable, plan.string);
  NSRange range;
  EXPECT_NSEQ((@{
                NSFontAttributeName : font_,
                NSForegroundColorAttributeName : text_color_,
              }),
              [plan attributesAtIndex:0 effectiveRange:&range]);
  EXPECT_EQ(plan.length, range.length);
}

// Tests that bulleted items are laid out like numbered ones, with a bullet in
// the number column.
TEST_F(MarkdownFormatterTest, FormatsBulletedItems) {
  NSAttributedString* text = Format(@"* a\n- b\n+ c\n• d\n1. e");

  EXPECT_NSEQ(@"\t•\ta\n\t•\tb\n\t•\tc\n\t•\td\n\t1.\te", text.string);
  NSParagraphStyle* style = ParagraphStyleOf(text, @"a");
  ASSERT_EQ(2u, style.tabStops.count);
  EXPECT_GT(style.headIndent, 0);
  EXPECT_NSEQ(style.tabStops, ParagraphStyleOf(text, @"e").tabStops);

  NSAttributedString* labels = Format(@"* **Small:** $5\n- **Large:** $9");
  EXPECT_NSEQ(@"\t•\tSmall: $5\n\t•\tLarge: $9", labels.string);
  EXPECT_NSEQ((@[ @"Small:", @"Large:" ]), BoldSubstrings(labels));
}

// Tests that `*`, `-` and `+` are kept when they don't start a list item.
TEST_F(MarkdownFormatterTest, KeepsBulletCharactersWithinText) {
  EXPECT_NSEQ(@"-5 and 2 * 3 + 1", Format(@"-5 and 2 * 3 + 1").string);
}

// Tests that nested bulleted items get a bullet but keep their indentation
// instead of being laid out as list items.
TEST_F(MarkdownFormatterTest, IndentsNestedBulletedItems) {
  NSAttributedString* text = Format(@"1. Find:\n   - **green**\n   * cheap");

  EXPECT_NSEQ(@"\t1.\tFind:\n   • green\n   • cheap", text.string);
  EXPECT_NSEQ(nil, ParagraphStyleOf(text, @"green"));
  EXPECT_NSEQ(@[ @"green" ], BoldSubstrings(text));
}

// Tests that links are shown as bold text in the text color, without their
// URL, with `kBoldTextOnly`.
TEST_F(MarkdownFormatterTest, ShowsLinksAsBoldTextOnly) {
  NSAttributedString* text = Format(@"[rei.com](https://www.rei.com)",
                                    MarkdownLinkStyle::kBoldTextOnly);

  EXPECT_NSEQ(@"rei.com", text.string);
  EXPECT_NSEQ(@[ @"rei.com" ], BoldSubstrings(text));
  EXPECT_EQ(0u, LinkSubstrings(text).count);
  EXPECT_NSEQ(text_color_, [text attribute:NSForegroundColorAttributeName
                                      atIndex:0
                               effectiveRange:nullptr]);
}

// Tests that headings, quotes, code blocks and rules are shown as plain text,
// including in quotes, that indentation is kept and that literal `\n` are shown
// as line breaks.
TEST_F(MarkdownFormatterTest, FlattensBlocks) {
  NSAttributedString* text =
      Format(@"## Heading\ntext\\n> quoted\n---\n```swift\nlet a = 1\n```\n"
             @"    indented\n> ```\n> code\n> ```\n* item\n  * nested");

  EXPECT_NSEQ(@"Heading\ntext\nquoted\nlet a = 1\n    indented\ncode\n"
              @"\t•\titem\n  • nested",
              text.string);
  EXPECT_EQ(0u, BoldSubstrings(text).count);
}

// Tests that only whole fence and rule lines are dropped, not text that
// starts like them, and that the blank lines they leave are collapsed or, at
// the start or end of the text, removed.
TEST_F(MarkdownFormatterTest, DropsOnlyFenceAndRuleLines) {
  EXPECT_NSEQ(@"ls lists\n\t•\titem\nbold text\n\nend",
              Format(@"```ls``` lists\n- item\n* * *\n**bold** text\n\n---\n\n"
                     @"end")
                  .string);
  EXPECT_NSEQ(@"Title\n\ntext", Format(@"Title\n===\n#\ntext").string);
  EXPECT_NSEQ(@"code", Format(@"```\ncode\n```").string);
}

// Tests that backslashes other than in literal `\n` are kept.
TEST_F(MarkdownFormatterTest, KeepsOtherBackslashes) {
  EXPECT_NSEQ(@"C:\\path and \\n", Format(@"C:\\path and \\\\n").string);
}

// Tests that plain text is unchanged, and that flattening flattened text
// doesn't change it.
TEST_F(MarkdownFormatterTest, KeepsFlattenedText) {
  NSString* plain = @"Which size do you want? I can also check stock.";
  EXPECT_NSEQ(plain, Format(plain).string);

  NSString* flattened =
      Format(@"## Title\n* **a**\n1. b\n> c\n```\nf\n```").string;
  EXPECT_NSEQ(flattened, Format(flattened).string);
}

}  // namespace
