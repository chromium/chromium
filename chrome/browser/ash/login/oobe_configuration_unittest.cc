// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/login/oobe_configuration.h"

#include <memory>
#include <optional>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/ash/login/configuration_keys.h"
#include "chromeos/ash/components/dbus/oobe_config/fake_oobe_configuration_client.h"
#include "chromeos/ash/components/dbus/oobe_config/oobe_configuration_client.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {

namespace {

constexpr char kValidConfigurationJson[] = R"({"networkUseConnected": true})";

class TestObserver : public OobeConfiguration::Observer {
 public:
  void OnOobeConfigurationChanged() override { ++notification_count_; }

  int notification_count() const { return notification_count_; }

 private:
  int notification_count_ = 0;
};

}  // namespace

class OobeConfigurationTest : public testing::Test {
 public:
  void SetUp() override {
    OobeConfigurationClient::InitializeFake();
    fake_client_ = static_cast<FakeOobeConfigurationClient*>(
        OobeConfigurationClient::Get());
  }

  void TearDown() override {
    fake_client_ = nullptr;
    OobeConfigurationClient::Shutdown();
  }

 protected:
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  raw_ptr<FakeOobeConfigurationClient> fake_client_ = nullptr;
};

TEST_F(OobeConfigurationTest, ServiceAvailableImmediatelyLoadsConfig) {
  fake_client_->SetConfiguration(kValidConfigurationJson);

  OobeConfiguration oobe_config;
  TestObserver observer;
  oobe_config.AddAndFireObserver(&observer);
  EXPECT_FALSE(oobe_config.CheckCompleted());
  EXPECT_EQ(observer.notification_count(), 0);

  oobe_config.CheckConfiguration(/*is_device_registered=*/false);

  EXPECT_TRUE(oobe_config.CheckCompleted());
  EXPECT_EQ(observer.notification_count(), 1);
  EXPECT_EQ(
      oobe_config.configuration().FindBool(configuration::kNetworkUseConnected),
      std::optional<bool>(true));

  oobe_config.RemoveObserver(&observer);
}

TEST_F(OobeConfigurationTest, ServiceAvailableWithNoConfigCompletesEmpty) {
  OobeConfiguration oobe_config;
  TestObserver observer;
  oobe_config.AddAndFireObserver(&observer);

  oobe_config.CheckConfiguration(/*is_device_registered=*/false);

  EXPECT_TRUE(oobe_config.CheckCompleted());
  EXPECT_EQ(observer.notification_count(), 1);
  EXPECT_TRUE(oobe_config.configuration().empty());

  oobe_config.RemoveObserver(&observer);
}

TEST_F(OobeConfigurationTest, WaitsForDelayedServiceAvailability) {
  fake_client_->SetConfiguration(kValidConfigurationJson);
  fake_client_->SetServiceIsAvailable(std::nullopt);

  OobeConfiguration oobe_config;
  TestObserver observer;
  oobe_config.AddAndFireObserver(&observer);

  oobe_config.CheckConfiguration(/*is_device_registered=*/false);
  EXPECT_FALSE(oobe_config.CheckCompleted());
  EXPECT_EQ(observer.notification_count(), 0);

  // Service is still starting up before the timeout expires.
  task_environment_.FastForwardBy(OobeConfiguration::kWaitForServiceTimeout -
                                  base::Seconds(1));
  EXPECT_FALSE(oobe_config.CheckCompleted());
  EXPECT_EQ(observer.notification_count(), 0);

  // Service becomes available before the timeout.
  fake_client_->SetServiceIsAvailable(true);
  EXPECT_TRUE(oobe_config.CheckCompleted());
  EXPECT_EQ(observer.notification_count(), 1);
  EXPECT_EQ(
      oobe_config.configuration().FindBool(configuration::kNetworkUseConnected),
      std::optional<bool>(true));

  // Passing the original timeout deadline should have no further effect.
  task_environment_.FastForwardBy(OobeConfiguration::kWaitForServiceTimeout);
  EXPECT_EQ(observer.notification_count(), 1);

  oobe_config.RemoveObserver(&observer);
}

