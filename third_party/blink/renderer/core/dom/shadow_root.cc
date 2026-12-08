/*
 * Copyright (C) 2011 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/dom/shadow_root.h"

#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/renderer/bindings/core/v8/module_request.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_css_style_sheet.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_css_style_sheet_init.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_observable_array_css_style_sheet.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_set_html_unsafe_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_shadow_root_mode.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_slot_assignment_mode.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_stringlegacynulltoemptystring_trustedhtml.h"
#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/css/style_sheet_list.h"
#include "third_party/blink/renderer/core/dom/document_fragment.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/events/event_dispatch_forbidden_scope.h"
#include "third_party/blink/renderer/core/dom/id_target_observer.h"
#include "third_party/blink/renderer/core/dom/id_target_observer_registry.h"
#include "third_party/blink/renderer/core/dom/parser_content_policy.h"
#include "third_party/blink/renderer/core/dom/slot_assignment.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_engine.h"
#include "third_party/blink/renderer/core/dom/space_split_string.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/dom/whitespace_attacher.h"
#include "third_party/blink/renderer/core/editing/serializers/serialization.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/html/custom/custom_element_registry.h"
#include "third_party/blink/renderer/core/html/html_slot_element.h"
#include "third_party/blink/renderer/core/html/parser/fragment_parser.h"
#include "third_party/blink/renderer/core/loader/modulescript/module_script_creation_params.h"
#include "third_party/blink/renderer/core/loader/modulescript/module_script_fetch_request.h"
#include "third_party/blink/renderer/core/sanitizer/sanitizer_api.h"
#include "third_party/blink/renderer/core/script/modulator.h"
#include "third_party/blink/renderer/core/script/module_script.h"
#include "third_party/blink/renderer/core/script/value_wrapper_synthetic_module_script.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_html_parser_options.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_types_names.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_types_util.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_forbidden_scope.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/size_assertions.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"

namespace blink {

class ReferenceTargetIdObserver : public IdTargetObserver {
 public:
  ReferenceTargetIdObserver(const AtomicString& id, ShadowRoot* root)
      : IdTargetObserver(root->EnsureIdTargetObserverRegistry(), id),
        root_(root) {}

  using IdTargetObserver::Id;

  void Trace(Visitor* visitor) const override {
    visitor->Trace(root_);
    IdTargetObserver::Trace(visitor);
  }

  void IdTargetChanged() override { root_->ReferenceTargetChanged(); }

 private:
  Member<ShadowRoot> root_;
};

struct SameSizeAsShadowRoot : public DocumentFragment,
                              public TreeScope,
                              public NodeRareDataField {
  Member<void*> member[2];
  AtomicString string_member;
  unsigned flags[1];
};

ASSERT_SIZE(ShadowRoot, SameSizeAsShadowRoot);

ShadowRoot::ShadowRoot(Document& document,
                       ShadowRootMode mode,
                       SlotAssignmentMode assignment_mode)
    : DocumentFragment(nullptr, kCreateShadowRoot),
      TreeScope(*this, document),
      child_shadow_root_count_(0),
      mode_(static_cast<unsigned>(mode)),
      registered_with_parent_shadow_root_(false),
      delegates_focus_(false),
      slot_assignment_mode_(static_cast<unsigned>(assignment_mode)),
      has_focusgroup_attribute_on_descendant_(false) {}

ShadowRoot::~ShadowRoot() = default;

SlotAssignment& ShadowRoot::EnsureSlotAssignment() {
  if (!slot_assignment_)
    slot_assignment_ = MakeGarbageCollected<SlotAssignment>(*this);
  return *slot_assignment_;
}

HTMLSlotElement* ShadowRoot::AssignedSlotFor(const Node& node) {
  if (!slot_assignment_)
    return nullptr;
  return slot_assignment_->FindSlot(node);
}

void ShadowRoot::DidAddSlot(HTMLSlotElement& slot) {
  EnsureSlotAssignment().DidAddSlot(slot);
}

void ShadowRoot::DidChangeHostChildSlotName(const AtomicString& old_value,
                                            const AtomicString& new_value) {
  if (!slot_assignment_)
    return;
  slot_assignment_->DidChangeHostChildSlotName(old_value, new_value);
}

Node* ShadowRoot::Clone(Document&,
                        NodeCloningData&,
                        ContainerNode*,
                        CustomElementRegistry*,
                        ExceptionState&) const {
  NOTREACHED() << "ShadowRoot nodes are not clonable.";
}

String ShadowRoot::GetInnerHTMLString() const {
  return CreateMarkup(this, kChildrenOnly);
}

String ShadowRoot::innerHTML() const {
  return GetInnerHTMLString();
}

void ShadowRoot::SetInnerHTMLWithoutTrustedTypes(
    const String& html,
    ExceptionState& exception_state) {
  SetInnerHTMLInternal(
      html, FragmentParserOptions(), Sanitizer::Mode::kUnsafe,
      FragmentParserConfig::ParseDeclarativeShadowRoots::kDontParse,
      FragmentParserConfig::ForceHtml::kDontForce,
      trusted_types_names::kInnerHTML, exception_state);
}

void ShadowRoot::setInnerHTML(
    const V8UnionStringLegacyNullToEmptyStringOrTrustedHTML* html,
    ExceptionState& exception_state) {
  auto [compliant_string, resolved_options] =
      TrustedTypesCheckForLegacyFragment(
          html, GetExecutionContext(), trusted_types_names::kShadowRoot,
          trusted_types_names::kInnerHTML, !GetDocument().IsHTMLDocument(),
          exception_state);
  if (exception_state.HadException()) {
    return;
  }
  SetInnerHTMLInternal(
      compliant_string, resolved_options, Sanitizer::Mode::kUnsafe,
      FragmentParserConfig::ParseDeclarativeShadowRoots::kDontParse,
      FragmentParserConfig::ForceHtml::kDontForce,
      trusted_types_names::kInnerHTML, exception_state);
}

void ShadowRoot::setHTMLUnsafe(const V8UnionStringOrTrustedHTML* html,
                               ExceptionState& exception_state) {
  UseCounter::Count(GetDocument(), WebFeature::kHTMLUnsafeMethods);
  FragmentParserOptions resolved_options;
  String compliant_string = TrustedTypesCheckForFragment(
      html, resolved_options, GetExecutionContext(),
      trusted_types_names::kShadowRoot, trusted_types_names::kSetHTMLUnsafe,
      exception_state);
  if (exception_state.HadException()) {
    return;
  }
  SetInnerHTMLInternal(
      compliant_string, resolved_options, Sanitizer::Mode::kUnsafe,
      FragmentParserConfig::ParseDeclarativeShadowRoots::kParse,
      FragmentParserConfig::ForceHtml::kForce,
      trusted_types_names::kSetHTMLUnsafe, exception_state);
}

// TODO(nrosenthal): merge these calls once all the flags are merged.
void ShadowRoot::setHTMLUnsafe(const V8UnionStringOrTrustedHTML* html,
                               SetHTMLUnsafeOptions* options,
                               ExceptionState& exception_state) {
  UseCounter::Count(GetDocument(), WebFeature::kHTMLUnsafeMethods);
  FragmentParserOptions resolved_options(options);
  String compliant_string = TrustedTypesCheckForFragment(
      html, resolved_options, GetExecutionContext(),
      trusted_types_names::kShadowRoot, trusted_types_names::kSetHTMLUnsafe,
      exception_state);
  if (exception_state.HadException()) {
    return;
  }
  SetInnerHTMLInternal(
      compliant_string, resolved_options, Sanitizer::Mode::kUnsafe,
      FragmentParserConfig::ParseDeclarativeShadowRoots::kParse,
      FragmentParserConfig::ForceHtml::kForce,
      trusted_types_names::kSetHTMLUnsafe, exception_state);
}

void ShadowRoot::setHTMLUnsafe(const V8UnionStringOrTrustedHTML* html,
                               TrustedHTMLParserOptions* options,
                               ExceptionState& exception_state) {
  UseCounter::Count(GetDocument(), WebFeature::kHTMLUnsafeMethods);
  FragmentParserOptions resolved_options(options);
  String compliant_string = TrustedTypesCheckForFragment(
      html, resolved_options, GetExecutionContext(),
      trusted_types_names::kShadowRoot, trusted_types_names::kSetHTMLUnsafe,
      exception_state);
  if (exception_state.HadException()) {
    return;
  }
  SetInnerHTMLInternal(
      compliant_string, resolved_options, Sanitizer::Mode::kUnsafe,
      FragmentParserConfig::ParseDeclarativeShadowRoots::kParse,
      FragmentParserConfig::ForceHtml::kForce,
      trusted_types_names::kSetHTMLUnsafe, exception_state);
}

void ShadowRoot::SetInnerHTMLInternal(
    const String& html,
    FragmentParserOptions options,
    Sanitizer::Mode sanitizer_mode,
    FragmentParserConfig::ParseDeclarativeShadowRoots parse_shadow_roots,
    FragmentParserConfig::ForceHtml force_html,
    const AtomicString& property_name,
    ExceptionState& exception_state) {
  if (exception_state.HadException()) {
    return;
  }

  if (DocumentFragment* fragment = ParseHTMLFragment(
          html,
          {
              .sanitizer_mode = sanitizer_mode,
              .parse_declarative_shadows = parse_shadow_roots,
              .force_html = force_html,
              .interface_name = trusted_types_names::kShadowRoot,
              .property_name = property_name,
              .context_element = &host(),
              .registry = customElementRegistry(),
          },
          options, exception_state)) {
    ReplaceChildrenWithFragment(this, fragment, exception_state);
  }
}

void ShadowRoot::setHTML(const String& html,
                         SetHTMLOptions* options,
                         ExceptionState& exception_state) {
  SetInnerHTMLInternal(
      html, FragmentParserOptions(options), Sanitizer::Mode::kSafe,
      FragmentParserConfig::ParseDeclarativeShadowRoots::kParse,
      FragmentParserConfig::ForceHtml::kForce, trusted_types_names::kSetHTML,
      exception_state);
}

void ShadowRoot::RebuildLayoutTree(WhitespaceAttacher& whitespace_attacher) {
  DCHECK(!NeedsReattachLayoutTree());
  DCHECK(!ChildNeedsReattachLayoutTree());
  RebuildChildrenLayoutTrees(whitespace_attacher);
}

void ShadowRoot::DetachLayoutTree(bool performing_reattach) {
  DocumentFragment::DetachLayoutTree(performing_reattach);

  // Shadow host may contain unassigned light dom children that need detaching,
  // or children whose assigned slot did not detach them (for example if the
  // slot's assigned nodes were cleared during an atomic move). Assigned nodes
  // that were already detached by their slot have no LayoutObject (and no
  // ComputedStyle when !performing_reattach). A display:contents child has no
  // LayoutObject of its own, so still detach it even when performing_reattach
  // is true in case its descendants still own LayoutObjects.
  for (Node& child : NodeTraversal::ChildrenOf(host())) {
    if (!child.IsSlotable()) {
      continue;
    }
    auto* child_element = DynamicTo<Element>(child);
    const bool has_computed_style =
        child_element && child_element->GetComputedStyle();
    const bool has_display_contents =
        child_element && child_element->HasDisplayContentsStyle();
    if (child.AssignedSlotWithoutRecalc() && !child.GetLayoutObject() &&
        !has_display_contents && (performing_reattach || !has_computed_style)) {
      continue;
    }

    if (child.GetDocument() == GetDocument()) {
      child.DetachLayoutTree(performing_reattach);
    }
  }
}

Node::InsertionNotificationRequest ShadowRoot::InsertedInto(
    ContainerNode& insertion_point) {
  DocumentFragment::InsertedInto(insertion_point);

  if (!insertion_point.isConnected())
    return kInsertionDone;

  GetDocument().GetStyleEngine().ShadowRootInsertedToDocument(*this);

  GetDocument().GetSlotAssignmentEngine().Connected(*this);

  // FIXME: When parsing <video controls>, InsertedInto() is called many times
  // without invoking RemovedFrom().  For now, we check
  // registered_with_parent_shadow_root. We would like to
  // DCHECK(!registered_with_parent_shadow_root) here.
  // https://bugs.webkit.org/show_bug.cig?id=101316
  if (registered_with_parent_shadow_root_)
    return kInsertionDone;

  if (ShadowRoot* root = host().ContainingShadowRoot()) {
    root->AddChildShadowRoot();
    registered_with_parent_shadow_root_ = true;
  }

  return kInsertionDone;
}

void ShadowRoot::RemovedFrom(ContainerNode& insertion_point) {
  if (insertion_point.isConnected()) {
    if (NeedsSlotAssignmentRecalc() || HasPendingSlotAssignmentSideEffects()) {
      GetDocument().GetSlotAssignmentEngine().Disconnected(*this);
    }
    GetDocument().GetStyleEngine().ShadowRootRemovedFromDocument(this);
    if (registered_with_parent_shadow_root_) {
      ShadowRoot* root = host().ContainingShadowRoot();
      if (!root)
        root = insertion_point.ContainingShadowRoot();
      if (root)
        root->RemoveChildShadowRoot();
      registered_with_parent_shadow_root_ = false;
    }
  }

  DocumentFragment::RemovedFrom(insertion_point);
}

V8ShadowRootMode ShadowRoot::mode() const {
  switch (GetMode()) {
    case ShadowRootMode::kOpen:
      return V8ShadowRootMode(V8ShadowRootMode::Enum::kOpen);
    case ShadowRootMode::kClosed:
      return V8ShadowRootMode(V8ShadowRootMode::Enum::kClosed);
    case ShadowRootMode::kUserAgent:
      // UA ShadowRoot should not be exposed to the Web.
      break;
  }
  NOTREACHED();
}

V8SlotAssignmentMode ShadowRoot::slotAssignment() const {
  return V8SlotAssignmentMode(IsManualSlotting()
                                  ? V8SlotAssignmentMode::Enum::kManual
                                  : V8SlotAssignmentMode::Enum::kNamed);
}

class PendingModuleEntry final : public SingleModuleClient {
 public:
  PendingModuleEntry(ShadowRoot* shadow_root,
                     Modulator* modulator,
                     CSSStyleSheet* placeholder_sheet)
      : shadow_root_(shadow_root),
        modulator_(modulator),
        placeholder_sheet_(placeholder_sheet) {}
  ~PendingModuleEntry() override = default;

  void Trace(Visitor* visitor) const override {
    visitor->Trace(shadow_root_);
    visitor->Trace(modulator_);
    visitor->Trace(placeholder_sheet_);
    SingleModuleClient::Trace(visitor);
  }

 private:
  void NotifyModuleLoadFinished(ModuleScript* script,
                                v8::ModuleImportPhase) override {
    // The fetch may have failed, in which case script is null. Leave the empty
    // placeholder unchanged.
    if (!script) {
      return;
    }
    // The context may have been destroyed (e.g. by navigation) before we get
    // here.
    ScriptState* script_state = modulator_->GetScriptState();
    ScriptState::Scope scope(script_state);
    if (!script_state->ContextIsValid()) {
      return;
    }
    v8::Isolate* isolate = script_state->GetIsolate();
    CHECK(isolate);
    v8::HandleScope handle_scope(isolate);
    CSSStyleSheet* fetched_sheet = V8CSSStyleSheet::ToWrappable(
        isolate, static_cast<const ValueWrapperSyntheticModuleScript*>(script)
                     ->GetExport(isolate));
    // The CSS module may have failed to instantiate (e.g. parse error).
    if (!fetched_sheet) {
      return;
    }
    // Replace the empty placeholder sheet in adoptedStyleSheets with the
    // fetched stylesheet. This preserves the ordering established at parse
    // time.
    shadow_root_->ReplaceAdoptedStyleSheet(*placeholder_sheet_, *fetched_sheet);
  }

  Member<ShadowRoot> shadow_root_;
  Member<Modulator> modulator_;
  Member<CSSStyleSheet> placeholder_sheet_;
};

HeapVector<Member<CSSStyleSheet>> ShadowRoot::ResolveAdoptedStyleSheets(
    const AtomicString& shadowrootadoptedstylesheets_attribute_value) {
  CHECK(RuntimeEnabledFeatures::ShadowRootAdoptedStyleSheetEnabled(
      GetDocument().GetExecutionContext()));

  // Early exit if the document is inactive. This won't work in contexts such as
  // `Document.parseHTMLUnsafe`.
  // This is probably fine, as adopted stylesheets are cleared when moving
  // between documents (so it wouldn't be able to render the adopted styles
  // anyways). Also, `Document.parseHTMLUnsafe` cannot execute scripts, so this
  // isn't a limitation compared to the imperative version.
  // TODO(448174611): confirm this behavior is correct with the WHATWG.
  if (!GetDocument().IsActive()) {
    return {};
  }
  LocalDOMWindow* window = GetDocument().domWindow();
  CHECK(window && window->GetFrame());

  // Resolving adopted stylesheets accesses the main-world ScriptState, which
  // can initialize the WindowProxy. SVG <use> skips disallowed subtrees before
  // cloning, so it must not resolve adopted stylesheets during style/layout.
  CHECK(!ScriptForbiddenScope::IsScriptForbidden());
  CHECK(!ScriptForbiddenScope::WillBeScriptForbidden());

  ScriptState* script_state = ToScriptStateForMainWorld(window->GetFrame());
  // Context initialization callbacks may synchronously detach the frame,
  // replace the document, or adopt the shadow host into another document.
  if (!script_state || !GetDocument().IsActive() ||
      window->document() != &GetDocument()) {
    return {};
  }

  Modulator* modulator = Modulator::From(script_state);
  CHECK(modulator);
  v8::Isolate* isolate = script_state->GetIsolate();
  CHECK(isolate);

  // Several operations below require a HandleScope.
  v8::HandleScope handle_scope(isolate);

  HeapVector<Member<CSSStyleSheet>> sheets;
  SpaceSplitString specifiers(shadowrootadoptedstylesheets_attribute_value);
  sheets.ReserveInitialCapacity(specifiers.size());

  for (const auto& specifier : specifiers) {
    // Resolve the specifier to ensure import maps are accounted for.
    const KURL resolved_url = modulator->ResolveModuleSpecifier(
        specifier, window->BaseURL(), /*failure_reason=*/nullptr);
    if (resolved_url.IsValid()) {
      // Synchronously fetch dataURI's. These will be processed immediately and
      // available synchronously per https://fetch.spec.whatwg.org/#data-urls.
      // We don't need to do this for Blob URL's generated from a <style
      // type="module"> because they have already been added to the module map.
      // TODO(crbug.com/448174611) - should RequestContextType and
      // RequestDestination be script or style?
      if (resolved_url.ProtocolIsData()) {
        ScriptFetchOptions options;
        ModuleScriptFetchRequest module_request(
            resolved_url, ModuleType::kCSS,
            mojom::blink::RequestContextType::SCRIPT,
            network::mojom::RequestDestination::kScript, options,
            Referrer::ClientReferrerString(), TextPosition::MinimumPosition(),
            ModuleImportPhase::kEvaluation);
        modulator->FetchSingle(module_request, window->Fetcher(),
                               ModuleGraphLevel::kTopLevelModuleFetch,
                               ModuleScriptCustomFetchType::kNone, nullptr);
      }

      const ModuleScript* module_script =
          modulator->GetFetchedModuleScript(resolved_url, ModuleType::kCSS);
      if (module_script) {
        CSSStyleSheet* sheet = V8CSSStyleSheet::ToWrappable(
            isolate,
            static_cast<const ValueWrapperSyntheticModuleScript*>(module_script)
                ->GetExport(isolate));
        CHECK_EQ(sheet->ConstructorDocument(), GetDocument());
        sheets.push_back(*sheet);
      } else {
        // Initiate a fetch if it's not already in the module map. First insert
        // an empty placeholder into `sheets` to preserve the order, then fetch
        // the module and replace the placeholder when it finishes.
        CSSStyleSheetInit* init = CSSStyleSheetInit::Create();
        CSSStyleSheet* placeholder_sheet =
            CSSStyleSheet::Create(GetDocument(), init, ASSERT_NO_EXCEPTION);
        sheets.push_back(*placeholder_sheet);

        PendingModuleEntry* entry = MakeGarbageCollected<PendingModuleEntry>(
            this, modulator, placeholder_sheet);
        ScriptFetchOptions options;
        ModuleScriptFetchRequest module_request(
            resolved_url, ModuleType::kCSS,
            mojom::blink::RequestContextType::STYLE,
            network::mojom::RequestDestination::kStyle, options,
            Referrer::ClientReferrerString(), TextPosition::MinimumPosition(),
            ModuleImportPhase::kEvaluation);
        modulator->FetchSingle(module_request, window->Fetcher(),
                               ModuleGraphLevel::kTopLevelModuleFetch,
                               ModuleScriptCustomFetchType::kNone, entry);
      }
    }
  }
  return sheets;
}

