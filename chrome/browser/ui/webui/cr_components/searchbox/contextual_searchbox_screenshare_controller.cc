// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_screenshare_controller.h"

#include <optional>
#include <utility>

#include "build/build_config.h"
#include "content/public/browser/web_contents.h"
#include "third_party/skia/include/core/SkBitmap.h"

#if !BUILDFLAG(IS_ANDROID)
#include <stddef.h>

#include <algorithm>

#include "base/base64.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/task/bind_post_task.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "chrome/browser/media/webrtc/desktop_media_list.h"
#include "chrome/browser/media/webrtc/desktop_media_picker.h"
#include "chrome/browser/media/webrtc/desktop_media_picker_controller.h"
#include "chrome/browser/media/webrtc/desktop_media_picker_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/cached_screen_session_store.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/grit/branded_strings.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/desktop_capture.h"
#include "content/public/browser/desktop_media_id.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "skia/ext/image_operations.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "ui/base/base_window.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/gfx/codec/png_codec.h"

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/media/webrtc/desktop_media_picker_utils.h"
#endif

namespace {

constexpr char kScreenshotFileName[] = "Screenshot.png";
constexpr char kScreenshotMimeType[] = "image/png";
constexpr int kMaxImageDimension = 2048;
constexpr int kMaxThumbnailDimension = 120;

SkBitmap DownscaleScreenshotBitmapIfNeeded(const SkBitmap& bitmap,
                                           int max_dimension) {
  if (bitmap.empty() ||
      (bitmap.width() <= max_dimension && bitmap.height() <= max_dimension)) {
    return bitmap;
  }

  gfx::Size scaled_size = lens::GetPreferredSize(
      gfx::Size(bitmap.width(), bitmap.height()), max_dimension, max_dimension);
  return skia::ImageOperations::Resize(
      bitmap, skia::ImageOperations::ResizeMethod::RESIZE_GOOD,
      scaled_size.width(), scaled_size.height());
}

ContextualSearchboxScreenshareController::ProcessedScreenshot
ProcessScreenshotInBackground(const SkBitmap& bitmap) {
  ContextualSearchboxScreenshareController::ProcessedScreenshot result;
  SkBitmap final_bitmap =
      DownscaleScreenshotBitmapIfNeeded(bitmap, kMaxImageDimension);

  std::optional<std::vector<uint8_t>> png_bytes =
      gfx::PNGCodec::EncodeBGRASkBitmap(final_bitmap,
                                        /*discard_transparency=*/false);
  if (!png_bytes) {
    return result;
  }
  result.png_bytes = std::move(*png_bytes);

  if (final_bitmap.width() <= kMaxThumbnailDimension &&
      final_bitmap.height() <= kMaxThumbnailDimension) {
    result.thumbnail_data_url = base::StrCat(
        {"data:image/png;base64,", base::Base64Encode(result.png_bytes)});
    return result;
  }

  SkBitmap thumbnail_bitmap =
      DownscaleScreenshotBitmapIfNeeded(final_bitmap, kMaxThumbnailDimension);
  std::optional<std::vector<uint8_t>> thumbnail_png_bytes =
      gfx::PNGCodec::EncodeBGRASkBitmap(thumbnail_bitmap,
                                        /*discard_transparency=*/false);
  if (thumbnail_png_bytes) {
    result.thumbnail_data_url = base::StrCat(
        {"data:image/png;base64,", base::Base64Encode(*thumbnail_png_bytes)});
  }
  return result;
}

std::optional<lens::ImageEncodingOptions> CreateImageEncodingOptions() {
  const auto& image_upload_config =
      ntp_composebox::FeatureConfig::Get().config.composebox().image_upload();
  return lens::ImageEncodingOptions{
      .max_size = image_upload_config.downscale_max_image_size(),
      .max_height = image_upload_config.downscale_max_image_height(),
      .max_width = image_upload_config.downscale_max_image_width(),
      .compression_quality = image_upload_config.image_compression_quality()};
}

#if BUILDFLAG(IS_WIN)
// Delay screen capture on Windows after the media picker dialog is destroyed
// to allow the Desktop Window Manager (DWM) to complete a composition pass and
// unmap the dialog's window from the desktop capture surface.
// Matches GlicScreenshotCapturerImpl and DesktopMediaPickerDialogView delays.
constexpr base::TimeDelta kDefaultScreenCaptureDelay = base::Milliseconds(500);
#endif

}  // namespace

