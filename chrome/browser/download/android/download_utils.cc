// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/download/android/download_utils.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/files/file_path.h"
#include "base/metrics/field_trial_params.h"
#include "base/strings/string_util.h"
#include "chrome/browser/download/offline_item_utils.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "components/download/public/common/download_utils.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/download_item_utils.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/download_manager_delegate.h"
#include "net/base/mime_util.h"
#include "third_party/blink/public/common/mime_util/mime_util.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

// Must come after other headers because it uses
// offline_items_collection::FailState.
#include "chrome/android/chrome_jni_headers/DownloadUtils_jni.h"
#include "chrome/browser/download/android/jni_headers/MimeUtils_jni.h"

namespace {
// If received bytes is more than the size limit and resumption will restart
// from the beginning, throttle it.
constexpr int kDefaultAutoResumptionSizeLimit = 10 * 1024 * 1024;  // 10 MB

bool IsGenericMimeType(const std::string& mime_type) {
  JNIEnv* env = base::android::AttachCurrentThread();
  return Java_MimeUtils_isGenericMimeType(env, mime_type);
}

bool CanAutoOpenMimeType(const std::string& mime_type) {
  JNIEnv* env = base::android::AttachCurrentThread();
  return Java_MimeUtils_canAutoOpenMimeType(env, mime_type);
}

std::string GetPlatformExtensionForMimeType(const std::string& mime_type) {
  JNIEnv* env = base::android::AttachCurrentThread();
  return Java_MimeUtils_getPlatformExtensionForMimeType(env, mime_type);
}

std::optional<std::string> NormalizeAndValidateMimeType(
    std::string_view mime_type) {
  std::string_view stripped_mime = mime_type.substr(0, mime_type.find(';'));
  std::string top_level;
  std::string subtype;
  if (!net::ParseMimeTypeWithoutParameter(stripped_mime, &top_level,
                                          &subtype)) {
    return std::nullopt;
  }
  std::string normalized_mime =
      base::ToLowerASCII(top_level) + "/" + base::ToLowerASCII(subtype);
  if (normalized_mime.find('*') != std::string::npos) {
    return std::nullopt;
  }
  if (!net::IsValidTopLevelMimeType(top_level) &&
      !IsGenericMimeType(normalized_mime)) {
    return std::nullopt;
  }
  return normalized_mime;
}

bool MatchesRegisteredExtension(std::string_view extension,
                                const std::string& normalized_mime) {
  std::string platform_ext = GetPlatformExtensionForMimeType(normalized_mime);
  if (!platform_ext.empty() &&
      base::EqualsCaseInsensitiveASCII(platform_ext, extension)) {
    return true;
  }
  std::vector<base::FilePath::StringType> mime_extensions;
  net::GetExtensionsForMimeType(normalized_mime, &mime_extensions);
  return std::ranges::any_of(
      mime_extensions, [extension](const base::FilePath::StringType& ext) {
        return base::EqualsCaseInsensitiveASCII(ext, extension);
      });
}

bool IsKnownMimeType(const std::string& normalized_mime) {
  std::vector<base::FilePath::StringType> mime_extensions;
  net::GetExtensionsForMimeType(normalized_mime, &mime_extensions);
  return !mime_extensions.empty() ||
         !GetPlatformExtensionForMimeType(normalized_mime).empty() ||
         // Work around the legacy `"application/application/x-pem-file"` typo
         // in `MimeUtils.MIME_TYPES_TO_OPEN`, which prevents
         // `CanAutoOpenMimeType()` from matching `"application/x-pem-file"`.
         normalized_mime == "application/x-pem-file" ||
         blink::IsSupportedMimeType(normalized_mime) ||
         CanAutoOpenMimeType(normalized_mime);
}
}  // namespace

static int32_t JNI_DownloadUtils_GetResumeMode(
    const std::string& url,
    offline_items_collection::FailState failState) {
  auto reason =
      OfflineItemUtils::ConvertFailStateToDownloadInterruptReason(failState);
  return static_cast<int32_t>(download::GetDownloadResumeMode(
      GURL(std::move(url)), reason, false /* restart_required */,
      true /* user_action_required */));
}

