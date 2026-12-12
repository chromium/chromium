// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/trustedtypes/trusted_type_policy_factory.h"

#include <iterator>

#include "base/memory/raw_ptr_exclusion.h"
#include "base/no_destructor.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_trusted_html.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_trusted_script.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_trusted_script_url.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/event_target_names.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/csp/content_security_policy.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/inspector/exception_metadata.h"
#include "third_party/blink/renderer/core/inspector/identifiers_factory.h"
#include "third_party/blink/renderer/core/mathml_names.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/core/svg_names.h"
#include "third_party/blink/renderer/core/trustedtypes/event_handler_names.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_html.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_script.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_type_policy.h"
#include "third_party/blink/renderer/core/trustedtypes/trusted_types_util.h"
#include "third_party/blink/renderer/core/xlink_names.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_dom_wrapper.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "third_party/blink/renderer/platform/wtf/text/string_hash.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"

namespace blink {

namespace {

const char* kHtmlNamespace = "http://www.w3.org/1999/xhtml";

struct AttributeTypeEntry {
  QualifiedName element;
  QualifiedName attribute;
  SpecificTrustedType type;
};

typedef Vector<AttributeTypeEntry> AttributeTypeVector;

AttributeTypeVector BuildAttributeVector() {
  const struct {
    // RAW_PTR_EXCLUSION: Stack-scoped.
    RAW_PTR_EXCLUSION const QualifiedName& element;
    // RAW_PTR_EXCLUSION: Stack-scoped.
    RAW_PTR_EXCLUSION const QualifiedName& attribute;
    SpecificTrustedType type;
  } kTypeTable[] = {{html_names::kEmbedTag, html_names::kSrcAttr,
                     SpecificTrustedType::kScriptURL},
                    {html_names::kFrameTag, html_names::kSrcdocAttr,
                     SpecificTrustedType::kHTML},
                    {html_names::kIFrameTag, html_names::kSrcdocAttr,
                     SpecificTrustedType::kHTML},
                    {html_names::kObjectTag, html_names::kCodebaseAttr,
                     SpecificTrustedType::kScriptURL},
                    {html_names::kObjectTag, html_names::kDataAttr,
                     SpecificTrustedType::kScriptURL},
                    {html_names::kScriptTag, html_names::kSrcAttr,
                     SpecificTrustedType::kScriptURL},
                    {svg_names::kScriptTag, svg_names::kHrefAttr,
                     SpecificTrustedType::kScriptURL},
                    {svg_names::kScriptTag, xlink_names::kHrefAttr,
                     SpecificTrustedType::kScriptURL}};

  // All event handler content attributes map to kScript on any element.
  // Most are derived at runtime from event_type_names::GetNames() to avoid
  // duplicating their strings in .rodata; the remaining few are expanded from
  // EXTRA_EVENT_HANDLER_LIST.
#define COUNT_EVENT_HANDLER(name) +1
  constexpr wtf_size_t kExtraEventHandlerCount =
      0 EXTRA_EVENT_HANDLER_LIST(COUNT_EVENT_HANDLER);
#undef COUNT_EVENT_HANDLER

  AttributeTypeVector table;
  table.ReserveInitialCapacity(std::size(kTypeTable) +
                               event_type_names::kNamesCount +
                               kExtraEventHandlerCount);
  for (const auto& entry : kTypeTable) {
    // Attribute comparisons are case-insensitive, for both element and
    // attribute name. We rely on the fact that they're stored as lowercase.
    DCHECK(entry.element.LocalName().ContainsNoAsciiUpper());
    DCHECK(entry.attribute.LocalName().ContainsNoAsciiUpper());
    table.push_back(
        AttributeTypeEntry{entry.element, entry.attribute, entry.type});
  }

  const QualifiedName any_element(g_null_atom, g_star_atom, g_null_atom);
  auto add_event_handler = [&](const AtomicString& name) {
    DCHECK(name.ContainsNoAsciiUpper());
    table.push_back(AttributeTypeEntry{any_element, QualifiedName(name),
                                       SpecificTrustedType::kScript});
  };
  for (const AtomicString& event_type : event_type_names::GetNames()) {
    add_event_handler(
        AtomicString(StrCat({"on", event_type.GetString().ToAsciiLower()})));
  }
#define ADD_EVENT_HANDLER(name) add_event_handler(AtomicString(#name));
  EXTRA_EVENT_HANDLER_LIST(ADD_EVENT_HANDLER)
#undef ADD_EVENT_HANDLER
  return table;
}

const AttributeTypeVector& GetAttributeTypeVector() {
  static base::NoDestructor<AttributeTypeVector> attribute_table_(
      BuildAttributeVector());
  return *attribute_table_;
}

AttributeTypeVector BuildPropertyVector() {
  const QualifiedName any_element(g_null_atom, g_star_atom, g_null_atom);
  const struct {
    // RAW_PTR_EXCLUSION: Stack-scoped.
    RAW_PTR_EXCLUSION const QualifiedName& element;
    const char* property;
    SpecificTrustedType type;
  } kTypeTable[] = {
      {html_names::kEmbedTag, "src", SpecificTrustedType::kScriptURL},
      {html_names::kIFrameTag, "srcdoc", SpecificTrustedType::kHTML},
      {html_names::kObjectTag, "codeBase", SpecificTrustedType::kScriptURL},
      {html_names::kObjectTag, "data", SpecificTrustedType::kScriptURL},
      {html_names::kScriptTag, "innerText", SpecificTrustedType::kScript},
      {html_names::kScriptTag, "src", SpecificTrustedType::kScriptURL},
      {html_names::kScriptTag, "text", SpecificTrustedType::kScript},
      {html_names::kScriptTag, "textContent", SpecificTrustedType::kScript},
      {svg_names::kScriptTag, "href", SpecificTrustedType::kScriptURL},
      {any_element, "innerHTML", SpecificTrustedType::kHTML},
      {any_element, "outerHTML", SpecificTrustedType::kHTML},
  };
  AttributeTypeVector table;
  for (const auto& entry : kTypeTable) {
    // Elements are case-insensitive, but property names are not.
    // Properties don't have a namespace, so we're leaving that blank.
    DCHECK(entry.element.LocalName().ContainsNoAsciiUpper());
    table.push_back(AttributeTypeEntry{
        entry.element, QualifiedName(AtomicString(entry.property)),
        entry.type});
  }
  return table;
}

const AttributeTypeVector& GetPropertyTypeVector() {
  static base::NoDestructor<AttributeTypeVector> property_table_(
      BuildPropertyVector());
  return *property_table_;
}

// Find an entry matching `attribute` on any element in an AttributeTypeVector.
// Assumes that argument normalization has already happened.
SpecificTrustedType FindUnboundAttributeInAttributeTypeVector(
    const AttributeTypeVector& attribute_type_vector,
    const AtomicString& attribute) {
  for (const auto& entry : attribute_type_vector) {
    bool entry_matches = entry.attribute.LocalName() == attribute &&
                         entry.attribute.NamespaceURI() == g_null_atom &&
                         entry.element == g_star_atom;
    if (entry_matches) {
      return entry.type;
    }
  }
  return SpecificTrustedType::kNone;
}

// Find a matching entry in an AttributeTypeVector. Assumes that argument
// normalization has already happened.
SpecificTrustedType FindEntryInAttributeTypeVector(
    const AttributeTypeVector& attribute_type_vector,
    const AtomicString& element,
    const AtomicString& attribute,
    const AtomicString& element_namespace,
    const AtomicString& attribute_namespace) {
  // https://w3c.github.io/trusted-types/dist/spec/#abstract-opdef-get-trusted-type-data-for-attribute,
  // step 2, matches event handlers only against the HTML-known namespaces,
  // not against any namespace.
  //
  // For property type vectors, "*" should match any namespace.
  // For attributes, it should only match HTML, SVG, and MathML.
  bool matches_star_atom =
      (&attribute_type_vector == &GetPropertyTypeVector()) ||
      (element_namespace == html_names::xhtmlNamespaceURI ||
       element_namespace == svg_names::kNamespaceURI ||
       element_namespace == mathml_names::kNamespaceURI);
  for (const auto& entry : attribute_type_vector) {
    bool element_matches =
        (entry.element.LocalName() == element &&
         entry.element.NamespaceURI() == element_namespace) ||
        (entry.element == g_star_atom && matches_star_atom);
    bool attribute_matches =
        entry.attribute.LocalName() == attribute &&
        entry.attribute.NamespaceURI() == attribute_namespace;
    if (element_matches && attribute_matches) {
      return entry.type;
    }
  }
  return SpecificTrustedType::kNone;
}

// Find a matching entry in an AttributeTypeVector. Converts arguments to
// AtomicString and does spec-mandated mapping of empty strings as namespaces.
SpecificTrustedType FindEntryInAttributeTypeVector(
    const AttributeTypeVector& attribute_type_vector,
    const String& element,
    const String& attribute,
    const String& element_namespace,
    const String& attribute_namespace) {
  return FindEntryInAttributeTypeVector(
      attribute_type_vector, AtomicString(element), AtomicString(attribute),
      element_namespace.empty() ? AtomicString(kHtmlNamespace)
                                : AtomicString(element_namespace),
      attribute_namespace.empty() ? AtomicString()
                                  : AtomicString(attribute_namespace));
}

}  // anonymous namespace

TrustedTypePolicy* TrustedTypePolicyFactory::createPolicy(
    const String& policy_name,
    ExceptionState& exception_state) {
  return createPolicy(policy_name,
                      MakeGarbageCollected<TrustedTypePolicyOptions>(),
                      exception_state);
}

TrustedTypePolicy* TrustedTypePolicyFactory::createPolicy(
    const String& policy_name,
    const TrustedTypePolicyOptions* policy_options,
    ExceptionState& exception_state) {
  if (!GetExecutionContext()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      "The document is detached.");
    return nullptr;
  }
  UseCounter::Count(GetExecutionContext(),
                    WebFeature::kTrustedTypesCreatePolicy);

