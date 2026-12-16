// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/login/login_client_cert_usage_observer.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/test_future.h"
#include "chrome/browser/ash/certificate_provider/certificate_provider_service.h"
#include "chrome/browser/ash/certificate_provider/certificate_provider_service_factory.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_types.h"
#include "chromeos/ash/components/login/auth/public/challenge_response_key.h"
#include "chromeos/components/certificate_provider/certificate_info.h"
#include "chromeos/components/certificate_provider/certificate_provider.h"
#include "components/keyed_service/core/keyed_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "net/base/net_errors.h"
#include "net/cert/asn1_util.h"
#include "net/cert/x509_certificate.h"
#include "net/cert/x509_util.h"
#include "net/ssl/client_cert_identity.h"
#include "net/ssl/ssl_private_key.h"
#include "net/test/cert_test_util.h"
#include "net/test/test_data_directory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/boringssl/src/include/openssl/ssl.h"

namespace ash {
namespace {

constexpr char kExtensionId[] = "extension1";

struct TestDelegate : public chromeos::CertificateProviderService::Delegate {
  // chromeos::CertificateProviderService::Delegate:
  std::vector<std::string> CertificateProviderExtensions() override {
    return {};
  }

  void BroadcastCertificateRequest(int cert_request_id) override {}

  bool DispatchSignRequestToExtension(
      const std::string& extension_id,
      int sign_request_id,
      uint16_t algorithm,
      const scoped_refptr<net::X509Certificate>& certificate,
      base::span<const uint8_t> input) override {
    last_sign_request_id = sign_request_id;
    return true;
  }

  std::optional<int> last_sign_request_id;
};

std::unique_ptr<KeyedService> CreateCertificateProviderService(
    content::BrowserContext* context) {
  return std::make_unique<chromeos::CertificateProviderService>();
}

}  // namespace

class LoginClientCertUsageObserverTest : public testing::Test {
 public:
  void SetUp() override {
    ASSERT_TRUE(testing_profile_manager_.SetUp());
    TestingProfile* signin_profile =
        testing_profile_manager_.CreateTestingProfile(
            kSigninBrowserContextBaseName);
    ASSERT_TRUE(signin_profile);

    chromeos::CertificateProviderServiceFactory::GetInstance()
        ->SetTestingFactory(
            signin_profile,
            base::BindRepeating(&CreateCertificateProviderService));
    service_ =
        chromeos::CertificateProviderServiceFactory::GetForBrowserContext(
            signin_profile);
    ASSERT_TRUE(service_);

    auto delegate = std::make_unique<TestDelegate>();
    delegate_ = delegate.get();
    service_->SetDelegate(std::move(delegate));

    cert_ =
        net::ImportCertFromFile(net::GetTestCertsDirectory(), "client_1.pem");
    ASSERT_TRUE(cert_);

    chromeos::certificate_provider::CertificateInfo cert_info;
    cert_info.certificate = cert_;
    cert_info.supported_algorithms.push_back(SSL_SIGN_RSA_PKCS1_SHA256);
    service_->SetCertificatesProvidedByExtension(kExtensionId, {cert_info});

    certificate_provider_ = service_->CreateCertificateProvider();
    observer_ = std::make_unique<LoginClientCertUsageObserver>();
  }

  void TearDown() override {
    observer_.reset();
    certificate_provider_.reset();
    delegate_ = nullptr;
    service_ = nullptr;
    testing_profile_manager_.DeleteAllTestingProfiles();
  }

