// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/content/browser/page_content_image_extractor.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/ref_counted.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/safe_conversions.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/timer/timer.h"
#include "components/optimization_guide/content/browser/page_content_proto_util.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"

namespace optimization_guide {

namespace {

// A helper wrapper to manage a single GetImageBytes request.
// It is RefCounted because both the Mojo callback (OnResult) and the timeout
// timer (OnTimeout) hold strong references (scoped_refptr) to this object,
// keeping it alive until the request terminates and self-deletes.
class GetImageBytesRequest : public base::RefCounted<GetImageBytesRequest> {
 public:
  GetImageBytesRequest(
      mojo::Remote<blink::mojom::AIPageContentAgent> agent,
      base::OnceCallback<void(blink::mojom::AIPageContentImageBytesResultPtr)>
          callback,
      std::optional<base::TimeDelta> timeout)
      : agent_(std::move(agent)),
        callback_(std::move(callback)),
        timeout_(timeout) {}

  void Start(int32_t dom_node_id, const blink::DocumentToken& document_token) {
    elapsed_timer_ = base::ElapsedTimer();

    if (timeout_.has_value()) {
      timeout_timer_.Start(FROM_HERE, *timeout_,
                           base::BindOnce(&GetImageBytesRequest::OnTimeout,
                                          base::WrapRefCounted(this)));
    }

    agent_->GetImageBytes(dom_node_id, document_token,
                          mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                              base::BindOnce(&GetImageBytesRequest::OnResult,
                                             base::WrapRefCounted(this)),
                              /*result=*/nullptr));
  }

 private:
  friend class base::RefCounted<GetImageBytesRequest>;
  ~GetImageBytesRequest() = default;

  void OnResult(blink::mojom::AIPageContentImageBytesResultPtr result) {
    if (!callback_) {
      return;
    }

    timeout_timer_.Stop();
    agent_.reset();

    base::UmaHistogramBoolean(
        "OptimizationGuide.AIPageContent.GetImageBytes.Timeout", false);

    if (result) {
      base::UmaHistogramTimes(
          "OptimizationGuide.AIPageContent.GetImageBytes.Latency",
          elapsed_timer_.Elapsed());
      base::UmaHistogramCounts10M(
          "OptimizationGuide.AIPageContent.GetImageBytes.Size",
          base::saturated_cast<int>(result->image_bytes.size()));
    }

    std::move(callback_).Run(std::move(result));
  }

  void OnTimeout() {
    if (!callback_) {
      return;
    }

    // Move the callback first to invalidate `callback_`. This ensures that when
    // `agent_.reset()` triggers the Mojo destruction callback, `OnResult`
    // returns early and avoids logging duplicate metrics or running the user
    // callback.
    auto cb = std::move(callback_);
    agent_.reset();

    base::UmaHistogramBoolean(
        "OptimizationGuide.AIPageContent.GetImageBytes.Timeout", true);

    std::move(cb).Run(/*result=*/nullptr);
  }

  mojo::Remote<blink::mojom::AIPageContentAgent> agent_;
  base::OnceCallback<void(blink::mojom::AIPageContentImageBytesResultPtr)>
      callback_;
  std::optional<base::TimeDelta> timeout_;
  base::ElapsedTimer elapsed_timer_;
  base::OneShotTimer timeout_timer_;
};

}  // namespace

void GetImageBytes(
    content::WebContents* web_contents,
    const std::string& document_identifier,
    int32_t dom_node_id,
    base::OnceCallback<
        void(blink::mojom::AIPageContentImageBytesResultPtr result)> callback) {
  CHECK(web_contents);
  CHECK(callback);

  content::RenderFrameHost* target_rfh =
      GetRenderFrameForDocumentIdentifier(*web_contents, document_identifier);

  // Ensure `target_rfh` is active, live, and belongs to `web_contents`'s
  // primary page (excluding inner GuestViews / fenced frames / non-primary
  // pages).
  if (!target_rfh || !target_rfh->IsActive() ||
      !target_rfh->IsRenderFrameLive() ||
      target_rfh->GetMainFrame() != web_contents->GetPrimaryMainFrame()) {
    std::move(callback).Run(/*result=*/nullptr);
    return;
  }

  const content::RenderWidgetHost* target_rwh =
      target_rfh->GetRenderWidgetHost();
  if (!target_rwh) {
    std::move(callback).Run(/*result=*/nullptr);
    return;
  }

  // The `AIPageContentAgent` Mojo interface is only registered on local root
  // frames in the renderer. We must find the local root `RenderFrameHost` that
  // contains `target_rfh` and bind to its agent. Because `local_root` shares
  // `target_rwh`, it is in the same renderer process as `target_rfh` (enforced
  // below before passing `target_rfh`'s `DocumentToken`, per `tokens.h`). The
  // agent verifies the requested DOM node belongs to `target_rfh`'s current
  // document rather than another frame sharing `local_root`.
  content::RenderFrameHost* local_root = target_rfh;
  while (true) {
    content::RenderFrameHost* parent = local_root->GetParent();
    if (!parent || parent->GetRenderWidgetHost() != target_rwh) {
      break;
    }
    local_root = parent;
  }

  if (!local_root->IsRenderFrameLive()) {
    std::move(callback).Run(/*result=*/nullptr);
    return;
  }

  CHECK_EQ(local_root->GetProcess(), target_rfh->GetProcess());

  mojo::Remote<blink::mojom::AIPageContentAgent> agent;
  local_root->GetRemoteInterfaces()->GetInterface(
      agent.BindNewPipeAndPassReceiver());

  auto request = base::MakeRefCounted<GetImageBytesRequest>(
      std::move(agent), std::move(callback),
      features::GetAIPageContentGetImageBytesTimeout());
  request->Start(dom_node_id, target_rfh->GetDocumentToken());
}

}  // namespace optimization_guide