  // Count policy creation with empty names.
  if (policy_name.empty()) {
    UseCounter::Count(GetExecutionContext(),
                      WebFeature::kTrustedTypesCreatePolicyWithEmptyName);
  }

  // TT requires two validity checks: One against the CSP, and one for the
  // default policy. Use |disallowed| (and |violation_details|) to aggregate
  // these, so we can have unified error handling.
  //
  // Spec ref:
  // https://www.w3.org/TR/2022/WD-trusted-types-20220927/#create-trusted-type-policy-algorithm,
  // steps 2 + 3
  bool disallowed = false;
  ContentSecurityPolicy::AllowTrustedTypePolicyDetails violation_details =
      ContentSecurityPolicy::AllowTrustedTypePolicyDetails::kAllowed;

  // This issue_id is used to generate a link in the DevTools front-end from
  // the JavaScript TypeError to the inspector issue which is reported by
  // ContentSecurityPolicy::ReportViolation via the call to
  // AllowTrustedTypeAssignmentFailure below.
  base::UnguessableToken issue_id = base::UnguessableToken::Create();

  if (ContentSecurityPolicy* csp =
          GetExecutionContext()->GetContentSecurityPolicyForWorld(world_)) {
    disallowed = !csp->AllowTrustedTypePolicy(policy_name,
                                              policy_map_.Contains(policy_name),
                                              violation_details, issue_id);
  }
  if (!disallowed && policy_name == "default" &&
      policy_map_.Contains("default")) {
    disallowed = true;
    violation_details = ContentSecurityPolicy::AllowTrustedTypePolicyDetails::
        kDisallowedDuplicateName;
  }

