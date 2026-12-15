// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/task_manager/chrome_task_favicon_watcher.h"

#include "chrome/browser/favicon/favicon_utils.h"
#include "components/favicon/content/content_favicon_driver.h"
#include "content/public/browser/favicon_status.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "ui/gfx/image/image.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/android/tab_favicon.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace task_manager {

ChromeTaskFaviconWatcher::ChromeTaskFaviconWatcher(
    content::WebContents& web_contents,
    base::RepeatingClosure on_changed)
    : web_contents_(web_contents), on_changed_(std::move(on_changed)) {
  favicon::CreateContentFaviconDriverForWebContents(&web_contents);
  favicon_driver_observation_.Observe(
      favicon::ContentFaviconDriver::FromWebContents(&web_contents));
}

ChromeTaskFaviconWatcher::~ChromeTaskFaviconWatcher() = default;

TaskFaviconWatcher::Favicon ChromeTaskFaviconWatcher::GetFavicon() {
  content::NavigationEntry* entry =
      web_contents_->GetController().GetLastCommittedEntry();
  return {.image = GetImage(entry),
          .themify = entry && (!entry->GetFavicon().valid ||
                               favicon::ShouldThemifyFaviconForEntry(entry))};
}

void ChromeTaskFaviconWatcher::OnFaviconUpdated(
    favicon::FaviconDriver* favicon_driver,
    NotificationIconType notification_icon_type,
    const GURL& icon_url,
    bool icon_url_changed,
    const gfx::Image& image) {
#if BUILDFLAG(IS_ANDROID)
  // Without the 16 DIP favicon (see FaviconDriverImpl), show the largest one
  // for the entry it was fetched for.
  if (notification_icon_type == NON_TOUCH_LARGEST ||
      notification_icon_type == TOUCH_LARGEST) {
    content::NavigationEntry* entry =
        web_contents_->GetController().GetLastCommittedEntry();
    if (!entry) {
      return;
    }
    const gfx::ImageSkia* image_skia = image.ToImageSkia();
    largest_favicon_ = {entry->GetUniqueID(),
                        image_skia ? *image_skia : gfx::ImageSkia()};
    on_changed_.Run();
    return;
  }
#endif  // BUILDFLAG(IS_ANDROID)
  if (notification_icon_type == NON_TOUCH_16_DIP) {
    on_changed_.Run();
  }
}

gfx::ImageSkia ChromeTaskFaviconWatcher::GetImage(
    content::NavigationEntry* entry) {
#if BUILDFLAG(IS_ANDROID)
  if (largest_favicon_ && entry &&
      largest_favicon_->first == entry->GetUniqueID()) {
    return largest_favicon_->second;
  }
  TabAndroid* tab_android = TabAndroid::FromWebContents(&*web_contents_);
  if (!tab_android) {
    return gfx::ImageSkia();
  }
  const SkBitmap bitmap = TabFavicon::GetBitmapForTab(tab_android);
  return bitmap.empty() ? gfx::ImageSkia()
                        : gfx::ImageSkia::CreateFrom1xBitmap(bitmap);
#else
  const gfx::Image image =
      favicon_driver_observation_.GetSource()->GetFavicon();
  return image.IsEmpty() ? gfx::ImageSkia() : *image.ToImageSkia();
#endif  // BUILDFLAG(IS_ANDROID)
}

}  // namespace task_manager
