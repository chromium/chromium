// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/ash/capture_mode/chrome_capture_mode_delegate.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ash/capture_mode/capture_mode_constants.h"
#include "ash/capture_mode/capture_mode_metrics.h"
#include "ash/capture_mode/capture_mode_types.h"
#include "ash/constants/ash_features.h"
#include "ash/constants/ash_pref_names.h"
#include "ash/constants/chrome_pref_names.h"
#include "ash/constants/web_app_id_constants.h"
#include "ash/public/cpp/capture_mode/capture_mode_api.h"
#include "ash/public/cpp/capture_mode/capture_mode_delegate.h"
#include "ash/strings/grit/ash_strings.h"
#include "base/cancelable_callback.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/containers/unique_ptr_adapters.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/time_formatting.h"
#include "base/json/json_reader.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/values.h"
#include "chrome/browser/apps/app_service/launch_utils.h"
#include "chrome/browser/ash/drive/drive_integration_service.h"
#include "chrome/browser/ash/drive/drive_integration_service_factory.h"
#include "chrome/browser/ash/file_manager/fileapi_util.h"
#include "chrome/browser/ash/file_manager/path_util.h"
#include "chrome/browser/ash/policy/dlp/dlp_content_manager_ash.h"
#include "chrome/browser/ash/policy/skyvault/file_location_utils.h"
#include "chrome/browser/ash/policy/skyvault/odfs_file_deleter.h"
#include "chrome/browser/ash/policy/skyvault/odfs_skyvault_uploader.h"
#include "chrome/browser/ash/policy/skyvault/skyvault_capture_upload_notification.h"
#include "chrome/browser/ash/video_conference/video_conference_manager_ash.h"
#include "chrome/browser/download/download_prefs.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/policy/system_features_disable_list_policy_handler.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/ui/ash/capture_mode/search_results_view.h"
#include "chrome/browser/ui/ash/system_web_apps/system_web_app_ui_utils.h"
#include "chrome/browser/ui/webui/ash/cloud_upload/cloud_upload_util.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "chromeos/ash/components/login/login_state/login_state.h"
#include "chromeos/ash/components/search_engines/template_url_service_provider.h"
#include "chromeos/ash/components/signin/identity_manager_provider.h"
#include "chromeos/ash/experiences/screenshot_area/screenshot_area.h"
#include "chromeos/ash/services/recording/public/mojom/recording_service.mojom.h"
#include "components/accessibility/ocr/ocr_service_handler_factory.h"
#include "components/accessibility/ocr/optical_character_recognizer.h"
#include "components/account_id/account_id.h"
#include "components/drive/file_errors.h"
#include "components/lens/lens_constants.h"
#include "components/lens/lens_metadata.mojom-shared.h"
#include "components/lens/lens_overlay_mime_type.h"
#include "components/lens/lens_overlay_permission_utils.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/search/search.h"
#include "components/search_engines/template_url_service.h"
#include "components/services/app_service/public/cpp/app_launch_util.h"
#include "components/session_manager/core/session.h"
#include "components/session_manager/core/session_manager.h"
#include "components/signin/public/identity_manager/access_token_info.h"
#include "components/user_manager/user.h"
#include "content/public/browser/audio_service.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/service_process_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/video_capture_service.h"
#include "google_apis/gaia/gaia_constants.h"
#include "net/base/url_util.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/cpp/header_util.h"
#include "services/network/public/cpp/network_connection_tracker.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/screen_ai/public/mojom/screen_ai_service.mojom.h"
#include "services/video_capture/public/mojom/video_capture_service.mojom.h"
#include "storage/browser/file_system/file_system_context.h"
#include "storage/browser/file_system/file_system_url.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/aura/window.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/codec/jpeg_codec.h"
#include "ui/gfx/image/image_util.h"

#undef ENABLED_VLOG_LEVEL
#define ENABLED_VLOG_LEVEL 1

namespace {

ChromeCaptureModeDelegate* g_instance = nullptr;

// The image quality when encoding the image being searched into the body of the
// POST request.
constexpr int kEncodingQualityJpeg = 40;

// Lens POST request parameters.
constexpr char kQueryParamEntryPointName[] = "ep";
constexpr char kQueryParamEntryPointValueLauncher[] = "crosl";
constexpr char kQueryParamEntryPointValueScreenshot[] = "crosrs";
constexpr char kQueryParamSurfaceName[] = "s";
constexpr char kQueryParamSurfaceValue[] = "43";
constexpr char kQueryParamViewportWidthName[] = "vpw";
constexpr char kQueryParamViewportHeightName[] = "vph";
constexpr char kQueryParamStartTimeName[] = "st";

// The default HTTP status code we set if the response header does not contain
// a successful status code.
constexpr int kHttpPostFailNoConnection = -1;

constexpr char kLensWebQFMetadataURL[] = "https://lens.google.com/qfmetadata";

constexpr net::NetworkTrafficAnnotationTag kTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("chromeos_lens_web_image_search",
                                        R"(
        semantics {
          sender: "Select to Search on ChromeOS"
          description:
            "ChromeOS allows image search and text detection for anything on "
            "your screen. By selecting a desired region to search, ChromeOS "
            "will send your image data to a server to be processed, then "
            "return a page of relevant search results, along with the ability "
            "to copy the selected text."
          trigger:
            "In a standalone session, the user selects a region on their "
            "screen. In a capture mode screenshot session, the user selects "
            "a region on their screen, then presses the search button."
          internal {
            contacts {
                email: "chromeos-wm@google.com"
            }
          }
          user_data {
            type: ACCESS_TOKEN
            type: IMAGE
            type: USAGE_AND_PERFORMANCE_METRICS
          }
          data: "Image data from the region selected by the user. An access "
                "token associated with the user's primary account."
          destination: GOOGLE_OWNED_SERVICE
          last_reviewed: "2025-03-27"
        }
        policy {
          cookies_allowed: NO
          chrome_policy {
            DisableScreenshots {
              DisableScreenshots: false
            }
            LensOverlaySettings {
              LensOverlaySettings: 1
            }
          }
        }
        comments:
         "There is no user setting to control this feature, it is generally "
         "made available to all users with Google as their default search "
         "engine unless disabled by a policy."
      )");

// The expected message id for the query forumlation metadata response body.
constexpr char kQFMetadataResponseMessageId[] =
    "fetch_query_formulation_metadata_response";

// Query Formulation Metadata Response constants.
constexpr int kQFMetadataResponseMinSize = 3;
constexpr int kQFMetadataResponseFieldMessageIdIdx = 0;
constexpr int kQFMetadataResponseFieldDetectedText = 2;
constexpr int kDetectedTextFieldTextLayout = 0;
constexpr int kTextLayoutFieldParagraphs = 0;
constexpr int kParagraphMinSize = 2;
constexpr int kParagraphFieldLines = 1;
constexpr int kLineFieldWords = 0;
constexpr int kWordMinSize = 3;
constexpr int kWordFieldPlainText = 1;
constexpr int kWordFieldTextSeparator = 2;

ScreenshotArea ConvertToScreenshotArea(const aura::Window* window,
                                       const gfx::Rect& bounds) {
  return window->IsRootWindow()
             ? ScreenshotArea::CreateForPartialWindow(window, bounds)
             : ScreenshotArea::CreateForWindow(window);
}

bool IsScreenCaptureDisabledByPolicy(PrefService& local_state) {
  return local_state.GetBoolean(policy::policy_prefs::kDisableScreenshots);
}

void CaptureFileFinalized(
    const base::FilePath& original_path,
    base::OnceCallback<void(bool, const base::FilePath&)> callback,
    std::unique_ptr<policy::skyvault::SkyvaultCaptureUploadNotification>
        upload_notification,
    bool success,
    storage::FileSystemURL file_url) {
  std::move(callback).Run(success, file_url.path());
  base::ThreadPool::PostTask(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
       base::TaskShutdownBehavior::BLOCK_SHUTDOWN},
      base::BindOnce(base::IgnoreResult(&base::DeleteFile), original_path));
}

