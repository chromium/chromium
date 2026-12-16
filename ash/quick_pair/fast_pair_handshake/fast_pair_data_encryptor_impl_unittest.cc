// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/quick_pair/fast_pair_handshake/fast_pair_data_encryptor_impl.h"

#include <stddef.h>
#include <stdint.h>

#include <array>

#include "ash/quick_pair/common/protocol.h"
#include "ash/quick_pair/fast_pair_handshake/fast_pair_data_encryptor.h"
#include "ash/quick_pair/repository/fake_fast_pair_repository.h"
#include "base/base64.h"
#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "chromeos/ash/services/quick_pair/mock_quick_pair_process_manager.h"
#include "chromeos/ash/services/quick_pair/public/cpp/fast_pair_message_type.h"
#include "chromeos/ash/services/quick_pair/quick_pair_process.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

const std::array<uint8_t, kBlockSizeBytes> kResponseBytes = {
    0x01, 0x5E, 0x3F, 0x45, 0x61, 0xC3, 0x32, 0x1D,
    0xA0, 0xBA, 0xF0, 0xBB, 0x95, 0x1F, 0xF7, 0xB6};

const std::array<uint8_t, 6> kResponseAddressBytes = {0x5E, 0x3F, 0x45,
                                                      0x61, 0xC3, 0x32};

const std::array<uint8_t, 9> kResponseSaltBytes = {0x1D, 0xA0, 0xBA, 0xF0, 0xBB,
                                                   0x95, 0x1F, 0xF7, 0xB6};

const std::array<uint8_t, kBlockSizeBytes> kPasskeyBytes = {
    0x02, 0x5E, 0x3F, 0x45, 0x61, 0xC3, 0x32, 0x1D,
    0xA0, 0xBA, 0xF0, 0xBB, 0x95, 0x1F, 0xF7, 0xB6};

const std::array<uint8_t, kBlockSizeBytes> kProviderPasskeyBytes = {
    0x03, 0x5E, 0x3F, 0x45, 0x61, 0xC3, 0x32, 0x1D,
    0xA0, 0xBA, 0xF0, 0xBB, 0x95, 0x1F, 0xF7, 0xB6};

constexpr uint32_t kPasskey = 0x5E3F45;

const std::array<uint8_t, 12> kPasskeySaltBytes = {
    0x61, 0xC3, 0x32, 0x1D, 0xA0, 0xBA, 0xF0, 0xBB, 0x95, 0x1F, 0xF7, 0xB6};

constexpr std::array<uint8_t, 16> kAccountKey = {
    0xA0, 0xBA, 0xF0, 0xBB, 0x95, 0x1F, 0xF7, 0xB6,
    0xCF, 0x5E, 0x3F, 0x45, 0x61, 0xC3, 0x32, 0x1D};

const char kPublicAntiSpoof[] =
    "Wuyr48lD3txnUhGiMF1IfzlTwRxxe+wMB1HLzP+"
    "0wVcljfT3XPoiy1fntlneziyLD5knDVAJSE+RM/zlPRP/Jg==";
const char kInvalidPublicAntiSpoof[] = "";

constexpr char kValidModelId[] = "718c17";
constexpr char kTestAddress[] = "test_address";

}  // namespace

namespace ash {
namespace quick_pair {

// This controls the protocol we use to test.
using TestParam = bool;

class FastPairDataEncryptorImplTest : public testing::TestWithParam<TestParam> {
 public:
  void SetUp() override {
    process_manager_ = std::make_unique<MockQuickPairProcessManager>();
    quick_pair_process::SetProcessManager(process_manager_.get());
  }

  void TearDown() override { data_encryptor_.reset(); }

  void FailedSetUpNoMetadata() {
    repository_ = std::make_unique<FakeFastPairRepository>();
    // Not using the param here to control the type of device because only
    // the kFastPairInitial protocol can fail.
    device_ = base::MakeRefCounted<Device>(kValidModelId, kTestAddress,
                                           Protocol::kFastPairInitial);
    FastPairDataEncryptorImpl::Factory::CreateAsync(
        device_, base::BindOnce(
                     &FastPairDataEncryptorImplTest::OnDataEncryptorCreateAsync,
                     weak_ptr_factory_.GetWeakPtr(), base::NullCallback()));
  }

