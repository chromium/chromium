// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <array>
#include <memory>
#include <string_view>

#include "base/component_export.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/sequence_checker.h"
#include "chromeos/ash/components/chromebox_for_meetings/features.h"
#include "chromeos/ash/components/dbus/chromebox_for_meetings/cfm_hotline_client.h"
#include "chromeos/services/chromebox_for_meetings/public/cpp/service_connection.h"
#include "chromeos/services/chromebox_for_meetings/public/mojom/cfm_browser.mojom.h"
#include "chromeos/services/chromebox_for_meetings/public/mojom/cfm_service_manager.mojom.h"
#include "chromeos/services/chromebox_for_meetings/public/mojom/external_display_brightness.mojom.h"
#include "chromeos/services/chromebox_for_meetings/public/mojom/meet_browser.mojom.h"
#include "chromeos/services/chromebox_for_meetings/public/mojom/meet_devices_data_aggregator.mojom.h"
#include "chromeos/services/chromebox_for_meetings/public/mojom/meet_devices_diagnostics.mojom.h"
#include "chromeos/services/chromebox_for_meetings/public/mojom/meet_devices_hotrod_status.mojom.h"
#include "chromeos/services/chromebox_for_meetings/public/mojom/meet_devices_info.mojom.h"
#include "chromeos/services/chromebox_for_meetings/public/mojom/meet_devices_logger.mojom.h"
#include "chromeos/services/chromebox_for_meetings/public/mojom/xu_camera.mojom.h"
#include "mojo/core/configuration.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/platform/platform_channel.h"
#include "mojo/public/cpp/system/invitation.h"

