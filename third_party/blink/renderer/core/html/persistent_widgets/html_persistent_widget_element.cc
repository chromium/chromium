// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/persistent_widgets/html_persistent_widget_element.h"

#include <utility>

#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "third_party/blink/public/mojom/frame/frame_replication_state.mojom-blink.h"
#include "third_party/blink/public/mojom/frame/tree_scope_type.mojom-blink.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/remote_frame.h"
#include "third_party/blink/renderer/core/frame/remote_frame_view.h"
#include "third_party/blink/renderer/core/frame/web_remote_frame_impl.h"
#include "third_party/blink/renderer/core/html/persistent_widgets/document_persistent_widgets.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/layout/layout_iframe.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {

HTMLPersistentWidgetElement::HTMLPersistentWidgetElement(Document& document)
    : HTMLFrameOwnerElement(html_names::kPersistentwidgetTag, document) {}

void HTMLPersistentWidgetElement::ResetAttachState() {
  // Invalidate any attach request that is still in flight. See OnAttached().
  ++attach_generation_;
  is_attached_ = false;
}

void HTMLPersistentWidgetElement::DisconnectContentFrame() {
  ResetAttachState();
  HTMLFrameOwnerElement::DisconnectContentFrame();
  SetCollapsed(false);
  if (auto* widgets = DocumentPersistentWidgets::Get(GetDocument())) {
    widgets->DeregisterPersistentWidget(this);
  }
}

network::ParsedPermissionsPolicy
HTMLPersistentWidgetElement::ConstructContainerPolicy() const {
  return network::ParsedPermissionsPolicy();
}

void HTMLPersistentWidgetElement::SetCollapsed(bool collapse) {
  if (collapsed_by_client_ == collapse) {
    return;
  }

  collapsed_by_client_ = collapse;

  // This is always called in response to an IPC, so should not happen in the
  // middle of a style recalc.
  DCHECK(!GetDocument().InStyleRecalc());

  // Trigger style recalc to trigger layout tree re-attachment.
  SetNeedsStyleRecalc(kLocalStyleChange, StyleChangeReasonForTracing::Create(
                                             style_change_reason::kFrame));
}

Node::InsertionNotificationRequest HTMLPersistentWidgetElement::InsertedInto(
    ContainerNode& insertion_point) {
  HTMLFrameOwnerElement::InsertedInto(insertion_point);
  return kInsertionShouldCallDidNotifySubtreeInsertions;
}

void HTMLPersistentWidgetElement::DidNotifySubtreeInsertionsToDocument() {
  // The widget is registered with DocumentPersistentWidgets in OnAttached(),
  // once the browser has replied and the RemoteFrame has been created.
  CreateRemoteFrameAndAttachWidget();
}

void HTMLPersistentWidgetElement::RemovedFrom(ContainerNode& insertion_point) {
  // The content frame is kept during a state-preserving atomic move
  // (moveBefore()), so the widget stays attached.
  if (!GetDocument().StatePreservingAtomicMoveInProgress()) {
    has_pending_prerendering_activation_ = false;
    ResetAttachState();
  }
  HTMLFrameOwnerElement::RemovedFrom(insertion_point);
}

void HTMLPersistentWidgetElement::ParseAttribute(
    const AttributeModificationParams& params) {
  HTMLFrameOwnerElement::ParseAttribute(params);
  if ((params.name == html_names::kSrcAttr ||
       params.name == html_names::kIdAttr) &&
      params.old_value != params.new_value) {
    if (isConnected()) {
      DisconnectContentFrame();
      CreateRemoteFrameAndAttachWidget();
    }
  }
}

bool HTMLPersistentWidgetElement::IsURLAttribute(
    const Attribute& attribute) const {
  return attribute.GetName() == html_names::kSrcAttr ||
         HTMLFrameOwnerElement::IsURLAttribute(attribute);
}

bool HTMLPersistentWidgetElement::LayoutObjectIsNeeded(
    const DisplayStyle& style) const {
  return !collapsed_by_client_ &&
         HTMLFrameOwnerElement::LayoutObjectIsNeeded(style);
}

void HTMLPersistentWidgetElement::AttachLayoutTree(AttachContext& context) {
  HTMLFrameOwnerElement::AttachLayoutTree(context);
  if (GetLayoutEmbeddedContent() && ContentFrame()) {
    SetEmbeddedContentView(ContentFrame()->View());
  }
}

LayoutObject* HTMLPersistentWidgetElement::CreateLayoutObject(
    const ComputedStyle&) {
  return MakeGarbageCollected<LayoutIFrame>(this);
}

