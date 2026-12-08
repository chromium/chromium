// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/media/midi_host.h"

#include <stddef.h>
#include <stdint.h>

#include "base/containers/to_vector.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "content/browser/security/cpsp/child_process_security_policy_impl.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_permission_manager.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_renderer_host.h"
#include "media/midi/midi_manager.h"
#include "media/midi/midi_service.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/permissions/permission_utils.h"

namespace content {
namespace {

using blink::PermissionType;
using blink::mojom::PermissionStatus;
using midi::mojom::PortState;

const uint8_t kNoteOn[] = {0x90, 0x3c, 0x7f};
const uint8_t kSysEx[] = {0xf0, 0x7e, 0xf7};
const uint8_t kNoteOnAndSysEx[] = {0x90, 0x3c, 0x7f, 0xf0, 0x7e, 0xf7};

enum MidiEventType {
  DISPATCH_SEND_MIDI_DATA,
};

struct MidiEvent {
  MidiEvent(MidiEventType in_type,
            uint32_t in_port_index,
            const std::vector<uint8_t>& in_data,
            base::TimeTicks in_timestamp)
      : type(in_type),
        port_index(in_port_index),
        data(in_data),
        timestamp(in_timestamp) {}

  MidiEventType type;
  uint32_t port_index;
  std::vector<uint8_t> data;
  base::TimeTicks timestamp;
};

class FakeMidiManager : public midi::MidiManager {
 public:
  explicit FakeMidiManager(midi::MidiService* service) : MidiManager(service) {}

  FakeMidiManager(const FakeMidiManager&) = delete;
  FakeMidiManager& operator=(const FakeMidiManager&) = delete;

  ~FakeMidiManager() override = default;

  using midi::MidiManager::CompleteInitialization;
  using midi::MidiManager::GetClientCountForTesting;
  using midi::MidiManager::GetPendingClientCountForTesting;

  base::WeakPtr<FakeMidiManager> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

  // Sessions stay pending until the test completes the initialization.
  void StartInitialization() override {}

  void DispatchSendMidiData(midi::MidiManagerClient* client,
                            uint32_t port_index,
                            const std::vector<uint8_t>& data,
                            base::TimeTicks timestamp) override {
    events_.push_back(
        MidiEvent(DISPATCH_SEND_MIDI_DATA, port_index, data, timestamp));
  }
  std::vector<MidiEvent> events_;

  base::WeakPtrFactory<FakeMidiManager> weak_factory_{this};
};

class FakeMidiManagerFactory : public midi::MidiService::ManagerFactory {
 public:
  FakeMidiManagerFactory() {}

  FakeMidiManagerFactory(const FakeMidiManagerFactory&) = delete;
  FakeMidiManagerFactory& operator=(const FakeMidiManagerFactory&) = delete;

  ~FakeMidiManagerFactory() override = default;
  std::unique_ptr<midi::MidiManager> Create(
      midi::MidiService* service) override {
    std::unique_ptr<FakeMidiManager> manager =
        std::make_unique<FakeMidiManager>(service);
    manager_ = manager->GetWeakPtr();
    return manager;
  }

  base::WeakPtr<FakeMidiManagerFactory> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

  base::WeakPtr<FakeMidiManager> GetCreatedManager() { return manager_; }

 private:
  base::WeakPtr<FakeMidiManager> manager_;

  base::WeakPtrFactory<FakeMidiManagerFactory> weak_factory_{this};
};

class MidiHostForTesting : public MidiHost {
 public:
  MidiHostForTesting(ChildProcessId renderer_process_id,
                     midi::MidiService* midi_service)
      : MidiHost(renderer_process_id, midi_service) {
    SetHasMidiPermissionForTesting(true);
  }

  MidiHostForTesting(const MidiHostForTesting&) = delete;
  MidiHostForTesting& operator=(const MidiHostForTesting&) = delete;

  ~MidiHostForTesting() override {}

  using MidiHost::ObservePermissions;
};

class MidiSessionClientForTesting : public midi::mojom::MidiSessionClient {
 public:
  MidiSessionClientForTesting() = default;
  ~MidiSessionClientForTesting() override = default;

