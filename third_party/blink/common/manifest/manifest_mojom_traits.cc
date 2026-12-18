// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/public/common/manifest/manifest_mojom_traits.h"

#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/utf_string_conversions.h"
#include "mojo/public/cpp/base/string16_mojom_traits.h"
#include "mojo/public/cpp/bindings/type_converter.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "third_party/blink/public/common/manifest/manifest_invariants.h"
#include "third_party/blink/public/common/manifest/manifest_util.h"
#include "third_party/blink/public/common/safe_url_pattern.h"
#include "third_party/blink/public/mojom/manifest/display_mode.mojom.h"
#include "third_party/blink/public/mojom/manifest/manifest.mojom-data-view.h"
#include "third_party/blink/public/mojom/manifest/manifest.mojom.h"
#include "third_party/blink/public/mojom/manifest/manifest_launch_handler.mojom.h"
#include "ui/gfx/geometry/mojom/geometry_mojom_traits.h"
#include "url/mojom/origin_mojom_traits.h"
#include "url/mojom/url_gurl_mojom_traits.h"
#include "url/url_constants.h"
#include "url/url_util.h"

namespace mojo {
namespace {

// A wrapper around std::optional<std::u16string> so a custom StructTraits
// specialization can enforce maximum string length.
//
// NOTE: Do NOT use `TruncatedString16` in newly typemapped Manifest structs or
// `blink::Manifest` itself. Because `blink::ManifestParser` populates
// `mojom::blink::Manifest` directly without 4 KiB truncation (unlike URLs,
// where `url::kMaxURLChars` is enforced in both Blink and non-Blink Mojo traits
// and checked in `blink::ManifestManager::ResolveCallbacks`), using
// `TruncatedString16` causes valid manifests with strings > 4 KiB from the
// renderer to fail Mojo deserialization. See `internal::TruncateString16` in
// `manifest_mojom_traits.h` for details.
struct TruncatedString16 {
  std::optional<std::u16string> string;
};

std::optional<std::string> ConvertOptionalString16(
    const TruncatedString16& string) {
  return string.string.has_value()
             ? std::make_optional(base::UTF16ToUTF8(string.string.value()))
             : std::nullopt;
}

}  // namespace

template <>
struct StructTraits<mojo_base::mojom::String16DataView, TruncatedString16> {
  static void SetToNull(TruncatedString16* output) { output->string.reset(); }

