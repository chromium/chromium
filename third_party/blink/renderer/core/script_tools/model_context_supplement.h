// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_MODEL_CONTEXT_SUPPLEMENT_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_MODEL_CONTEXT_SUPPLEMENT_H_

#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/script_tools/model_context.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/supplementable.h"

namespace blink {

class DOMModelContext;
class DOMToolManager;
class LocalDOMWindow;

class CORE_EXPORT ModelContextSupplement final
    : public GarbageCollected<ModelContextSupplement>,
      public Supplement<Document> {
 public:
  static const char kSupplementName[];

  static ModelContextSupplement& From(Document&);
  static ModelContext* GetIfExists(Document&);
  static ModelContext* modelContext(Document&);
  static DOMModelContext* domModelContext(Document&);
  // Returns the `DOMModelContext` of `document`, or null if it hasn't been
  // created.
  static DOMModelContext* DOMModelContextIfExists(Document&);
  // Returns the `DOMToolManager` of the window's associated document, creating
  // it if needed.
  static DOMToolManager* toolManager(LocalDOMWindow&);
  // Returns the `DOMToolManager` of `document`, or null if it hasn't been
  // created.
  static DOMToolManager* DOMToolManagerIfExists(Document&);

  explicit ModelContextSupplement(Document&);
  ModelContextSupplement(const ModelContextSupplement&) = delete;
  ModelContextSupplement& operator=(const ModelContextSupplement&) = delete;

  void Trace(Visitor*) const override;

 private:
  ModelContext* modelContext();
  DOMModelContext* domModelContext();
  DOMToolManager* toolManager();

  Member<ModelContext> model_context_;
  Member<DOMModelContext> dom_model_context_;
  Member<DOMToolManager> dom_tool_manager_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_MODEL_CONTEXT_SUPPLEMENT_H_
