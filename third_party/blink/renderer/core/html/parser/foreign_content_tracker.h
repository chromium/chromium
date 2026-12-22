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

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PARSER_FOREIGN_CONTENT_TRACKER_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PARSER_FOREIGN_CONTENT_TRACKER_H_

#include <cstdint>
#include <optional>

#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

class HTMLToken;

// Lightweight stack of open <svg>/<math> elements for scanners that run
// HTMLTokenizer without an HTMLTreeBuilder (e.g. HTMLPreloadScanner and
// HTMLMetaCharsetParser).
// https://html.spec.whatwg.org/multipage/parsing.html#parsing-main-inforeign
class ForeignContentTracker {
 public:
  enum class Type : uint8_t { kSvg, kMath };

  // Updates the stack for a start or end tag token.
  void ProcessToken(const HTMLToken& token, bool check_breakout = true);

  bool IsInForeignContent() const { return !stack_.empty(); }
  std::optional<Type> CurrentType() const {
    return stack_.empty() ? std::nullopt : std::make_optional(stack_.back());
  }

 private:
  Vector<Type, 4> stack_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PARSER_FOREIGN_CONTENT_TRACKER_H_
