// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/memory_details.h"

#include <algorithm>
#include <ranges>
#include <set>
#include <string_view>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/file_version_info.h"
#include "base/functional/bind.h"
#include "base/process/process.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/browser_child_process_host_iterator.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/child_process_data.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_iterator.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/bindings_policy.h"
#include "content/public/common/child_process_id.h"
#include "content/public/common/content_constants.h"
#include "content/public/common/process_type.h"
#include "content/public/common/zygote/zygote_buildflags.h"
#include "extensions/buildflags/buildflags.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "services/resource_coordinator/public/cpp/memory_instrumentation/global_memory_dump.h"
#include "services/resource_coordinator/public/cpp/memory_instrumentation/memory_instrumentation.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(USE_ZYGOTE)
#include "content/public/browser/zygote_host/zygote_host_linux.h"
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/extensions/chrome_content_browser_client_extensions_part.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/process_manager.h"
#include "extensions/browser/process_map.h"
#include "extensions/browser/view_type_utils.h"
#include "extensions/common/extension.h"
#include "extensions/common/mojom/view_type.mojom.h"
#endif

using base::StringPrintf;
using content::BrowserChildProcessHostIterator;
using content::BrowserThread;
using content::NavigationEntry;
using content::RenderWidgetHost;
using content::WebContents;
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
using extensions::Extension;
#endif

namespace {

// Returns how ToLogString() identifies a page at `url` with TabInfo::kDomains:
// its registrable domain (e.g. "google.com"), else its host (e.g. for IP
// addresses or chrome:// URLs), else its scheme (e.g. "about:"). Private
// registries are excluded, so "user.github.io" is logged as "github.io".
std::string GetDomainForLog(const GURL& url) {
  if (!url.is_valid()) {
    return "(unknown)";
  }
  // Use the origin, so that e.g. "blob:https://mail.google.com/<uuid>" is
  // attributed to "google.com".
  const url::Origin origin = url::Origin::Create(url);
  std::string domain = net::registry_controlled_domains::GetDomainAndRegistry(
      origin, net::registry_controlled_domains::EXCLUDE_PRIVATE_REGISTRIES);
  if (!domain.empty()) {
    return domain;
  }
  if (!origin.host().empty()) {
    return origin.host();
  }
  return base::StrCat({url.scheme(), ":"});
}

// Lists the pages of a renderer process for TabInfo::kDomains: by domain, or by
// extension name for extension pages. An entry shared by several pages is
// listed once, with a count, e.g. "google.com x3".
std::string JoinPagesForLog(const ProcessMemoryInformation& process) {
  base::flat_map<std::string_view, int> counts;
  for (const std::string& domain : process.domains) {
    ++counts[domain];
  }
  for (const std::string& name : process.extension_names) {
    ++counts[name];
  }
  std::vector<std::string> entries;
  entries.reserve(counts.size());
  for (const auto& [entry, count] : counts) {
    entries.push_back(
        count == 1 ? std::string(entry)
                   : base::StrCat({entry, " x", base::NumberToString(count)}));
  }
  return base::JoinString(entries, "|");
}

void UpdateProcessTypeAndTitles(
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
    const extensions::ExtensionSet* extension_set,
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)
    ProcessMemoryInformation& process,
    content::RenderFrameHost* rfh) {
  // We check the title, domain and renderer type only of the primary main
  // RenderFrameHost, not subframes or non-primary main RenderFrameHosts. It is
  // OK because they are only used for diagnostics, e.g. in chrome://system,
  // feedback reports and the error log when the tab is oom-killed.
  if (!rfh->IsInPrimaryMainFrame())
    return;

  WebContents* contents = WebContents::FromRenderFrameHost(rfh);
  CHECK(contents, base::NotFatalUntil::M162);

  // The rest of this block will happen only once per WebContents.
  GURL page_url = contents->GetLastCommittedURL();
  bool is_webui =
      rfh->GetEnabledBindings().Has(content::BindingsPolicyValue::kWebUi);

  if (is_webui) {
    process.renderer_type = ProcessMemoryInformation::RENDERER_CHROME;
  }

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (!is_webui && extension_set) {
    const Extension* extension = extension_set->GetByID(page_url.GetHost());
    if (extension) {
      process.titles.push_back(base::UTF8ToUTF16(extension->name()));
      process.extension_names.push_back(extension->name());
      process.renderer_type = ProcessMemoryInformation::RENDERER_EXTENSION;
      return;
    }
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

  process.domains.push_back(GetDomainForLog(page_url));

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  extensions::mojom::ViewType type = extensions::GetViewType(contents);
  if (type == extensions::mojom::ViewType::kBackgroundContents) {
    process.titles.push_back(base::UTF8ToUTF16(page_url.spec()));
    process.renderer_type = ProcessMemoryInformation::RENDERER_BACKGROUND_APP;
    return;
  }
#endif

  std::u16string title = contents->GetTitle();
  if (!title.length())
    title = l10n_util::GetStringUTF16(IDS_DEFAULT_TAB_TITLE);
  process.titles.push_back(title);
}

}  // namespace

