// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/unexportable_keys/unexportable_key_tasks.h"

#include <memory>
#include <optional>

#include "base/check_deref.h"
#include "base/containers/to_vector.h"
#include "base/memory/scoped_refptr.h"
#include "base/trace_event/typed_macros.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "base/types/optional_util.h"
#include "components/unexportable_keys/background_task_type.h"
#include "components/unexportable_keys/ref_counted_unexportable_key.h"
#include "components/unexportable_keys/service_error.h"
#include "crypto/keypair.h"
#include "crypto/sign.h"
#include "crypto/unexportable_key.h"

namespace unexportable_keys {

namespace {

bool IsKeyCompatibleWithAlgorithm(const crypto::keypair::PublicKey& key,
                                  crypto::sign::SignatureKind algorithm) {
  using enum crypto::sign::SignatureKind;
  switch (algorithm) {
    case RSA_PKCS1_SHA1:
    case RSA_PKCS1_SHA256:
    case RSA_PKCS1_SHA384:
    case RSA_PKCS1_SHA512:
    case RSA_PSS_SHA256:
    case RSA_PSS_SHA384:
    case RSA_PSS_SHA512:
      return key.IsRsa();
    case ECDSA_SHA1:
    case ECDSA_SHA256:
    case ECDSA_SHA384:
    case ECDSA_SHA512:
      return key.IsEc();
    case ED25519:
      return key.IsEd25519();
    case MLDSA_44:
      return key.IsMldsa44();
    case MLDSA_65:
      return key.IsMldsa65();
    case MLDSA_87:
      return key.IsMldsa87();
  }
}

ServiceErrorOr<std::vector<scoped_refptr<RefCountedUnexportableSigningKey>>>
GetAllKeysSlowly(crypto::UnexportableKeyProvider* key_provider,
                 void* task_ptr_for_tracing) {
  TRACE_EVENT("browser", "unexportable_keys::GetAllKeysSlowly",
              perfetto::Flow::FromPointer(task_ptr_for_tracing));
  CHECK(key_provider);

  ASSIGN_OR_RETURN(
      std::vector<std::unique_ptr<crypto::UnexportableSigningKey>> keys,
      CHECK_DEREF(key_provider->AsStatefulUnexportableKeyProvider())
          .GetAllKeysSlowly(),
      base::unexpected(ServiceError::kCryptoApiFailed));

  return base::ToVector(std::move(keys), [](auto& key) {
    return MakeRefCountedUnexportableSigningKey(std::move(key));
  });
}

ServiceErrorOr<scoped_refptr<RefCountedUnexportableSigningKey>>
GenerateSigningKeySlowly(
    crypto::UnexportableKeyProvider* key_provider,
    base::span<const crypto::sign::SignatureKind> acceptable_algorithms,
    void* task_ptr_for_tracing) {
  TRACE_EVENT("browser", "unexportable_keys::GenerateSigningKeySlowly",
              perfetto::Flow::FromPointer(task_ptr_for_tracing));
  CHECK(key_provider);
  if (!key_provider->SelectAlgorithm(acceptable_algorithms).has_value()) {
    return base::unexpected(ServiceError::kAlgorithmNotSupported);
  }
  auto key = key_provider->GenerateSigningKeySlowly(acceptable_algorithms);
  if (!key) {
    return base::unexpected(ServiceError::kCryptoApiFailed);
  }
  return MakeRefCountedUnexportableSigningKey(std::move(key));
}

ServiceErrorOr<scoped_refptr<RefCountedUnexportableSigningKey>>
FromWrappedSigningKeySlowly(crypto::UnexportableKeyProvider* key_provider,
                            base::span<const uint8_t> wrapped_key,
                            void* task_ptr_for_tracing) {
  TRACE_EVENT("browser", "unexportable_keys::FromWrappedSigningKeySlowly",
              perfetto::Flow::FromPointer(task_ptr_for_tracing));
  CHECK(key_provider);
  auto key = key_provider->FromWrappedSigningKeySlowly(wrapped_key);
  if (!key) {
    return base::unexpected(ServiceError::kCryptoApiFailed);
  }
  return MakeRefCountedUnexportableSigningKey(std::move(key));
}

ServiceErrorOr<std::vector<uint8_t>> SignSlowlyWithRefCountedKey(
    scoped_refptr<RefCountedUnexportableSigningKey> signing_key,
    base::span<const uint8_t> data,
    void* task_ptr_for_tracing) {
  TRACE_EVENT("browser", "unexportable_keys::SignSlowlyWithRefCountedKey",
              perfetto::Flow::FromPointer(task_ptr_for_tracing));
  CHECK(signing_key);
  std::optional<std::vector<uint8_t>> signature =
      signing_key->key().SignSlowly(data);
  if (!signature.has_value()) {
    return base::unexpected(ServiceError::kCryptoApiFailed);
  }
  // The analysis has proven that the returned signature does not always verify
  // correctly. This is a very rare occurrence. Return an error if it does
  // happen to force the retry mechanism to kick in as it is very likely to
  // succeed on the next attempt.
  std::optional<crypto::keypair::PublicKey> public_key =
      crypto::keypair::PublicKey::FromSubjectPublicKeyInfo(
          signing_key->key().GetSubjectPublicKeyInfo());
  if (!public_key) {
    return base::unexpected(ServiceError::kVerifySignatureFailed);
  }
  if (!IsKeyCompatibleWithAlgorithm(*public_key,
                                    signing_key->key().Algorithm())) {
    return base::unexpected(ServiceError::kVerifySignatureFailed);
  }
  if (!crypto::sign::Verify(signing_key->key().Algorithm(), *public_key, data,
                            *signature)) {
    return base::unexpected(ServiceError::kVerifySignatureFailed);
  }
  return *std::move(signature);
}

ServiceErrorOr<size_t> DeleteKeysSlowly(
    crypto::UnexportableKeyProvider* key_provider,
    base::span<const scoped_refptr<RefCountedUnexportableSigningKey>> keys,
    void* task_ptr_for_tracing) {
  TRACE_EVENT("browser", "unexportable_keys::DeleteKeysSlowly",
              perfetto::Flow::FromPointer(task_ptr_for_tracing));
  return base::OptionalToExpected(
      CHECK_DEREF(key_provider->AsStatefulUnexportableKeyProvider())
          .DeleteKeysSlowly(
              base::ToVector(keys, [](auto& key) { return &key->key(); })),
      ServiceError::kCryptoApiFailed);
}

ServiceErrorOr<size_t> DeleteAllKeysSlowly(
    crypto::UnexportableKeyProvider* key_provider,
    void* task_ptr_for_tracing) {
  TRACE_EVENT("browser", "unexportable_keys::DeleteAllKeysSlowly",
              perfetto::Flow::FromPointer(task_ptr_for_tracing));

  return base::OptionalToExpected(
      CHECK_DEREF(key_provider->AsStatefulUnexportableKeyProvider())
          .DeleteAllKeysSlowly(),
      ServiceError::kCryptoApiFailed);
}

ServiceErrorOr<scoped_refptr<RefCountedUnexportableAttestationKey>>
GenerateAttestationKeySlowly(
    crypto::UnexportableKeyProvider* key_provider,
    base::span<const crypto::sign::SignatureKind> acceptable_algorithms,
    void* task_ptr_for_tracing) {
  TRACE_EVENT("browser", "unexportable_keys::GenerateAttestationKeySlowly",
              perfetto::Flow::FromPointer(task_ptr_for_tracing));
  CHECK(key_provider);
  if (!key_provider->SelectAlgorithm(acceptable_algorithms).has_value()) {
    return base::unexpected(ServiceError::kAlgorithmNotSupported);
  }
  auto key = key_provider->GenerateAttestationKeySlowly(acceptable_algorithms);
  if (!key) {
    return base::unexpected(ServiceError::kCryptoApiFailed);
  }
  return MakeRefCountedUnexportableAttestationKey(std::move(key));
}

ServiceErrorOr<scoped_refptr<RefCountedUnexportableAttestationKey>>
FromWrappedAttestationKeySlowly(crypto::UnexportableKeyProvider* key_provider,
                                base::span<const uint8_t> wrapped_key,
                                void* task_ptr_for_tracing) {
  TRACE_EVENT("browser", "unexportable_keys::FromWrappedAttestationKeySlowly",
              perfetto::Flow::FromPointer(task_ptr_for_tracing));
  CHECK(key_provider);
  auto key = key_provider->FromWrappedAttestationKeySlowly(wrapped_key);
  if (!key) {
    return base::unexpected(ServiceError::kCryptoApiFailed);
  }
  return MakeRefCountedUnexportableAttestationKey(std::move(key));
}

ServiceErrorOr<crypto::AttestationStatement> CertifySlowly(
    scoped_refptr<RefCountedUnexportableAttestationKey> attestation_key,
    scoped_refptr<RefCountedUnexportableSigningKey> signing_key,
    base::span<const uint8_t> challenge,
    void* task_ptr_for_tracing) {
  TRACE_EVENT("browser", "unexportable_keys::CertifySlowly",
              perfetto::Flow::FromPointer(task_ptr_for_tracing));
  CHECK(attestation_key);
  CHECK(signing_key);
  return base::OptionalToExpected(
      attestation_key->key().CertifySlowly(signing_key->key(), challenge),
      ServiceError::kCryptoApiFailed);
}

}  // namespace

GetAllKeysTask::GetAllKeysTask(
    std::unique_ptr<crypto::UnexportableKeyProvider> key_provider,
    BackgroundTaskPriority priority,
    base::OnceCallback<void(GetAllKeysTask::ReturnType)> callback,
    PreReplyCallback pre_reply)
    : internal::BackgroundTaskImpl<GetAllKeysTask::ReturnType>(
          base::BindRepeating(&GetAllKeysSlowly,
                              base::Owned(std::move(key_provider)),
                              this),
          std::move(callback),
          std::move(pre_reply),
          priority,
          BackgroundTaskType::kGetAllKeys,
          /*max_retries=*/0) {}

GenerateKeyTask::GenerateKeyTask(
    std::unique_ptr<crypto::UnexportableKeyProvider> key_provider,
    base::span<const crypto::sign::SignatureKind> acceptable_algorithms,
    BackgroundTaskPriority priority,
    base::OnceCallback<void(GenerateKeyTask::ReturnType)> callback,
    PreReplyCallback pre_reply)
    : internal::BackgroundTaskImpl<GenerateKeyTask::ReturnType>(
          base::BindRepeating(&GenerateSigningKeySlowly,
                              base::Owned(std::move(key_provider)),
                              base::ToVector(acceptable_algorithms),
                              this),
          std::move(callback),
          std::move(pre_reply),
          priority,
          BackgroundTaskType::kGenerateKey,
          /*max_retries=*/0) {}

FromWrappedKeyTask::FromWrappedKeyTask(
    std::unique_ptr<crypto::UnexportableKeyProvider> key_provider,
    base::span<const uint8_t> wrapped_key,
    BackgroundTaskPriority priority,
    base::OnceCallback<void(FromWrappedKeyTask::ReturnType)> callback,
    PreReplyCallback pre_reply)
    : internal::BackgroundTaskImpl<FromWrappedKeyTask::ReturnType>(
          base::BindRepeating(&FromWrappedSigningKeySlowly,
                              base::Owned(std::move(key_provider)),
                              base::ToVector(wrapped_key),
                              this),
          std::move(callback),
          std::move(pre_reply),
          priority,
          BackgroundTaskType::kFromWrappedKey,
          /*max_retries=*/0) {}

SignTask::SignTask(scoped_refptr<RefCountedUnexportableSigningKey> signing_key,
                   base::span<const uint8_t> data,
                   BackgroundTaskPriority priority,
                   BackgroundTaskType type,
                   size_t max_retries,
                   base::OnceCallback<void(SignTask::ReturnType)> callback,
                   PreReplyCallback pre_reply)
    : internal::BackgroundTaskImpl<SignTask::ReturnType>(
          base::BindRepeating(&SignSlowlyWithRefCountedKey,
                              std::move(signing_key),
                              base::ToVector(data),
                              this),
          std::move(callback),
          std::move(pre_reply),
          priority,
          type,
          max_retries) {}

bool SignTask::ShouldRetryBasedOnResult(
    const ServiceErrorOr<std::vector<uint8_t>>& result) const {
  return !result.has_value();
}

DeleteKeysTask::DeleteKeysTask(
    std::unique_ptr<crypto::UnexportableKeyProvider> key_provider,
    std::vector<scoped_refptr<RefCountedUnexportableSigningKey>> keys,
    BackgroundTaskPriority priority,
    base::OnceCallback<void(DeleteKeysTask::ReturnType)> callback,
    PreReplyCallback pre_reply)
    : internal::BackgroundTaskImpl<DeleteKeysTask::ReturnType>(
          base::BindRepeating(&DeleteKeysSlowly,
                              base::Owned(std::move(key_provider)),
                              std::move(keys),
                              this),
          std::move(callback),
          std::move(pre_reply),
          priority,
          BackgroundTaskType::kDeleteKeys,
          /*max_retries=*/0) {}

DeleteAllKeysTask::DeleteAllKeysTask(
    std::unique_ptr<crypto::UnexportableKeyProvider> key_provider,
    BackgroundTaskPriority priority,
    base::OnceCallback<void(DeleteAllKeysTask::ReturnType)> callback,
    PreReplyCallback pre_reply)
    : internal::BackgroundTaskImpl<DeleteAllKeysTask::ReturnType>(
          base::BindRepeating(&DeleteAllKeysSlowly,
                              base::Owned(std::move(key_provider)),
                              this),
          std::move(callback),
          std::move(pre_reply),
          priority,
          BackgroundTaskType::kDeleteAllKeys,
          /*max_retries=*/0) {}

GenerateAttestationKeyTask::GenerateAttestationKeyTask(
    std::unique_ptr<crypto::UnexportableKeyProvider> key_provider,
    base::span<const crypto::sign::SignatureKind> acceptable_algorithms,
    BackgroundTaskPriority priority,
    base::OnceCallback<void(GenerateAttestationKeyTask::ReturnType)> callback,
    PreReplyCallback pre_reply)
    : internal::BackgroundTaskImpl<GenerateAttestationKeyTask::ReturnType>(
          base::BindRepeating(&GenerateAttestationKeySlowly,
                              base::Owned(std::move(key_provider)),
                              base::ToVector(acceptable_algorithms),
                              this),
          std::move(callback),
          std::move(pre_reply),
          priority,
          BackgroundTaskType::kGenerateAttestationKey,
          /*max_retries=*/0) {}

FromWrappedAttestationKeyTask::FromWrappedAttestationKeyTask(
    std::unique_ptr<crypto::UnexportableKeyProvider> key_provider,
    base::span<const uint8_t> wrapped_key,
    BackgroundTaskPriority priority,
    base::OnceCallback<void(FromWrappedAttestationKeyTask::ReturnType)>
        callback,
    PreReplyCallback pre_reply)
    : internal::BackgroundTaskImpl<FromWrappedAttestationKeyTask::ReturnType>(
          base::BindRepeating(&FromWrappedAttestationKeySlowly,
                              base::Owned(std::move(key_provider)),
                              base::ToVector(wrapped_key),
                              this),
          std::move(callback),
          std::move(pre_reply),
          priority,
          BackgroundTaskType::kFromWrappedAttestationKey,
          /*max_retries=*/0) {}

CertifyTask::CertifyTask(
    scoped_refptr<RefCountedUnexportableAttestationKey> attestation_key,
    scoped_refptr<RefCountedUnexportableSigningKey> signing_key,
    base::span<const uint8_t> challenge,
    BackgroundTaskPriority priority,
    size_t max_retries,
    base::OnceCallback<void(CertifyTask::ReturnType)> callback,
    PreReplyCallback pre_reply)
    : internal::BackgroundTaskImpl<CertifyTask::ReturnType>(
          base::BindRepeating(&CertifySlowly,
                              std::move(attestation_key),
                              std::move(signing_key),
                              base::ToVector(challenge),
                              this),
          std::move(callback),
          std::move(pre_reply),
          priority,
          BackgroundTaskType::kCertify,
          max_retries) {}

bool CertifyTask::ShouldRetryBasedOnResult(
    const ServiceErrorOr<crypto::AttestationStatement>& result) const {
  return !result.has_value();
}

}  // namespace unexportable_keys
