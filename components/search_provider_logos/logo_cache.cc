// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/search_provider_logos/logo_cache.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_number_conversions.h"
#include "base/values.h"
#include "components/search_provider_logos/logo_cache_dir.h"

namespace search_provider_logos {

namespace {

// The cached logo metadata is persisted as JSON using these keys.
const char kSourceUrlKey[] = "url";
const char kExpirationTimeKey[] = "expiration_time";
const char kCanShowAfterExpirationKey[] = "can_show_after_expiration";
const char kFingerprintKey[] = "fingerprint";
const char kTypeKey[] = "type";
const char kOnClickURLKey[] = "on_click_url";
const char kFullPageURLKey[] = "full_page_url";
const char kAltTextKey[] = "alt_text";
const char kMimeTypeKey[] = "mime_type";
const char kDarkMimeTypeKey[] = "dark_mime_type";
const char kNumBytesKey[] = "num_bytes";
const char kDarkNumBytesKey[] = "dark_num_bytes";
constexpr char kSuperGNumBytesKey[] = "super_g_num_bytes";
constexpr char kDarkSuperGNumBytesKey[] = "dark_super_g_num_bytes";
const char kAnimatedUrlKey[] = "animated_url";
const char kDarkAnimatedUrlKey[] = "dark_animated_url";
const char kLogUrlKey[] = "log_url";
const char kDarkLogUrlKey[] = "dark_log_url";
const char kCtaLogUrlKey[] = "cta_log_url";
const char kDarkCtaLogUrlKey[] = "dark_cta_log_url";
const char kShortLinkKey[] = "short_link";
const char kWidthPx[] = "width_px";
const char kHeightPx[] = "height_px";
const char kDarkWidthPx[] = "dark_width_px";
const char kDarkHeightPx[] = "dark_height_px";
const char kIframeWidthPx[] = "iframe_width_px";
const char kIframeHeightPx[] = "iframe_height_px";
const char kDarkBackgroundColorKey[] = "dark_background_color";

const char kShareButtonX[] = "share_button_x";
const char kShareButtonY[] = "share_button_y";
const char kShareButtonOpacity[] = "share_button_opacity";
const char kShareButtonIcon[] = "share_button_icon";
const char kShareButtonBg[] = "share_button_bg";
const char kDarkShareButtonX[] = "dark_share_button_x";
const char kDarkShareButtonY[] = "dark_share_button_y";
const char kDarkShareButtonOpacity[] = "dark_share_button_opacity";
const char kDarkShareButtonIcon[] = "dark_share_button_icon";
const char kDarkShareButtonBg[] = "dark_share_button_bg";

const char kMuralUrl[] = "mural_url";
const char kDarkMuralUrl[] = "dark_mural_url";
const char kIsMuralAnimatedGif[] = "is_mural_animated_gif";
const char kIsDarkMuralAnimatedGif[] = "is_dark_mural_animated_gif";
const char kMuralWidthPx[] = "mural_width_px";
const char kMuralHeightPx[] = "mural_height_px";
const char kDarkMuralWidthPx[] = "dark_mural_width_px";
const char kDarkMuralHeightPx[] = "dark_mural_height_px";
const char kMuralCoreContentWidthPx[] = "mural_core_content_width_px";
const char kMuralCoreContentHeightPx[] = "mural_core_content_height_px";
const char kMuralCoreContentLeftPx[] = "mural_core_content_left_px";
const char kMuralCoreContentTopPx[] = "mural_core_content_top_px";
const char kDarkMuralCoreContentWidthPx[] = "dark_mural_core_content_width_px";
const char kDarkMuralCoreContentHeightPx[] =
    "dark_mural_core_content_height_px";
const char kDarkMuralCoreContentLeftPx[] = "dark_mural_core_content_left_px";
const char kDarkMuralCoreContentTopPx[] = "dark_mural_core_content_top_px";

const char kSuperGUrlKey[] = "super_g_url";
const char kDarkSuperGUrlKey[] = "dark_super_g_url";
const char kSmallUrlKey[] = "small_url";
const char kSmallWidthPxKey[] = "small_width_px";
const char kSmallHeightPxKey[] = "small_height_px";
const char kDarkSmallUrlKey[] = "dark_small_url";
const char kDarkSmallWidthPxKey[] = "dark_small_width_px";
const char kDarkSmallHeightPxKey[] = "dark_small_height_px";

const char kLogoType[] = "LOGO";
const char kSimpleType[] = "SIMPLE";
const char kAnimatedType[] = "ANIMATED";
const char kInteractiveType[] = "INTERACTIVE";

constexpr base::FilePath::CharType kLogoFileName[] = FILE_PATH_LITERAL("logo");
constexpr base::FilePath::CharType kDarkLogoFileName[] =
    FILE_PATH_LITERAL("dark_logo");
constexpr base::FilePath::CharType kSuperGLogoFileName[] =
    FILE_PATH_LITERAL("super_g_logo");
constexpr base::FilePath::CharType kDarkSuperGLogoFileName[] =
    FILE_PATH_LITERAL("dark_super_g_logo");
constexpr base::FilePath::CharType kMetadataFileName[] =
    FILE_PATH_LITERAL("metadata");

bool GetTimeValue(const base::DictValue& dict,
                  const std::string& key,
                  base::Time* time) {
  const std::string* str = dict.FindString(key);
  int64_t internal_time_value;
  if (str && base::StringToInt64(*str, &internal_time_value)) {
    *time = base::Time::FromInternalValue(internal_time_value);
    return true;
  }
  return false;
}

void SetTimeValue(base::DictValue& dict,
                  const std::string& key,
                  const base::Time& time) {
  int64_t internal_time_value = time.ToInternalValue();
  dict.Set(key, base::NumberToString(internal_time_value));
}

LogoType LogoTypeFromString(std::string_view type) {
  if (type == kLogoType) {
    return LogoType::LOGO;
  }
  if (type == kSimpleType) {
    return LogoType::SIMPLE;
  }
  if (type == kAnimatedType) {
    return LogoType::ANIMATED;
  }
  if (type == kInteractiveType) {
    return LogoType::INTERACTIVE;
  }
  LOG(WARNING) << "invalid type " << type;
  return LogoType::LOGO;
}

std::string LogoTypeToString(LogoType type) {
  switch (type) {
    case LogoType::LOGO:
      return kLogoType;
    case LogoType::SIMPLE:
      return kSimpleType;
    case LogoType::ANIMATED:
      return kAnimatedType;
    case LogoType::INTERACTIVE:
      return kInteractiveType;
  }
  NOTREACHED();
}

void DeleteLogoAndMetadataInDir(LogoCacheDir& dir) {
  dir.RemoveFile(kLogoFileName);
  dir.RemoveFile(kDarkLogoFileName);
  dir.RemoveFile(kSuperGLogoFileName);
  dir.RemoveFile(kDarkSuperGLogoFileName);
  dir.RemoveFile(kMetadataFileName);
}

// Reads `filename` from `dir` and verifies its length matches `expected_bytes`.
// Returns `std::nullopt` on read failure or size mismatch (deleting corrupt
// cache files on mismatch), a null `scoped_refptr` when `expected_bytes == 0`,
// or the encoded image bytes otherwise.
std::optional<scoped_refptr<base::RefCountedString>> ReadImageInDir(
    LogoCacheDir& dir,
    const base::FilePath::CharType* filename,
    int expected_bytes) {
  CHECK_GE(expected_bytes, 0);
  if (expected_bytes == 0) {
    return nullptr;
  }
  auto data = base::MakeRefCounted<base::RefCountedString>();
  if (!dir.ReadFile(filename, &data->as_string())) {
    return std::nullopt;
  }
  if (data->size() != static_cast<size_t>(expected_bytes)) {
    // Delete corrupt metadata and logo.
    DeleteLogoAndMetadataInDir(dir);
    return std::nullopt;
  }
  return data;
}

}  // namespace

LogoCache::LogoCache(const base::FilePath& cache_directory)
    : cache_directory_(cache_directory.StripTrailingSeparators()),
      metadata_is_valid_(false) {
  // The LogoCache can be constructed on any thread, as long as it's used
  // on a single sequence after construction.
  DETACH_FROM_SEQUENCE(sequence_checker_);
}

LogoCache::~LogoCache() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void LogoCache::UpdateCachedLogoMetadata(const LogoMetadata& metadata) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(metadata_);
  DCHECK_EQ(metadata_->fingerprint, metadata.fingerprint);

