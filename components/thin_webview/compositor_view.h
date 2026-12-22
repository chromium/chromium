// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_THIN_WEBVIEW_COMPOSITOR_VIEW_H_
#define COMPONENTS_THIN_WEBVIEW_COMPOSITOR_VIEW_H_

#include "base/memory/scoped_refptr.h"
#include "components/thin_webview/jni_headers/CompositorView_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace cc::slim {
class Layer;
}  // namespace cc::slim

namespace thin_webview {
namespace android {

// Native interface for the CompositorView.java.
class CompositorView {
 public:
  static CompositorView* FromJavaObject(
      jni_zero::JavaRef<JCompositorView> jcompositor_view);

  // Called to set the root layer of the view.
  virtual void SetRootLayer(scoped_refptr<cc::slim::Layer> layer) = 0;
};

}  // namespace android
}  // namespace thin_webview

#endif  // COMPONENTS_THIN_WEBVIEW_COMPOSITOR_VIEW_H_