TEST_F(OobeConfigurationTest, ServiceUnavailableCompletesWithEmptyConfig) {
  fake_client_->SetConfiguration(kValidConfigurationJson);
  fake_client_->SetServiceIsAvailable(false);

  OobeConfiguration oobe_config;
  TestObserver observer;
  oobe_config.AddAndFireObserver(&observer);

  oobe_config.CheckConfiguration(/*is_device_registered=*/false);

  EXPECT_TRUE(oobe_config.CheckCompleted());
  EXPECT_EQ(observer.notification_count(), 1);
  EXPECT_TRUE(oobe_config.configuration().empty());

  oobe_config.RemoveObserver(&observer);
}

TEST_F(OobeConfigurationTest, TimesOutWaitingForServiceAndIgnoresLateReply) {
  fake_client_->SetConfiguration(kValidConfigurationJson);
  fake_client_->SetServiceIsAvailable(std::nullopt);

  OobeConfiguration oobe_config;
  TestObserver observer;
  oobe_config.AddAndFireObserver(&observer);

  oobe_config.CheckConfiguration(/*is_device_registered=*/false);
  EXPECT_FALSE(oobe_config.CheckCompleted());

  task_environment_.FastForwardBy(OobeConfiguration::kWaitForServiceTimeout);
  EXPECT_TRUE(oobe_config.CheckCompleted());
  EXPECT_EQ(observer.notification_count(), 1);
  EXPECT_TRUE(oobe_config.configuration().empty());

  // A late service-available callback after timeout must be ignored.
  fake_client_->SetServiceIsAvailable(true);
  EXPECT_EQ(observer.notification_count(), 1);
  EXPECT_TRUE(oobe_config.configuration().empty());

  oobe_config.RemoveObserver(&observer);
}

TEST_F(OobeConfigurationTest, RepeatedCheckConfigurationCancelsPreviousWait) {
  fake_client_->SetConfiguration(kValidConfigurationJson);
  fake_client_->SetServiceIsAvailable(std::nullopt);

  OobeConfiguration oobe_config;
  TestObserver observer;
  oobe_config.AddAndFireObserver(&observer);

  oobe_config.CheckConfiguration(/*is_device_registered=*/false);
  oobe_config.CheckConfiguration(/*is_device_registered=*/false);

  fake_client_->SetServiceIsAvailable(true);
  EXPECT_TRUE(oobe_config.CheckCompleted());
  EXPECT_EQ(observer.notification_count(), 1);
  EXPECT_EQ(
      oobe_config.configuration().FindBool(configuration::kNetworkUseConnected),
      std::optional<bool>(true));

  oobe_config.RemoveObserver(&observer);
}

TEST_F(OobeConfigurationTest, RegisteredDeviceSkipsServiceWait) {
  fake_client_->SetConfiguration(kValidConfigurationJson);
  fake_client_->SetServiceIsAvailable(std::nullopt);

  OobeConfiguration oobe_config;
  TestObserver observer;
  oobe_config.AddAndFireObserver(&observer);

  oobe_config.CheckConfiguration(/*is_device_registered=*/true);

  EXPECT_TRUE(oobe_config.CheckCompleted());
  EXPECT_EQ(observer.notification_count(), 1);
  EXPECT_TRUE(oobe_config.configuration().empty());

  // Subsequent service availability or timer advancement has no effect.
  fake_client_->SetServiceIsAvailable(true);
  task_environment_.FastForwardBy(OobeConfiguration::kWaitForServiceTimeout);
  EXPECT_EQ(observer.notification_count(), 1);
  EXPECT_TRUE(oobe_config.configuration().empty());

  oobe_config.RemoveObserver(&observer);
}

TEST_F(OobeConfigurationTest, DestroyedWhileWaitingIgnoresLateReply) {
  fake_client_->SetConfiguration(kValidConfigurationJson);
  fake_client_->SetServiceIsAvailable(std::nullopt);

  auto oobe_config = std::make_unique<OobeConfiguration>();
  oobe_config->CheckConfiguration(/*is_device_registered=*/false);
  oobe_config.reset();

  // Neither a late service-available callback nor advancing past the timeout
  // should crash or touch the destroyed OobeConfiguration.
  fake_client_->SetServiceIsAvailable(true);
  task_environment_.FastForwardBy(OobeConfiguration::kWaitForServiceTimeout);
}

}  // namespace ash