  if (violation_details != ContentSecurityPolicy::ContentSecurityPolicy::
                               AllowTrustedTypePolicyDetails::kAllowed) {
    // We may report a violation here even when disallowed is false
    // in case policy is a report-only one.
    probe::OnContentSecurityPolicyViolation(
        GetExecutionContext(),
        ContentSecurityPolicyViolationType::kTrustedTypesPolicyViolation);
  }
  if (disallowed) {
    // For a better error message, we'd like to disambiguate between
    // "disallowed" and "disallowed because of a duplicate name".
    bool disallowed_because_of_duplicate_name =
        violation_details ==
        ContentSecurityPolicy::AllowTrustedTypePolicyDetails::
            kDisallowedDuplicateName;
    const String message =
        disallowed_because_of_duplicate_name
            ? StrCat({"Policy with name \"", policy_name, "\" already exists."})
            : StrCat({"Policy \"", policy_name, "\" disallowed."});
    v8::Isolate* isolate = GetExecutionContext()->GetIsolate();
    TryRethrowScope rethrow_scope(isolate, exception_state);
    auto exception = V8ThrowException::CreateTypeError(isolate, message);
    MaybeAssociateExceptionMetaData(exception, "issueId",
                                    IdentifiersFactory::IdFromToken(issue_id));
    V8ThrowException::ThrowException(isolate, exception);
    return nullptr;
  }

