/*
 * Copyright (C) 2008 Apple Inc. All Rights Reserved.
 * Copyright (C) 2009 Torch Mobile, Inc. http://www.torchmobile.com/
 * Copyright (C) 2010 Google Inc. All Rights Reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/html/parser/foreign_content_tracker.h"

#include <optional>

#include "base/check.h"
#include "base/containers/span.h"
#include "third_party/blink/renderer/core/html/parser/html_token.h"
#include "third_party/blink/renderer/core/html/parser/html_tree_builder.h"
#include "third_party/blink/renderer/core/html_element_lookup_trie.h"
#include "third_party/blink/renderer/core/mathml_names.h"
#include "third_party/blink/renderer/core/svg_names.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"

namespace blink {

void ForeignContentTracker::ProcessToken(const HTMLToken& token,
                                         bool check_breakout) {
  const bool is_end_tag = token.GetType() == HTMLToken::kEndTag;
  CHECK(is_end_tag || token.GetType() == HTMLToken::kStartTag);

  if (token.GetName().IsEmpty()) {
    return;
  }

  const StringView name(base::span(token.GetName()));
  std::optional<Type> foreign_type;
  if (name == svg_names::kSVGTag.LocalName()) {
    foreign_type = Type::kSvg;
  } else if (name == mathml_names::kMathTag.LocalName()) {
    foreign_type = Type::kMath;
  }

  if (foreign_type) {
    if (!is_end_tag) {
      if (!token.SelfClosing()) {
        stack_.push_back(*foreign_type);
      }
    } else if (!stack_.empty()) {
      stack_.pop_back();
    }
    return;
  }

  if (!is_end_tag && check_breakout && !stack_.empty() &&
      HTMLTreeBuilder::IsForeignContentBreakoutStartTag(
          LookupHtmlTag(token.GetName()), token)) {
    stack_.clear();
  }
}

}  // namespace blink