namespace ash {
namespace cfm {

namespace {

namespace mojom = ::chromeos::cfm::mojom;

constexpr char kPlatformErrorMessage[] = "CfmServiceContext bootstrap failed: ";

enum class ContextType {
  // In-process browser callers that may provide adaptors and request any
  // service.
  kInternal,
  // Out-of-process callers (e.g. allowlisted extensions) restricted to binding
  // explicitly allowlisted interfaces.
  kRestricted,
};

bool IsRestrictedInterfaceAllowed(std::string_view interface_name) {
  if (interface_name == ::ash::cfm::mojom::XuCamera::Name_) {
    // Mirror the direct binder's feature gate; return false when disabled so
    // extension startup probes do not terminate the renderer.
    return base::FeatureList::IsEnabled(ash::cfm::features::kXuControls);
  }
  static constexpr auto kAllowedInterfaces = std::to_array<std::string_view>({
      mojom::ExternalDisplayBrightness::Name_,
      ::ash::cfm::mojom::HotrodStatus::Name_,
      // Out-of-tree ChromeOS daemon interfaces consumed by extensions.
      "chromeos.cfm.mojom.MeetCamera",
      "chromeos.cfm.mojom.Scaler",
  });
  return std::ranges::contains(kAllowedInterfaces, interface_name);
}

// Known browser-hosted / platform-only interfaces that external callers must
// never bind across any release.
bool IsInternalOnlyInterface(std::string_view interface_name) {
  static constexpr auto kInternalOnlyInterfaces =
      std::to_array<std::string_view>({
          mojom::CfmBrowser::Name_,
          ::ash::cfm::mojom::DataAggregator::Name_,
          ::ash::cfm::mojom::MeetBrowser::Name_,
          mojom::MeetDevicesDiagnostics::Name_,
          mojom::MeetDevicesInfo::Name_,
          mojom::MeetDevicesLogger::Name_,
      });
  return std::ranges::contains(kInternalOnlyInterfaces, interface_name);
}

// Real Impl of ServiceConnection for ash built for Chromebox For Meetings.
// Wraps |CfmServiceContext| to allow a single mojo invitation to facilitate
// multiple |CfmServiceContext|s.
// Note: This impl is usded when ash is compiled with the |is_cfm| build flag.
class COMPONENT_EXPORT(CHROMEOS_CFMSERVICE) ServiceConnectionCfmAshImpl
    : public chromeos::cfm::ServiceConnection, mojom::CfmServiceContext {
 public:
  ServiceConnectionCfmAshImpl();
  ServiceConnectionCfmAshImpl(const ServiceConnectionCfmAshImpl&) = delete;
  ServiceConnectionCfmAshImpl& operator=(
      const ServiceConnectionCfmAshImpl&) = delete;
  ~ServiceConnectionCfmAshImpl() override = default;

  // Binds a |CfMServiceContext| receiver to this implementation in order to
  // forward requests to the underlying daemon connected by a single remote.
  void BindServiceContext(
      mojo::PendingReceiver<mojom::CfmServiceContext> receiver) override;
  void BindRestrictedServiceContext(
      mojo::PendingReceiver<mojom::CfmServiceContext> receiver) override;

 private:
  // Binds |receiver| to this implementation tagged with |context_type|, which
  // controls whether |ProvideAdaptor| and unrestricted |RequestBindService|
  // calls are forwarded to the underlying daemon.
  void BindServiceContextInternal(
      mojo::PendingReceiver<mojom::CfmServiceContext> receiver,
      ContextType context_type);

  // Binds the primary |CfmServiceContext| remote to the underlying daemon so
  // that the connected reciever set can forward requests only if the remote is
  // not already bound.
  void BindPlatformServiceContextIfNeeded();

  void CfMContextServiceStarted(
      mojo::PendingReceiver<mojom::CfmServiceContext> receiver,
      bool is_available);

  // Response callback for CfmHotlineClient::BootstrapMojoConnection.
  void OnBootstrapMojoConnectionResponse(
      mojo::PendingReceiver<mojom::CfmServiceContext> receiver,
      mojo::ScopedMessagePipeHandle context_remote_pipe,
      bool success);

  // mojom::CfmServiceContext:
  void ProvideAdaptor(
      const std::string& interface_name,
      mojo::PendingRemote<mojom::CfmServiceAdaptor> adaptor_remote,
      ProvideAdaptorCallback callback) override;
  void RequestBindService(const std::string& interface_name,
                          mojo::ScopedMessagePipeHandle receiver_pipe,
                          RequestBindServiceCallback callback) override;

  void OnMojoConnectionError();

  mojo::Remote<mojom::CfmServiceContext> remote_;
  // Tracks whether each receiver was bound for an in-process caller or a
  // restricted external caller (e.g. an extension renderer).
  mojo::ReceiverSet<mojom::CfmServiceContext, ContextType> receiver_set_;

  SEQUENCE_CHECKER(sequence_checker_);

  // Note: This should remain the last member so it'll be destroyed and
  // invalidate its weak pointers before any other members are destroyed.
  base::WeakPtrFactory<ServiceConnectionCfmAshImpl> weak_factory_{this};
};

void ServiceConnectionCfmAshImpl::BindServiceContext(
    mojo::PendingReceiver<mojom::CfmServiceContext> receiver) {
  BindServiceContextInternal(std::move(receiver), ContextType::kInternal);
}

void ServiceConnectionCfmAshImpl::BindRestrictedServiceContext(
    mojo::PendingReceiver<mojom::CfmServiceContext> receiver) {
  BindServiceContextInternal(std::move(receiver), ContextType::kRestricted);
}

void ServiceConnectionCfmAshImpl::BindServiceContextInternal(
    mojo::PendingReceiver<mojom::CfmServiceContext> receiver,
    ContextType context_type) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // If experiment is disabled reset receiver
  if (!base::FeatureList::IsEnabled(ash::cfm::features::kMojoServices)) {
    receiver.ResetWithReason(
        static_cast<uint32_t>(
            chromeos::cfm::mojom::DisconnectReason::kFinchDisabledCode),
        chromeos::cfm::mojom::DisconnectReason::kFinchDisabledMessage);

    VLOG(2) << "CfMServiceContext disabled, receiver reset";
    return;
  }

  BindPlatformServiceContextIfNeeded();

  receiver_set_.Add(this, std::move(receiver), context_type);
  VLOG(2) << "Bound |CfmServiceContext| Request";
}

void ServiceConnectionCfmAshImpl::BindPlatformServiceContextIfNeeded() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (remote_.is_bound()) {
    return;
  }

