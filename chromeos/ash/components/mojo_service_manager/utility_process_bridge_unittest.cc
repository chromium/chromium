// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/components/mojo_service_manager/utility_process_bridge.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/notreached.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chromeos/ash/components/mojo_service_manager/connection.h"
#include "chromeos/ash/components/mojo_service_manager/fake_mojo_service_manager.h"
#include "chromeos/ash/components/mojo_service_manager/mojom/mojo_service_manager.mojom.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/cros_system_api/mojo/service_constants.h"

namespace ash::mojo_service_manager {
namespace {

namespace mojom = ::chromeos::mojo_service_manager::mojom;

constexpr char kVideoCaptureService[] =
    "video_capture.mojom.VideoCaptureService";

class FakeServiceProvider : public mojom::ServiceProvider {
 public:
  mojo::PendingRemote<mojom::ServiceProvider> BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  // Waits for a request and returns its message pipe.
  mojo::ScopedMessagePipeHandle WaitForRequest() {
    return request_future_.Take();
  }

  // mojom::ServiceProvider:
  void Request(mojom::ProcessIdentityPtr client_identity,
               mojo::ScopedMessagePipeHandle receiver) override {
    request_future_.SetValue(std::move(receiver));
  }

 private:
  base::test::TestFuture<mojo::ScopedMessagePipeHandle> request_future_;
  mojo::Receiver<mojom::ServiceProvider> receiver_{this};
};

class FakeServiceObserver : public mojom::ServiceObserver {
 public:
  mojo::PendingRemote<mojom::ServiceObserver> BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  // Waits for a service event and returns it.
  mojom::ServiceEventPtr WaitForEvent() { return event_future_.Take(); }

  // mojom::ServiceObserver:
  void OnServiceEvent(mojom::ServiceEventPtr event) override {
    event_future_.SetValue(std::move(event));
  }

 private:
  base::test::TestFuture<mojom::ServiceEventPtr> event_future_;
  mojo::Receiver<mojom::ServiceObserver> receiver_{this};
};

// A service manager that only keeps the observers added to it.
class ObserverKeepingServiceManager : public mojom::ServiceManager {
 public:
  // Replaces FakeMojoServiceManager as the service manager.
  ObserverKeepingServiceManager() {
    ResetServiceManagerConnection();
    SetServiceManagerRemoteForTesting(receiver_.BindNewPipeAndPassRemote());
  }
  ~ObserverKeepingServiceManager() override { ResetServiceManagerConnection(); }

  // Waits for an observer and returns it.
  mojo::Remote<mojom::ServiceObserver> WaitForObserver() {
    return mojo::Remote<mojom::ServiceObserver>(observer_future_.Take());
  }

  // mojom::ServiceManager:
  void Register(
      const std::string& service_name,
      mojo::PendingRemote<mojom::ServiceProvider> service_provider) override {
    NOTREACHED();
  }
  void Request(const std::string& service_name,
               std::optional<base::TimeDelta> timeout,
               mojo::ScopedMessagePipeHandle receiver) override {
    NOTREACHED();
  }
  void Query(const std::string& service_name, QueryCallback callback) override {
    NOTREACHED();
  }
  void AddServiceObserver(
      mojo::PendingRemote<mojom::ServiceObserver> observer) override {
    observer_future_.SetValue(std::move(observer));
  }

 private:
  base::test::TestFuture<mojo::PendingRemote<mojom::ServiceObserver>>
      observer_future_;
  mojo::Receiver<mojom::ServiceManager> receiver_{this};
};

class UtilityProcessBridgeTest : public testing::Test {
 protected:
  // Connects to the bridge as the video capture utility process does.
  mojo::Remote<mojom::ServiceManager> ConnectToBridge() {
    mojo::Remote<mojom::ServiceManager> remote;
    EstablishUtilityProcessBridge(kVideoCaptureService,
                                  remote.BindNewPipeAndPassReceiver());
    return remote;
  }

  // Queries `service_name` without going through the bridge.
  mojom::ErrorOrServiceStatePtr QueryDirectly(const std::string& service_name) {
    base::test::TestFuture<mojom::ErrorOrServiceStatePtr> future;
    GetServiceManagerProxy()->Query(service_name, future.GetCallback());
    return future.Take();
  }

  // Returns whether `service_name` ever reached the service manager. The fake
  // returns an error when querying a service it has never seen.
  bool ReachedServiceManager(const std::string& service_name) {
    return QueryDirectly(service_name)->is_state();
  }

