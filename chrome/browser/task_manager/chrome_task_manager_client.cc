// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/task_manager/chrome_task_manager_client.h"

#include <optional>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/task_manager/chrome_task_favicon_watcher.h"
#include "chrome/browser/task_manager/providers/chrome_worker_task_provider.h"
#include "chrome/browser/ui/url_identity.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/theme_resources.h"
#include "components/task_manager/providers/browser_process_task_provider.h"
#include "components/task_manager/providers/child_process_task_provider.h"
#include "components/task_manager/providers/fallback_task_provider.h"
#include "components/task_manager/providers/render_process_host_task_provider.h"
#include "components/task_manager/providers/spare_render_process_host_task_provider.h"
#include "components/task_manager/providers/web_contents/web_contents_task_provider.h"
#include "components/task_manager/task_provider.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/gfx/image/image_skia.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/task_manager/providers/arc/arc_process_task_provider.h"
#include "chrome/browser/task_manager/providers/vm/vm_process_task_provider.h"
#include "chromeos/ash/experiences/arc/arc_util.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_WIN)
#include "chrome/common/chrome_constants.h"
#endif  // BUILDFLAG(IS_WIN)

namespace task_manager {

namespace {

constexpr UrlIdentity::TypeSet kUrlIdentityAllowedTypes = {
    UrlIdentity::Type::kDefault, UrlIdentity::Type::kFile,
    UrlIdentity::Type::kIsolatedWebApp, UrlIdentity::Type::kChromeExtension};
constexpr UrlIdentity::FormatOptions kUrlIdentityOptions = {
    .default_options = {UrlIdentity::DefaultFormatOptions::kRawSpec}};

// Returns the image with `resource_id`, or an empty image. The returned copy
// shares the image's refcounted storage, so it does not depend on the
// ResourceBundle outliving it.
gfx::ImageSkia GetResourceIcon(int resource_id) {
  if (!ui::ResourceBundle::HasSharedInstance()) {
    return gfx::ImageSkia();
  }
  gfx::ImageSkia* image =
      ui::ResourceBundle::GetSharedInstance().GetImageSkiaNamed(resource_id);
  if (!image) {
    return gfx::ImageSkia();
  }
  image->MakeThreadSafe();
  return *image;
}

std::optional<std::u16string> GetEmbedderRenderProcessTitle(
    content::RenderProcessHost& host) {
  if (glic::IsProcessHostForGlic(&host)) {
    return l10n_util::GetStringUTF16(IDS_TASK_MANAGER_GLIC_RENDERER_PREFIX);
  }
  return std::nullopt;
}

}  // namespace

ChromeTaskManagerClient::ChromeTaskManagerClient() = default;
ChromeTaskManagerClient::~ChromeTaskManagerClient() = default;

std::vector<std::unique_ptr<TaskProvider>>
ChromeTaskManagerClient::CreateTaskProviders() {
  std::vector<std::unique_ptr<TaskProvider>> task_providers;
  task_providers.push_back(std::make_unique<BrowserProcessTaskProvider>(
      GetResourceIcon(IDR_PRODUCT_LOGO_16)));
  task_providers.push_back(std::make_unique<ChildProcessTaskProvider>());

  // Put all task providers for various types of RenderProcessHosts in this
  // section. All of them should be added as primary subproviders for the
  // FallbackTaskProvider, so that a fallback task can be shown for a renderer
  // process if no other provider is shown for it.
  std::vector<std::unique_ptr<TaskProvider>> primary_subproviders;

  primary_subproviders.push_back(
      std::make_unique<SpareRenderProcessHostTaskProvider>());
  primary_subproviders.push_back(std::make_unique<ChromeWorkerTaskProvider>());

  primary_subproviders.push_back(std::make_unique<WebContentsTaskProvider>());

  task_providers.push_back(std::make_unique<FallbackTaskProvider>(
      std::move(primary_subproviders),
      std::make_unique<RenderProcessHostTaskProvider>(
          base::BindRepeating(&GetEmbedderRenderProcessTitle))));

#if BUILDFLAG(IS_CHROMEOS)
  if (arc::IsArcAvailable()) {
    task_providers.push_back(std::make_unique<ArcProcessTaskProvider>());
  }
  task_providers.push_back(std::make_unique<VmProcessTaskProvider>());
#endif  // BUILDFLAG(IS_CHROMEOS)

  return task_providers;
}

std::u16string ChromeTaskManagerClient::GetProfileName(
    content::BrowserContext& browser_context) {
  Profile* profile = Profile::FromBrowserContext(&browser_context);
  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(
              profile->GetOriginalProfile()->GetPath());
  return entry ? entry->GetName() : std::u16string();
}

std::u16string ChromeTaskManagerClient::GetSiteDisplayName(
    content::BrowserContext& browser_context,
    const GURL& site_url) {
  // By default this is the site, like "http://example.com/". For extensions
  // and Isolated Web Apps it is the extension/app name.
  return UrlIdentity::CreateFromUrl(
             Profile::FromBrowserContext(&browser_context), site_url,
             kUrlIdentityAllowedTypes, kUrlIdentityOptions)
      .name;
}

std::unique_ptr<TaskFaviconWatcher> ChromeTaskManagerClient::WatchFavicon(
    content::WebContents& web_contents,
    base::RepeatingClosure on_changed) {
  return std::make_unique<ChromeTaskFaviconWatcher>(web_contents,
                                                    std::move(on_changed));
}

#if BUILDFLAG(IS_WIN)
base::FilePath ChromeTaskManagerClient::GetBrowserProcessExecutableName()
    const {
  return base::FilePath(chrome::kBrowserProcessExecutableName);
}
#endif  // BUILDFLAG(IS_WIN)

}  // namespace task_manager