std::vector<unsigned char> EncodeImage(const gfx::Image& image,
                                       std::string& content_type,
                                       lens::mojom::ImageFormat& image_format) {
  std::optional<std::vector<uint8_t>> data =
      gfx::JPEGCodec::Encode(image.AsBitmap(), kEncodingQualityJpeg);

  if (data) {
    content_type = "image/jpeg";
    image_format = lens::mojom::ImageFormat::JPEG;
    return data.value();
  }

  // Get the front and end of the image bytes in order to store them in the
  // search_args to be sent as part of the PostContent in the request
  content_type = "image/png";
  image_format = lens::mojom::ImageFormat::PNG;
  auto bytes = image.As1xPNGBytes();
  return {bytes->begin(), bytes->end()};
}

lens::mojom::ImageFormat EncodeImageIntoSearchArgs(
    const gfx::Image& image,
    size_t& encoded_size_bytes,
    TemplateURLRef::SearchTermsArgs& search_args) {
  lens::mojom::ImageFormat image_format;
  std::string content_type;
  std::vector<uint8_t> data = EncodeImage(image, content_type, image_format);
  encoded_size_bytes = sizeof(unsigned char) * data.size();
  search_args.image_thumbnail_content.assign(data.begin(), data.end());
  search_args.image_thumbnail_content_type = content_type;
  return image_format;
}

// Returns true if the given `image` is too large to be uploaded to the Lens Web
// API as-is and needs to be downscaled first.
bool NeedsDownscale(const gfx::Image& image) {
  return (image.Height() * image.Width() > lens::kMaxAreaForImageSearch) &&
         (image.Width() > lens::kMaxPixelsForImageSearch ||
          image.Height() > lens::kMaxPixelsForImageSearch);
}

scoped_refptr<network::SharedURLLoaderFactory> GetSharedURLLoaderFactory(
    const AccountId& account_id) {
  return ash::BrowserContextHelper::Get()
      ->GetBrowserContextByAccountId(account_id)
      ->GetDefaultStoragePartition()
      ->GetURLLoaderFactoryForBrowserProcess();
}

// TODO: crbug.com/438030515 - Add a Tast or E2E test to verify that responses
// with and without text are being parsed properly.
// Attempts to parse the `response` as if it was a
// `FetchQueryFormulationMetadataResponse` encoded in JSON, and store the
// formatted text in `extracted_text`. Returns true if the response was
// successfully parsed (even if the text was empty), and false otherwise. See
// `google3/google/internal/lens/frontend/api/v1/service.proto` for more details
// about the expected response.
bool ParseQueryFormulationMetadataResponse(const base::ListValue& response,
                                           std::string& extracted_text) {
  if (response.empty()) {
    return false;
  }

  const base::ListValue* metadata_response = response[0].GetIfList();
  if (!metadata_response ||
      metadata_response->size() < kQFMetadataResponseMinSize) {
    return false;
  }

  // Verify we have the right type of response message.
  const std::string* message_id =
      (*metadata_response)[kQFMetadataResponseFieldMessageIdIdx].GetIfString();
  if (!message_id || (*message_id) != kQFMetadataResponseMessageId) {
    return false;
  }

  // Deconstruct the metadata response in order to build our string for Copy
  // Text. If there is no `detected_text` object or the field is empty, then
  // there might not be any text to detect, so we can return true.
  const base::ListValue* detected_text =
      (*metadata_response)[kQFMetadataResponseFieldDetectedText].GetIfList();
  if (!detected_text || detected_text->empty()) {
    return true;
  }

  // Similarly, if we don't have a `text_layout` object, then there may not be
  // any text to detect, so we should return true.
  const base::ListValue* text_layout =
      (*detected_text)[kDetectedTextFieldTextLayout].GetIfList();
  if (!text_layout || text_layout->empty()) {
    return true;
  }

  // Lastly, if we don't have a `paragraph_list` object, then there may not be
  // any text to detect, so we should return true.
  const base::ListValue* paragraph_list =
      (*text_layout)[kTextLayoutFieldParagraphs].GetIfList();
  if (!paragraph_list || paragraph_list->empty()) {
    return true;
  }

  // Begin constructing the extracted text by looping through a sequence of
  // paragraphs, lines, and words.
  for (int i = 0; i < static_cast<int>(paragraph_list->size()); i++) {
    const base::ListValue* paragraph = (*paragraph_list)[i].GetIfList();
    if (!paragraph || paragraph->size() < kParagraphMinSize) {
      continue;
    }

    const base::ListValue* line_list =
        (*paragraph)[kParagraphFieldLines].GetIfList();
    if (!line_list || line_list->empty()) {
      continue;
    }

    // Add an extra newline between each paragraph (i.e., before each
    // paragraph after the first).
    if (i > 0) {
      extracted_text += "\n";
    }

    for (int j = 0; j < static_cast<int>(line_list->size()); j++) {
      const base::ListValue* line = (*line_list)[j].GetIfList();
      if (!line || line->empty()) {
        continue;
      }

      const base::ListValue* word_list = (*line)[kLineFieldWords].GetIfList();
      if (!word_list || word_list->empty()) {
        continue;
      }

      // Add a newline between each line (i.e., before each line after the
      // first).
      if (j > 0) {
        extracted_text += "\n";
      }

      for (const base::Value& word_value : *word_list) {
        const base::ListValue* word = word_value.GetIfList();
        if (!word || word->size() < kWordMinSize) {
          continue;
        }

        const std::string* plain_text =
            (*word)[kWordFieldPlainText].GetIfString();
        if (!plain_text) {
          continue;
        }

        extracted_text += *plain_text;

        // Add the text separator if it exists.
        const std::string* separator =
            (*word)[kWordFieldTextSeparator].GetIfString();
        if (!separator) {
          continue;
        }

        extracted_text += *separator;
      }
    }
  }

  return true;
}

}  // namespace

