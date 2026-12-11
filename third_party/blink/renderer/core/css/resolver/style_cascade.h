// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_CSS_RESOLVER_STYLE_CASCADE_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_CSS_RESOLVER_STYLE_CASCADE_H_

#include <utility>

#include "third_party/blink/renderer/core/animation/interpolation.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/css/css_property_name.h"
#include "third_party/blink/renderer/core/css/css_property_value.h"
#include "third_party/blink/renderer/core/css/if_condition.h"
#include "third_party/blink/renderer/core/css/kleene_value.h"
#include "third_party/blink/renderer/core/css/parser/css_parser_token.h"
#include "third_party/blink/renderer/core/css/parser/css_tokenizer.h"
#include "third_party/blink/renderer/core/css/properties/css_bitset.h"
#include "third_party/blink/renderer/core/css/properties/css_property.h"
#include "third_party/blink/renderer/core/css/resolver/cascade_filter.h"
#include "third_party/blink/renderer/core/css/resolver/cascade_interpolations.h"
#include "third_party/blink/renderer/core/css/resolver/cascade_map.h"
#include "third_party/blink/renderer/core/css/resolver/cascade_origin.h"
#include "third_party/blink/renderer/core/css/resolver/cascade_priority.h"
#include "third_party/blink/renderer/core/css/resolver/match_result.h"
#include "third_party/blink/renderer/core/frame/web_feature_forward.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/text/text_encoding.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

class CascadeInterpolations;
class CascadeResolver;
class CSSPrivateBindings;
class CSSMathFunctionValue;
class CSSParserContext;
class CSSParserTokenStream;
class CSSProperty;
class CSSUnparsedDeclarationValue;
class CSSValue;
class CSSVariableData;
class CustomProperty;
class MatchResult;
class MediaQueryFeatureExpNode;
class StyleResolverState;
class StyleRuleFunction;
class StyleRuleGroup;

namespace cssvalue {

class CSSPendingSubstitutionValue;
class CSSFlipRevertValue;

}  // namespace cssvalue

// StyleCascade collects declarations provided by CSS rules and animations,
// and figures out which declarations should be skipped, and which should be
// applied (and in which order).
//
// Usage:
//
//   StyleCascade cascade(state);
//   cascade.MutableMatchResult().AddMatchedProperties(...matched rule...);
//   cascade.MutableMatchResult().AddMatchedProperties(...another rule...);
//   cascade.AddInterpolation(...); // Optional
//   cascade.Apply();
//
// [1] https://drafts.csswg.org/css-cascade/#cascade
class CORE_EXPORT StyleCascade {
  STACK_ALLOCATED();

  using CSSPendingSubstitutionValue = cssvalue::CSSPendingSubstitutionValue;
  using CSSFlipRevertValue = cssvalue::CSSFlipRevertValue;
  struct FunctionContext;

 public:
  StyleCascade(StyleResolverState& state) : state_(state) {}
  StyleCascade(const StyleCascade&) = delete;
  StyleCascade& operator=(const StyleCascade&) = delete;

  const MatchResult& GetMatchResult() { return match_result_; }

  // Access the MatchResult in order to add declarations to it.
  // The modifications made will be taken into account during Apply().
  //
  // It is invalid to modify the MatchResult after Apply has been called
  // (unless Reset is called first).
  //
  // TODO(andruud): ElementRuleCollector could emit MatchedProperties
  // directly to the cascade.
  MatchResult& MutableMatchResult();

  // Add ActiveInterpolationsMap to the cascade. The interpolations present
  // in the map will be taken into account during the next call to Apply.
  //
  // It is valid to add interpolations to the StyleCascade even after Apply
  // has been called.
  //
  // Note that it's assumed that the incoming ActiveInterpolationsMap outlives
  // the StyleCascade object.
  void AddInterpolations(const ActiveInterpolationsMap*, CascadeOrigin);

  // Applies the current CSS declarations and animations to the
  // StyleResolverState.
  //
  // It is valid to call Apply multiple times (up to 15), and each call may
  // provide a different filter.
  void Apply(CascadeFilter = CascadeFilter());

  // Rebuild the cascade map to include precomputed :hover style, and apply the
  // cascaded values for the set of supported precomputed properties on top of
  // the actual style.
  void ApplyPrecomputedHover();

  // Returns a CSSBitset containing the !important declarations (collecting
  // declarations if needed). If there are no !important declarations,
  // returns nullptr. Can only be called once (or will DCHECK), as the bitset
  // is allocated when building the cascade and releases ownership on this call.
  //
  // Note that this function does not return any set bits for -internal-visited-
  // properties. Instead, !important -internal-visited-* declarations cause
  // the corresponding unvisited properties to be set in the return value.
  std::unique_ptr<CSSBitset> ReleaseImportantSet();