  void SuccessfulSetUp(base::span<const uint8_t> account_key) {
    repository_ = std::make_unique<FakeFastPairRepository>();
    nearby::fastpair::Device metadata;

    std::string decoded_key;
    base::Base64Decode(kPublicAntiSpoof, &decoded_key);
    metadata.mutable_anti_spoofing_key_pair()->set_public_key(decoded_key);
    repository_->SetFakeMetadata(kValidModelId, metadata);

    // The param controls which protocol we use.
    if (GetParam()) {
      device_ = base::MakeRefCounted<Device>(kValidModelId, kTestAddress,
                                             Protocol::kFastPairInitial);
    } else {
      device_ = base::MakeRefCounted<Device>(kValidModelId, kTestAddress,
                                             Protocol::kFastPairSubsequent);
    }
    device_->set_account_key(
        std::vector<uint8_t>(account_key.begin(), account_key.end()));

    FastPairDataEncryptorImpl::Factory::CreateAsync(
        device_, base::BindOnce(
                     &FastPairDataEncryptorImplTest::OnDataEncryptorCreateAsync,
                     weak_ptr_factory_.GetWeakPtr(), base::NullCallback()));
  }

  void SuccessfulSetUpToTestPublicKey() {
    repository_ = std::make_unique<FakeFastPairRepository>();
    nearby::fastpair::Device metadata;

    std::string decoded_key;
    base::Base64Decode(kPublicAntiSpoof, &decoded_key);
    metadata.mutable_anti_spoofing_key_pair()->set_public_key(decoded_key);
    repository_->SetFakeMetadata(kValidModelId, metadata);

    // Not using the param here to control the type of device because the
    // public key expectations differ for protocols
    device_ = base::MakeRefCounted<Device>(kValidModelId, kTestAddress,
                                           Protocol::kFastPairInitial);

    FastPairDataEncryptorImpl::Factory::CreateAsync(
        device_, base::BindOnce(
                     &FastPairDataEncryptorImplTest::OnDataEncryptorCreateAsync,
                     weak_ptr_factory_.GetWeakPtr(), base::NullCallback()));
  }

  void FailedSetUpNoKeyPair() {
    repository_ = std::make_unique<FakeFastPairRepository>();
    nearby::fastpair::Device metadata;

    std::string decoded_key;
    base::Base64Decode(kInvalidPublicAntiSpoof, &decoded_key);
    metadata.mutable_anti_spoofing_key_pair()->set_public_key(decoded_key);
    repository_->SetFakeMetadata(kValidModelId, metadata);

    // Not using the param here to control the type of device because only
    // the kFastPairInitial protocol can fail..
    device_ = base::MakeRefCounted<Device>(kValidModelId, kTestAddress,
                                           Protocol::kFastPairInitial);
    FastPairDataEncryptorImpl::Factory::CreateAsync(
        device_, base::BindOnce(
                     &FastPairDataEncryptorImplTest::OnDataEncryptorCreateAsync,
                     weak_ptr_factory_.GetWeakPtr(), base::NullCallback()));
  }

  void FailedSetUpWithAccountKey(
      std::optional<std::vector<uint8_t>> account_key,
      base::OnceClosure quit_closure) {
    repository_ = std::make_unique<FakeFastPairRepository>();
    // Not using the param here to control the type of device because only
    // the kFastPairSubsequent protocol uses account key.
    device_ = base::MakeRefCounted<Device>(kValidModelId, kTestAddress,
                                           Protocol::kFastPairSubsequent);
    if (account_key) {
      device_->set_account_key(*account_key);
    }
    FastPairDataEncryptorImpl::Factory::CreateAsync(
        device_, base::BindOnce(
                     &FastPairDataEncryptorImplTest::OnDataEncryptorCreateAsync,
                     weak_ptr_factory_.GetWeakPtr(), std::move(quit_closure)));
  }

  void OnDataEncryptorCreateAsync(
      base::OnceClosure quit_closure,
      std::unique_ptr<FastPairDataEncryptor> fast_pair_data_encryptor) {
    data_encryptor_ = std::move(fast_pair_data_encryptor);
    if (quit_closure) {
      std::move(quit_closure).Run();
    }
  }