#if BUILDFLAG(IS_MAC)
BASE_FEATURE(kOmniboxEverywhereNativeScreenPicker,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif
#endif  // !BUILDFLAG(IS_ANDROID)

void ContextualSearchboxScreenshareController::Delegate::
    ShowRegionSelectOverlayForDisplays(const RegionSelectDisplaysParams& params,
                                       RegionSelectDisplaysCallback callback) {
  std::move(callback).Run({});
}

#if !BUILDFLAG(IS_ANDROID)
// Tracks an in-progress region capture that screenshots each cached connected
// display one at a time before showing the per-display overlay.
struct ContextualSearchboxScreenshareController::PendingCachedRegionCapture {
  PendingCachedRegionCapture(std::vector<int64_t> display_ids,
                             StartScreenshareCallback callback)
      : display_ids(std::move(display_ids)), callback(std::move(callback)) {}
  ~PendingCachedRegionCapture() = default;

  std::vector<int64_t> display_ids;
  size_t next_index = 0;
  base::flat_map<int64_t, SkBitmap> screenshots;
  StartScreenshareCallback callback;
};
#endif

ContextualSearchboxScreenshareController::
    ContextualSearchboxScreenshareController(
        content::WebContents* web_contents,
        Host* host,
        Delegate* delegate,
        DesktopMediaPickerFactory* picker_factory)
    : web_contents_(web_contents),
      host_(host),
      delegate_(delegate)
#if !BUILDFLAG(IS_ANDROID)
      ,
      picker_factory_(picker_factory)
#endif
{
}

ContextualSearchboxScreenshareController::
    ~ContextualSearchboxScreenshareController() {
#if !BUILDFLAG(IS_ANDROID)
  if (IsScreenshareInProgress()) {
    NotifyScreensharePickerClosed();
  }
  if (pending_screenshare_callback_) {
    std::move(pending_screenshare_callback_).Run(std::nullopt);
  }
  if (pending_cached_region_capture_ &&
      pending_cached_region_capture_->callback) {
    std::move(pending_cached_region_capture_->callback).Run(std::nullopt);
  }
#endif
}

void ContextualSearchboxScreenshareController::ShowScreenshotMenu(
    const gfx::Rect& anchor_rect) {
  if (delegate_) {
    delegate_->ShowScreenshotMenu(anchor_rect, weak_ptr_factory_.GetWeakPtr());
  } else {
    OnScreenshotMenuClosed();
  }
}

void ContextualSearchboxScreenshareController::OnScreenshotMenuClosed() {
  if (host_) {
    host_->OnScreenshotMenuClosed();
  }
}

// static
bool ContextualSearchboxScreenshareController::UsesNativePicker() {
#if BUILDFLAG(IS_MAC)
  return ShouldUseSCContentSharingPicker() &&
         base::FeatureList::IsEnabled(kOmniboxEverywhereNativeScreenPicker);
#else
  return false;
#endif  // BUILDFLAG(IS_MAC)
}

void ContextualSearchboxScreenshareController::StartScreenshare(
    bool prefer_entire_screen,
    StartScreenshareCallback callback) {
#if !BUILDFLAG(IS_ANDROID)
  StartScreenshareInternal(prefer_entire_screen, /*is_region_capture=*/false,
                           std::move(callback));
#else
  std::move(callback).Run(std::nullopt);
#endif
}

void ContextualSearchboxScreenshareController::CaptureRegionScreenshot(
    CaptureRegionScreenshotCallback callback) {
#if !BUILDFLAG(IS_ANDROID)
  StartScreenshareInternal(/*prefer_entire_screen=*/true,
                           /*is_region_capture=*/true, std::move(callback));
#else
  std::move(callback).Run(std::nullopt);
#endif
}

bool ContextualSearchboxScreenshareController::CancelChromeDefaultPicker() {
#if !BUILDFLAG(IS_ANDROID)
  if (!screenshare_picker_controller_) {
    return false;
  }

  // Resetting `screenshare_picker_controller_` destroys its `done_callback_`,
  // which invokes the `mojo::WrapCallbackWithDefaultInvokeIfNotRun` wrapper
  // created in `StartScreenshareInternal` with `std::nullopt`.
  screenshare_picker_controller_.reset();
  chrome_default_picker_destroyed_ = false;
  pending_screenshare_source_.reset();
  pending_region_capture_source_.reset();

  auto callback = std::move(pending_screenshare_callback_);
  weak_ptr_factory_.InvalidateWeakPtrs();
  if (callback) {
    std::move(callback).Run(std::nullopt);
  }

  NotifyScreensharePickerClosed();
  return true;
#else
  return false;
#endif
}

void ContextualSearchboxScreenshareController::CaptureWindow(
    const content::DesktopMediaID& window,
    StartScreenshareCallback callback) {
#if !BUILDFLAG(IS_ANDROID)
  CHECK_EQ(window.type, content::DesktopMediaID::TYPE_WINDOW);
  if (IsScreenshareInProgress()) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  CaptureAndUploadScreenshot(window, std::move(callback));
#else
  std::move(callback).Run(std::nullopt);
#endif
}

bool ContextualSearchboxScreenshareController::IsScreenshareInProgress() const {
#if !BUILDFLAG(IS_ANDROID)
  return screenshare_picker_controller_ || is_capturing_ ||
         is_native_picker_open_ || is_region_overlay_open_ ||
         pending_screenshare_callback_ || pending_cached_region_capture_;
#else
  return false;
#endif
}

#if !BUILDFLAG(IS_ANDROID)
void ContextualSearchboxScreenshareController::StartScreenshareInternal(
    bool prefer_entire_screen,
    bool is_region_capture,
    StartScreenshareCallback callback) {
  if (IsScreenshareInProgress()) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  const bool use_native_picker = UsesNativePicker();

  auto safe_callback = mojo::WrapCallbackWithDefaultInvokeIfNotRun(
      std::move(callback), std::nullopt);
  if (!use_native_picker) {
#if BUILDFLAG(IS_MAC)
    FallbackToChromeDefaultPicker(prefer_entire_screen, is_region_capture,
                                  std::move(safe_callback));
#else
    if (is_region_capture) {
      CaptureFullDesktopRegionScreenshot(std::move(safe_callback));
    } else {
      FallbackToChromeDefaultPicker(prefer_entire_screen,
                                    /*is_region_capture=*/false,
                                    std::move(safe_callback));
    }
#endif
    return;
  }

  if (is_region_capture) {
    if (std::vector<int64_t> cached_display_ids =
            PruneAndGetConnectedCachedDisplayIds();
        !cached_display_ids.empty()) {
      StartCachedRegionCapture(std::move(cached_display_ids),
                               std::move(safe_callback));
      return;
    }
  }

  OpenNativePicker(prefer_entire_screen, is_region_capture,
                   std::move(safe_callback));
}

void ContextualSearchboxScreenshareController::OpenNativePicker(
    bool prefer_entire_screen,
    bool is_region_capture,
    StartScreenshareCallback callback) {
  content::DesktopMediaID::Type target_capture_type =
      prefer_entire_screen ? content::DesktopMediaID::TYPE_SCREEN
                           : content::DesktopMediaID::TYPE_WINDOW;

  auto [picker_selected_callback, remaining_callback] =
      base::SplitOnceCallback(std::move(callback));
  auto [picker_cancelled_callback, fallback_callback] =
      base::SplitOnceCallback(std::move(remaining_callback));

  // Notify the delegate synchronously on the UI thread before posting to the
  // IO thread so that host popup widgets (e.g. OmniboxEverywhere) are ordered
  // out immediately before `SCContentSharingPicker` enumerates and attaches
  // window-sharing overlays on screen.
  is_native_picker_open_ = true;
  NotifyScreensharePickerOpened();

  content::GetIOThreadTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindOnce(
          &content::desktop_capture::OpenNativeScreenCapturePicker,
          target_capture_type,
          base::BindPostTask(
              content::GetUIThreadTaskRunner({}),
              base::BindOnce(&ContextualSearchboxScreenshareController::
                                 OnNativePickerCreated,
                             weak_ptr_factory_.GetWeakPtr())),
          base::BindPostTask(
              content::GetUIThreadTaskRunner({}),
              base::BindOnce(&ContextualSearchboxScreenshareController::
                                 OnNativePickerSourceSelected,
                             weak_ptr_factory_.GetWeakPtr(),
                             target_capture_type, is_region_capture,
                             std::move(picker_selected_callback))),
          base::BindPostTask(
              content::GetUIThreadTaskRunner({}),
              base::BindOnce(&ContextualSearchboxScreenshareController::
                                 OnNativePickerCancelled,
                             weak_ptr_factory_.GetWeakPtr(),
                             std::move(picker_cancelled_callback))),
          base::BindPostTask(
              content::GetUIThreadTaskRunner({}),
#if BUILDFLAG(IS_MAC)
              base::BindOnce(&ContextualSearchboxScreenshareController::
                                 FallbackToChromeDefaultPicker,
                             weak_ptr_factory_.GetWeakPtr(),
                             prefer_entire_screen, is_region_capture,
                             std::move(fallback_callback))
#else
              is_region_capture
                  ? base::BindOnce(&ContextualSearchboxScreenshareController::
                                       CaptureFullDesktopRegionScreenshot,
                                   weak_ptr_factory_.GetWeakPtr(),
                                   std::move(fallback_callback))
                  : base::BindOnce(&ContextualSearchboxScreenshareController::
                                       FallbackToChromeDefaultPicker,
                                   weak_ptr_factory_.GetWeakPtr(),
                                   prefer_entire_screen,
                                   /*is_region_capture=*/false,
                                   std::move(fallback_callback))
#endif
                  )));
}

