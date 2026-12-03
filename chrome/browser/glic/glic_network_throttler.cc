// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/glic_network_throttler.h"

#include <algorithm>
#include <cmath>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/json/json_writer.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/common/chrome_switches.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/storage_partition_config.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/buildflags.h"

#if BUILDFLAG(ENABLE_DEVTOOLS_FRONTEND)
#include "chrome/browser/devtools/devtools_window.h"
#endif

namespace glic {
namespace {
using AgentHost = content::DevToolsAgentHost;
class Impl;
Impl* g_instance = nullptr;

double ToBps(double kbps) {
  return kbps <= 0 ? kbps : std::max(kbps, 1.0) * 125.0;
}
bool Has(const auto& list, const AgentHost* host) {
  return std::ranges::contains(list, host,
                               [](const auto& x) { return x.get(); });
}
bool IsWorker(AgentHost* h) {
  return h && (h->GetType() == AgentHost::kTypeDedicatedWorker ||
               h->GetType() == AgentHost::kTypeSharedWorker ||
               h->GetType() == AgentHost::kTypeServiceWorker);
}
bool IsGlicTarget(AgentHost* h) {
  if (!h || !h->GetBrowserContext() || h->GetType() == AgentHost::kTypeTab) {
    return false;
  }
  if (content::WebContents* wc = h->GetWebContents()) {
    return IsAnyGlicWebContents(wc);
  }
  // Worker DevToolsAgentHosts (e.g. SharedWorker, ServiceWorker) do not have
  // an associated WebContents; check their RenderProcessHost instead.
  content::RenderProcessHost* rph = IsWorker(h) ? h->GetProcessHost() : nullptr;
  return rph && (IsProcessHostForGlic(rph) ||
                 rph->GetStoragePartition()->GetConfig() ==
                     GetGlicStoragePartitionConfig(h->GetBrowserContext()));
}
bool IsExternalDevToolsOpen(AgentHost* h, content::WebContents* wc = nullptr) {
  if (!wc && h) {
    wc = h->GetWebContents();
  }
  auto open = [h](content::WebContents* c) {
    bool tab =
        c && AgentHost::GetForTab(c) && AgentHost::GetForTab(c)->IsAttached();
#if BUILDFLAG(ENABLE_DEVTOOLS_FRONTEND)
    tab = tab || (h && DevToolsWindow::FindDevToolsWindow(h)) ||
          (c && DevToolsWindow::GetInstanceForInspectedWebContents(c));
#endif
    return tab;
  };
  return open(wc) || (wc && open(wc->GetOutermostWebContents()));
}

class Impl final : public GlicNetworkThrottler,
                   public content::DevToolsAgentHostObserver,
                   public content::DevToolsAgentHostClient {
 public:
  explicit Impl(const base::DictValue& params)
      : params_json_(*base::WriteJson(params)) {
    g_instance = this;
    AgentHost::AddObserver(this);
  }
  ~Impl() override {
    g_instance = nullptr;
    AgentHost::RemoveObserver(this);
    Sync();
  }
  void DevToolsAgentHostProcessChanged(AgentHost* h) override { Attach(h); }
  void DevToolsAgentHostNavigated(AgentHost* h) override { Attach(h); }
  void DevToolsAgentHostAttached(AgentHost* h) override {
    if (!is_attaching_) {
      Sync();
    }
  }
  void DevToolsAgentHostDetached(AgentHost* h) override {
    if (!is_attaching_) {
      PostStep();
    }
  }
  void DevToolsAgentHostDestroyed(AgentHost* h) override {
    std::erase(tracked_hosts_, h);
    std::erase(throttled_hosts_, h);
  }
  void AgentHostClosed(AgentHost* h) override {
    DevToolsAgentHostDestroyed(h);
    std::erase(attached_hosts_, h);
  }
  void DevToolsAgentHostCreated(AgentHost* h) override {
    // Defer worker attachment until the next task so worker target
    // initialization finishes before attaching our client.
    if (IsWorker(h)) {
      PostStep(h->GetId());
    } else {
      Attach(h);
    }
  }
  void DispatchProtocolMessage(AgentHost* h,
                               base::span<const uint8_t> m) override {
    std::string_view msg = base::as_string_view(m);
    if (IsWorker(h) && msg.contains("Inspector.targetCrashed")) {
      PostStep(h->GetId(), /*attach=*/false, /*untrack=*/true);
    } else if (msg.contains("\"id\":0,")) {
      PostStep(h->GetId(), /*attach=*/false, /*untrack=*/false);
    }
  }
  void Send(AgentHost* h, std::string_view m, std::string_view p, int id = -1) {
    int cmd_id = id >= 0 ? id : ++next_id_;
    h->DispatchProtocolMessage(
        this, base::as_byte_span(base::StrCat(
                  {"{\"id\":", base::NumberToString(cmd_id), ",\"method\":\"",
                   m, "\",\"params\":", p, "}"})));
  }
  void Detach(AgentHost* h) {
    if (Has(attached_hosts_, h)) {
      scoped_refptr<AgentHost> keep_alive(h);
      std::erase(attached_hosts_, h);
      is_attaching_ = true;
      h->DetachClient(this);
      is_attaching_ = false;
    }
  }
  // When untrack is false, yields to external DevTools by clearing emulated
  // network conditions and detaching our session once acknowledged, while
  // keeping the target tracked so throttling resumes when DevTools closes.
  void Release(AgentHost* h, bool untrack) {
    if (untrack) {
      DevToolsAgentHostDestroyed(h);
      Detach(h);
    } else if (std::erase(throttled_hosts_, h)) {
      Send(h, "Network.emulateNetworkConditions",
           "{\"offline\":false,\"latency\":0,"
           "\"downloadThroughput\":-1,\"uploadThroughput\":-1}",
           /*id=*/0);
    }
  }
  void Sync(content::BrowserContext* closing_ctx = nullptr) {
    for (const scoped_refptr<AgentHost>& h_ref :
         AgentHost::List(tracked_hosts_.begin(), tracked_hosts_.end())) {
      AgentHost* h = h_ref.get();
      if (!Has(tracked_hosts_, h)) {
        continue;
      }
      bool drop = !g_instance || !IsGlicTarget(h) ||
                  (closing_ctx && h->GetBrowserContext() == closing_ctx);
      if (drop || IsExternalDevToolsOpen(h)) {
        Release(h, drop);
      } else if (!Has(throttled_hosts_, h)) {
        Attach(h);
      }
    }
  }
  void Attach(AgentHost* h) {
    if (!IsGlicTarget(h)) {
      Release(h, /*untrack=*/true);
      return;
    }
    if (auto* wc = h->GetWebContents();
        wc && (!wc->GetVisibleURL().is_empty() || IsGlicGuest(wc))) {
      MarkProcessAsGlic(wc->GetPrimaryMainFrame()->GetProcess());
      MarkProcessAsGlic(h->GetProcessHost());
    }
    if (!Has(tracked_hosts_, h)) {
      tracked_hosts_.push_back(h);
    }
    if (IsExternalDevToolsOpen(h)) {
      Release(h, /*untrack=*/false);
      return;
    }
    if (!Has(attached_hosts_, h)) {
      is_attaching_ = true;
      bool ok = h->AttachClient(this);
      is_attaching_ = false;
      if (!ok) {
        return;
      }
      attached_hosts_.emplace_back(h);
    }
    if (!Has(throttled_hosts_, h)) {
      throttled_hosts_.emplace_back(h);
    }
    // Pass zero buffer sizes so Network.enable does not buffer response bodies
    // or POST payloads while emulating network conditions.
    Send(h, "Network.enable",
         "{\"maxTotalBufferSize\":0,\"maxResourceBufferSize\":0,"
         "\"maxPostDataSize\":0}");
    Send(h, "Network.emulateNetworkConditions", params_json_);
  }
  void PostStep(std::string id = {}, bool attach = true, bool untrack = false) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&Impl::RunStep, weak_factory_.GetWeakPtr(),
                                  std::move(id), attach, untrack));
  }
  void RunStep(std::string id, bool attach, bool untrack) {
    if (id.empty()) {
      Sync();
      return;
    }
    scoped_refptr<AgentHost> h = AgentHost::GetForId(id);
    if (attach) {
      Attach(h.get());
    } else if (untrack) {
      Release(h.get(), /*untrack=*/true);
    } else if (h && !Has(throttled_hosts_, h.get())) {
      Detach(h.get());
    }
  }
  bool IsAttached(const AgentHost* h) const { return Has(attached_hosts_, h); }

 private:
  std::string params_json_;
  int next_id_ = 0;
  bool is_attaching_ = false;
  std::vector<raw_ptr<AgentHost>> tracked_hosts_;
  std::vector<raw_ptr<AgentHost>> throttled_hosts_;
  AgentHost::List attached_hosts_;
  base::WeakPtrFactory<Impl> weak_factory_{this};
};
}  // namespace

