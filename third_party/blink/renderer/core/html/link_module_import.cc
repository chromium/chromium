// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/link_module_import.h"

#include "base/check.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_css_style_sheet.h"
#include "third_party/blink/renderer/core/css/css_style_sheet.h"
#include "third_party/blink/renderer/core/css/media_list.h"
#include "third_party/blink/renderer/core/css/media_query_evaluator.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/tree_scope.h"
#include "third_party/blink/renderer/core/frame/csp/content_security_policy.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/html/html_link_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/loader/modulescript/module_script_creation_params.h"
#include "third_party/blink/renderer/core/loader/modulescript/module_script_fetch_request.h"
#include "third_party/blink/renderer/core/script/modulator.h"
#include "third_party/blink/renderer/core/script/module_script.h"
#include "third_party/blink/renderer/core/script/value_wrapper_synthetic_module_script.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/loader/fetch/script_fetch_options.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {

namespace {

CSSStyleSheet* GetModuleStyleSheet(ModuleScript* module_script) {
  if (!module_script) {
    return nullptr;
  }
  ScriptState* script_state = module_script->SettingsObject()->GetScriptState();
  if (!script_state) {
    return nullptr;
  }
  v8::Isolate* isolate = script_state->GetIsolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Value> value =
      static_cast<ValueWrapperSyntheticModuleScript*>(module_script)
          ->GetExport(isolate);
  return value.IsEmpty() ? nullptr
                         : V8CSSStyleSheet::ToWrappable(isolate, value);
}

}  // namespace

class LinkModuleImport::ModuleClient final : public SingleModuleClient {
 public:
  explicit ModuleClient(LinkModuleImport* module_import)
      : module_import_(module_import) {}

  void Dispose() { module_import_ = nullptr; }

  void NotifyFailure() {
    NotifyModuleLoadFinished(nullptr, v8::ModuleImportPhase::kEvaluation);
  }

  void NotifyModuleLoadFinished(ModuleScript* module_script,
                                v8::ModuleImportPhase) override {
    if (module_import_) {
      module_import_->NotifyModuleLoadFinished(this, module_script);
    }
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(module_import_);
    SingleModuleClient::Trace(visitor);
  }

 private:
  Member<LinkModuleImport> module_import_;
};

LinkModuleImport::LinkModuleImport(HTMLLinkElement* owner)
    : LinkResource(owner) {}

LinkModuleImport::~LinkModuleImport() = default;

void LinkModuleImport::Process(LinkLoadParameters::Reason reason) {
  CHECK(owner_->IsModuleStyleSheetLink());
  CHECK(owner_->isConnected());

  UseCounter::Count(GetDocument(), WebFeature::kLinkRelStyleSheetImport);

  UpdateMediaQueries();
  if (reason == LinkLoadParameters::Reason::kMediaChange) {
    UpdatePendingSheetRegistration();
    if (sheet_) {
      GetDocument().GetStyleEngine().ModifiedStyleSheetCandidateNode(*owner_);
    }
    return;
  }

  if (owner_->IsInAtomicMoveSubtree()) {
    // Keep the existing module-map association and pending client without
    // refetching or firing another event.
    SetSheet(sheet_.Get());
    return;
  }

  CancelPendingRequest();
  loaded_ = false;

  if (owner_->IsDisabled()) {
    SetSheet(nullptr);
    return;
  }

  // The `import` attribute value is resolved as a module specifier.
  // TODO(448174611): Use href without import-map resolution for an empty
  // import.
  const String specifier = owner_->FastGetAttribute(html_names::kImportAttr);

  LocalDOMWindow* window = GetDocument().domWindow();
  if (!window || !window->GetFrame()) {
    resolved_url_ = KURL();
    ScheduleFailure();
    return;
  }

  ScriptState* script_state = ToScriptStateForMainWorld(window->GetFrame());
  if (!script_state) {
    // A frame can outlive its usable script context, e.g. after V8 memory
    // purge.
    resolved_url_ = KURL();
    ScheduleFailure();
    return;
  }

  Modulator* modulator = Modulator::From(script_state);
  CHECK(modulator);

  auto* client = MakeGarbageCollected<ModuleClient>(this);
  pending_ = client;

  String failure_reason;
  modulator->SetAcquiringImportMapsState(
      Modulator::AcquiringImportMapsState::kAfterModuleScriptLoad);
  resolved_url_ = modulator->ResolveModuleSpecifier(
      specifier, GetDocument().BaseURL(), &failure_reason);

  // TODO(448174611): Report failure_reason in the DevTools console when module
  // specifier resolution fails, alongside the link's error event.
  if (!resolved_url_.IsValid()) {
    CancelPendingRequest();
    ScheduleFailure();
    return;
  }

  const auto [pending_type, render_blocking] =
      ComputePendingSheetTypeAndRenderBlockingBehavior(
          *owner_, DoesMediaQueryMatch(), owner_->IsCreatedByParser());

  // TODO(448174611): Honor link credentials, referrer policy, and fetch
  // priority.
  ScriptFetchOptions options(
      g_empty_string, IntegrityMetadataSet(), g_empty_string,
      owner_->IsCreatedByParser() ? kParserInserted : kNotParserInserted,
      network::mojom::CredentialsMode::kSameOrigin,
      network::mojom::ReferrerPolicy::kDefault,
      mojom::blink::FetchPriorityHint::kAuto, render_blocking);

  ModuleScriptFetchRequest request(
      resolved_url_, ModuleType::kCSS, mojom::blink::RequestContextType::STYLE,
      network::mojom::RequestDestination::kStyle, options,
      Referrer::ClientReferrerString(), TextPosition::MinimumPosition(),
      v8::ModuleImportPhase::kEvaluation);
  modulator->FetchSingle(request, window->Fetcher(),
                         ModuleGraphLevel::kTopLevelModuleFetch,
                         ModuleScriptCustomFetchType::kNone, client);
  ModuleScript* module_script =
      modulator->GetFetchedModuleScript(resolved_url_, ModuleType::kCSS);
  // A rejected cache hit remains in the module map despite its queued failure.
  // Mirror the module map's CSP recheck without duplicating its report.
  if (module_script &&
      !window->GetContentSecurityPolicy()->AllowScriptFromSource(
          request.Url(), options.Nonce(), options.GetIntegrityMetadata(),
          options.ParserState(), request.Url(),
          ResourceRequestHead::RedirectStatus::kNoRedirect,
          ReportingDisposition::kSuppressReporting)) {
    module_script = nullptr;
  }
  SetSheet(GetModuleStyleSheet(module_script));
  if (!sheet_) {
    pending_sheet_type_ = pending_type;
    UpdatePendingSheetRegistration();
  }
}