  void AddInputPort(midi::mojom::PortInfoPtr info) override {}
  void AddOutputPort(midi::mojom::PortInfoPtr info) override {}
  void SetInputPortState(uint32_t port, PortState state) override {}
  void SetOutputPortState(uint32_t port, PortState state) override {}
  void SessionStarted(midi::mojom::Result result) override {}
  void AcknowledgeSentData(uint32_t bytes) override {}
  void DataReceived(uint32_t port,
                    const std::vector<uint8_t>& data,
                    base::TimeTicks timestamp) override {
    ++received_count_;
  }
  size_t received_count_ = 0;
};

class MidiHostTest : public testing::Test {
 public:
  MidiHostTest() : data_(base::ToVector(kNoteOn)), port_id_(0) {
    browser_context_ = std::make_unique<TestBrowserContext>();
    rph_ = std::make_unique<MockRenderProcessHost>(browser_context_.get());
    std::unique_ptr<FakeMidiManagerFactory> factory =
        std::make_unique<FakeMidiManagerFactory>();
    factory_ = factory->GetWeakPtr();
    service_ = std::make_unique<midi::MidiService>(std::move(factory));
    host_ = std::make_unique<MidiHostForTesting>(rph_->GetID(), service_.get());
    mojo::PendingRemote<midi::mojom::MidiSessionClient> client_remote;
    mojo::MakeSelfOwnedReceiver(std::make_unique<MidiSessionClientForTesting>(),
                                client_remote.InitWithNewPipeAndPassReceiver());
    host_->StartSession(session_.BindNewPipeAndPassReceiver(),
                        std::move(client_remote));
  }

  MidiHostTest(const MidiHostTest&) = delete;
  MidiHostTest& operator=(const MidiHostTest&) = delete;

  ~MidiHostTest() override {
    session_.reset();
    service_->Shutdown();
    RunLoopUntilIdle();
  }

 protected:
  void AddOutputPort() {
    const std::string id = base::StringPrintf("i-can-%d", port_id_++);
    const std::string manufacturer("yukatan");
    const std::string name("doki-doki-pi-pine");
    const std::string version("3.14159265359");
    PortState state = PortState::CONNECTED;
    midi::mojom::PortInfo info(id, manufacturer, name, version, state);

    host_->AddOutputPort(info);
  }

  void OnSendData(uint32_t port) {
    host_->SendData(port, data_, base::TimeTicks());
  }

  size_t GetEventSize() const {
    if (!factory_->GetCreatedManager())
      return 0U;
    return factory_->GetCreatedManager()->events_.size();
  }

  void CheckSendEventAt(size_t at, uint32_t port) {
    base::WeakPtr<FakeMidiManager> manager = factory_->GetCreatedManager();
    ASSERT_TRUE(manager);
    EXPECT_EQ(DISPATCH_SEND_MIDI_DATA, manager->events_[at].type);
    EXPECT_EQ(port, manager->events_[at].port_index);
    EXPECT_EQ(data_, manager->events_[at].data);
    EXPECT_EQ(base::TimeTicks(), manager->events_[at].timestamp);
  }

  void RunLoopUntilIdle() {
    base::RunLoop run_loop;
    run_loop.RunUntilIdle();
  }

  int GetNumberOfBadMessages() { return rph_->bad_msg_count(); }

 private:
  BrowserTaskEnvironment task_environment_;
  std::unique_ptr<BrowserContext> browser_context_;
  std::unique_ptr<MockRenderProcessHost> rph_;