void ShadowRoot::ProcessAdoptedStylesheetAttribute(
    AtomicString value) {
  CHECK(RuntimeEnabledFeatures::ShadowRootAdoptedStyleSheetEnabled(
      GetDocument().GetExecutionContext()));
  adopted_stylesheets_attr_value_ = value;
  if (!value.empty()) {
    UseCounter::Count(GetDocument(), WebFeature::kShadowRootAdoptedStyleSheets);
    AppendAdoptedStyleSheets(ResolveAdoptedStyleSheets(value));
  }
}

void ShadowRoot::SetNeedsAssignmentRecalc() {
  if (!slot_assignment_)
    return;
  return slot_assignment_->SetNeedsAssignmentRecalc();
}

bool ShadowRoot::NeedsSlotAssignmentRecalc() const {
  return slot_assignment_ && slot_assignment_->NeedsAssignmentRecalc();
}

bool ShadowRoot::HasPendingSlotAssignmentSideEffects() const {
  return slot_assignment_ && slot_assignment_->HasPendingSideEffects();
}

void ShadowRoot::ChildrenChanged(const ChildrenChange& change) {
  DocumentFragment::ChildrenChanged(change);

  if (change.type ==
      ChildrenChangeType::kFinishedBuildingDocumentFragmentTree) {
    // No need to call CheckForSiblingStyleChanges() as at this point the
    // node is not in the active document (CheckForSiblingStyleChanges() does
    // nothing when not in the active document).
    DCHECK(!InActiveDocument());
  } else if (change.IsChildElementChange()) {
    Element* changed_element = To<Element>(change.sibling_changed);
    bool removed = change.type == ChildrenChangeType::kElementRemoved;
    CheckForSiblingStyleChanges(
        removed ? kSiblingElementRemoved : kSiblingElementInserted,
        changed_element, change.sibling_before_change,
        change.sibling_after_change);
    GetDocument()
        .GetStyleEngine()
        .ScheduleInvalidationsForHasPseudoAffectedByInsertionOrRemoval(
            this, change.sibling_before_change, *changed_element, removed);
  }

  // In the case of input types like button where the child element is not
  // in a container, we need to explicit adjust directionality.
  if (TextControlElement* text_element =
          HTMLElement::ElementIfAutoDirectionalityFormAssociatedOrNull(
              &host())) {
    text_element->AdjustDirectionalityIfNeededAfterChildrenChanged(change);
  }
}

