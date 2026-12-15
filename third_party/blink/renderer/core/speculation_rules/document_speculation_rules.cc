// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/speculation_rules/document_speculation_rules.h"

#include <algorithm>

#include "base/containers/to_vector.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/safe_conversions.h"
#include "base/state_transitions.h"
#include "net/http/http_no_vary_search_data.h"
#include "services/network/public/mojom/no_vary_search.mojom-blink.h"
#include "third_party/blink/public/common/dom/dom_node_id.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom-shared.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/css/style_rule.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_utilities.h"
#include "third_party/blink/renderer/core/dom/flat_tree_traversal.h"
#include "third_party/blink/renderer/core/dom/shadow_including_tree_order_traversal.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/event_handler_registry.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/anchor_element_utils.h"
#include "third_party/blink/renderer/core/html/html_anchor_element.h"
#include "third_party/blink/renderer/core/html/html_area_element.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/lcp_critical_path_predictor/lcp_critical_path_predictor.h"
#include "third_party/blink/renderer/core/loader/speculation_rule_loader.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/core/speculation_rules/document_rule_predicate.h"
#include "third_party/blink/renderer/core/speculation_rules/speculation_candidate.h"
#include "third_party/blink/renderer/core/speculation_rules/speculation_rules_metrics.h"
#include "third_party/blink/renderer/platform/bindings/script_forbidden_scope.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/scheduler/public/event_loop.h"
#include "third_party/blink/renderer/platform/weborigin/referrer.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/weborigin/security_policy.h"
#include "third_party/blink/renderer/platform/wtf/std_lib_extras.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "url/gurl.h"

namespace blink {

namespace {

// https://wicg.github.io/nav-speculation/prefetch.html#list-of-sufficiently-strict-speculative-navigation-referrer-policies
bool AcceptableReferrerPolicy(const Referrer& referrer,
                              bool is_initially_same_site) {
  // Lax referrer policies are acceptable for same-site. The browser is
  // responsible for aborting in the case of cross-site redirects with lax
  // referrer policies.
  if (is_initially_same_site)
    return true;

  switch (referrer.referrer_policy) {
    case network::mojom::ReferrerPolicy::kAlways:
    case network::mojom::ReferrerPolicy::kNoReferrerWhenDowngrade:
    case network::mojom::ReferrerPolicy::kOrigin:
    case network::mojom::ReferrerPolicy::kOriginWhenCrossOrigin:
      return false;

    case network::mojom::ReferrerPolicy::kNever:
    case network::mojom::ReferrerPolicy::kSameOrigin:
    case network::mojom::ReferrerPolicy::kStrictOrigin:
    case network::mojom::ReferrerPolicy::kStrictOriginWhenCrossOrigin:
      return true;

    case network::mojom::ReferrerPolicy::kDefault:
      NOTREACHED();
  }
}

String SpeculationActionAsString(mojom::blink::SpeculationAction action) {
  switch (action) {
    case mojom::blink::SpeculationAction::kPrefetch:
      return "prefetch";
    case mojom::blink::SpeculationAction::kPrerenderUntilScript:
      return "prerender-until-script";
    case mojom::blink::SpeculationAction::kPrerender:
      return "prerender";
  }
}

String MakeReferrerWarning(mojom::blink::SpeculationAction action,
                           const KURL& url,
                           const Referrer& referrer,
                           bool has_link) {
  const String action_string = SpeculationActionAsString(action);

  const String suggested_fix =
      has_link
          ? StrCat({"A stricter referrer policy may be set using the matched "
                    "link's \"referrerpolicy\" attribute, or it may be set "
                    "specifically for the ",
                    action_string,
                    " request using the \"referrer_policy\" key in the "
                    "speculation rule."})
          : StrCat({"A stricter referrer policy may be set for this specific ",
                    action_string,
                    " request using the \"referrer_policy\" key in the "
                    "speculation rule."});
  constexpr auto kExampleAcceptablePolicy =
      network::mojom::ReferrerPolicy::kStrictOriginWhenCrossOrigin;

  return StrCat(
      {"Ignored attempt to ", action_string, " ", url.ElidedString(),
       " due to unacceptable referrer policy (",
       SecurityPolicy::ReferrerPolicyAsString(referrer.referrer_policy), "). ",
       suggested_fix, " For example, the policy \"",
       SecurityPolicy::ReferrerPolicyAsString(kExampleAcceptablePolicy),
       "\" is sufficiently strict."});
}

// Computes a referrer based on a Speculation Rule, and its URL or the link it
// is matched against. Return std::nullopt if the computed referrer policy is
// not acceptable (see AcceptableReferrerPolicy above).
std::optional<Referrer> GetReferrer(const SpeculationRule* rule,
                                    const SpeculationRuleSet& rule_set,
                                    Document& document,
                                    mojom::blink::SpeculationAction action,
                                    HTMLAnchorElementBase* link,
                                    std::optional<KURL> opt_url) {
  ExecutionContext* execution_context = document.GetExecutionContext();
  DCHECK(link || opt_url);
  network::mojom::ReferrerPolicy referrer_policy;
  if (rule->referrer_policy()) {
    referrer_policy = rule->referrer_policy().value();
  } else if (link && AnchorElementUtils::HasRel(link->GetLinkRelations(),
                                                kRelationNoReferrer)) {
    referrer_policy = network::mojom::ReferrerPolicy::kNever;
    UseCounter::Count(document,
                      WebFeature::kSpeculationRulesUsedLinkReferrerPolicy);
  } else if (link && link->FastHasAttribute(html_names::kReferrerpolicyAttr)) {
    // Override |referrer_policy| with value derived from link's
    // referrerpolicy attribute (if valid).
    bool valid = SecurityPolicy::ReferrerPolicyFromString(
        link->FastGetAttribute(html_names::kReferrerpolicyAttr),
        kSupportReferrerPolicyLegacyKeywords, &referrer_policy);
    if (valid) {
      UseCounter::Count(document,
                        WebFeature::kSpeculationRulesUsedLinkReferrerPolicy);
    } else {
      referrer_policy = execution_context->GetReferrerPolicy();
    }
  } else {
    referrer_policy = execution_context->GetReferrerPolicy();
  }

  String outgoing_referrer = execution_context->OutgoingReferrer();
  KURL url = link ? link->HrefURL() : opt_url.value();
  scoped_refptr<const SecurityOrigin> url_origin = SecurityOrigin::Create(url);
  const bool is_initially_same_site =
      url_origin->IsSameSiteWith(execution_context->GetSecurityOrigin());
  Referrer referrer =
      SecurityPolicy::GenerateReferrer(referrer_policy, url, outgoing_referrer);

  if (!AcceptableReferrerPolicy(referrer, is_initially_same_site)) {
    auto* console_message = MakeGarbageCollected<ConsoleMessage>(
        mojom::blink::ConsoleMessageSource::kOther,
        mojom::blink::ConsoleMessageLevel::kWarning,
        MakeReferrerWarning(action, url, referrer, link));
    Vector<DOMNodeIdType> nodes;
    if (rule_set.source()->GetNodeId()) {
      nodes.push_back(*rule_set.source()->GetNodeId());
    }
    if (link) {
      nodes.push_back(link->GetDomNodeId());
    }
    console_message->SetNodes(document.GetFrame(), std::move(nodes));
    execution_context->AddConsoleMessage(console_message);
    UseCounter::Count(document,
                      WebFeature::kSpeculationRulesRejectedLaxReferrerPolicy);
    return std::nullopt;
  }

  return referrer;
}

// The reason for calling |UpdateSpeculationCandidates| for metrics.
// Currently, this is designed to measure the impact of the project of
// retriggering preloading on BFCache restoration (crbug.com/1449163), so
// other update reasons (such as ruleset insertion/removal etc...) will be
// tentatively classified as |kOther|.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class UpdateSpeculationCandidatesReason {
  kOther = 0,
  kRestoredFromBFCache = 1,
  kMaxValue = kRestoredFromBFCache,
};

// Converts a blink-variant No-Vary-Search hint into net's matcher type. This
// mirrors content's no_vary_search::ParseHttpNoVarySearchDataFromMojom for the
// blink mojom variant.
net::HttpNoVarySearchData ToNetNoVarySearch(
    const network::mojom::blink::NoVarySearchPtr& nvs) {
  const network::mojom::blink::SearchParamsVariancePtr& variance =
      nvs->search_variance;
  auto to_utf8 = [](const String& param) { return param.Utf8(); };
  if (variance->is_vary_params()) {
    return net::HttpNoVarySearchData::CreateFromVaryParams(
        base::ToVector(variance->get_vary_params(), to_utf8),
        nvs->vary_on_key_order);
  }
  return net::HttpNoVarySearchData::CreateFromNoVaryParams(
      base::ToVector(variance->get_no_vary_params(), to_utf8),
      nvs->vary_on_key_order);
}

// Returns true if `candidate` should be enacted for an interaction on
// `interaction_url`: either an exact URL match, or a No-Vary-Search-hint
// match (the candidate declares that the differing query params don't vary
// the response). Mirrors PreloadingDecider's exact +
// EnumerateNoVarySearchMatchedCandidates matching.
bool CandidateMatchesInteractionUrl(const KURL& interaction_url,
                                    const SpeculationCandidate& candidate) {
  if (candidate.url() == interaction_url) {
    return true;
  }
  const network::mojom::blink::NoVarySearchPtr& hint =
      candidate.no_vary_search();
  if (!hint) {
    return false;
  }
  return ToNetNoVarySearch(hint).AreEquivalent(GURL(interaction_url),
                                               GURL(candidate.url()));
}

// Key that buckets candidates by the parts an exact or No-Vary-Search match
// requires to be identical: scheme, host, port and path. Only the query may
// differ under No-Vary-Search, so stripping the query and fragment yields a key
// shared by every candidate that could match a given interaction URL.
String CandidateUrlMatchKey(const KURL& url) {
  KURL key = url;
  key.SetQuery(String());
  key.RemoveFragmentIdentifier();
  return key.GetString();
}

}  // namespace

