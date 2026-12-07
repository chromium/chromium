// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "chromeos/ash/components/chromebox_for_meetings/features.h"
#include "chromeos/ash/components/dbus/chromebox_for_meetings/cfm_hotline_client.h"
#include "chromeos/ash/components/dbus/chromebox_for_meetings/fake_cfm_hotline_client.h"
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
#include "dbus/object_proxy.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash::cfm {
namespace {

namespace mojom = ::chromeos::cfm::mojom;

constexpr auto kInternalOnlyInterfaces = std::to_array<std::string_view>({
    mojom::MeetDevicesInfo::Name_,
    mojom::CfmBrowser::Name_,
    mojom::MeetDevicesDiagnostics::Name_,
    ::ash::cfm::mojom::MeetBrowser::Name_,
    mojom::MeetDevicesLogger::Name_,
    ::ash::cfm::mojom::DataAggregator::Name_,
});

class FakeCfmServiceAdaptor : public mojom::CfmServiceAdaptor {
 public:
  void OnBindService(mojo::ScopedMessagePipeHandle receiver_pipe) override {}
};

// A |CfmHotlineClient| that never reports the hotline daemon as available so
// that requests forwarded to the daemon stay queued for the duration of the
// test.
class StalledCfmHotlineClient : public FakeCfmHotlineClient {
 public:
  void WaitForServiceToBeAvailable(
      dbus::ObjectProxy::WaitForServiceToBeAvailableCallback callback)
      override {
    pending_callbacks_.push_back(std::move(callback));
  }

 private:
  std::vector<dbus::ObjectProxy::WaitForServiceToBeAvailableCallback>
      pending_callbacks_;
};

class ServiceConnectionCfmAshTest : public testing::Test {
 public:
  ServiceConnectionCfmAshTest() = default;
  ServiceConnectionCfmAshTest(const ServiceConnectionCfmAshTest&) = delete;
  ServiceConnectionCfmAshTest& operator=(const ServiceConnectionCfmAshTest&) =
      delete;

  void SetUp() override {
    feature_list_.InitWithFeatures(
        {features::kMojoServices, features::kXuControls}, {});
    // Registers itself as the global instance; deleted by
    // |CfmHotlineClient::Shutdown()|.
    new StalledCfmHotlineClient();
    ::chromeos::cfm::ServiceConnection::UseFakeServiceConnectionForTesting(
        nullptr);
  }

  void TearDown() override { CfmHotlineClient::Shutdown(); }

 protected:
  using PendingResult =
      scoped_refptr<base::RefCountedData<std::optional<bool>>>;

  struct PendingBind {
    mojo::ScopedMessagePipeHandle client_pipe;
    PendingResult result;
  };

  mojo::Remote<mojom::CfmServiceContext> BindContext(bool restricted) {
    mojo::Remote<mojom::CfmServiceContext> context;
    auto* connection = ::chromeos::cfm::ServiceConnection::GetInstance();
    if (restricted) {
      connection->BindRestrictedServiceContext(
          context.BindNewPipeAndPassReceiver());
    } else {
      connection->BindServiceContext(context.BindNewPipeAndPassReceiver());
    }
    return context;
  }

  PendingBind SendBindRequest(mojo::Remote<mojom::CfmServiceContext>& context,
                              std::string_view interface_name) {
    mojo::MessagePipe pipe;
    auto result =
        base::MakeRefCounted<base::RefCountedData<std::optional<bool>>>();
    context->RequestBindService(
        std::string(interface_name), std::move(pipe.handle0),
        base::BindLambdaForTesting(
            [result](bool success) { result->data = success; }));
    return {std::move(pipe.handle1), std::move(result)};
  }

  void ExpectRequestsForwarded(mojo::Remote<mojom::CfmServiceContext>& context,
                               base::span<const std::string_view> interfaces) {
    mojo::test::BadMessageObserver bad_message_observer;
    std::vector<PendingBind> pending;
    pending.reserve(interfaces.size());
    for (std::string_view interface_name : interfaces) {
      pending.push_back(SendBindRequest(context, interface_name));
    }

    context.FlushForTesting();
    EXPECT_FALSE(bad_message_observer.got_bad_message());
    EXPECT_TRUE(context.is_connected());
    for (size_t i = 0; i < interfaces.size(); ++i) {
      SCOPED_TRACE(interfaces[i]);
      EXPECT_FALSE(pending[i].result->data.has_value());
    }
  }

