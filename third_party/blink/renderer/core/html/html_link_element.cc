/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2003, 2006, 2007, 2008, 2009, 2010 Apple Inc. All rights
 * reserved.
 * Copyright (C) 2009 Rob Buis (rwlbuis@gmail.com)
 * Copyright (C) 2011 Google Inc. All rights reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 */

#include "third_party/blink/renderer/core/html/html_link_element.h"

#include <optional>
#include <utility>

#include "base/numerics/safe_conversions.h"
#include "base/trace_event/typed_macros.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/public/platform/web_icon_sizes_parser.h"
#include "third_party/blink/public/platform/web_prescient_networking.h"
#include "third_party/blink/renderer/core/core_initializer.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/attribute.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/frame/frame_console.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame_client.h"
#include "third_party/blink/renderer/core/html/link_manifest.h"
#include "third_party/blink/renderer/core/html/link_module_import.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/loader/link_loader.h"
#include "third_party/blink/renderer/core/loader/render_blocking_resource_manager.h"
#include "third_party/blink/renderer/core/origin_trials/origin_trial_context.h"
#include "third_party/blink/renderer/core/scheduler/task_attribution_util.h"
#include "third_party/blink/renderer/core/skeleton/skeleton_loader.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/scheduler/public/task_attribution_info.h"
#include "third_party/blink/renderer/platform/scheduler/public/task_attribution_tracker.h"
#include "third_party/blink/renderer/platform/weborigin/security_policy.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {

HTMLLinkElement::HTMLLinkElement(Document& document,
                                 const CreateElementFlags flags)
    : HTMLElement(html_names::kLinkTag, document),
      link_loader_(MakeGarbageCollected<LinkLoader>(this)),
      sizes_(MakeGarbageCollected<DOMTokenList>(*this, html_names::kSizesAttr)),
      rel_list_(MakeGarbageCollected<RelList>(this)),
      blocking_attribute_(MakeGarbageCollected<BlockingAttribute>(this)),
      created_by_parser_(flags.IsCreatedByParser()) {}

HTMLLinkElement::~HTMLLinkElement() = default;