 protected:
  void SignWithRequestType(
      chromeos::certificate_provider::CertificateRequestType request_type) {
    base::test::TestFuture<net::ClientCertIdentityList> certs_future;
    certificate_provider_->GetCertificates(request_type,
                                           certs_future.GetCallback());
    net::ClientCertIdentityList certs = certs_future.Take();
    ASSERT_EQ(1u, certs.size());

    base::test::TestFuture<scoped_refptr<net::SSLPrivateKey>> key_future;
    certs[0]->AcquirePrivateKey(key_future.GetCallback());
    scoped_refptr<net::SSLPrivateKey> private_key = key_future.Take();
    ASSERT_TRUE(private_key);

    delegate_->last_sign_request_id.reset();
    base::test::TestFuture<net::Error, const std::vector<uint8_t>&> sign_future;
    const std::vector<uint8_t> input = {1, 2, 3};
    private_key->Sign(SSL_SIGN_RSA_PKCS1_SHA256, input,
                      sign_future.GetCallback());
    ASSERT_TRUE(delegate_->last_sign_request_id.has_value());

    const std::vector<uint8_t> signature = {5, 7, 8};
    ASSERT_TRUE(service_->ReplyToSignRequest(
        kExtensionId, *delegate_->last_sign_request_id, signature));
    EXPECT_EQ(net::OK, sign_future.Get<0>());
    EXPECT_EQ(signature, sign_future.Get<1>());
  }

  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager testing_profile_manager_{
      TestingBrowserProcess::GetGlobal()};
  raw_ptr<chromeos::CertificateProviderService> service_ = nullptr;
  raw_ptr<TestDelegate> delegate_ = nullptr;
  std::unique_ptr<chromeos::certificate_provider::CertificateProvider>
      certificate_provider_;
  std::unique_ptr<LoginClientCertUsageObserver> observer_;
  scoped_refptr<net::X509Certificate> cert_;
};

TEST_F(LoginClientCertUsageObserverTest, RecordsDirectTlsServerSign) {
  SignWithRequestType(
      chromeos::certificate_provider::CertificateRequestType::kTlsServer);

  EXPECT_TRUE(observer_->ClientCertsWereUsed());
  scoped_refptr<net::X509Certificate> used_cert;
  std::vector<ChallengeResponseKey::SignatureAlgorithm> algorithms;
  std::string extension_id;
  ASSERT_TRUE(
      observer_->GetOnlyUsedClientCert(&used_cert, &algorithms, &extension_id));
  EXPECT_TRUE(cert_->EqualsExcludingChain(used_cert.get()));
  EXPECT_EQ(kExtensionId, extension_id);
}

TEST_F(LoginClientCertUsageObserverTest, IgnoresProxyTlsSign) {
  SignWithRequestType(
      chromeos::certificate_provider::CertificateRequestType::kTlsProxy);

  EXPECT_FALSE(observer_->ClientCertsWereUsed());
}

TEST_F(LoginClientCertUsageObserverTest, IgnoresNonTlsSign) {
  SignWithRequestType(
      chromeos::certificate_provider::CertificateRequestType::kNonTls);

  EXPECT_FALSE(observer_->ClientCertsWereUsed());
}

TEST_F(LoginClientCertUsageObserverTest, IgnoresSpkiSign) {
  std::string_view spki_piece;
  ASSERT_TRUE(net::asn1::ExtractSPKIFromDERCert(
      net::x509_util::CryptoBufferAsStringPiece(cert_->cert_buffer()),
      &spki_piece));

  delegate_->last_sign_request_id.reset();
  base::test::TestFuture<net::Error, const std::vector<uint8_t>&> sign_future;
  const std::vector<uint8_t> input = {1, 2, 3};
  service_->RequestSignatureBySpki(
      std::string(spki_piece), SSL_SIGN_RSA_PKCS1_SHA256, input,
      /*authenticating_user_account_id=*/{}, sign_future.GetCallback());
  ASSERT_TRUE(delegate_->last_sign_request_id.has_value());

  const std::vector<uint8_t> signature = {5, 7, 8};
  ASSERT_TRUE(service_->ReplyToSignRequest(
      kExtensionId, *delegate_->last_sign_request_id, signature));
  EXPECT_EQ(net::OK, sign_future.Get<0>());
  EXPECT_EQ(signature, sign_future.Get<1>());

  EXPECT_FALSE(observer_->ClientCertsWereUsed());
}

}  // namespace ash
