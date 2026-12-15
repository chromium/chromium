// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/renderer/key_system_support.h"

#include <memory>
#include <string>

#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/task/single_thread_task_runner.h"
#include "content/public/renderer/key_system_support_client.h"
#include "content/public/renderer/render_frame.h"
#include "media/base/cdm_capability.h"
#include "media/mojo/mojom/key_system_support.mojom.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/task_type.h"

namespace content {

namespace {

// Replaces a pending status with an error, which reports the capability as
// unsupported.
void ResolveIfPending(media::CdmCapabilityOrStatus& capability_or_status) {
  if (capability_or_status ==
      base::unexpected(media::CdmCapabilityQueryStatus::kPending)) {
    capability_or_status =
        base::unexpected(media::CdmCapabilityQueryStatus::kDisconnectionError);
  }
}

class KeySystemSupportObserverImpl
    : public KeySystemSupportClient,
      public media::mojom::KeySystemSupportObserver {
 public:
  KeySystemSupportObserverImpl(
      mojo::Remote<media::mojom::KeySystemSupport> remote,
      KeySystemSupportCB cb,
      scoped_refptr<base::SingleThreadTaskRunner> task_runner)
      : key_system_support_cb_(std::move(cb)),
        remote_(std::move(remote)),
        receiver_(this) {
    remote_->SetObserver(receiver_.BindNewPipeAndPassRemote(task_runner));
    // base::Unretained is safe because `this` owns `receiver_`.
    receiver_.set_disconnect_handler(base::BindOnce(
        &KeySystemSupportObserverImpl::OnDisconnect, base::Unretained(this)));
  }

  KeySystemSupportObserverImpl(const KeySystemSupportObserverImpl&) = delete;
  KeySystemSupportObserverImpl& operator=(const KeySystemSupportObserverImpl&) =
      delete;
  ~KeySystemSupportObserverImpl() override = default;

  // KeySystemSupportClient
  void RequestKeySystemCapabilities(const std::string& key_system) final {
    if (remote_.is_connected()) {
      remote_->RequestKeySystemCapabilities(key_system);
    }
  }

  // media::mojom::KeySystemSupportObserver
  void OnKeySystemSupportUpdated(
      const KeySystemCapabilities& key_system_capabilities) final {
    key_system_capabilities_ = key_system_capabilities;
    key_system_support_cb_.Run(key_system_capabilities);
  }

 private:
  // No more updates arrive after a disconnect, e.g. after the frame navigates
  // away from its initial empty document. Report pending capabilities as
  // unsupported so that queries waiting for them don't hang.
  void OnDisconnect() {
    for (auto& [key_system, capability] : key_system_capabilities_) {
      ResolveIfPending(capability.sw_cdm_capability_or_status);
      ResolveIfPending(capability.hw_cdm_capability_or_status);
    }
    key_system_support_cb_.Run(key_system_capabilities_);
  }

  KeySystemSupportCB key_system_support_cb_;
  // The last capabilities received from the browser.
  KeySystemCapabilities key_system_capabilities_;
  // Declared before `receiver_` so `receiver_` is destroyed first.
  mojo::Remote<media::mojom::KeySystemSupport> remote_;
  mojo::Receiver<media::mojom::KeySystemSupportObserver> receiver_;
};

}  // namespace

std::unique_ptr<KeySystemSupportClient> ObserveKeySystemSupportUpdate(
    RenderFrame* render_frame,
    KeySystemSupportCB cb) {
  DVLOG(1) << __func__;

  scoped_refptr<base::SingleThreadTaskRunner> task_runner =
      render_frame->GetTaskRunner(blink::TaskType::kInternalMedia);
  mojo::Remote<media::mojom::KeySystemSupport> key_system_support;
  render_frame->GetBrowserInterfaceBroker().GetInterface(
      key_system_support.BindNewPipeAndPassReceiver(task_runner));

  return std::make_unique<KeySystemSupportObserverImpl>(
      std::move(key_system_support), std::move(cb), std::move(task_runner));
}

}  // namespace content