void HTMLLinkElement::ParseAttribute(
    const AttributeModificationParams& params) {
  const QualifiedName& name = params.name;
  const AtomicString& value = params.new_value;
  if (name == html_names::kRelAttr) {
    // We're about to change the rel attribute. If it was "expect", first remove
    // it from a render blocking list.
    RemoveExpectRenderBlockingLink();

    rel_attribute_ = LinkRelAttribute(value);
    AddExpectRenderBlockingLinkIfNeeded();

    if (rel_attribute_.IsMonetization() &&
        GetDocument().IsInOutermostMainFrame()) {
      // TODO(1031476): The Web Monetization specification is an unofficial
      // draft, available at https://webmonetization.org/specification.html
      // Currently it relies on a <meta> tag but there is an open issue about
      // whether the <link rel="monetization"> should be used instead:
      // https://github.com/interledger/webmonetization.org/issues/19
      // For now, only use counters are implemented in Blink.
      UseCounter::Count(&GetDocument(),
                        WebFeature::kHTMLLinkElementMonetization);
    }
    if (rel_attribute_.IsCanonical() &&
        GetDocument().IsInOutermostMainFrame()) {
      UseCounter::Count(&GetDocument(), WebFeature::kLinkRelCanonical);
    }
    if (rel_attribute_.IsPrivacyPolicy()) {
      UseCounter::Count(&GetDocument(), WebFeature::kLinkRelPrivacyPolicy);
    }
    if (rel_attribute_.IsTermsOfService()) {
      UseCounter::Count(&GetDocument(), WebFeature::kLinkRelTermsOfService);
    }
    if (rel_attribute_.IsFacilitatedPayment() &&
        GetDocument().IsInOutermostMainFrame()) {
      UseCounter::Count(&GetDocument(), WebFeature::kLinkRelFacilitatedPayment);
      MaybeHandlePaymentLink();
    }
    if (rel_attribute_.IsPreconnect()) {
      TRACE_EVENT_INSTANT(
          TRACE_DISABLED_BY_DEFAULT("devtools.timeline"), "LinkPreconnect",
          "data", [&](perfetto::TracedValue context) {
            auto dict = std::move(context).WriteDictionary();
            if (GetDocument().GetFrame()) {
              dict.Add("frame",
                       GetDocument().GetFrame()->GetFrameIdForTracing());
            }
            dict.Add("node_id", GetDomNodeId());
            const KURL& url = GetNonEmptyURLAttribute(html_names::kHrefAttr);
            dict.Add("url", url.GetString());
          });
    }
    if (rel_attribute_.IsLinkPrefetchSkeleton()) {
      HandleSkeletonPrefetchLink();
    }
    rel_list_->DidUpdateAttributeValue(params.old_value, value);
    // We can respond to attribute mutations as usual, per the above code, but
    // the link fetch & processing model must not be re-invoked for idempotent
    // attribute mutations. See https://github.com/whatwg/html/issues/11400.
    if (value == params.old_value &&
        RuntimeEnabledFeatures::HTMLLinkElementAttributeValueChangesEnabled()) {
      return;
    }
    Process();
  } else if (name == html_names::kBlockingAttr) {
    blocking_attribute_->OnAttributeValueChanged(params.old_value, value);
    if (!IsPotentiallyRenderBlocking()) {
      if (GetLinkStyle() && GetLinkStyle()->StyleSheetIsLoading()) {
        GetLinkStyle()->UnblockRenderingForPendingSheet();
      } else if (auto* module_import = GetLinkModuleImport()) {
        module_import->UnblockRenderingForPendingSheet();
      }
    }
    HandleExpectBlockingChanges();
  } else if (name == html_names::kHrefAttr) {
    // Log href attribute before logging resource fetching in process().
    LogUpdateAttributeIfIsolatedWorldAndInDocument("link", params);
    HandleExpectHrefChanges(value);
    MaybeHandlePaymentLink();
    HandleSkeletonPrefetchLink();
    // We can respond to attribute mutations as usual, per the above code, but
    // the link fetch & processing model must not be re-invoked for idempotent
    // attribute mutations. See https://github.com/whatwg/html/issues/11400.
    if (value == params.old_value &&
        RuntimeEnabledFeatures::HTMLLinkElementAttributeValueChangesEnabled()) {
      return;
    }
    Process();
  } else if (name == html_names::kImportAttr &&
             RuntimeEnabledFeatures::ModuleLinkStyleSheetEnabled(
                 GetExecutionContext())) {
    // We can respond to attribute mutations as usual, but the link fetch &
    // processing model must not be re-invoked for idempotent attribute
    // mutations. See https://github.com/whatwg/html/issues/11400.
    if (value == params.old_value &&
        RuntimeEnabledFeatures::HTMLLinkElementAttributeValueChangesEnabled()) {
      return;
    }
    Process();
  } else if (name == html_names::kCrossoriginAttr) {
    // See https://github.com/whatwg/html/pull/11620
    // FIXME(bug 530710321): Do the same for preconnect/prefetch/stylesheet.
    if (!rel_attribute_.IsCompressionDictionary()) {
      return;
    }

    // We can respond to attribute mutations as usual, per the above code, but
    // the link fetch & processing model must not be re-invoked for idempotent
    // attribute mutations. See https://github.com/whatwg/html/issues/11400.
    if (value == params.old_value) {
      return;
    }
    Process();
  } else if (name == html_names::kTypeAttr) {
    type_ = value;
    // We can respond to attribute mutations as usual, per the above code, but
    // the link fetch & processing model must not be re-invoked for idempotent
    // attribute mutations. See https://github.com/whatwg/html/issues/11400.
    if (type_ == params.old_value &&
        RuntimeEnabledFeatures::HTMLLinkElementAttributeValueChangesEnabled()) {
      return;
    }
    Process();
  } else if (name == html_names::kAsAttr) {
    as_ = value;
    // We can respond to attribute mutations as usual, per the above code, but
    // the link fetch & processing model must not be re-invoked for idempotent
    // attribute mutations. See https://github.com/whatwg/html/issues/11400.
    if (as_ == params.old_value &&
        RuntimeEnabledFeatures::HTMLLinkElementAttributeValueChangesEnabled()) {
      return;
    }
    Process();
  } else if (name == html_names::kReferrerpolicyAttr) {
    if (!value.IsNull()) {
      SecurityPolicy::ReferrerPolicyFromString(
          value, kDoNotSupportReferrerPolicyLegacyKeywords, &referrer_policy_);
      UseCounter::Count(GetDocument(),
                        WebFeature::kHTMLLinkElementReferrerPolicyAttribute);
    }
  } else if (name == html_names::kSizesAttr) {
    sizes_->DidUpdateAttributeValue(params.old_value, value);
    std::vector<gfx::Size> web_icon_sizes =
        WebIconSizesParser::ParseIconSizes(value);
    icon_sizes_.resize(base::checked_cast<wtf_size_t>(web_icon_sizes.size()));
    for (wtf_size_t i = 0; i < icon_sizes_.size(); ++i)
      icon_sizes_[i] = web_icon_sizes[i];
    Process();
  } else if (name == html_names::kMediaAttr) {
    media_ = value.ToAsciiLower();
    HandleExpectMediaChanges();
    // We can respond to attribute mutations as usual, per the above code, but
    // the link fetch & processing model must not be re-invoked for idempotent
    // attribute mutations. See https://github.com/whatwg/html/issues/11400.
    if (media_ == params.old_value &&
        RuntimeEnabledFeatures::HTMLLinkElementAttributeValueChangesEnabled()) {
      return;
    }
    Process(LinkLoadParameters::Reason::kMediaChange);
  } else if (name == html_names::kIntegrityAttr) {
    integrity_ = value;
  } else if (name == html_names::kFetchpriorityAttr) {
    UseCounter::Count(GetDocument(), WebFeature::kPriorityHints);
    fetch_priority_hint_ = value;
  } else if (name == html_names::kDisabledAttr) {
    UseCounter::Count(GetDocument(), WebFeature::kHTMLLinkElementDisabled);
    if (params.reason == AttributeModificationReason::kByParser) {
      UseCounter::Count(GetDocument(),
                        WebFeature::kHTMLLinkElementDisabledByParser);
    }
    const DisabledState old_disabled_state = disabled_state_;
    disabled_state_ = value.IsNull() ? DisabledState::kEnabledViaScript
                                     : DisabledState::kDisabled;
    if (old_disabled_state == disabled_state_) {
      return;
    }
    if (LinkStyle* link = GetLinkStyle()) {
      link->DisabledStateChanged(old_disabled_state ==
                                 DisabledState::kDisabled);
    } else if (auto* module_import = GetLinkModuleImport()) {
      module_import->DisabledStateChanged();
    }
  } else {
    if (name == html_names::kTitleAttr) {
      if (LinkStyle* link = GetLinkStyle())
        link->SetSheetTitle(value);
    }

    HTMLElement::ParseAttribute(params);
  }
}

