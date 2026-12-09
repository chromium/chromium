// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/ssl/ssl_config_service.h"

#include <vector>

#include "base/containers/extend.h"
#include "base/test/scoped_feature_list.h"
#include "net/base/features.h"
#include "net/cert/x509_util.h"
#include "net/test/cert_builder.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/boringssl/src/include/openssl/ssl.h"

namespace net {

namespace {

class MockSSLConfigService : public SSLConfigService {
 public:
  explicit MockSSLConfigService(const SSLContextConfig& config)
      : config_(config) {}
  ~MockSSLConfigService() override = default;

  // SSLConfigService implementation
  SSLContextConfig GetSSLContextConfig() override { return config_; }

  EchMode GetEchMode(std::string_view hostname) const override {
    return EchMode::kOpportunistic;
  }

  bool CanShareConnectionWithClientCerts(
      std::string_view hostname) const override {
    return false;
  }

  // Sets the SSLContextConfig to be returned by GetSSLContextConfig and
  // processes any updates.
  void SetSSLContextConfig(const SSLContextConfig& config) {
    SSLContextConfig old_config = config_;
    config_ = config;
    ProcessConfigUpdate(old_config, config_, /*force_notification*/ false);
  }

  using SSLConfigService::ProcessConfigUpdate;

 private:
  SSLContextConfig config_;
};

class MockSSLConfigServiceObserver : public SSLConfigService::Observer {
 public:
  MockSSLConfigServiceObserver() = default;
  ~MockSSLConfigServiceObserver() override = default;

  MOCK_METHOD0(OnSSLContextConfigChanged, void());
};


}  // namespace

TEST(SSLConfigServiceTest, NoChangesWontNotifyObservers) {
  SSLContextConfig initial_config;
  initial_config.version_min = SSL_PROTOCOL_VERSION_TLS1_2;
  initial_config.version_max = SSL_PROTOCOL_VERSION_TLS1_3;

  MockSSLConfigService mock_service(initial_config);
  MockSSLConfigServiceObserver observer;
  mock_service.AddObserver(&observer);

  EXPECT_CALL(observer, OnSSLContextConfigChanged()).Times(0);
  mock_service.SetSSLContextConfig(initial_config);

  mock_service.RemoveObserver(&observer);
}

TEST(SSLConfigServiceTest, ForceNotificationNotifiesObservers) {
  SSLContextConfig initial_config;
  initial_config.version_min = SSL_PROTOCOL_VERSION_TLS1_2;
  initial_config.version_max = SSL_PROTOCOL_VERSION_TLS1_3;

  MockSSLConfigService mock_service(initial_config);
  MockSSLConfigServiceObserver observer;
  mock_service.AddObserver(&observer);

  EXPECT_CALL(observer, OnSSLContextConfigChanged()).Times(1);
  mock_service.ProcessConfigUpdate(initial_config, initial_config, true);

  mock_service.RemoveObserver(&observer);
}

TEST(SSLConfigServiceTest, ConfigUpdatesNotifyObservers) {
  SSLContextConfig initial_config;
  initial_config.version_max = SSL_PROTOCOL_VERSION_TLS1_3;

  MockSSLConfigService mock_service(initial_config);
  MockSSLConfigServiceObserver observer;
  mock_service.AddObserver(&observer);

  // Test that changing the SSL version range triggers updates.
  initial_config.version_min = SSL_PROTOCOL_VERSION_TLS1_3;
  EXPECT_CALL(observer, OnSSLContextConfigChanged()).Times(1);
  mock_service.SetSSLContextConfig(initial_config);

  initial_config.version_min = SSL_PROTOCOL_VERSION_TLS1_2;
  EXPECT_CALL(observer, OnSSLContextConfigChanged()).Times(1);
  mock_service.SetSSLContextConfig(initial_config);

  initial_config.version_max = SSL_PROTOCOL_VERSION_TLS1_2;
  EXPECT_CALL(observer, OnSSLContextConfigChanged()).Times(1);
  mock_service.SetSSLContextConfig(initial_config);

  // Test that disabling certain cipher suites triggers an update.
  std::vector<uint16_t> disabled_ciphers;
  disabled_ciphers.push_back(0x0004u);
  disabled_ciphers.push_back(0xBEEFu);
  disabled_ciphers.push_back(0xDEADu);
  initial_config.disabled_cipher_suites = disabled_ciphers;
  EXPECT_CALL(observer, OnSSLContextConfigChanged()).Times(1);
  mock_service.SetSSLContextConfig(initial_config);

  // Ensure that changing a disabled cipher suite, while still maintaining
  // sorted order, triggers an update.
  disabled_ciphers[1] = 0xCAFEu;
  initial_config.disabled_cipher_suites = disabled_ciphers;
  EXPECT_CALL(observer, OnSSLContextConfigChanged()).Times(1);
  mock_service.SetSSLContextConfig(initial_config);

  // Ensure that removing a disabled cipher suite, while still keeping some
  // cipher suites disabled, triggers an update.
  disabled_ciphers.pop_back();
  initial_config.disabled_cipher_suites = disabled_ciphers;
  EXPECT_CALL(observer, OnSSLContextConfigChanged()).Times(1);
  mock_service.SetSSLContextConfig(initial_config);

  // Test that changing the named groups config triggers an update.
  initial_config.supported_named_groups = {
      {.group_id = SSL_GROUP_X25519, .send_key_share = true},
      {.group_id = SSL_GROUP_SECP256R1, .send_key_share = false},
  };
  EXPECT_CALL(observer, OnSSLContextConfigChanged()).Times(1);
  mock_service.SetSSLContextConfig(initial_config);

  initial_config.supported_named_groups->pop_back();
  EXPECT_CALL(observer, OnSSLContextConfigChanged()).Times(1);
  mock_service.SetSSLContextConfig(initial_config);

  mock_service.RemoveObserver(&observer);
}

class SSLContextConfigSupportedGroupsTest
    : public testing::TestWithParam<bool> {
 protected:
  bool PreferP384() const { return GetParam(); }
};

INSTANTIATE_TEST_SUITE_P(All,
                         SSLContextConfigSupportedGroupsTest,
                         testing::Bool());

TEST_P(SSLContextConfigSupportedGroupsTest, GetSupportedGroups) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatureState(features::kTLSKeyExchangeECCPreferP384,
                                    PreferP384());