void ShadowRoot::setReferenceTarget(const AtomicString& reference_target) {
  if (!RuntimeEnabledFeatures::ShadowRootReferenceTargetEnabled(
          GetDocument().GetExecutionContext())) {
    return;
  }

  UseCounter::CountWebDXFeature(GetDocument(), WebDXFeature::kReferencetarget);

  if (referenceTarget() == reference_target) {
    return;
  }

  const Element* previous_reference_target_element = referenceTargetElement();

  if (reference_target_id_observer_) {
    reference_target_id_observer_->Unregister();
  }

  reference_target_id_observer_ =
      reference_target ? MakeGarbageCollected<ReferenceTargetIdObserver>(
                             reference_target, this)
                       : nullptr;

  if (previous_reference_target_element != referenceTargetElement()) {
    ReferenceTargetChanged();
  }
}

const AtomicString& ShadowRoot::referenceTarget() const {
  return reference_target_id_observer_ ? reference_target_id_observer_->Id()
                                       : g_null_atom;
}

Element* ShadowRoot::referenceTargetElement() const {
  return getElementById(referenceTarget());
}

void ShadowRoot::ReferenceTargetChanged() {
  // When this ShadowRoot's reference target changes, notify anything observing
  // the host element's ID, since they may have been referring to the reference
  // target instead.
  if (const auto& id = host().GetIdAttribute()) {
    if (auto* registry = host().GetTreeScope().GetIdTargetObserverRegistry()) {
      registry->NotifyObservers(id);
    }
  }

  if (host().isConnected()) {
    if (AXObjectCache* cache = GetDocument().ExistingAXObjectCache()) {
      cache->HandleReferenceTargetChanged(host());
    }
  }
}

void ShadowRoot::Trace(Visitor* visitor) const {
  visitor->Trace(slot_assignment_);
  visitor->Trace(reference_target_id_observer_);
  NodeRareDataField::Trace(visitor);
  TreeScope::Trace(visitor);
  DocumentFragment::Trace(visitor);
}

std::ostream& operator<<(std::ostream& ostream, const ShadowRootMode& mode) {
  switch (mode) {
    case ShadowRootMode::kUserAgent:
      ostream << "UserAgent";
      break;
    case ShadowRootMode::kOpen:
      ostream << "Open";
      break;
    case ShadowRootMode::kClosed:
      ostream << "Closed";
      break;
  }
  return ostream;
}

}  // namespace blink
