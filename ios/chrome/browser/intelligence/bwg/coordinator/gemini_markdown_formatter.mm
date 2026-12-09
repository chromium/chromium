// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_markdown_formatter.h"

#import "base/check.h"
#import "net/base/apple/url_conversions.h"
#import "url/gurl.h"

namespace {

// Matches the number and spaces that start a numbered list item, capturing
// the number and its period.
NSString* const kListItemNumberPattern = @"^([0-9]+\\.)[ \\t]+";

// Space above each numbered list item, except when it starts the text.
const CGFloat kListItemSpacing = 12;

// Returns `markdown` parsed as inline Markdown preserving line breaks and list
// markers. Returns nil if it can't be parsed.
NSAttributedString* ParseInlineMarkdown(NSString* markdown) {
  NSAttributedStringMarkdownParsingOptions* options =
      [[NSAttributedStringMarkdownParsingOptions alloc] init];
  options.interpretedSyntax =
      NSAttributedStringMarkdownInterpretedSyntaxInlineOnlyPreservingWhitespace;
  return [[NSAttributedString alloc] initWithMarkdownString:markdown
                                                    options:options
                                                    baseURL:nil
                                                      error:nil];
}

// Returns the bold variant of `font`, or `font` if it has none.
UIFont* BoldVariant(UIFont* font) {
  UIFontDescriptor* descriptor = [font.fontDescriptor
      fontDescriptorWithSymbolicTraits:font.fontDescriptor.symbolicTraits |
                                       UIFontDescriptorTraitBold];
  return descriptor ? [UIFont fontWithDescriptor:descriptor size:font.pointSize]
                    : font;
}

// Applies `bold_font` to the runs of `text` that `parsed` marks as strongly
// emphasized (`**` or `__`), including bold italics. `text` must have the same
// string as `parsed`.
void ApplyBold(NSAttributedString* parsed,
               UIFont* bold_font,
               NSMutableAttributedString* text) {
  CHECK([text.string isEqualToString:parsed.string]);
  void (^apply_bold)(NSNumber*, NSRange, BOOL*) =
      ^(NSNumber* intent, NSRange range, BOOL* stop) {
        if (!(intent.unsignedIntegerValue &
              NSInlinePresentationIntentStronglyEmphasized)) {
          return;
        }
        [text addAttribute:NSFontAttributeName value:bold_font range:range];
      };
  [parsed enumerateAttribute:NSInlinePresentationIntentAttributeName
                     inRange:NSMakeRange(0, parsed.length)
                     options:0
                  usingBlock:apply_bold];
}

// Applies the valid HTTP(S) links of `parsed` to `text`, in `bold_font`. Other
// links, such as malformed or `javascript:` ones, are shown as plain text.
// `text` must have the same string as `parsed`.
void ApplyWebLinks(NSAttributedString* parsed,
                   UIFont* bold_font,
                   NSMutableAttributedString* text) {
  CHECK([text.string isEqualToString:parsed.string]);
  void (^apply_web_link)(NSURL*, NSRange, BOOL*) =
      ^(NSURL* link, NSRange range, BOOL* stop) {
        const GURL url = net::GURLWithNSURL(link);
        if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
          return;
        }
        [text addAttributes:@{
          NSLinkAttributeName : link,
          NSFontAttributeName : bold_font,
        }
                      range:range];
      };
  [parsed enumerateAttribute:NSLinkAttributeName
                     inRange:NSMakeRange(0, parsed.length)
                     options:0
                  usingBlock:apply_web_link];
}

// Returns the paragraph style of a numbered list item whose number ends at
// `number_width` and whose text, including wrapped lines, starts at
// `text_indent`.
NSParagraphStyle* ListItemStyle(CGFloat number_width,
                                CGFloat text_indent,
                                CGFloat spacing_before) {
  NSMutableParagraphStyle* style = [[NSMutableParagraphStyle alloc] init];
  style.tabStops = @[
    [[NSTextTab alloc] initWithTextAlignment:NSTextAlignmentRight
                                    location:number_width
                                     options:@{}],
    [[NSTextTab alloc] initWithTextAlignment:NSTextAlignmentNatural
                                    location:text_indent
                                     options:@{}],
  ];
  style.headIndent = text_indent;
  style.paragraphSpacingBefore = spacing_before;
  return style;
}

// Returns the width of the widest number of the list `items` in `text`. All
// items share this width as their number column so that their text lines up.
CGFloat WidestNumberWidth(NSAttributedString* text,
                          NSArray<NSTextCheckingResult*>* items) {
  CGFloat width = 0;
  for (NSTextCheckingResult* item in items) {
    NSAttributedString* number =
        [text attributedSubstringFromRange:[item rangeAtIndex:1]];
    width = MAX(width, number.size.width);
  }
  return width;
}

// Formats the numbered list items of `text`, in `attributes`, using two
// columns: right-aligned numbers in the first column, and the rest of the
// item in the second column.
void FormatNumberedList(NSMutableAttributedString* text,
                        NSDictionary<NSAttributedStringKey, id>* attributes) {
  NSRegularExpression* item_number = [NSRegularExpression
      regularExpressionWithPattern:kListItemNumberPattern
                           options:NSRegularExpressionAnchorsMatchLines
                             error:nil];
  NSArray<NSTextCheckingResult*>* items =
      [item_number matchesInString:text.string
                           options:0
                             range:NSMakeRange(0, text.length)];

  CGFloat number_width = WidestNumberWidth(text, items);
  CGFloat text_indent =
      number_width + [@" " sizeWithAttributes:attributes].width;
  NSParagraphStyle* first_item_style =
      ListItemStyle(number_width, text_indent, 0);
  NSParagraphStyle* item_style =
      ListItemStyle(number_width, text_indent, kListItemSpacing);

  for (NSTextCheckingResult* item in items.reverseObjectEnumerator) {
    // The first tab ends the number at the right-aligned stop, and the second
    // starts the text at `headIndent`, where wrapped lines start too.
    NSString* number = [text.string substringWithRange:[item rangeAtIndex:1]];
    NSString* marker = [NSString stringWithFormat:@"\t%@\t", number];
    [text replaceCharactersInRange:item.range withString:marker];
    NSRange paragraph = [text.string
        paragraphRangeForRange:NSMakeRange(item.range.location, 0)];
    NSParagraphStyle* style =
        item.range.location > 0 ? item_style : first_item_style;
    [text addAttribute:NSParagraphStyleAttributeName
                 value:style
                 range:paragraph];
  }
}

}  // namespace

NSAttributedString* AttributedStringFromMarkdown(NSString* markdown,
                                                 UIFont* font,
                                                 UIColor* text_color) {
  CHECK(markdown);
  NSDictionary<NSAttributedStringKey, id>* attributes = @{
    NSFontAttributeName : font,
    NSForegroundColorAttributeName : text_color,
  };
  NSAttributedString* parsed = ParseInlineMarkdown(markdown);
  if (!parsed) {
    return [[NSAttributedString alloc] initWithString:markdown
                                           attributes:attributes];
  }

  NSMutableAttributedString* text =
      [[NSMutableAttributedString alloc] initWithString:parsed.string
                                             attributes:attributes];
  UIFont* bold_font = BoldVariant(font);
  ApplyBold(parsed, bold_font, text);
  ApplyWebLinks(parsed, bold_font, text);
  FormatNumberedList(text, attributes);
  return text;
}
