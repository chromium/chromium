// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/sync/test/integration/device_info_helper.h"

#include <string_view>

#include "components/sync/protocol/sync_entity.pb.h"
#include "components/sync/test/fake_server.h"

namespace {
using testing::AllOf;
using testing::Contains;
using testing::ExplainMatchResult;
}  // namespace

ServerDeviceInfoMatchChecker::ServerDeviceInfoMatchChecker(
    fake_server::FakeServer* fake_server,
    const Matcher& matcher)
    : FakeServerMatchStatusChecker(fake_server), matcher_(matcher) {}

ServerDeviceInfoMatchChecker::~ServerDeviceInfoMatchChecker() = default;

void ServerDeviceInfoMatchChecker::OnCommit(
    std::string_view committer_cache_guid,
    syncer::DataTypeSet committed_data_types) {
  if (committed_data_types.Has(syncer::DEVICE_INFO)) {
    CheckExitCondition();
  }
}

bool ServerDeviceInfoMatchChecker::IsExitConditionSatisfied(std::ostream* os) {
  *os << "Waiting for server DeviceInfo to match: ";
  std::vector<sync_pb::SyncEntity> entities =
      fake_server()->GetSyncEntitiesByDataType(syncer::DEVICE_INFO);

  testing::StringMatchResultListener result_listener;
  const bool matches = ExplainMatchResult(matcher_, entities, &result_listener);
  *os << result_listener.str();
  return matches;
}

namespace device_info_helper {

bool WaitForFullDeviceInfoCommitted(fake_server::FakeServer* fake_server,
                                    std::string_view cache_guid) {
  return ServerDeviceInfoMatchChecker(
             fake_server,
             Contains(AllOf(HasCacheGuid(cache_guid), HasSharingFields())))
      .Wait();
}

}  // namespace device_info_helper