  const std::array<uint8_t, kBlockSizeBytes> EncryptBytes() {
    return data_encryptor_->EncryptBytes(kResponseBytes);
  }

  void ParseDecryptedResponse(const std::array<uint8_t, kBlockSizeBytes>&
                                  response_bytes = kResponseBytes) {
    const std::array<uint8_t, kBlockSizeBytes> bytes =
        data_encryptor_->EncryptBytes(response_bytes);

    data_encryptor_->ParseDecryptedResponse(
        std::vector<uint8_t>(bytes.begin(), bytes.end()),
        base::BindOnce(
            &FastPairDataEncryptorImplTest::ParseDecryptedResponseCallback,
            weak_ptr_factory_.GetWeakPtr()));
  }

  void ParseDecryptedResponseInvalidBytes() {
    const std::array<uint8_t, kBlockSizeBytes> bytes =
        data_encryptor_->EncryptBytes(kResponseBytes);

    data_encryptor_->ParseDecryptedResponse(
        std::vector<uint8_t>(bytes.begin() + 3, bytes.end()),
        base::BindOnce(
            &FastPairDataEncryptorImplTest::ParseDecryptedResponseCallback,
            weak_ptr_factory_.GetWeakPtr()));
  }

  void ParseDecryptedResponseCallback(
      const std::optional<DecryptedResponse>& response) {
    response_callback_called_ = true;
    response_ = response;
  }

  void ParseDecryptedPasskey(
      const std::array<uint8_t, kBlockSizeBytes>& passkey_bytes) {
    const std::array<uint8_t, kBlockSizeBytes> bytes =
        data_encryptor_->EncryptBytes(passkey_bytes);

    data_encryptor_->ParseDecryptedPasskey(
        std::vector<uint8_t>(bytes.begin(), bytes.end()),
        base::BindOnce(
            &FastPairDataEncryptorImplTest::ParseDecryptedPasskeyCallback,
            weak_ptr_factory_.GetWeakPtr()));
  }

  void ParseDecryptedPasskeyInvalidBytes() {
    const std::array<uint8_t, kBlockSizeBytes> bytes =
        data_encryptor_->EncryptBytes(kPasskeyBytes);

    data_encryptor_->ParseDecryptedPasskey(
        std::vector<uint8_t>(bytes.begin() + 3, bytes.end()),
        base::BindOnce(
            &FastPairDataEncryptorImplTest::ParseDecryptedPasskeyCallback,
            weak_ptr_factory_.GetWeakPtr()));
  }

  void ParseDecryptedPasskeyCallback(
      const std::optional<DecryptedPasskey>& passkey) {
    passkey_callback_called_ = true;
    passkey_ = passkey;
  }

 protected:
  std::unique_ptr<FastPairDataEncryptor> data_encryptor_;
  bool response_callback_called_ = false;
  std::optional<DecryptedResponse> response_ = std::nullopt;
  bool passkey_callback_called_ = false;
  std::optional<DecryptedPasskey> passkey_ = std::nullopt;
  std::unique_ptr<MockQuickPairProcessManager> process_manager_;