  std::vector<uint8_t> data_;
  int32_t port_id_;
  base::WeakPtr<FakeMidiManagerFactory> factory_;
  std::unique_ptr<midi::MidiService> service_;
  std::unique_ptr<MidiHostForTesting> host_;
  mojo::Remote<midi::mojom::MidiSession> session_;
};

// Runs a session for a document whose MIDI and SysEx statuses the test sets.
class MidiHostPermissionTest : public RenderViewHostTestHarness {
 public:
  void SetUp() override {
    RenderViewHostTestHarness::SetUp();
    NavigateAndCommit(GURL("https://example.test/"));
    auto manager = std::make_unique<testing::NiceMock<MockPermissionManager>>();
    ON_CALL(*manager, GetPermissionResultForCurrentDocument)
        .WillByDefault([this](const auto& descriptor, auto*, bool) {
          const bool sysex = blink::PermissionDescriptorToPermissionType(
                                 descriptor) == PermissionType::MIDI_SYSEX;
          return PermissionResult(sysex ? sysex_status_ : midi_status_);
        });
    static_cast<TestBrowserContext*>(browser_context())
        ->SetPermissionControllerDelegate(std::move(manager));
    auto factory = std::make_unique<FakeMidiManagerFactory>();
    factory_ = factory->GetWeakPtr();
    service_ = std::make_unique<midi::MidiService>(std::move(factory));
    host_ = std::make_unique<MidiHostForTesting>(process()->GetID(),
                                                 service_.get());
  }

  void TearDown() override {
    service_->Shutdown();
    host_.reset();
    RunPostedTasks();
    RenderViewHostTestHarness::TearDown();
  }

 protected:
  // Runs the tasks posted so far to the UI and then to the IO thread.
  void RunPostedTasks() {
    for (const auto& runner :
         {GetUIThreadTaskRunner({}), GetIOThreadTaskRunner({})}) {
      base::RunLoop run_loop;
      runner->PostTask(FROM_HERE, run_loop.QuitClosure());
      run_loop.Run();
    }
  }

  // Sets the statuses and notifies only the subscribers of `notified`.
  void SetStatuses(PermissionStatus midi,
                   PermissionStatus sysex,
                   PermissionType notified) {
    midi_status_ = midi;
    sysex_status_ = sysex;
    auto* subscriptions =
        browser_context()->GetPermissionControllerDelegate()->subscriptions();
    std::vector<base::OnceClosure> callbacks;
    for (PermissionController::SubscriptionsMap::iterator it(subscriptions);
         !it.IsAtEnd(); it.Advance()) {
      PermissionResultSubscription* subscription = it.GetCurrentValue();
      if (blink::PermissionDescriptorToPermissionType(
              subscription->permission_descriptor) == notified) {
        callbacks.push_back(base::BindOnce(
            subscription->callback,
            PermissionResult(notified == PermissionType::MIDI ? midi : sysex),
            /*ignore_status_override=*/false));
      }
    }
    for (auto& callback : callbacks) {
      std::move(callback).Run();
    }
    RunPostedTasks();
  }

  // Starts a session for the current statuses.
  void BindSession(bool complete_initialization = true) {
    ChildProcessSecurityPolicyImpl::GetInstance()->GrantSendMidiSysExMessage(
        process()->GetID().GetUnsafeValue());
    host_->ObservePermissions(main_rfh()->GetWeakDocumentPtr(), midi_status_,
                              sysex_status_);
    StartSession();
    if (complete_initialization && manager()) {
      manager()->CompleteInitialization(midi::mojom::Result::OK);
    }
  }

  void StartSession() {
    // Lets the permission observer start first.
    RunPostedTasks();
    host_->StartSession(session_.BindNewPipeAndPassReceiver(),
                        client_receiver_.BindNewPipeAndPassRemote());
    client_receiver_.set_disconnect_handler(
        base::BindLambdaForTesting([this] { client_connected_ = false; }));
    const midi::mojom::PortInfo info("id", "", "", "", PortState::CONNECTED);
    host_->AddInputPort(info);
    host_->AddOutputPort(info);
  }

  // Returns whether `data` from the device reached the page.
  bool Receive(base::span<const uint8_t> data) {
    const size_t received = client_.received_count_;
    host_->ReceiveMidiData(0, data, base::TimeTicks());
    client_receiver_.FlushForTesting();
    return client_.received_count_ > received;
  }

