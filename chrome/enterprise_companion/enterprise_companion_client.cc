// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/enterprise_companion/enterprise_companion_client.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/process/launch.h"
#include "base/task/bind_post_task.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/default_tick_clock.h"
#include "base/time/tick_clock.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/enterprise_companion/enterprise_companion_branding.h"
#include "chrome/enterprise_companion/flags.h"
#include "chrome/enterprise_companion/installer_paths.h"
#include "chrome/enterprise_companion/mojom/enterprise_companion.mojom.h"
#include "components/named_mojo_ipc_server/named_mojo_ipc_server_client_util.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/platform/named_platform_channel.h"
#include "mojo/public/cpp/platform/platform_channel_endpoint.h"
#include "mojo/public/cpp/system/isolated_connection.h"

namespace enterprise_companion {

namespace {

#if BUILDFLAG(IS_MAC)
constexpr char kServerName[] = MAC_BUNDLE_IDENTIFIER_STRING ".service";
#elif BUILDFLAG(IS_LINUX)
constexpr char kServerName[] =
    "/run/" COMPANY_SHORTNAME_STRING "/" PRODUCT_FULLNAME_STRING "/service.sk";
#elif BUILDFLAG(IS_WIN)
constexpr wchar_t kServerName[] = PRODUCT_FULLNAME_STRING L"Service";
#endif

bool LaunchEnterpriseCompanionApp(bool enable_usagestats,
                                  const std::string& cohort_id) {
  std::optional<base::FilePath> binary_path = FindExistingInstall();
  if (!binary_path) {
    return false;
  }

  base::CommandLine command_line = base::CommandLine(*binary_path);
  if (enable_usagestats) {
    command_line.AppendSwitch(kEnableUsageStatsSwitch);
  }
  if (!cohort_id.empty()) {
    command_line.AppendSwitchASCII(kCohortIdSwitch, cohort_id);
  }
  return base::LaunchProcess(command_line, {}).IsValid();
}

void OnEndpointReceived(
    base::OnceCallback<void(std::unique_ptr<mojo::IsolatedConnection>,
                            mojo::Remote<mojom::EnterpriseCompanion>)> callback,
    mojo::PlatformChannelEndpoint endpoint) {
  if (!endpoint.is_valid()) {
    std::move(callback).Run(nullptr, {});
    return;
  }

  std::unique_ptr<mojo::IsolatedConnection> connection =
      std::make_unique<mojo::IsolatedConnection>();
  mojo::Remote<mojom::EnterpriseCompanion> remote(
      mojo::PendingRemote<mojom::EnterpriseCompanion>(
          connection->Connect(std::move(endpoint)),
          /*version=*/0));
  std::move(callback).Run(std::move(connection), std::move(remote));
}

mojo::PlatformChannelEndpoint ConnectToServerEndpoint(
    const mojo::NamedPlatformChannel::ServerName& server_name) {
#if BUILDFLAG(IS_WIN)
  mojo::NamedPlatformChannel::Options options;
  options.server_name = server_name;
  options.verify_server_privilege = true;
  return named_mojo_ipc_server::ConnectToServer(options);
#else
  return named_mojo_ipc_server::ConnectToServer(server_name);
#endif
}

// Repeatedly attempts to connect to the remote service until `deadline` is
// exhausted. If the service could not be reached after the first attempt, the
// application is launched.
void ConnectWithRetries(
    const base::TickClock* clock,
    int tries,
    base::TimeTicks deadline,
    base::RepeatingCallback<mojo::PlatformChannelEndpoint()> connect_callback,
    base::OnceCallback<bool()> launch_callback,
    base::OnceCallback<void(mojo::PlatformChannelEndpoint)> callback) {
  // For `tries >= 2`, the retry was scheduled before `deadline` and may wake up
  // slightly past `deadline` due to timer slack (especially when its delay was
  // clamped to `deadline - now`). Allow that final connect attempt to run; the
  // post-attempt check below ensures no further retries are scheduled.
  if (tries <= 1 && clock->NowTicks() >= deadline) {
    VLOG(1) << "Failed to connect to EnterpriseCompanionService remote. "
               "Connection timed out.";
    std::move(callback).Run({});
    return;
  }

  if (tries == 1 && !std::exchange(launch_callback, {}).Run()) {
    VLOG(1) << "Failed to connect to EnterpriseCompanionService remote. "
               "The service could not be launched.";
    std::move(callback).Run({});
    return;
  }

  mojo::PlatformChannelEndpoint endpoint = connect_callback.Run();
  if (endpoint.is_valid()) {
    std::move(callback).Run(std::move(endpoint));
    return;
  }

  const base::TimeTicks now = clock->NowTicks();
  if (now >= deadline) {
    VLOG(1) << "Failed to connect to EnterpriseCompanionService remote. "
               "Connection timed out.";
    std::move(callback).Run({});
    return;
  }

  base::ThreadPool::PostDelayedTask(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(&ConnectWithRetries, clock, tries + 1, deadline,
                     std::move(connect_callback), std::move(launch_callback),
                     std::move(callback)),
      std::min(base::Milliseconds(30) * tries, deadline - now));
}

void ConnectAndLaunchServerImpl(
    const base::TickClock* clock,
    base::TimeDelta timeout,
    base::RepeatingCallback<mojo::PlatformChannelEndpoint()> connect_callback,
    base::OnceCallback<bool()> launch_callback,
    base::OnceCallback<void(std::unique_ptr<mojo::IsolatedConnection>,
                            mojo::Remote<mojom::EnterpriseCompanion>)>
        callback) {
  CHECK(clock);
  base::ThreadPool::PostTask(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(&ConnectWithRetries, clock, /*tries=*/0,
                     clock->NowTicks() + timeout, std::move(connect_callback),
                     std::move(launch_callback),
                     base::BindPostTaskToCurrentDefault(base::BindOnce(
                         &OnEndpointReceived, std::move(callback)))));
}

}  // namespace

mojo::NamedPlatformChannel::ServerName GetServerName() {
  return kServerName;
}

void ConnectToServer(
    base::OnceCallback<void(std::unique_ptr<mojo::IsolatedConnection>,
                            mojo::Remote<mojom::EnterpriseCompanion>)> callback,
    const mojo::NamedPlatformChannel::ServerName& server_name) {
  base::ThreadPool::PostTask(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(&ConnectToServerEndpoint, server_name)
          .Then(base::BindPostTaskToCurrentDefault(
              base::BindOnce(&OnEndpointReceived, std::move(callback)))));
}

void ConnectAndLaunchServer(
    base::TimeDelta timeout,
    bool enable_usagestats,
    const std::string& cohort_id,
    base::OnceCallback<void(std::unique_ptr<mojo::IsolatedConnection>,
                            mojo::Remote<mojom::EnterpriseCompanion>)> callback,
    const mojo::NamedPlatformChannel::ServerName& server_name) {
  ConnectAndLaunchServerImpl(
      base::DefaultTickClock::GetInstance(), timeout,
      base::BindRepeating(&ConnectToServerEndpoint, server_name),
      base::BindOnce(&LaunchEnterpriseCompanionApp, enable_usagestats,
                     cohort_id),
      std::move(callback));
}

void ConnectAndLaunchServerForTesting(
    const base::TickClock* clock,
    base::TimeDelta timeout,
    base::RepeatingCallback<mojo::PlatformChannelEndpoint()> connect_callback,
    base::OnceCallback<bool()> launch_callback,
    base::OnceCallback<void(std::unique_ptr<mojo::IsolatedConnection>,
                            mojo::Remote<mojom::EnterpriseCompanion>)>
        callback) {
  ConnectAndLaunchServerImpl(clock, timeout, std::move(connect_callback),
                             std::move(launch_callback), std::move(callback));
}

}  // namespace enterprise_companion