  bool InlineStyleLost() const { return map_.InlineStyleLost(); }
  bool PresentationAttributeStyleLost() const {
    return map_.PresentationAttributeStyleLost();
  }

  // Resets the cascade to its initial state. Note that this does not undo
  // any changes already applied to the StyleResolverState/ComputedStyle.
  void Reset();

  // Applying interpolations may involve resolving values, since we may be
  // applying a keyframe from e.g. "color: var(--x)" to "color: var(--y)".
  // Hence that code needs an entry point to the resolving process.
  //
  // This function handles IACVT [1] as follows:
  //
  //  - If a cycle was detected, returns nullptr.
  //  - If IACVT for other reasons, returns a 'CSSUnsetValue'.
  //
  // The TreeScope is the tree scope where the declaration holding the specified
  // CSSValue came from. This is typically the tree scope where the @keyframes
  // rule is defined.
  //
  // TODO(crbug.com/985023): This function has an associated const
  // violation, which isn't great. (This vilation was not introduced with
  // StyleCascade, however).
  //
  // See documentation the other Resolve* functions for what resolve means.
  //
  // [1] https://drafts.csswg.org/css-variables/#invalid-at-computed-value-time
  const CSSValue* Resolve(const CSSPropertyName&,
                          const CSSValue&,
                          const TreeScope*,
                          const MixinParameterBindings*,
                          CascadeOrigin,
                          CascadeResolver&);

  // Returns the cascaded values [1].
  //
  // This is intended for use by the Inspector Agent.
  //
  // Calling this requires a call to Apply to have taken place first. This is
  // because some of the cascaded values depend on computed value of other
  // properties (see ApplyCascadeAffecting).
  //
  // Note that this function currently returns cascaded values from
  // CascadeOrigin::kUserAgent, kUser and kAuthor only.
  //
  // [1] https://drafts.csswg.org/css-cascade/#cascaded
  HeapHashMap<CSSPropertyName, Member<const CSSValue>> GetCascadedValues()
      const;

  // Resolves a single CSSValue in the context of some StyleResolverState.
  //
  // This is intended for use by the Inspector Agent.
  //
  // The function is primarily useful for eliminating var()/env() references.
  // It will also handle other kinds of resolution (e.g. eliminate 'revert'),
  // but note that the specified declaration will appear alone and uncontested
  // in a temporary StyleCascade, so e.g. 'revert' always becomes 'unset',
  // as there is nothing else to revert to.
  static const CSSValue* Resolve(StyleResolverState&,
                                 const CSSPropertyName&,
                                 const CSSValue&,
                                 const TreeScope*,
                                 const MixinParameterBindings*);

  // Resolve arbitrary substitution functions `var()`, `attr()`, `if()`, etc.
  // within `value` in the context of the `element`.
  static const CSSUnparsedDeclarationValue* ResolveSubstitutions(
      StyleResolverState&,
      const CSSUnparsedDeclarationValue& value,
      const TreeScope*,
      const MixinParameterBindings*);

  // Interpret CSSUnparsedDeclarationValue value against a numeric literal
  // syntax. Used to resolve values in the range syntax of style queries.
  static const CSSValue* CoerceIntoNumericValue(
      StyleResolverState&,
      const CSSUnparsedDeclarationValue&,
      const TreeScope*,
      const CSSParserContext&);

  void SetApplyPrecomputeHoverRules(bool apply_precompute_hover_rules) {
    apply_precompute_hover_rules_ = apply_precompute_hover_rules;
  }

 private:
  friend class TestCascade;

  // Before we can Apply the cascade, we must find the strongest declaration
  // (see CascadePriority) for each property, and resolve dependencies
  // between them. This requires collecting all declarations from regular rules
  // (`match_result_`) as well as effect values [1] from animations/transitions
  // (`interpolations_`) into a CascadeMap.
  //
  // We only perform this collection if needed, i.e. if `match_result_`
  // or `interpolations_` has been mutated since the last call to
  // CollectDeclarationsIfNeeded().
  //
  // [1] https://drafts.csswg.org/web-animations-1/#effect-value
  void CollectDeclarationsIfNeeded();
  void CollectFromMatchResult();
  void CollectFromInterpolations();
  void AddExplicitDefaults();

  // Clears the CascadeMap and other state, and collects declarations
  // from MatchResult/interpolations again. See ApplyCascadeAffecting()
  // for why we would need to do this.
  void ResetAndCollectAgain();

  // Some properties are "cascade affecting", in the sense that their computed
  // value (determined during the "apply" step) affects cascade behavior
  // (the entry into the CascadeMap; the "collect" step).
  // For example, css-logical properties change their cascade behavior depending
  // on the computed value of direction/writing-mode.
  void ApplyCascadeAffecting(CascadeResolver&);