bool HTMLLinkElement::ShouldLoadLink() {
  // Common case: We should load <link> on document that will be rendered.
  if (!InActiveDocument()) {
    // Handle rare cases.

    if (!isConnected())
      return false;

    // Load:
    // - <link> tags for stylesheets regardless of its document state
    //   (TODO: document why this is the case. kouhei@ doesn't know.)
    if (!rel_attribute_.IsStyleSheet())
      return false;
  }

  // We don't load links for the rel=expect, since that's just an expectation of
  // parsing of some other element on the page.
  if (rel_attribute_.IsExpect()) {
    return false;
  }

  // Module stylesheet links resolve `import` as a module specifier (which may
  // be a bare specifier), so the classic dangling-markup check does not apply.
  if (IsModuleStyleSheetLink()) {
    return true;
  }

  const KURL& href = GetNonEmptyURLAttribute(html_names::kHrefAttr);
  return !href.PotentiallyDanglingMarkup();
}

bool HTMLLinkElement::IsLinkCreatedByParser() {
  return IsCreatedByParser();
}

bool HTMLLinkElement::LoadLink(const LinkLoadParameters& params) {
  bool result = link_loader_->LoadLink(params, GetDocument());
  // Save the current task state to restore for load/error events. For
  // efficiency, constrain to links inserted after initial load, since those
  // will have a null context anyway.
  // Note: This method doesn't initiate the load for stylesheets (it handles
  // prelaods, etc.), but it is called by `LinkStyle` before `LoadStyleSheet()`,
  // so just capture the state here.
  if (result && !IsCreatedByParser()) {
    load_initiator_task_state_ =
        CaptureCurrentTaskState(GetDocument().GetExecutionContext());
  }
  return result;
}

