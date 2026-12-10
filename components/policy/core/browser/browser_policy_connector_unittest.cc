// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/browser/browser_policy_connector.h"

#include <memory>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/test/scoped_command_line.h"
#include "base/test/task_environment.h"
#include "components/policy/buildflags/buildflags.h"
#include "components/policy/core/browser/configuration_policy_handler_list.h"
#include "components/policy/core/common/cloud/mock_device_management_service.h"
#include "components/policy/core/common/policy_switches.h"
#include "components/policy/core/common/schema.h"
#include "google_apis/gcm/engine/gservices_switches.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace policy {

namespace {

class TestBrowserPolicyConnector : public BrowserPolicyConnector {
 public:
  TestBrowserPolicyConnector()
      : BrowserPolicyConnector(base::BindRepeating(
            [](const Schema&)
                -> std::unique_ptr<ConfigurationPolicyHandlerList> {
              return nullptr;
            })) {}
  ~TestBrowserPolicyConnector() override = default;

  void Init(PrefService* local_state,
            scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory)
      override {}
  bool IsDeviceEnterpriseManaged() const override { return false; }
  bool HasMachineLevelPolicies() override { return false; }
  bool IsCommandLineSwitchSupported() const override { return true; }
};

}  // namespace

TEST(BrowserPolicyConnectorTest, DefaultUrls) {
  base::test::TaskEnvironment task_environment;
  TestBrowserPolicyConnector connector;
  EXPECT_EQ(connector.GetDeviceManagementUrl(),
            "https://m.google.com/devicemanagement/data/api");
  EXPECT_EQ(connector.GetRealtimeReportingUrl(),
            "https://chromereporting-pa.googleapis.com/v1/events");
}

TEST(BrowserPolicyConnectorTest, DeviceManagementServiceForTestingOverride) {
  base::test::TaskEnvironment task_environment;
  TestBrowserPolicyConnector connector;
  EXPECT_EQ(connector.device_management_service(), nullptr);

  testing::StrictMock<MockJobCreationHandler> job_creation_handler;
  FakeDeviceManagementService fake_dm_service(&job_creation_handler);
  BrowserPolicyConnector::SetDeviceManagementServiceForTesting(
      &fake_dm_service);
  EXPECT_EQ(connector.device_management_service(), &fake_dm_service);

  BrowserPolicyConnector::SetDeviceManagementServiceForTesting(nullptr);
  EXPECT_EQ(connector.device_management_service(), nullptr);

  BrowserPolicyConnector::SetDeviceManagementServiceForTesting(
      &fake_dm_service);
  connector.Shutdown();
  EXPECT_EQ(connector.device_management_service(), nullptr);
}

#if BUILDFLAG(ALLOW_FAKE_DMSERVER)
TEST(BrowserPolicyConnectorTest, UseFakeDmserverSetsDefaultUrls) {
  base::test::TaskEnvironment task_environment;
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kUseFakeDmserver);
  TestBrowserPolicyConnector connector;
  EXPECT_EQ(connector.GetDeviceManagementUrl(),
            "http://127.0.0.1:6112/device_management");
  EXPECT_EQ(connector.GetRealtimeReportingUrl(),
            "http://127.0.0.1:6112/realtime_reporting");
}

TEST(BrowserPolicyConnectorTest, ExplicitUrlOverridesPrecedeFakeDmserver) {
  base::test::TaskEnvironment task_environment;
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kUseFakeDmserver);
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kDeviceManagementUrl, "http://127.0.0.1:9999/custom_dm");
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kRealtimeReportingUrl, "http://127.0.0.1:9999/custom_realtime");
  TestBrowserPolicyConnector connector;
  EXPECT_EQ(connector.GetDeviceManagementUrl(),
            "http://127.0.0.1:9999/custom_dm");
  EXPECT_EQ(connector.GetRealtimeReportingUrl(),
            "http://127.0.0.1:9999/custom_realtime");
}

TEST(BrowserPolicyConnectorTest, GcmEndpointsNotSetWithoutFakeDmserver) {
  base::test::TaskEnvironment task_environment;
  base::test::ScopedCommandLine scoped_command_line;
  TestBrowserPolicyConnector connector;
  EXPECT_FALSE(base::CommandLine::ForCurrentProcess()->HasSwitch(
      ::switches::kGCMMCSEndpoint));
  EXPECT_FALSE(base::CommandLine::ForCurrentProcess()->HasSwitch(
      ::switches::kGCMCheckinURL));
  EXPECT_FALSE(base::CommandLine::ForCurrentProcess()->HasSwitch(
      ::switches::kGCMRegistrationURL));
}

TEST(BrowserPolicyConnectorTest, UseFakeDmserverSetsDefaultGcmEndpoints) {
  base::test::TaskEnvironment task_environment;
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kUseFakeDmserver);
  EXPECT_FALSE(base::CommandLine::ForCurrentProcess()->HasSwitch(
      ::switches::kGCMMCSEndpoint));
  EXPECT_FALSE(base::CommandLine::ForCurrentProcess()->HasSwitch(
      ::switches::kGCMCheckinURL));
  EXPECT_FALSE(base::CommandLine::ForCurrentProcess()->HasSwitch(
      ::switches::kGCMRegistrationURL));
  TestBrowserPolicyConnector connector;
  EXPECT_EQ(base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
                ::switches::kGCMMCSEndpoint),
            "http://127.0.0.1:6113");
  EXPECT_EQ(base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
                ::switches::kGCMCheckinURL),
            "http://127.0.0.1:6112/gcm/checkin");
  EXPECT_EQ(base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
                ::switches::kGCMRegistrationURL),
            "http://127.0.0.1:6112/gcm/register");
}

TEST(BrowserPolicyConnectorTest, ExplicitGcmEndpointsPrecedeFakeDmserver) {
  base::test::TaskEnvironment task_environment;
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kUseFakeDmserver);
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      ::switches::kGCMMCSEndpoint, "http://127.0.0.1:9999");
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      ::switches::kGCMCheckinURL, "http://127.0.0.1:9998");
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      ::switches::kGCMRegistrationURL, "http://127.0.0.1:9997");
  TestBrowserPolicyConnector connector;
  EXPECT_EQ(base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
                ::switches::kGCMMCSEndpoint),
            "http://127.0.0.1:9999");
  EXPECT_EQ(base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
                ::switches::kGCMCheckinURL),
            "http://127.0.0.1:9998");
  EXPECT_EQ(base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
                ::switches::kGCMRegistrationURL),
            "http://127.0.0.1:9997");
}
#endif  // BUILDFLAG(ALLOW_FAKE_DMSERVER)

}  // namespace policy
