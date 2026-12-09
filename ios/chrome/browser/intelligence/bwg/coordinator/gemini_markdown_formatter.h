// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_MARKDOWN_FORMATTER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_MARKDOWN_FORMATTER_H_

#import <UIKit/UIKit.h>

// Returns `markdown` as attributed text in `font` and `text_color`. Supports
// only bold text, HTTP(S) links and numbered list items, which are lines
// starting with `N. `. Other Markdown, such as italics, headings, bullet lists
// or other links, is shown without formatting. If `markdown` cannot be parsed,
// it is returned as is.
NSAttributedString* AttributedStringFromMarkdown(NSString* markdown,
                                                 UIFont* font,
                                                 UIColor* text_color);

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_MARKDOWN_FORMATTER_H_