// static
std::string ProcessMemoryInformation::GetRendererTypeNameInEnglish(
    RendererProcessType type) {
  switch (type) {
    case RENDERER_NORMAL:
      return "Tab";
    case RENDERER_CHROME:
      return "Tab (Chrome)";
    case RENDERER_EXTENSION:
      return "Extension";
    case RENDERER_DEVTOOLS:
      return "Devtools";
    case RENDERER_INTERSTITIAL:
      return "Interstitial";
    case RENDERER_BACKGROUND_APP:
      return "Background App";
    case RENDERER_UNKNOWN:
    default:
      NOTREACHED() << "Unknown renderer process type!";
  }
}

// static
std::string ProcessMemoryInformation::GetFullTypeNameInEnglish(
    int process_type,
    RendererProcessType rtype) {
  if (process_type == content::PROCESS_TYPE_RENDERER)
    return GetRendererTypeNameInEnglish(rtype);
  return content::GetProcessTypeNameInEnglish(process_type);
}

ProcessMemoryInformation::ProcessMemoryInformation()
    : pid(0),
      num_processes(0),
      process_type(content::PROCESS_TYPE_UNKNOWN),
      num_open_fds(-1),
      open_fds_soft_limit(-1),
      renderer_type(RENDERER_UNKNOWN),
      private_memory_footprint_kb(0) {}

ProcessMemoryInformation::ProcessMemoryInformation(
    const ProcessMemoryInformation& other) = default;

ProcessMemoryInformation::~ProcessMemoryInformation() = default;

bool ProcessMemoryInformation::operator<(
    const ProcessMemoryInformation& rhs) const {
  return private_memory_footprint_kb < rhs.private_memory_footprint_kb;
}

ProcessData::ProcessData() = default;

ProcessData::ProcessData(const ProcessData& rhs)
    : name(rhs.name),
      process_name(rhs.process_name),
      processes(rhs.processes) {
}

ProcessData::~ProcessData() = default;

ProcessData& ProcessData::operator=(const ProcessData& rhs) {
  name = rhs.name;
  process_name = rhs.process_name;
  processes = rhs.processes;
  return *this;
}

// This operation can take 30-100ms to complete.  We never want to have
// one task run for that long on the UI or IO threads.  So, we run the
// expensive parts of this operation over on the blocking pool.
void MemoryDetails::StartFetch() {
  // This might get called from the UI or FILE threads, but should not be
  // getting called from the IO thread.
  CHECK(!BrowserThread::CurrentlyOn(BrowserThread::IO),
        base::NotFatalUntil::M162);

  std::vector<ProcessMemoryInformation> child_info;

  // Collect the list of child processes. A 0 |handle| means that
  // the process is being launched, so we skip it.
  for (BrowserChildProcessHostIterator iter; !iter.Done(); ++iter) {
    ProcessMemoryInformation info;
    const base::Process& process = iter.GetProcess();
    if (!process.IsValid()) {
      continue;
    }
    info.pid = process.Pid();
    if (!info.pid) {
      continue;
    }

    info.process_type = iter.GetData().process_type;
    info.renderer_type = ProcessMemoryInformation::RENDERER_UNKNOWN;
    info.titles.push_back(iter.GetData().name);
    child_info.push_back(info);
  }

  // Now go do expensive memory lookups in a thread pool.
  base::ThreadPool::PostTask(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
       base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
      base::BindOnce(&MemoryDetails::CollectProcessData, this, child_info));
}