void HTMLLinkElement::LoadStylesheet(const LinkLoadParameters& params,
                                     const TextEncoding& charset,
                                     FetchParameters::DeferOption defer_option,
                                     ResourceClient* link_client,
                                     RenderBlockingBehavior render_blocking) {
  return link_loader_->LoadStylesheet(params, localName(), charset,
                                      defer_option, GetDocument(), link_client,
                                      render_blocking);
}

LinkResource* HTMLLinkElement::LinkResourceToProcess() {
  if (!ShouldLoadLink()) {
    // If we shouldn't load the link, but the link is already of type
    // LinkType::kStyle and has a stylesheet loaded, it is because the
    // rel attribute is modified and we need to process it to remove
    // the sheet from the style engine and do style recalculation.
    if (GetLinkStyle() && GetLinkStyle()->HasSheet())
      return GetLinkStyle();
    return nullptr;
  }

  if (IsModuleStyleSheetLink()) {
    if (link_ && !GetLinkModuleImport()) {
      if (LinkStyle* style = GetLinkStyle()) {
        style->Reset();
        link_loader_->Abort();
        load_initiator_task_state_ = nullptr;
      } else if (link_->GetType() == LinkResource::kManifest) {
        link_->OwnerRemoved();
      }
      link_ = nullptr;
    }
  } else if (auto* module_import = GetLinkModuleImport()) {
    module_import->Reset();
    link_ = nullptr;
  }
  if (!link_) {
    if (IsModuleStyleSheetLink()) {
      link_ = MakeGarbageCollected<LinkModuleImport>(this);
    } else if (rel_attribute_.IsManifest()) {
      link_ = MakeGarbageCollected<LinkManifest>(this);
    } else {
      link_ = MakeGarbageCollected<LinkStyle>(this);
    }
  }

  return link_.Get();
}

LinkResource* HTMLLinkElement::GetStyleSheetResource() const {
  if (LinkStyle* style = GetLinkStyle()) {
    return style;
  }
  return GetLinkModuleImport();
}

LinkStyle* HTMLLinkElement::GetLinkStyle() const {
  if (!link_ || link_->GetType() != LinkResource::kStyle)
    return nullptr;
  return static_cast<LinkStyle*>(link_.Get());
}

LinkModuleImport* HTMLLinkElement::GetLinkModuleImport() const {
  if (!link_ || link_->GetType() != LinkResource::kStyleModule) {
    return nullptr;
  }
  CHECK(RuntimeEnabledFeatures::ModuleLinkStyleSheetEnabled(
      GetExecutionContext()));
  return static_cast<LinkModuleImport*>(link_.Get());
}

void HTMLLinkElement::Process(LinkLoadParameters::Reason reason) {
  if (LinkResource* link = LinkResourceToProcess()) {
    link->Process(reason);
  } else if (auto* module_import = GetLinkModuleImport()) {
    module_import->Reset();
  }
}

Node::InsertionNotificationRequest HTMLLinkElement::InsertedInto(
    ContainerNode& insertion_point) {
  HTMLElement::InsertedInto(insertion_point);
  LogAddElementIfIsolatedWorldAndInDocument("link", html_names::kRelAttr,
                                            html_names::kHrefAttr);
  if (!insertion_point.isConnected())
    return kInsertionDone;
  DCHECK(isConnected());

  MaybeHandlePaymentLink();
  HandleSkeletonPrefetchLink();

  GetDocument().GetStyleEngine().AddStyleSheetCandidateNode(*this);

  if (!ShouldLoadLink() && IsInShadowTree()) {
    String message = "HTML element <link> is ignored in shadow tree.";
    GetDocument().AddConsoleMessage(MakeGarbageCollected<ConsoleMessage>(
        mojom::ConsoleMessageSource::kJavaScript,
        mojom::ConsoleMessageLevel::kWarning, message));
    return kInsertionDone;
  }

  Process();

  if (link_)
    link_->OwnerInserted();

  AddExpectRenderBlockingLinkIfNeeded();
  return kInsertionDone;
}