std::optional<base::DictValue> GlicNetworkThrottler::ParseSpec(
    std::string_view raw_spec) {
  std::string spec =
      base::ToLowerASCII(base::TrimWhitespaceASCII(raw_spec, base::TRIM_ALL));
  bool off = false;
  double lat = 0.0, down = -1.0, up = -1.0;
  std::string_view type;
  auto set = [&](bool o, double l, double d, double u, std::string_view t) {
    off = o, lat = l, down = d, up = u, type = t;
  };
  for (std::string_view tok : base::SplitStringPiece(
           spec.empty() ? "3g" : spec, ",", base::TRIM_WHITESPACE,
           base::SPLIT_WANT_NONEMPTY)) {
    // Preset values match DevTools' NetworkManager.ts (using targetLatency).
    if (tok == "offline") {
      set(true, 0, -1, -1, "");
    } else if (tok == "3g" || tok == "slow-3g") {
      set(false, 400, 50000, 50000, "cellular3g");
    } else if (tok == "slow-4g" || tok == "fast-3g") {
      set(false, 150, 180000, 84375, "cellular4g");
    } else if (tok == "fast-4g" || tok == "4g") {
      set(false, 60, 1012500, 168750, "cellular4g");
    } else {
      auto kv = base::SplitStringPiece(tok, "=", base::TRIM_WHITESPACE,
                                       base::SPLIT_WANT_ALL);
      if (kv.size() != 2) {
        return std::nullopt;
      }
      std::string_view k = kv[0], v = kv[1];
      if (k == "offline" &&
          (v == "1" || v == "true" || v == "0" || v == "false")) {
        off = (v == "1" || v == "true");
        continue;
      }
      double val = 0.0;
      if (!base::StringToDouble(v, &val) || !std::isfinite(val)) {
        return std::nullopt;
      }
      if (k == "latency" && val >= 0.0) {
        lat = val;
      } else if ((k == "download" || k == "upload") &&
                 (val >= 0.0 || val == -1.0) && std::isfinite(ToBps(val))) {
        (k == "download" ? down : up) = ToBps(val);
      } else {
        return std::nullopt;
      }
    }
  }
  if (!off && lat <= 0.0 && down < 0.0 && up < 0.0) {
    return std::nullopt;
  }
  auto out = base::DictValue()
                 .Set("offline", off)
                 .Set("latency", lat)
                 .Set("downloadThroughput", off ? 0.0 : down)
                 .Set("uploadThroughput", off ? 0.0 : up);
  if (off || !type.empty()) {
    out.Set("connectionType", off ? "none" : type);
  }
  return out;
}