std::vector<int64_t> ContextualSearchboxScreenshareController::
    PruneAndGetConnectedCachedDisplayIds() {
  CachedScreenSessionStore* store = GetCachedScreenSessionStore();
  if (!store) {
    return {};
  }

  const std::vector<int64_t> cached_display_ids = store->GetCachedDisplayIds();
  if (cached_display_ids.empty()) {
    return {};
  }

  display::Screen* screen = display::Screen::Get();
  if (!screen) {
    return {};
  }

  const std::vector<display::Display>& connected_displays =
      screen->GetAllDisplays();
  std::vector<int64_t> connected_cached_display_ids;
  for (int64_t display_id : cached_display_ids) {
    if (std::ranges::contains(connected_displays, display_id,
                              &display::Display::id)) {
      connected_cached_display_ids.push_back(display_id);
    } else {
      store->Evict(display_id);
    }
  }
  return connected_cached_display_ids;
}

void ContextualSearchboxScreenshareController::StartCachedRegionCapture(
    std::vector<int64_t> display_ids,
    StartScreenshareCallback callback) {
  is_capturing_ = true;
  pending_cached_region_capture_ = std::make_unique<PendingCachedRegionCapture>(
      std::move(display_ids), std::move(callback));
  // Hide the host popup before capturing any cached display so the popup is
  // never included in the screenshots.
  NotifyScreensharePickerOpened();
  CaptureNextCachedDisplay();
}