MemoryDetails::~MemoryDetails() = default;

std::string MemoryDetails::ToLogString(TabInfo tab_info) {
  std::string log;
  log.reserve(4096);
  ProcessMemoryInformationList processes = ChromeBrowser()->processes;
  // Sort by memory consumption, low to high.
  std::sort(processes.begin(), processes.end());
  // Print from high to low.
  for (const ProcessMemoryInformation& process_info :
       std::views::reverse(processes)) {
    log += ProcessMemoryInformation::GetFullTypeNameInEnglish(
        process_info.process_type, process_info.renderer_type);
    // The title of a renderer may contain PII.
    // TabInfo::kDomains logs the coarser domains and extension names instead.
    const bool is_renderer =
        process_info.process_type == content::PROCESS_TYPE_RENDERER;
    if (is_renderer && tab_info == TabInfo::kDomains) {
      if (!process_info.domains.empty() ||
          !process_info.extension_names.empty()) {
        log += base::StrCat({" [", JoinPagesForLog(process_info), "]"});
      }
    } else if ((!is_renderer || tab_info == TabInfo::kTitles) &&
               !process_info.titles.empty()) {
      log += " [";
      bool first_title = true;
      for (const std::u16string& title : process_info.titles) {
        if (!first_title)
          log += "|";
        first_title = false;
        log += base::UTF16ToUTF8(title);
      }
      log += "]";
    }
    log += StringPrintf(
        " %d MB",
        static_cast<int>(process_info.private_memory_footprint_kb) / 1024);
    if (process_info.num_open_fds != -1 ||
        process_info.open_fds_soft_limit != -1) {
      log += StringPrintf(", %d FDs open of %d", process_info.num_open_fds,
                          process_info.open_fds_soft_limit);
    }
    log += "\n";
  }
  return log;
}