  // Some properties affect scrollbars which in turn affect viewport units.
  void ApplyViewportUnitAffecting(CascadeResolver&);

  // Applies kHighPropertyPriority properties.
  //
  // In theory, it would be possible for each property/value that contains
  // em/ch/etc to dynamically apply font-size (and related properties), but
  // in practice, it is very inconvenient to detect these dependencies. Hence,
  // we apply font-affecting properties (among others) before all the others.
  void ApplyHighPriority(CascadeResolver&);

  // Some legacy properties are "overlapping", in that they share parts of
  // a computed value with other properties.
  //
  // * -webkit-border-image (longhand) overlaps with border-image (shorthand).
  // * -webkit-perspective-origin-x/y overlaps with perspective-origin.
  // * -webkit-transform-origin-x/y/z overlaps with transform-origin.
  //
  // This overlap breaks the general rule that properties can be applied in
  // any order (they need to be applied in the order they are declared).
  //
  // This function applies the "widest" of those overlapping properties
  // (that is, properties which represent an entire computed-value),
  // and conditionally marks narrow ones with a lower priority as already done,
  // so that later apply steps do not apply them (ie., effectively causes them
  // to be skipped).
  void ApplyWideOverlapping(CascadeResolver&);

  void ApplyMatchResult(CascadeResolver&);
  void ApplyInterpolations(CascadeResolver&);
  void ApplyInterpolationMap(const ActiveInterpolationsMap&,
                             CascadeOrigin,
                             size_t index,
                             CascadeResolver&);
  void ApplyInterpolation(const CSSProperty&,
                          CascadePriority,
                          const ActiveInterpolations&,
                          CascadeResolver&);

  // Looks up a value with random access, and applies it.
  void LookupAndApply(const CSSPropertyName&, CascadeResolver&);
  void LookupAndApply(const CSSProperty&, CascadeResolver&);
  void LookupAndApplyValue(const CSSProperty&,
                           CascadePriority*,
                           CascadeResolver&);
  void LookupAndApplyDeclaration(const CSSProperty&,
                                 CascadePriority*,
                                 CascadeResolver&);
  void LookupAndApplyInterpolation(const CSSProperty&,
                                   CascadePriority*,
                                   CascadeResolver&);

  // Whether or not we are calculating the style for the root element.
  // We need to know this to detect cycles with 'rem' units.
  // https://drafts.css-houdini.org/css-properties-values-api-1/#dependency-cycles
  bool IsRootElement() const;

  // The TokenSequence class acts as a builder for CSSVariableData.
  //
  // However, actually building a CSSVariableData is optional; you can also
  // get the constructed string (the “equivalent token sequence”) directly,
  // which is useful when resolving a CSSVariableData which won't ultimately
  // end up in a regular CSSValue (i.e. CSSUnparsedDeclarationValue
  // or CSSPendingSubstitutionValue).
  class TokenSequence {
    STACK_ALLOCATED();

   public:
    TokenSequence() = default;
    // Initialize a TokenSequence from a CSSVariableData, preparing the
    // TokenSequence for var() resolution.
    //
    // This copies everything except the string.
    explicit TokenSequence(const CSSVariableData*);

    bool IsAnimationTainted() const { return is_animation_tainted_; }
    String OriginalText() { return original_text_.ToString(); }

    bool Append(StringView str,
                bool is_attr_tainted,
                bool is_animation_tainted,
                wtf_size_t byte_limit = std::numeric_limits<wtf_size_t>::max());
    bool Append(CSSVariableData* data,
                bool is_attr_tainted,
                wtf_size_t byte_limit = std::numeric_limits<wtf_size_t>::max());
    bool Append(const CSSValue* data,
                bool is_attr_tainted,
                wtf_size_t byte_limit = std::numeric_limits<wtf_size_t>::max());
    void Append(const CSSParserToken&, bool is_attr_tainted, StringView string);
    bool Append(TokenSequence& sequence,
                bool is_attr_tainted,
                wtf_size_t byte_limit = std::numeric_limits<wtf_size_t>::max());

    // NOTE: Strips trailing whitespace.
    bool AppendFallback(const TokenSequence&,
                        bool is_attr_tainted,
                        wtf_size_t byte_limit);

    const Vector<std::pair<wtf_size_t, wtf_size_t>>* GetAttrTaintedRanges()
        const {
      return &attr_taint_ranges_;
    }

    CSSVariableData* BuildVariableData();

