// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/android/select_popup.h"

#include <stdint.h>

#include <string>
#include <vector>

#include "base/android/jni_string.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/browser/web_contents/web_contents_view_android.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/common/content_client.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gfx/geometry/rect_f.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "content/public/android/content_jni_headers/SelectPopup_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

namespace content {

namespace {

// Describes the type and enabled state of a select popup item.
//
// A Java counterpart will be generated for this enum.
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.content.browser.input
enum PopupItemType {
  // Popup item is of type group
  POPUP_ITEM_TYPE_GROUP,

  // Popup item is disabled
  POPUP_ITEM_TYPE_DISABLED,

  // Popup item is enabled
  POPUP_ITEM_TYPE_ENABLED,
};

}  // namespace

SelectPopup::SelectPopup(WebContentsImpl* web_contents)
    : web_contents_(web_contents) {
  JNIEnv* env = AttachCurrentThread();
  java_obj_ = jni_zero::ScopedJavaGlobalWeakRef<JSelectPopup>(
      env, SelectPopupJni::create(env, web_contents_->GetJavaWebContents(),
                                  reinterpret_cast<intptr_t>(this)));
}

SelectPopup::~SelectPopup() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JSelectPopup> j_obj = java_obj_.get(env);
  if (j_obj.is_null())
    return;
  j_obj->onNativeDestroyed(env);
  popup_client_.reset();
}

void SelectPopup::ShowMenu(
    mojo::PendingRemote<blink::mojom::PopupMenuClient> popup_client,
    const gfx::Rect& bounds,
    double item_font_size,
    std::vector<blink::mojom::MenuItemPtr> items,
    int selected_item,
    bool multiple,
    bool right_aligned) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JSelectPopup> j_obj = java_obj_.get(env);
  if (j_obj.is_null())
    return;

  if (!GetContentClient()->browser()->ShouldAllowSystemUiPopups(
          web_contents_)) {
    return;
  }

  // Hide the popup menu if the mojo connection is still open.
  if (popup_client_)
    HideMenu();

  // For multi-select list popups we find the list of previous selections by
  // iterating through the items. But for single selection popups we take the
  // given |selected_item| as is.
  std::vector<int32_t> selected_indices;
  if (multiple) {
    for (size_t i = 0; i < items.size(); ++i) {
      if (items[i]->checked) {
        selected_indices.push_back(static_cast<int32_t>(i));
      }
    }
  } else {
    selected_indices.push_back(selected_item);
  }

  std::vector<int32_t> enabled_array;
  enabled_array.reserve(items.size());
  std::vector<std::string> labels;
  labels.reserve(items.size());
  for (const auto& item : items) {
    labels.push_back(item->label.value_or(""));
    enabled_array.push_back(item->type == blink::mojom::MenuItem::Type::kGroup
                                ? POPUP_ITEM_TYPE_GROUP
                                : (item->enabled ? POPUP_ITEM_TYPE_ENABLED
                                                 : POPUP_ITEM_TYPE_DISABLED));
  }
  ui::ViewAndroid* view = web_contents_->GetNativeView();
  popup_view_ = view->AcquireAnchorView();
  const ScopedJavaLocalRef<JView> popup_view = popup_view_.view();
  if (popup_view.is_null())
    return;

  popup_client_.Bind(std::move(popup_client));
  popup_client_.set_disconnect_handler(
      base::BindOnce(&SelectPopup::HideMenu, base::Unretained(this)));

  // |bounds| is in DIPs.
  gfx::RectF bounds_dip = gfx::RectF(bounds);
  view->SetAnchorRect(popup_view, bounds_dip);

  float dip_scale = web_contents_->GetNativeView()->GetDipScale();
  int item_height = std::round(bounds.height() * dip_scale);
  double font_size_px = item_font_size * dip_scale;
  j_obj->show(env, popup_view, reinterpret_cast<int64_t>(popup_client_.get()),
              labels, enabled_array, multiple, selected_indices, right_aligned,
              item_height, font_size_px);
}

void SelectPopup::HideMenu() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JSelectPopup> j_obj = java_obj_.get(env);
  if (!j_obj.is_null())
    j_obj->hideWithoutCancel(env);
  popup_view_.Reset();
  popup_client_.reset();
}

void SelectPopup::SelectMenuItems(JNIEnv* env,
                                  int64_t selectPopupDelegate,
                                  JavaRef<JArray<int32_t>> indices) {
  // Nothing to do if the popup has already been dismissed, e.g. if this is
  // called more than once.
  if (!popup_client_) {
    return;
  }

  blink::mojom::PopupMenuClient* popup_client_raw_ptr =
      reinterpret_cast<blink::mojom::PopupMenuClient*>(selectPopupDelegate);
  CHECK(popup_client_raw_ptr && popup_client_.get() == popup_client_raw_ptr,
        base::NotFatalUntil::M159);

  if (indices.is_null()) {
    popup_client_->DidCancel();
  } else {
    std::vector<int> selected_indices;
    base::android::JavaIntArrayToIntVector(env, indices, &selected_indices);
    popup_client_->DidAcceptIndices(selected_indices);
  }
  popup_view_.Reset();
  popup_client_.reset();
}

}  // namespace content

DEFINE_JNI(SelectPopup)