void ContextualSearchboxScreenshareController::CaptureNextCachedDisplay() {
  CHECK(pending_cached_region_capture_);
  CachedScreenSessionStore* store = GetCachedScreenSessionStore();
  while (pending_cached_region_capture_->next_index <
         pending_cached_region_capture_->display_ids.size()) {
    const int64_t display_id =
        pending_cached_region_capture_
            ->display_ids[pending_cached_region_capture_->next_index++];
    content::desktop_capture::RetainedNativeScreenCaptureSession* session =
        store ? store->Get(display_id) : nullptr;
    if (!session) {
      continue;
    }
    active_screenshot_request_ = session->CaptureScreenshot(
        base::BindOnce(&ContextualSearchboxScreenshareController::
                           OnCachedRegionDisplayCaptured,
                       weak_ptr_factory_.GetWeakPtr(), display_id));
    if (active_screenshot_request_) {
      return;
    }
    // A session that cannot start a capture is of no further use.
    EvictCachedScreenSession(display_id);
  }

  FinishCachedRegionCapture();
}

void ContextualSearchboxScreenshareController::OnCachedRegionDisplayCaptured(
    int64_t display_id,
    const SkBitmap& bitmap) {
  active_screenshot_request_.reset();
  if (!pending_cached_region_capture_) {
    return;
  }
  if (bitmap.drawsNothing()) {
    // An empty bitmap means that the session can no longer be captured.
    EvictCachedScreenSession(display_id);
  } else {
    pending_cached_region_capture_->screenshots.insert_or_assign(display_id,
                                                                 bitmap);
  }
  CaptureNextCachedDisplay();
}