  UseCounter::Count(GetExecutionContext(),
                    WebFeature::kTrustedTypesPolicyCreated);
  if (policy_name == "default") {
    DCHECK(!policy_map_.Contains("default"));
    UseCounter::Count(GetExecutionContext(),
                      WebFeature::kTrustedTypesDefaultPolicyCreated);
  }

  auto* policy = MakeGarbageCollected<TrustedTypePolicy>(
      policy_name, const_cast<TrustedTypePolicyOptions*>(policy_options));
  policy_map_.insert(policy_name, policy);
  return policy;
}

TrustedTypePolicy* TrustedTypePolicyFactory::defaultPolicy() const {
  const auto iter = policy_map_.find("default");
  return iter != policy_map_.end() ? iter->value : nullptr;
}

TrustedTypePolicyFactory::TrustedTypePolicyFactory(ExecutionContext* context,
                                                   const DOMWrapperWorld* world)
    : ExecutionContextClient(context),
      world_(world),
      empty_html_(MakeGarbageCollected<TrustedHTML>("")),
      empty_script_(MakeGarbageCollected<TrustedScript>("")) {}

bool TrustedTypePolicyFactory::isHTML(ScriptState* script_state,
                                      const ScriptValue& script_value) {
  return V8TrustedHTML::HasInstance(script_state->GetIsolate(),
                                    script_value.V8Value());
}

bool TrustedTypePolicyFactory::isScript(ScriptState* script_state,
                                        const ScriptValue& script_value) {
  return V8TrustedScript::HasInstance(script_state->GetIsolate(),
                                      script_value.V8Value());
}

bool TrustedTypePolicyFactory::isScriptURL(ScriptState* script_state,
                                           const ScriptValue& script_value) {
  return V8TrustedScriptURL::HasInstance(script_state->GetIsolate(),
                                         script_value.V8Value());
}

TrustedHTML* TrustedTypePolicyFactory::emptyHTML() const {
  return empty_html_.Get();
}

TrustedScript* TrustedTypePolicyFactory::emptyScript() const {
  return empty_script_.Get();
}

String getTrustedTypeName(SpecificTrustedType type) {
  switch (type) {
    case SpecificTrustedType::kHTML:
      return "TrustedHTML";
    case SpecificTrustedType::kScript:
      return "TrustedScript";
    case SpecificTrustedType::kScriptURL:
      return "TrustedScriptURL";
    case SpecificTrustedType::kNone:
      return String();
  }
}

String TrustedTypePolicyFactory::getPropertyType(
    const String& tagName,
    const String& propertyName,
    const String& elementNS) const {
  return getTrustedTypeName(FindEntryInAttributeTypeVector(
      GetPropertyTypeVector(), tagName.ToAsciiLower(), propertyName, elementNS,
      String()));
}

String TrustedTypePolicyFactory::getAttributeType(
    const String& tagName,
    const String& attributeName,
    const String& tagNS,
    const String& attributeNS) const {
  return getTrustedTypeName(FindEntryInAttributeTypeVector(
      GetAttributeTypeVector(), tagName.ToAsciiLower(),
      attributeName.ToAsciiLower(), tagNS, attributeNS));
}

ScriptObject TrustedTypePolicyFactory::getTypeMapping(
    ScriptState* script_state) const {
  return getTypeMapping(script_state, String());
}

