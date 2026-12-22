// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PERSISTENT_WIDGETS_DOCUMENT_PERSISTENT_WIDGETS_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PERSISTENT_WIDGETS_DOCUMENT_PERSISTENT_WIDGETS_H_

#include "third_party/blink/public/mojom/persistent_widgets/persistent_widgets.mojom-blink.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_associated_remote.h"
#include "third_party/blink/renderer/platform/supplementable.h"

namespace blink {

class Document;
class HTMLPersistentWidgetElement;

class CORE_EXPORT DocumentPersistentWidgets final
    : public GarbageCollected<DocumentPersistentWidgets>,
      public Supplement<Document> {
 public:
  static const char kSupplementName[];

  static DocumentPersistentWidgets* Get(Document&);
  static DocumentPersistentWidgets& GetOrCreate(Document&);

  explicit DocumentPersistentWidgets(Document&);

  void RegisterPersistentWidget(HTMLPersistentWidgetElement*);
  void DeregisterPersistentWidget(HTMLPersistentWidgetElement*);

  // Returns the frame-associated browser interface used to attach the
  // persistent widgets embedded by this document, or nullptr if this document
  // has no frame or <persistentwidget> is disabled. The interface is bound on
  // the document's frame navigation-associated channel so attach requests are
  // ordered with PolicyContainerHost updates, so a <persistentwidget> element
  // must always use the interface of the document it is currently in.
  mojom::blink::PersistentWidgetManager* GetManager();

  const HeapVector<Member<HTMLPersistentWidgetElement>>& GetPersistentWidgets()
      const {
    return widgets_;
  }

  void Trace(Visitor*) const override;

 private:
  HeapVector<Member<HTMLPersistentWidgetElement>> widgets_;
  HeapMojoAssociatedRemote<mojom::blink::PersistentWidgetManager> manager_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PERSISTENT_WIDGETS_DOCUMENT_PERSISTENT_WIDGETS_H_