   private:
    // We don't really care about the tokens; however, we need
    // we need a certain amount of token history to paste things correctly
    // together (see NeedsInsertedComment()), so we keep track of the
    // last token. The default kEOFToken means “no token”,
    // i.e., the sequence is empty.
    //
    // Note that we can't check Value() of this token, since it may point
    // to a tokenizer that no longer exists (we've cleared it by calling
    // token.CopyWithoutValue()). But we only ever care about
    // its GetType() and Delimiter(), both of which live in the token.
    CSSParserToken last_token_{kEOFToken};

    // When appending fallback values, we strip trailing whitespace
    // and comments, so just using last_token_ would be wrong.
    // We keep the last non-whitespace, non-comment token for that purpose.
    CSSParserToken last_non_whitespace_token_{kEOFToken};

    // The full text of the value we are constructing. We try to maintain
    // the strings exactly as specified through variable substitution,
    // including whitespace, unnormalized numbers and so on.
    StringBuilder original_text_;

    // https://drafts.csswg.org/css-variables/#animation-tainted
    bool is_animation_tainted_ = false;
    // https://drafts.css-houdini.org/css-properties-values-api-1/#dependency-cycles
    // Note that kHasReferences should not be used here, even though we have
    // space for it.
    VariableDataFeatures features_
        : kVariableDataFeatureBits =
              static_cast<VariableDataFeatures>(VariableDataFeature::kNone);
    // Attr tainted intervals [start, end).
    Vector<std::pair<wtf_size_t, wtf_size_t>> attr_taint_ranges_;
  };

  // Resolving Values
  //
  // *Resolving* a value, means looking at the dependencies for a given
  // CSSValue, and ensuring that these dependencies are satisfied. The result
  // of a Resolve call is either the same CSSValue (e.g. if there were no
  // dependencies), or a new CSSValue with the dependencies resolved.
  //
  // For example, consider the following properties:
  //
  //  --x: 10px;
  //  --y: var(--x);
  //  width: var(--y);
  //
  // Here, to resolve 'width', the computed value of --y must be known. In
  // other words, we must first Apply '--y'. Hence, resolving 'width' will
  // Apply '--y' as a side-effect. (This process would then continue to '--x').
  //
  // The TreeScope provided to a Resolve* function is the TreeScope
  // of the declaration holding the value being processed. For a given "tree"
  // of Resolve* calls, the TreeScope may vary. For example, ResolveRevertLayer
  // resolves its reverted-to value using the TreeScope of the declaration
  // holding that value.

  const CSSValue* Resolve(const CSSProperty&,
                          const CSSValue&,
                          const TreeScope*,
                          const MixinParameterBindings*,
                          CascadePriority,
                          CascadeOrigin&,
                          CascadeResolver&);

  // Convert the chain of mixin parameter bindings (if any) to a chain of
  // @function contexts, as mixin parameter substitution is (tentatively)
  // spec-ed in terms of CSS functions. We do this recursively (using
  // binding_index to find out how far down the chain we are), because
  // FunctionContext is stack-only.
  //
  // TODO(sesse): See if we can cache this somehow, especially if none of
  // the parameters depend on the ComputedStyle of the element.
  const CSSValue* MakeFunctionContextFromMixinAndResolveSubstitutions(
      const CSSProperty& property,
      const CSSValue& value,
      const TreeScope* tree_scope,
      const HeapVector<Member<const MixinParameterBindings>, 4>& binding_chain,
      unsigned binding_index,
      FunctionContext* function_context,
      CascadeResolver& resolver);

  CSSVariableData* LookupAndApplyMixinParameter(const AtomicString&,
                                                CascadeResolver&);

  const CSSValue* ResolveSubstitutions(const CSSProperty&,
                                       const CSSValue&,
                                       const TreeScope*,
                                       const MixinParameterBindings*,
                                       CascadeResolver&);
  const CSSValue* ResolveCustomProperty(const CSSProperty&,
                                        const CSSUnparsedDeclarationValue&,
                                        const TreeScope*,
                                        FunctionContext*,
                                        CascadeResolver&);
  const CSSValue* ResolveVariableReference(const CSSProperty&,
                                           const CSSUnparsedDeclarationValue&,
                                           const TreeScope*,
                                           FunctionContext*,
                                           CascadeResolver&);
  const CSSValue* ResolvePendingSubstitution(const CSSProperty&,
                                             const CSSPendingSubstitutionValue&,
                                             const TreeScope*,
                                             FunctionContext*,
                                             CascadeResolver&);
  const CSSValue* ResolveRevert(const CSSProperty&,
                                const CSSValue&,
                                const TreeScope*,
                                CascadePriority,
                                CascadeOrigin&,
                                CascadeResolver&);
  const CSSValue* ResolveRevertLayer(const CSSProperty&,
                                     const TreeScope*,
                                     CascadePriority,
                                     CascadeOrigin&,
                                     CascadeResolver&);
  const CSSValue* ResolveRevertRule(const CSSProperty&,
                                    const TreeScope*,
                                    CascadePriority,
                                    CascadeOrigin&,
                                    CascadeResolver&);
  const CSSValue* ResolveRevertTo(const CascadePriority*,
                                  const CSSProperty&,
                                  CascadePriority,
                                  CascadeOrigin&,
                                  CascadeResolver&);
  const CSSValue* ResolveFlipRevert(const CSSProperty&,
                                    const CSSFlipRevertValue&,
                                    const TreeScope*,
                                    CascadePriority,
                                    CascadeOrigin&,
                                    CascadeResolver&);
  const CSSValue* ResolveMathFunction(const CSSProperty&,
                                      const CSSMathFunctionValue&,
                                      const TreeScope*);