  base::test::TaskEnvironment task_environment_;
  FakeMojoServiceManager fake_service_manager_;
};

TEST_F(UtilityProcessBridgeTest, ForwardsRegisterOfAllowedService) {
  mojo::Remote<mojom::ServiceManager> bridge = ConnectToBridge();
  FakeServiceProvider provider;
  bridge->Register(chromeos::mojo_services::kVideoCaptureDeviceInfoMonitor,
                   provider.BindNewPipeAndPassRemote());
  bridge.FlushForTesting();
  EXPECT_TRUE(bridge.is_connected());

  mojom::ErrorOrServiceStatePtr result =
      QueryDirectly(chromeos::mojo_services::kVideoCaptureDeviceInfoMonitor);
  ASSERT_TRUE(result->is_state());
  EXPECT_TRUE(result->get_state()->is_registered_state());
}

TEST_F(UtilityProcessBridgeTest, ForwardsRequestAndQueryOfAllowedServices) {
  mojo::Remote<mojom::ServiceManager> bridge = ConnectToBridge();
  for (const char* service_name :
       {chromeos::mojo_services::kCrosCameraService,
        chromeos::mojo_services::kCrosDocumentScanner,
        chromeos::mojo_services::kCrosSystemEventMonitor}) {
    SCOPED_TRACE(service_name);
    FakeServiceProvider provider;
    GetServiceManagerProxy()->Register(service_name,
                                       provider.BindNewPipeAndPassRemote());

    mojo::MessagePipe pipe;
    bridge->Request(service_name, std::nullopt, std::move(pipe.handle0));
    EXPECT_TRUE(provider.WaitForRequest().is_valid());

    base::test::TestFuture<mojom::ErrorOrServiceStatePtr> query_future;
    bridge->Query(service_name, query_future.GetCallback());
    mojom::ErrorOrServiceStatePtr result = query_future.Take();
    ASSERT_TRUE(result->is_state());
    EXPECT_TRUE(result->get_state()->is_registered_state());

    EXPECT_TRUE(bridge.is_connected());
  }
}

TEST_F(UtilityProcessBridgeTest, ForwardsServiceEventsOfAllowedServices) {
  mojo::Remote<mojom::ServiceManager> bridge = ConnectToBridge();
  FakeServiceObserver observer;
  bridge->AddServiceObserver(observer.BindNewPipeAndPassRemote());
  bridge.FlushForTesting();

  for (const char* service_name :
       {chromeos::mojo_services::kCrosCameraService,
        chromeos::mojo_services::kCrosDocumentScanner,
        chromeos::mojo_services::kCrosSystemEventMonitor}) {
    SCOPED_TRACE(service_name);
    auto provider = std::make_unique<FakeServiceProvider>();
    GetServiceManagerProxy()->Register(service_name,
                                       provider->BindNewPipeAndPassRemote());
    mojom::ServiceEventPtr event = observer.WaitForEvent();
    EXPECT_EQ(event->type, mojom::ServiceEvent::Type::kRegistered);
    EXPECT_EQ(event->service_name, service_name);

    provider.reset();
    event = observer.WaitForEvent();
    EXPECT_EQ(event->type, mojom::ServiceEvent::Type::kUnRegistered);
    EXPECT_EQ(event->service_name, service_name);
  }
  EXPECT_TRUE(bridge.is_connected());
}

TEST_F(UtilityProcessBridgeTest, DropsServiceEventsOfDisallowedServices) {
  mojo::Remote<mojom::ServiceManager> bridge = ConnectToBridge();
  FakeServiceObserver observer;
  bridge->AddServiceObserver(observer.BindNewPipeAndPassRemote());
  bridge.FlushForTesting();

  FakeServiceProvider healthd_provider;
  GetServiceManagerProxy()->Register(
      chromeos::mojo_services::kCrosHealthdProbe,
      healthd_provider.BindNewPipeAndPassRemote());
  // Allowed to be registered, but not requested.
  FakeServiceProvider monitor_provider;
  GetServiceManagerProxy()->Register(
      chromeos::mojo_services::kVideoCaptureDeviceInfoMonitor,
      monitor_provider.BindNewPipeAndPassRemote());
  FakeServiceProvider camera_provider;
  GetServiceManagerProxy()->Register(
      chromeos::mojo_services::kCrosCameraService,
      camera_provider.BindNewPipeAndPassRemote());

  // Events arrive in order. So if the first event is of kCrosCameraService,
  // the events of the services above were dropped.
  EXPECT_EQ(observer.WaitForEvent()->service_name,
            chromeos::mojo_services::kCrosCameraService);
  EXPECT_TRUE(bridge.is_connected());
}

TEST_F(UtilityProcessBridgeTest, RemovesObserverFilterWhenObserverCloses) {
  ObserverKeepingServiceManager service_manager;
  mojo::Remote<mojom::ServiceManager> bridge = ConnectToBridge();
  auto observer = std::make_unique<FakeServiceObserver>();
  bridge->AddServiceObserver(observer->BindNewPipeAndPassRemote());
  mojo::Remote<mojom::ServiceObserver> filter =
      service_manager.WaitForObserver();
  base::test::TestFuture<void> filter_closed;
  filter.set_disconnect_handler(filter_closed.GetCallback());

  // The utility process closes its observer.
  observer.reset();
  EXPECT_TRUE(filter_closed.Wait());
  EXPECT_TRUE(bridge.is_connected());
}

TEST_F(UtilityProcessBridgeTest, RejectsRegisterOfDisallowedServices) {
  for (const char* service_name :
       {chromeos::mojo_services::kChromiumArcBridgeHost,
        chromeos::mojo_services::kCrosCameraHalDispatcher,
        chromeos::mojo_services::kCrosJpegAccelerator,
        // Allowed to be requested, but not registered.
        chromeos::mojo_services::kCrosCameraService,
        chromeos::mojo_services::kCrosSystemEventMonitor}) {
    SCOPED_TRACE(service_name);
    mojo::Remote<mojom::ServiceManager> bridge = ConnectToBridge();
    mojo::test::BadMessageObserver bad_message_observer;
    FakeServiceProvider provider;
    bridge->Register(service_name, provider.BindNewPipeAndPassRemote());
    bridge.FlushForTesting();

    ASSERT_TRUE(bad_message_observer.got_bad_message());
    EXPECT_THAT(bad_message_observer.WaitForBadMessage(),
                testing::HasSubstr(service_name));
    EXPECT_FALSE(bridge.is_connected());
    EXPECT_FALSE(ReachedServiceManager(service_name));
  }
}

TEST_F(UtilityProcessBridgeTest, RejectsRequestOfDisallowedServices) {
  for (const char* service_name :
       {chromeos::mojo_services::kCrosHealthdProbe,
        // Allowed to be registered, but not requested.
        chromeos::mojo_services::kVideoCaptureDeviceInfoMonitor}) {
    SCOPED_TRACE(service_name);
    mojo::Remote<mojom::ServiceManager> bridge = ConnectToBridge();
    mojo::test::BadMessageObserver bad_message_observer;
    mojo::MessagePipe pipe;
    bridge->Request(service_name, std::nullopt, std::move(pipe.handle0));
    bridge.FlushForTesting();

    ASSERT_TRUE(bad_message_observer.got_bad_message());
    EXPECT_THAT(bad_message_observer.WaitForBadMessage(),
                testing::HasSubstr(service_name));
    EXPECT_FALSE(bridge.is_connected());
    EXPECT_FALSE(ReachedServiceManager(service_name));
  }
}

TEST_F(UtilityProcessBridgeTest, RejectsQueryOfDisallowedServices) {
  for (const char* service_name :
       {chromeos::mojo_services::kCrosHealthdProbe,
        // Allowed to be registered, but not requested.
        chromeos::mojo_services::kVideoCaptureDeviceInfoMonitor}) {
    SCOPED_TRACE(service_name);
    mojo::Remote<mojom::ServiceManager> bridge = ConnectToBridge();
    mojo::test::BadMessageObserver bad_message_observer;
    base::test::TestFuture<mojom::ErrorOrServiceStatePtr> query_future;
    bridge->Query(service_name, query_future.GetCallback());
    bridge.FlushForTesting();

    ASSERT_TRUE(bad_message_observer.got_bad_message());
    EXPECT_THAT(bad_message_observer.WaitForBadMessage(),
                testing::HasSubstr(service_name));
    EXPECT_FALSE(bridge.is_connected());
    EXPECT_FALSE(query_future.IsReady());
  }
}

}  // namespace
}  // namespace ash::mojo_service_manager