void HTMLLinkElement::RemovedFrom(ContainerNode& insertion_point) {
  // Store the result of isConnected() here before Node::removedFrom(..) clears
  // the flags.
  bool was_connected = isConnected();
  HTMLElement::RemovedFrom(insertion_point);
  if (!insertion_point.isConnected()) {
    return;
  }
  if (IsInAtomicMoveSubtree()) {
    if (was_connected) {
      GetDocument().GetStyleEngine().RemoveStyleSheetCandidateNode(
          *this, insertion_point);
    }
    return;
  }

  link_loader_->Abort();
  load_initiator_task_state_ = nullptr;

  if (!was_connected) {
    DCHECK(!GetLinkStyle() || !GetLinkStyle()->HasSheet());
    return;
  }
  GetDocument().GetStyleEngine().RemoveStyleSheetCandidateNode(*this,
                                                               insertion_point);
  if (link_)
    link_->OwnerRemoved();

  RemoveExpectRenderBlockingLink();
}

void HTMLLinkElement::FinishParsingChildren() {
  created_by_parser_ = false;
  HTMLElement::FinishParsingChildren();
}

bool HTMLLinkElement::HasActivationBehavior() const {
  // TODO(tkent): Implement activation behavior. crbug.com/422732.
  return false;
}

bool HTMLLinkElement::StyleSheetIsLoading() const {
  const LinkResource* resource = GetStyleSheetResource();
  return resource && resource->StyleSheetIsLoading();
}

CSSStyleSheet* HTMLLinkElement::sheet() const {
  const LinkResource* resource = GetStyleSheetResource();
  return resource ? resource->Sheet() : nullptr;
}

bool HTMLLinkElement::IsDisabled() const {
  return disabled_state_ == DisabledState::kDisabled;
}

bool HTMLLinkElement::IsEnabledViaScript() const {
  return disabled_state_ == DisabledState::kEnabledViaScript;
}

bool HTMLLinkElement::HasStyleModuleResource() const {
  return GetLinkModuleImport();
}

const MediaQuerySet* HTMLLinkElement::ModuleStyleSheetMediaQueries() const {
  const auto* module = GetLinkModuleImport();
  return module ? module->MediaQueries() : nullptr;
}

bool HTMLLinkElement::IsModuleStyleSheetLink() const {
  return RuntimeEnabledFeatures::ModuleLinkStyleSheetEnabled(
             GetExecutionContext()) &&
         rel_attribute_.IsStyleSheet() &&
         FastHasAttribute(html_names::kImportAttr);
}

void HTMLLinkElement::LinkLoaded() {
  DispatchEventWithTaskState(event_type_names::kLoad,
                             TakeLoadInitiatorTaskState());
}

void HTMLLinkElement::LinkLoadingErrored() {
  DispatchEventWithTaskState(event_type_names::kError,
                             TakeLoadInitiatorTaskState());
}

void HTMLLinkElement::DispatchEventWithTaskState(
    const AtomicString& type,
    scheduler::TaskAttributionInfo* task_state) {
  if (rel_attribute_.IsLinkPrefetch()) {
    if (type == event_type_names::kLoad) {
      UseCounter::Count(GetDocument(), WebFeature::kLinkPrefetchLoadEvent);
    } else if (type == event_type_names::kError) {
      UseCounter::Count(GetDocument(), WebFeature::kLinkPrefetchErrorEvent);
    }
  }
  std::optional<scheduler::TaskAttributionTracker::TaskScope> task_scope(
      SetCurrentTaskStateIfTopLevel(task_state,
                                    GetDocument().GetExecutionContext(),
                                    TaskScopeType::kMiscEvent));
  DispatchEvent(*Event::Create(type));
}

