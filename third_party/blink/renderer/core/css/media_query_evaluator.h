/*
 * CSS Media Query Evaluator
 *
 * Copyright (C) 2006 Kimmo Kinnunen <kimmo.t.kinnunen@nokia.com>.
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
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE COMPUTER, INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_CSS_MEDIA_QUERY_EVALUATOR_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_CSS_MEDIA_QUERY_EVALUATOR_H_

#include "base/containers/span.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/css/kleene_value.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

class CSSValue;
class Document;
class LocalFrame;
class MediaQuery;
class ConditionalExpNode;
class MediaQueryFeatureExpNode;
enum class MediaQueryOperator;
class MediaQuerySet;
class MediaQuerySetResult;
class MediaValues;
struct MediaQueryResultFlags;
class StyleRuleCustomMedia;

using CustomMediaRulesMap =
    HeapHashMap<AtomicString, Member<StyleRuleCustomMedia>>;

// Class that evaluates css media queries as defined in
// CSS3 Module "Media Queries" (http://www.w3.org/TR/css3-mediaqueries/)
// Special constructors are needed, if simple media queries are to be
// evaluated without knowledge of the medium features. This can happen
// for example when parsing UA stylesheets, if evaluation is done
// right after parsing.
//
// the boolean parameter is used to approximate results of evaluation, if
// the device characteristics are not known. This can be used to prune the
// loading of stylesheets to only those which are probable to match.

class CORE_EXPORT MediaQueryEvaluator final
    : public GarbageCollected<MediaQueryEvaluator> {
 public:
  static void Init();

  MediaQueryEvaluator() = delete;

  // Creates evaluator to evaluate media types only. Evaluator returns true for
  // accepted_media_type and triggers a NOTREACHED returning false for any media
  // features. Should only be used for UA stylesheets.
  explicit MediaQueryEvaluator(const char* accepted_media_type);

  // Creates evaluator which evaluates full media queries.
  explicit MediaQueryEvaluator(LocalFrame*);

  // Create an evaluator for container queries and preload scanning.
  explicit MediaQueryEvaluator(const MediaValues*);

  MediaQueryEvaluator(const MediaQueryEvaluator&) = delete;
  MediaQueryEvaluator& operator=(const MediaQueryEvaluator&) = delete;

  ~MediaQueryEvaluator();

  const MediaValues& GetMediaValues() const { return *media_values_; }

  const Document* GetDocument() const;

  bool MediaTypeMatch(const String& media_type_to_match) const;

  // Evaluates a list of media queries.
  bool Eval(const MediaQuerySet&) const;
  // Custom media cycles must be filtered out before calling Eval;
  // `CustomMediaRulesMap` should not contain cycles.
  bool Eval(const MediaQuerySet&,
            MediaQueryResultFlags*,
            const CustomMediaRulesMap* = nullptr) const;

  // Evaluates media query.
  KleeneValue Eval(const MediaQuery&) const;
  KleeneValue Eval(const MediaQuery&, MediaQueryResultFlags*) const;
  // Custom media cycles must be filtered out before calling Eval;
  // `CustomMediaRulesMap` should not contain cycles.
  KleeneValue Eval(const MediaQuery&,
                   MediaQueryResultFlags*,
                   const CustomMediaRulesMap*) const;

  // https://drafts.csswg.org/mediaqueries-4/#evaluating
  KleeneValue Eval(const ConditionalExpNode&) const;
  // Custom media cycles must be filtered out before calling Eval;
  // `CustomMediaRulesMap` should not contain cycles.
  KleeneValue Eval(const ConditionalExpNode&,
                   MediaQueryResultFlags*,
                   const CustomMediaRulesMap* = nullptr) const;

  static KleeneValue EvalStyleRange(const CSSValue& reference_value,
                                    const CSSValue& query_value,
                                    MediaQueryOperator op,
                                    bool reverse_op);

  // Returns true if any of the media queries in the results lists changed its
  // evaluation.
  bool DidResultsChange(base::span<const MediaQuerySetResult> results,
                        MediaQueryResultFlags* flags = nullptr) const;
  bool DidResultsChange(
      const HeapHashMap<Member<const MediaQuerySet>, bool>& results) const;

  void Trace(Visitor*) const;

 private:
  KleeneValue EvalFeature(const MediaQueryFeatureExpNode&,
                          MediaQueryResultFlags*,
                          const CustomMediaRulesMap*) const;
  KleeneValue EvalStyleFeature(const MediaQueryFeatureExpNode&,
                               MediaQueryResultFlags*) const;
  // Evaluates a custom media query.
  // https://drafts.csswg.org/mediaqueries-5/#custom-mq
  KleeneValue EvalCustomMedia(const StyleRuleCustomMedia*,
                              MediaQueryResultFlags*,
                              const CustomMediaRulesMap*) const;

  const String MediaType() const;

  String media_type_;
  Member<const MediaValues> media_values_;
};

}  // namespace blink
#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_CSS_MEDIA_QUERY_EVALUATOR_H_