std::ostream& operator<<(
    std::ostream& o,
    const DocumentSpeculationRules::PendingUpdateState& s) {
  return o << static_cast<unsigned>(s);
}

// static
const char DocumentSpeculationRules::kSupplementName[] =
    "DocumentSpeculationRules";

// static
DocumentSpeculationRules& DocumentSpeculationRules::From(Document& document) {
  if (DocumentSpeculationRules* self = FromIfExists(document))
    return *self;

  auto* self = MakeGarbageCollected<DocumentSpeculationRules>(document);
  ProvideTo(document, self);
  return *self;
}

// static
DocumentSpeculationRules* DocumentSpeculationRules::FromIfExists(
    Document& document) {
  return Supplement::From<DocumentSpeculationRules>(document);
}

std::optional<ModerateViewportHeuristicsParams>
DocumentSpeculationRules::GetModerateViewportHeuristicsParams() const {
  // This is deliberately simplistic: the first rule set that carries a
  // "moderate_viewport_heuristics" object wins, and any such objects on other
  // rule sets are ignored. We intentionally do not attempt to merge or
  // reconcile conflicting params across rule sets.
  //
  // This is acceptable because these controls exist only as an experimentation
  // mechanism behind an origin trial (not a shipping web API), so the added
  // complexity of well-defined multi-rule-set semantics isn't worth it.
  for (const auto& rule_set : rule_sets_) {
    if (rule_set->moderate_viewport_heuristics_params()) {
      return rule_set->moderate_viewport_heuristics_params();
    }
  }
  return std::nullopt;
}

DocumentSpeculationRules::DocumentSpeculationRules(Document& document)
    : Supplement(document), host_(document.GetExecutionContext()) {
  if (!base::FeatureList::IsEnabled(features::kLCPTimingPredictorPrerender2)) {
    return;
  }
  auto* frame = GetSupplementable()->GetFrame();
  if (!frame) {
    return;
  }
  // LCPP is supposed to be attached to outer-most-main-frame only.
  // This matches with the current implementation of prerender2.
  LCPCriticalPathPredictor* lcpp = frame->GetLCPP();
  if (!lcpp) {
    return;
  }
  lcpp->AddLCPPredictedCallback(BindOnce(
      &DocumentSpeculationRules::OnLCPPredicted, WrapPersistent(this)));
}

void DocumentSpeculationRules::OnLCPPredicted(const Element*) {
  CHECK(base::FeatureList::IsEnabled(features::kLCPTimingPredictorPrerender2));
  mojom::blink::SpeculationHost* host = GetHost();
  if (!host) {
    return;
  }
  host->OnLCPPredicted();
}