  UpdateMetadata(std::make_unique<LogoMetadata>(metadata));
  WriteMetadata();
}

const LogoMetadata* LogoCache::GetCachedLogoMetadata() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ReadMetadataIfNeeded();
  return metadata_.get();
}

void LogoCache::SetCachedLogo(const EncodedLogo* logo) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!logo) {
    UpdateMetadata(nullptr);
    DeleteLogoAndMetadata();
    return;
  }

  logo_num_bytes_ = logo->encoded_image
                        ? base::checked_cast<int>(logo->encoded_image->size())
                        : 0;
  dark_logo_num_bytes_ =
      logo->dark_encoded_image
          ? base::checked_cast<int>(logo->dark_encoded_image->size())
          : 0;
  super_g_num_bytes_ =
      logo->super_g_encoded_image
          ? base::checked_cast<int>(logo->super_g_encoded_image->size())
          : 0;
  dark_super_g_num_bytes_ =
      logo->dark_super_g_encoded_image
          ? base::checked_cast<int>(logo->dark_super_g_encoded_image->size())
          : 0;
  UpdateMetadata(std::make_unique<LogoMetadata>(logo->metadata));
  WriteLogo(logo->encoded_image, logo->dark_encoded_image,
            logo->super_g_encoded_image, logo->dark_super_g_encoded_image);
}