std::unique_ptr<GlicNetworkThrottler>
GlicNetworkThrottler::MaybeCreateFromCommandLine() {
  auto* cmd = base::CommandLine::ForCurrentProcess();
  if (!cmd->HasSwitch(::switches::kGlicThrottleNetwork)) {
    return nullptr;
  }
  auto params =
      ParseSpec(cmd->GetSwitchValueASCII(::switches::kGlicThrottleNetwork));
  return params ? std::make_unique<Impl>(*params) : nullptr;
}
void GlicNetworkThrottler::MaybeAttach(content::WebContents* wc) {
  if (wc && g_instance) {
    g_instance->Attach(AgentHost::GetOrCreateFor(wc).get());
  }
}
void GlicNetworkThrottler::MaybeDetach(content::BrowserContext* ctx) {
  if (ctx && g_instance) {
    g_instance->Sync(ctx);
  }
}
bool GlicNetworkThrottler::IsDebuggerAttached(content::RenderFrameHost* rfh) {
  return IsDebuggerAttached(content::WebContents::FromRenderFrameHost(rfh));
}
bool GlicNetworkThrottler::IsDebuggerAttached(content::WebContents* wc) {
  if (g_instance) {
    g_instance->Sync();
  }
  auto* h = (wc && AgentHost::HasFor(wc)) ? AgentHost::GetOrCreateFor(wc).get()
                                          : nullptr;
  return wc && (IsExternalDevToolsOpen(h, wc) ||
                ((!g_instance || !g_instance->IsAttached(h)) &&
                 AgentHost::IsDebuggerAttached(wc)));
}
}  // namespace glic