void DocumentSpeculationRules::AddRuleSet(SpeculationRuleSet* rule_set) {
  SpeculationRulesLoadOutcome outcome = SpeculationRulesLoadOutcome::kSuccess;
  if (rule_set->ShouldReportUMAForError()) {
    if (rule_set->source()->IsFromRequest()) {
      outcome = SpeculationRulesLoadOutcome::kParseErrorFetched;
    } else if (rule_set->source()->IsFromInlineScript()) {
      outcome = SpeculationRulesLoadOutcome::kParseErrorInline;
    } else if (rule_set->source()->IsFromBrowserInjected()) {
      outcome = SpeculationRulesLoadOutcome::kParseErrorBrowserInjected;
    } else {
      NOTREACHED() << "error with unknown rule source";
    }
  } else if (rule_set->source()->IsFromBrowserInjectedAndRespectsOptOut()) {
    // Don't insert browser-injected rule sets that respect the opt-out on pages
    // that have other rules.
    for (const auto& other_rule_set : rule_sets_) {
      if (!other_rule_set->source()->IsFromBrowserInjected()) {
        CountSpeculationRulesLoadOutcome(
            SpeculationRulesLoadOutcome::kAutoSpeculationRulesOptedOut);
        UseCounter::Count(GetSupplementable(),
                          WebFeature::kAutoSpeculationRulesOptedOut);
        return;
      }
    }
  }

  CountSpeculationRulesLoadOutcome(outcome);

  DCHECK(!std::ranges::contains(rule_sets_, rule_set));
  rule_sets_.push_back(rule_set);
  if (rule_set->has_document_rule()) {
    UseCounter::Count(GetSupplementable(),
                      WebFeature::kSpeculationRulesDocumentRules);
    InitializeIfNecessary();
    InvalidateAllLinks();
    if (!rule_set->selectors().empty()) {
      UpdateSelectors();
    }
  }
  if (!wants_pointer_events_ && rule_set->requires_unfiltered_input()) {
    wants_pointer_events_ = true;
    Document& document = *GetSupplementable();
    if (auto* frame = document.GetFrame()) {
      frame->GetEventHandlerRegistry().DidAddEventHandler(
          document, EventHandlerRegistry::kPointerEvent);
    }
  }
  QueueUpdateSpeculationCandidates();

  probe::DidAddSpeculationRuleSet(*GetSupplementable(), *rule_set);

  // Record some use counters about the kinds of actions being proposed.
  if (rule_set->prefetch_rules().size()) {
    UseCounter::Count(GetSupplementable(),
                      rule_set->source()->IsFromBrowserInjected()
                          ? WebFeature::kSpeculationRulesBrowserPrefetchRule
                          : WebFeature::kSpeculationRulesAuthorPrefetchRule);
  }
  if (rule_set->prerender_rules().size()) {
    UseCounter::Count(GetSupplementable(),
                      rule_set->source()->IsFromBrowserInjected()
                          ? WebFeature::kSpeculationRulesBrowserPrerenderRule
                          : WebFeature::kSpeculationRulesAuthorPrerenderRule);
  }

  // If non-browser-injected speculation rules are injected, then remove all
  // opt-out respecting browser-injected speculation rules.
  if (!rule_set->source()->IsFromBrowserInjected()) {
    HeapVector<Member<SpeculationRuleSet>> to_remove;
    for (const auto& other_rule_set : rule_sets_) {
      if (other_rule_set->source()->IsFromBrowserInjectedAndRespectsOptOut()) {
        to_remove.push_back(other_rule_set);
      }
    }

    if (!to_remove.empty()) {
      UseCounter::Count(GetSupplementable(),
                        WebFeature::kAutoSpeculationRulesOptedOut);
      for (const auto& to_remove_rule_set : to_remove) {
        RemoveRuleSet(to_remove_rule_set);
      }
    }
  }
}

void DocumentSpeculationRules::RemoveRuleSet(SpeculationRuleSet* rule_set) {
  auto removed = std::ranges::remove(rule_sets_, rule_set);
  CHECK(!removed.empty()) << "rule set was removed without existing";
  rule_sets_.erase(removed.begin(), removed.end());
  if (rule_set->has_document_rule()) {
    InvalidateAllLinks();
    if (!rule_set->selectors().empty()) {
      UpdateSelectors();
    }
  }
  if (wants_pointer_events_ && rule_set->requires_unfiltered_input() &&
      std::ranges::none_of(rule_sets_,
                           &SpeculationRuleSet::requires_unfiltered_input)) {
    wants_pointer_events_ = false;
    Document& document = *GetSupplementable();
    if (auto* frame = document.GetFrame()) {
      frame->GetEventHandlerRegistry().DidRemoveEventHandler(
          document, EventHandlerRegistry::kPointerEvent);
    }
  }

  // When a rule set is removed, we want to assure that an update including the
  // removal is promptly processed, so that the browser can cancel any activity
  // that is no longer needed. This makes it more predictable when the author
  // can re-add those rules to start a new speculation (to freshen it), rather
  // than continuing an existing one.
  //
  // Since style doesn't necessarily become clean promptly enough for that (a
  // scheduled microtask is what we have in mind), we want style to be forced
  // clean by the deadline, if necessary. This is best-effort; see
  // `UpdateSpeculationCandidatesMicrotask()` for when it can be deferred.
  QueueUpdateSpeculationCandidates(/*force_style_update=*/true);

  probe::DidRemoveSpeculationRuleSet(*GetSupplementable(), *rule_set);
}

void DocumentSpeculationRules::AddSpeculationRuleLoader(
    SpeculationRuleLoader* speculation_rule_loader) {
  speculation_rule_loaders_.insert(speculation_rule_loader);
}

void DocumentSpeculationRules::RemoveSpeculationRuleLoader(
    SpeculationRuleLoader* speculation_rule_loader) {
  speculation_rule_loaders_.erase(speculation_rule_loader);
}

void DocumentSpeculationRules::LinkInserted(HTMLAnchorElementBase* link) {
  if (!initialized_)
    return;

  DCHECK(link->IsLink());
  DCHECK(link->isConnected());
  AddLink(link);
  QueueUpdateSpeculationCandidates();
}

void DocumentSpeculationRules::LinkRemoved(HTMLAnchorElementBase* link) {
  if (!initialized_)
    return;

  DCHECK(link->IsLink());
  RemoveLink(link);
  QueueUpdateSpeculationCandidates();
}

void DocumentSpeculationRules::HrefAttributeChanged(
    HTMLAnchorElementBase* link,
    const AtomicString& old_value,
    const AtomicString& new_value) {
  if (!initialized_)
    return;

  DCHECK_NE(old_value, new_value);
  DCHECK(link->isConnected());

  if (old_value.IsNull())
    AddLink(link);
  else if (new_value.IsNull())
    RemoveLink(link);
  else
    InvalidateLink(link);

  QueueUpdateSpeculationCandidates();
}

