// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_EMBEDDER_SUPPORT_ANDROID_CONTEXTMENU_CONTEXT_MENU_BUILDER_H_
#define COMPONENTS_EMBEDDER_SUPPORT_ANDROID_CONTEXTMENU_CONTEXT_MENU_BUILDER_H_

#include "components/embedder_support/android/context_menu_jni/ContextMenuParams_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/menus/android/menu_model_bridge.h"

namespace content {
struct ContextMenuParams;
class RenderFrameHost;
}  // namespace content

namespace context_menu {

// Builds Java ContextMenuParams. The referrer is derived from
// `params.frame_url` without falling back to `params.page_url` when
// `params.frame_url` is empty.
jni_zero::ScopedJavaGlobalRef<JContextMenuParams> BuildJavaContextMenuParams(
    const content::ContextMenuParams& params,
    ui::MenuModel* menu_model,
    content::RenderFrameHost& initiator_frame_host);

content::ContextMenuParams* ContextMenuParamsFromJavaObject(
    jni_zero::JavaRef<JContextMenuParams> jcontext_menu_params);

}  // namespace context_menu

#endif  // COMPONENTS_EMBEDDER_SUPPORT_ANDROID_CONTEXTMENU_CONTEXT_MENU_BUILDER_H_
