// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PARSER_FRAGMENT_PARSER_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PARSER_FRAGMENT_PARSER_H_

#include "third_party/blink/renderer/core/sanitizer/sanitizer.h"

namespace blink {

class AtomicString;
class ContainerNode;
class CustomElementRegistry;
class DocumentFragment;
class Element;
class ExceptionState;
class FragmentParserConfig;
class FragmentParserOptions;
class ParseHTMLUnsafeOptions;
class SetHTMLOptions;
class SetHTMLUnsafeOptions;
class String;
class TrustedHTMLParserOptions;
class V8UnionSanitizerOrSanitizerConfigOrSanitizerPresets;
class V8UnionSetHTMLUnsafeOptionsOrTrustedHTMLParserOptions;

class CORE_EXPORT FragmentParserConfig {
  STACK_ALLOCATED();

 public:
  enum class ParseDeclarativeShadowRoots {
    kDontParse = 0,
    kParse = 1,
  };
  // ForceHtml specifies whether the HTML parser should be used when parsing
  // markup even if we are in an XML document.
  enum class ForceHtml {
    kDontForce = 0,
    kForce = 1,
  };
  enum class AllowFastPath {
    kAllow = 0,
    kDisallow = 1,
  };

  static FragmentParserConfig ForContainer(ContainerNode* context,
                                           Sanitizer::Mode mode);

  Sanitizer::Mode sanitizer_mode = Sanitizer::Mode::kUnsafe;
  ParseDeclarativeShadowRoots parse_declarative_shadows =
      ParseDeclarativeShadowRoots::kDontParse;
  ForceHtml force_html = ForceHtml::kDontForce;
  AllowFastPath allow_fast_path = AllowFastPath::kAllow;
  AtomicString interface_name = g_empty_atom;
  AtomicString property_name = g_empty_atom;
  Element* context_element = nullptr;
  CustomElementRegistry* registry = nullptr;
};

class CORE_EXPORT FragmentParserOptions {
  STACK_ALLOCATED();

 public:
  enum class RunScripts { kRunScripts, kDontRunScripts };
  enum class TrustMode { kTrusted, kUntrusted };

  FragmentParserOptions() = default;
  explicit FragmentParserOptions(RunScripts run_scripts)
      : run_scripts_(run_scripts) {}
  FragmentParserOptions(const FragmentParserOptions&) = default;
  FragmentParserOptions& operator=(const FragmentParserOptions&) = default;
  explicit FragmentParserOptions(TrustedHTMLParserOptions* options);
  explicit FragmentParserOptions(SetHTMLUnsafeOptions* options);
  explicit FragmentParserOptions(ParseHTMLUnsafeOptions* options);
  explicit FragmentParserOptions(SetHTMLOptions* options);

  static FragmentParserOptions From(
      const V8UnionSetHTMLUnsafeOptionsOrTrustedHTMLParserOptions* options);

  TrustMode trust_mode() const { return trust_mode_; }
  bool IsTrusted() const { return trust_mode_ == TrustMode::kTrusted; }
  RunScripts run_scripts() const { return run_scripts_; }
  bool WillSanitize() const { return sanitizer_init_ != nullptr; }
  // Returns true if untrusted parser options specify non-default behavior
  // (`runScripts: true` or a non-empty `sanitizer`) that must be vetted by the
  // default Trusted Types policy's `createParserOptions` callback when Trusted
  // Types are enforced, even if the input markup is already a `TrustedHTML`.
  bool RequiresDefaultPolicy() const { return requires_default_policy_; }
  V8UnionSanitizerOrSanitizerConfigOrSanitizerPresets* sanitizer_init() const {
    return sanitizer_init_;
  }

 private:
  TrustMode trust_mode_ = TrustMode::kUntrusted;
  RunScripts run_scripts_ = RunScripts::kDontRunScripts;
  V8UnionSanitizerOrSanitizerConfigOrSanitizerPresets* sanitizer_init_ =
      nullptr;
  bool requires_default_policy_ = false;
};

DocumentFragment* ParseHTMLFragment(const String& html,
                                    const FragmentParserConfig& config,
                                    FragmentParserOptions options,
                                    ExceptionState& exception_state);

DocumentFragment* CreateContextualFragment(const String& html,
                                           Element*,
                                           const FragmentParserOptions& options,
                                           ExceptionState&);

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PARSER_FRAGMENT_PARSER_H_
