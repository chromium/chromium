// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_CONTEXTUALSEARCH_NATIVE_CONTEXTUAL_SEARCH_CONTEXT_H_
#define CHROME_BROWSER_ANDROID_CONTEXTUALSEARCH_NATIVE_CONTEXTUAL_SEARCH_CONTEXT_H_

#include "components/touch_to_search/core/browser/contextual_search_context.h"

// A ContextualSearchContext subclass that is modifiable via JNI. This is the
// native implementation of the Java ContextualSearchContext; Instance lifetimes
// are managed by the associated Java object.
class NativeContextualSearchContext final : public ContextualSearchContext {
 public:
  NativeContextualSearchContext();

  NativeContextualSearchContext(const NativeContextualSearchContext&) = delete;
  NativeContextualSearchContext& operator=(
      const NativeContextualSearchContext&) = delete;

  ~NativeContextualSearchContext() override;

  // ContextualSearchContext
  base::WeakPtr<ContextualSearchContext> AsWeakPtr() override;

 private:
  base::WeakPtrFactory<NativeContextualSearchContext> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_ANDROID_CONTEXTUALSEARCH_NATIVE_CONTEXTUAL_SEARCH_CONTEXT_H_