ChromeCaptureModeDelegate::ChromeCaptureModeDelegate(
    PrefService* local_state,
    ApplicationLocaleStorage* application_locale_storage)
    : local_state_(CHECK_DEREF(local_state)),
      application_locale_storage_(CHECK_DEREF(application_locale_storage)) {
  CHECK_EQ(g_instance, nullptr, base::NotFatalUntil::M162);
  g_instance = this;
}

ChromeCaptureModeDelegate::~ChromeCaptureModeDelegate() {
  CHECK_EQ(g_instance, this, base::NotFatalUntil::M162);
  g_instance = nullptr;
}

// static
ChromeCaptureModeDelegate* ChromeCaptureModeDelegate::Get() {
  CHECK(g_instance, base::NotFatalUntil::M162);
  return g_instance;
}

bool ChromeCaptureModeDelegate::IsSearchAllowedByPolicy() const {
  auto* profile = ProfileManager::GetActiveUserProfile();
  return profile && profile->GetPrefs() &&
         profile->GetPrefs()->GetInteger(lens::prefs::kLensOverlaySettings) ==
             static_cast<int>(
                 lens::prefs::LensOverlaySettingsPolicyValue::kEnabled);
}

void ChromeCaptureModeDelegate::SetIsScreenCaptureLocked(bool locked) {
  is_screen_capture_locked_ = locked;
  if (is_screen_capture_locked_) {
    InterruptVideoRecordingIfAny();
  }
}

bool ChromeCaptureModeDelegate::InterruptVideoRecordingIfAny() {
  if (interrupt_video_recording_callback_) {
    std::move(interrupt_video_recording_callback_).Run();
    return true;
  }
  return false;
}

base::FilePath ChromeCaptureModeDelegate::GetUserDefaultDownloadsFolder()
    const {
  CHECK(ash::LoginState::Get()->IsUserLoggedIn(), base::NotFatalUntil::M162);

  auto* profile = ProfileManager::GetActiveUserProfile();
  CHECK(profile, base::NotFatalUntil::M162);
  if (!profile->GetDownloadManager()->GetBrowserContext()) {
    // Some browser tests use a |content::MockDownloadManager| which doesn't
    // have a browser context. In this case, just return an empty path.
    return base::FilePath();
  }

  DownloadPrefs* download_prefs =
      DownloadPrefs::FromBrowserContext(ProfileManager::GetActiveUserProfile());
  // We use the default downloads directory instead of the one that can be
  // configured from the browser's settings, since it can point to an invalid
  // location, which the browser handles by prompting the user to select
  // another one when accessed, but Capture Mode doesn't have this capability.
  // We also decided that this browser setting should not affect where the OS
  // saves the captured files. https://crbug.com/40757227.
  return download_prefs->GetDefaultDownloadDirectoryForProfile();
}

void ChromeCaptureModeDelegate::OpenScreenCaptureItem(
    const base::FilePath& file_path) {
  Profile* profile = ProfileManager::GetActiveUserProfile();
  if (!profile) {
    return;
  }

  platform_util::OpenItem(profile, file_path,
                          platform_util::OpenItemType::OPEN_FILE,
                          platform_util::OpenOperationCallback());
}

void ChromeCaptureModeDelegate::OpenScreenshotInImageEditor(
    const base::FilePath& file_path) {
  Profile* profile = ProfileManager::GetActiveUserProfile();
  if (!profile) {
    return;
  }

  ash::SystemAppLaunchParams params;
  params.launch_paths = {file_path};
  params.launch_source = apps::LaunchSource::kFromFileManager;
  ash::LaunchSystemWebAppAsync(profile, ash::SystemWebAppType::MEDIA, params);
}

bool ChromeCaptureModeDelegate::Uses24HourFormat() const {
  Profile* profile = ProfileManager::GetActiveUserProfile();
  // TODO(afakhry): Consider moving this entirely in ash.
  if (profile) {
    return profile->GetPrefs()->GetBoolean(ash::prefs::kUse24HourClock);
  }
  return base::GetHourClockType() == base::k24HourClock;
}

void ChromeCaptureModeDelegate::CheckCaptureModeInitRestrictionByDlp(
    bool shutting_down,
    ash::OnCaptureModeDlpRestrictionChecked callback) {
  policy::DlpContentManagerAsh::Get()->CheckCaptureModeInitRestriction(
      shutting_down, std::move(callback));
}

void ChromeCaptureModeDelegate::CheckCaptureOperationRestrictionByDlp(
    const aura::Window* window,
    const gfx::Rect& bounds,
    ash::OnCaptureModeDlpRestrictionChecked callback) {
  const ScreenshotArea area = ConvertToScreenshotArea(window, bounds);
  policy::DlpContentManagerAsh::Get()->CheckScreenshotRestriction(
      area, std::move(callback));
}

bool ChromeCaptureModeDelegate::IsCaptureAllowedByPolicy() const {
  return !is_screen_capture_locked_ &&
         !IsScreenCaptureDisabledByPolicy(local_state_.get());
}

