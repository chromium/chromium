// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/op_install.h"

#include <stdint.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "components/crx_file/crx_verifier.h"
#include "components/update_client/configurator.h"
#include "components/update_client/crx_cache.h"
#include "components/update_client/pipeline_util.h"
#include "components/update_client/protocol_definition.h"
#include "components/update_client/task_traits.h"
#include "components/update_client/unpacker.h"
#include "components/update_client/unzipper.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"
#include "components/update_client/utils.h"
#include "crypto/hash.h"

namespace update_client {

namespace {

// The sequence of calls is:
//
// [Original Sequence]      [Blocking Pool]
//
// InstallOperation
//                          Unpacker::Unpack
// CacheAndInstall
//                          CrxCache::Put
// OnCachePutComplete
// StartInstall
//                          InstallBlocking
//                          installer->Install
// CallbackChecker::Done
//                          [lambda to delete unpack path]
// InstallComplete
// [original callback]
//
// On failure, `CrxCache::Discard()` cleans up `crx_file` before
// `InstallComplete()` runs, or before `StartInstall()` if only
// `CrxCache::Put()` failed.

// CallbackChecker ensures that a progress callback is not posted after a
// completion callback. It is only accessed and modified on the main sequence.
// Both callbacks maintain a reference to an instance of this class.
class CallbackChecker : public base::RefCountedThreadSafe<CallbackChecker> {
 public:
  CallbackChecker(
      base::OnceCallback<void(const CrxInstaller::Result&)> callback,
      CrxInstaller::ProgressCallback progress_callback)
      : callback_(std::move(callback)), progress_callback_(progress_callback) {}
  CallbackChecker(const CallbackChecker&) = delete;
  CallbackChecker& operator=(const CallbackChecker&) = delete;

  void Progress(int progress) { progress_callback_.Run(progress); }

  void Done(const CrxInstaller::Result& result) {
    progress_callback_ = base::DoNothing();
    std::move(callback_).Run(result);
  }

 private:
  friend class base::RefCountedThreadSafe<CallbackChecker>;
  ~CallbackChecker() = default;
  base::OnceCallback<void(const CrxInstaller::Result&)> callback_;
  CrxInstaller::ProgressCallback progress_callback_;
};

// Runs on the original sequence.
void InstallComplete(
    base::OnceCallback<void(const CrxInstaller::Result&)>
        installer_result_callback,
    base::OnceCallback<void(base::expected<base::FilePath, CategorizedError>)>
        callback,
    base::RepeatingCallback<void(base::DictValue)> event_adder,
    const base::FilePath& crx_file,
    const CrxInstaller::Result& result) {
  event_adder.Run(
      MakeSimpleOperationEvent(result.result, protocol_request::kEventCrx3));
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(installer_result_callback), result));
  if (result.result.category != ErrorCategory::kNone) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(callback), base::unexpected(result.result)));
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), crx_file));
}

// Runs in the blocking thread pool.
void InstallBlocking(
    CrxInstaller::ProgressCallback progress_callback,
    base::OnceCallback<void(const CrxInstaller::Result&)> callback,
    const base::FilePath& unpack_path,
    const std::string& public_key,
    std::unique_ptr<CrxInstaller::InstallParams> install_params,
    scoped_refptr<CrxInstaller> installer) {
  installer->Install(unpack_path, public_key, std::move(install_params),
                     progress_callback, std::move(callback));
}

// Runs on the original sequence.
void StartInstall(
    base::OnceCallback<void(const CrxInstaller::Result&)> callback,
    std::unique_ptr<CrxInstaller::InstallParams> install_params,
    scoped_refptr<CrxInstaller> installer,
    CrxInstaller::ProgressCallback progress_callback,
    const Unpacker::Result& result) {
  CHECK_EQ(result.error, UnpackerError::kNone);
  progress_callback.Run(-1);

  // Prepare the callbacks. Delete `unpack_path` when the completion callback is
  // called.
  auto checker = base::MakeRefCounted<CallbackChecker>(
      base::BindOnce(
          [](base::OnceCallback<void(const CrxInstaller::Result&)> callback,
             const base::FilePath& unpack_path,
             const CrxInstaller::Result& install_result) {
            base::ThreadPool::PostTaskAndReply(
                FROM_HERE, kTaskTraits,
                base::BindOnce(
                    [](const base::FilePath& unpack_path) {
                      RetryFileOperation(&base::DeletePathRecursively,
                                         unpack_path);
                    },
                    unpack_path),
                base::BindOnce(std::move(callback), install_result));
          },
          std::move(callback), result.unpack_path),
      std::move(progress_callback));

  // Run installer.
  base::ThreadPool::PostTask(
      FROM_HERE, kTaskTraits,
      base::BindOnce(&InstallBlocking,
                     base::BindPostTaskToCurrentDefault(base::BindRepeating(
                         &CallbackChecker::Progress, checker)),
                     base::BindPostTaskToCurrentDefault(
                         base::BindOnce(&CallbackChecker::Done, checker)),
                     result.unpack_path, result.public_key,
                     std::move(install_params), installer));
}

