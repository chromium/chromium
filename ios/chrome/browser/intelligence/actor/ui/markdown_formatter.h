// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_MARKDOWN_FORMATTER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_MARKDOWN_FORMATTER_H_

#import <UIKit/UIKit.h>

// How web (HTTP and HTTPS) links are shown. Other links are shown as plain
// text.
enum class MarkdownLinkStyle {
  // Bold, and can be tapped.
  kTappable,
  // Bold, in the normal text color, without a link. For text shown where links
  // can't be opened.
  kBoldTextOnly,
};

// Returns `markdown` as attributed text styled with the given parameters.
// Supports bold text, HTTP(S) links, and lists. Other Markdown syntax is
// removed, keeping its text. If `markdown` cannot be parsed, it is returned as
// is.
NSAttributedString* AttributedStringFromMarkdown(NSString* markdown,
                                                 UIFont* font,
                                                 UIColor* text_color,
                                                 MarkdownLinkStyle link_style);

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_MARKDOWN_FORMATTER_H_