void ContextualSearchboxScreenshareController::FinishCachedRegionCapture() {
  CHECK(pending_cached_region_capture_);
  auto state = std::move(pending_cached_region_capture_);
  if (!delegate_) {
    is_capturing_ = false;
    NotifyScreensharePickerClosed();
    std::move(state->callback).Run(std::nullopt);
    return;
  }

  if (state->screenshots.empty()) {
    // Every cached display failed to produce a frame (and has been evicted).
    // Fall back to the native picker once within the same request while
    // keeping the host popup hidden (`is_picker_open_notified_` stays true).
    is_capturing_ = false;
    OpenNativePicker(/*prefer_entire_screen=*/true,
                     /*is_region_capture=*/true, std::move(state->callback));
    return;
  }

  is_region_overlay_open_ = true;
  Delegate::RegionSelectDisplaysParams params;
  params.screenshots = std::move(state->screenshots);
  delegate_->ShowRegionSelectOverlayForDisplays(
      params, base::BindOnce(&ContextualSearchboxScreenshareController::
                                 OnDisplaysRegionSelectCompleted,
                             weak_ptr_factory_.GetWeakPtr(),
                             std::move(state->callback)));
}

void ContextualSearchboxScreenshareController::
    CaptureFullDesktopRegionScreenshot(
        CaptureRegionScreenshotCallback callback) {
  is_native_picker_open_ = false;
  if (IsScreenshareInProgress()) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  NotifyScreensharePickerOpened();
  // Captures the full virtual desktop across all connected monitors
  // (webrtc::kFullDesktopScreenId = -1).
  constexpr content::DesktopMediaID::Id kFullDesktopScreenId = -1;
  content::DesktopMediaID source(content::DesktopMediaID::TYPE_SCREEN,
                                 kFullDesktopScreenId);
  CaptureAndUploadScreenshot(source, std::move(callback),
                             RegionCaptureSource::AllDisplays());
}

void ContextualSearchboxScreenshareController::OnNativePickerCreated(
    content::DesktopMediaID::Id /*session_id*/) {
  is_native_picker_open_ = true;
  NotifyScreensharePickerOpened();
}

void ContextualSearchboxScreenshareController::OnNativePickerSourceSelected(
    content::DesktopMediaID::Type capture_type,
    bool is_region_capture,
    StartScreenshareCallback callback,
    webrtc::DesktopCapturer::Source selected_source) {
  is_native_picker_open_ = false;
  content::DesktopMediaID media_id(capture_type, selected_source.id);
#if BUILDFLAG(IS_MAC)
  media_id.id_type = content::DesktopMediaID::IdType::kNativePickerSession;
#endif

  std::optional<RegionCaptureSource> region_source;
  if (is_region_capture) {
    CHECK_NE(selected_source.display_id, webrtc::kInvalidDisplayId);
    region_source = RegionCaptureSource::ForDisplay(selected_source.display_id);
  }

  if (content::desktop_capture::RetainedNativeScreenCaptureSession* session =
          TryRetainScreenSession(selected_source.display_id, media_id)) {
    CaptureAndUploadScreenshotFromCachedSession(
        *session, selected_source.display_id, std::move(callback),
        std::move(region_source));
    return;
  }

  CaptureAndUploadScreenshot(media_id, std::move(callback), region_source);
}

void ContextualSearchboxScreenshareController::OnNativePickerCancelled(
    StartScreenshareCallback callback) {
  is_native_picker_open_ = false;
  NotifyScreensharePickerClosed();
  std::move(callback).Run(std::nullopt);
}