  void ExpectRequestRejectedWithFalse(
      mojo::Remote<mojom::CfmServiceContext>& context,
      std::string_view interface_name) {
    mojo::test::BadMessageObserver bad_message_observer;
    mojo::MessagePipe pipe;
    base::test::TestFuture<bool> result;
    context->RequestBindService(std::string(interface_name),
                                std::move(pipe.handle0), result.GetCallback());

    EXPECT_FALSE(result.Get());
    EXPECT_FALSE(bad_message_observer.got_bad_message());
    EXPECT_TRUE(context.is_connected());
    EXPECT_TRUE(pipe.handle1->QuerySignalsState().peer_closed());
  }

  base::test::ScopedFeatureList feature_list_;
  base::test::TaskEnvironment task_environment_;
};

// Adaptor registration is only forwarded to the daemon for contexts bound via
// |BindServiceContext|; contexts bound via |BindRestrictedServiceContext| may
// request allowlisted services, while calls to |ProvideAdaptor| are reported as
// bad Mojo messages.
TEST_F(ServiceConnectionCfmAshTest, ProvideAdaptorRequiresFullServiceContext) {
  mojo::test::BadMessageObserver bad_message_observer;
  auto* service_connection = ::chromeos::cfm::ServiceConnection::GetInstance();

  mojo::Remote<mojom::CfmServiceContext> restricted_context;
  service_connection->BindRestrictedServiceContext(
      restricted_context.BindNewPipeAndPassReceiver());

  mojo::Remote<mojom::CfmServiceContext> full_context;
  service_connection->BindServiceContext(
      full_context.BindNewPipeAndPassReceiver());

  // Allowlisted service bind requests on a restricted context are forwarded to
  // the daemon, so the response stays pending while the daemon is unavailable.
  mojo::MessagePipe pipe;
  auto bind_result = std::make_shared<std::optional<bool>>();
  restricted_context->RequestBindService(
      mojom::ExternalDisplayBrightness::Name_, std::move(pipe.handle0),
      base::BindLambdaForTesting(
          [bind_result](bool success) { *bind_result = success; }));

  // Adaptor registration on a full context is forwarded to the daemon, so the
  // response stays pending while the daemon is unavailable.
  FakeCfmServiceAdaptor full_adaptor;
  mojo::Receiver<mojom::CfmServiceAdaptor> full_adaptor_receiver(&full_adaptor);
  auto full_result = std::make_shared<std::optional<bool>>();
  full_context->ProvideAdaptor(
      "foo.mojom.Foo", full_adaptor_receiver.BindNewPipeAndPassRemote(),
      base::BindLambdaForTesting(
          [full_result](bool success) { *full_result = success; }));

  // Flush both remotes to verify legitimate requests are dispatched without
  // reporting a bad message or completing locally.
  restricted_context.FlushForTesting();
  full_context.FlushForTesting();

  EXPECT_FALSE(bad_message_observer.got_bad_message());
  EXPECT_FALSE(bind_result->has_value());
  EXPECT_FALSE(full_result->has_value());
  EXPECT_TRUE(restricted_context.is_connected());
  EXPECT_TRUE(full_context.is_connected());

  // Adaptor registration on a restricted context reports a bad Mojo message
  // and disconnects that receiver instead of forwarding to the daemon.
  base::RunLoop disconnect_loop;
  restricted_context.set_disconnect_handler(disconnect_loop.QuitClosure());

  FakeCfmServiceAdaptor restricted_adaptor;
  mojo::Receiver<mojom::CfmServiceAdaptor> restricted_adaptor_receiver(
      &restricted_adaptor);
  auto restricted_result = std::make_shared<std::optional<bool>>();
  restricted_context->ProvideAdaptor(
      "foo.mojom.Foo", restricted_adaptor_receiver.BindNewPipeAndPassRemote(),
      base::BindLambdaForTesting(
          [restricted_result](bool success) { *restricted_result = success; }));

  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "Restricted CfmServiceContext cannot register service adaptors.");
  disconnect_loop.Run();

