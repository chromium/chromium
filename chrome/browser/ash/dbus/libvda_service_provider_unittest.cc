// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/dbus/libvda_service_provider.h"

#include <dbus/dbus-protocol.h>

#include <memory>
#include <optional>
#include <string>

#include "base/files/scoped_file.h"
#include "base/test/scoped_command_line.h"
#include "chromeos/ash/components/dbus/services/service_provider_test_helper.h"
#include "chromeos/ash/experiences/arc/video/gpu_arc_video_service_host.h"
#include "content/public/test/browser_task_environment.h"
#include "dbus/message.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/cros_system_api/dbus/service_constants.h"

namespace ash {
namespace {

class ScopedBootstrapAllowed {
 public:
  explicit ScopedBootstrapAllowed(bool allowed)
      : previous_(arc::GpuArcVideoServiceHost::Get()
                      ->is_bootstrap_allowed_for_testing()) {
    arc::GpuArcVideoServiceHost::Get()->SetBootstrapAllowed(allowed);
  }
  ScopedBootstrapAllowed(const ScopedBootstrapAllowed&) = delete;
  ScopedBootstrapAllowed& operator=(const ScopedBootstrapAllowed&) = delete;
  ~ScopedBootstrapAllowed() {
    arc::GpuArcVideoServiceHost::Get()->SetBootstrapAllowed(previous_);
  }

 private:
  const bool previous_;
};

class LibvdaServiceProviderTest : public testing::Test {
 public:
  LibvdaServiceProviderTest() = default;
  LibvdaServiceProviderTest(const LibvdaServiceProviderTest&) = delete;
  LibvdaServiceProviderTest& operator=(const LibvdaServiceProviderTest&) =
      delete;
  ~LibvdaServiceProviderTest() override = default;

  void SetUp() override {
    scoped_bootstrap_allowed_.emplace(false);

    service_provider_ = std::make_unique<LibvdaServiceProvider>();
    test_helper_.SetUp(libvda::kLibvdaServiceName,
                       dbus::ObjectPath(libvda::kLibvdaServicePath),
                       libvda::kLibvdaServiceInterface,
                       libvda::kProvideMojoConnectionMethod,
                       service_provider_.get());
  }

  void TearDown() override {
    test_helper_.TearDown();
    service_provider_.reset();
    scoped_bootstrap_allowed_.reset();
  }

 protected:
  void EnableArcVmCommandLine() {
    scoped_command_line_.GetProcessCommandLine()->InitFromArgv(
        {"", "--arc-availability=officially-supported", "--enable-arcvm"});
  }

  std::unique_ptr<dbus::Response> CallProvideMojoConnection() {
    dbus::MethodCall method_call(libvda::kLibvdaServiceInterface,
                                 libvda::kProvideMojoConnectionMethod);
    return test_helper_.CallMethod(&method_call);
  }

  void ExpectFailed(dbus::Response* response) {
    ASSERT_NE(response, nullptr);
    EXPECT_EQ(response->GetMessageType(), dbus::Message::MESSAGE_ERROR);
    EXPECT_EQ(response->GetErrorName(), DBUS_ERROR_FAILED);
  }

  void ExpectMojoConnectionSuccess(dbus::Response* response) {
    ASSERT_NE(response, nullptr);
    EXPECT_EQ(response->GetMessageType(), dbus::Message::MESSAGE_METHOD_RETURN);

    dbus::MessageReader reader(response);
    base::ScopedFD fd;
    ASSERT_TRUE(reader.PopFileDescriptor(&fd));
    EXPECT_TRUE(fd.is_valid());

    std::string pipe_name;
    ASSERT_TRUE(reader.PopString(&pipe_name));
    EXPECT_FALSE(pipe_name.empty());
  }

 private:
  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedCommandLine scoped_command_line_;
  std::optional<ScopedBootstrapAllowed> scoped_bootstrap_allowed_;
  ServiceProviderTestHelper test_helper_;
  std::unique_ptr<LibvdaServiceProvider> service_provider_;
};

TEST_F(LibvdaServiceProviderTest, RejectsWhenArcVmDisabled) {
  ScopedBootstrapAllowed scoped_allow(true);

  ExpectFailed(CallProvideMojoConnection().get());
}

TEST_F(LibvdaServiceProviderTest, RejectsWhenBootstrapNotAllowed) {
  EnableArcVmCommandLine();

  ExpectFailed(CallProvideMojoConnection().get());
}

TEST_F(LibvdaServiceProviderTest, AllowsWhenBootstrapAllowed) {
  EnableArcVmCommandLine();
  ScopedBootstrapAllowed scoped_allow(true);

  ExpectMojoConnectionSuccess(CallProvideMojoConnection().get());
}

TEST_F(LibvdaServiceProviderTest, RejectsAfterBootstrapDisallowed) {
  EnableArcVmCommandLine();
  {
    ScopedBootstrapAllowed scoped_allow(true);
  }

  ExpectFailed(CallProvideMojoConnection().get());
}

}  // namespace
}  // namespace ash
