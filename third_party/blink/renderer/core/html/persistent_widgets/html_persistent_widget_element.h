// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PERSISTENT_WIDGETS_HTML_PERSISTENT_WIDGET_ELEMENT_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PERSISTENT_WIDGETS_HTML_PERSISTENT_WIDGET_ELEMENT_H_

#include "base/memory/scoped_refptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/types/expected.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"
#include "third_party/blink/public/mojom/frame/remote_frame.mojom-blink.h"
#include "third_party/blink/public/mojom/persistent_widgets/persistent_widgets.mojom-blink.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/html/html_frame_owner_element.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"

namespace blink {

class ExceptionState;
class ScriptValue;
class WindowPostMessageOptions;

class CORE_EXPORT HTMLPersistentWidgetElement : public HTMLFrameOwnerElement {
  DEFINE_WRAPPERTYPEINFO();

 public:
  explicit HTMLPersistentWidgetElement(Document& document);

  // HTMLFrameOwnerElement overrides:
  FrameOwnerElementType OwnerType() const override {
    return FrameOwnerElementType::kPersistentwidget;
  }
  void DisconnectContentFrame() override;
  network::ParsedPermissionsPolicy ConstructContainerPolicy() const override;
  void SetCollapsed(bool) override;

  // Node overrides.
  Node::InsertionNotificationRequest InsertedInto(
      ContainerNode& insertion_point) override;
  void DidNotifySubtreeInsertionsToDocument() override;
  void RemovedFrom(ContainerNode& insertion_point) override;

  // Element overrides:
  void ParseAttribute(const AttributeModificationParams& params) override;
  bool IsURLAttribute(const Attribute&) const override;
  bool LayoutObjectIsNeeded(const DisplayStyle&) const override;
  void AttachLayoutTree(AttachContext& context) override;
  LayoutObject* CreateLayoutObject(const ComputedStyle&) override;

  String src() const;

  void postMessage(const ScriptValue& message,
                   const String& target_origin,
                   ExceptionState& exception_state);
  void postMessage(const ScriptValue& message,
                   const WindowPostMessageOptions* options,
                   ExceptionState& exception_state);

  void Trace(Visitor* visitor) const override;

 private:
  static void OnAttachedCallback(
      WeakPersistent<HTMLPersistentWidgetElement> element,
      scoped_refptr<base::SingleThreadTaskRunner> task_runner,
      uint64_t attach_generation,
      mojo::PendingAssociatedRemote<mojom::blink::RemoteFrameHost>
          remote_frame_host,
      mojo::PendingAssociatedReceiver<mojom::blink::RemoteFrame>
          remote_frame_receiver,
      base::expected<mojom::blink::PersistentWidgetAttachInfoPtr, String>
          result);

  void CreateRemoteFrameAndAttachWidget();
  void OnPrerenderingActivated();
  // Called when this element's content frame is disconnected or this element
  // is removed from its document, so that it can be attached again.
  void ResetAttachState();
  // `attach_generation` is the value of `attach_generation_` when the request
  // was sent.
  void OnAttached(uint64_t attach_generation,
                  mojo::PendingAssociatedRemote<mojom::blink::RemoteFrameHost>
                      remote_frame_host,
                  mojo::PendingAssociatedReceiver<mojom::blink::RemoteFrame>
                      remote_frame_receiver,
                  base::expected<mojom::blink::PersistentWidgetAttachInfoPtr,
                                 String> result);

  bool collapsed_by_client_ = false;
  bool has_pending_prerendering_activation_ = false;
  // True from when the embedded frame is requested to be attached until this
  // element's content frame is disconnected, this element is removed from its
  // document, or the request fails.
  bool is_attached_ = false;
  // Incremented whenever `is_attached_` is reset by ResetAttachState(), to
  // tell apart the replies to attach requests that were sent before that.
  uint64_t attach_generation_ = 0;
  // True while the reply to an attach request is outstanding. Only one request
  // is in flight at a time; see CreateRemoteFrameAndAttachWidget().
  bool attach_reply_pending_ = false;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PERSISTENT_WIDGETS_HTML_PERSISTENT_WIDGET_ELEMENT_H_