  EXPECT_FALSE(restricted_result->has_value());
  EXPECT_FALSE(restricted_context.is_connected());

  // The rejected receiver leaves other connected contexts unaffected.
  full_context.FlushForTesting();
  EXPECT_TRUE(full_context.is_connected());
  EXPECT_FALSE(full_result->has_value());
}

TEST_F(ServiceConnectionCfmAshTest,
       RequestBindServiceAllowsAllowlistedInterfacesOnRestrictedContext) {
  auto restricted_context = BindContext(/*restricted=*/true);
  constexpr auto kAllowedInterfaces = std::to_array<std::string_view>({
      mojom::ExternalDisplayBrightness::Name_,
      ::ash::cfm::mojom::HotrodStatus::Name_,
      ::ash::cfm::mojom::XuCamera::Name_,
      "chromeos.cfm.mojom.MeetCamera",
      "chromeos.cfm.mojom.Scaler",
  });
  ExpectRequestsForwarded(restricted_context, kAllowedInterfaces);
}

TEST_F(ServiceConnectionCfmAshTest,
       RequestBindServiceReportsBadMessageForInternalInterfacesOnRestricted) {
  auto full_context = BindContext(/*restricted=*/false);

  for (std::string_view interface_name : kInternalOnlyInterfaces) {
    SCOPED_TRACE(interface_name);
    mojo::test::BadMessageObserver bad_message_observer;
    auto restricted_context = BindContext(/*restricted=*/true);

    base::RunLoop disconnect_loop;
    restricted_context.set_disconnect_handler(disconnect_loop.QuitClosure());

    PendingBind bind = SendBindRequest(restricted_context, interface_name);

    EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
              "Restricted CfmServiceContext cannot request internal service.");
    disconnect_loop.Run();

    EXPECT_FALSE(bind.result->data.has_value());
    EXPECT_FALSE(restricted_context.is_connected());
    EXPECT_TRUE(bind.client_pipe->QuerySignalsState().peer_closed());
  }

  // Rejected restricted receivers leave in-process contexts unaffected.
  full_context.FlushForTesting();
  EXPECT_TRUE(full_context.is_connected());
}

TEST_F(ServiceConnectionCfmAshTest,
       RequestBindServiceReturnsFalseForUnknownInterfacesOnRestrictedContext) {
  auto restricted_context = BindContext(/*restricted=*/true);
  constexpr auto kUnknownInterfaces = std::to_array<std::string_view>({
      "chromeos.cfm.mojom.CfmNetworkSettings",
      "foo.mojom.Unknown",
      "",
  });
  for (std::string_view interface_name : kUnknownInterfaces) {
    SCOPED_TRACE(interface_name);
    ExpectRequestRejectedWithFalse(restricted_context, interface_name);
  }
}

TEST_F(ServiceConnectionCfmAshTest,
       RequestBindServiceAllowsInternalInterfacesOnFullContext) {
  auto full_context = BindContext(/*restricted=*/false);
  ExpectRequestsForwarded(full_context, kInternalOnlyInterfaces);
  ExpectRequestsForwarded(
      full_context, std::to_array<std::string_view>({"foo.mojom.Internal"}));
}

TEST_F(ServiceConnectionCfmAshTest,
       RequestBindServiceReturnsFalseForXuCameraWhenFeatureDisabled) {
  base::test::ScopedFeatureList disable_xu_controls;
  disable_xu_controls.InitAndDisableFeature(features::kXuControls);

  auto restricted_context = BindContext(/*restricted=*/true);
  auto full_context = BindContext(/*restricted=*/false);

  ExpectRequestRejectedWithFalse(restricted_context,
                                 ::ash::cfm::mojom::XuCamera::Name_);
  ExpectRequestsForwarded(
      full_context,
      std::to_array<std::string_view>({::ash::cfm::mojom::XuCamera::Name_}));
}

}  // namespace
}  // namespace ash::cfm