  CSSVariableData* ResolveVariableData(CSSVariableData*,
                                       const TreeScope*,
                                       const CSSParserContext&,
                                       FunctionContext*,
                                       CascadeResolver&);

  // Certain parts of CSS function evaluation may need some local context
  // supplied by the caller. Given the current scoping strategy, the only
  // relevant context is the arguments given to the function in current scope,
  // as well as locals within that function. (If we are not currently
  // evaluating a function, this will be nullptr.) If we get to the point of
  // supporting more dynamic scope, there may be a call stack or similar here.
  //
  // Arguments and Locals
  // ====================
  //
  // Generally, when a var() is encountered, it must be substituted by some
  // value that does not itself contain any substitution functions (e.g. another
  // var()). For a var() that is evaluated in the context of a function, we try
  // the following things, in order:
  //
  //  1. If there is a matching local variable, substitute its value.
  //  2. Otherwise, if there is a matching argument, substitute its value.
  //  3. Otherwise, if there is a matching custom property, substitute its
  //     computed value.
  //  4. Otherwise, if there is a fallback, resolve any substitution functions
  //     in the fallback value, and substitute that result.
  //  5. Otherwise, it's invalid at computed-value time.
  struct FunctionContext {
    STACK_ALLOCATED();

   public:
    StyleRuleFunction* function = nullptr;

    // The TreeScope owning the corresponding function rule.
    const TreeScope* tree_scope = nullptr;

    // The values within `arguments` and `locals` are the values used
    // to substitute var() functions that refer to arguments and local
    // variables (respectively).
    //
    // These maps never contain any unresolved substitution functions.
    // Arguments are resolved eagerly at the call site, and locals are resolved
    // through the process described in "Application of Local Variables"
    // near `ApplyLocalVariables` in this file.
    const HeapHashMap<String, Member<CSSVariableData>>& arguments;
    HeapHashMap<String, Member<CSSVariableData>> locals;

    // Contains the *specified* locals, with any var() (etc) intact.
    // This is needed by the process that populates the `locals` map,
    // see "Application of Local Variables".
    const HeapHashMap<String, Member<CSSVariableData>>& unresolved_locals;
    // Despite local variables always being untyped in the API,
    // FunctionContext (and the related evaluation code) supports
    // typed locals. This is for the benefit of resolving defaulted arguments,
    // which basically behave like typed locals in their own stack frame.
    //
    // When resolving some local (an entry in `unresolved_locals`),
    // the corresponding type in this map (if any) will be applied.
    const HashMap<String, const CSSSyntaxDefinition*>& local_types;

    // Parent stack frame (for dynamic scoping).
    FunctionContext* parent = nullptr;

    // Mixin frames read inherited parameter properties on demand.
    const MixinParameterBindings* mixin_parameters = nullptr;
    const String* initializing_parameter = nullptr;

    // CSS random() might differ between custom functions invocations, we
    // use this counter to keep track of different invocations.
    wtf_size_t invocation_count = 0;

    // Set if any typed evaluation in this frame resolved attr()-tainted data,
    // even if the type then rejected it.
    bool is_attr_tainted = false;
  };

  // The Resolve*Into functions either resolve dependencies, append to the
  // TokenSequence accordingly, and return true; or it returns false when
  // the TokenSequence is "invalid at computed-value time" [1]. This happens
  // when there was a reference to an invalid/missing custom property, or when a
  // cycle was detected.
  //
  // [1] https://drafts.csswg.org/css-variables/#invalid-at-computed-value-time