  // Returns whether `data` from the page reached the device.
  bool Send(base::span<const uint8_t> data) {
    const size_t sent = manager() ? manager()->events_.size() : 0u;
    host_->SendData(0, base::ToVector(data), base::TimeTicks());
    return manager() && manager()->events_.size() > sent;
  }

  // The service may delete the manager once the last session ends.
  FakeMidiManager* manager() { return factory_->GetCreatedManager().get(); }

  size_t GetSessionCount() {
    return manager() ? manager()->GetClientCountForTesting() +
                           manager()->GetPendingClientCountForTesting()
                     : 0u;
  }

  bool IsClientConnected() {
    client_receiver_.FlushForTesting();
    return client_connected_;
  }

  bool HasNoSubscriptions() {
    auto* subscriptions =
        browser_context()->GetPermissionControllerDelegate()->subscriptions();
    return !subscriptions || subscriptions->IsEmpty();
  }

  PermissionStatus midi_status_ = PermissionStatus::GRANTED;
  PermissionStatus sysex_status_ = PermissionStatus::GRANTED;
  base::WeakPtr<FakeMidiManagerFactory> factory_;
  std::unique_ptr<midi::MidiService> service_;
  std::unique_ptr<MidiHostForTesting> host_;
  mojo::Remote<midi::mojom::MidiSession> session_;

