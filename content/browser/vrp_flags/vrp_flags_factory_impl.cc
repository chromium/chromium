// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/vrp_flags/vrp_flags_factory_impl.h"

#include "base/no_destructor.h"
#include "build/build_config.h"
#include "components/vrp_flags/vrp_flags_impl.h"
#include "content/browser/gpu/gpu_process_host.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/network_service_util.h"
#include "content/public/browser/render_frame_host.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "services/network/public/mojom/network_service.mojom.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/logging.h"
#include "base/strings/stringprintf.h"
#include "content/browser/vrp_flags/vrp_navigation_throttle.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#endif

namespace content {

VrpFlagsFactoryImpl::VrpFlagsFactoryImpl() = default;
VrpFlagsFactoryImpl::~VrpFlagsFactoryImpl() = default;

// static
void VrpFlagsFactoryImpl::Bind(
    RenderFrameHost* rfh,
    mojo::PendingReceiver<vrp_flags::mojom::VrpFlagsFactory> receiver) {
  static base::NoDestructor<VrpFlagsFactoryImpl> instance;
  GlobalRenderFrameHostId id =
      rfh ? rfh->GetGlobalId() : GlobalRenderFrameHostId();
  instance->receivers_.Add(instance.get(), std::move(receiver), id);
}

void VrpFlagsFactoryImpl::BindBrowserVrpFlags(
    mojo::PendingReceiver<vrp_flags::mojom::VrpFlags> receiver) {
  vrp_flags::VrpFlagsImpl::GetInstance()->Bind(std::move(receiver));
}

void VrpFlagsFactoryImpl::BindNetworkVrpFlags(
    mojo::PendingReceiver<vrp_flags::mojom::VrpFlags> receiver) {
  if (IsInProcessNetworkService()) {
    receiver.ResetWithReason(
        0, "Network Service is running in-process; use Browser VRP flags.");
    return;
  }
  GetNetworkService()->GetVrpFlags(base::BindOnce(
      [](mojo::PendingReceiver<vrp_flags::mojom::VrpFlags> receiver,
         mojo::PendingRemote<vrp_flags::mojom::VrpFlags> remote) {
        if (remote) {
          mojo::FusePipes(std::move(receiver), std::move(remote));
        }
      },
      std::move(receiver)));
}

void VrpFlagsFactoryImpl::BindGpuVrpFlags(
    mojo::PendingReceiver<vrp_flags::mojom::VrpFlags> receiver) {
  GpuProcessHost* gpu_host = GpuProcessHost::Get();
  if (!gpu_host) {
    receiver.ResetWithReason(0, "GPU Host is not available.");
    return;
  }
  if (gpu_host->in_process()) {
    receiver.ResetWithReason(
        0, "GPU Service is running in-process; use Browser VRP flags.");
    return;
  }
  gpu_host->gpu_service()->GetVrpFlags(base::BindOnce(
      [](mojo::PendingReceiver<vrp_flags::mojom::VrpFlags> receiver,
         mojo::PendingRemote<vrp_flags::mojom::VrpFlags> remote) {
        if (remote) {
          mojo::FusePipes(std::move(receiver), std::move(remote));
        }
      },
      std::move(receiver)));
}

#if !BUILDFLAG(IS_ANDROID)
void VrpFlagsFactoryImpl::StartRendererForVrpFlags(
    vrp_flags::mojom::VictimDisposition disposition,
    mojo::PendingReceiver<vrp_flags::mojom::VrpFlags> receiver,
    StartRendererForVrpFlagsCallback callback) {
  // Incrementing port numbers to take advantage of site isolation putting the
  // victim sites in different renderer processes. Note that these aren't real
  // ports with servers running on them, they are just all mapped to a server
  // running on localhost by --host-resolver-rules.
  static uint16_t next_port = 8000;
  uint16_t port = next_port++;
  std::move(callback).Run(port);

  VrpNavigationThrottle::RegisterPortReceiver(port, std::move(receiver));

  if (disposition == vrp_flags::mojom::VictimDisposition::kManualSpawn) {
    return;
  }

  GlobalRenderFrameHostId rfh_id = receivers_.current_context();
  RenderFrameHost* rfh = RenderFrameHost::FromID(rfh_id);
  if (!rfh) {
    LOG(ERROR) << "Failed to start victim renderer for VRP flags: "
                  "RenderFrameHost is null.";
    return;
  }
  WebContents* web_contents = WebContents::FromRenderFrameHost(rfh);
  if (!web_contents) {
    LOG(ERROR) << "Failed to start victim renderer for VRP flags: WebContents "
                  "is null.";
    return;
  }

  ui::mojom::WindowOpenDisposition open_disposition =
      ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  if (disposition == vrp_flags::mojom::VictimDisposition::kSpawnBackgroundTab) {
    open_disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  }

  GURL target_url(base::StringPrintf("http://victim.test:%u/poc.html", port));
  OpenURLParams params = OpenURLParams::CreateBrowserInitiated(
      target_url, open_disposition, ui::PAGE_TRANSITION_LINK);
  web_contents->OpenURL(params, /*navigation_handle_callback=*/{});
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace content