void ChromeCaptureModeDelegate::StartObservingRestrictedContent(
    const aura::Window* window,
    const gfx::Rect& bounds,
    base::OnceClosure stop_callback) {
  // The order here matters, since DlpContentManagerAsh::OnVideoCaptureStarted()
  // may call InterruptVideoRecordingIfAny() right away, so the callback must be
  // set first.
  interrupt_video_recording_callback_ = std::move(stop_callback);
  policy::DlpContentManagerAsh::Get()->OnVideoCaptureStarted(
      ConvertToScreenshotArea(window, bounds));
}

void ChromeCaptureModeDelegate::StopObservingRestrictedContent(
    ash::OnCaptureModeDlpRestrictionChecked callback) {
  interrupt_video_recording_callback_.Reset();
  policy::DlpContentManagerAsh::Get()->CheckStoppedVideoCapture(
      std::move(callback));
}

void ChromeCaptureModeDelegate::OnCaptureImageAttempted(
    const aura::Window* window,
    const gfx::Rect& bounds) {
  policy::DlpContentManagerAsh::Get()->OnImageCapture(
      ConvertToScreenshotArea(window, bounds));
}

mojo::Remote<recording::mojom::RecordingService>
ChromeCaptureModeDelegate::LaunchRecordingService() {
  return content::ServiceProcessHost::Launch<
      recording::mojom::RecordingService>(
      content::ServiceProcessHost::Options()
          .WithDisplayName("Recording Service")
          .Pass());
}

void ChromeCaptureModeDelegate::BindAudioStreamFactory(
    mojo::PendingReceiver<media::mojom::AudioStreamFactory> receiver) {
  content::GetAudioService().BindStreamFactory(std::move(receiver));
}

void ChromeCaptureModeDelegate::OnSessionStateChanged(bool started) {
  is_session_active_ = started;

  if (!is_session_active_) {
    // Release the OCR handle to save memory.
    ResetOcr();
  }
}

void ChromeCaptureModeDelegate::OnServiceRemoteReset() {}

bool ChromeCaptureModeDelegate::GetDriveFsMountPointPath(
    base::FilePath* result) const {
  if (!ash::LoginState::Get()->IsUserLoggedIn()) {
    return false;
  }

  drive::DriveIntegrationService* integration_service =
      drive::DriveIntegrationServiceFactory::FindForProfile(
          ProfileManager::GetActiveUserProfile());
  if (!integration_service || !integration_service->IsMounted()) {
    return false;
  }

  *result = integration_service->GetMountPointPath();
  return true;
}

base::FilePath ChromeCaptureModeDelegate::GetAndroidFilesPath() const {
  return file_manager::util::GetAndroidFilesPath();
}

base::FilePath ChromeCaptureModeDelegate::GetLinuxFilesPath() const {
  return file_manager::util::GetCrostiniMountDirectory(
      ProfileManager::GetActiveUserProfile());
}

base::FilePath ChromeCaptureModeDelegate::GetOneDriveMountPointPath() const {
  Profile* profile = ProfileManager::GetPrimaryUserProfile();
  if (!profile) {
    return base::FilePath();
  }
  const auto odfs_info = ash::cloud_upload::GetODFSInfo(profile);
  return odfs_info ? odfs_info->mount_path() : base::FilePath();
}

base::FilePath ChromeCaptureModeDelegate::GetOneDriveVirtualPath() const {
  return policy::local_user_files::GetODFSVirtualPath();
}

ChromeCaptureModeDelegate::PolicyCapturePath
ChromeCaptureModeDelegate::GetPolicyCapturePath() const {
  // TODO(crbug.com/278643115): Take the account_id from the callers.
  const session_manager::Session* const session =
      session_manager::SessionManager::Get()->GetActiveSession();
  const user_manager::User* const user =
      session
          ? user_manager::UserManager::Get()->FindUser(session->account_id())
          : nullptr;
  if (const PrefService* const prefs =
          user ? user->GetProfilePrefs() : nullptr) {
    const PrefService::Preference* pref =
        prefs->FindPreference(ash::prefs::kCaptureModePolicySavePath);
    if (pref->IsManaged()) {
      const base::FilePath resolved_path =
          policy::local_user_files::ResolvePath(*user,
                                                pref->GetValue()->GetString());
      if (!resolved_path.empty()) {
        return {resolved_path, CapturePathEnforcement::kManaged};
      }
    }
    if (pref->IsRecommended()) {
      const base::FilePath resolved_path =
          policy::local_user_files::ResolvePath(
              *user, pref->GetRecommendedValue()->GetString());
      if (!resolved_path.empty()) {
        return {resolved_path, CapturePathEnforcement::kRecommended};
      }
    }
  }
  return {base::FilePath(), CapturePathEnforcement::kNone};
}

void ChromeCaptureModeDelegate::ConnectToVideoSourceProvider(
    mojo::PendingReceiver<video_capture::mojom::VideoSourceProvider> receiver) {
  content::GetVideoCaptureService().ConnectToVideoSourceProvider(
      std::move(receiver));
}

