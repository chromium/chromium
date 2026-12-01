// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/loader/render_blocking_resource_manager.h"

#include "third_party/blink/renderer/core/css/font_face.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/id_target_observer.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/html/html_document.h"
#include "third_party/blink/renderer/core/html/html_frame_owner_element.h"
#include "third_party/blink/renderer/core/html/html_link_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/loader/document_loader.h"
#include "third_party/blink/renderer/core/loader/pending_link_preload.h"
#include "third_party/blink/renderer/core/script/script_element_base.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"

namespace blink {

namespace {

class ImperativeFontLoadFinishedCallback final
    : public GarbageCollected<ImperativeFontLoadFinishedCallback>,
      public FontFace::LoadFontCallback {
 public:
  explicit ImperativeFontLoadFinishedCallback(Document& document)
      : document_(document) {}
  ~ImperativeFontLoadFinishedCallback() final = default;

  void Trace(Visitor* visitor) const final {
    visitor->Trace(document_);
    FontFace::LoadFontCallback::Trace(visitor);
  }

 private:
  void NotifyLoaded(FontFace*) final {
    DCHECK(document_->GetRenderBlockingResourceManager());
    document_->GetRenderBlockingResourceManager()
        ->RemoveImperativeFontLoading();
  }

  void NotifyError(FontFace*) final {
    DCHECK(document_->GetRenderBlockingResourceManager());
    document_->GetRenderBlockingResourceManager()
        ->RemoveImperativeFontLoading();
  }

  Member<Document> document_;
};

}  // namespace

class RenderBlockingResourceManager::PendingExpectLink final
    : public GarbageCollected<PendingExpectLink> {
 public:
  PendingExpectLink(RenderBlockingResourceManager& manager,
                    Document& document,
                    const HTMLLinkElement& link,
                    const AtomicString& fragment)
      : fragment_(fragment) {
    if (fragment_.empty()) {
      return;
    }
    // Mirror steps 3-6 of "the indicated part of the document" in
    // TreeScope::FindAnchor(), which tries the raw fragment first (except in
    // SVG documents) and then falls back to the UTF-8 percent-decoded
    // fragment:
    // https://html.spec.whatwg.org/C/#the-indicated-part-of-the-document
    decoded_fragment_ =
        AtomicString(DecodeUrlEscapeSequences(fragment_, DecodeUrlMode::kUtf8));
    IdTargetObserverRegistry& registry =
        document.EnsureIdTargetObserverRegistry();
    if (!document.IsSVGDocument()) {
      raw_observer_ =
          MakeGarbageCollected<IdObserver>(registry, fragment_, manager, link);
    }
    if (!decoded_fragment_.empty() &&
        (document.IsSVGDocument() || decoded_fragment_ != fragment_)) {
      decoded_observer_ = MakeGarbageCollected<IdObserver>(
          registry, decoded_fragment_, manager, link);
    }
  }

  const AtomicString& Fragment() const { return fragment_; }

  bool MayMatch(const Document& document, const Element& element) const {
    if (fragment_.empty()) {
      return false;
    }
    return (!document.IsSVGDocument() &&
            document.ElementMatchesAnchorName(element, fragment_)) ||
           (!decoded_fragment_.empty() &&
            document.ElementMatchesAnchorName(element, decoded_fragment_));
  }

  bool MayMatchAnchorName(const Document& document,
                          const AtomicString& anchor_name) const {
    if (fragment_.empty() || anchor_name.empty()) {
      return false;
    }
    return (!document.IsSVGDocument() &&
            document.AnchorNameMatches(anchor_name, fragment_)) ||
           (!decoded_fragment_.empty() &&
            document.AnchorNameMatches(anchor_name, decoded_fragment_));
  }

  void Unregister() {
    if (raw_observer_) {
      raw_observer_->Unregister();
      raw_observer_ = nullptr;
    }
    if (decoded_observer_) {
      decoded_observer_->Unregister();
      decoded_observer_ = nullptr;
    }
  }

  void Trace(Visitor* visitor) const {
    visitor->Trace(raw_observer_);
    visitor->Trace(decoded_observer_);
  }

 private:
  class IdObserver final : public IdTargetObserver {
   public:
    IdObserver(IdTargetObserverRegistry& registry,
               const AtomicString& id,
               RenderBlockingResourceManager& manager,
               const HTMLLinkElement& link)
        : IdTargetObserver(registry, id), manager_(manager), link_(link) {}

    void IdTargetChanged() override {
      if (link_) {
        manager_->TryResolvePendingExpectLink(*link_);
      }
    }

    void Trace(Visitor* visitor) const override {
      visitor->Trace(manager_);
      visitor->Trace(link_);
      IdTargetObserver::Trace(visitor);
    }

   private:
    Member<RenderBlockingResourceManager> manager_;
    WeakMember<const HTMLLinkElement> link_;
  };

  AtomicString fragment_;
  AtomicString decoded_fragment_;
  Member<IdObserver> raw_observer_;
  Member<IdObserver> decoded_observer_;
};

RenderBlockingResourceManager::RenderBlockingResourceManager(Document& document)
    : document_(document),
      font_preload_max_blocking_timer_(
          document.GetTaskRunner(TaskType::kInternalFrameLifecycleControl),
          this,
          &RenderBlockingResourceManager::FontPreloadingTimerFired),
      font_preload_max_fcp_delay_timer_(
          document.GetTaskRunner(TaskType::kInternalFrameLifecycleControl),
          this,
          &RenderBlockingResourceManager::FontPreloadingTimerFired) {}

void RenderBlockingResourceManager::AddPendingFontPreload(
    const PendingLinkPreload& link) {
  if (font_preload_timer_has_fired_ || document_->body()) {
    return;
  }

  pending_font_preloads_.insert(&link);
  EnsureStartFontPreloadMaxBlockingTimer();
}

void RenderBlockingResourceManager::AddImperativeFontLoading(
    FontFace* font_face) {
  if (font_face->LoadStatus() != FontFace::kLoading)
    return;

  if (font_preload_timer_has_fired_ || document_->body())
    return;

  ImperativeFontLoadFinishedCallback* callback =
      MakeGarbageCollected<ImperativeFontLoadFinishedCallback>(*document_);
  font_face->AddCallback(callback);
  ++imperative_font_loading_count_;
  EnsureStartFontPreloadMaxBlockingTimer();
}

void RenderBlockingResourceManager::RemovePendingFontPreload(
    const PendingLinkPreload& link) {
  auto iter = pending_font_preloads_.find(&link);
  if (iter == pending_font_preloads_.end()) {
    return;
  }
  pending_font_preloads_.erase(iter);
  RenderBlockingResourceUnblocked();
}

void RenderBlockingResourceManager::RemoveImperativeFontLoading() {
  if (font_preload_timer_has_fired_)
    return;
  DCHECK(imperative_font_loading_count_);
  --imperative_font_loading_count_;
  RenderBlockingResourceUnblocked();
}

void RenderBlockingResourceManager::EnsureStartFontPreloadMaxBlockingTimer() {
  if (font_preload_timer_has_fired_ ||
      font_preload_max_blocking_timer_.IsActive()) {
    return;
  }
  base::TimeDelta timeout =
      document_->Loader()->RemainingTimeToRenderBlockingFontMaxBlockingTime();
  font_preload_max_blocking_timer_.StartOneShot(timeout, FROM_HERE);
}

void RenderBlockingResourceManager::FontPreloadingTimerFired(TimerBase*) {
  if (font_preload_timer_has_fired_) {
    return;
  }
  font_preload_timer_has_fired_ = true;
  pending_font_preloads_.clear();
  imperative_font_loading_count_ = 0;
  document_->RenderBlockingResourceUnblocked();
}

void RenderBlockingResourceManager::AddPendingParsingElementLink(
    const AtomicString& fragment,
    const HTMLLinkElement* link) {
  CHECK(link);

  // We can only add render-blocking links until the body element is inserted,
  // and only when href resolves to a same-document URL with a fragment. Note
  // that href="#" yields an empty (non-null) fragment, which resolves to the
  // Document node rather than an Element and blocks until parsing stops.
  if (document_->body() || fragment.IsNull()) {
    return;
  }

  // An element that is already complete, e.g. one inserted by script before
  // the link, will not be reported again, so check for it now.
  if (FindParsedTargetElementAndCountUse(fragment)) {
    return;
  }

  if (auto it = pending_expect_links_.find(link);
      it != pending_expect_links_.end()) {
    it->value->Unregister();
    pending_expect_links_.erase(it);
  }

  pending_expect_links_.Set(link, MakeGarbageCollected<PendingExpectLink>(
                                      *this, *document_, *link, fragment));
  document_->SetHasRenderBlockingExpectLinkElements(true);
}

bool RenderBlockingResourceManager::FindParsedTargetElementAndCountUse(
    const AtomicString& fragment) {
  if (fragment.empty()) {
    return false;
  }
  // Resolve via FindAnchor() so duplicate IDs/names in tree order, ID
  // precedence over <a name>, and raw-fragment precedence over percent-decoded
  // fragments are respected. FindAnchor() only finds elements in the document
  // tree (not in shadow trees) and returns the Document itself for the top of
  // the document.
  const auto* target = DynamicTo<Element>(document_->FindAnchor(fragment));
  if (!target || !target->IsFinishedParsingChildren()) {
    return false;
  }
  if (IsA<HTMLFrameOwnerElement>(*target)) {
    document_->CountUse(
        WebFeature::kRenderBlockingAttributeTargetingFrameOwner);
  }
  return true;
}

void RenderBlockingResourceManager::TryResolvePendingExpectLink(
    const HTMLLinkElement& link) {
  auto it = pending_expect_links_.find(&link);
  if (it == pending_expect_links_.end()) {
    return;
  }
  if (!FindParsedTargetElementAndCountUse(it->value->Fragment())) {
    return;
  }
  it->value->Unregister();
  pending_expect_links_.erase(it);
  if (pending_expect_links_.empty()) {
    OnPendingExpectLinksEmpty();
  }
}

void RenderBlockingResourceManager::ReevaluatePendingExpectLinksForElement(
    const Element& element) {
  if (pending_expect_links_.empty()) {
    return;
  }
  HeapVector<Member<const HTMLLinkElement>, 4> candidates;
  for (const auto& [link, entry] : pending_expect_links_) {
    if (link && entry->MayMatch(*document_, element)) {
      candidates.push_back(link.Get());
    }
  }
  for (const auto& link : candidates) {
    TryResolvePendingExpectLink(*link);
  }
}

void RenderBlockingResourceManager::NotifyNamedAnchorChanged(
    const AtomicString& name) {
  if (name.empty() || pending_expect_links_.empty()) {
    return;
  }
  HeapVector<Member<const HTMLLinkElement>, 4> candidates;
  for (const auto& [link, entry] : pending_expect_links_) {
    if (link && entry->MayMatchAnchorName(*document_, name)) {
      candidates.push_back(link.Get());
    }
  }
  for (const auto& link : candidates) {
    TryResolvePendingExpectLink(*link);
  }
}

void RenderBlockingResourceManager::RemovePendingParsingElementLink(
    const HTMLLinkElement* link) {
  auto it = pending_expect_links_.find(link);
  if (it == pending_expect_links_.end()) {
    return;
  }
  it->value->Unregister();
  pending_expect_links_.erase(it);
  if (pending_expect_links_.empty()) {
    OnPendingExpectLinksEmpty();
  }
}

void RenderBlockingResourceManager::ClearPendingParsingElements() {
  if (pending_expect_links_.empty()) {
    return;
  }
  for (const auto& [link, entry] : pending_expect_links_) {
    entry->Unregister();
    if (!link) {
      continue;
    }
    document_->AddConsoleMessage(MakeGarbageCollected<ConsoleMessage>(
        mojom::blink::ConsoleMessageSource::kOther,
        mojom::blink::ConsoleMessageLevel::kWarning,
        StrCat({"Did not find element expected to be parsed from: <link "
                "rel=expect href=\"",
                link->FastGetAttribute(html_names::kHrefAttr), "\">"})));
  }
  pending_expect_links_.clear();
  OnPendingExpectLinksEmpty();
}

void RenderBlockingResourceManager::OnPendingExpectLinksEmpty() {
  document_->SetHasRenderBlockingExpectLinkElements(false);
  RenderBlockingResourceUnblocked();
}

void RenderBlockingResourceManager::SetFontPreloadTimeoutForTest(
    base::TimeDelta timeout) {
  if (font_preload_max_blocking_timer_.IsActive()) {
    font_preload_max_blocking_timer_.Stop();
    font_preload_max_blocking_timer_.StartOneShot(timeout, FROM_HERE);
  }
}

void RenderBlockingResourceManager::DisableFontPreloadTimeoutForTest() {
  if (font_preload_max_blocking_timer_.IsActive()) {
    font_preload_max_blocking_timer_.Stop();
  }
}

bool RenderBlockingResourceManager::FontPreloadTimerIsActiveForTest() const {
  return font_preload_max_blocking_timer_.IsActive();
}

bool RenderBlockingResourceManager::AddPendingStylesheet(
    const Node& owner_node) {
  if (document_->body())
    return false;
  DCHECK(!pending_stylesheet_owner_nodes_.Contains(&owner_node));
  pending_stylesheet_owner_nodes_.insert(&owner_node);
  return true;
}

bool RenderBlockingResourceManager::RemovePendingStylesheet(
    const Node& owner_node) {
  auto iter = pending_stylesheet_owner_nodes_.find(&owner_node);
  if (iter == pending_stylesheet_owner_nodes_.end())
    return false;
  pending_stylesheet_owner_nodes_.erase(iter);
  RenderBlockingResourceUnblocked();
  return true;
}

void RenderBlockingResourceManager::AddPendingScript(
    const ScriptElementBase& script) {
  if (document_->body())
    return;
  pending_scripts_.insert(&script);
}

void RenderBlockingResourceManager::RemovePendingScript(
    const ScriptElementBase& script) {
  auto iter = pending_scripts_.find(&script);
  if (iter == pending_scripts_.end())
    return;
  pending_scripts_.erase(iter);
  RenderBlockingResourceUnblocked();
}

void RenderBlockingResourceManager::WillInsertDocumentBody() {
  if (!HasNonFontRenderBlockingResources() && HasRenderBlockingFonts()) {
    EnsureStartFontPreloadMaxFCPDelayTimer();
  }
}

void RenderBlockingResourceManager::RenderBlockingResourceUnblocked() {
  document_->RenderBlockingResourceUnblocked();
  if (!HasNonFontRenderBlockingResources() && HasRenderBlockingFonts() &&
      document_->body()) {
    EnsureStartFontPreloadMaxFCPDelayTimer();
  }
}

void RenderBlockingResourceManager::EnsureStartFontPreloadMaxFCPDelayTimer() {
  if (font_preload_timer_has_fired_ ||
      font_preload_max_fcp_delay_timer_.IsActive()) {
    return;
  }
  static constexpr base::TimeDelta kMaxFCPDelay = base::Milliseconds(100);
  font_preload_max_fcp_delay_timer_.StartOneShot(kMaxFCPDelay, FROM_HERE);
}

void RenderBlockingResourceManager::Trace(Visitor* visitor) const {
  visitor->Trace(pending_expect_links_);
  visitor->Trace(document_);
  visitor->Trace(pending_stylesheet_owner_nodes_);
  visitor->Trace(pending_scripts_);
  visitor->Trace(pending_font_preloads_);
  visitor->Trace(font_preload_max_blocking_timer_);
  visitor->Trace(font_preload_max_fcp_delay_timer_);
}

}  // namespace blink