String HTMLPersistentWidgetElement::src() const {
  return FastGetAttribute(html_names::kSrcAttr);
}

void HTMLPersistentWidgetElement::postMessage(const ScriptValue& message,
                                              const String& target_origin,
                                              ExceptionState& exception_state) {
  // TODO(crbug.com/537818859): Implement this
}

void HTMLPersistentWidgetElement::postMessage(
    const ScriptValue& message,
    const WindowPostMessageOptions* options,
    ExceptionState& exception_state) {
  // TODO(crbug.com/537818859): Implement this
}

// static
void HTMLPersistentWidgetElement::OnAttachedCallback(
    WeakPersistent<HTMLPersistentWidgetElement> element,
    scoped_refptr<base::SingleThreadTaskRunner> task_runner,
    uint64_t attach_generation,
    mojo::PendingAssociatedRemote<mojom::blink::RemoteFrameHost>
        remote_frame_host,
    mojo::PendingAssociatedReceiver<mojom::blink::RemoteFrame>
        remote_frame_receiver,
    base::expected<mojom::blink::PersistentWidgetAttachInfoPtr, String>
        result) {
  if (!element) {
    if (result.has_value()) {
      mojo::AssociatedRemote<mojom::blink::RemoteFrameHost> stale_host(
          std::move(remote_frame_host), std::move(task_runner));
      stale_host->Detach();
    }
    return;
  }
  element->OnAttached(attach_generation, std::move(remote_frame_host),
                      std::move(remote_frame_receiver), std::move(result));
}

void HTMLPersistentWidgetElement::OnPrerenderingActivated() {
  has_pending_prerendering_activation_ = false;
  CreateRemoteFrameAndAttachWidget();
}

void HTMLPersistentWidgetElement::CreateRemoteFrameAndAttachWidget() {
  if (!isConnected() || !GetDocument().GetFrame() ||
      !GetDocument().IsActive() ||
      !SubframeLoadingDisabler::CanLoadFrame(*this) || is_attached_) {
    return;
  }
  if (GetDocument().IsPrerendering()) {
    if (!has_pending_prerendering_activation_) {
      has_pending_prerendering_activation_ = true;
      GetDocument().AddPostPrerenderingActivationStep(
          BindOnce(&HTMLPersistentWidgetElement::OnPrerenderingActivated,
                   WrapWeakPersistent(this)));
    }
    return;
  }
  if (attach_reply_pending_) {
    // A stale attach request is still in flight, possibly through the manager
    // of another document. Requests sent through different managers are not
    // ordered with each other, so the browser could handle a new request
    // before the stale one, which would then replace the new widget. Wait for
    // the reply instead; OnAttached() calls this again.
    return;
  }
  if (!IsCurrentlyWithinFrameLimit()) {
    return;
  }
  String src_val = src();
  if (src_val.empty()) {
    return;
  }

  KURL url = GetDocument().CompleteURL(src_val);
  if (!url.IsValid()) {
    return;
  }
  // See the comment in PersistentWidgetManager::GetOrCreatePersistentWidget for
  // why <persistentwidget> must be non-opaque and same-origin with both its
  // embedding document and the top-level document.
  const SecurityOrigin* document_origin =
      GetExecutionContext() ? GetExecutionContext()->GetSecurityOrigin()
                            : nullptr;
  scoped_refptr<const SecurityOrigin> top_origin =
      GetDocument().TopFrameOrigin();
  scoped_refptr<const SecurityOrigin> target_origin =
      SecurityOrigin::Create(url);
  if (!document_origin || document_origin->IsOpaque() || !top_origin ||
      !document_origin->IsSameOriginWith(top_origin.get()) ||
      !document_origin->IsSameOriginWith(target_origin.get())) {
    GetDocument().AddConsoleMessage(MakeGarbageCollected<ConsoleMessage>(
        mojom::blink::ConsoleMessageSource::kSecurity,
        mojom::blink::ConsoleMessageLevel::kError,
        "<persistentwidget> must be same-origin with both its embedding "
        "document and the top-level document."));
    return;
  }

  // Use the manager of the document that this element is currently in, so that
  // the browser attaches the widget to that document's frame.
  mojom::blink::PersistentWidgetManager* manager =
      DocumentPersistentWidgets::GetOrCreate(GetDocument()).GetManager();
  if (!manager) {
    return;
  }

  is_attached_ = true;
  attach_reply_pending_ = true;

  auto remote_frame_interfaces =
      mojom::blink::RemoteFrameInterfacesFromRenderer::New();
  mojo::PendingAssociatedRemote<mojom::blink::RemoteFrameHost>
      remote_frame_host = remote_frame_interfaces->frame_host_receiver
                              .InitWithNewEndpointAndPassRemote();
  mojo::PendingAssociatedReceiver<mojom::blink::RemoteFrame>
      remote_frame_receiver =
          remote_frame_interfaces->frame.InitWithNewEndpointAndPassReceiver();

  AtomicString id_attr = GetIdAttribute();
  String id_val = id_attr.IsNull() ? g_empty_string : String(id_attr);

  // The reply is dropped if the manager is disconnected, e.g. because the
  // document that this request is sent from is detached after this element was
  // moved to another document. Make sure OnAttachedCallback() still runs in
  // that case (and also when `this` is garbage-collected while the request is
  // in flight), so that `attach_reply_pending_` is reset or `stale_host` is
  // detached.
  manager->GetOrCreatePersistentWidget(
      url, id_val, std::move(remote_frame_interfaces),
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          blink::BindOnce(
              &HTMLPersistentWidgetElement::OnAttachedCallback,
              WrapWeakPersistent(this),
              GetDocument().GetTaskRunner(TaskType::kInternalDefault),
              attach_generation_, std::move(remote_frame_host),
              std::move(remote_frame_receiver)),
          base::expected<mojom::blink::PersistentWidgetAttachInfoPtr, String>(
              base::unexpected(String("The request was dropped.")))));
}

