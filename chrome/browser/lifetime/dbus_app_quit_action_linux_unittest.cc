// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/lifetime/dbus_app_quit_action_linux.h"

#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/dbus/utils/read_value.h"
#include "components/dbus/utils/types.h"
#include "components/dbus/utils/variant.h"
#include "components/dbus/utils/write_value.h"
#include "dbus/bus.h"
#include "dbus/message.h"
#include "dbus/mock_bus.h"
#include "dbus/mock_exported_object.h"
#include "dbus/object_path.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using testing::_;

namespace {

constexpr char kInterface[] = "org.gtk.Actions";

class DbusAppQuitActionTest : public testing::Test {
 public:
  void SetUp() override {
    bus_ = base::MakeRefCounted<dbus::MockBus>(dbus::Bus::Options());
    exported_object_ = base::MakeRefCounted<dbus::MockExportedObject>(
        bus_.get(), dbus::ObjectPath(kDbusAppQuitActionObjectPath));
    EXPECT_CALL(*bus_, GetExportedObject(
                           dbus::ObjectPath(kDbusAppQuitActionObjectPath)))
        .WillRepeatedly(testing::Return(exported_object_.get()));
    EXPECT_CALL(*exported_object_, ExportMethod(_, _, _, _))
        .WillRepeatedly(
            [this](const std::string& interface_name,
                   const std::string& method_name,
                   dbus::ExportedObject::MethodCallCallback callback,
                   dbus::ExportedObject::OnExportedCallback on_exported) {
              ++export_method_calls_;
              EXPECT_EQ(kInterface, interface_name);
              methods_[method_name] = std::move(callback);
              pending_exports_[method_name] = std::move(on_exported);
            });
  }

  void TearDown() override { ResetDbusAppQuitActionForTesting(); }

 protected:
  void Export(DbusAppQuitActionExportedCallback on_exported = {}) {
    ExportDbusAppQuitAction(
        std::move(on_exported), bus_,
        base::BindLambdaForTesting([this] { ++quit_count_; }));
  }

  void FinishExports(bool success) {
    auto pending = std::move(pending_exports_);
    for (auto& [method_name, on_exported] : pending) {
      std::move(on_exported).Run(kInterface, method_name, success);
    }
  }

  // Calls the exported `method_name` and returns its reply.
  template <typename... Args>
    requires(dbus_utils::IsSupportedDBusType<Args> && ...)
  std::unique_ptr<dbus::Response> Call(const std::string& method_name,
                                       const Args&... args) {
    dbus::MethodCall method_call(kInterface, method_name);
    method_call.SetSerial(1);
    dbus::MessageWriter writer(&method_call);
    (dbus_utils::WriteValue(writer, args), ...);

    std::unique_ptr<dbus::Response> result;
    methods_.at(method_name)
        .Run(&method_call, base::BindLambdaForTesting(
                               [&](std::unique_ptr<dbus::Response> response) {
                                 result = std::move(response);
                               }));
    return result;
  }

  std::unique_ptr<dbus::Response> Activate(const std::string& action_name,
                                           bool with_parameter) {
    std::vector<dbus_utils::Variant> parameter;
    if (with_parameter) {
      parameter.push_back(dbus_utils::Variant::Wrap<"b">(true));
    }
    std::map<std::string, dbus_utils::Variant> platform_data;
    return Call("Activate", action_name, parameter, platform_data);
  }

  base::test::TaskEnvironment task_environment_;
  scoped_refptr<dbus::MockBus> bus_;
  scoped_refptr<dbus::MockExportedObject> exported_object_;
  std::map<std::string, dbus::ExportedObject::MethodCallCallback> methods_;
  std::map<std::string, dbus::ExportedObject::OnExportedCallback>
      pending_exports_;
  int export_method_calls_ = 0;
  int quit_count_ = 0;
};

TEST_F(DbusAppQuitActionTest, ReportsExportResult) {
  EXPECT_CALL(*bus_, GetConnectionName())
      .WillRepeatedly(testing::Return(":1.42"));

  base::test::TestFuture<const std::string&> exported;
  Export(exported.GetCallback());
  EXPECT_EQ(2u, pending_exports_.size());
  EXPECT_FALSE(exported.IsReady());
  FinishExports(true);
  EXPECT_EQ(":1.42", exported.Get());
}

TEST_F(DbusAppQuitActionTest, ReportsExportFailure) {
  base::test::TestFuture<const std::string&> failed;
  Export(failed.GetCallback());
  FinishExports(false);
  EXPECT_EQ("", failed.Get());
}

TEST_F(DbusAppQuitActionTest, ExportsOnce) {
  EXPECT_CALL(*bus_, GetConnectionName())
      .WillRepeatedly(testing::Return(":1.42"));

  // Calls made while exporting wait for the pending export.
  base::test::TestFuture<const std::string&> first;
  base::test::TestFuture<const std::string&> second;
  Export(first.GetCallback());
  Export(second.GetCallback());
  EXPECT_EQ(2, export_method_calls_);
  EXPECT_EQ(2u, pending_exports_.size());
  FinishExports(true);
  EXPECT_EQ(":1.42", first.Get());
  EXPECT_EQ(":1.42", second.Get());

  // Calls made after exporting run right away without exporting again.
  base::test::TestFuture<const std::string&> third;
  Export(third.GetCallback());
  EXPECT_EQ(2, export_method_calls_);
  EXPECT_TRUE(pending_exports_.empty());
  EXPECT_TRUE(third.IsReady());
  EXPECT_EQ(":1.42", third.Get());
}

TEST_F(DbusAppQuitActionTest, DescribesQuitAction) {
  Export();

  std::unique_ptr<dbus::Response> response = Call("DescribeAll");
  ASSERT_TRUE(response);
  // GLib's GDBusActionGroup rejects replies whose signature does not match
  // exactly.
  EXPECT_EQ("a{s(bgav)}", response->GetSignature());

  // Single "quit" entry: enabled, no parameter type, empty state array.
  using ActionMap =
      std::map<std::string, std::tuple<bool, dbus_utils::Signature,
                                       std::vector<dbus_utils::Variant>>>;
  dbus::MessageReader reader(response.get());
  auto actions = dbus_utils::ReadValue<ActionMap>(reader);
  ASSERT_TRUE(actions.has_value());
  EXPECT_FALSE(reader.HasMoreData());

  ActionMap expected;
  expected.emplace("quit", std::make_tuple(true, dbus_utils::Signature(""),
                                           std::vector<dbus_utils::Variant>{}));
  EXPECT_EQ(expected, *actions);
}

TEST_F(DbusAppQuitActionTest, ActivateQuitQuitsAfterReplying) {
  Export();

  std::unique_ptr<dbus::Response> response = Activate("quit", false);
  ASSERT_TRUE(response);
  EXPECT_EQ(dbus::Message::MESSAGE_METHOD_RETURN, response->GetMessageType());
  EXPECT_EQ(0, quit_count_);
  EXPECT_TRUE(base::test::RunUntil([&] { return quit_count_ == 1; }));
}

TEST_F(DbusAppQuitActionTest, ActivateRejectsOtherActionsAndParameters) {
  Export();

  std::unique_ptr<dbus::Response> response = Activate("new-window", false);
  ASSERT_TRUE(response);
  EXPECT_EQ(dbus::Message::MESSAGE_ERROR, response->GetMessageType());

  response = Activate("quit", true);
  ASSERT_TRUE(response);
  EXPECT_EQ(dbus::Message::MESSAGE_ERROR, response->GetMessageType());

  // Runs the tasks that are already posted.
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_EQ(0, quit_count_);
}

}  // namespace
