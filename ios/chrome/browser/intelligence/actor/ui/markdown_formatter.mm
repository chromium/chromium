// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/ui/markdown_formatter.h"

#import "base/check.h"
#import "net/base/apple/url_conversions.h"
#import "url/gurl.h"

namespace {

// Matches and captures the start of a list item (e.g., a number or `•`).
NSString* const kListItemMarkerPattern = @"^([0-9]+\\.|•)[ \\t]+";

// Space above each list item, except when it starts the text.
const CGFloat kListItemSpacing = 12;

// A regular expression `pattern` whose matches are to be replaced with the
// `replacement` template.
struct ReplaceRule {
  const char* pattern;
  const char* replacement;
};

// Rules that are applied sequentially to clean up line-level Markdown syntax so
// that the output is suitable for inline Markdown parsing.
constexpr ReplaceRule kPreParseRules[] = {
    // Replaces literal `\n` (not preceded by a backslash) with line breaks.
    {"(?<!\\\\)\\\\n", "\n"},
    // Removes quote markers and any indentation before them.
    {"^[ \\t]*(>[ \\t]?)+", ""},
    // Removes whole code block fence lines (e.g. ```swift).
    {"^[ \\t]*(```+|~~~+)[^`~\\n]*(\\n|$)", ""},
    // Removes whole divider or heading underline lines (e.g. --- or ===).
    {"^[ \\t]*([-*_=])([ \\t]*\\1){2,}[ \\t]*(\\n|$)", ""},
    // Removes heading markers (e.g. # or ##), keeping the heading text.
    {"^#{1,6}([ \\t]+|$)", ""},
    // Replaces bullets (`*`, `-` or `+`) with `•`, keeping their indentation.
    {"^([ \\t]*)[*+-](?=[ \\t])", "$1•"},
    // Collapses runs of blank lines into one.
    {"\\n{3,}", "\n\n"},
    // Removes blank lines at the start or end of the text.
    {"\\A\\n+|\\n+\\z", ""},
};

// Returns a regular expression for `pattern` in which `^` and `$` match at the
// start and end of each line (instead of the start and end of the whole text).
NSRegularExpression* LineRegex(NSString* pattern) {
  return [NSRegularExpression
      regularExpressionWithPattern:pattern
                           options:NSRegularExpressionAnchorsMatchLines
                             error:nil];
}

// Returns `markdown` with `kPreParseRules` applied.
NSString* PrepareForInlineParsing(NSString* markdown) {
  NSString* text = markdown;
  for (const ReplaceRule& rule : kPreParseRules) {
    text = [LineRegex(@(rule.pattern))
        stringByReplacingMatchesInString:text
                                 options:0
                                   range:NSMakeRange(0, text.length)
                            withTemplate:@(rule.replacement)];
  }
  return text;
}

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

// Applies `bold_font` to the valid HTTP(S) links of `parsed` in `text`, and
// keeps their URL as `NSLinkAttributeName` if `link_style` is `kTappable`.
// Other links, such as malformed or `javascript:` ones, are shown as plain
// text. `text` must have the same string as `parsed`.
void ApplyWebLinks(NSAttributedString* parsed,
                   UIFont* bold_font,
                   MarkdownLinkStyle link_style,
                   NSMutableAttributedString* text) {
  CHECK([text.string isEqualToString:parsed.string]);
  void (^apply_web_link)(NSURL*, NSRange, BOOL*) =
      ^(NSURL* link, NSRange range, BOOL* stop) {
        const GURL url = net::GURLWithNSURL(link);
        if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
          return;
        }
        [text addAttribute:NSFontAttributeName value:bold_font range:range];
        switch (link_style) {
          case MarkdownLinkStyle::kTappable:
            [text addAttribute:NSLinkAttributeName value:link range:range];
            break;
          case MarkdownLinkStyle::kBoldTextOnly:
            break;
        }
      };
  [parsed enumerateAttribute:NSLinkAttributeName
                     inRange:NSMakeRange(0, parsed.length)
                     options:0
                  usingBlock:apply_web_link];
}

// Returns the paragraph style of a list item whose number or bullet ends at
// `marker_width` and whose text, including wrapped lines, starts at
// `text_indent`.
NSParagraphStyle* ListItemStyle(CGFloat marker_width,
                                CGFloat text_indent,
                                CGFloat spacing_before) {
  NSMutableParagraphStyle* style = [[NSMutableParagraphStyle alloc] init];
  style.tabStops = @[
    [[NSTextTab alloc] initWithTextAlignment:NSTextAlignmentRight
                                    location:marker_width
                                     options:@{}],
    [[NSTextTab alloc] initWithTextAlignment:NSTextAlignmentNatural
                                    location:text_indent
                                     options:@{}],
  ];
  style.headIndent = text_indent;
  style.paragraphSpacingBefore = spacing_before;
  return style;
}

// Returns the width of the widest number or bullet of the list `items` in
// `text`. All items share this width as their marker column so that their text
// lines up.
CGFloat WidestMarkerWidth(NSAttributedString* text,
                          NSArray<NSTextCheckingResult*>* items) {
  CGFloat width = 0;
  for (NSTextCheckingResult* item in items) {
    NSAttributedString* marker =
        [text attributedSubstringFromRange:[item rangeAtIndex:1]];
    width = MAX(width, marker.size.width);
  }
  return width;
}

// Formats the list items of `text`, in `attributes`, using two columns:
// right-aligned numbers or bullets in the first column, and the rest of the
// item in the second column.
void FormatListItems(NSMutableAttributedString* text,
                     NSDictionary<NSAttributedStringKey, id>* attributes) {
  NSArray<NSTextCheckingResult*>* items = [LineRegex(kListItemMarkerPattern)
      matchesInString:text.string
              options:0
                range:NSMakeRange(0, text.length)];

  CGFloat marker_width = WidestMarkerWidth(text, items);
  CGFloat text_indent =
      marker_width + [@" " sizeWithAttributes:attributes].width;
  NSParagraphStyle* first_item_style =
      ListItemStyle(marker_width, text_indent, 0);
  NSParagraphStyle* item_style =
      ListItemStyle(marker_width, text_indent, kListItemSpacing);

  for (NSTextCheckingResult* item in items.reverseObjectEnumerator) {
    // The first tab ends the marker at the right-aligned stop, and the second
    // starts the text at `headIndent`, where wrapped lines start too.
    NSString* marker = [text.string substringWithRange:[item rangeAtIndex:1]];
    NSString* columns = [NSString stringWithFormat:@"\t%@\t", marker];
    [text replaceCharactersInRange:item.range withString:columns];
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
                                                 UIColor* text_color,
                                                 MarkdownLinkStyle link_style) {
  CHECK(markdown);
  NSDictionary<NSAttributedStringKey, id>* attributes = @{
    NSFontAttributeName : font,
    NSForegroundColorAttributeName : text_color,
  };
  NSAttributedString* parsed =
      ParseInlineMarkdown(PrepareForInlineParsing(markdown));
  if (!parsed) {
    return [[NSAttributedString alloc] initWithString:markdown
                                           attributes:attributes];
  }

  NSMutableAttributedString* text =
      [[NSMutableAttributedString alloc] initWithString:parsed.string
                                             attributes:attributes];
  UIFont* bold_font = BoldVariant(font);
  ApplyBold(parsed, bold_font, text);
  ApplyWebLinks(parsed, bold_font, link_style, text);
  FormatListItems(text, attributes);
  return text;
}