  bool ResolveTokensInto(CSSParserTokenStream&,
                         const TreeScope*,
                         CascadeResolver&,
                         const CSSParserContext&,
                         FunctionContext*,
                         CSSParserTokenType stop_type,
                         TokenSequence&);
  bool ResolveVarInto(CSSParserTokenStream&,
                      const TreeScope*,
                      CascadeResolver&,
                      const CSSParserContext&,
                      FunctionContext*,
                      TokenSequence&);
  bool ResolveInheritInto(CSSParserTokenStream&,
                          const TreeScope*,
                          CascadeResolver&,
                          const CSSParserContext&,
                          FunctionContext*,
                          TokenSequence&);
  bool ResolveEnvInto(CSSParserTokenStream&,
                      const TreeScope*,
                      CascadeResolver&,
                      const CSSParserContext&,
                      TokenSequence&);
  bool ResolveAttrInto(CSSParserTokenStream&,
                       const TreeScope*,
                       CascadeResolver&,
                       const CSSParserContext&,
                       FunctionContext*,
                       TokenSequence&);
  bool ResolveAutoBaseInto(CSSParserTokenStream&,
                           const TreeScope*,
                           CascadeResolver&,
                           const CSSParserContext&,
                           TokenSequence&);
  bool ResolveIfInto(CSSParserTokenStream&,
                     const TreeScope*,
                     CascadeResolver&,
                     const CSSParserContext&,
                     FunctionContext*,
                     TokenSequence&);
  bool ResolveIdentInto(CSSParserTokenStream&,
                        const TreeScope*,
                        CascadeResolver&,
                        const CSSParserContext&,
                        FunctionContext*,
                        TokenSequence&);
  bool ResolveRandomItemInto(CSSParserTokenStream&,
                             const TreeScope*,
                             CascadeResolver&,
                             const CSSParserContext&,
                             FunctionContext*,
                             TokenSequence&);

  // Returns whatever var(`property_name`) would return (and triggers the same
  // side-effects). Useful for evaluating the left hand side of e.g.
  // if(style(--x:foo)), where we don't actually have a function token
  // representing the the var().
  CSSVariableData* ResolveLikeVar(const AtomicString& property_name,
                                  CascadeResolver&,
                                  const CSSParserContext&,
                                  FunctionContext*);

  bool EvalIfCondition(CSSParserTokenStream&,
                       const TreeScope*,
                       CascadeResolver&,
                       const CSSParserContext&,
                       FunctionContext*,
                       bool& is_attr_tainted);
  KleeneValue EvalIfStyleFeature(const MediaQueryFeatureExpNode&,
                                 const TreeScope*,
                                 CascadeResolver&,
                                 const CSSParserContext& context,
                                 FunctionContext*,
                                 bool& is_attr_tainted);

  CSSVariableData* GetInitialVariableData(const CustomProperty&);
  CSSVariableData* GetInheritedVariableData(const CustomProperty&);
  // For a given variable name (which may either be a local variable or a custom
  // property), get the value corresponding to the specified CSS-wide keyword.
  // For example, passing a parameter name of '--x' and keyword_value
  // of 'inherit' results in the inherited value of '--x'.
  // Returns nullptr for cascade-dependent keywords (revert/revert-layer).
  CSSVariableData* GetKeywordVariableData(const AtomicString& name,
                                          const CSSValue& keyword_value,
                                          CascadeResolver&,
                                          const CSSParserContext&,
                                          FunctionContext*);

  const CSSValue* CoerceIntoNumericValueInternal(
      const CSSUnparsedDeclarationValue&,
      const TreeScope*,
      CascadeResolver&,
      const CSSParserContext&,
      FunctionContext*,
      CSSParserLocalContext&,
      bool& is_attr_tainted);

  // NOTE: The FunctionContext object must be the _caller's_ function context,
  // not the one the function itself sets up. This is because it is used to
  // resolve arguments given to this function. See comment within the
  // definition.
  bool ResolveFunctionInto(StringView function_name,
                           const TreeScope*,
                           CSSParserTokenStream& stream,
                           CascadeResolver& resolver,
                           const CSSParserContext& context,
                           FunctionContext* function_context,
                           TokenSequence& out);

  // Resolve a single function parameter (e.g., resolving var() in the right
  // context, doing type checking, etc.) to get its canonical value on function
  // entry. Normally inserts the result into function_arguments, but if
  // default_value was used (because substitution failed), will insert into
  // unresolved_defaults instead (see ResolveUnresolvedFunctionDefaults()).
  // Sets `is_attr_tainted` if the argument involved attr()-tainted data,
  // even if the argument was then rejected by `type`.
  void ResolveFunctionParameter(
      const String& name,
      CSSVariableData* argument_data,
      CSSVariableData* default_value,
      const CSSSyntaxDefinition& type,
      const TreeScope* tree_scope,
      CascadeResolver& resolver,
      const CSSParserContext& context,
      FunctionContext* function_context,
      HeapHashMap<String, Member<CSSVariableData>>& function_arguments,
      HeapHashMap<String, Member<CSSVariableData>>& unresolved_defaults,
      bool& is_attr_tainted);