void DocumentSpeculationRules::ReferrerPolicyAttributeChanged(
    HTMLAnchorElementBase* link) {
  LinkAttributeChanged(link);
}

void DocumentSpeculationRules::RelAttributeChanged(
    HTMLAnchorElementBase* link) {
  LinkAttributeChanged(link);
}

void DocumentSpeculationRules::TargetAttributeChanged(
    HTMLAnchorElementBase* link) {
  LinkAttributeChanged(link);
}

void DocumentSpeculationRules::DocumentReferrerPolicyChanged() {
  DocumentPropertyChanged();
}

void DocumentSpeculationRules::DocumentBaseURLChanged() {
  if (initialized_)
    InvalidateAllLinks();
  QueueUpdateSpeculationCandidates();
}

void DocumentSpeculationRules::DocumentBaseTargetChanged() {
  DocumentPropertyChanged();
}

void DocumentSpeculationRules::LinkMatchedSelectorsUpdated(
    HTMLAnchorElementBase* link) {
  DCHECK(initialized_);
  InvalidateLink(link);
  QueueUpdateSpeculationCandidates();
}

void DocumentSpeculationRules::LinkGainedOrLostComputedStyle(
    HTMLAnchorElementBase* link) {
  if (!initialized_) {
    return;
  }
  InvalidateLink(link);
  QueueUpdateSpeculationCandidates();
}

void DocumentSpeculationRules::DocumentStyleUpdated() {
  if (pending_update_state_ == PendingUpdateState::kOnNextStyleUpdate) {
    UpdateSpeculationCandidates();
  }
}

void DocumentSpeculationRules::DisplayLockedRootsForceUpdateEnded(
    const HeapVector<Member<Element>>& roots) {
  if (!initialized_) {
    return;
  }

  // If the forced style update returned early without cleaning the tree (e.g.
  // because rendering is throttled or the lifecycle is postponed), style under
  // `roots` was not updated and slot assignments may still be dirty.
  if (GetSupplementable()->NeedsLayoutTreeUpdate()) {
    return;
  }

  // During force update, the links under display-locked roots can by styled
  // and removed from stale_links_. These links shall be added back to
  // stale_links_ when the force update ends. To avoid repeatedly traverse
  // through all the child nodes of these roots, we remove the roots from
  // elements_blocking_child_style_recalc_ and then add them back.
  for (Element* root : roots) {
    elements_blocking_child_style_recalc_.erase(root);
  }
  for (Element* root : roots) {
    if (!root->isConnected()) {
      continue;
    }

    ChildStyleRecalcBlocked(root);
  }
}

void DocumentSpeculationRules::ChildStyleRecalcBlocked(Element* root) {
  if (!initialized_) {
    return;
  }

  CHECK(!GetSupplementable()->IsSlotAssignmentDirty());
  ScriptForbiddenScope forbid_script;

  if (!elements_blocking_child_style_recalc_.insert(root).is_new_entry) {
    return;
  }

  bool queue_update = false;

  Node* node = FlatTreeTraversal::Next(*root, root);
  while (node) {
    if (node->IsLink() && (node->HasTagName(html_names::kATag) ||
                           node->HasTagName(html_names::kAreaTag))) {
      HTMLAnchorElementBase* anchor = To<HTMLAnchorElementBase>(node);
      if (stale_links_.insert(anchor).is_new_entry) {
        InvalidateLink(anchor);
        queue_update = true;
      }
    }

    // If |node| is an element that is already marked as blocking child style
    // recalc, we don't need to traverse its subtree (all of its children should
    // already be accounted for).
    if (auto* element = DynamicTo<Element>(node);
        element && elements_blocking_child_style_recalc_.Contains(element)) {
      node = FlatTreeTraversal::NextSkippingChildren(*node, root);
      continue;
    }

    node = FlatTreeTraversal::Next(*node, root);
  }

  if (queue_update) {
    QueueUpdateSpeculationCandidates();
  }
}

void DocumentSpeculationRules::DidStyleChildren(Element* root) {
  if (!initialized_) {
    return;
  }

  CHECK(!GetSupplementable()->IsSlotAssignmentDirty());
  ScriptForbiddenScope forbid_script;

  if (!elements_blocking_child_style_recalc_.Take(root)) {
    return;
  }

  bool queue_update = false;

  Node* node = FlatTreeTraversal::Next(*root, root);
  while (node) {
    if (node->IsLink() && (node->HasTagName(html_names::kATag) ||
                           node->HasTagName(html_names::kAreaTag))) {
      HTMLAnchorElementBase* anchor = To<HTMLAnchorElementBase>(node);
      if (auto it = stale_links_.find(anchor); it != stale_links_.end()) {
        stale_links_.erase(it);
        InvalidateLink(anchor);
        queue_update = true;
      }
    }

    // If |node| is a display-locked element that is already marked as blocking
    // child style recalc, we don't need to traverse its children.
    if (auto* element = DynamicTo<Element>(node);
        element && elements_blocking_child_style_recalc_.Contains(element)) {
      node = FlatTreeTraversal::NextSkippingChildren(*node, root);
      continue;
    }

    node = FlatTreeTraversal::Next(*node, root);
  }

  if (queue_update) {
    QueueUpdateSpeculationCandidates();
  }
}

void DocumentSpeculationRules::DisplayLockedElementDisconnected(Element* root) {
  elements_blocking_child_style_recalc_.erase(root);
  // Note: We don't queue an update or invalidate any links here because
  // |root|'s children will also be disconnected shortly after this.
}

void DocumentSpeculationRules::DocumentRestoredFromBFCache() {
  first_update_after_restored_from_bfcache_ = true;
  QueueUpdateSpeculationCandidates();
}

void DocumentSpeculationRules::QueueUpdateSpeculationCandidates(
    bool force_style_update) {
  const bool microtask_already_queued = IsMicrotaskQueued();

  bool needs_microtask = true;
  if (force_style_update) {
    SetPendingUpdateState(
        PendingUpdateState::kMicrotaskQueuedWithForcedStyleUpdate);
  } else if (pending_update_state_ == PendingUpdateState::kNoUpdate) {
    SetPendingUpdateState(PendingUpdateState::kMicrotaskQueued);
  } else {
    // An update of some kind is already scheduled, whether on a microtask or
    // the next style update. That's sufficient.
    needs_microtask = false;
  }

  auto* execution_context = GetSupplementable()->GetExecutionContext();
  if (needs_microtask && !microtask_already_queued && execution_context) {
    execution_context->GetAgent()->event_loop()->EnqueueMicrotask(BindOnce(
        &DocumentSpeculationRules::UpdateSpeculationCandidatesMicrotask,
        WrapWeakPersistent(this)));
  }
}