bool HTMLLinkElement::SheetLoaded() {
  DCHECK(GetLinkStyle());
  return GetLinkStyle()->SheetLoaded();
}

void HTMLLinkElement::NotifyLoadedSheetAndAllCriticalSubresources(
    LoadedSheetErrorStatus error_status) {
  DCHECK(GetLinkStyle());
  GetLinkStyle()->NotifyLoadedSheetAndAllCriticalSubresources(error_status);
}

void HTMLLinkElement::DispatchPendingEvent(
    std::unique_ptr<IncrementLoadEventDelayCount> count,
    std::optional<bool> loaded,
    LinkResource* event_source,
    scheduler::TaskAttributionInfo* task_state) {
  if (!loaded.has_value()) {
    // Classic links retain their originating resource's dispatch-time result.
    CHECK(event_source);
    CHECK_EQ(event_source->GetType(), LinkResource::kStyle);
    loaded = event_source->HasLoaded();
  }
  DispatchEventWithTaskState(
      *loaded ? event_type_names::kLoad : event_type_names::kError, task_state);

  // Checks Document's load event synchronously here for performance.
  // This is safe because dispatchPendingEvent() is called asynchronously.
  count->ClearAndCheckLoadEvent();
}

void HTMLLinkElement::ScheduleEvent(std::optional<bool> loaded) {
  // Module links supply the completion's outcome so removing or reprocessing
  // the link cannot change the queued event.
  CHECK(loaded.has_value() || link_);
  GetDocument()
      .GetTaskRunner(TaskType::kDOMManipulation)
      ->PostTask(
          FROM_HERE,
          BindOnce(
              &HTMLLinkElement::DispatchPendingEvent, WrapPersistent(this),
              std::make_unique<IncrementLoadEventDelayCount>(GetDocument()),
              loaded,
              WrapPersistent(loaded.has_value() ? nullptr : link_.Get()),
              WrapPersistent(TakeLoadInitiatorTaskState())));
}

void HTMLLinkElement::SetToPendingState() {
  DCHECK(GetLinkStyle());
  GetLinkStyle()->SetToPendingState();
}

bool HTMLLinkElement::IsPotentiallyRenderBlocking() const {
  return blocking_attribute_->HasRenderToken() ||
         (IsCreatedByParser() && rel_attribute_.IsStyleSheet());
}

bool HTMLLinkElement::IsURLAttribute(const Attribute& attribute) const {
  return attribute.GetName().LocalName() == html_names::kHrefAttr ||
         HTMLElement::IsURLAttribute(attribute);
}

bool HTMLLinkElement::HasLegalLinkAttribute(const QualifiedName& name) const {
  return name == html_names::kHrefAttr ||
         HTMLElement::HasLegalLinkAttribute(name);
}

KURL HTMLLinkElement::Href() const {
  const String& url = FastGetAttribute(html_names::kHrefAttr);
  if (url.empty())
    return KURL();
  return GetDocument().CompleteURL(url);
}

const AtomicString& HTMLLinkElement::Rel() const {
  return FastGetAttribute(html_names::kRelAttr);
}

const AtomicString& HTMLLinkElement::GetType() const {
  return FastGetAttribute(html_names::kTypeAttr);
}

bool HTMLLinkElement::Async() const {
  return FastHasAttribute(html_names::kAsyncAttr);
}

mojom::blink::FaviconIconType HTMLLinkElement::GetIconType() const {
  return rel_attribute_.GetIconType();
}

const Vector<gfx::Size>& HTMLLinkElement::IconSizes() const {
  return icon_sizes_;
}

DOMTokenList* HTMLLinkElement::sizes() const {
  return sizes_.Get();
}

void HTMLLinkElement::Trace(Visitor* visitor) const {
  visitor->Trace(link_);
  visitor->Trace(sizes_);
  visitor->Trace(link_loader_);
  visitor->Trace(rel_list_);
  visitor->Trace(blocking_attribute_);
  visitor->Trace(load_initiator_task_state_);
  HTMLElement::Trace(visitor);
  LinkLoaderClient::Trace(visitor);
}