  // Resolve default values after all other parameters have been resolved
  // (as they can refer to other parameters). Returns false if a cycle
  // has been detected.
  bool ResolveUnresolvedFunctionDefaults(
      const HeapHashMap<String, Member<CSSVariableData>>& unresolved_defaults,
      const HashMap<String, const CSSSyntaxDefinition*>& local_types,
      StyleRuleFunction* function,
      const TreeScope* tree_scope,
      FunctionContext* function_context,
      CascadeResolver& resolver,
      const CSSParserContext* context,
      HeapHashMap<String, Member<CSSVariableData>>& function_arguments,
      bool& is_attr_tainted);

  // If `data` is non-nullptr, append that to `out`. Otherwise, consume
  // a fallback from the stream (starting with a kCommaToken),
  // resolve it, and (if successful) append that to `out` instead.
  //
  // Note that `data` (if present) must already be resolved, i.e. it must not
  // contain any substitution functions.
  bool AppendDataWithFallback(CSSVariableData* data,
                              CSSParserTokenStream&,
                              const TreeScope*,
                              CascadeResolver&,
                              const CSSParserContext&,
                              FunctionContext*,
                              TokenSequence& out);

  // Sets `is_attr_tainted` if the resolved value is attr()-tainted and checked
  // against a non-universal `type`, even if `type` then rejects it.
  CSSVariableData* ResolveTypedExpression(CSSVariableData& unresolved,
                                          const TreeScope*,
                                          const CSSSyntaxDefinition* type,
                                          CascadeResolver&,
                                          const CSSParserContext&,
                                          FunctionContext*,
                                          CSSParserLocalContext&,
                                          bool& is_attr_tainted);

  // Find the type associated with a given local variable (or custom property).
  // The return value may be a pointer directly into a PropertyRegistration;
  // registrations must remain stable while that pointer is held.
  const CSSSyntaxDefinition* FindVariableType(const AtomicString& name,
                                              FunctionContext*);

  // Application of Local Variables
  // ==============================
  //
  // Just as custom properties are applied to a ComputedStyle,
  // local variables are applied to a FunctionContext. In both cases,
  // a crucial part of the "apply" process is eliminating any substitution
  // functions in the specified value. This gives rise to a dependency graph
  // of local variables---one that can even contain cycles.
  //
  // ApplyLocalVariables goes though each specified local variable (in an order
  // determined by the HashMap backing), resolves any substitution functions
  // (ResolveLocalVariable), and stores the resolved value into
  // FunctionContext::locals.
  //
  //   @function --f() {
  //     --x: 42px;
  //     --y: var(--x);
  //     --z: var(--y);
  //     /* ... */
  //   }
  //
  // In the example above, --z refers to --y which refers to --x. If we happen
  // to resolve --z first, then --y is also resolved as part of resolving
  // the var(--y) within --z's value. This on-demand resolution of referenced
  // local variables is done by LookupAndApplyLocalVariable.
  void ApplyLocalVariables(CascadeResolver&,
                           const CSSParserContext&,
                           FunctionContext&);
  void LookupAndApplyLocalVariable(const String& name,
                                   CascadeResolver&,
                                   const CSSParserContext&,
                                   FunctionContext&);
  CSSVariableData* ResolveLocalVariable(const AtomicString& name,
                                        CSSVariableData&,
                                        const CSSSyntaxDefinition* type,
                                        CascadeResolver&,
                                        const CSSParserContext&,
                                        FunctionContext&);
  // @function rules can contain conditional rules, such as @media.
  // When these rules are encountered, they either evaluate to "true",
  // in which case we should behave as if the contents of the conditional rule
  // existed in place of the rule, or they evaluate to "false", in which
  // case we should behave as if the conditional rule did not exist at all [1].
  //
  // This goes though all the child rules in `group`, collects any local
  // variables specified (as well as the 'result' descriptor), evaluating
  // conditionals as needed. When the function returns, `result` holds the last
  // seen value of the 'result' descriptor, and `locals` holds the last seen
  // values of all local variables.
  //
  // Note that `function_tree_scope` is the tree scope holding
  // the @function rule (not the tree scope where the function *call* takes
  // place).
  //
  // [1] https://drafts.csswg.org/css-mixins-1/#conditional-rules
  void FlattenFunctionBody(
      StyleRuleGroup&,
      const TreeScope* function_tree_scope,
      CSSVariableData*& result,
      HeapHashMap<String, Member<CSSVariableData>>& locals);