void DocumentSpeculationRules::Trace(Visitor* visitor) const {
  Supplement::Trace(visitor);
  visitor->Trace(rule_sets_);
  visitor->Trace(host_);
  visitor->Trace(speculation_rule_loaders_);
  visitor->Trace(matched_links_);
  visitor->Trace(unmatched_links_);
  visitor->Trace(pending_links_);
  visitor->Trace(stale_links_);
  visitor->Trace(elements_blocking_child_style_recalc_);
  visitor->Trace(selectors_);
  visitor->Trace(sent_candidates_);
  visitor->Trace(activated_candidates_);
}

mojom::blink::SpeculationHost* DocumentSpeculationRules::GetHost() {
  if (!host_.is_bound()) {
    auto* execution_context = GetSupplementable()->GetExecutionContext();
    if (!execution_context)
      return nullptr;
    execution_context->GetBrowserInterfaceBroker().GetInterface(
        host_.BindNewPipeAndPassReceiver(
            execution_context->GetTaskRunner(TaskType::kInternalDefault)));
  }
  return host_.get();
}

bool DocumentSpeculationRules::OnPointerDownHeuristic(const KURL& url) {
  // Mirrors PreloadingDecider::BehaviorConfig::pointer_down_eagerness_.
  Vector<mojom::blink::SpeculationEagerness> eagernesses = {
      mojom::blink::SpeculationEagerness::kConservative,
      mojom::blink::SpeculationEagerness::kModerate};
  if (base::FeatureList::IsEnabled(features::kPreloadingEagerHoverHeuristics)) {
    eagernesses.push_back(mojom::blink::SpeculationEagerness::kEager);
  }
  return EnactMatchingCandidates(
      url, eagernesses, mojom::blink::SpeculationHeuristic::kPointerDown);
}

bool DocumentSpeculationRules::OnHoverHeuristic(
    const KURL& url,
    mojom::blink::SpeculationEagerness triggered_eagerness) {
  // A hover that reaches the `triggered_eagerness` dwell threshold enacts only
  // candidates registered at exactly that eagerness, matching
  // PreloadingDecider::OnPointerHover (which excludes all other eagerness
  // levels for a given hover event).
  return EnactMatchingCandidates(
      url, {triggered_eagerness},
      mojom::blink::SpeculationHeuristic::kPointerHover);
}

bool DocumentSpeculationRules::OnViewportHeuristic(
    const KURL& url,
    mojom::blink::SpeculationEagerness triggered_eagerness) {
  // The moderate/eager viewport heuristics each enact candidates at exactly
  // their eagerness (matching PreloadingDecider's kModerateViewportHeuristic /
  // kEagerViewportHeuristic predictors).
  const mojom::blink::SpeculationHeuristic heuristic =
      triggered_eagerness == mojom::blink::SpeculationEagerness::kEager
          ? mojom::blink::SpeculationHeuristic::kViewportEager
          : mojom::blink::SpeculationHeuristic::kViewportModerate;
  return EnactMatchingCandidates(url, {triggered_eagerness}, heuristic);
}

bool DocumentSpeculationRules::EnactMatchingCandidates(
    const KURL& url,
    const Vector<mojom::blink::SpeculationEagerness>& eagernesses,
    mojom::blink::SpeculationHeuristic heuristic) {
  // `immediate` candidates are enacted when candidates are updated, not via
  // these interaction heuristics, so callers never pass `immediate` here.
  CHECK(!eagernesses.Contains(mojom::blink::SpeculationEagerness::kImmediate));

  mojom::blink::SpeculationHost* host = GetHost();
  if (!host) {
    return false;
  }
  // A heuristic can match several candidates for the same URL (e.g. a
  // `conservative` and a `moderate` rule, both enacted on pointerdown). Enact
  // just one candidate per action, merging the tags of every matching
  // candidate into it (mirroring the browser's
  // GetMergedSpeculationTagsFromSuitableCandidates). Enacting them separately
  // would let the browser dedupe the later attempts and drop their tags.
  struct Enactment {
    mojom::blink::SpeculationAction action;
    wtf_size_t representative;  // Index into `sent_candidates_`.
    Vector<String> tags;        // Union of matching candidates' tags.
  };
  // Only candidates that share the interaction URL's scheme/host/port/path can
  // match, so consult that bucket rather than scanning every sent candidate.
  auto candidates_bucket =
      sent_candidates_by_match_key_.find(CandidateUrlMatchKey(url));
  if (candidates_bucket == sent_candidates_by_match_key_.end()) {
    return false;
  }

  Vector<Enactment> enactments;

  for (wtf_size_t i : candidates_bucket->value) {
    const SpeculationCandidate& candidate = *sent_candidates_[i];
    if (!eagernesses.Contains(candidate.eagerness()) ||
        !CandidateMatchesInteractionUrl(url, candidate)) {
      continue;
    }
    auto it =
        std::ranges::find(enactments, candidate.action(), &Enactment::action);
    if (it == enactments.end()) {
      enactments.push_back(Enactment{candidate.action(), i, candidate.tags()});
      continue;
    }
    // Merge this candidate's tags into the action's enactment.
    for (const String& tag : candidate.tags()) {
      if (!it->tags.Contains(tag)) {
        it->tags.push_back(tag);
      }
    }
  }

  for (Enactment& enactment : enactments) {
    SpeculationCandidate* candidate =
        sent_candidates_[enactment.representative];
    mojom::blink::SpeculationCandidatePtr mojom_candidate =
        candidate->ToMojom();
    mojom_candidate->tags = std::move(enactment.tags);
    host->EnactCandidate(std::move(mojom_candidate), heuristic);
    MarkCandidateActivated(candidate);
  }
  return !enactments.empty();
}

void DocumentSpeculationRules::MarkCandidateActivated(
    SpeculationCandidate* candidate) {
  const bool already_activated =
      std::ranges::any_of(activated_candidates_, [&](const auto& existing) {
        return existing->IsSimilarFromAuthorPerspective(*candidate);
      });
  if (!already_activated) {
    activated_candidates_.push_back(candidate);
  }
}