std::unique_ptr<EncodedLogo> LogoCache::GetCachedLogo() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  ReadMetadataIfNeeded();
  if (!metadata_)
    return nullptr;

  LogoCacheDir dir =
      LogoCacheDir::Open(cache_directory_, /*create_if_missing=*/false);
  if (!dir.IsValid()) {
    UpdateMetadata(nullptr);
    return nullptr;
  }

  auto encoded_image = ReadImageInDir(dir, kLogoFileName, logo_num_bytes_);
  auto dark_encoded_image =
      ReadImageInDir(dir, kDarkLogoFileName, dark_logo_num_bytes_);
  auto super_g_encoded_image =
      ReadImageInDir(dir, kSuperGLogoFileName, super_g_num_bytes_);
  auto dark_super_g_encoded_image =
      ReadImageInDir(dir, kDarkSuperGLogoFileName, dark_super_g_num_bytes_);
  if (!encoded_image || !dark_encoded_image || !super_g_encoded_image ||
      !dark_super_g_encoded_image) {
    UpdateMetadata(nullptr);
    return nullptr;
  }

  auto logo = std::make_unique<EncodedLogo>();
  logo->encoded_image = std::move(*encoded_image);
  logo->dark_encoded_image = std::move(*dark_encoded_image);
  logo->super_g_encoded_image = std::move(*super_g_encoded_image);
  logo->dark_super_g_encoded_image = std::move(*dark_super_g_encoded_image);
  logo->metadata = *metadata_;
  return logo;
}

