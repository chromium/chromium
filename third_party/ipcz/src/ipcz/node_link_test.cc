// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ipcz/node_link.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "ipcz/driver_memory.h"
#include "ipcz/driver_transport.h"
#include "ipcz/features.h"
#include "ipcz/ipcz.h"
#include "ipcz/link_side.h"
#include "ipcz/link_type.h"
#include "ipcz/message.h"
#include "ipcz/node_link_memory.h"
#include "ipcz/node_messages.h"
#include "ipcz/parcel.h"
#include "ipcz/remote_router_link.h"
#include "ipcz/router.h"
#include "ipcz/sublink_id.h"
#include "reference_drivers/sync_reference_driver.h"
#include "test/test_transport_listener.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/base/macros.h"
#include "third_party/abseil-cpp/absl/types/span.h"
#include "util/ref_counted.h"

namespace ipcz {
namespace {

const IpczDriver& GetDriver() {
  return reference_drivers::GetSyncReferenceDriver();
}

std::pair<Ref<NodeLink>, Ref<NodeLink>> LinkNodesWithoutActivation(
    Ref<Node> broker,
    Ref<Node> non_broker,
    std::optional<DriverTransport::Pair> transports = std::nullopt) {
  auto [transport0, transport1] =
      transports ? std::move(*transports)
                 : DriverTransport::CreatePair(GetDriver());

  DriverMemoryWithMapping buffer = NodeLinkMemory::AllocateMemory(GetDriver());
  ABSL_ASSERT(buffer.mapping.is_valid());

  const NodeName non_broker_name = broker->GenerateRandomName();
  auto link0 = NodeLink::CreateInactive(
      broker, LinkSide::kA, broker->GetAssignedName(), non_broker_name,
      Node::Type::kNormal, 0, non_broker->features(), std::move(transport0),
      NodeLinkMemory::Create(broker, LinkSide::kA, non_broker->features(),
                             std::move(buffer.mapping)));
  auto link1 = NodeLink::CreateInactive(
      non_broker, LinkSide::kB, non_broker_name, broker->GetAssignedName(),
      Node::Type::kNormal, 0, broker->features(), std::move(transport1),
      NodeLinkMemory::Create(non_broker, LinkSide::kB, broker->features(),
                             buffer.memory.Map()));
  return {link0, link1};
}

std::pair<Ref<NodeLink>, Ref<NodeLink>> LinkNodes(
    Ref<Node> broker,
    Ref<Node> non_broker,
    std::optional<DriverTransport::Pair> transports = std::nullopt) {
  auto [link0, link1] =
      LinkNodesWithoutActivation(broker, non_broker, std::move(transports));
  link0->Activate();
  link1->Activate();
  return {link0, link1};
}

std::pair<Ref<NodeLink>, Ref<NodeLink>> LinkBrokers(Ref<Node> broker0,
                                                    Ref<Node> broker1) {
  IpczDriverHandle handle0, handle1;
  EXPECT_EQ(IPCZ_RESULT_OK,
            GetDriver().CreateTransports(
                IPCZ_INVALID_DRIVER_HANDLE, IPCZ_INVALID_DRIVER_HANDLE,
                IPCZ_NO_FLAGS, nullptr, &handle0, &handle1));

  auto transport0 =
      MakeRefCounted<DriverTransport>(DriverObject(GetDriver(), handle0));
  auto transport1 =
      MakeRefCounted<DriverTransport>(DriverObject(GetDriver(), handle1));

  DriverMemoryWithMapping buffer = NodeLinkMemory::AllocateMemory(GetDriver());
  ABSL_ASSERT(buffer.mapping.is_valid());

  auto link0 = NodeLink::CreateInactive(
      broker0, LinkSide::kA, broker0->GetAssignedName(),
      broker1->GetAssignedName(), Node::Type::kBroker, 0, broker1->features(),
      transport0,
      NodeLinkMemory::Create(broker0, LinkSide::kA, broker1->features(),
                             std::move(buffer.mapping)));
  auto link1 = NodeLink::CreateInactive(
      broker1, LinkSide::kB, broker1->GetAssignedName(),
      broker0->GetAssignedName(), Node::Type::kBroker, 0, broker0->features(),
      transport1,
      NodeLinkMemory::Create(broker1, LinkSide::kB, broker0->features(),
                             buffer.memory.Map()));
  broker0->AddConnection(broker1->GetAssignedName(),
                         {.link = link0, .broker = link0});
  broker1->AddConnection(broker0->GetAssignedName(),
                         {.link = link1, .broker = link1});
  link0->Activate();
  link1->Activate();
  return {link0, link1};
}

std::pair<Ref<Router>, Ref<Router>> AttachRouters(Ref<NodeLink> link0,
                                                  Ref<NodeLink> link1) {
  auto router0 = MakeRefCounted<Router>();
  auto router1 = MakeRefCounted<Router>();
  FragmentRef<RouterLinkState> link_state =
      link0->memory().GetInitialRouterLinkState(0);
  router0->SetOutwardLink(link0->AddRemoteRouterLink(
      SublinkId(0), link_state, LinkType::kCentral, LinkSide::kA, router0));
  router1->SetOutwardLink(link1->AddRemoteRouterLink(
      SublinkId(0), link_state, LinkType::kCentral, LinkSide::kB, router1));
  link_state->status = RouterLinkState::kStable;
  EXPECT_FALSE(router1->IsPeerClosed());
  EXPECT_FALSE(router0->IsPeerClosed());
  return {router0, router1};
}

using NodeLinkTest = testing::Test;

TEST_F(NodeLinkTest, BasicTransmission) {
  Ref<Node> node0 = MakeRefCounted<Node>(Node::Type::kBroker, GetDriver());
  Ref<Node> node1 = MakeRefCounted<Node>(Node::Type::kNormal, GetDriver());

  auto [link0, link1] = LinkNodes(node0, node1);
  auto [router0, router1] = AttachRouters(link0, link1);

  EXPECT_FALSE(router1->IsPeerClosed());
  router0->CloseRoute();
  EXPECT_TRUE(router1->IsPeerClosed());
  router1->CloseRoute();

  link0->Deactivate();
  link1->Deactivate();
}

constexpr char kMessage[] = "hello";

absl::Span<const uint8_t> MessageSpan() {
  return absl::MakeSpan(reinterpret_cast<const uint8_t*>(kMessage),
                        sizeof(kMessage));
}

TEST_F(NodeLinkTest, BasicTransmissionWithMessage) {
  Ref<Node> node0 = MakeRefCounted<Node>(Node::Type::kBroker, GetDriver());
  Ref<Node> node1 = MakeRefCounted<Node>(Node::Type::kNormal, GetDriver());

  auto [link0, link1] = LinkNodes(node0, node1);
  auto [router0, router1] = AttachRouters(link0, link1);

  // Send message.
  router0->Put(MessageSpan(), {});

  // Verify that one parcel arrived.
  IpczPortalStatus status = {.size = sizeof(status)};
  router1->QueryStatus(status);
  EXPECT_EQ(1u, status.num_local_parcels);
  EXPECT_EQ(sizeof(kMessage), status.num_local_bytes);

  // Verify message contents.
  char received_data[100];
  size_t received_data_size = sizeof(received_data);
  IpczResult result = router1->Get(0, received_data, &received_data_size,
                                   nullptr, nullptr, nullptr);
  EXPECT_EQ(IPCZ_RESULT_OK, result);
  EXPECT_EQ(sizeof(kMessage), received_data_size);
  EXPECT_STREQ("hello", received_data);

  router0->CloseRoute();
  router1->CloseRoute();

  link0->Deactivate();
  link1->Deactivate();
}

TEST_F(NodeLinkTest, TransmissionWithNoParcelCapacity) {
  // Only node1 disables shared memory for the parcel data it allocates.
  const IpczCreateNodeOptions options = {
      .size = sizeof(options),
      .memory_flags = IPCZ_MEMORY_NO_PARCEL_CAPACITY,
  };
  Ref<Node> node0 = MakeRefCounted<Node>(Node::Type::kBroker, GetDriver());
  Ref<Node> node1 =
      MakeRefCounted<Node>(Node::Type::kNormal, GetDriver(), &options);

  auto [link0, link1] = LinkNodes(node0, node1);
  auto [router0, router1] = AttachRouters(link0, link1);

  // Parcel data allocated by node0 uses the link's shared memory, while parcel
  // data allocated by node1 falls back to the heap.
  Parcel parcel0;
  parcel0.AllocateData(sizeof(kMessage), /*allow_partial=*/false,
                       &link0->memory());
  EXPECT_TRUE(parcel0.has_data_fragment());

  Parcel parcel1;
  parcel1.AllocateData(sizeof(kMessage), /*allow_partial=*/false,
                       &link1->memory());
  EXPECT_FALSE(parcel1.has_data_fragment());
  EXPECT_EQ(sizeof(kMessage), parcel1.data_view().size());

  auto expect_transfer = [](Router& from, Router& to) {
    EXPECT_EQ(IPCZ_RESULT_OK, from.Put(MessageSpan(), {}));

    IpczPortalStatus status = {.size = sizeof(status)};
    to.QueryStatus(status);
    EXPECT_EQ(1u, status.num_local_parcels);
    EXPECT_EQ(sizeof(kMessage), status.num_local_bytes);

    char received_data[100] = {};
    size_t received_data_size = sizeof(received_data);
    EXPECT_EQ(IPCZ_RESULT_OK, to.Get(0, received_data, &received_data_size,
                                     nullptr, nullptr, nullptr));
    EXPECT_EQ(sizeof(kMessage), received_data_size);
    EXPECT_STREQ("hello", received_data);
  };

  // Send from router0 to router1.
  expect_transfer(*router0, *router1);

  // Send in the reverse direction.
  expect_transfer(*router1, *router0);

  router0->CloseRoute();
  router1->CloseRoute();

  link0->Deactivate();
  link1->Deactivate();
}

TEST_F(NodeLinkTest, AcceptEarlyParcel) {
  Ref<Node> node0 = MakeRefCounted<Node>(Node::Type::kBroker, GetDriver());
  Ref<Node> node1 = MakeRefCounted<Node>(Node::Type::kNormal, GetDriver());
  auto [link0, link1] = LinkNodes(node0, node1);

  // Set up the central link, but delay attaching the Router on the receiving
  // end.
  auto router0 = MakeRefCounted<Router>();
  FragmentRef<RouterLinkState> link_state =
      link0->memory().GetInitialRouterLinkState(0);
  router0->SetOutwardLink(link0->AddRemoteRouterLink(
      SublinkId(0), link_state, LinkType::kCentral, LinkSide::kA, router0));
  link_state->status = RouterLinkState::kStable;

  // Send message. The parcel is sent immediately, but should be queued as
  // 'early' because there is no Router+RouterLink for it.
  router0->Put(MessageSpan(), {});

  // Attach the Router.
  auto router1 = MakeRefCounted<Router>();
  router1->SetOutwardLink(link1->AddRemoteRouterLink(
      SublinkId(0), link_state, LinkType::kCentral, LinkSide::kB, router1));

  // Verify that no parcels arrived to the receiving Router.
  IpczPortalStatus status = {.size = sizeof(status)};
  router1->QueryStatus(status);
  EXPECT_EQ(0u, status.num_local_parcels);

  // Take the early parcels. Normally it is done during Router deserialization.
  // Here, to avoid deserialization verbosity simulate it for a Router that
  // already exists (router1).
  link1->AcceptEarlyParcelsForSublink(SublinkId(0));

  // Verify that the parcel is accepted after the simulated deserialization.
  router1->QueryStatus(status);
  EXPECT_EQ(1u, status.num_local_parcels);

  // Verify message contents.
  char received_data[100];
  size_t received_data_size = sizeof(received_data);
  IpczResult result = router1->Get(0, received_data, &received_data_size,
                                   nullptr, nullptr, nullptr);
  EXPECT_EQ(IPCZ_RESULT_OK, result);
  EXPECT_EQ(sizeof(kMessage), received_data_size);
  EXPECT_STREQ("hello", received_data);

  link0->Deactivate();
  link1->Deactivate();
}

// Transmits raw message `data` and `handles` to the other end of `transport`.
void Forward(const DriverTransport& transport,
             absl::Span<const uint8_t> data,
             absl::Span<const IpczDriverHandle> handles = {}) {
  EXPECT_EQ(IPCZ_RESULT_OK,
            GetDriver().Transmit(transport.driver_object().handle(), data,
                                 handles, IPCZ_NO_FLAGS, nullptr));
}

absl::Span<const uint8_t> AsBytes(std::string_view message) {
  return absl::MakeSpan(reinterpret_cast<const uint8_t*>(message.data()),
                        message.size());
}

void ExpectNextMessage(Router& router, std::string_view expected) {
  char received_data[100] = {};
  size_t received_data_size = sizeof(received_data);
  ASSERT_EQ(IPCZ_RESULT_OK, router.Get(0, received_data, &received_data_size,
                                       nullptr, nullptr, nullptr));
  EXPECT_EQ(expected, std::string_view(received_data, received_data_size));
}

// Relays raw transport messages between two endpoints, holding back any
// message with `held_message_id` sent from endpoint 0 to endpoint 1 (at most
// one is expected before `ReleaseHeldMessage()`).
class MessageHoldingRelay {
 public:
  explicit MessageHoldingRelay(uint8_t held_message_id)
      : held_message_id_(held_message_id) {
    auto [endpoint0, relay0] = DriverTransport::CreatePair(GetDriver());
    auto [relay1, endpoint1] = DriverTransport::CreatePair(GetDriver());
    endpoints_ = {std::move(endpoint0), std::move(endpoint1)};
    relay0_ = std::move(relay0);
    relay1_ = std::move(relay1);
    from_endpoint0_.emplace(relay0_);
    from_endpoint0_->OnRawMessage(
        [this](const DriverTransport::RawMessage& message) {
          if (message.data.size() >= sizeof(internal::MessageHeader)) {
            internal::MessageHeader header;
            base::byte_span_from_ref(header).copy_from(
                base::span(message.data).first<sizeof(header)>());
            if (header.message_id == held_message_id_) {
              EXPECT_FALSE(held_message_);
              EXPECT_TRUE(message.handles.empty());
              held_message_.emplace(message.data.begin(), message.data.end());
              return true;
            }
          }
          Forward(*relay1_, message.data, message.handles);
          return true;
        });
    from_endpoint1_.emplace(relay1_);
    from_endpoint1_->OnRawMessage(
        [this](const DriverTransport::RawMessage& message) {
          Forward(*relay0_, message.data, message.handles);
          return true;
        });
  }