void DocumentSpeculationRules::UpdateSpeculationCandidatesMicrotask() {
  DCHECK(IsMicrotaskQueued());

  // Wait for style to be clean before proceeding. Or force it, if this update
  // needs to happen promptly.
  Document& document = *GetSupplementable();
  if (document.NeedsLayoutTreeUpdate()) {
    if (pending_update_state_ ==
        PendingUpdateState::kMicrotaskQueuedWithForcedStyleUpdate) {
      document.UpdateStyleAndLayoutTree();
    }

    // `UpdateStyleAndLayoutTree()` can return early without cleaning style if
    // rendering is throttled or the lifecycle is postponed. Running the update
    // on a dirty tree is unsafe, so wait for the next style update in that
    // case as well.
    //
    // Trade-off: even a forced update (e.g. from `RemoveRuleSet()`) is then
    // no longer guaranteed to reach the browser promptly.
    // `DocumentStyleUpdated()` is called only when this document actually
    // recalcs style, so the update stays pending until that happens (or until
    // another forced update is queued) if
    //
    // - this document stays throttled, or
    // - only an ancestor frame was dirty, as `NeedsLayoutTreeUpdate()` also
    //   accounts for ancestor frames.
    //
    // Non-forced updates already behave this way.
    if (document.NeedsLayoutTreeUpdate()) {
      SetPendingUpdateState(PendingUpdateState::kOnNextStyleUpdate);
      return;
    }
  }

  UpdateSpeculationCandidates();
}

void DocumentSpeculationRules::UpdateSpeculationCandidates() {
  Document& document = *GetSupplementable();
  DCHECK_NE(pending_update_state_, PendingUpdateState::kNoUpdate);
  CHECK(!document.NeedsLayoutTreeUpdate());

  // We are actually performing the update below, so mark as no update pending.
  SetPendingUpdateState(PendingUpdateState::kNoUpdate);

  mojom::blink::SpeculationHost* host = GetHost();
  auto* execution_context = document.GetExecutionContext();
  if (!host || !execution_context) {
    return;
  }

  HeapVector<Member<SpeculationCandidate>> candidates;
  auto push_candidates = [&candidates, &document, this](
                             mojom::blink::SpeculationAction action,
                             SpeculationRuleSet* rule_set,
                             const HeapVector<Member<SpeculationRule>>& rules) {
    for (SpeculationRule* rule : rules) {
      for (const KURL& url : rule->urls()) {
        std::optional<Referrer> referrer = GetReferrer(
            rule, *rule_set, document, action, /*link=*/nullptr, url);
        if (!referrer)
          continue;

        // Ensured by `SpeculationRuleSet`.
        CHECK(!rule->target_browsing_context_name_hint() ||
              action == mojom::blink::SpeculationAction::kPrerender ||
              action == mojom::blink::SpeculationAction::kPrerenderUntilScript);
        CHECK(!rule->form_submission() ||
              action == mojom::blink::SpeculationAction::kPrerender ||
              action == mojom::blink::SpeculationAction::kPrerenderUntilScript);
        CHECK(!rule->requires_anonymous_client_ip_when_cross_origin() ||
              action == mojom::blink::SpeculationAction::kPrefetch);

        Vector<String> tags;
        if (rule->rule_tag()) {
          tags.push_back(rule->rule_tag());
        }
        if (rule->ruleset_tag()) {
          tags.push_back(rule->ruleset_tag());
        }
        // Put the default value.
        if (tags.empty()) {
          tags.push_back(g_null_atom);
        } else {
          // Record that the valid tag is specified by the page.
          UseCounter::Count(GetSupplementable(),
                            WebFeature::kSpeculationRulesTags);
        }

        candidates.push_back(MakeGarbageCollected<SpeculationCandidate>(
            url, action, referrer.value(),
            rule->requires_anonymous_client_ip_when_cross_origin(),
            rule->target_browsing_context_name_hint().value_or(
                mojom::blink::SpeculationTargetHint::kNoHint),
            rule->eagerness(), rule->no_vary_search_hint().Clone(),
            rule->injection_type(), std::move(tags), rule_set,
            /*anchor=*/nullptr, rule->form_submission()));
      }
    }
  };

  for (SpeculationRuleSet* rule_set : rule_sets_) {
    push_candidates(mojom::blink::SpeculationAction::kPrefetch, rule_set,
                    rule_set->prefetch_rules());

    push_candidates(mojom::blink::SpeculationAction::kPrerender, rule_set,
                    rule_set->prerender_rules());

    if (RuntimeEnabledFeatures::PrerenderUntilScriptEnabled(
            document.domWindow())) {
      push_candidates(mojom::blink::SpeculationAction::kPrerenderUntilScript,
                      rule_set, rule_set->prerender_until_script_rules());
    }
    // Set the flag to evict the cached data of Session Storage when the
    // document is frozen or unload to avoid reusing old data in the cache
    // after the session storage has been modified by another renderer process.
    // See crbug.com/1215680 for more details.
    LocalFrame* frame = document.GetFrame();
    if (frame && frame->IsMainFrame()) {
      frame->SetEvictCachedSessionStorageOnFreezeOrUnload();
    }
  }

  // Add candidates derived from document rule predicates.
  AddLinkBasedSpeculationCandidates(candidates);

  // Remove candidates for links to fragments in the current document. These are
  // unlikely to be useful to preload, because such navigations are likely to
  // trigger fragment navigation (see
  // |FrameLoader::ShouldPerformFragmentNavigation|).
  // Note that the document's URL is not necessarily the same as the base URL
  // (e,g., when a <base> element is present in the document).
  const KURL& document_url = document.Url();
  auto last = std::ranges::remove_if(candidates, [&](const auto& candidate) {
    const KURL& url = candidate->url();
    return url.HasFragmentIdentifier() &&
           EqualIgnoringFragmentIdentifier(url, document_url);
  });
  candidates.Shrink(
      base::checked_cast<wtf_size_t>(last.begin() - candidates.begin()));

  probe::SpeculationCandidatesUpdated(document, candidates);

  // Accumulate candidates for the SpeculationMeasurement API.
  // Candidates are never removed.
  for (SpeculationCandidate* candidate : candidates) {
    bool already_tracked =
        std::ranges::any_of(sent_candidates_, [&](const auto& existing) {
          return existing->IsSimilarFromAuthorPerspective(*candidate);
        });
    if (!already_tracked) {
      const wtf_size_t index = sent_candidates_.size();
      sent_candidates_.push_back(candidate);
      sent_candidates_by_match_key_
          .insert(CandidateUrlMatchKey(candidate->url()), Vector<wtf_size_t>())
          .stored_value->value.push_back(index);
    }
    // Immediate-eagerness candidates are activated by the browser as soon as
    // they are sent, so the renderer records them as activated immediately.
    // Non-immediate candidates become activated later, when a renderer-side
    // heuristic enacts them (see EnactMatchingCandidates).
    if (candidate->eagerness() ==
        mojom::blink::SpeculationEagerness::kImmediate) {
      MarkCandidateActivated(candidate);
    }
  }

  using SpeculationEagerness = blink::mojom::SpeculationEagerness;
  base::EnumSet<SpeculationEagerness> eagerness_set;

  Vector<mojom::blink::SpeculationCandidatePtr> mojom_candidates;
  mojom_candidates.ReserveInitialCapacity(candidates.size());
  for (SpeculationCandidate* candidate : candidates) {
    auto mojom_candidate = candidate->ToMojom();
    eagerness_set.Put(candidate->eagerness());

    mojom_candidates.push_back(std::move(mojom_candidate));
  }

  host->UpdateSpeculationCandidates(
      std::move(mojom_candidates),
      RuntimeEnabledFeatures::Prerender2CrossOriginIframesEnabled(
          execution_context));

  if (eagerness_set.Has(SpeculationEagerness::kConservative)) {
    UseCounter::Count(document,
                      WebFeature::kSpeculationRulesEagernessConservative);
  }
  if (eagerness_set.Has(SpeculationEagerness::kModerate)) {
    UseCounter::Count(document, WebFeature::kSpeculationRulesEagernessModerate);
  }
  if (eagerness_set.Has(SpeculationEagerness::kEager)) {
    UseCounter::Count(document, WebFeature::kSpeculationRulesEagernessEager);
  }
  if (eagerness_set.Has(SpeculationEagerness::kImmediate)) {
    UseCounter::Count(document,
                      WebFeature::kSpeculationRulesEagernessImmediate);
  }

  base::UmaHistogramEnumeration(
      "Preloading.Experimental.UpdateSpeculationCandidatesReason",
      first_update_after_restored_from_bfcache_
          ? UpdateSpeculationCandidatesReason::kRestoredFromBFCache
          : UpdateSpeculationCandidatesReason::kOther);

  first_update_after_restored_from_bfcache_ = false;
}