static bool JNI_DownloadUtils_IsDownloadRestrictedByPolicy(Profile* profile) {
  content::DownloadManager* manager = profile->GetDownloadManager();
  if (manager) {
    return manager->GetDelegate()->IsDownloadRestrictedByPolicy();
  }
  return false;
}

// static
base::FilePath DownloadUtils::GetUriStringForPath(
    const base::FilePath& file_path) {
  JNIEnv* env = base::android::AttachCurrentThread();
  auto uri_string =
      Java_DownloadUtils_getUriStringForPath(env, file_path.AsUTF8Unsafe());
  return base::FilePath(uri_string);
}

// static
int DownloadUtils::GetAutoResumptionSizeLimit() {
  return kDefaultAutoResumptionSizeLimit;
}

// static
void DownloadUtils::OpenDownload(download::DownloadItem* item,
                                 DownloadOpenSource open_source) {
  JNIEnv* env = base::android::AttachCurrentThread();
  content::BrowserContext* browser_context =
      content::DownloadItemUtils::GetBrowserContext(item);
  std::string original_url = item->GetOriginalUrl().SchemeIs(url::kDataScheme)
                                 ? std::string()
                                 : item->GetOriginalUrl().spec();
  base::android::ScopedJavaLocalRef<jobject> otr_profile_id;
  if (browser_context && browser_context->IsOffTheRecord()) {
    Profile* profile = Profile::FromBrowserContext(browser_context);
    otr_profile_id = profile->GetOTRProfileID().ConvertToJavaOTRProfileID(env);
  }

  Java_DownloadUtils_openDownload(
      env, item->GetTargetFilePath().value(), item->GetMimeType(),
      item->GetGuid(), otr_profile_id, original_url,
      item->GetReferrerUrl().spec(), static_cast<int32_t>(open_source),
      item->GetFileNameToReportUser().value());
}

// static
std::string DownloadUtils::RemapGenericMimeType(const std::string& mime_type,
                                                const GURL& url,
                                                const std::string& file_name) {
  JNIEnv* env = base::android::AttachCurrentThread();
  return Java_MimeUtils_remapGenericMimeType(env, mime_type, url.spec(),
                                             file_name);
}

// static
bool DownloadUtils::IsMimeTypeConsistentWithExtension(
    const base::FilePath& path,
    const std::string& mime_type) {
  const base::FilePath::StringType extension = path.Extension();
  if (extension.size() <= 1) {
    return false;
  }
  if (mime_type.empty()) {
    return true;
  }

  std::optional<std::string> normalized_mime =
      NormalizeAndValidateMimeType(mime_type);
  if (!normalized_mime) {
    return false;
  }
  if (IsGenericMimeType(*normalized_mime)) {
    return true;
  }

  if (std::string expected_mime;
      net::GetMimeTypeFromFile(path, &expected_mime)) {
    return base::EqualsCaseInsensitiveASCII(*normalized_mime, expected_mime) ||
           MatchesRegisteredExtension(std::string_view(extension).substr(1),
                                      *normalized_mime);
  }

  return !IsKnownMimeType(*normalized_mime);
}

// static
bool DownloadUtils::ShouldAutoOpenDownload(download::DownloadItem* item) {
  return CanAutoOpenMimeType(item->GetMimeType()) &&
         IsDownloadUserInitiated(item) && item->AllowAutoOpenAfterCompletion();
}

bool DownloadUtils::IsDownloadUserInitiated(download::DownloadItem* download) {
  ui::PageTransition page_transition = download->GetTransitionType();
  return download->HasUserGesture() ||
         (page_transition & ui::PAGE_TRANSITION_FROM_ADDRESS_BAR) ||
         PageTransitionCoreTypeIs(page_transition, ui::PAGE_TRANSITION_TYPED) ||
         PageTransitionCoreTypeIs(page_transition,
                                  ui::PAGE_TRANSITION_AUTO_BOOKMARK) ||
         PageTransitionCoreTypeIs(page_transition,
                                  ui::PAGE_TRANSITION_GENERATED) ||
         PageTransitionCoreTypeIs(page_transition,
                                  ui::PAGE_TRANSITION_RELOAD) ||
         PageTransitionCoreTypeIs(page_transition, ui::PAGE_TRANSITION_KEYWORD);
}

DEFINE_JNI(MimeUtils)
DEFINE_JNI(DownloadUtils)