void ChromeCaptureModeDelegate::GetDriveFsFreeSpaceBytes(
    ash::OnGotDriveFsFreeSpace callback) {
  CHECK(ash::LoginState::Get()->IsUserLoggedIn(), base::NotFatalUntil::M162);

  drive::DriveIntegrationService* integration_service =
      drive::DriveIntegrationServiceFactory::FindForProfile(
          ProfileManager::GetActiveUserProfile());
  if (!integration_service) {
    std::move(callback).Run(std::numeric_limits<int64_t>::max());
    return;
  }

  integration_service->GetQuotaUsage(
      base::BindOnce(&ChromeCaptureModeDelegate::OnGetDriveQuotaUsage,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

bool ChromeCaptureModeDelegate::IsCameraDisabledByPolicy() const {
  if (policy::SystemFeaturesDisableListPolicyHandler::IsSystemFeatureDisabled(
          policy::SystemFeature::kCamera, &local_state_.get())) {
    return true;
  }

  auto* profile = ProfileManager::GetActiveUserProfile();
  return profile && !profile->GetPrefs()->GetBoolean(
                        ash::chrome_prefs::kVideoCaptureAllowed);
}

bool ChromeCaptureModeDelegate::IsAudioCaptureDisabledByPolicy() const {
  return !ProfileManager::GetActiveUserProfile()->GetPrefs()->GetBoolean(
      ash::chrome_prefs::kAudioCaptureAllowed);
}

void ChromeCaptureModeDelegate::RegisterVideoConferenceManagerClient(
    ash::VideoConferenceManagerClient* client,
    const base::UnguessableToken& client_id) {
  video_conference_manager_ash_->RegisterCppClient(client, client_id);
}

void ChromeCaptureModeDelegate::UnregisterVideoConferenceManagerClient(
    const base::UnguessableToken& client_id) {
  video_conference_manager_ash_->UnregisterClient(client_id);
}

void ChromeCaptureModeDelegate::UpdateVideoConferenceManager(
    ash::VideoConferenceMediaUsageStatus status) {
  video_conference_manager_ash_->NotifyMediaUsageUpdate(std::move(status),
                                                        base::DoNothing());
}

void ChromeCaptureModeDelegate::NotifyDeviceUsedWhileDisabled(
    ash::VideoConferenceMediaDevice device) {
  video_conference_manager_ash_->NotifyDeviceUsedWhileDisabled(
      device, l10n_util::GetStringUTF16(IDS_ASH_SCREEN_CAPTURE_DISPLAY_SOURCE),
      base::DoNothing());
}

void ChromeCaptureModeDelegate::set_video_conference_manager_ash(
    ash::VideoConferenceManagerAsh* video_conference_manager_ash) {
  video_conference_manager_ash_ = video_conference_manager_ash;
}

void ChromeCaptureModeDelegate::FinalizeSavedFile(
    base::OnceCallback<void(bool, const base::FilePath&)> callback,
    const base::FilePath& path,
    const gfx::Image& thumbnail,
    bool for_video,
    const AccountId& account_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!odfs_temp_dir_.path().empty() && odfs_temp_dir_.path().IsParent(path)) {
    if (path.ReferencesParent()) {
      std::move(callback).Run(/*success=*/false, base::FilePath());
      return;
    }
    Profile* profile = nullptr;
    const user_manager::User* user = nullptr;
    if (account_id.is_valid()) {
      if (auto* helper = ash::BrowserContextHelper::Get()) {
        if (content::BrowserContext* browser_context =
                helper->GetBrowserContextByAccountId(account_id)) {
          profile = Profile::FromBrowserContext(browser_context);
          user = helper->GetUserByBrowserContext(browser_context);
        }
      }
    }
    if (!profile || profile->ShutdownStarted() || !user ||
        !user->is_logged_in()) {
      base::ThreadPool::PostTask(
          FROM_HERE,
          {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
           base::TaskShutdownBehavior::BLOCK_SHUTDOWN},
          base::BindOnce(base::IgnoreResult(&base::DeleteFile), path));
      std::move(callback).Run(/*success=*/false, base::FilePath());
      return;
    }

    // Passing the notification to the callback so that it's destructed once
    // file upload finishes.
    auto notification =
        std::make_unique<policy::skyvault::SkyvaultCaptureUploadNotification>(
            path, for_video);
    auto notification_weak_ptr = notification->GetWeakPtr();
    auto uploader = ash::cloud_upload::OdfsSkyvaultUploader::Upload(
        profile, path, policy::local_user_files::UploadTrigger::kScreenCapture,
        base::BindRepeating(
            &policy::skyvault::SkyvaultCaptureUploadNotification::
                UpdateProgress,
            notification_weak_ptr),
        base::BindOnce(&CaptureFileFinalized, path, std::move(callback),
                       std::move(notification)),
        thumbnail);
    if (notification_weak_ptr) {
      notification_weak_ptr->SetCancelClosure(base::BindOnce(
          &ash::cloud_upload::OdfsSkyvaultUploader::Cancel, uploader));
    }
    return;
  }
  std::move(callback).Run(/*success=*/true, path);
}

base::FilePath ChromeCaptureModeDelegate::RedirectFilePath(
    const base::FilePath& path) {
  if (odfs_temp_dir_.path().empty()) {
    return path;
  }
  base::FilePath odfs_path = GetOneDriveVirtualPath();
  if (!odfs_path.empty() && path.DirName() == odfs_path) {
    return odfs_temp_dir_.path().Append(path.BaseName());
  }
  if (!odfs_path.empty() && odfs_path.IsParent(path)) {
    base::FilePath ret = odfs_temp_dir_.path();
    if (odfs_path.AppendRelativePath(path, &ret)) {
      return ret;
    }
  }
  return path;
}

std::unique_ptr<ash::AshWebView>
ChromeCaptureModeDelegate::CreateSearchResultsView() const {
  return std::make_unique<ash::SearchResultsView>();
}

void ChromeCaptureModeDelegate::DetectTextInImage(
    const SkBitmap& image,
    ash::OnTextDetectionComplete callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(ash::features::IsCaptureModeOnDeviceOcrEnabled());

  Profile* profile = ProfileManager::GetActiveUserProfile();
  if (!profile) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  if (optical_character_recognizer_ &&
      optical_character_recognizer_->is_ready()) {
    // Request `PerformOcr` asynchronously, so that it can be handled similarly
    // to the case where the OCR is not ready yet.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&ChromeCaptureModeDelegate::PerformOcr,
                                weak_ptr_factory_.GetWeakPtr(), image,
                                std::move(callback)));
    return;
  }

  // Set a pending request to be fulfilled after the OCR service is ready. We
  // only need to fulfill the latest request when the OCR service becomes ready,
  // so if there is a previous request then respond to it with nullopt and
  // create a new request with the new `image` and `callback`.
  if (!pending_ocr_request_callback_.is_null()) {
    std::move(pending_ocr_request_callback_).Run(std::nullopt);
  }
  pending_ocr_request_image_ = image;
  pending_ocr_request_callback_ = std::move(callback);

  if (!optical_character_recognizer_) {
    ocr_service_initialized_callback_.Reset(
        base::BindOnce(&ChromeCaptureModeDelegate::OnOcrServiceInitialized,
                       weak_ptr_factory_.GetWeakPtr()));
    optical_character_recognizer_ =
        screen_ai::OpticalCharacterRecognizer::CreateWithStatusCallback(
            screen_ai::OcrServiceHandlerFactory::GetForBrowserContext(profile),
            screen_ai::mojom::OcrClientType::kScreenshotTextDetection,
            ocr_service_initialized_callback_.callback());
  }
}