void HTMLPersistentWidgetElement::OnAttached(
    uint64_t attach_generation,
    mojo::PendingAssociatedRemote<mojom::blink::RemoteFrameHost>
        remote_frame_host,
    mojo::PendingAssociatedReceiver<mojom::blink::RemoteFrame>
        remote_frame_receiver,
    base::expected<mojom::blink::PersistentWidgetAttachInfoPtr, String>
        result) {
  // This element may have been removed from its document, and possibly
  // inserted again or moved to another document, since the request was sent.
  // In that case this reply is for a stale request.
  const bool is_stale = attach_generation != attach_generation_;
  attach_reply_pending_ = false;
  if (!result.has_value()) {
    if (!is_stale) {
      // Allow attaching again, e.g. if the src attribute changes.
      is_attached_ = false;
      GetDocument().AddConsoleMessage(MakeGarbageCollected<ConsoleMessage>(
          mojom::blink::ConsoleMessageSource::kOther,
          mojom::blink::ConsoleMessageLevel::kError,
          String("PersistentWidget attach error: ") + result.error()));
    } else {
      // Attach for the state that this element is in now.
      CreateRemoteFrameAndAttachWidget();
    }
    return;
  }
  if (is_stale || !isConnected() || !GetDocument().GetFrame() ||
      !GetDocument().IsActive() ||
      !SubframeLoadingDisabler::CanLoadFrame(*this) ||
      !IsCurrentlyWithinFrameLimit()) {
    if (!is_stale) {
      is_attached_ = false;
    }
    // The browser attached a widget for a request that is no longer wanted.
    // Tell it to detach the frame that would have been created here, so that
    // the widget doesn't stay alive without an element.
    mojo::AssociatedRemote<mojom::blink::RemoteFrameHost> stale_host(
        std::move(remote_frame_host),
        GetDocument().GetTaskRunner(TaskType::kInternalDefault));
    stale_host->Detach();
    if (is_stale) {
      // Attach for the state that this element is in now.
      CreateRemoteFrameAndAttachWidget();
    }
    return;
  }
  const mojom::blink::PersistentWidgetAttachInfo& attach_info = *result.value();

  mojom::blink::FrameReplicationStatePtr initial_replicated_state =
      mojom::blink::FrameReplicationState::New();
  initial_replicated_state->origin = SecurityOrigin::CreateUniqueOpaque();

  WebRemoteFrameImpl* remote_frame =
      WebRemoteFrameImpl::CreatePlaceholderForEmbeddedFrameTree(
          mojom::blink::TreeScopeType::kDocument, attach_info.frame_token,
          attach_info.devtools_frame_token, this, std::move(remote_frame_host),
          std::move(remote_frame_receiver),
          std::move(initial_replicated_state));

  CHECK_EQ(remote_frame->GetFrame(), ContentFrame());

  DocumentPersistentWidgets::GetOrCreate(GetDocument())
      .RegisterPersistentWidget(this);

  if (GetLayoutEmbeddedContent() && ContentFrame()) {
    SetEmbeddedContentView(ContentFrame()->View());
  }
}

void HTMLPersistentWidgetElement::Trace(Visitor* visitor) const {
  HTMLFrameOwnerElement::Trace(visitor);
}

}  // namespace blink