void LinkModuleImport::DisabledStateChanged() {
  if (!owner_->IsDisabled() && owner_->isConnected() && !pending_) {
    owner_->Process();
  } else {
    // Update the connection without replacing the pending completion.
    SetSheet(sheet_.Get());
    UpdatePendingSheetRegistration();
  }
}

void LinkModuleImport::OwnerRemoved() {
  Reset();
}

void LinkModuleImport::Reset() {
  CancelPendingRequest();
  media_queries_ = nullptr;
  SetSheet(nullptr);
  resolved_url_ = KURL();
  loaded_ = false;
}

void LinkModuleImport::CancelPendingRequest() {
  if (pending_) {
    pending_->Dispose();
    pending_ = nullptr;
  }
  ClearPendingSheet();
}

void LinkModuleImport::UpdatePendingSheetRegistration() {
  if (pending_sheet_type_ != PendingSheetType::kBlocking &&
      pending_sheet_type_ != PendingSheetType::kDynamicRenderBlocking) {
    return;
  }
  const bool should_register = !owner_->IsDisabled() && DoesMediaQueryMatch();
  if (is_pending_sheet_registered_ == should_register) {
    return;
  }
  is_pending_sheet_registered_ = should_register;
  StyleEngine& engine = GetDocument().GetStyleEngine();
  if (should_register) {
    engine.AddPendingBlockingSheet(*owner_, pending_sheet_type_);
  } else {
    engine.RemovePendingBlockingSheet(*owner_, pending_sheet_type_);
  }
}

void LinkModuleImport::ClearPendingSheet() {
  const PendingSheetType type = pending_sheet_type_;
  pending_sheet_type_ = PendingSheetType::kNone;
  if (is_pending_sheet_registered_) {
    is_pending_sheet_registered_ = false;
    GetDocument().GetStyleEngine().RemovePendingBlockingSheet(*owner_, type);
  }
}

void LinkModuleImport::UnblockRenderingForPendingSheet() {
  if (pending_sheet_type_ == PendingSheetType::kDynamicRenderBlocking) {
    ClearPendingSheet();
  }
}

void LinkModuleImport::ScheduleFailure() {
  CHECK(!pending_);
  SetSheet(nullptr);
  auto* client = MakeGarbageCollected<ModuleClient>(this);
  pending_ = client;
  GetDocument()
      .GetTaskRunner(TaskType::kDOMManipulation)
      ->PostTask(FROM_HERE, BindOnce(&ModuleClient::NotifyFailure,
                                     WrapPersistent(client)));
}

void LinkModuleImport::SetSheet(CSSStyleSheet* sheet) {
  TreeScope* new_scope = nullptr;
  if (sheet && !owner_->IsDisabled() && owner_->isConnected()) {
    new_scope = &owner_->GetTreeScope();
  }
  if (sheet_ == sheet && sheet_tree_scope_ == new_scope) {
    return;
  }
  const bool was_associated = sheet_tree_scope_ != nullptr;
  if (was_associated) {
    sheet_->RemovedReferenceFromTreeScope(*sheet_tree_scope_);
  }
  sheet_ = sheet;
  sheet_tree_scope_ = new_scope;
  if (new_scope) {
    sheet_->AddedReferenceToTreeScope(*new_scope);
  }
  if (was_associated || new_scope) {
    GetDocument().GetStyleEngine().ModifiedStyleSheetCandidateNode(*owner_);
  }
}

void LinkModuleImport::UpdateMediaQueries() {
  const AtomicString& media = owner_->FastGetAttribute(html_names::kMediaAttr);
  media_queries_ = media.empty()
                       ? nullptr
                       : MediaQuerySet::Create(media, GetExecutionContext());
}

bool LinkModuleImport::DoesMediaQueryMatch() const {
  if (LocalFrame* frame = media_queries_ ? GetDocument().GetFrame() : nullptr) {
    return MakeGarbageCollected<MediaQueryEvaluator>(frame)->Eval(
        *media_queries_);
  }
  return true;
}

void LinkModuleImport::NotifyModuleLoadFinished(ModuleClient* client,
                                                ModuleScript* module_script) {
  if (pending_ != client) {
    return;
  }
  pending_ = nullptr;
  CSSStyleSheet* sheet = GetModuleStyleSheet(module_script);
  loaded_ = sheet != nullptr;
  SetSheet(sheet);
  ClearPendingSheet();
  owner_->ScheduleEvent(loaded_);
}

void LinkModuleImport::Trace(Visitor* visitor) const {
  visitor->Trace(sheet_);
  visitor->Trace(sheet_tree_scope_);
  visitor->Trace(media_queries_);
  visitor->Trace(pending_);
  LinkResource::Trace(visitor);
}

}  // namespace blink