void ChromeCaptureModeDelegate::SendLensWebRegionSearch(
    const gfx::Image& image,
    const bool is_standalone_session,
    const AccountId& account_id,
    ash::OnSearchUrlFetchedCallback search_callback,
    ash::OnTextDetectionComplete text_callback,
    ash::OnLensErrorCallback error_callback) {
  on_search_url_fetched_callback_ = std::move(search_callback);
  on_text_detection_complete_callback_ = std::move(text_callback);
  on_error_callback_ = std::move(error_callback);

  // Increment the `lens_request_id_` to represent a new request id.
  ++lens_request_id_;

  lens_request_account_id_ = account_id;

  GetPrimaryAccountAccessToken(
      lens_request_account_id_,
      base::BindRepeating(
          &ChromeCaptureModeDelegate::OnAccessTokenAvailableForImageSearch,
          weak_ptr_factory_.GetWeakPtr(), image, is_standalone_session,
          lens_request_id_, account_id),
      AccessTokenPurpose::kImageSearch);
}

bool ChromeCaptureModeDelegate::IsNetworkConnectionOffline() const {
  return content::GetNetworkConnectionTracker()->IsOffline();
}

void ChromeCaptureModeDelegate::DeleteRemoteFile(
    const base::FilePath& path,
    base::OnceCallback<void(bool)> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(GetOneDriveMountPointPath().IsParent(path), base::NotFatalUntil::M162);
  ash::cloud_upload::OdfsFileDeleter::Delete(path, std::move(callback));
}

bool ChromeCaptureModeDelegate::ActiveUserDefaultSearchProviderIsGoogle()
    const {
  // TODO(crbug.com/278643115): Take the account_id from the callers.
  const auto* active_session =
      session_manager::SessionManager::Get()->GetActiveSession();
  CHECK(active_session);

  TemplateURLService* template_url_service =
      ash::TemplateURLServiceProvider::Get().Find(active_session->account_id());
  CHECK(template_url_service);

  return search::DefaultSearchProviderIsGoogle(template_url_service);
}

void ChromeCaptureModeDelegate::OnGetDriveQuotaUsage(
    ash::OnGotDriveFsFreeSpace callback,
    drive::FileError error,
    drivefs::mojom::QuotaUsagePtr usage) {
  if (error != drive::FileError::FILE_ERROR_OK) {
    std::move(callback).Run(-1);
    return;
  }

  std::move(callback).Run(usage->free_cloud_bytes);
}

void ChromeCaptureModeDelegate::OnOcrServiceInitialized(bool is_successful) {
  CHECK(optical_character_recognizer_);
  if (is_successful) {
    PerformOcrOnPendingRequest();
  } else {
    ResetOcr();
  }
}

void ChromeCaptureModeDelegate::PerformOcrOnPendingRequest() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!pending_ocr_request_callback_.is_null());
  PerformOcr(pending_ocr_request_image_,
             std::move(pending_ocr_request_callback_));
}