// Runs on the original sequence.
void OnCachePutComplete(
    scoped_refptr<CrxCache> crx_cache,
    base::OnceCallback<void(const base::FilePath&, const CrxInstaller::Result&)>
        callback,
    const base::FilePath& crx_file,
    std::unique_ptr<CrxInstaller::InstallParams> install_params,
    scoped_refptr<CrxInstaller> installer,
    CrxInstaller::ProgressCallback progress_callback,
    const Unpacker::Result& result,
    base::expected<base::FilePath, UnpackerError> cache_result) {
  // Caching is optional: continue with the install even if `CrxCache::Put()`
  // failed, discarding uncached `crx_file` before running the installer.
  auto install_callback =
      base::BindOnce(std::move(callback), cache_result.value_or(crx_file));
  auto start_install = base::BindOnce(
      &StartInstall, std::move(install_callback), std::move(install_params),
      std::move(installer), std::move(progress_callback), result);
  if (!cache_result.has_value()) {
    crx_cache->Discard(crx_file, std::move(start_install));
    return;
  }
  std::move(start_install).Run();
}

// Runs on the original sequence.
void CacheAndInstall(
    scoped_refptr<CrxCache> crx_cache,
    const std::string& id,
    const std::string& file_hash,
    const base::FilePath& crx_file,
    std::unique_ptr<CrxInstaller::InstallParams> install_params,
    scoped_refptr<CrxInstaller> installer,
    CrxInstaller::ProgressCallback progress_callback,
    base::OnceCallback<void(const base::FilePath&, const CrxInstaller::Result&)>
        callback,
    const Unpacker::Result& result) {
  if (result.error != UnpackerError::kNone) {
    // TODO(crbug.com/592338931): Consider whether to evict hash-valid cached
    // entries on non-hash unpack failures (e.g., key mismatch or unzip failure)
    // instead of letting `SkipIfCached()` re-serve them on retries.
    crx_cache->Discard(
        crx_file, base::BindOnce(std::move(callback), crx_file,
                                 CrxInstaller::Result(
                                     {.category = ErrorCategory::kUnpack,
                                      .code = static_cast<int>(result.error),
                                      .extra = result.extended_error})));
    return;
  }

  crx_cache->Put(
      crx_file, id, file_hash,
      base::BindOnce(&OnCachePutComplete, crx_cache, std::move(callback),
                     crx_file, std::move(install_params), std::move(installer),
                     std::move(progress_callback), result));
}

}  // namespace

base::OnceClosure InstallOperation(
    scoped_refptr<Configurator> config,
    scoped_refptr<CrxCache> crx_cache,
    crx_file::VerifierFormat crx_format,
    const std::string& id,
    const std::string& file_hash,
    const std::vector<uint8_t>& pk_hash,
    scoped_refptr<CrxInstaller> installer,
    std::unique_ptr<CrxInstaller::InstallParams> install_params,
    bool is_foreground,
    base::RepeatingCallback<void(base::DictValue)> event_adder,
    base::RepeatingCallback<void(ComponentState)> state_tracker,
    CrxInstaller::ProgressCallback progress_callback,
    base::OnceCallback<void(const CrxInstaller::Result&)>
        installer_result_callback,
    const base::FilePath& crx_file,
    base::OnceCallback<void(base::expected<base::FilePath, CategorizedError>)>
        callback) {
  CHECK(config);
  CHECK(crx_cache);
  state_tracker.Run(ComponentState::kUpdating);

  auto complete_callback =
      base::BindOnce(&InstallComplete, std::move(installer_result_callback),
                     std::move(callback), std::move(event_adder));

  std::vector<uint8_t> required_file_hash(crypto::hash::kSha256Size);
  if (!base::HexStringToSpan(file_hash, required_file_hash)) {
    crx_cache->Discard(
        crx_file,
        base::BindOnce(
            std::move(complete_callback), crx_file,
            CrxInstaller::Result(
                {.category = ErrorCategory::kUnpack,
                 .code = static_cast<int>(UnpackerError::kInvalidFile),
                 .extra = static_cast<int>(
                     crx_file::VerifierResult::ERROR_EXPECTED_HASH_INVALID)})));
    return base::DoNothing();
  }

  // Verify and unpack `crx_file` before caching it in `crx_cache`.
  base::ThreadPool::CreateSequencedTaskRunner(kTaskTraits)
      ->PostTask(
          FROM_HERE,
          base::BindOnce(&Unpacker::Unpack, id, config->GetProdId(), pk_hash,
                         crx_file, std::move(required_file_hash),
                         config->GetUnzipperFactory()->Create(), crx_format,
                         is_foreground,
                         base::BindPostTaskToCurrentDefault(base::BindOnce(
                             &CacheAndInstall, std::move(crx_cache), id,
                             file_hash, crx_file, std::move(install_params),
                             std::move(installer), std::move(progress_callback),
                             std::move(complete_callback)))));
  return base::DoNothing();
}

}  // namespace update_client
