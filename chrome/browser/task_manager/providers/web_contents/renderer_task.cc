// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/task_manager/providers/web_contents/renderer_task.h"

#include <string>
#include <utility>

#include "base/byte_size.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/rtl.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/favicon/favicon_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/strings/grit/components_strings.h"
#include "components/task_manager/process_resource_usage.h"
#include "components/task_manager/task_manager_observer.h"
#include "content/public/browser/favicon_status.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/result_codes.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/android/tab_favicon.h"
#include "ui/gfx/image/image_skia.h"
#endif

namespace task_manager {

namespace {

// Creates the Mojo service wrapper that will be used to sample the V8 memory
// usage and the the WebCache resource stats of the render process hosted by
// |render_process_host|.
ProcessResourceUsage* CreateRendererResourcesSampler(
    content::RenderProcessHost* render_process_host) {
  mojo::PendingRemote<content::mojom::ResourceUsageReporter> service;
  render_process_host->BindReceiver(service.InitWithNewPipeAndPassReceiver());
  return new ProcessResourceUsage(std::move(service));
}

// Gets the profile name associated with the browser context of the given
// |render_process_host| from the profile info cache.
std::u16string GetRendererProfileName(
    content::RenderProcessHost* render_process_host) {
  Profile* profile =
      Profile::FromBrowserContext(render_process_host->GetBrowserContext());
  CHECK(profile, base::NotFatalUntil::M162);
  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(
              profile->GetOriginalProfile()->GetPath());
  return entry ? entry->GetName() : std::u16string();
}

bool IsRendererResourceSamplingDisabled(int64_t flags) {
  return (flags & (REFRESH_TYPE_V8_MEMORY | REFRESH_TYPE_WEBCACHE_STATS |
                   REFRESH_TYPE_CPPGC_MEMORY)) == 0;
}

}  // namespace

RendererTask::RendererTask(const std::u16string& title,
                           const gfx::ImageSkia* icon,
                           content::WebContents* web_contents)
    : RendererTask(title,
                   icon,
                   web_contents,
                   web_contents->GetPrimaryMainFrame()->GetProcess()) {}

RendererTask::RendererTask(const std::u16string& title,
                           const gfx::ImageSkia* icon,
                           content::RenderFrameHost* subframe)
    : RendererTask(title,
                   icon,
                   content::WebContents::FromRenderFrameHost(subframe),
                   subframe->GetProcess()) {}

RendererTask::RendererTask(const std::u16string& title,
                           const gfx::ImageSkia* icon,
                           content::WebContents* web_contents,
                           content::RenderProcessHost* render_process_host)
    : Task(title, icon, render_process_host->GetProcess().Handle()),
      web_contents_(web_contents),
      render_process_host_(render_process_host),
      renderer_resources_sampler_(
          CreateRendererResourcesSampler(render_process_host_)),
      render_process_id_(render_process_host_->GetID()),
      profile_name_(GetRendererProfileName(render_process_host_)) {
  OnNetworkBytesRead(base::ByteSize(0));

  // Tag the web_contents with a |ContentFaviconDriver| (if needed) so that
  // we can use it to observe favicons changes.
  favicon::CreateContentFaviconDriverForWebContents(web_contents);
  favicon::ContentFaviconDriver::FromWebContents(web_contents)->AddObserver(
      this);
}

RendererTask::~RendererTask() {
  favicon::ContentFaviconDriver::FromWebContents(web_contents())->
      RemoveObserver(this);
}

void RendererTask::Activate() {
  if (!web_contents_->GetDelegate())
    return;

  web_contents_->GetDelegate()->ActivateContents(web_contents_);
}

bool RendererTask::IsKillable() {
  return Task::IsKillable();
}

bool RendererTask::Kill() {
  if (!IsKillable()) {
    return false;
  }

#if BUILDFLAG(IS_ANDROID)
  // On Android, the renderer process is an isolated service. Sending SIGKILL
  // (via base::Process::Terminate) fails due to permission restrictions.
  // Shutdown() triggers unbinding the service, which is the correct way
  // to kill a process on Android.
  return render_process_host_->Shutdown(content::RESULT_CODE_KILLED);
#else
  return Task::Kill();
#endif
}

void RendererTask::Refresh(const base::TimeDelta& update_interval,
                           int64_t refresh_flags) {
  Task::Refresh(update_interval, refresh_flags);

  if (IsRendererResourceSamplingDisabled(refresh_flags))
    return;

  // The renderer resources refresh is performed asynchronously, we will invoke
  // it and record the current values (which might be invalid at the moment. We
  // can safely ignore that and count on future refresh cycles potentially
  // having valid values).
  renderer_resources_sampler_->Refresh(base::DoNothing());

  v8_memory_allocated_ =
      base::ByteSize(renderer_resources_sampler_->GetV8MemoryAllocated());
  v8_memory_used_ =
      base::ByteSize(renderer_resources_sampler_->GetV8MemoryUsed());
  cppgc_memory_allocated_ =
      base::ByteSize(renderer_resources_sampler_->GetCppGCMemoryAllocated());
  cppgc_memory_used_ =
      base::ByteSize(renderer_resources_sampler_->GetCppGCMemoryUsed());
  webcache_stats_ = renderer_resources_sampler_->GetBlinkMemoryCacheStats();
}

Task::Type RendererTask::GetType() const {
  return Task::RENDERER;
}

content::ChildProcessId RendererTask::GetChildProcessUniqueID() const {
  return render_process_id_;
}

void RendererTask::GetTerminationStatus(base::TerminationStatus* out_status,
                                        int* out_error_code) const {
  CHECK(out_status, base::NotFatalUntil::M162);
  CHECK(out_error_code, base::NotFatalUntil::M162);

  *out_status = termination_status_;
  *out_error_code = termination_error_code_;
}

std::u16string RendererTask::GetProfileName() const {
  return profile_name_;
}

SessionID RendererTask::GetTabId() const {
  return sessions::SessionTabHelper::IdForTab(web_contents_);
}

std::optional<base::ByteSize> RendererTask::GetV8MemoryAllocated() const {
  return v8_memory_allocated_;
}

std::optional<base::ByteSize> RendererTask::GetV8MemoryUsed() const {
  return v8_memory_used_;
}

std::optional<base::ByteSize> RendererTask::GetCppGCMemoryAllocated() const {
  return cppgc_memory_allocated_;
}

std::optional<base::ByteSize> RendererTask::GetCppGCMemoryUsed() const {
  return cppgc_memory_used_;
}

bool RendererTask::ReportsWebCacheStats() const {
  return true;
}

blink::WebCacheResourceTypeStats RendererTask::GetWebCacheStats() const {
  return webcache_stats_;
}

void RendererTask::OnFaviconUpdated(favicon::FaviconDriver* favicon_driver,
                                    NotificationIconType notification_icon_type,
                                    const GURL& icon_url,
                                    bool icon_url_changed,
                                    const gfx::Image& image) {
  if (notification_icon_type == NON_TOUCH_16_DIP) {
    UpdateFavicon();
    return;
  }

#if BUILDFLAG(IS_ANDROID)
  if (notification_icon_type == NON_TOUCH_LARGEST ||
      notification_icon_type == TOUCH_LARGEST) {
    const gfx::ImageSkia* icon = image.ToImageSkia();
    set_icon(icon ? *icon : gfx::ImageSkia(),
             ShouldThemifyFaviconOfEntry(
                 web_contents()->GetController().GetLastCommittedEntry()));
  }
#endif
}

base::WeakPtr<RendererTask> RendererTask::AsWeakPtr() {
  return weak_ptr_factor_.GetWeakPtr();
}

// static
std::u16string RendererTask::GetTitleFromWebContents(
    content::WebContents* web_contents) {
  CHECK(web_contents, base::NotFatalUntil::M162);
  std::u16string title = web_contents->GetTitle();
  if (title.empty()) {
    GURL url = web_contents->GetLastCommittedURL();
    title = base::UTF8ToUTF16(url.spec());
    // Force URL to be LTR.
    title = base::i18n::GetDisplayStringInLTRDirectionality(title);
  } else {
    // Since the title could later be concatenated with
    // IDS_TASK_MANAGER_TAB_PREFIX (for example), we need to explicitly set the
    // title to be LTR format if there is no strong RTL character in it.
    // Otherwise, if IDS_TASK_MANAGER_TAB_PREFIX is an RTL word, the
    // concatenated result might be wrong. For example, http://mail.yahoo.com,
    // whose title is "Yahoo! Mail: The best web-based Email!", without setting
    // it explicitly as LTR format, the concatenated result will be "!Yahoo!
    // Mail: The best web-based Email :BAT", in which the capital letters "BAT"
    // stands for the Hebrew word for "tab".
    base::i18n::AdjustStringForLocaleDirection(&title);
  }
  return title;
}

// static
std::unique_ptr<gfx::ImageSkia> RendererTask::GetFaviconFromWebContents(
    content::WebContents* web_contents) {
  CHECK(web_contents, base::NotFatalUntil::M162);

#if BUILDFLAG(IS_ANDROID)
  TabAndroid* tab_android = TabAndroid::FromWebContents(web_contents);
  if (!tab_android) {
    return nullptr;
  }
  const SkBitmap bitmap = TabFavicon::GetBitmapForTab(tab_android);
  if (bitmap.empty()) {
    return nullptr;
  }
  return std::make_unique<gfx::ImageSkia>(
      gfx::ImageSkia::CreateFrom1xBitmap(bitmap));
#else
  // Tag the web_contents with a |ContentFaviconDriver| (if needed) so that
  // we can use it to retrieve the favicon if there is one.
  favicon::CreateContentFaviconDriverForWebContents(web_contents);
  gfx::Image image =
      favicon::ContentFaviconDriver::FromWebContents(web_contents)->
          GetFavicon();
  if (image.IsEmpty())
    return nullptr;

  return std::make_unique<gfx::ImageSkia>(*image.ToImageSkia());
#endif
}

// static
bool RendererTask::ShouldThemifyFaviconOfEntry(
    content::NavigationEntry* entry) {
  return entry && (!entry->GetFavicon().valid ||
                   favicon::ShouldThemifyFaviconForEntry(entry));
}

// static
const std::u16string RendererTask::PrefixRendererTitle(
    const std::u16string& title,
    bool is_app,
    bool is_extension,
    bool is_incognito,
    bool is_background) {
  int message_id = IDS_TASK_MANAGER_TAB_PREFIX;

  if (is_incognito && !is_app && !is_extension) {
    message_id = IDS_TASK_MANAGER_TAB_INCOGNITO_PREFIX;
  } else if (is_app) {
    if (is_background)
      message_id = IDS_TASK_MANAGER_BACKGROUND_PREFIX;
    else if (is_incognito)
      message_id = IDS_TASK_MANAGER_APP_INCOGNITO_PREFIX;
    else
      message_id = IDS_TASK_MANAGER_APP_PREFIX;
  } else if (is_extension) {
    if (is_incognito)
      message_id = IDS_TASK_MANAGER_EXTENSION_INCOGNITO_PREFIX;
    else
      message_id = IDS_TASK_MANAGER_EXTENSION_PREFIX;
  }

  return l10n_util::GetStringFUTF16(message_id, title);
}

void RendererTask::DefaultUpdateFaviconImpl() {
  std::unique_ptr<gfx::ImageSkia> icon =
      GetFaviconFromWebContents(web_contents());
  set_icon(icon ? *icon : gfx::ImageSkia(),
           ShouldThemifyFaviconOfEntry(
               web_contents()->GetController().GetLastCommittedEntry()));
}

}  // namespace task_manager