void ContextualSearchboxScreenshareController::FallbackToChromeDefaultPicker(
    bool prefer_entire_screen,
    bool is_region_capture,
    StartScreenshareCallback callback) {
  is_native_picker_open_ = false;
  if (IsScreenshareInProgress()) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  chrome_default_picker_destroyed_ = false;
  pending_screenshare_source_.reset();
  pending_screenshare_callback_.Reset();
  pending_region_capture_source_.reset();
  screenshare_picker_controller_ =
      std::make_unique<DesktopMediaPickerController>(picker_factory_);

  DesktopMediaPicker::Params picker_params(
      DesktopMediaPicker::Params::RequestSource::kSearchbox);
  picker_params.web_contents = nullptr;
  picker_params.includable_web_contents_filter =
      base::BindRepeating([](content::WebContents*) { return true; });

  gfx::NativeWindow parent_window = gfx::NativeWindow();
  if (web_contents_) {
    // Prefer `web_contents_->GetTopLevelNativeWindow()` so that when invoked
    // from a standalone popup (e.g. Loomnibox / Omnibox Everywhere), the
    // picker is positioned relative to the searchbox widget's monitor rather
    // than the main browser window.
    parent_window = web_contents_->GetTopLevelNativeWindow();
    if (!parent_window) {
      auto* browser_window = webui::GetBrowserWindowInterface(web_contents_);
      if (browser_window && browser_window->GetWindow()) {
        parent_window = browser_window->GetWindow()->GetNativeWindow();
      }
    }
  }

  picker_params.context = parent_window;
  picker_params.parent = parent_window;
  picker_params.app_name = l10n_util::GetStringUTF16(IDS_PRODUCT_NAME);
  picker_params.target_name = picker_params.app_name;
  picker_params.modality = ui::mojom::ModalType::kWindow;

  std::vector<DesktopMediaList::Type> sources;
  if (is_region_capture) {
    sources = {DesktopMediaList::Type::kScreen};
  } else {
    sources = {DesktopMediaList::Type::kScreen,
               DesktopMediaList::Type::kWindow};
  }
  picker_params.preferred_display_surface =
      prefer_entire_screen ? blink::mojom::PreferredDisplaySurface::MONITOR
                           : blink::mojom::PreferredDisplaySurface::WINDOW;
  picker_params.on_picker_destroying = base::BindRepeating(
      &ContextualSearchboxScreenshareController::OnChromeDefaultPickerDestroyed,
      weak_ptr_factory_.GetWeakPtr());

  screenshare_picker_controller_->Show(
      picker_params, sources,
      base::BindOnce(&ContextualSearchboxScreenshareController::
                         OnChromeDefaultPickerResults,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback),
                     is_region_capture),
      base::BindOnce(&ContextualSearchboxScreenshareController::
                         NotifyScreensharePickerOpened,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ContextualSearchboxScreenshareController::OnChromeDefaultPickerResults(
    StartScreenshareCallback callback,
    bool is_region_capture,
    const std::string& err,
    content::DesktopMediaID source) {
  screenshare_picker_controller_.reset();
  if (source.is_null()) {
    chrome_default_picker_destroyed_ = false;
    NotifyScreensharePickerClosed();
    std::move(callback).Run(std::nullopt);
    return;
  }
  std::optional<RegionCaptureSource> region_source;
  if (is_region_capture) {
    region_source = RegionCaptureSource::ForDisplay(source.id);
  }
  if (chrome_default_picker_destroyed_) {
    chrome_default_picker_destroyed_ = false;
    CaptureAndUploadScreenshot(source, std::move(callback), region_source);
  } else {
    pending_screenshare_source_ = source;
    pending_screenshare_callback_ = std::move(callback);
    pending_region_capture_source_ = region_source;
  }
}

void ContextualSearchboxScreenshareController::
    OnChromeDefaultPickerDestroyed() {
  if (pending_screenshare_callback_) {
    chrome_default_picker_destroyed_ = false;
    content::DesktopMediaID source = pending_screenshare_source_.value();
    pending_screenshare_source_.reset();
    auto callback = std::move(pending_screenshare_callback_);
    std::optional<RegionCaptureSource> region_source =
        std::move(pending_region_capture_source_);
    pending_region_capture_source_.reset();
    CaptureAndUploadScreenshot(source, std::move(callback), region_source);
  } else {
    chrome_default_picker_destroyed_ = true;
  }
}

void ContextualSearchboxScreenshareController::CaptureAndUploadScreenshot(
    content::DesktopMediaID source,
    StartScreenshareCallback callback,
    std::optional<RegionCaptureSource> region_capture_source) {
  is_capturing_ = true;

#if BUILDFLAG(IS_WIN)
  // Delay full-screen capture after the Chrome media picker dialog closes so
  // DWM can finish its window-close animation and unmap the dialog. Direct
  // region capture (`region_capture_source` present on Windows) does not open
  // the media picker dialog, and window capture targets a specific HWND.
  const bool needs_picker_close_delay =
      source.type != content::DesktopMediaID::TYPE_WINDOW &&
      !region_capture_source.has_value();
  base::TimeDelta delay = screen_capture_delay_for_testing_.value_or(
      needs_picker_close_delay ? kDefaultScreenCaptureDelay
                               : base::TimeDelta());
  if (!delay.is_zero()) {
    content::GetUIThreadTaskRunner({})->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&ContextualSearchboxScreenshareController::
                           CaptureAndUploadScreenshotInternal,
                       weak_ptr_factory_.GetWeakPtr(), source,
                       std::move(callback), std::move(region_capture_source)),
        delay);
    return;
  }
#endif

  CaptureAndUploadScreenshotInternal(source, std::move(callback),
                                     std::move(region_capture_source));
}