void DocumentSpeculationRules::AddLinkBasedSpeculationCandidates(
    HeapVector<Member<SpeculationCandidate>>& candidates) {
  Document& document = *GetSupplementable();
  CHECK(!document.NeedsLayoutTreeUpdate());
  ScriptForbiddenScope forbid_script;

  // Match all the unmatched
  if (!pending_links_.empty()) {
    ExecutionContext* execution_context = document.GetExecutionContext();
    CHECK(execution_context);

    HeapHashSet<Member<HTMLAnchorElementBase>> pending_links;
    pending_links_.swap(pending_links);

    for (HTMLAnchorElementBase* link : pending_links) {
      GCedHeapVector<Member<SpeculationCandidate>>* link_candidates =
          MakeGarbageCollected<GCedHeapVector<Member<SpeculationCandidate>>>();

      const auto push_link_candidates =
          [&link, &link_candidates, &document, this](
              mojom::blink::SpeculationAction action,
              SpeculationRuleSet* rule_set,
              const HeapVector<Member<SpeculationRule>>& speculation_rules) {
            if (!link->HrefURL().ProtocolIsInHttpFamily()) {
              return;
            }

            // We exclude links that don't have a ComputedStyle stored (or have
            // a ComputedStyle only because EnsureComputedStyle was called, and
            // otherwise wouldn't). This corresponds to links that are not in
            // the flat tree or links with a "display: none" inclusive-ancestor.
            if (ComputedStyle::IsNullOrEnsured(link->GetComputedStyle())) {
              return;
            }

            // A default-styled <area> has no box of its own. Judge it by the
            // <img> that uses its <map> instead.
            if (const auto* area = DynamicTo<HTMLAreaElement>(link);
                area && !area->GetLayoutObject() &&
                RuntimeEnabledFeatures::HTMLAreaElementDisplayNoneEnabled()) {
              const HTMLImageElement* image = area->ImageElement();
              if (!image ||
                  ComputedStyle::IsNullOrEnsured(image->GetComputedStyle())) {
                return;
              }
            }

            // Links with display locked ancestors can have a stale
            // ComputedStyle, i.e. a ComputedStyle that wasn't updated during a
            // style update because the element isn't currently being rendered,
            // but is not discarded either. We ignore these links as well.
            // We also check LockedAncestorPreventingStyle here
            // because stale_links_ may not be populated for newly inserted
            // links (AddLink doesn't check for locked ancestors to avoid
            // triggering slot assignment during node insertion).
            if (stale_links_.Contains(link) ||
                DisplayLockUtilities::LockedAncestorPreventingStyle(*link)) {
              return;
            }

            for (SpeculationRule* rule : speculation_rules) {
              if (!rule->predicate()) {
                continue;
              }

              if (!rule->predicate()->Matches(*link)) {
                continue;
              }

              std::optional<Referrer> referrer =
                  GetReferrer(rule, *rule_set, document, action, link,
                              /*opt_url=*/std::nullopt);
              if (!referrer) {
                continue;
              }

              mojom::blink::SpeculationTargetHint target_hint =
                  mojom::blink::SpeculationTargetHint::kNoHint;
              if (action == mojom::blink::SpeculationAction::kPrerender ||
                  action ==
                      mojom::blink::SpeculationAction::kPrerenderUntilScript) {
                if (rule->target_browsing_context_name_hint()) {
                  target_hint =
                      rule->target_browsing_context_name_hint().value();
                } else {
                  // Obtain target hint from the link's target (if specified).
                  target_hint =
                      SpeculationRuleSet::SpeculationTargetHintFromString(
                          link->GetEffectiveTarget());
                }
              }

              Vector<String> tags;
              if (rule->rule_tag()) {
                tags.push_back(rule->rule_tag());
              }

              if (rule->ruleset_tag()) {
                tags.push_back(rule->ruleset_tag());
              }

              // Put the default value.
              if (tags.empty()) {
                tags.push_back(g_null_atom);
              }

              SpeculationCandidate* candidate =
                  MakeGarbageCollected<SpeculationCandidate>(
                      link->HrefURL(), action, referrer.value(),
                      rule->requires_anonymous_client_ip_when_cross_origin(),
                      target_hint, rule->eagerness(),
                      rule->no_vary_search_hint().Clone(),
                      rule->injection_type(), std::move(tags), rule_set, link,
                      rule->form_submission());
              link_candidates->push_back(std::move(candidate));
            }
          };

      for (SpeculationRuleSet* rule_set : rule_sets_) {
        push_link_candidates(mojom::blink::SpeculationAction::kPrefetch,
                             rule_set, rule_set->prefetch_rules());

        push_link_candidates(mojom::blink::SpeculationAction::kPrerender,
                             rule_set, rule_set->prerender_rules());

        if (RuntimeEnabledFeatures::PrerenderUntilScriptEnabled(
                document.domWindow())) {
          push_link_candidates(
              mojom::blink::SpeculationAction::kPrerenderUntilScript, rule_set,
              rule_set->prerender_until_script_rules());
        }
      }

      if (!link_candidates->empty()) {
        matched_links_.Set(link, link_candidates);
      } else {
        unmatched_links_.insert(link);
      }
    }
  }

  for (auto& it : matched_links_) {
    candidates.append_range(*(it.value));
  }
}