namespace {

// Support method for getTypeMapping: Ensure that top has a an element and
// attributes or properties entry.
// E.g. {element: { "attributes": {}}
void EnsureAttributeAndPropertiesDict(
    ScriptState* script_state,
    v8::Local<v8::Object>& top,
    const v8::Local<v8::String>& element,
    const v8::Local<v8::String>& attributes_or_properties) {
  if (!top->Has(script_state->GetContext(), element).ToChecked()) {
    top->Set(script_state->GetContext(), element,
             v8::Object::New(script_state->GetIsolate()))
        .Check();
  }
  v8::Local<v8::Object> middle = top->Get(script_state->GetContext(), element)
                                     .ToLocalChecked()
                                     ->ToObject(script_state->GetContext())
                                     .ToLocalChecked();
  if (!middle->Has(script_state->GetContext(), attributes_or_properties)
           .ToChecked()) {
    middle
        ->Set(script_state->GetContext(), attributes_or_properties,
              v8::Object::New(script_state->GetIsolate()))
        .Check();
  }
}

// Support method for getTypeMapping: Iterate over AttributeTypeVector and
// fill in the map entries.
void PopulateTypeMapping(
    ScriptState* script_state,
    v8::Local<v8::Object>& top,
    const AttributeTypeVector& attribute_vector,
    const v8::Local<v8::String>& attributes_or_properties) {
  for (const auto& iter : attribute_vector) {
    v8::Local<v8::String> element =
        V8String(script_state->GetIsolate(), iter.element.LocalName());
    EnsureAttributeAndPropertiesDict(script_state, top, element,
                                     attributes_or_properties);
    top->Get(script_state->GetContext(), element)
        .ToLocalChecked()
        ->ToObject(script_state->GetContext())
        .ToLocalChecked()
        ->Get(script_state->GetContext(), attributes_or_properties)
        .ToLocalChecked()
        ->ToObject(script_state->GetContext())
        .ToLocalChecked()
        ->Set(
            script_state->GetContext(),
            V8String(script_state->GetIsolate(), iter.attribute.LocalName()),
            V8String(script_state->GetIsolate(), getTrustedTypeName(iter.type)))
        .Check();
  }
}

}  // anonymous namespace

ScriptObject TrustedTypePolicyFactory::getTypeMapping(ScriptState* script_state,
                                                      const String& ns) const {
  // Create three-deep dictionary of properties, like so:
  // {tagname: { ["attributes"|"properties"]: { attribute: type }}}
  v8::Isolate* isolate = script_state->GetIsolate();
  if (!ns.empty())
    return ScriptObject::CreateNull(isolate);

  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Object> top = v8::Object::New(isolate);
  PopulateTypeMapping(script_state, top, GetAttributeTypeVector(),
                      V8String(isolate, "attributes"));
  PopulateTypeMapping(script_state, top, GetPropertyTypeVector(),
                      V8String(isolate, "properties"));
  return ScriptObject(isolate, top);
}

void TrustedTypePolicyFactory::CountTrustedTypeAssignmentError() {
  if (!hadAssignmentError) {
    UseCounter::Count(GetExecutionContext(),
                      WebFeature::kTrustedTypesAssignmentError);
    hadAssignmentError = true;
  }
}

const AtomicString& TrustedTypePolicyFactory::InterfaceName() const {
  return event_target_names::kTrustedTypePolicyFactory;
}

ExecutionContext* TrustedTypePolicyFactory::GetExecutionContext() const {
  return ExecutionContextClient::GetExecutionContext();
}

void TrustedTypePolicyFactory::Trace(Visitor* visitor) const {
  EventTarget::Trace(visitor);
  ExecutionContextClient::Trace(visitor);
  visitor->Trace(world_);
  visitor->Trace(empty_html_);
  visitor->Trace(empty_script_);
  visitor->Trace(policy_map_);
}

// Ensure that the qualified names are constructed on the main thread to avoid
// race conditions in the QualifiedNameCache (crbug.com/503618702).
// static
void TrustedTypePolicyFactory::EagerlyInitializeOnMainThread() {
  DCHECK(IsMainThread());
  GetAttributeTypeVector();
  GetPropertyTypeVector();
}

inline bool FindEventHandlerAttributeInTable(
    const AtomicString& attributeName) {
  return SpecificTrustedType::kScript ==
         FindUnboundAttributeInAttributeTypeVector(GetAttributeTypeVector(),
                                                   attributeName);
}

bool TrustedTypePolicyFactory::IsEventHandlerAttributeName(
    const AtomicString& attributeName) {
  // Check that the "on" prefix indeed filters out only non-event handlers.
  DCHECK(!FindEventHandlerAttributeInTable(attributeName) ||
         attributeName.StartsWithIgnoringAsciiCase("on"));

  return attributeName.StartsWithIgnoringAsciiCase("on") &&
         FindEventHandlerAttributeInTable(attributeName);
}

}  // namespace blink