  static bool Read(mojo_base::mojom::String16DataView input,
                   TruncatedString16* output) {
    if (input.is_null()) {
      output->string.reset();
      return true;
    }
    mojo::ArrayDataView<uint16_t> buffer_view;
    input.GetDataDataView(&buffer_view);
    if (buffer_view.size() > 4 * 1024)
      return false;

    output->string.emplace();
    return StructTraits<mojo_base::mojom::String16DataView,
                        std::u16string>::Read(input, &output->string.value());
  }
};

bool StructTraits<blink::mojom::ManifestImageResourceDataView,
                  ::blink::Manifest::ImageResource>::
    Read(blink::mojom::ManifestImageResourceDataView data,
         ::blink::Manifest::ImageResource* out) {
  if (!data.ReadSrc(&out->src))
    return false;

  if (!out->src.is_valid()) {
    return false;
  }

  TruncatedString16 string;
  if (!data.ReadType(&string))
    return false;

  if (!string.string)
    return false;

  out->type = *std::move(string.string);

  if (!data.ReadSizes(&out->sizes))
    return false;

  if (!data.ReadPurpose(&out->purpose))
    return false;

  return true;
}

bool StructTraits<blink::mojom::ManifestShortcutItemDataView,
                  ::blink::Manifest::ShortcutItem>::
    Read(blink::mojom::ManifestShortcutItemDataView data,
         ::blink::Manifest::ShortcutItem* out) {
  if (!data.ReadName(&out->name))
    return false;

  TruncatedString16 string;
  if (!data.ReadShortName(&string))
    return false;
  out->short_name = std::move(string.string);

  if (!data.ReadDescription(&string))
    return false;
  out->description = std::move(string.string);

  if (!data.ReadUrl(&out->url))
    return false;

  if (!data.ReadIcons(&out->icons))
    return false;

  if (!data.ReadIconsLocalized(&out->icons_localized)) {
    return false;
  }

  if (!data.ReadNameLocalized(&out->name_localized)) {
    return false;
  }

  if (!data.ReadShortNameLocalized(&out->short_name_localized)) {
    return false;
  }

  if (!data.ReadDescriptionLocalized(&out->description_localized)) {
    return false;
  }

  return true;
}

bool StructTraits<blink::mojom::ManifestRelatedApplicationDataView,
                  ::blink::Manifest::RelatedApplication>::
    Read(blink::mojom::ManifestRelatedApplicationDataView data,
         ::blink::Manifest::RelatedApplication* out) {
  TruncatedString16 string;
  if (!data.ReadPlatform(&string))
    return false;
  out->platform = std::move(string.string);

  std::optional<GURL> url;
  if (!data.ReadUrl(&url))
    return false;
  out->url = std::move(url).value_or(GURL());

  if (!data.ReadId(&string))
    return false;
  out->id = std::move(string.string);

  return !out->url.is_empty() || out->id;
}

bool StructTraits<blink::mojom::ManifestFileFilterDataView,
                  ::blink::Manifest::FileFilter>::
    Read(blink::mojom::ManifestFileFilterDataView data,
         ::blink::Manifest::FileFilter* out) {
  TruncatedString16 name;
  if (!data.ReadName(&name))
    return false;

  if (!name.string)
    return false;

  out->name = *std::move(name.string);

  if (!data.ReadAccept(&out->accept))
    return false;

  return true;
}

bool StructTraits<blink::mojom::ManifestShareTargetParamsDataView,
                  ::blink::Manifest::ShareTargetParams>::
    Read(blink::mojom::ManifestShareTargetParamsDataView data,
         ::blink::Manifest::ShareTargetParams* out) {
  TruncatedString16 string;
  if (!data.ReadText(&string))
    return false;
  out->text = std::move(string.string);

  if (!data.ReadTitle(&string))
    return false;
  out->title = std::move(string.string);

  if (!data.ReadUrl(&string))
    return false;
  out->url = std::move(string.string);

  if (!data.ReadFiles(&out->files))
    return false;

  return true;
}

bool StructTraits<blink::mojom::ManifestShareTargetDataView,
                  ::blink::Manifest::ShareTarget>::
    Read(blink::mojom::ManifestShareTargetDataView data,
         ::blink::Manifest::ShareTarget* out) {
  if (!data.ReadAction(&out->action))
    return false;

  if (!data.ReadMethod(&out->method))
    return false;

  if (!data.ReadEnctype(&out->enctype))
    return false;

  return data.ReadParams(&out->params);
}

bool StructTraits<blink::mojom::ManifestLaunchHandlerDataView,
                  ::blink::Manifest::LaunchHandler>::
    Read(blink::mojom::ManifestLaunchHandlerDataView data,
         ::blink::Manifest::LaunchHandler* out) {
  if (!data.ReadClientMode(&out->client_mode_)) {
    return false;
  }

  return true;
}

bool StructTraits<blink::mojom::ManifestTranslationItemDataView,
                  ::blink::Manifest::TranslationItem>::
    Read(blink::mojom::ManifestTranslationItemDataView data,
         ::blink::Manifest::TranslationItem* out) {
  TruncatedString16 string;
  if (!data.ReadName(&string))
    return false;
  out->name = ConvertOptionalString16(string);

  if (!data.ReadShortName(&string))
    return false;
  out->short_name = ConvertOptionalString16(string);

  if (!data.ReadDescription(&string))
    return false;
  out->description = ConvertOptionalString16(string);

  return true;
}

bool StructTraits<blink::mojom::HomeTabParamsDataView,
                  ::blink::Manifest::HomeTabParams>::
    Read(blink::mojom::HomeTabParamsDataView data,
         ::blink::Manifest::HomeTabParams* out) {
  if (!data.ReadIcons(&out->icons)) {
    return false;
  }

  if (!data.ReadScopePatterns(&out->scope_patterns)) {
    return false;
  }

  return true;
}

bool StructTraits<blink::mojom::NewTabButtonParamsDataView,
                  ::blink::Manifest::NewTabButtonParams>::
    Read(blink::mojom::NewTabButtonParamsDataView data,
         ::blink::Manifest::NewTabButtonParams* out) {
  return data.ReadUrl(&out->url);
}

bool StructTraits<blink::mojom::ManifestLocalizedTextObjectDataView,
                  ::blink::Manifest::ManifestLocalizedTextObject>::
    Read(blink::mojom::ManifestLocalizedTextObjectDataView data,
         ::blink::Manifest::ManifestLocalizedTextObject* out) {
  if (!data.ReadValue(&out->value)) {
    return false;
  }

  out->dir = data.dir();

  if (!data.ReadLang(&out->lang)) {
    return false;
  }

  return true;
}

blink::mojom::HomeTabUnionDataView::Tag
UnionTraits<blink::mojom::HomeTabUnionDataView,
            ::blink::Manifest::TabStrip::HomeTab>::
    GetTag(const ::blink::Manifest::TabStrip::HomeTab& value) {
  if (std::holds_alternative<blink::mojom::TabStripMemberVisibility>(value)) {
    return blink::mojom::HomeTabUnion::Tag::kVisibility;
  } else {
    return blink::mojom::HomeTabUnion::Tag::kParams;
  }
}

bool UnionTraits<blink::mojom::HomeTabUnionDataView,
                 ::blink::Manifest::TabStrip::HomeTab>::
    Read(blink::mojom::HomeTabUnionDataView data,
         blink::Manifest::TabStrip::HomeTab* out) {
  switch (data.tag()) {
    case blink::mojom::HomeTabUnionDataView::Tag::kVisibility: {
      ::blink::mojom::TabStripMemberVisibility visibility;
      if (!data.ReadVisibility(&visibility))
        return false;
      *out = visibility;
      return true;
    }
    case blink::mojom::HomeTabUnionDataView::Tag::kParams: {
      ::blink::Manifest::HomeTabParams params;
      if (!data.ReadParams(&params))
        return false;
      *out = params;
      return true;
    }
  }
  return false;
}

bool StructTraits<blink::mojom::ManifestTabStripDataView,
                  ::blink::Manifest::TabStrip>::
    Read(blink::mojom::ManifestTabStripDataView data,
         ::blink::Manifest::TabStrip* out) {
  if (!data.ReadHomeTab(&out->home_tab))
    return false;

  if (!data.ReadNewTabButton(&out->new_tab_button))
    return false;

  return true;
}

bool StructTraits<blink::mojom::DisplayOverrideItemDataView,
                  ::blink::Manifest::DisplayOverride>::
    Read(blink::mojom::DisplayOverrideItemDataView data,
         ::blink::Manifest::DisplayOverride* out) {
  blink::mojom::DisplayMode display_mode;
  if (!data.ReadDisplay(&display_mode)) {
    return false;
  }

  if (!blink::IsValidManifestDisplayMode(display_mode)) {
    return false;
  }

  std::vector<::blink::SafeUrlPattern> url_patterns;
  if (!data.ReadUrlPatterns(&url_patterns)) {
    return false;
  }

  // `url_patterns` are only allowed in `kUnframed` display mode.
  if (display_mode != blink::mojom::DisplayMode::kUnframed &&
      !url_patterns.empty()) {
    return false;
  }

  if (display_mode == blink::mojom::DisplayMode::kUnframed) {
    *out = ::blink::Manifest::DisplayOverride::CreateUnframed(
        std::move(url_patterns));
  } else {
    *out = ::blink::Manifest::DisplayOverride::Create(display_mode);
  }

  return true;
}

bool StructTraits<blink::mojom::ManifestScreenshotDataView,
                  ::blink::Manifest::Screenshot>::
    Read(blink::mojom::ManifestScreenshotDataView data,
         ::blink::Manifest::Screenshot* out) {
  if (!data.ReadImage(&out->image)) {
    return false;
  }
  if (!data.ReadFormFactor(&out->form_factor)) {
    return false;
  }
  if (!data.ReadLabel(&out->label)) {
    return false;
  }
  return true;
}

bool StructTraits<blink::mojom::ManifestFileHandlerDataView,
                  ::blink::Manifest::FileHandler>::
    Read(blink::mojom::ManifestFileHandlerDataView data,
         ::blink::Manifest::FileHandler* out) {
  if (!data.ReadAction(&out->action)) {
    return false;
  }
  if (!data.ReadName(&out->name)) {
    return false;
  }
  if (!data.ReadAccept(&out->accept)) {
    return false;
  }
  return data.ReadLaunchType(&out->launch_type);
}

bool StructTraits<blink::mojom::ManifestProtocolHandlerDataView,
                  ::blink::Manifest::ProtocolHandler>::
    Read(blink::mojom::ManifestProtocolHandlerDataView data,
         ::blink::Manifest::ProtocolHandler* out) {
  if (!data.ReadProtocol(&out->protocol)) {
    return false;
  }
  return data.ReadUrl(&out->url);
}

bool StructTraits<blink::mojom::ManifestScopeExtensionDataView,
                  ::blink::Manifest::ScopeExtension>::
    Read(blink::mojom::ManifestScopeExtensionDataView data,
         ::blink::Manifest::ScopeExtension* out) {
  out->has_origin_wildcard = data.has_origin_wildcard();
  return data.ReadOrigin(&out->origin);
}

bool StructTraits<blink::mojom::ManifestLockScreenDataView,
                  ::blink::Manifest::LockScreen>::
    Read(blink::mojom::ManifestLockScreenDataView data,
         ::blink::Manifest::LockScreen* out) {
  return data.ReadStartUrl(&out->start_url);
}

bool StructTraits<blink::mojom::ManifestNoteTakingDataView,
                  ::blink::Manifest::NoteTaking>::
    Read(blink::mojom::ManifestNoteTakingDataView data,
         ::blink::Manifest::NoteTaking* out) {
  return data.ReadNewNoteUrl(&out->new_note_url);
}

bool StructTraits<blink::mojom::ManifestMigrateFromDataView,
                  ::blink::Manifest::MigrateFrom>::
    Read(blink::mojom::ManifestMigrateFromDataView data,
         ::blink::Manifest::MigrateFrom* out) {
  if (!data.ReadId(&out->id)) {
    return false;
  }
  if (!data.ReadInstallUrl(&out->install_url)) {
    return false;
  }
  return data.ReadBehavior(&out->behavior);
}

bool StructTraits<blink::mojom::ManifestMigrateToDataView,
                  ::blink::Manifest::MigrateTo>::
    Read(blink::mojom::ManifestMigrateToDataView data,
         ::blink::Manifest::MigrateTo* out) {
  if (!data.ReadId(&out->id)) {
    return false;
  }
  return data.ReadInstallUrl(&out->install_url);
}

base::expected<void, mojo::DeserializationError>
StructTraits<blink::mojom::ManifestDataView, ::blink::Manifest>::Read(
    blink::mojom::ManifestDataView data,
    ::blink::Manifest* out) {
  auto manifest_data = base::MakeRefCounted<::blink::Manifest::Data>();
  // LINT.IfChange(ManifestStructTraitsRead)
  if (!data.ReadManifestUrl(&manifest_data->manifest_url)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadDir(&manifest_data->dir)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadLang(&manifest_data->lang)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadName(&manifest_data->name)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadShortName(&manifest_data->short_name)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadDescription(&manifest_data->description)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadId(&manifest_data->id)) {
    return base::unexpected(mojo::DeserializationError());
  }
  manifest_data->has_custom_id = data.has_custom_id();
  if (!data.ReadStartUrl(&manifest_data->start_url)) {
    return base::unexpected(mojo::DeserializationError());
  }
  manifest_data->has_valid_specified_start_url =
      data.has_valid_specified_start_url();
  if (!data.ReadDisplay(&manifest_data->display)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadDisplayOverride(&manifest_data->display_override)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadOrientation(&manifest_data->orientation)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadIcons(&manifest_data->icons)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadScreenshots(&manifest_data->screenshots)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadShortcuts(&manifest_data->shortcuts)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadShareTarget(&manifest_data->share_target)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadFileHandlers(&manifest_data->file_handlers)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadProtocolHandlers(&manifest_data->protocol_handlers)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadScopeExtensions(&manifest_data->scope_extensions)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadLockScreen(&manifest_data->lock_screen)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadNoteTaking(&manifest_data->note_taking)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadRelatedApplications(&manifest_data->related_applications)) {
    return base::unexpected(mojo::DeserializationError());
  }
  manifest_data->prefer_related_applications =
      data.prefer_related_applications();
  if (!data.ReadMigrateFrom(&manifest_data->migrate_from)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadMigrateTo(&manifest_data->migrate_to)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadThemeColor(&manifest_data->theme_color)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadBackgroundColor(&manifest_data->background_color)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadGcmSenderId(&manifest_data->gcm_sender_id)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadScope(&manifest_data->scope)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadUpdateManifestUrl(&manifest_data->update_manifest_url)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadLaunchHandler(&manifest_data->launch_handler)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadTranslations(&manifest_data->translations)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadDarkThemeColor(&manifest_data->dark_theme_color)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadDarkBackgroundColor(&manifest_data->dark_background_color)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadTabStrip(&manifest_data->tab_strip)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadVersion(&manifest_data->version)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadNameLocalized(&manifest_data->name_localized)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadShortNameLocalized(&manifest_data->short_name_localized)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadDescriptionLocalized(&manifest_data->description_localized)) {
    return base::unexpected(mojo::DeserializationError());
  }
  if (!data.ReadIconsLocalized(&manifest_data->icons_localized)) {
    return base::unexpected(mojo::DeserializationError());
  }
  // LINT.ThenChange(
  //   //third_party/blink/public/common/manifest/manifest.h:ManifestFields,
  //   //third_party/blink/public/mojom/manifest/manifest.mojom:ManifestFields,
  //   //third_party/blink/common/manifest/manifest.cc:ManifestEquality,
  //   //third_party/blink/common/manifest/manifest_unittest.cc:ManifestEqualityTest,
  //   //third_party/blink/common/manifest/manifest_mojom_traits_unittest.cc:ManifestMojomRoundTripFields
  // )

  ::blink::Manifest candidate(std::move(manifest_data));
  if (auto error = candidate.ValidateInvariants()) {
    base::UmaHistogramEnumeration("WebApp.Manifest.InvariantViolation", *error);
    return base::unexpected(
        mojo::DeserializationError::CustomCode(static_cast<int>(*error)));
  }

  *out = std::move(candidate);
  return base::ok();
}

}  // namespace mojo
