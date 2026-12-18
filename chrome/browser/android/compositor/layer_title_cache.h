// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_COMPOSITOR_LAYER_TITLE_CACHE_H_
#define CHROME_BROWSER_ANDROID_COMPOSITOR_LAYER_TITLE_CACHE_H_

#include <jni.h>

#include <optional>

#include "base/android/jni_android.h"
#include "base/android/jni_weak_ref.h"
#include "base/containers/id_map.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "cc/resources/ui_resource_client.h"
#include "chrome/android/chrome_jni_headers/LayerTitleCache_shared_jni.h"
#include "components/tab_groups/tab_group_id.h"

namespace cc::slim {
class Layer;
}

namespace ui {
class ResourceManager;
}

namespace android {

class DecorationTabTitle;
class DecorationIconTitle;

// A native component of the Java LayerTitleCache class.  This class
// will build and maintain layers that represent the cached titles in
// the Java class.
class LayerTitleCache {
 public:
  static LayerTitleCache* FromJavaObject(
      const base::android::JavaRef<jobject>& jobj);

  LayerTitleCache(JNIEnv* env,
                  const jni_zero::JavaRef<jobject>& obj,
                  int32_t fade_width,
                  int32_t icon_start_padding,
                  int32_t icon_end_padding,
                  int32_t spinner_resource_id,
                  int32_t spinner_incognito_resource_id,
                  int32_t bubble_inner_dimension,
                  int32_t bubble_outer_dimension,
                  int32_t bubble_offset,
                  int32_t bubble_inner_tint,
                  int32_t bubble_outer_tint,
                  ui::ResourceManager* resource_manager);

  LayerTitleCache(const LayerTitleCache&) = delete;
  LayerTitleCache& operator=(const LayerTitleCache&) = delete;
  virtual ~LayerTitleCache();

  // Called from Java, updates a native cc::slim::Layer based on the new texture
  // information.
  void UpdateLayer(int32_t tab_id,
                   int32_t title_resource_id,
                   int32_t icon_resource_id,
                   bool is_incognito,
                   bool is_rtl,
                   bool show_bubble);

  // Called from Java, updates a native cc::slim::Layer based on the new texture
  // information.
  void UpdateGroupLayer(std::optional<tab_groups::TabGroupId> group_id,
                        int32_t title_resource_id,
                        int32_t avatar_resource_id,
                        int32_t avatar_padding,
                        bool is_incognito,
                        bool is_rtl);

  // Called from Java, updates title without dirtying the icon.
  void UpdateTitle(int32_t tab_id,
                   int32_t title_resource_id,
                   bool is_incognito,
                   bool is_rtl);

  // Called from Java, updates icon.
  void UpdateIcon(int32_t tab_id, int32_t icon_resource_id);

  // Called from Java, updates tab bubble if a shared tab is updated by
  // collaborators.
  void UpdateTabBubble(int32_t tab_id, bool show_bubble);

  // Returns the layer that represents the title of tab of tab_id.
  // Returns NULL if no layer can be found.
  DecorationTabTitle* GetTitleLayer(int tab_id);

  // Returns the layer that represents the title of group of group_id.
  // Returns NULL if no layer can be found.
  DecorationIconTitle* GetGroupTitleLayer(
      const tab_groups::TabGroupId& group_id,
      bool incognito);

 private:
  const int kEmptyWidth = 0;

  base::IDMap<std::unique_ptr<DecorationTabTitle>> layer_cache_;
  std::unordered_map<tab_groups::TabGroupId,
                     std::unique_ptr<DecorationIconTitle>,
                     tab_groups::TabGroupIdHash>
      group_layer_cache_;

  JavaObjectWeakGlobalRef weak_java_title_cache_;
  int fade_width_;
  int icon_start_padding_;
  int icon_end_padding_;

  int spinner_resource_id_;
  int spinner_incognito_resource_id_;

  int bubble_inner_dimension_;
  int bubble_outer_dimension_;
  int bubble_offset_;
  int bubble_inner_tint_;
  int bubble_outer_tint_;

  raw_ptr<ui::ResourceManager> resource_manager_;
};

}  // namespace android

namespace jni_zero {
template <>
struct FromJniTrait<android::LayerTitleCache*, JLayerTitleCache> {
  static android::LayerTitleCache* Convert(JavaRef<JLayerTitleCache> j_obj) {
    return android::LayerTitleCache::FromJavaObject(j_obj);
  }
};
}  // namespace jni_zero

#endif  // CHROME_BROWSER_ANDROID_COMPOSITOR_LAYER_TITLE_CACHE_H_
