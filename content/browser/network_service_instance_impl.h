// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_NETWORK_SERVICE_INSTANCE_IMPL_H_
#define CONTENT_BROWSER_NETWORK_SERVICE_INSTANCE_IMPL_H_

#include <stdint.h>

#include "base/callback_list.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "build/build_config.h"
#include "content/common/content_export.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/cert_verifier/public/mojom/cert_verifier_service_factory.mojom-forward.h"
#include "services/network/public/mojom/cert_verifier_service_updater.mojom-forward.h"
#include "services/network/public/mojom/network_context.mojom-forward.h"

#if BUILDFLAG(IS_ANDROID)
#include <vector>

#include "base/feature.h"
#endif

#if BUILDFLAG(IS_ANDROID)
namespace base {
class ScopedClosureRunner;
}  // namespace base
#endif  // BUILDFLAG(IS_ANDROID)

namespace net {
enum class NetLogFileFormat;
}  // namespace net

namespace content {

// A directory name that is created below the http cache path and passed to the
// network context when creating a network context with cache enabled.
// This must be a directory below the main cache path so operations such as
// resetting the cache via HttpCacheParams.reset_cache can function correctly
// as they rely on having access to the parent directory of the cache.
inline constexpr base::FilePath::CharType kCacheDataDirectoryName[] =
    FILE_PATH_LITERAL("Cache_Data");

// Subdirectories of the HTTP cache root (siblings of `kCacheDataDirectoryName`
// so they inherit the parent directory's sandbox ACL).
inline constexpr base::FilePath::CharType kNoVarySearchDirectoryName[] =
    FILE_PATH_LITERAL("No_Vary_Search");
inline constexpr base::FilePath::CharType kLogicalInvalidationDirectoryName[] =
    FILE_PATH_LITERAL("Logical_Invalidation");

// Expands the single cache path supplied by the embedder into the full
// subdirectory layout the network service expects, leaving any path the
// embedder set explicitly alone:
//
//   Cache/                     <- what the embedder passed in
//   |-- Cache_Data/            <- `http_cache_directory`
//   |-- No_Vary_Search/        <- `no_vary_search_directory`
//   \-- Logical_Invalidation/  <- `logical_invalidation_directory`
//
// Does nothing if the cache is disabled or no cache path was supplied.
CONTENT_EXPORT void PopulateHttpCacheDirectories(
    network::mojom::NetworkContextParams* params);

// Creates the network::NetworkService object on the IO thread directly instead
// of trying to go through the ServiceManager.
// This also calls ForceInProcessNetworkService().
CONTENT_EXPORT void ForceCreateNetworkServiceDirectlyForTesting();

// Sets whether or not the network service process will crash early in process
// bootstrap, on the next launch, for testing.
CONTENT_EXPORT void SetNetworkServiceCrashOnNextStartupImplForTesting();

// Resets the interface ptr to the network service.
CONTENT_EXPORT void ResetNetworkServiceForTesting();

using NetworkServiceProcessGoneHandler =
    base::RepeatingCallback<void(bool crashed)>;

// Registers |handler| to run (on UI thread) after mojo::Remote<NetworkService>
// encounters an error, in which case `crashed` will be true, or after the
// NetworkService is purposely restarted by the browser, in which case `crashed`
// will be false.  Note that there are no ordering guarantees wrt error
// handlers for other interfaces (e.g. mojo::Remote<NetworkContext> and/or
// mojo::Remote<URLLoaderFactory>).
//
// Can only be called on the UI thread.  No-op if NetworkService is disabled.
CONTENT_EXPORT base::CallbackListSubscription
RegisterNetworkServiceProcessGoneHandler(
    NetworkServiceProcessGoneHandler handler);

constexpr char kSSLKeyLogFileHistogram[] = "Net.SSLKeyLogFileUse";

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class SSLKeyLogFileAction {
  kLogFileEnabled = 0,
  kSwitchFound = 1,
  kEnvVarFound = 2,
  kMaxValue = kEnvVarFound,
};

// Shuts down the in-process network service or disconnects from the out-of-
// process one, allowing it to shut down.
CONTENT_EXPORT void ShutDownNetworkService();

// Stops and joins the dedicated in-process network service thread if it was
// started. Must be called during shutdown after `ShutDownNetworkService()` and
// before ThreadPool shutdown so in-process `NetworkContext` teardown completes
// before `BLOCK_SHUTDOWN` tasks stop being accepted.
CONTENT_EXPORT void StopNetworkServiceDedicatedThread();

// `on_restart` will be called at the end of every RestartNetworkService().
CONTENT_EXPORT void OnRestartNetworkServiceForTesting(
    base::RepeatingClosure on_restart);

// Returns a CertVerifierParams that can be placed into a new
// network::mojom::NetworkContextParams.
//
// Like |GetCertVerifierParams| but the |cert_verifier_updater_remote| pipe
// passed in can be used to update the returned CertVerifierService with new
// verification parameters.
CONTENT_EXPORT network::mojom::CertVerifierServiceRemoteParamsPtr
GetCertVerifierParamsWithUpdater(
    cert_verifier::mojom::CertVerifierCreationParamsPtr
        cert_verifier_creation_params,
    mojo::PendingReceiver<cert_verifier::mojom::CertVerifierServiceUpdater>
        cert_verifier_updater_remote);

CONTENT_EXPORT uint64_t GetNetLogMaximumFileSizeFromCommandLineForTesting(
    const base::CommandLine& command_line);

CONTENT_EXPORT net::NetLogFileFormat
GetNetLogFileFormatFromCommandLineForTesting(
    const base::CommandLine& command_line);

#if BUILDFLAG(IS_ANDROID)
CONTENT_EXPORT BASE_DECLARE_FEATURE(kNetworkServiceExcludeBigCoreAffinity);

// Initializes a test-scoped NetworkService big-core affinity controller on the
// current sequence using `max_frequencies` for topology checks, invoking
// `set_can_run_on_big_core` on affinity updates and shutting down the
// controller when the returned runner is destroyed.
CONTENT_EXPORT base::ScopedClosureRunner
CreateNetworkServiceBigCoreAffinityControllerForTesting(
    base::RepeatingCallback<void(bool can_run)> set_can_run_on_big_core,
    std::vector<uint64_t> max_frequencies);
#endif  // BUILDFLAG(IS_ANDROID)
}  // namespace content

#endif  // CONTENT_BROWSER_NETWORK_SERVICE_INSTANCE_IMPL_H_