  SSLContextConfig config;
  EXPECT_FALSE(config.supported_named_groups.has_value());

  // Verify the defaults.
  std::vector<uint16_t> expected_supported_groups =
      PreferP384()
          ? std::vector<uint16_t>{SSL_GROUP_X25519_MLKEM768,
                                  SSL_GROUP_SECP384R1, SSL_GROUP_X25519,
                                  SSL_GROUP_SECP256R1}
          : std::vector<uint16_t>{SSL_GROUP_X25519_MLKEM768, SSL_GROUP_X25519,
                                  SSL_GROUP_SECP256R1, SSL_GROUP_SECP384R1};
  std::vector<uint16_t> expected_key_shares =
      PreferP384()
          ? std::vector<uint16_t>{SSL_GROUP_X25519_MLKEM768,
                                  SSL_GROUP_SECP384R1, SSL_GROUP_X25519}
          : std::vector<uint16_t>{SSL_GROUP_X25519_MLKEM768, SSL_GROUP_X25519};

  EXPECT_EQ(config.GetSupportedGroups(), expected_supported_groups);
  EXPECT_EQ(config.GetSupportedGroups(/*key_shares_only=*/true),
            expected_key_shares);
  EXPECT_FALSE(config.supported_named_groups.has_value());

  // Verify an explicit `supported_named_groups` overrides the defaults.
  config.supported_named_groups = {
      {.group_id = SSL_GROUP_X25519_MLKEM768, .send_key_share = true},
      {.group_id = SSL_GROUP_X25519, .send_key_share = true},
      {.group_id = SSL_GROUP_SECP256R1, .send_key_share = false},
  };
  EXPECT_THAT(config.GetSupportedGroups(),
              testing::ElementsAre(SSL_GROUP_X25519_MLKEM768, SSL_GROUP_X25519,
                                   SSL_GROUP_SECP256R1));
  EXPECT_THAT(
      config.GetSupportedGroups(/*key_shares_only=*/true),
      testing::ElementsAre(SSL_GROUP_X25519_MLKEM768, SSL_GROUP_X25519));

  // Removing a non-key-share group leaves key shares unchanged.
  config.supported_named_groups->pop_back();
  EXPECT_THAT(
      config.GetSupportedGroups(),
      testing::ElementsAre(SSL_GROUP_X25519_MLKEM768, SSL_GROUP_X25519));
  EXPECT_THAT(
      config.GetSupportedGroups(/*key_shares_only=*/true),
      testing::ElementsAre(SSL_GROUP_X25519_MLKEM768, SSL_GROUP_X25519));
}

TEST(SSLContextConfigTest, TrustAnchorIDsDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kTLSTrustAnchorIDs);

  SSLContextConfig config;

  EXPECT_FALSE(config.ShouldAdvertiseTrustAnchorIDs());

  config.trust_anchor_ids = {0x00, 0x02, 0x01, 0x11};

  EXPECT_FALSE(config.ShouldAdvertiseTrustAnchorIDs());
}

TEST(SSLContextConfigTest, RequestServerPadding) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(features::kAddTLSServerHandshakePadding);
    SSLContextConfig config;
    EXPECT_EQ(std::nullopt, config.RequestServerPadding());
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        features::kAddTLSServerHandshakePadding,
        {{"AddTLSServerHandshakePaddingBytes", "128"}});
    SSLContextConfig config;
    EXPECT_EQ(128, config.RequestServerPadding());
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        features::kAddTLSServerHandshakePadding,
        {{"AddTLSServerHandshakePaddingBytes", "0"}});
    SSLContextConfig config;
    EXPECT_EQ(0, config.RequestServerPadding());
  }
}

TEST(SSLContextConfigTest, TrustAnchorIDs) {
  base::test::ScopedFeatureList feature_list{features::kTLSTrustAnchorIDs};
  SSLContextConfig config;

  EXPECT_FALSE(config.ShouldAdvertiseTrustAnchorIDs());

  const std::vector<uint8_t> kTaiList1 = {0x00, 0x02, 0x01, 0x11};
  config.trust_anchor_ids = kTaiList1;
  EXPECT_TRUE(config.ShouldAdvertiseTrustAnchorIDs());
  EXPECT_EQ(config.SelectAllTrustAnchorIDs(), kTaiList1);

  const std::vector<uint8_t> kTaiList2 = {0x00, 0x02, 0x01, 0x21};
  config.time_bound_trust_anchor_ids = TimeBoundTrustAnchorIDs{
      .max_usable_time = base::Time::Now() + base::Seconds(1000),
      .trust_anchor_ids = kTaiList2};
  EXPECT_TRUE(config.ShouldAdvertiseTrustAnchorIDs());
  EXPECT_EQ(config.SelectAllTrustAnchorIDs(), kTaiList2);

  config.time_bound_trust_anchor_ids->max_usable_time =
      base::Time::Now() - base::Seconds(10);
  EXPECT_TRUE(config.ShouldAdvertiseTrustAnchorIDs());
  EXPECT_EQ(config.SelectAllTrustAnchorIDs(), kTaiList1);
}

}  // namespace net