void ChromeCaptureModeDelegate::PerformOcr(
    const SkBitmap& image,
    ash::OnTextDetectionComplete callback) {
  // Since `PerformOcr` is called asynchronously, it's possible that OCR becomes
  // unavailable before this point, e.g. if the capture mode session is closed
  // before OCR finishes initialization or if the OCR service is disconnected.
  if (!optical_character_recognizer_ ||
      !optical_character_recognizer_->is_ready()) {
    std::move(callback).Run(std::nullopt);
    ResetOcr();
    return;
  }

  optical_character_recognizer_->PerformOCR(
      image,
      base::BindOnce(&ChromeCaptureModeDelegate::OnOcrPerformed,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void ChromeCaptureModeDelegate::OnOcrPerformed(
    ash::OnTextDetectionComplete callback,
    screen_ai::mojom::VisualAnnotationPtr visual_annotation) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Reset the pending request image to save memory.
  pending_ocr_request_image_.reset();

  std::vector<std::string> text_lines;
  text_lines.reserve(visual_annotation->lines.size());
  for (screen_ai::mojom::LineBoxPtr& line : visual_annotation->lines) {
    text_lines.push_back(std::move(line->text_line));
  }
  std::move(callback).Run(base::JoinString(text_lines, "\n"));
}

void ChromeCaptureModeDelegate::ResetOcr() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ocr_service_initialized_callback_.Cancel();
  optical_character_recognizer_ = nullptr;
  pending_ocr_request_image_.reset();
  if (!pending_ocr_request_callback_.is_null()) {
    std::move(pending_ocr_request_callback_).Run(std::nullopt);
  }
}

void ChromeCaptureModeDelegate::GetPrimaryAccountAccessToken(
    const AccountId& account_id,
    base::RepeatingCallback<void(const std::string& access_token)> callback,
    AccessTokenPurpose purpose) {
  signin::IdentityManager* identity_manager =
      ash::IdentityManagerProvider::Get().Find(account_id);

  if (!identity_manager ||
      !identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    // TODO: crbug.com/399914333 - Determine error handling for the access
    // token.

    if (purpose == AccessTokenPurpose::kImageSearch) {
      VLOG(1) << "Image search failure: Identity manager missing or no primary "
                 "account.";
      if (on_error_callback_) {
        std::move(on_error_callback_)
            .Run(ash::CaptureModeImageSearchResult::kFailureIdentityManager,
                 ash::CaptureModeTextDetectionResult::kUnreached);
      }
    } else {
      VLOG(1) << "Text detection failure: Identity manager missing or no "
                 "primary account.";
      if (on_error_callback_) {
        std::move(on_error_callback_)
            .Run(ash::CaptureModeImageSearchResult::kSuccess,
                 ash::CaptureModeTextDetectionResult::kFailureIdentityManager);
      }
    }
    return;
  }

  primary_account_token_fetcher_ =
      std::make_unique<signin::PrimaryAccountAccessTokenFetcher>(
          signin::OAuthConsumerId::kCaptureModeDelegate, identity_manager,
          base::BindOnce(
              &ChromeCaptureModeDelegate::PrimaryAccountAccessTokenAvailable,
              base::Unretained(this), std::move(callback), purpose),
          signin::PrimaryAccountAccessTokenFetcher::Mode::kImmediate,
          signin::ConsentLevel::kSignin);
}

void ChromeCaptureModeDelegate::PrimaryAccountAccessTokenAvailable(
    base::RepeatingCallback<void(const std::string& access_token)> callback,
    AccessTokenPurpose purpose,
    GoogleServiceAuthError error,
    signin::AccessTokenInfo access_token_info) {
  // Reset token fetcher for the next request.
  CHECK(primary_account_token_fetcher_, base::NotFatalUntil::M162);
  primary_account_token_fetcher_.reset();

  if (error.state() != GoogleServiceAuthError::NONE) {
    if (purpose == AccessTokenPurpose::kImageSearch) {
      VLOG(1) << "Image search failure: Access token authentication error - " +
                     error.ToString();
      if (on_error_callback_) {
        std::move(on_error_callback_)
            .Run(ash::CaptureModeImageSearchResult::kFailureAccessTokenAuth,
                 ash::CaptureModeTextDetectionResult::kUnreached);
      }
    } else {
      VLOG(1)
          << "Text detection failure: Access token authentication error - " +
                 error.ToString();
      if (on_error_callback_) {
        std::move(on_error_callback_)
            .Run(ash::CaptureModeImageSearchResult::kSuccess,
                 ash::CaptureModeTextDetectionResult::kFailureAccessTokenAuth);
      }
    }
    return;
  }

  if (access_token_info.token.empty()) {
    // TODO: crbug.com/446249623 - Add separate error handling for text
    // detection.

    if (purpose == AccessTokenPurpose::kImageSearch) {
      VLOG(1) << "Image search failure: Empty access token.";
      if (on_error_callback_) {
        std::move(on_error_callback_)
            .Run(ash::CaptureModeImageSearchResult::kFailureEmptyAccessToken,
                 ash::CaptureModeTextDetectionResult::kUnreached);
      }
    } else {
      VLOG(1) << "Text detection failure: Empty access token.";
      if (on_error_callback_) {
        std::move(on_error_callback_)
            .Run(ash::CaptureModeImageSearchResult::kSuccess,
                 ash::CaptureModeTextDetectionResult::kFailureEmptyAccessToken);
      }
    }
    return;
  }

  std::move(callback).Run(access_token_info.token);
}

void ChromeCaptureModeDelegate::OnAccessTokenAvailableForImageSearch(
    const gfx::Image& original_image,
    const bool is_standalone_session,
    const int request_id,
    const AccountId& account_id,
    const std::string& access_token) {
  CHECK(!access_token.empty());

  // Create the POST request and add the access token for authentication.
  auto resource_request = std::make_unique<network::ResourceRequest>();
  resource_request->method = net::HttpRequestHeaders::kPostMethod;
  resource_request->headers.SetHeader(
      net::HttpRequestHeaders::kAuthorization,
      base::StringPrintf("Bearer %s", access_token.c_str()));

  gfx::Image image = original_image;
  if (NeedsDownscale(original_image)) {
    image = gfx::ResizedImageForMaxDimensions(
        original_image, lens::kMaxPixelsForImageSearch,
        lens::kMaxPixelsForImageSearch, lens::kMaxAreaForImageSearch);
  }

  TemplateURLRef::PostContent post_content;

  // Get the search provider (must be Google) so we can get the base URL for
  // image search.
  TemplateURLService* template_url_service =
      ash::TemplateURLServiceProvider::Get().Find(account_id);
  CHECK(template_url_service);
  CHECK(search::DefaultSearchProviderIsGoogle(template_url_service));
  const TemplateURL* const default_provider =
      template_url_service->GetDefaultSearchProvider();
  CHECK(default_provider);

  // Encode the image into the search args.
  TemplateURLRef::SearchTermsArgs search_args =
      TemplateURLRef::SearchTermsArgs(std::u16string());
  size_t encoded_size_bytes;
  EncodeImageIntoSearchArgs(image, encoded_size_bytes, search_args);

  search_args.processed_image_dimensions =
      base::NumberToString(image.Size().width()) + "," +
      base::NumberToString(image.Size().height());
  search_args.image_original_size = original_image.Size();

  // Create the search URL and encode the image data into `post_content`.
  GURL search_url(default_provider->image_url_ref().ReplaceSearchTerms(
      search_args, template_url_service->search_terms_data(), &post_content));

  // Append necessary parameters to the URL.
  // Entry point.
  std::string entry_point_value = is_standalone_session
                                      ? kQueryParamEntryPointValueLauncher
                                      : kQueryParamEntryPointValueScreenshot;
  search_url = net::AppendOrReplaceQueryParameter(
      search_url, kQueryParamEntryPointName, entry_point_value);

  // Client surface (e.g., Photos, YouTube, Chromnient, etc.).
  search_url = net::AppendOrReplaceQueryParameter(
      search_url, kQueryParamSurfaceName, kQueryParamSurfaceValue);

  // Viewport dimensions.
  search_url = net::AppendOrReplaceQueryParameter(
      search_url, kQueryParamViewportWidthName,
      base::NumberToString(ash::capture_mode::kSearchResultsPanelWebViewWidth));
  search_url = net::AppendOrReplaceQueryParameter(
      search_url, kQueryParamViewportHeightName,
      base::NumberToString(
          ash::capture_mode::kSearchResultsPanelWebViewHeight));

  // Start time.
  const std::string epoch_time =
      base::NumberToString(base::Time::Now().InMillisecondsSinceUnixEpoch());
  search_url = net::AppendOrReplaceQueryParameter(
      search_url, kQueryParamStartTimeName, epoch_time);

  resource_request->url = search_url;

  // Create a `SimpleURLLoader` to upload the image data and send the resource
  // request.
  std::unique_ptr<network::SimpleURLLoader> simple_url_loader =
      network::SimpleURLLoader::Create(std::move(resource_request),
                                       kTrafficAnnotation);
  network::SimpleURLLoader* simple_url_loader_ptr = simple_url_loader.get();
  simple_url_loader->AttachStringForUpload(post_content.second,
                                           post_content.first);
  uploads_in_progress_.insert(uploads_in_progress_.begin(),
                              std::move(simple_url_loader));

  if (!url_loader_factory_) {
    // Lazily create the URLLoaderFactory.
    url_loader_factory_ = GetSharedURLLoaderFactory(account_id);
    CHECK(url_loader_factory_);
  }

  simple_url_loader_ptr->DownloadHeadersOnly(
      url_loader_factory_.get(),
      base::BindOnce(
          &ChromeCaptureModeDelegate::OnDispatchCompleteForImageSearch,
          weak_ptr_factory_.GetWeakPtr(), simple_url_loader_ptr->GetWeakPtr(),
          access_token, request_id));
}

void ChromeCaptureModeDelegate::OnAccessTokenAvailableForCopyText(
    const std::string vsr_id,
    const int request_id,
    const std::string& access_token) {
  CHECK(!access_token.empty(), base::NotFatalUntil::M162);

  // Create a new GET request for the text metadata.
  auto resource_request = std::make_unique<network::ResourceRequest>();
  resource_request->headers.SetHeader(
      net::HttpRequestHeaders::kAuthorization,
      base::StringPrintf("Bearer %s", access_token.c_str()));

  // Add the VSR ID as a URL parameter so Lens knows which image search we are
  // trying to get the metadata for.
  GURL text_url(kLensWebQFMetadataURL);
  text_url = net::AppendOrReplaceQueryParameter(text_url, "vsrid", vsr_id);
  resource_request->url = text_url;

  std::unique_ptr<network::SimpleURLLoader> simple_url_loader =
      network::SimpleURLLoader::Create(std::move(resource_request),
                                       kTrafficAnnotation);
  network::SimpleURLLoader* simple_url_loader_ptr = simple_url_loader.get();
  uploads_in_progress_.insert(uploads_in_progress_.begin(),
                              std::move(simple_url_loader));

  simple_url_loader_ptr->DownloadToStringOfUnboundedSizeUntilCrashAndDie(
      url_loader_factory_.get(),
      base::BindOnce(&ChromeCaptureModeDelegate::OnDispatchCompleteForCopyText,
                     weak_ptr_factory_.GetWeakPtr(),
                     simple_url_loader_ptr->GetWeakPtr(), access_token,
                     request_id));
}

void ChromeCaptureModeDelegate::OnDispatchCompleteForImageSearch(
    base::WeakPtr<const network::SimpleURLLoader> url_loader,
    const std::string& access_token,
    const int request_id,
    scoped_refptr<net::HttpResponseHeaders> headers) {
  absl::Cleanup deferred_runner = [this, url_loader]() {
    uploads_in_progress_.remove_if(base::MatchesUniquePtr(url_loader.get()));
  };

  // If the given `request_id` does not match the current request id, we should
  // not run the callback, and just wait for the most recent request to resolve.
  if (request_id != lens_request_id_) {
    VLOG(1) << "Request ID invalid after dispatch completed for Image Search.";
    return;
  }

  const network::SimpleURLLoader* simple_url_loader = url_loader.get();
  CHECK(simple_url_loader);

  // We only consider the request a success if we both get a response and the
  // header is present, otherwise it's a failure.
  int response_code = kHttpPostFailNoConnection;
  if (headers) {
    response_code = headers->response_code();
  }

  // If the response code is not a success, return early and let the user know
  // an error has occurred.
  if (!network::IsSuccessfulStatus(response_code)) {
    VLOG(1) << "Image search failure: Unsuccessful status code.";
    if (on_error_callback_) {
      std::move(on_error_callback_)
          .Run(
              ash::CaptureModeImageSearchResult::kFailureUnsuccessfulStatusCode,
              ash::CaptureModeTextDetectionResult::kUnreached);
    }
    return;
  }

  // Success, return the search results URL to be used by the panel, before
  // continuing to text detection.
  const GURL final_url = simple_url_loader->GetFinalURL();
  VLOG(1) << "Image search success.";
  if (on_search_url_fetched_callback_) {
    std::move(on_search_url_fetched_callback_).Run(final_url);
  }

  // Get the vsr ID from the redirect URL so it can be used again in the
  // /qfmetadata request.
  std::string vsr_id;
  if (!net::GetValueForKeyInQuery(final_url, "vsrid", &vsr_id)) {
    VLOG(1) << "Text detection failure: Missing VSR ID.";
    if (on_error_callback_) {
      std::move(on_error_callback_)
          .Run(ash::CaptureModeImageSearchResult::kSuccess,
               ash::CaptureModeTextDetectionResult::kFailureMissingVsrId);
    }
    return;
  }

  // Get a new access token, as they are short lived and we don't want to risk
  // the original expiring.
  GetPrimaryAccountAccessToken(
      lens_request_account_id_,
      base::BindRepeating(
          &ChromeCaptureModeDelegate::OnAccessTokenAvailableForCopyText,
          weak_ptr_factory_.GetWeakPtr(), vsr_id, request_id),
      AccessTokenPurpose::kTextDetection);
}

void ChromeCaptureModeDelegate::OnDispatchCompleteForCopyText(
    base::WeakPtr<const network::SimpleURLLoader> url_loader,
    const std::string& access_token,
    const int request_id,
    std::optional<std::string> response_body) {
  absl::Cleanup deferred_runner = [this, url_loader]() {
    uploads_in_progress_.remove_if(base::MatchesUniquePtr(url_loader.get()));
  };

  // If the given `request_id` does not match the current request id, we should
  // not run the callback, and just wait for the most recent request to resolve.
  if (request_id != lens_request_id_) {
    VLOG(1) << "Request ID invalid after dispatch completed for Copy Text.";
    return;
  }

  // If there is no response body, return early and let the user know an error
  // has occurred.
  if (!response_body) {
    VLOG(1) << "Text detection failure: Missing response body.";
    if (on_error_callback_) {
      std::move(on_error_callback_)
          .Run(
              ash::CaptureModeImageSearchResult::kSuccess,
              ash::CaptureModeTextDetectionResult::kFailureMissingResponseBody);
    }
    return;
  }

  // Response body that has a form of JSON contains protection characters
  // against XSSI that have to be removed. See go/xssi.
  std::string json_data = std::move(response_body).value();
  json_data =
      json_data.substr(std::min(json_data.find('\n'), json_data.size()));

  std::optional<base::ListValue> result =
      base::JSONReader::ReadList(json_data, base::JSON_PARSE_RFC);

  std::string extracted_text;
  // Attempty to parse the JSON further to get the extracted text. If
  // unsuccessful, return early and let the user know an error has occurred.
  if (!result ||
      !ParseQueryFormulationMetadataResponse(*result, extracted_text)) {
    VLOG(1) << "Text detection failure: Issues parsing QFMetadata.";
    if (on_error_callback_) {
      std::move(on_error_callback_)
          .Run(ash::CaptureModeImageSearchResult::kSuccess,
               ash::CaptureModeTextDetectionResult::kFailureParseQFMetadata);
    }
    return;
  }

  // Success, return the text to be used by the "Copy Text" action button.
  if (extracted_text.empty()) {
    VLOG(1) << "Text detection success: no text present.";
  } else {
    VLOG(1) << "Text detection success: text present.";
  }
  if (on_text_detection_complete_callback_) {
    std::move(on_text_detection_complete_callback_).Run(extracted_text);
  }
}