  CSSVariableData* GetVariableData(const CustomProperty&) const;
  CSSVariableData* GetEnvironmentVariable(const AtomicString&,
                                          Vector<unsigned>,
                                          const CSSParserContext&) const;
  const CSSParserContext* GetParserContext(const CSSUnparsedDeclarationValue&);
  static CSSParserLocalContext GetCSSParserLocalContext(
      FunctionContext* function_context,
      const CSSPropertyName* property_name);

  // Detects if the given property/data depends on the font-size property
  // of the Element we're calculating the style for.
  //
  // https://drafts.css-houdini.org/css-properties-values-api-1/#dependency-cycles
  bool HasFontSizeDependency(const CustomProperty&, CSSVariableData*) const;
  // Detects if the given property/data depends on the line-height property of
  // the Element we're calculating style for.
  bool HasLineHeightDependency(const CustomProperty&, CSSVariableData*) const;
  // Marks the CustomProperty as referenced by something. Needed to avoid
  // animating these custom properties on the compositor.
  void MarkIsReferenced(const CustomProperty& referenced);
  // Marks a CSSProperty as having a reference to a custom property. Needed to
  // disable the matched property cache in some cases.
  void MarkHasVariableReference(const CSSProperty&);
  // Set ComputedStyle bits that require parsing unresolved env() variables.
  void ApplyUnresolvedEnv(CascadeResolver& resolver);

  // See comments on IsBottomRelativeToSafeAreaInset in
  // computed_style_extra_fields.json5.
  void ApplyIsBottomRelativeToSafeAreaInset(CascadeResolver& resolver);

  // Declarations originating from @position-try rules are treated as
  // revert-layer if we're not out-of-flow positioned. Since such declarations
  // exist in a separate layer, this has the effect of @position-try-originating
  // rules applying *conditionally* based on the positioning.
  //
  // This behavior is needed because we speculatively add the the try set
  // to the cascade, and rely on out-of-flow layout to correct us later.
  // However, if we *stop* being out-of-flow positioned, that correction
  // never happens.
  bool TreatAsRevertLayer(CascadePriority) const;

  Document& GetDocument() const;
  const TreeScope* GetTreeScope(CascadePriority) const;
  const MixinParameterBindings* GetMixinParameterBindings(
      CascadePriority) const;
  const CSSPrivateBindings* GetCSSPrivateBindings(CascadePriority) const;
  const CSSProperty& ResolveSurrogate(const CSSProperty& surrogate);

  void CountUse(WebFeature);
  void MaybeUseCountRevert(const CSSValue&);

  StyleResolverState& state_;
  MatchResult match_result_;
  CascadeInterpolations interpolations_;
  CascadeMap map_;
  const CSSPrivateBindings* current_css_private_bindings_ = nullptr;
  // When a declaration is applied to ComputedStyle, the we mark it as
  // already_applied in the CascadeMap. This makes it possible to avoid applying
  // the same declaration twice during a single call to Apply:
  //
  // For example:
  //
  //   --x: red;
  //   background-color: var(--x);
  //
  // During Apply, we linearly traverse the declarations above, and first apply
  // '--x' to the ComputedStyle. Then, we proceed to 'background-color', which
  // must first have its dependencies resolved before we can apply it. This is
  // where we check the already_applied flag stored in the '--x' declaration's
  // CascadePriority. If it is true, either something else referenced it before
  // we did, or it appeared before us in the MatchResult. Either way, we don't
  // have to apply '--x' again.
  //
  // Had the order been reversed, such that the '--x' declaration appeared after
  // the 'background-color' declaration, we would discover (during resolution of
  // var(--x), that '--x' had not yet been applied, hence we need to
  // LookupAndApply '--x' before applying 'background-color'.
  //
  // If is possible to apply the StyleCascade more than once (perhaps with a
  // different CascadeFilter for each call), without rebuilding it. However,
  // if so, we need to clear out all the already-applied bits, so that the
  // existing record of what has been applied is immediately invalidated, and
  // everything will be applied again. This is noted by has_applied_,
  // so that the second and further calls to Apply will do this cleaning.
  bool has_applied_ = false;

  bool needs_collect_from_match_result_ = false;
  bool needs_collect_from_interpolations_ = false;
  // A cascade-affecting property is for example 'direction', since the
  // computed value of the property affects how e.g. margin-inline-start
  // (and other css-logical properties) cascade.
  bool depends_on_cascade_affecting_property_ = false;
  // See comment in StyleCascade::AddExplicitDefaults (.cc file).
  bool effective_zoom_changed_ = false;
  // With RuntimeEnabledFeatures::CompositeHoverStyleEnabled(), rules only
  // trivially failing :hover in subject with a predefined set of CSS properties
  // will be included in MatchResult. They will be skipped while building the
  // cascade map when this flag is false.
  bool apply_precompute_hover_rules_ = false;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_CSS_RESOLVER_STYLE_CASCADE_H_
