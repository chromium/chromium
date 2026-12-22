// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/persistent_widgets/document_persistent_widgets.h"

#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/persistent_widgets/html_persistent_widget_element.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"

namespace blink {

// static
const char DocumentPersistentWidgets::kSupplementName[] =
    "DocumentPersistentWidgets";

// static
DocumentPersistentWidgets* DocumentPersistentWidgets::Get(Document& document) {
  return Supplement<Document>::From<DocumentPersistentWidgets>(document);
}

// static
DocumentPersistentWidgets& DocumentPersistentWidgets::GetOrCreate(
    Document& document) {
  DocumentPersistentWidgets* supplement =
      Supplement<Document>::From<DocumentPersistentWidgets>(document);
  if (!supplement) {
    supplement = MakeGarbageCollected<DocumentPersistentWidgets>(document);
    Supplement<Document>::ProvideTo(document, supplement);
  }
  return *supplement;
}

DocumentPersistentWidgets::DocumentPersistentWidgets(Document& document)
    : Supplement<Document>(document),
      manager_(document.GetExecutionContext()) {}

mojom::blink::PersistentWidgetManager* DocumentPersistentWidgets::GetManager() {
  Document* document = GetSupplementable();
  if (!manager_.is_bound()) {
    LocalFrame* frame = document->GetFrame();
    if (!frame || !RuntimeEnabledFeatures::PersistentWidgetAPIEnabled(
                      document->GetExecutionContext())) {
      return nullptr;
    }
    AssociatedInterfaceProvider* provider =
        frame->GetRemoteNavigationAssociatedInterfaces();
    if (!provider) {
      return nullptr;
    }
    provider->GetInterface(manager_.BindNewEndpointAndPassReceiver(
        document->GetTaskRunner(TaskType::kInternalDefault)));
  }
  return manager_.get();
}

void DocumentPersistentWidgets::RegisterPersistentWidget(
    HTMLPersistentWidgetElement* widget) {
  if (widgets_.Contains(widget)) {
    return;
  }
  widgets_.push_back(widget);

  LocalFrame* frame = GetSupplementable()->GetFrame();
  if (!frame) {
    return;
  }
  if (Page* page = frame->GetPage()) {
    page->IncrementSubframeCount();
  }
}

void DocumentPersistentWidgets::DeregisterPersistentWidget(
    HTMLPersistentWidgetElement* widget) {
  wtf_size_t index = widgets_.Find(widget);
  if (index == kNotFound) {
    // `widget` may not have been registered yet (registration happens
    // asynchronously once the browser replies), in which case the subframe
    // count was never incremented for it.
    return;
  }
  widgets_.EraseAt(index);

  LocalFrame* frame = GetSupplementable()->GetFrame();
  if (!frame) {
    return;
  }
  if (Page* page = frame->GetPage()) {
    page->DecrementSubframeCount();
  }
}

void DocumentPersistentWidgets::Trace(Visitor* visitor) const {
  visitor->Trace(widgets_);
  visitor->Trace(manager_);
  Supplement<Document>::Trace(visitor);
}

}  // namespace blink