  auto pending_receiver = remote_.BindNewPipeAndPassReceiver();
  remote_.reset_on_disconnect();
  // Note: Bind the remote so calls can be queued
  CfmHotlineClient::Get()->WaitForServiceToBeAvailable(
      base::BindOnce(&ServiceConnectionCfmAshImpl::CfMContextServiceStarted,
                     weak_factory_.GetWeakPtr(), std::move(pending_receiver)));
}

void ServiceConnectionCfmAshImpl::CfMContextServiceStarted(
    mojo::PendingReceiver<mojom::CfmServiceContext> receiver,
    bool is_available) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!is_available) {
    LOG(WARNING) << kPlatformErrorMessage << "Service not available.";
    receiver.reset();
    return;
  }

  mojo::PlatformChannel channel;

  // Invite the Chromium OS service to the Chromium IPC network
  // Prepare a Mojo invitation to send through |platform_channel|.
  mojo::OutgoingInvitation invitation;
  // Include an initial Mojo pipe in the invitation.
  mojo::ScopedMessagePipeHandle pipe = invitation.AttachMessagePipe(0u);
  if (!mojo::core::GetConfiguration().is_broker_process) {
    invitation.set_extra_flags(MOJO_SEND_INVITATION_FLAG_SHARE_BROKER);
  }
  mojo::OutgoingInvitation::Send(std::move(invitation),
                                 base::kNullProcessHandle,
                                 channel.TakeLocalEndpoint());

  // Send the file descriptor for the other end of |platform_channel| to the
  // Cfm service daemon over D-Bus.
  CfmHotlineClient::Get()->BootstrapMojoConnection(
      channel.TakeRemoteEndpoint().TakePlatformHandle().TakeFD(),
      base::BindOnce(
          &ServiceConnectionCfmAshImpl::OnBootstrapMojoConnectionResponse,
          weak_factory_.GetWeakPtr(), std::move(receiver),
          std::move(pipe)));
}

void ServiceConnectionCfmAshImpl::OnBootstrapMojoConnectionResponse(
    mojo::PendingReceiver<mojom::CfmServiceContext> receiver,
    mojo::ScopedMessagePipeHandle context_remote_pipe,
    bool success) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!success) {
    LOG(WARNING) << kPlatformErrorMessage
                 << "BootstrapMojoConnection D-Bus call failed";
    receiver.reset();
    return;
  }

  MojoResult result = mojo::FuseMessagePipes(receiver.PassPipe(),
                                             std::move(context_remote_pipe));
  if (result != MOJO_RESULT_OK) {
    LOG(WARNING) << kPlatformErrorMessage << "Fusing message pipes failed.";
  } else {
    VLOG(2) << "Hotline Service Ready.";
  }
}

void ServiceConnectionCfmAshImpl::ProvideAdaptor(
    const std::string& interface_name,
    mojo::PendingRemote<mojom::CfmServiceAdaptor> adaptor_remote,
    ProvideAdaptorCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Only in-process callers may register service adaptors with the daemon.
  if (receiver_set_.current_context() == ContextType::kRestricted) {
    receiver_set_.ReportBadMessage(
        "Restricted CfmServiceContext cannot register service adaptors.");
    return;
  }

  BindPlatformServiceContextIfNeeded();

  // Wrap callback with default invoke to correctly report a failure in the
  // event of an unsuccessful bootstrap.
  remote_->ProvideAdaptor(
      std::move(interface_name), std::move(adaptor_remote),
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(callback), false));
}

void ServiceConnectionCfmAshImpl::RequestBindService(
    const std::string& interface_name,
    mojo::ScopedMessagePipeHandle receiver_pipe,
    RequestBindServiceCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (receiver_set_.current_context() == ContextType::kRestricted) {
    if (IsInternalOnlyInterface(interface_name)) {
      receiver_set_.ReportBadMessage(
          "Restricted CfmServiceContext cannot request internal service.");
      return;
    }

    if (!IsRestrictedInterfaceAllowed(interface_name)) {
      // Fail closed without terminating the renderer: the kiosk extension
      // updates independently of Chrome/ChromeOS and probes availability via
      // RequestBindService(), so ReportBadMessage() on version skew would cause
      // a restart loop. Returning false drops |receiver_pipe| locally.
      std::move(callback).Run(false);
      return;
    }
  }

  BindPlatformServiceContextIfNeeded();

  // Wrap callback with default invoke to correctly report a failure in the
  // event of an unsuccessful bootstrap.
  remote_->RequestBindService(
      std::move(interface_name), std::move(receiver_pipe),
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(callback), false));
}

void ServiceConnectionCfmAshImpl::OnMojoConnectionError() {
  // The lifecycle of connected clients is unimportant since this class
  // ultimately behaves like a one-off factory class
  VLOG(2) << "Connection to factory close received";
}

ServiceConnectionCfmAshImpl::ServiceConnectionCfmAshImpl() {
  DETACH_FROM_SEQUENCE(sequence_checker_);
  receiver_set_.set_disconnect_handler(
      base::BindRepeating(&ServiceConnectionCfmAshImpl::OnMojoConnectionError,
                          weak_factory_.GetWeakPtr()));
}

}  // namespace

}  // namespace cfm
}  // namespace ash

namespace chromeos {
namespace cfm {

ServiceConnection* ServiceConnection::GetInstanceForCurrentPlatform() {
  static base::NoDestructor<ash::cfm::ServiceConnectionCfmAshImpl>
      service_connection;
  return service_connection.get();
}

}  // namespace cfm
}  // namespace chromeos