  MessageHoldingRelay(const MessageHoldingRelay&) = delete;
  MessageHoldingRelay& operator=(const MessageHoldingRelay&) = delete;

  DriverTransport::Pair TakeEndpoints() { return std::move(endpoints_); }

  bool has_held_message() const { return held_message_.has_value(); }

  void ReleaseHeldMessage() {
    ASSERT_TRUE(held_message_);
    std::vector<uint8_t> message = std::move(*held_message_);
    held_message_.reset();
    Forward(*relay1_, message);
  }

 private:
  const uint8_t held_message_id_;
  DriverTransport::Pair endpoints_;
  Ref<DriverTransport> relay0_;
  Ref<DriverTransport> relay1_;
  std::optional<std::vector<uint8_t>> held_message_;
  // Declared last so both listeners stop before the fields their callbacks use
  // are destroyed.
  std::optional<test::TestTransportListener> from_endpoint0_;
  std::optional<test::TestTransportListener> from_endpoint1_;
};

// A parcel sent over a new bypass link normally arrives after the
// BypassPeerWithLink message which introduces that link. If it arrives first,
// it is held as an early parcel, and the router must take it once it accepts
// the link.
TEST_F(NodeLinkTest, AcceptEarlyParcelOnBypassLink) {
  Ref<Node> node0 = MakeRefCounted<Node>(Node::Type::kBroker, GetDriver());
  Ref<Node> node1 = MakeRefCounted<Node>(Node::Type::kNormal, GetDriver());

  MessageHoldingRelay relay(msg::BypassPeerWithLink::kId);
  auto [link0, link1] = LinkNodes(node0, node1, relay.TakeEndpoints());
  auto [router0, router1] = AttachRouters(link0, link1);

  // Merging router0 with one router of a local pair makes node0 bypass both,
  // with a new link from the other router of the pair straight to router1.
  auto [local_router, merged_router] = Router::CreatePair();
  EXPECT_EQ(IPCZ_RESULT_OK, merged_router->MergeRoute(router0));
  EXPECT_TRUE(relay.has_held_message());

  // These parcels go over the new link, which node1 has yet to hear of.
  EXPECT_EQ(IPCZ_RESULT_OK, local_router->Put(AsBytes("early1"), {}));
  EXPECT_EQ(IPCZ_RESULT_OK, local_router->Put(AsBytes("early2"), {}));
  // EarlyParcelCountForTesting() counts sublinks with queued early parcels.
  EXPECT_EQ(1u, link1->EarlyParcelCountForTesting());

  IpczPortalStatus status = {.size = sizeof(status)};
  router1->QueryStatus(status);
  EXPECT_EQ(0u, status.num_local_parcels);

  relay.ReleaseHeldMessage();
  EXPECT_EQ(0u, link1->EarlyParcelCountForTesting());

  EXPECT_EQ(IPCZ_RESULT_OK, local_router->Put(AsBytes("after"), {}));

  ExpectNextMessage(*router1, "early1");
  ExpectNextMessage(*router1, "early2");
  ExpectNextMessage(*router1, "after");

  local_router->CloseRoute();
  EXPECT_TRUE(router1->IsPeerClosed());
  EXPECT_TRUE(router1->IsRouteDead());
  router1->CloseRoute();
  link0->Deactivate();
  link1->Deactivate();
}

// Same as AcceptEarlyParcelOnBypassLink, but for a 3-node bypass where the
// bypass link lives on a direct NodeLink distinct from the decaying proxy link.
TEST_F(NodeLinkTest, AcceptEarlyParcelOnRemoteBypassLink) {
  Ref<Node> broker = MakeRefCounted<Node>(Node::Type::kBroker, GetDriver());
  Ref<Node> node1 = MakeRefCounted<Node>(Node::Type::kNormal, GetDriver());
  Ref<Node> node2 = MakeRefCounted<Node>(Node::Type::kNormal, GetDriver());

  auto [broker_to_1, link1_to_broker] = LinkNodes(broker, node1);
  auto [broker_to_2, link2_to_broker] = LinkNodes(broker, node2);

  const NodeName broker_name = broker->GetAssignedName();
  const NodeName node1_name = broker_to_1->remote_node_name();
  const NodeName node2_name = broker_to_2->remote_node_name();
  broker->AddConnection(node1_name, {.link = broker_to_1});
  broker->AddConnection(node2_name, {.link = broker_to_2});
  node1->AddConnection(broker_name,
                       {.link = link1_to_broker, .broker = link1_to_broker});
  node2->AddConnection(broker_name,
                       {.link = link2_to_broker, .broker = link2_to_broker});

  // Establish a direct NodeLink between node2 and node1 through a relay that
  // holds back node2's AcceptBypassLink message.
  MessageHoldingRelay relay(msg::AcceptBypassLink::kId);
  auto [transport2, transport1] = relay.TakeEndpoints();
  DriverMemoryWithMapping buffer = NodeLinkMemory::AllocateMemory(GetDriver());
  ABSL_ASSERT(buffer.mapping.is_valid());
  auto link2_to_1 = NodeLink::CreateInactive(
      node2, LinkSide::kA, node2_name, node1_name, Node::Type::kNormal, 0,
      node1->features(), std::move(transport2),
      NodeLinkMemory::Create(node2, LinkSide::kA, node1->features(),
                             std::move(buffer.mapping)));
  auto link1_to_2 = NodeLink::CreateInactive(
      node1, LinkSide::kB, node1_name, node2_name, Node::Type::kNormal, 0,
      node2->features(), std::move(transport1),
      NodeLinkMemory::Create(node1, LinkSide::kB, node2->features(),
                             buffer.memory.Map()));
  node2->AddConnection(node1_name,
                       {.link = link2_to_1, .broker = link2_to_broker});
  node1->AddConnection(node2_name,
                       {.link = link1_to_2, .broker = link1_to_broker});
  link2_to_1->Activate();
  link1_to_2->Activate();

  auto [broker_router1, router1] = AttachRouters(broker_to_1, link1_to_broker);
  auto [broker_router2, router2] = AttachRouters(broker_to_2, link2_to_broker);

  // Merging on the broker tells router2 to bypass the broker by opening a new
  // sublink directly to node1 over link2_to_1.
  EXPECT_EQ(IPCZ_RESULT_OK, broker_router1->MergeRoute(broker_router2));
  EXPECT_TRUE(relay.has_held_message());

  // Parcels sent by router2 arrive on link1_to_2 before AcceptBypassLink.
  EXPECT_EQ(IPCZ_RESULT_OK, router2->Put(AsBytes("early1"), {}));
  EXPECT_EQ(IPCZ_RESULT_OK, router2->Put(AsBytes("early2"), {}));
  EXPECT_EQ(1u, link1_to_2->EarlyParcelCountForTesting());
  EXPECT_EQ(0u, link1_to_broker->EarlyParcelCountForTesting());

  IpczPortalStatus status = {.size = sizeof(status)};
  router1->QueryStatus(status);
  EXPECT_EQ(0u, status.num_local_parcels);

  relay.ReleaseHeldMessage();
  EXPECT_EQ(0u, link1_to_2->EarlyParcelCountForTesting());

  EXPECT_EQ(IPCZ_RESULT_OK, router2->Put(AsBytes("after"), {}));

  ExpectNextMessage(*router1, "early1");
  ExpectNextMessage(*router1, "early2");
  ExpectNextMessage(*router1, "after");

  router2->CloseRoute();
  EXPECT_TRUE(router1->IsPeerClosed());
  EXPECT_TRUE(router1->IsRouteDead());
  router1->CloseRoute();
  broker->Close();
  node1->Close();
  node2->Close();
}

TEST_F(NodeLinkTest, RejectParcelForClosedRouter) {
  Ref<Node> node0 = MakeRefCounted<Node>(Node::Type::kBroker, GetDriver());
  Ref<Node> node1 = MakeRefCounted<Node>(Node::Type::kNormal, GetDriver());

  // Link nodes and avoid activating link1 to let the incoming message wait
  // until transport activation.
  auto [link0, link1] = LinkNodesWithoutActivation(node0, node1);
  link0->Activate();
  auto [router0, router1] = AttachRouters(link0, link1);

  // Send message. The parcel should get queued in router0 because the transport
  // is not activated.
  router0->Put(MessageSpan(), {});

  // Simulate early closing of the Router while the parcel is in flight.
  link1->RemoveRemoteRouterLink(SublinkId(0));
  EXPECT_EQ(1u, link1->DeletedSublinkCountForTesting());

  // Activate transport.
  link1->Activate();

  // Verify that the early parcels are gone.
  EXPECT_EQ(0u, link1->EarlyParcelCountForTesting());
  char received_data[100];
  size_t received_data_size = sizeof(received_data);
  IpczResult result = router1->Get(0, received_data, &received_data_size,
                                   nullptr, nullptr, nullptr);
  EXPECT_EQ(IPCZ_RESULT_UNAVAILABLE, result);

  link0->Deactivate();
  link1->Deactivate();
}

TEST_F(NodeLinkTest, AvailableFeatures) {
  const IpczFeature kEnabledFeatures[] = {IPCZ_FEATURE_MEM_V2};
  const IpczCreateNodeOptions options_with_features = {
      .size = sizeof(options_with_features),
      .enabled_features = kEnabledFeatures,
      .num_enabled_features = std::size(kEnabledFeatures),
  };
  Ref<Node> node0 = MakeRefCounted<Node>(Node::Type::kBroker, GetDriver(),
                                         &options_with_features);
  Ref<Node> node1 = MakeRefCounted<Node>(Node::Type::kNormal, GetDriver(),
                                         &options_with_features);
  Ref<Node> node2 = MakeRefCounted<Node>(Node::Type::kNormal, GetDriver());

  auto [link01, link10] = LinkNodes(node0, node1);
  auto [link02, link20] = LinkNodes(node0, node2);

  // The node0-node1 link supports mem_v2 because both nodes enabled it.
  EXPECT_TRUE(link01->available_features().mem_v2());
  EXPECT_TRUE(link01->memory().available_features().mem_v2());
  EXPECT_TRUE(link10->available_features().mem_v2());
  EXPECT_TRUE(link10->memory().available_features().mem_v2());

  // The node0-node2 link doesn't support mem_v2 because node2 didn't enable it.
  EXPECT_FALSE(link02->available_features().mem_v2());
  EXPECT_FALSE(link02->memory().available_features().mem_v2());
  EXPECT_FALSE(link20->available_features().mem_v2());
  EXPECT_FALSE(link20->memory().available_features().mem_v2());

  link01->Deactivate();
  link10->Deactivate();
  link02->Deactivate();
  link20->Deactivate();
}

// Sending multiple proxy termination messages (like ProxyWillStop or
// StopProxying) to a proxying router was triggering an assertion failure
// because the router would attempt to set the sequence length limits on its
// decaying links more than once. Regression test for crbug.com/486341715.
TEST_F(NodeLinkTest, StopProxyingRedundant) {
  Ref<Node> node0 = MakeRefCounted<Node>(Node::Type::kBroker, GetDriver());
  Ref<Node> node1 = MakeRefCounted<Node>(Node::Type::kNormal, GetDriver());

  auto [link0, link1] = LinkNodes(node0, node1);
  auto [router0, router1] = AttachRouters(link0, link1);

  // Configure router0 as a proxy.
  RouterDescriptor descriptor;
  router0->SerializeNewRouter(*link0, descriptor);

  // Calling StopProxying multiple times used to trigger an assertion failure.
  // With the fix, the second call is safely ignored.
  EXPECT_TRUE(router0->StopProxying(SequenceNumber(100), SequenceNumber(100)));
  EXPECT_FALSE(router0->StopProxying(SequenceNumber(100), SequenceNumber(100)));

  router0->CloseRoute();
  router1->CloseRoute();
  link0->Deactivate();
  link1->Deactivate();
}

TEST_F(NodeLinkTest, NotifyProxyWillStopRedundant) {
  Ref<Node> node0 = MakeRefCounted<Node>(Node::Type::kBroker, GetDriver());
  Ref<Node> node1 = MakeRefCounted<Node>(Node::Type::kNormal, GetDriver());

  auto [link0, link1] = LinkNodes(node0, node1);
  auto [router0, router1] = AttachRouters(link0, link1);

  // Configure router0 as a proxy.
  RouterDescriptor descriptor;
  router0->SerializeNewRouter(*link0, descriptor);

  // Calling NotifyProxyWillStop multiple times used to trigger an assertion
  // failure. With the fix, the second call is safely ignored.
  EXPECT_TRUE(router0->NotifyProxyWillStop(SequenceNumber(100)));
  EXPECT_FALSE(router0->NotifyProxyWillStop(SequenceNumber(100)));

  router0->CloseRoute();
  router1->CloseRoute();
  link0->Deactivate();
  link1->Deactivate();
}

TEST_F(NodeLinkTest, BrokerRejectsIntroductionToBroker) {
  // Two brokers connected to one another, as in a broker-to-broker handshake.
  // A broker should never be the target of an introduction to another broker:
  // broker-to-broker links are only ever established directly via ConnectNode.
  Ref<Node> node0 = MakeRefCounted<Node>(Node::Type::kBroker, GetDriver());
  Ref<Node> node1 = MakeRefCounted<Node>(Node::Type::kBroker, GetDriver());
  auto [link0, link1] = LinkBrokers(node0, node1);
  auto [router0, router1] = AttachRouters(link0, link1);

  auto new_transports = DriverTransport::CreatePair(GetDriver());
  DriverMemoryWithMapping new_buffer =
      NodeLinkMemory::AllocateMemory(GetDriver());
  const NodeName introduced_name = node0->GenerateRandomName();
  EXPECT_FALSE(node1->GetLink(introduced_name));
  link0->AcceptIntroduction(introduced_name, LinkSide::kA, Node::Type::kBroker,
                            0, Features{}, std::move(new_transports.first),
                            std::move(new_buffer.memory));

  // The introduction is rejected and no new connection is established.
  EXPECT_FALSE(node1->GetLink(introduced_name));
  EXPECT_TRUE(router1->IsPeerClosed());

  router0->CloseRoute();
  router1->CloseRoute();
  node0->Close();
  node1->Close();
}

TEST_F(NodeLinkTest, BrokerRejectsRelayFromBroker) {
  // Relay requests are only ever sent by non-brokers to their own broker, so a
  // broker must reject any relay request arriving over a broker-to-broker link.
  Ref<Node> node0 = MakeRefCounted<Node>(Node::Type::kBroker, GetDriver());
  Ref<Node> node1 = MakeRefCounted<Node>(Node::Type::kBroker, GetDriver());
  auto [link0, link1] = LinkBrokers(node0, node1);
  auto [router0, router1] = AttachRouters(link0, link1);

  msg::AddBlockBuffer payload;
  link0->RelayMessage(node0->GetAssignedName(), payload);

  // The relay request is rejected and the link is torn down.
  EXPECT_TRUE(router1->IsPeerClosed());

  router0->CloseRoute();
  router1->CloseRoute();
  node0->Close();
  node1->Close();
}

}  // namespace
}  // namespace ipcz