void HTMLLinkElement::HandleExpectBlockingChanges() {
  if (!rel_attribute_.IsExpect()) {
    return;
  }

  if (blocking_attribute_->HasRenderToken()) {
    AddExpectRenderBlockingLinkIfNeeded();
  } else {
    RemoveExpectRenderBlockingLink();
  }
}

void HTMLLinkElement::HandleExpectHrefChanges(const String& new_value) {
  if (!rel_attribute_.IsExpect()) {
    return;
  }

  RemoveExpectRenderBlockingLink();
  AddExpectRenderBlockingLinkIfNeeded(new_value);
}

bool HTMLLinkElement::MediaQueryMatches() const {
  if (LocalFrame* frame = GetDocument().GetFrame(); frame && !media_.empty()) {
    auto* media_queries =
        MediaQuerySet::Create(media_, GetDocument().GetExecutionContext());
    MediaQueryEvaluator* evaluator =
        MakeGarbageCollected<MediaQueryEvaluator>(frame);
    return evaluator->Eval(*media_queries);
  }
  return true;
}

void HTMLLinkElement::HandleExpectMediaChanges() {
  if (!rel_attribute_.IsExpect()) {
    return;
  }

  if (MediaQueryMatches()) {
    AddExpectRenderBlockingLinkIfNeeded(String(),
                                        /*media_known_to_match=*/true);
  } else {
    RemoveExpectRenderBlockingLink();
  }
}

void HTMLLinkElement::RemoveExpectRenderBlockingLink() {
  if (!rel_attribute_.IsExpect()) {
    return;
  }

  if (auto* render_blocking_resource_manager =
          GetDocument().GetRenderBlockingResourceManager()) {
    render_blocking_resource_manager->RemovePendingParsingElementLink(this);
  }
}

AtomicString HTMLLinkElement::ParseSameDocumentIdFromHref(const String& href) {
  String actual_href =
      href.IsNull() ? FastGetAttribute(html_names::kHrefAttr) : href;
  if (actual_href.empty()) {
    return g_null_atom;
  }

  KURL url = GetDocument().CompleteURL(actual_href);
  if (!url.HasFragmentIdentifier()) {
    return g_null_atom;
  }

  return EqualIgnoringFragmentIdentifier(url, GetDocument().Url())
             ? AtomicString(url.FragmentIdentifier())
             : g_null_atom;
}

void HTMLLinkElement::AddExpectRenderBlockingLinkIfNeeded(
    const String& href,
    bool media_known_to_match) {
  if (!rel_attribute_.IsExpect()) {
    return;
  }

  UseCounter::CountWebDXFeature(&GetDocument(), WebDXFeature::kLinkRelExpect);

  bool media_matches = media_known_to_match || MediaQueryMatches();
  if (!media_matches || !blocking_attribute_->HasRenderToken() ||
      !isConnected()) {
    return;
  }

  if (auto* render_blocking_resource_manager =
          GetDocument().GetRenderBlockingResourceManager()) {
    render_blocking_resource_manager->AddPendingParsingElementLink(
        ParseSameDocumentIdFromHref(href), this);
  }
}

void HTMLLinkElement::MaybeHandlePaymentLink() {
#if BUILDFLAG(IS_ANDROID)
  KURL payment_link = GetNonEmptyURLAttribute(html_names::kHrefAttr);
  if (rel_attribute_.IsFacilitatedPayment() && !payment_link.IsEmpty() &&
      isConnected() && GetDocument().IsInOutermostMainFrame() &&
      RuntimeEnabledFeatures::PaymentLinkDetectionEnabled()) {
    GetDocument().HandlePaymentLink(payment_link);
  }
#endif
}

void HTMLLinkElement::HandleSkeletonPrefetchLink() {
  if (!RuntimeEnabledFeatures::DeclarativeSkeletonsEnabled()) {
    return;
  }
  KURL skeleton_prefetch_link = GetNonEmptyURLAttribute(html_names::kHrefAttr);
  if (rel_attribute_.IsLinkPrefetchSkeleton() &&
      !skeleton_prefetch_link.IsEmpty() && isConnected()) {
    SkeletonLoader::Ensure(GetDocument())
        .AddSkeletonPrefetchLink(skeleton_prefetch_link);
  }
}

}  // namespace blink