void ContextualSearchboxScreenshareController::
    CaptureAndUploadScreenshotInternal(
        content::DesktopMediaID source,
        StartScreenshareCallback callback,
        std::optional<RegionCaptureSource> region_capture_source) {
  auto safe_callback = mojo::WrapCallbackWithDefaultInvokeIfNotRun(
      std::move(callback), std::nullopt);
  active_screenshot_request_ = content::desktop_capture::CaptureScreenshot(
      source,
      base::BindOnce(
          &ContextualSearchboxScreenshareController::OnScreenshotCaptured,
          weak_ptr_factory_.GetWeakPtr(), std::move(safe_callback),
          std::move(region_capture_source)));
  if (!active_screenshot_request_) {
    NotifyScreensharePickerClosed();
    is_capturing_ = false;
  }
}

void ContextualSearchboxScreenshareController::
    CaptureAndUploadScreenshotFromCachedSession(
        content::desktop_capture::RetainedNativeScreenCaptureSession& session,
        int64_t display_id,
        StartScreenshareCallback callback,
        std::optional<RegionCaptureSource> region_capture_source) {
  is_capturing_ = true;
  auto safe_callback = mojo::WrapCallbackWithDefaultInvokeIfNotRun(
      std::move(callback), std::nullopt);
  active_screenshot_request_ = session.CaptureScreenshot(base::BindOnce(
      &ContextualSearchboxScreenshareController::
          OnCachedSessionScreenshotCaptured,
      weak_ptr_factory_.GetWeakPtr(), display_id, std::move(safe_callback),
      std::move(region_capture_source)));
  if (!active_screenshot_request_) {
    // A session that cannot start a capture is of no further use.
    EvictCachedScreenSession(display_id);
    NotifyScreensharePickerClosed();
    is_capturing_ = false;
  }
}

void ContextualSearchboxScreenshareController::
    OnCachedSessionScreenshotCaptured(
        int64_t display_id,
        StartScreenshareCallback callback,
        std::optional<RegionCaptureSource> region_capture_source,
        const SkBitmap& bitmap) {
  if (bitmap.empty()) {
    // An empty bitmap means that the session can no longer be captured.
    EvictCachedScreenSession(display_id);
  }
  OnScreenshotCaptured(std::move(callback), std::move(region_capture_source),
                       bitmap);
}

