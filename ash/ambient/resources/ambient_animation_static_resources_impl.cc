// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "ash/ambient/ambient_ui_settings.h"
#include "ash/ambient/resources/ambient_animation_resource_constants.h"
#include "ash/ambient/resources/ambient_animation_static_resources.h"
#include "ash/ambient/resources/grit/ash_ambient_lottie_resources.h"
#include "ash/ambient/util/ambient_util.h"
#include "ash/webui/personalization_app/mojom/personalization_app.mojom-shared.h"
#include "base/check.h"
#include "base/containers/fixed_flat_map.h"
#include "base/containers/span.h"
#include "base/logging.h"
#include "base/notreached.h"
#include "cc/paint/skottie_wrapper.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/gfx/image/image_skia.h"

namespace ash {
namespace {

using ash::personalization_app::mojom::AmbientTheme;

constexpr auto kAmbientThemeToLottieResourceIdMap =
    base::MakeFixedFlatMap<AmbientTheme, int>(
        {{AmbientTheme::kFeelTheBreeze,
          IDR_ASH_AMBIENT_LOTTIE_LOTTIE_FEEL_THE_BREEZE_ANIMATION_JSON},
         {AmbientTheme::kFloatOnBy,
          IDR_ASH_AMBIENT_LOTTIE_LOTTIE_FLOAT_ON_BY_ANIMATION_JSON}});

// TODO(esum): Look into auto-generating these maps and the one above via a
// build-time script.
constexpr auto kFeelTheBreezeAssetIdToResourceIdMap =
    base::MakeFixedFlatMap<std::string_view, int>({
        {ambient::resources::kClipBottomAssetId,
         IDR_ASH_AMBIENT_LOTTIE_LOTTIE_FEEL_THE_BREEZE_CLIP_BOTTOM_PNG},
        {ambient::resources::kClipTopAssetId,
         IDR_ASH_AMBIENT_LOTTIE_LOTTIE_FEEL_THE_BREEZE_CLIP_TOP_PNG},
        {ambient::resources::kFrameImage1AssetId,
         IDR_ASH_AMBIENT_LOTTIE_LOTTIE_FEEL_THE_BREEZE_FRAME_IMAGE_1_PNG},
        {ambient::resources::kFrameImage2AssetId,
         IDR_ASH_AMBIENT_LOTTIE_LOTTIE_FEEL_THE_BREEZE_FRAME_IMAGE_2_PNG},
        {ambient::resources::kTreeShadowAssetId,
         IDR_ASH_AMBIENT_LOTTIE_LOTTIE_FEEL_THE_BREEZE_TREE_SHADOW_PNG},
        {ambient::resources::kStringAssetId,
         IDR_ASH_AMBIENT_LOTTIE_LOTTIE_FEEL_THE_BREEZE_STRING_PNG},
    });

constexpr auto kFloatOnByAssetIdToResourceIdMap =
    base::MakeFixedFlatMap<std::string_view, int>({
        {ambient::resources::kShadowA1AssetId,
         IDR_ASH_AMBIENT_LOTTIE_LOTTIE_FLOAT_ON_BY_SHADOW_A_1_PNG},
        {ambient::resources::kShadowB1AssetId,
         IDR_ASH_AMBIENT_LOTTIE_LOTTIE_FLOAT_ON_BY_SHADOW_B_1_PNG},
        {ambient::resources::kShadowC1AssetId,
         IDR_ASH_AMBIENT_LOTTIE_LOTTIE_FLOAT_ON_BY_SHADOW_C_1_PNG},
        {ambient::resources::kShadowD1AssetId,
         IDR_ASH_AMBIENT_LOTTIE_LOTTIE_FLOAT_ON_BY_SHADOW_D_1_PNG},
        {ambient::resources::kShadowE1AssetId,
         IDR_ASH_AMBIENT_LOTTIE_LOTTIE_FLOAT_ON_BY_SHADOW_E_1_PNG},
        {ambient::resources::kShadowF1AssetId,
         IDR_ASH_AMBIENT_LOTTIE_LOTTIE_FLOAT_ON_BY_SHADOW_F_1_PNG},
        {ambient::resources::kShadowG1AssetId,
         IDR_ASH_AMBIENT_LOTTIE_LOTTIE_FLOAT_ON_BY_SHADOW_G_1_PNG},
        {ambient::resources::kShadowH1AssetId,
         IDR_ASH_AMBIENT_LOTTIE_LOTTIE_FLOAT_ON_BY_SHADOW_H_1_PNG},
    });

std::optional<int> GetAssetResourceId(AmbientTheme theme,
                                      std::string_view asset_id) {
  switch (theme) {
    case AmbientTheme::kFeelTheBreeze: {
      auto iter = kFeelTheBreezeAssetIdToResourceIdMap.find(asset_id);
      return iter != kFeelTheBreezeAssetIdToResourceIdMap.end()
                 ? std::make_optional(iter->second)
                 : std::nullopt;
    }
    case AmbientTheme::kFloatOnBy: {
      auto iter = kFloatOnByAssetIdToResourceIdMap.find(asset_id);
      return iter != kFloatOnByAssetIdToResourceIdMap.end()
                 ? std::make_optional(iter->second)
                 : std::nullopt;
    }
    case AmbientTheme::kSlideshow:
    case AmbientTheme::kVideo:
      break;
  }
  NOTREACHED() << "Asset/resource ids missing for "
               << ambient::util::AmbientThemeToString(theme);
}

scoped_refptr<cc::SkottieWrapper> CreateSkottieWrapper(
    int lottie_json_resource_id,
    bool serializable) {
  std::string animation_json =
      ui::ResourceBundle::GetSharedInstance().LoadDataResourceString(
          lottie_json_resource_id);
  DCHECK(!animation_json.empty());
  base::span<const uint8_t> lottie_data_bytes =
      base::as_byte_span(animation_json);
  scoped_refptr<cc::SkottieWrapper> animation;
  if (serializable) {
    // Create a serializable SkottieWrapper since the SkottieWrapper may have to
    // be serialized and transmitted over IPC for out-of-process rasterization.
    animation =
        cc::SkottieWrapper::UnsafeCreateSerializable(std::vector<uint8_t>(
            lottie_data_bytes.begin(), lottie_data_bytes.end()));
  } else {
    animation =
        cc::SkottieWrapper::UnsafeCreateNonSerializable(lottie_data_bytes);
  }
  DCHECK(animation);
  DCHECK(animation->is_valid());
  return animation;
}

class AmbientAnimationStaticResourcesImpl
    : public AmbientAnimationStaticResources {
 public:
  AmbientAnimationStaticResourcesImpl(AmbientUiSettings ui_settings,
                                      int lottie_json_resource_id,
                                      bool create_serializable_skottie)
      : ui_settings_(std::move(ui_settings)),
        animation_(CreateSkottieWrapper(lottie_json_resource_id,
                                        create_serializable_skottie)) {
    DCHECK(animation_);
  }

  AmbientAnimationStaticResourcesImpl(
      const AmbientAnimationStaticResourcesImpl&) = delete;
  AmbientAnimationStaticResourcesImpl& operator=(
      const AmbientAnimationStaticResourcesImpl&) = delete;

  ~AmbientAnimationStaticResourcesImpl() override = default;

  const scoped_refptr<cc::SkottieWrapper>& GetSkottieWrapper() const override {
    return animation_;
  }

  gfx::ImageSkia GetStaticImageAsset(std::string_view asset_id) const override {
    std::optional<int> resource_id =
        GetAssetResourceId(ui_settings_.theme(), asset_id);
    if (!resource_id.has_value()) {
      return gfx::ImageSkia();
    }

    const gfx::ImageSkia* image =
        ui::ResourceBundle::GetSharedInstance().GetImageSkiaNamed(*resource_id);
    DCHECK(image) << asset_id;
    return *image;
  }

  const AmbientUiSettings& GetUiSettings() const override {
    return ui_settings_;
  }

 private:
  const AmbientUiSettings ui_settings_;
  // The skottie animation object built off of the animation json string
  // loaded from the resource pak.
  const scoped_refptr<cc::SkottieWrapper> animation_;
};

}  // namespace

// static
std::unique_ptr<AmbientAnimationStaticResources>
AmbientAnimationStaticResources::Create(AmbientUiSettings ui_settings,
                                        bool serializable) {
  auto iter = kAmbientThemeToLottieResourceIdMap.find(ui_settings.theme());
  if (iter == kAmbientThemeToLottieResourceIdMap.end()) {
    return nullptr;
  }

  return std::make_unique<AmbientAnimationStaticResourcesImpl>(
      std::move(ui_settings), iter->second, serializable);
}

}  // namespace ash