void DocumentSpeculationRules::InitializeIfNecessary() {
  if (initialized_)
    return;
  initialized_ = true;
  for (Node& node :
       ShadowIncludingTreeOrderTraversal::DescendantsOf(*GetSupplementable())) {
    if (!node.IsLink())
      continue;
    if (auto* anchor = DynamicTo<HTMLAnchorElementBase>(node)) {
      pending_links_.insert(anchor);
    }
  }
}

void DocumentSpeculationRules::LinkAttributeChanged(
    HTMLAnchorElementBase* link) {
  if (!initialized_) {
    return;
  }
  DCHECK(link->isConnected());
  InvalidateLink(link);
  QueueUpdateSpeculationCandidates();
}

void DocumentSpeculationRules::DocumentPropertyChanged() {
  if (!initialized_) {
    return;
  }
  InvalidateAllLinks();
  QueueUpdateSpeculationCandidates();
}

void DocumentSpeculationRules::AddLink(HTMLAnchorElementBase* link) {
  DCHECK(initialized_);
  DCHECK(link->IsLink());
  DCHECK(!unmatched_links_.Contains(link));
  DCHECK(!matched_links_.Contains(link));
  DCHECK(!pending_links_.Contains(link));
  DCHECK(!stale_links_.Contains(link));

  pending_links_.insert(link);
  // We don't check LockedAncestorPreventingStyle here because this
  // function can be called during node insertion (InsertedInto), at which point
  // slot assignment recalculation is forbidden. The check for display-locked
  // ancestors is done later in AddLinkBasedSpeculationCandidates when we
  // actually process the links.
}

void DocumentSpeculationRules::RemoveLink(HTMLAnchorElementBase* link) {
  DCHECK(initialized_);
  stale_links_.erase(link);

  if (auto it = matched_links_.find(link); it != matched_links_.end()) {
    matched_links_.erase(it);
    DCHECK(!unmatched_links_.Contains(link));
    DCHECK(!pending_links_.Contains(link));
    return;
  }
  // TODO(crbug.com/1371522): Removing a link that doesn't match anything isn't
  // going to change the candidate list, we could skip calling
  // QueueUpdateSpeculationCandidates in this scenario.
  if (auto it = unmatched_links_.find(link); it != unmatched_links_.end()) {
    unmatched_links_.erase(it);
    DCHECK(!pending_links_.Contains(link));
    return;
  }
  auto it = pending_links_.find(link);
  CHECK(it != pending_links_.end());
  pending_links_.erase(it);
}

void DocumentSpeculationRules::InvalidateLink(HTMLAnchorElementBase* link) {
  DCHECK(initialized_);

  pending_links_.insert(link);
  if (auto it = matched_links_.find(link); it != matched_links_.end()) {
    matched_links_.erase(it);
    DCHECK(!unmatched_links_.Contains(link));
    return;
  }
  if (auto it = unmatched_links_.find(link); it != unmatched_links_.end())
    unmatched_links_.erase(it);
}

void DocumentSpeculationRules::InvalidateAllLinks() {
  DCHECK(initialized_);

  for (const auto& it : matched_links_)
    pending_links_.insert(it.key);
  matched_links_.clear();

  for (HTMLAnchorElementBase* link : unmatched_links_) {
    pending_links_.insert(link);
  }
  unmatched_links_.clear();
}

void DocumentSpeculationRules::UpdateSelectors() {
  HeapVector<Member<StyleRule>> selectors;
  for (SpeculationRuleSet* rule_set : rule_sets_) {
    selectors.append_range(rule_set->selectors());
  }

  selectors_ = std::move(selectors);
  GetSupplementable()->GetStyleEngine().DocumentRulesSelectorsChanged();
}

void DocumentSpeculationRules::SetPendingUpdateState(
    PendingUpdateState new_state) {
#if DCHECK_IS_ON()
  // TODO(jbroman): This could use "using enum" once that's allowed.
  using S = PendingUpdateState;
  DEFINE_STATIC_LOCAL(
      base::StateTransitions<S>, transitions,
      ({
          // When there is no update, we can only queue an update.
          {S::kNoUpdate,
           {S::kMicrotaskQueued, S::kMicrotaskQueuedWithForcedStyleUpdate}},
          // When an update is queued, it can complete, get upgraded to forcing
          // style, or need to wait for style (lazily).
          {S::kMicrotaskQueued,
           {S::kNoUpdate, S::kMicrotaskQueuedWithForcedStyleUpdate,
            S::kOnNextStyleUpdate}},
          // When waiting for style, this can complete, or we can realize we
          // need to queue another microtask to force an update, including
          // forcing style, by a predictable moment.
          {S::kOnNextStyleUpdate,
           {S::kNoUpdate, S::kMicrotaskQueuedWithForcedStyleUpdate}},
          // When a microtask with forced style has been queued, it either
          // completes immediately or falls back to waiting for the next style
          // update if forcing style could not clean the tree (e.g. when
          // rendering is throttled).
          {S::kMicrotaskQueuedWithForcedStyleUpdate,
           {S::kNoUpdate, S::kOnNextStyleUpdate}},
      }));
  if (pending_update_state_ != new_state) {
    DCHECK_STATE_TRANSITION(&transitions, pending_update_state_, new_state);
  }
#endif
  pending_update_state_ = new_state;
}

void DocumentSpeculationRules::FlushMojoMessageForTesting() {
  host_.FlushForTesting();
}

}  // namespace blink