void ContextualSearchboxScreenshareController::OnScreenshotCaptured(
    StartScreenshareCallback callback,
    std::optional<RegionCaptureSource> region_capture_source,
    const SkBitmap& bitmap) {
  active_screenshot_request_.reset();
  if (!region_capture_source) {
    NotifyScreensharePickerClosed();
  }
  // Window capturers return a 1x1 frame for minimized or off-desktop windows.
  static constexpr int kMinScreenshotDimension = 2;
  if (bitmap.drawsNothing() || bitmap.width() < kMinScreenshotDimension ||
      bitmap.height() < kMinScreenshotDimension) {
    if (region_capture_source) {
      NotifyScreensharePickerClosed();
    }
    is_capturing_ = false;
    std::move(callback).Run(std::nullopt);
    return;
  }

  if (region_capture_source) {
    if (delegate_) {
      is_region_overlay_open_ = true;
      delegate_->ShowRegionSelectOverlay(
          bitmap, *region_capture_source,
          base::BindOnce(
              &ContextualSearchboxScreenshareController::OnRegionSelected,
              weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
    } else {
      NotifyScreensharePickerClosed();
      is_capturing_ = false;
      std::move(callback).Run(std::nullopt);
    }
    return;
  }

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&ProcessScreenshotInBackground, bitmap),
      base::BindOnce(
          &ContextualSearchboxScreenshareController::OnScreenshotProcessed,
          weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void ContextualSearchboxScreenshareController::OnDisplaysRegionSelectCompleted(
    StartScreenshareCallback callback,
    const Delegate::RegionSelectDisplaysResult& result) {
  using Outcome = Delegate::RegionSelectDisplaysResult::Outcome;
  switch (result.outcome) {
    case Outcome::kSelected:
      OnRegionSelected(std::move(callback), result.bitmap);
      return;
    case Outcome::kCancelled:
      OnRegionSelected(std::move(callback), SkBitmap());
      return;
    case Outcome::kShareDisplayRequested:
      // The user clicked the share-screen bubble on an uncached display,
      // closing the per-display overlay. Reopen the native picker within the
      // same request while keeping the host popup hidden
      // (`is_picker_open_notified_` stays true).
      is_region_overlay_open_ = false;
      is_capturing_ = false;
      OpenNativePicker(/*prefer_entire_screen=*/true,
                       /*is_region_capture=*/true, std::move(callback));
      return;
  }
}

void ContextualSearchboxScreenshareController::OnRegionSelected(
    StartScreenshareCallback callback,
    const SkBitmap& region_bitmap) {
  is_region_overlay_open_ = false;
  NotifyScreensharePickerClosed();
  if (region_bitmap.empty()) {
    is_capturing_ = false;
    std::move(callback).Run(std::nullopt);
    return;
  }

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&ProcessScreenshotInBackground, region_bitmap),
      base::BindOnce(
          &ContextualSearchboxScreenshareController::OnScreenshotProcessed,
          weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void ContextualSearchboxScreenshareController::OnScreenshotProcessed(
    StartScreenshareCallback callback,
    ProcessedScreenshot result) {
  is_capturing_ = false;
  if (result.png_bytes.empty()) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  auto file_info_mojom = searchbox::mojom::SelectedFileInfo::New();
  file_info_mojom->file_name = kScreenshotFileName;
  file_info_mojom->mime_type = kScreenshotMimeType;
  file_info_mojom->is_deletable = true;
  file_info_mojom->selection_time = base::Time::Now();
  file_info_mojom->image_data_url = result.thumbnail_data_url;

  mojo_base::BigBuffer file_bytes(std::move(result.png_bytes));
  if (host_) {
    host_->UploadScreenshot(
        kScreenshotFileName, kScreenshotMimeType, std::move(file_bytes),
        /*image_encoding_options=*/CreateImageEncodingOptions(),
        base::BindOnce(
            [](StartScreenshareCallback callback,
               base::WeakPtr<ContextualSearchboxScreenshareController>
                   controller,
               searchbox::mojom::SelectedFileInfoPtr file_info_mojom,
               base::expected<base::UnguessableToken,
                              contextual_search::ContextUploadErrorType>
                   result) {
              std::optional<base::UnguessableToken> token = std::nullopt;
              if (result.has_value() && controller && controller->host_) {
                token = result.value();
                controller->host_->AddFileContextToPage(
                    result.value(), std::move(file_info_mojom));
              }
              std::move(callback).Run(token);
            },
            std::move(callback), weak_ptr_factory_.GetWeakPtr(),
            std::move(file_info_mojom)));
  } else {
    std::move(callback).Run(std::nullopt);
  }
}

void ContextualSearchboxScreenshareController::NotifyScreensharePickerOpened() {
  if (is_picker_open_notified_) {
    return;
  }
  is_picker_open_notified_ = true;
  if (delegate_) {
    delegate_->OnScreensharePickerOpened();
  }
}

void ContextualSearchboxScreenshareController::NotifyScreensharePickerClosed() {
  if (!is_picker_open_notified_) {
    return;
  }
  is_picker_open_notified_ = false;
  if (delegate_) {
    delegate_->OnScreensharePickerClosed();
  }
}


CachedScreenSessionStore*
ContextualSearchboxScreenshareController::GetCachedScreenSessionStore() {
  return web_contents_
             ? CachedScreenSessionStore::FromWebContents(web_contents_)
             : nullptr;
}

content::desktop_capture::RetainedNativeScreenCaptureSession*
ContextualSearchboxScreenshareController::TryRetainScreenSession(
    int64_t display_id,
    const content::DesktopMediaID& media_id) {
  // Retain the session of a picked screen, which keeps the screen available
  // for later screenshots. Window sessions are not retained.
  if (media_id.type != content::DesktopMediaID::TYPE_SCREEN ||
      display_id == webrtc::kInvalidDisplayId) {
    return nullptr;
  }
  CachedScreenSessionStore* store = GetCachedScreenSessionStore();
  return store ? store->Retain(display_id, media_id) : nullptr;
}

void ContextualSearchboxScreenshareController::EvictCachedScreenSession(
    int64_t display_id) {
  if (CachedScreenSessionStore* store = GetCachedScreenSessionStore()) {
    store->Evict(display_id);
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)
