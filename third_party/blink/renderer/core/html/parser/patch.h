// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PARSER_PATCH_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PARSER_PATCH_H_

#include <optional>

#include "third_party/blink/renderer/core/dom/parser_content_policy.h"
#include "third_party/blink/renderer/core/html/parser/html_construction_site.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/loader/fetch/raw_resource.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"

namespace blink {
class ActiveTemplateInvocation;
class ContainerNode;
class Document;
class Element;
class ExternalPatchLoader;
class HTMLTemplateElement;
class Node;
class PatchMarkerMap;
class StreamingSanitizer;

// This class manages the lifecycle of out-of-order streaming (<template for>
// during parsing).
class Patch : public GarbageCollected<Patch> {
 public:
  static Patch* Prepare(ContainerNode* scope,
                        Element* context_element,
                        const AtomicString& target,
                        HTMLTemplateElement&,
                        bool is_customized_builtin,
                        StreamingSanitizer* parent_sanitizer,
                        ParserContentPolicy content_policy,
                        std::optional<const PatchMarkerMap*>
                            fragment_patch_markers = std::nullopt,
                        Document* parser_document = nullptr);

  virtual ~Patch() = default;

  void Apply(HTMLConstructionSite::InsertionLocation&);
  void Finalize(HTMLTemplateElement*);
  virtual void DidFinishParsingChildren(HTMLTemplateElement*);
  void DidRemoveTemplateElement();

  ContainerNode* parent() const { return parent_.Get(); }
  Node* end_marker() const { return end_marker_.Get(); }
  ActiveTemplateInvocation* invocation() const { return invocation_.Get(); }
  bool IsExternal() const { return !!loader_; }

  virtual void Trace(Visitor* visitor) const;

  Patch(base::PassKey<Patch>,
        ContainerNode* parent,
        Node* start_marker,
        Node* end_marker,
        bool had_end_marker,
        HTMLTemplateElement* template_element,
        ActiveTemplateInvocation* invocation,
        StreamingSanitizer* parent_sanitizer,
        ParserContentPolicy content_policy);

 private:
  Member<ContainerNode> parent_;
  Member<Node> start_marker_;
  Member<Node> end_marker_;
  Member<ActiveTemplateInvocation> invocation_;
  bool had_end_marker_;
  bool was_connected_;

  Member<ExternalPatchLoader> loader_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PARSER_PATCH_H_