 private:
  scoped_refptr<Device> device_;
  std::unique_ptr<FakeFastPairRepository> repository_;
  base::test::TaskEnvironment task_environment_;
  base::WeakPtrFactory<FastPairDataEncryptorImplTest> weak_ptr_factory_{this};
};

TEST_P(FastPairDataEncryptorImplTest, FailedSetUpNoMetadata) {
  EXPECT_FALSE(data_encryptor_);
  FailedSetUpNoMetadata();
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(data_encryptor_);
}

TEST_P(FastPairDataEncryptorImplTest, SuccessfulSetUp) {
  EXPECT_FALSE(data_encryptor_);
  SuccessfulSetUp(kAccountKey);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(data_encryptor_);
}

TEST_P(FastPairDataEncryptorImplTest, EncryptBytes) {
  SuccessfulSetUp(kAccountKey);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(data_encryptor_);
  EXPECT_FALSE(EncryptBytes().empty());
}

TEST_P(FastPairDataEncryptorImplTest, ParseDecryptedResponse) {
  SuccessfulSetUp(kAccountKey);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(data_encryptor_);
  // The response block is decrypted in-process using the locally held secret
  // key; the utility process must not be consulted.
  EXPECT_CALL(*process_manager_, GetProcessReference).Times(0);
  ParseDecryptedResponse();
  EXPECT_FALSE(response_callback_called_);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(response_callback_called_);
  ASSERT_TRUE(response_.has_value());
  EXPECT_EQ(response_->message_type,
            FastPairMessageType::kKeyBasedPairingResponse);
  EXPECT_EQ(response_->address_bytes, kResponseAddressBytes);
  EXPECT_EQ(response_->salt, kResponseSaltBytes);
}

TEST_P(FastPairDataEncryptorImplTest, ParseDecryptedPasskey) {
  SuccessfulSetUp(kAccountKey);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(data_encryptor_);
  // The passkey block is decrypted in-process using the locally held secret
  // key; the utility process must not be consulted.
  EXPECT_CALL(*process_manager_, GetProcessReference).Times(0);
  ParseDecryptedPasskey(kPasskeyBytes);
  EXPECT_FALSE(passkey_callback_called_);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(passkey_callback_called_);
  ASSERT_TRUE(passkey_.has_value());
  EXPECT_EQ(passkey_->message_type, FastPairMessageType::kSeekersPasskey);
  EXPECT_EQ(passkey_->passkey, kPasskey);
  EXPECT_EQ(passkey_->salt, kPasskeySaltBytes);
}

TEST_P(FastPairDataEncryptorImplTest, ParseDecryptedPasskey_ProviderPasskey) {
  SuccessfulSetUp(kAccountKey);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(data_encryptor_);
  EXPECT_CALL(*process_manager_, GetProcessReference).Times(0);
  ParseDecryptedPasskey(kProviderPasskeyBytes);
  EXPECT_FALSE(passkey_callback_called_);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(passkey_callback_called_);
  ASSERT_TRUE(passkey_.has_value());
  EXPECT_EQ(passkey_->message_type, FastPairMessageType::kProvidersPasskey);
  EXPECT_EQ(passkey_->passkey, kPasskey);
  EXPECT_EQ(passkey_->salt, kPasskeySaltBytes);
}

TEST_P(FastPairDataEncryptorImplTest, ParseDecryptedPasskey_InvalidInputSize) {
  SuccessfulSetUp(kAccountKey);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(data_encryptor_);
  EXPECT_CALL(*process_manager_, GetProcessReference).Times(0);
  ParseDecryptedPasskeyInvalidBytes();
  EXPECT_FALSE(passkey_callback_called_);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(passkey_callback_called_);
  EXPECT_FALSE(passkey_.has_value());
}

TEST_P(FastPairDataEncryptorImplTest, ParseDecryptedResponse_InvalidInputSize) {
  SuccessfulSetUp(kAccountKey);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(data_encryptor_);
  EXPECT_CALL(*process_manager_, GetProcessReference).Times(0);
  ParseDecryptedResponseInvalidBytes();
  EXPECT_FALSE(response_callback_called_);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(response_callback_called_);
  EXPECT_FALSE(response_.has_value());
}

TEST_P(FastPairDataEncryptorImplTest,
       ParseDecryptedResponse_InvalidMessageType) {
  SuccessfulSetUp(kAccountKey);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(data_encryptor_);
  EXPECT_CALL(*process_manager_, GetProcessReference).Times(0);
  // kProviderPasskeyBytes has message type 0x03 (not a Key-Based Pairing
  // response).
  ParseDecryptedResponse(kProviderPasskeyBytes);
  EXPECT_FALSE(response_callback_called_);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(response_callback_called_);
  EXPECT_FALSE(response_.has_value());
}

TEST_P(FastPairDataEncryptorImplTest,
       ParseDecryptedPasskey_InvalidMessageType) {
  SuccessfulSetUp(kAccountKey);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(data_encryptor_);
  EXPECT_CALL(*process_manager_, GetProcessReference).Times(0);
  // kResponseBytes has message type 0x01 (not a Passkey message).
  ParseDecryptedPasskey(kResponseBytes);
  EXPECT_FALSE(passkey_callback_called_);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(passkey_callback_called_);
  EXPECT_FALSE(passkey_.has_value());
}

TEST_P(FastPairDataEncryptorImplTest, NoKeyPair) {
  FailedSetUpNoKeyPair();
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(data_encryptor_);
}

TEST_P(FastPairDataEncryptorImplTest, NoAccountKey) {
  EXPECT_FALSE(data_encryptor_);
  base::RunLoop run_loop;
  FailedSetUpWithAccountKey(std::nullopt, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(data_encryptor_);
}

TEST_P(FastPairDataEncryptorImplTest, EmptyAccountKey) {
  EXPECT_FALSE(data_encryptor_);
  base::RunLoop run_loop;
  FailedSetUpWithAccountKey(std::vector<uint8_t>{}, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(data_encryptor_);
}

TEST_P(FastPairDataEncryptorImplTest, UndersizedAccountKey) {
  EXPECT_FALSE(data_encryptor_);
  base::RunLoop run_loop;
  FailedSetUpWithAccountKey(std::vector<uint8_t>{0x04}, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(data_encryptor_);
}

TEST_P(FastPairDataEncryptorImplTest, OversizedAccountKey) {
  EXPECT_FALSE(data_encryptor_);
  base::RunLoop run_loop;
  FailedSetUpWithAccountKey(std::vector<uint8_t>(20, 0x01),
                            run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(data_encryptor_);
}

TEST_P(FastPairDataEncryptorImplTest, GetPublicKey) {
  SuccessfulSetUpToTestPublicKey();
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(data_encryptor_);
  EXPECT_CALL(*process_manager_, GetProcessReference).Times(0);
  ParseDecryptedPasskey(kPasskeyBytes);
  base::RunLoop().RunUntilIdle();
  EXPECT_NE(data_encryptor_->GetPublicKey(), std::nullopt);
}

TEST_P(FastPairDataEncryptorImplTest, CreateAdditionalDataPacket_Success) {
  // // Values from Fast Pair Spec successful test:
  // //
  // https://developers.google.com/nearby/fast-pair/specifications/appendix/testcases#encode_personalized_name_to_additional_data_packet
  const std::string input_string = "Someone's Google Headphone";
  std::vector<uint8_t> input{input_string.begin(), input_string.end()};

  std::array<uint8_t, kPrivateKeyByteSize> secret_key = {
      0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF,
      0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF};

  std::array<uint8_t, kNonceSizeBytes> nonce = {0x00, 0x01, 0x02, 0x03,
                                                0x04, 0x05, 0x06, 0x07};

  std::vector<uint8_t> expected = {
      0x55, 0xEC, 0x5E, 0x60, 0x55, 0xAF, 0x6E, 0x92, 0x00, 0x01, 0x02,
      0x03, 0x04, 0x05, 0x06, 0x07, 0xEE, 0x4A, 0x24, 0x83, 0x73, 0x80,
      0x52, 0xE4, 0x4E, 0x9B, 0x2A, 0x14, 0x5E, 0x5D, 0xDF, 0xAA, 0x44,
      0xB9, 0xE5, 0x53, 0x6A, 0xF4, 0x38, 0xE1, 0xE5, 0xC6};

  // Set up
  std::vector<uint8_t> secret_key_vec(secret_key.begin(), secret_key.end());
  SuccessfulSetUp(secret_key_vec);

  // Test only if pairing protocol is Subsequent, which occurs in
  // SuccessfulSetUp() when GetParam() == 0, so that the device's account key is
  // used as the secret key in `data_encryptor_`.
  if (!GetParam()) {
    EXPECT_EQ(data_encryptor_->CreateAdditionalDataPacket(nonce, input),
              expected);
  }
}

TEST_P(FastPairDataEncryptorImplTest,
       CreateAdditionalDataPacket_EmptyData_NoCrash) {
  std::vector<uint8_t> input = {0x53, 0x6F, 0x6D, 0x65, 0x6F, 0x6E, 0x65,
                                0x27, 0x73, 0x20, 0x47, 0x6F, 0x6F, 0x67,
                                0x6C, 0x65, 0x20, 0x48, 0x65, 0x61, 0x64,
                                0x70, 0x68, 0x6F, 0x6E, 0x65};

  std::array<uint8_t, kPrivateKeyByteSize> secret_key = {
      0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF,
      0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF};

  std::array<uint8_t, kNonceSizeBytes> nonce = {0x00, 0x01, 0x02, 0x03,
                                                0x04, 0x05, 0x06, 0x07};

  // Set up
  std::vector<uint8_t> secret_key_vec(secret_key.begin(), secret_key.end());
  SuccessfulSetUp(secret_key_vec);

  // Test only if pairing protocol is Subsequent, which occurs in
  // SuccessfulSetUp() when GetParam() == 0, so that the device's account key is
  // used as the secret key in `data_encryptor_`.
  if (!GetParam()) {
    data_encryptor_->CreateAdditionalDataPacket(nonce, input);
  }
}

TEST_P(FastPairDataEncryptorImplTest, VerifyEncryptedAdditionalData_Success) {
  // Values from Fast Pair Spec successful test:
  // https://developers.google.com/nearby/fast-pair/specifications/appendix/testcases#hmac-sha256
  std::vector<uint8_t> encrypted_additional_data{
      0xEE, 0x4A, 0x24, 0x83, 0x73, 0x80, 0x52, 0xE4, 0x4E,
      0x9B, 0x2A, 0x14, 0x5E, 0x5D, 0xDF, 0xAA, 0x44, 0xB9,
      0xE5, 0x53, 0x6A, 0xF4, 0x38, 0xE1, 0xE5, 0xC6};

  std::array<uint8_t, kPrivateKeyByteSize> secret_key = {
      0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF,
      0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF};

  std::array<uint8_t, kNonceSizeBytes> nonce = {0x00, 0x01, 0x02, 0x03,
                                                0x04, 0x05, 0x06, 0x07};

  std::array<uint8_t, kHmacVerifyLenBytes> expected = {0x55, 0xEC, 0x5E, 0x60,
                                                       0x55, 0xAF, 0x6E, 0x92};

  // Set up
  std::vector<uint8_t> secret_key_vec(secret_key.begin(), secret_key.end());
  SuccessfulSetUp(secret_key_vec);

  // Test only if pairing protocol is Subsequent, which occurs in
  // SuccessfulSetUp() when GetParam() == 0, so that the device's account key is
  // used as the secret key in `data_encryptor_`.
  if (!GetParam()) {
    EXPECT_TRUE(data_encryptor_->VerifyEncryptedAdditionalData(
        expected, nonce, encrypted_additional_data));
  }
}

TEST_P(FastPairDataEncryptorImplTest, VerifyEncryptedAdditionalData_Failure) {
  // Values from Fast Pair Spec successful test:
  // https://developers.google.com/nearby/fast-pair/specifications/appendix/testcases#hmac-sha256
  std::vector<uint8_t> encrypted_additional_data{
      0xEE, 0x4A, 0x24, 0x83, 0x73, 0x80, 0x52, 0xE4, 0x4E,
      0x9B, 0x2A, 0x14, 0x5E, 0x5D, 0xDF, 0xAA, 0x44, 0xB9,
      0xE5, 0x53, 0x6A, 0xF4, 0x38, 0xE1, 0xE5, 0xC6};

  std::array<uint8_t, kPrivateKeyByteSize> secret_key = {
      0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF,
      0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF};

  std::array<uint8_t, kNonceSizeBytes> nonce = {0x00, 0x01, 0x02, 0x03,
                                                0x04, 0x05, 0x06, 0x07};

  std::array<uint8_t, kHmacVerifyLenBytes> expected = {0x00, 0x01, 0x02, 0x03,
                                                       0x04, 0x05, 0x06, 0x07};

  // Set up
  std::vector<uint8_t> secret_key_vec(secret_key.begin(), secret_key.end());
  SuccessfulSetUp(secret_key_vec);

  // Test only if pairing protocol is Subsequent, which occurs in
  // SuccessfulSetUp() when GetParam() == 0, so that the device's account key is
  // used as the secret key in `data_encryptor_`.
  if (!GetParam()) {
    EXPECT_FALSE(data_encryptor_->VerifyEncryptedAdditionalData(
        expected, nonce, encrypted_additional_data));
  }
}

INSTANTIATE_TEST_SUITE_P(FastPairDataEncryptorImplTest,
                         FastPairDataEncryptorImplTest,
                         testing::Bool());

}  // namespace quick_pair
}  // namespace ash