void MemoryDetails::CollectChildInfoOnUIThread() {
  CHECK(BrowserThread::CurrentlyOn(BrowserThread::UI),
        base::NotFatalUntil::M162);
  ProcessData* const chrome_browser = ChromeBrowser();

  // First pass, collate the widgets by process ID.
  std::map<base::ProcessId, std::vector<RenderWidgetHost*>> widgets_by_pid;
  std::unique_ptr<content::RenderWidgetHostIterator> widget_it(
      RenderWidgetHost::GetRenderWidgetHosts());
  while (content::RenderWidgetHost* widget = widget_it->GetNextHost()) {
    // Ignore processes that don't have a connection, such as crashed tabs,
    // or processes that are still launching.
    if (!widget->GetProcess()->IsReady())
      continue;
    base::ProcessId pid = widget->GetProcess()->GetProcess().Pid();
    widgets_by_pid[pid].push_back(widget);
  }

  // Get more information about the process.
  for (ProcessMemoryInformation& process : chrome_browser->processes) {
    // If there's at least one widget in the process, it is some kind of
    // renderer process belonging to this browser. All these widgets will share
    // a RenderProcessHost.
    content::RenderProcessHost* render_process_host = nullptr;
    if (!widgets_by_pid[process.pid].empty()) {
      // Mark it as a normal renderer process, if we don't refine it to some
      // other |renderer_type| later.
      process.process_type = content::PROCESS_TYPE_RENDERER;
      process.renderer_type = ProcessMemoryInformation::RENDERER_NORMAL;
      render_process_host = widgets_by_pid[process.pid].front()->GetProcess();
    }

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
    // Determine if this is an extension process.
    bool process_is_for_extensions = false;
    const extensions::ExtensionSet* extension_set = nullptr;
    if (render_process_host &&
        !extensions::ChromeContentBrowserClientExtensionsPart::
            AreExtensionsDisabledForProfile(
                render_process_host->GetBrowserContext())) {
      content::BrowserContext* context =
          render_process_host->GetBrowserContext();
      extensions::ExtensionRegistry* extension_registry =
          extensions::ExtensionRegistry::Get(context);
      CHECK(extension_registry, base::NotFatalUntil::M162);
      extension_set = &extension_registry->enabled_extensions();
      extensions::ProcessMap* process_map =
          extensions::ProcessMap::Get(context);
      CHECK(process_map, base::NotFatalUntil::M162);
      content::ChildProcessId rph_id = render_process_host->GetID();
      process_is_for_extensions = process_map->Contains(rph_id);

      // For our purposes, don't count processes running hosted apps as
      // extension processes. See also: crbug.com/40107820.
      if (const Extension* extension =
              process_map->GetEnabledExtensionByProcessID(rph_id)) {
        if (!extension->is_hosted_app()) {
          process.renderer_type = ProcessMemoryInformation::RENDERER_EXTENSION;
        }
      }
    }
#endif

    if (render_process_host) {
      // Use the list of RenderFrameHosts to iterate over the WebContents
      // instances whose primary main RenderFrameHosts are in `process`. Refine
      // our determination of the `process.renderer_type`, and record the page
      // titles and domains.
      render_process_host->ForEachRenderFrameHost(
          [&](content::RenderFrameHost* frame) {
            UpdateProcessTypeAndTitles(
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
                process_is_for_extensions ? extension_set : nullptr,
#endif
                process, frame);
          });
    }

#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_ANDROID)
    if (content::ZygoteHost::GetInstance()->IsZygotePid(process.pid)) {
      process.process_type = content::PROCESS_TYPE_ZYGOTE;
    }
#endif
  }

  // Get rid of other Chrome processes that are from a different profile.
  auto is_unknown = [](ProcessMemoryInformation& process) {
    return process.process_type == content::PROCESS_TYPE_UNKNOWN;
  };
  auto& vector = chrome_browser->processes;
  std::erase_if(vector, is_unknown);

  // Grab a memory dump for all processes.
  auto* memory_instrumentation =
      memory_instrumentation::MemoryInstrumentation::GetInstance();
  if (memory_instrumentation) {
    memory_instrumentation->RequestPrivateMemoryFootprint(
        base::kNullProcessId,
        base::BindOnce(
            [](scoped_refptr<MemoryDetails> details,
               memory_instrumentation::mojom::RequestOutcome outcome,
               std::unique_ptr<memory_instrumentation::GlobalMemoryDump>
                   global_dump) {
              details->DidReceiveMemoryDump(outcome, std::move(global_dump));
            },
            scoped_refptr<MemoryDetails>(this)));
  } else {
    DidReceiveMemoryDump(/*outcome=*/std::nullopt, /*dump=*/nullptr);
  }
}

void MemoryDetails::DidReceiveMemoryDump(
    std::optional<memory_instrumentation::mojom::RequestOutcome> outcome,
    std::unique_ptr<memory_instrumentation::GlobalMemoryDump> global_dump) {
  ProcessData* const chrome_browser = ChromeBrowser();
  if (outcome == memory_instrumentation::mojom::RequestOutcome::kSuccess) {
    for (const memory_instrumentation::GlobalMemoryDump::ProcessDump& dump :
         global_dump->process_dumps()) {
      base::ProcessId dump_pid = dump.pid();
      for (ProcessMemoryInformation& pmi : chrome_browser->processes) {
        if (pmi.pid == dump_pid) {
          pmi.private_memory_footprint_kb = dump.os_dump().private_footprint_kb;
          break;
        }
      }
    }
  }

  OnDetailsAvailable();
}