// static
std::unique_ptr<LogoMetadata> LogoCache::LogoMetadataFromString(
    const std::string& str,
    int* logo_num_bytes,
    int* dark_logo_num_bytes,
    int* super_g_num_bytes,
    int* dark_super_g_num_bytes) {
  std::optional<base::Value> value =
      base::JSONReader::Read(str, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  if (!value) {
    return nullptr;
  }
  const base::DictValue* dict = value->GetIfDict();
  if (!dict) {
    return nullptr;
  }

  // These helpers replace the deprecated analogous methods on
  // base::DictionaryValue, so as to maintain the early exit behavior in the if
  // predicate below.
  auto get_string = [dict](const char* key, std::string* ret) -> bool {
    const std::string* v = dict->FindString(key);
    if (v)
      *ret = *v;
    return v != nullptr;
  };
  auto get_boolean = [dict](const char* key, bool* ret) -> bool {
    std::optional<bool> v = dict->FindBool(key);
    if (v.has_value())
      *ret = v.value();
    return v.has_value();
  };
  auto get_integer = [dict](const char* key, int* ret) -> bool {
    std::optional<int> v = dict->FindInt(key);
    if (v.has_value())
      *ret = v.value();
    return v.has_value();
  };
  auto get_double = [dict](const char* key, double* ret) -> bool {
    std::optional<double> v = dict->FindDouble(key);
    if (v.has_value())
      *ret = v.value();
    return v.has_value();
  };

  std::unique_ptr<LogoMetadata> metadata(new LogoMetadata());
  std::string source_url;
  std::string type;
  std::string on_click_url;
  std::string full_page_url;
  std::string animated_url;
  std::string dark_animated_url;
  std::string log_url;
  std::string dark_log_url;
  std::string cta_log_url;
  std::string dark_cta_log_url;
  std::string short_link;
  std::string mural_url;
  std::string dark_mural_url;
  std::string super_g_url;
  std::string dark_super_g_url;
  std::string small_url;
  std::string dark_small_url;
  if (!get_string(kSourceUrlKey, &source_url) ||
      !get_string(kFingerprintKey, &metadata->fingerprint) ||
      !get_string(kTypeKey, &type) ||
      !get_string(kOnClickURLKey, &on_click_url) ||
      !get_string(kFullPageURLKey, &full_page_url) ||
      !get_string(kAltTextKey, &metadata->alt_text) ||
      !get_string(kAnimatedUrlKey, &animated_url) ||
      !get_string(kDarkAnimatedUrlKey, &dark_animated_url) ||
      !get_string(kLogUrlKey, &log_url) ||
      !get_string(kDarkLogUrlKey, &dark_log_url) ||
      !get_string(kCtaLogUrlKey, &cta_log_url) ||
      !get_string(kDarkCtaLogUrlKey, &dark_cta_log_url) ||
      !get_string(kShortLinkKey, &short_link) ||
      !get_string(kMimeTypeKey, &metadata->mime_type) ||
      !get_string(kDarkMimeTypeKey, &metadata->dark_mime_type) ||
      !get_boolean(kCanShowAfterExpirationKey,
                   &metadata->can_show_after_expiration) ||
      !get_integer(kNumBytesKey, logo_num_bytes) ||
      !get_integer(kDarkNumBytesKey, dark_logo_num_bytes) ||
      !get_integer(kSuperGNumBytesKey, super_g_num_bytes) ||
      !get_integer(kDarkSuperGNumBytesKey, dark_super_g_num_bytes) ||
      !get_integer(kShareButtonX, &metadata->share_button_x) ||
      !get_integer(kShareButtonY, &metadata->share_button_y) ||
      !get_double(kShareButtonOpacity, &metadata->share_button_opacity) ||
      !get_string(kShareButtonIcon, &metadata->share_button_icon) ||
      !get_string(kShareButtonBg, &metadata->share_button_bg) ||
      !get_integer(kDarkShareButtonX, &metadata->dark_share_button_x) ||
      !get_integer(kDarkShareButtonY, &metadata->dark_share_button_y) ||
      !get_double(kDarkShareButtonOpacity,
                  &metadata->dark_share_button_opacity) ||
      !get_string(kDarkShareButtonIcon, &metadata->dark_share_button_icon) ||
      !get_string(kDarkShareButtonBg, &metadata->dark_share_button_bg) ||
      !get_string(kMuralUrl, &mural_url) ||
      !get_string(kDarkMuralUrl, &dark_mural_url) ||
      !get_boolean(kIsMuralAnimatedGif,
                   &metadata->mural_metadata.is_animated_gif) ||
      !get_boolean(kIsDarkMuralAnimatedGif,
                   &metadata->dark_mural_metadata.is_animated_gif) ||
      !get_integer(kMuralWidthPx, &metadata->mural_metadata.width_px) ||
      !get_integer(kMuralHeightPx, &metadata->mural_metadata.height_px) ||
      !get_integer(kDarkMuralWidthPx,
                   &metadata->dark_mural_metadata.width_px) ||
      !get_integer(kDarkMuralHeightPx,
                   &metadata->dark_mural_metadata.height_px) ||
      !get_integer(kMuralCoreContentWidthPx,
                   &metadata->mural_metadata.core_content_area.width_px) ||
      !get_integer(kMuralCoreContentHeightPx,
                   &metadata->mural_metadata.core_content_area.height_px) ||
      !get_integer(kMuralCoreContentLeftPx,
                   &metadata->mural_metadata.core_content_area.left_px) ||
      !get_integer(kMuralCoreContentTopPx,
                   &metadata->mural_metadata.core_content_area.top_px) ||
      !get_integer(kDarkMuralCoreContentWidthPx,
                   &metadata->dark_mural_metadata.core_content_area.width_px) ||
      !get_integer(
          kDarkMuralCoreContentHeightPx,
          &metadata->dark_mural_metadata.core_content_area.height_px) ||
      !get_integer(kDarkMuralCoreContentLeftPx,
                   &metadata->dark_mural_metadata.core_content_area.left_px) ||
      !get_integer(kDarkMuralCoreContentTopPx,
                   &metadata->dark_mural_metadata.core_content_area.top_px) ||
      !get_string(kSuperGUrlKey, &super_g_url) ||
      !get_string(kDarkSuperGUrlKey, &dark_super_g_url) ||
      !get_string(kSmallUrlKey, &small_url) ||
      !get_integer(kSmallWidthPxKey, &metadata->small_width_px) ||
      !get_integer(kSmallHeightPxKey, &metadata->small_height_px) ||
      !get_string(kDarkSmallUrlKey, &dark_small_url) ||
      !get_integer(kDarkSmallWidthPxKey, &metadata->dark_small_width_px) ||
      !get_integer(kDarkSmallHeightPxKey, &metadata->dark_small_height_px) ||
      !get_integer(kWidthPx, &metadata->width_px) ||
      !get_integer(kHeightPx, &metadata->height_px) ||
      !get_integer(kDarkWidthPx, &metadata->dark_width_px) ||
      !get_integer(kDarkHeightPx, &metadata->dark_height_px) ||
      !get_integer(kIframeWidthPx, &metadata->iframe_width_px) ||
      !get_integer(kIframeHeightPx, &metadata->iframe_height_px) ||
      !get_string(kDarkBackgroundColorKey, &metadata->dark_background_color) ||
      !GetTimeValue(*dict, kExpirationTimeKey, &metadata->expiration_time)) {
    return nullptr;
  }
  if (*logo_num_bytes < 0 || *dark_logo_num_bytes < 0 ||
      *super_g_num_bytes < 0 || *dark_super_g_num_bytes < 0) {
    return nullptr;
  }
  metadata->type = LogoTypeFromString(type);
  metadata->source_url = GURL(source_url);
  metadata->on_click_url = GURL(on_click_url);
  metadata->full_page_url = GURL(full_page_url);
  metadata->animated_url = GURL(animated_url);
  metadata->dark_animated_url = GURL(dark_animated_url);
  metadata->log_url = GURL(log_url);
  metadata->dark_log_url = GURL(dark_log_url);
  metadata->cta_log_url = GURL(cta_log_url);
  metadata->dark_cta_log_url = GURL(dark_cta_log_url);
  metadata->short_link = GURL(short_link);
  metadata->mural_metadata.mural_url = GURL(mural_url);
  metadata->dark_mural_metadata.mural_url = GURL(dark_mural_url);
  metadata->super_g_url = GURL(super_g_url);
  metadata->dark_super_g_url = GURL(dark_super_g_url);
  metadata->small_url = GURL(small_url);
  metadata->dark_small_url = GURL(dark_small_url);

  return metadata;
}

// static
void LogoCache::LogoMetadataToString(const LogoMetadata& metadata,
                                     int num_bytes,
                                     int dark_num_bytes,
                                     int super_g_num_bytes,
                                     int dark_super_g_num_bytes,
                                     std::string* str) {
  base::DictValue dict;
  dict.Set(kSourceUrlKey, metadata.source_url.spec());
  dict.Set(kFingerprintKey, metadata.fingerprint);
  dict.Set(kTypeKey, LogoTypeToString(metadata.type));
  dict.Set(kOnClickURLKey, metadata.on_click_url.spec());
  dict.Set(kFullPageURLKey, metadata.full_page_url.spec());
  dict.Set(kAltTextKey, metadata.alt_text);
  dict.Set(kAnimatedUrlKey, metadata.animated_url.spec());
  dict.Set(kDarkAnimatedUrlKey, metadata.dark_animated_url.spec());
  dict.Set(kLogUrlKey, metadata.log_url.spec());
  dict.Set(kDarkLogUrlKey, metadata.dark_log_url.spec());
  dict.Set(kCtaLogUrlKey, metadata.cta_log_url.spec());
  dict.Set(kDarkCtaLogUrlKey, metadata.dark_cta_log_url.spec());
  dict.Set(kShortLinkKey, metadata.short_link.spec());
  dict.Set(kMimeTypeKey, metadata.mime_type);
  dict.Set(kDarkMimeTypeKey, metadata.dark_mime_type);
  dict.Set(kCanShowAfterExpirationKey, metadata.can_show_after_expiration);
  dict.Set(kNumBytesKey, num_bytes);
  dict.Set(kDarkNumBytesKey, dark_num_bytes);
  dict.Set(kSuperGNumBytesKey, super_g_num_bytes);
  dict.Set(kDarkSuperGNumBytesKey, dark_super_g_num_bytes);
  dict.Set(kShareButtonX, metadata.share_button_x);
  dict.Set(kShareButtonY, metadata.share_button_y);
  dict.Set(kShareButtonOpacity, metadata.share_button_opacity);
  dict.Set(kShareButtonIcon, metadata.share_button_icon);
  dict.Set(kShareButtonBg, metadata.share_button_bg);
  dict.Set(kDarkShareButtonX, metadata.dark_share_button_x);
  dict.Set(kDarkShareButtonY, metadata.dark_share_button_y);
  dict.Set(kDarkShareButtonOpacity, metadata.dark_share_button_opacity);
  dict.Set(kDarkShareButtonIcon, metadata.dark_share_button_icon);
  dict.Set(kDarkShareButtonBg, metadata.dark_share_button_bg);
  dict.Set(kWidthPx, metadata.width_px);
  dict.Set(kHeightPx, metadata.height_px);
  dict.Set(kDarkWidthPx, metadata.dark_width_px);
  dict.Set(kDarkHeightPx, metadata.dark_height_px);
  dict.Set(kIframeWidthPx, metadata.iframe_width_px);
  dict.Set(kIframeHeightPx, metadata.iframe_height_px);
  dict.Set(kDarkBackgroundColorKey, metadata.dark_background_color);
  dict.Set(kMuralUrl, metadata.mural_metadata.mural_url.spec());
  dict.Set(kDarkMuralUrl, metadata.dark_mural_metadata.mural_url.spec());
  dict.Set(kIsMuralAnimatedGif, metadata.mural_metadata.is_animated_gif);
  dict.Set(kIsDarkMuralAnimatedGif,
           metadata.dark_mural_metadata.is_animated_gif);
  dict.Set(kMuralWidthPx, metadata.mural_metadata.width_px);
  dict.Set(kMuralHeightPx, metadata.mural_metadata.height_px);
  dict.Set(kDarkMuralWidthPx, metadata.dark_mural_metadata.width_px);
  dict.Set(kDarkMuralHeightPx, metadata.dark_mural_metadata.height_px);
  dict.Set(kMuralCoreContentWidthPx,
           metadata.mural_metadata.core_content_area.width_px);
  dict.Set(kMuralCoreContentHeightPx,
           metadata.mural_metadata.core_content_area.height_px);
  dict.Set(kMuralCoreContentLeftPx,
           metadata.mural_metadata.core_content_area.left_px);
  dict.Set(kMuralCoreContentTopPx,
           metadata.mural_metadata.core_content_area.top_px);
  dict.Set(kDarkMuralCoreContentWidthPx,
           metadata.dark_mural_metadata.core_content_area.width_px);
  dict.Set(kDarkMuralCoreContentHeightPx,
           metadata.dark_mural_metadata.core_content_area.height_px);
  dict.Set(kDarkMuralCoreContentLeftPx,
           metadata.dark_mural_metadata.core_content_area.left_px);
  dict.Set(kDarkMuralCoreContentTopPx,
           metadata.dark_mural_metadata.core_content_area.top_px);
  dict.Set(kSuperGUrlKey, metadata.super_g_url.spec());
  dict.Set(kDarkSuperGUrlKey, metadata.dark_super_g_url.spec());
  dict.Set(kSmallUrlKey, metadata.small_url.spec());
  dict.Set(kSmallWidthPxKey, metadata.small_width_px);
  dict.Set(kSmallHeightPxKey, metadata.small_height_px);
  dict.Set(kDarkSmallUrlKey, metadata.dark_small_url.spec());
  dict.Set(kDarkSmallWidthPxKey, metadata.dark_small_width_px);
  dict.Set(kDarkSmallHeightPxKey, metadata.dark_small_height_px);
  SetTimeValue(dict, kExpirationTimeKey, metadata.expiration_time);
  *str = base::WriteJson(dict).value_or("");
}

base::FilePath LogoCache::GetLogoPath() {
  return cache_directory_.Append(kLogoFileName);
}

base::FilePath LogoCache::GetDarkLogoPath() {
  return cache_directory_.Append(kDarkLogoFileName);
}

base::FilePath LogoCache::GetSuperGLogoPathForTesting() const {
  return cache_directory_.Append(kSuperGLogoFileName);
}

base::FilePath LogoCache::GetDarkSuperGLogoPathForTesting() const {
  return cache_directory_.Append(kDarkSuperGLogoFileName);
}

base::FilePath LogoCache::GetMetadataPath() {
  return cache_directory_.Append(kMetadataFileName);
}

void LogoCache::UpdateMetadata(std::unique_ptr<LogoMetadata> metadata) {
  metadata_ = std::move(metadata);
  metadata_is_valid_ = true;
}

void LogoCache::ReadMetadataIfNeeded() {
  if (metadata_is_valid_)
    return;

  std::unique_ptr<LogoMetadata> metadata;
  LogoCacheDir dir =
      LogoCacheDir::Open(cache_directory_, /*create_if_missing=*/false);
  std::string str;
  if (dir.IsValid() && dir.ReadFile(kMetadataFileName, &str)) {
    metadata =
        LogoMetadataFromString(str, &logo_num_bytes_, &dark_logo_num_bytes_,
                               &super_g_num_bytes_, &dark_super_g_num_bytes_);
    if (!metadata) {
      // Delete corrupt metadata and logo.
      DeleteLogoAndMetadataInDir(dir);
    }
  }

  UpdateMetadata(std::move(metadata));
}

void LogoCache::WriteMetadata() {
  LogoCacheDir dir =
      LogoCacheDir::Open(cache_directory_, /*create_if_missing=*/true);
  if (!dir.IsValid()) {
    return;
  }

  std::string str;
  LogoMetadataToString(*metadata_, logo_num_bytes_, dark_logo_num_bytes_,
                       super_g_num_bytes_, dark_super_g_num_bytes_, &str);
  dir.WriteFile(kMetadataFileName, base::as_byte_span(str));
}

void LogoCache::WriteLogo(
    scoped_refptr<base::RefCountedMemory> encoded_image,
    scoped_refptr<base::RefCountedMemory> dark_encoded_image,
    scoped_refptr<base::RefCountedMemory> super_g_encoded_image,
    scoped_refptr<base::RefCountedMemory> dark_super_g_encoded_image) {
  if (!metadata_) {
    DeleteLogoAndMetadata();
    return;
  }

  LogoCacheDir dir =
      LogoCacheDir::Open(cache_directory_, /*create_if_missing=*/true);
  if (!dir.IsValid()) {
    return;
  }

  // To minimize the chances of ending up in an undetectably broken state:
  // First, delete the metadata file, then update the logo files, then update
  // the metadata file.
  if (!dir.RemoveFile(kMetadataFileName)) {
    return;
  }

  auto write_if_present = [&dir](const base::FilePath::CharType* filename,
                                 const base::RefCountedMemory* data) -> bool {
    return !data || dir.WriteFile(filename, *data);
  };

  if (!write_if_present(kLogoFileName, encoded_image.get()) ||
      !write_if_present(kDarkLogoFileName, dark_encoded_image.get()) ||
      !write_if_present(kSuperGLogoFileName, super_g_encoded_image.get()) ||
      !write_if_present(kDarkSuperGLogoFileName,
                        dark_super_g_encoded_image.get())) {
    DeleteLogoAndMetadataInDir(dir);
    return;
  }

  std::string str;
  LogoMetadataToString(*metadata_, logo_num_bytes_, dark_logo_num_bytes_,
                       super_g_num_bytes_, dark_super_g_num_bytes_, &str);
  dir.WriteFile(kMetadataFileName, base::as_byte_span(str));
}

void LogoCache::DeleteLogoAndMetadata() {
  LogoCacheDir dir =
      LogoCacheDir::Open(cache_directory_, /*create_if_missing=*/false);
  if (dir.IsValid()) {
    DeleteLogoAndMetadataInDir(dir);
  }
}

}  // namespace search_provider_logos