 private:
  MidiSessionClientForTesting client_;
  mojo::Receiver<midi::mojom::MidiSessionClient> client_receiver_{&client_};
  bool client_connected_ = true;
};

}  // namespace

// Test if sending data to out of range port is ignored.
TEST_F(MidiHostTest, OutputPortCheck) {
  // Only one output port is available.
  AddOutputPort();

  // Sending data to port 0 should be delivered.
  uint32_t port0 = 0;
  OnSendData(port0);
  RunLoopUntilIdle();
  EXPECT_EQ(1U, GetEventSize());
  CheckSendEventAt(0, port0);

  // Sending data to port 1 should not be delivered.
  uint32_t port1 = 1;
  OnSendData(port1);
  RunLoopUntilIdle();
  EXPECT_EQ(1U, GetEventSize());
  EXPECT_EQ(1, GetNumberOfBadMessages());

  // Two output ports are available from now on.
  AddOutputPort();

  // Sending data to port 0 and 1 should be delivered now.
  OnSendData(port0);
  OnSendData(port1);
  RunLoopUntilIdle();
  EXPECT_EQ(3U, GetEventSize());
  CheckSendEventAt(1, port0);
  CheckSendEventAt(2, port1);
}

// Revoking SysEx stops SysEx traffic in both directions, and nothing else.
TEST_F(MidiHostPermissionTest, RevokingSysExStopsSysExTraffic) {
  BindSession();
  EXPECT_TRUE(Receive(kSysEx));
  EXPECT_TRUE(Send(kSysEx));
  SetStatuses(PermissionStatus::GRANTED, PermissionStatus::DENIED,
              PermissionType::MIDI_SYSEX);
  EXPECT_FALSE(Receive(kSysEx));
  EXPECT_FALSE(Send(kSysEx));
  EXPECT_FALSE(Send(kNoteOnAndSysEx));
  EXPECT_TRUE(Receive(kNoteOn));
  EXPECT_TRUE(Send(kNoteOn));
  EXPECT_EQ(1u, GetSessionCount());
  EXPECT_EQ(0, process()->bad_msg_count());
}

// Revoking MIDI alone stops all traffic and ends the session with the MIDI
// service, while the client pipe of the started session stays open.
TEST_F(MidiHostPermissionTest, RevokingMidiStopsTrafficAndEndsSession) {
  BindSession();
  SetStatuses(PermissionStatus::DENIED, PermissionStatus::GRANTED,
              PermissionType::MIDI);
  EXPECT_EQ(0u, GetSessionCount());
  EXPECT_TRUE(HasNoSubscriptions());
  EXPECT_TRUE(base::test::RunUntil([&] { return !session_.is_connected(); }));
  EXPECT_TRUE(IsClientConnected());
  EXPECT_FALSE(Receive(kNoteOn));
  EXPECT_FALSE(Send(kNoteOn));
  EXPECT_EQ(0, process()->bad_msg_count());
}

// Chrome tells only SysEx subscribers about its shared MIDI setting.
TEST_F(MidiHostPermissionTest, SysExSettingChangeAlsoRevokesMidi) {
  BindSession();
  SetStatuses(PermissionStatus::ASK, PermissionStatus::ASK,
              PermissionType::MIDI_SYSEX);
  EXPECT_EQ(0u, GetSessionCount());
  EXPECT_FALSE(Receive(kNoteOn));
}

// A revocation that lands before the observer subscribes still applies.
TEST_F(MidiHostPermissionTest, RevocationBeforeObservationApplies) {
  host_->ObservePermissions(main_rfh()->GetWeakDocumentPtr(),
                            PermissionStatus::GRANTED,
                            PermissionStatus::GRANTED);
  midi_status_ = sysex_status_ = PermissionStatus::DENIED;
  StartSession();
  EXPECT_FALSE(IsClientConnected());
  EXPECT_TRUE(HasNoSubscriptions());
}

// Revoking MIDI fails a session that has not started yet.
TEST_F(MidiHostPermissionTest, RevokingMidiFailsPendingSession) {
  BindSession(/*complete_initialization=*/false);
  EXPECT_EQ(1u, GetSessionCount());
  SetStatuses(PermissionStatus::DENIED, PermissionStatus::DENIED,
              PermissionType::MIDI);
  EXPECT_EQ(0u, GetSessionCount());
  EXPECT_TRUE(base::test::RunUntil([&] { return !session_.is_connected(); }));
  EXPECT_FALSE(IsClientConnected());
}

// A document without granted statuses gets no session and no traffic.
TEST_F(MidiHostPermissionTest, SessionWithoutGrantedStatusIsBlocked) {
  midi_status_ = sysex_status_ = PermissionStatus::ASK;
  BindSession();
  EXPECT_FALSE(IsClientConnected());
  EXPECT_FALSE(Receive(kNoteOn));
  EXPECT_FALSE(Send(kSysEx));
  EXPECT_EQ(0, process()->bad_msg_count());
}

// Data that the process may not send is still a bad message.
TEST_F(MidiHostPermissionTest, DataWithoutAnyGrantIsBadMessage) {
  host_->ObservePermissions(main_rfh()->GetWeakDocumentPtr(),
                            PermissionStatus::DENIED, PermissionStatus::DENIED);
  StartSession();
  EXPECT_FALSE(Send(kSysEx));
  EXPECT_EQ(1, process()->bad_msg_count());
}

// MIDI access that came with SysEx ends once neither is granted.
TEST_F(MidiHostPermissionTest, SysExGrantImpliesMidi) {
  midi_status_ = PermissionStatus::DENIED;
  BindSession();
  EXPECT_TRUE(Receive(kNoteOn));
  EXPECT_TRUE(Send(kNoteOn));
  SetStatuses(PermissionStatus::GRANTED, PermissionStatus::DENIED,
              PermissionType::MIDI_SYSEX);
  EXPECT_FALSE(Receive(kSysEx));
  EXPECT_TRUE(Receive(kNoteOn));
  SetStatuses(PermissionStatus::DENIED, PermissionStatus::ASK,
              PermissionType::MIDI_SYSEX);
  EXPECT_EQ(0u, GetSessionCount());
  EXPECT_FALSE(Receive(kNoteOn));
}

// Android WebView reports ASK for SysEx while it grants SysEx on request.
TEST_F(MidiHostPermissionTest, SysExGrantedOnRequestWithAskStatus) {
  base::test::ScopedFeatureList features;
  features.InitAndDisableFeature(blink::features::kBlockMidiByDefault);
  sysex_status_ = PermissionStatus::ASK;
  BindSession();
  EXPECT_TRUE(Receive(kSysEx));
  EXPECT_TRUE(Send(kSysEx));
}

}  // namespace content
