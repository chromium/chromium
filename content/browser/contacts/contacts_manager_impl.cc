// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/contacts/contacts_manager_impl.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "build/build_config.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/public/browser/contacts_picker_properties.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "services/metrics/public/cpp/metrics_utils.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom.h"
#include "third_party/blink/public/mojom/frame/user_activation_update_types.mojom.h"
#include "ui/display/types/display_constants.h"

#if BUILDFLAG(IS_ANDROID)
#include "content/browser/contacts/contacts_provider_android.h"
#endif

namespace content {

namespace {

std::unique_ptr<ContactsProvider> CreateProvider(
    RenderFrameHost& render_frame_host) {
  if (render_frame_host.GetParentOrOuterDocument())
    return nullptr;  // This API is only supported on the main frame.
#if BUILDFLAG(IS_ANDROID)
  return std::make_unique<ContactsProviderAndroid>(&render_frame_host);
#else
  return nullptr;
#endif
}

bool IsEligibleFrameForContactsPicker(RenderFrameHost& render_frame_host) {
  if (!render_frame_host.IsActive() ||
      !render_frame_host.IsInPrimaryMainFrame()) {
    return false;
  }
  WebContents* web_contents =
      WebContents::FromRenderFrameHost(&render_frame_host);
  FrameTreeNode* frame_tree_node = FrameTreeNode::From(&render_frame_host);
  return web_contents && web_contents->GetVisibility() == Visibility::VISIBLE &&
         frame_tree_node &&
         !frame_tree_node->HasPendingCrossDocumentNavigation();
}

void OnContactsSelected(
    blink::mojom::ContactsManager::SelectCallback callback,
    ukm::SourceId source_id,
    base::ScopedClosureRunner fullscreen_blocker,
    std::optional<std::vector<blink::mojom::ContactInfoPtr>> contacts,
    int percentage_shared,
    ContactsPickerProperties properties_requested) {
  fullscreen_blocker.RunAndReset();
  if (contacts != std::nullopt) {
    int select_count = contacts.value().size();
    ukm::builders::ContactsPicker_ShareStatistics(source_id)
        .SetSelectCount(ukm::GetExponentialBucketMinForCounts1000(select_count))
        .SetSelectPercentage(percentage_shared)
        .SetPropertiesRequested(properties_requested)
        .Record(ukm::UkmRecorder::Get());
  }
  std::move(callback).Run(std::move(contacts));
}

}  // namespace

// static
void ContactsManagerImpl::Create(
    RenderFrameHost* render_frame_host,
    mojo::PendingReceiver<blink::mojom::ContactsManager> receiver) {
  CHECK(render_frame_host);
  base::MakeSelfDeleting<ContactsManagerImpl>(
      *render_frame_host, std::move(receiver),
      CreateProvider(*render_frame_host));
}

// static
ContactsManagerImpl* ContactsManagerImpl::CreateForTesting(
    RenderFrameHost* render_frame_host,
    mojo::PendingReceiver<blink::mojom::ContactsManager> receiver,
    std::unique_ptr<ContactsProvider> provider) {
  CHECK(render_frame_host);
  return base::MakeSelfDeleting<ContactsManagerImpl>(
      *render_frame_host, std::move(receiver), std::move(provider));
}

ContactsManagerImpl::ContactsManagerImpl(
    RenderFrameHost& render_frame_host,
    mojo::PendingReceiver<blink::mojom::ContactsManager> receiver,
    std::unique_ptr<ContactsProvider> provider,
    base::SelfDeletingPassKey key)
    : DocumentService(render_frame_host, std::move(receiver), key),
      contacts_provider_(std::move(provider)) {
  CHECK(!render_frame_host.IsInLifecycleState(
      RenderFrameHost::LifecycleState::kPrerendering));
  source_id_ = render_frame_host.GetPageUkmSourceId();
}

ContactsManagerImpl::~ContactsManagerImpl() = default;

void ContactsManagerImpl::Select(bool multiple,
                                 bool include_names,
                                 bool include_emails,
                                 bool include_tel,
                                 bool include_addresses,
                                 bool include_icons,
                                 SelectCallback mojom_callback) {
  // Ensure the frame is active, visible, in the primary main frame without a
  // pending cross-document navigation, and consume transient user activation to
  // prevent compromised or navigating pages from spoofing the contacts picker
  // or its permission prompt over another page.
  if (!IsEligibleFrameForContactsPicker(render_frame_host()) ||
      !FrameTreeNode::From(&render_frame_host())
           ->UpdateUserActivationState(
               blink::mojom::UserActivationUpdateType::
                   kConsumeTransientActivation,
               blink::mojom::UserActivationNotificationType::kNone)) {
    std::move(mojom_callback).Run(std::nullopt);
    return;
  }

  if (!contacts_provider_) {
    std::move(mojom_callback).Run(std::nullopt);
    return;
  }

  // Exit HTML fullscreen and keep it blocked while the picker flow is active.
  // ForSecurityDropFullscreen() may run nested message loops or destroy the
  // WebContents, so re-validate frame state afterwards.
  WebContents* web_contents =
      WebContents::FromRenderFrameHost(&render_frame_host());
  base::WeakPtr<ContactsManagerImpl> weak_this = weak_factory_.GetWeakPtr();
  auto fullscreen_blocker =
      web_contents->ForSecurityDropFullscreen(display::kInvalidDisplayId);
  if (!weak_this) {
    return;
  }
  if (!fullscreen_blocker ||
      !IsEligibleFrameForContactsPicker(render_frame_host())) {
    std::move(mojom_callback).Run(std::nullopt);
    return;
  }

  contacts_provider_->Select(
      multiple, include_names, include_emails, include_tel, include_addresses,
      include_icons,
      base::BindOnce(&OnContactsSelected, std::move(mojom_callback), source_id_,
                     std::move(*fullscreen_blocker)));
}

}  // namespace content
