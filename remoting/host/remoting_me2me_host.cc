// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// This file implements a standalone host process for Me2Me.

#include <algorithm>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted_delete_on_sequence.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/message_loop/message_pump_type.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/stringize_macros.h"
#include "base/strings/stringprintf.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_executor.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/time/time.h"
#include "base/types/expected_macros.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/policy/policy_constants.h"
#include "components/webrtc/thread_wrapper.h"
#include "ipc/ipc_channel.h"
#include "ipc/ipc_channel_proxy.h"
#include "ipc/ipc_listener.h"
#include "mojo/core/embedder/scoped_ipc_support.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/scoped_interface_endpoint_handle.h"
#include "mojo/public/cpp/platform/platform_channel.h"
#include "mojo/public/cpp/system/invitation.h"
#include "net/base/network_change_notifier.h"
#include "remoting/base/authentication_method.h"
#include "remoting/base/auto_thread_task_runner.h"
#include "remoting/base/branding.h"
#include "remoting/base/buildflags.h"
#include "remoting/base/cloud_session_authz_service_client_factory.h"
#include "remoting/base/corp_service_client.h"
#include "remoting/base/corp_session_authz_service_client_factory.h"
#include "remoting/base/cpu_utils.h"
#include "remoting/base/errors.h"
#include "remoting/base/host_settings.h"
#include "remoting/base/instance_identity_token_getter.h"
#include "remoting/base/instance_identity_token_getter_impl.h"
#include "remoting/base/is_google_email.h"
#include "remoting/base/local_session_policies_provider.h"
#include "remoting/base/logging.h"
#include "remoting/base/oauth_token_getter.h"
#include "remoting/base/oauth_token_getter_proxy.h"
#include "remoting/base/oauth_token_manager.h"
#include "remoting/base/protobuf_http_client.h"
#include "remoting/base/rsa_key_pair.h"
#include "remoting/base/service_urls.h"
#include "remoting/base/session_policies.h"
#include "remoting/base/username.h"
#include "remoting/host/base/desktop_environment_options.h"
#include "remoting/host/base/host_exit_codes.h"
#include "remoting/host/base/switches.h"
#include "remoting/host/basic_desktop_environment.h"
#include "remoting/host/chromoting_host.h"
#include "remoting/host/chromoting_host_context.h"
#include "remoting/host/cloud_heartbeat_service_client.h"
#include "remoting/host/config_file_watcher.h"
#include "remoting/host/config_watcher.h"
#include "remoting/host/corp_host_status_logger.h"
#include "remoting/host/corp_signaling_connector.h"
#include "remoting/host/crash_process.h"
#include "remoting/host/create_desktop_interaction_strategy_factory.h"
#include "remoting/host/desktop_environment.h"
#include "remoting/host/ftl_echo_message_listener.h"
#include "remoting/host/ftl_host_change_notification_listener.h"
#include "remoting/host/ftl_signaling_connector.h"
#include "remoting/host/heartbeat_sender.h"
#include "remoting/host/heartbeat_service_client.h"
#include "remoting/host/host_attributes.h"
#include "remoting/host/host_config.h"
#include "remoting/host/host_event_logger.h"
#include "remoting/host/host_power_save_blocker.h"
#include "remoting/host/input_injector.h"
#if BUILDFLAG(REMOTING_MULTI_PROCESS)
#include "remoting/host/ipc_desktop_environment.h"
#include "remoting/host/ipc_host_event_logger.h"
#include "remoting/host/ipc_peer_session.h"
#endif
#include "remoting/host/me2me_desktop_environment.h"
#include "remoting/host/me2me_heartbeat_service_client.h"
#if BUILDFLAG(REMOTING_MULTI_PROCESS)
#include "remoting/host/mojom/desktop_session.mojom.h"
#include "remoting/host/mojom/peer_session.mojom.h"
#endif
#include "remoting/host/mojom/remoting_host.mojom.h"
#include "remoting/host/pairing_registry_delegate.h"
#if BUILDFLAG(IS_WIN)
#include "remoting/host/remote_client_cert_store.h"
#endif
#include "remoting/host/peer_session_impl.h"
#include "remoting/host/pin_hash.h"
#include "remoting/host/policy_watcher.h"
#include "remoting/host/security_key/security_key_auth_handler.h"
#include "remoting/host/session_policies_from_dict.h"
#include "remoting/host/shutdown_watchdog.h"
#include "remoting/host/usage_stats_consent.h"
#include "remoting/host/zombie_host_detector.h"
#include "remoting/proto/control.pb.h"
#include "remoting/protocol/authenticator.h"
#include "remoting/protocol/chromium_port_allocator_factory.h"
#include "remoting/protocol/host_authentication_config.h"
#include "remoting/protocol/ice_config_fetcher_cloud.h"
#include "remoting/protocol/ice_config_fetcher_corp.h"
#include "remoting/protocol/ice_config_fetcher_default.h"
#include "remoting/protocol/jingle_session_manager.h"
#include "remoting/protocol/me2me_host_authenticator_factory.h"
#include "remoting/protocol/pairing_registry.h"
#include "remoting/protocol/transport.h"
#include "remoting/signaling/corp_messaging_constants.h"
#include "remoting/signaling/corp_signal_strategy.h"
#include "remoting/signaling/ftl_host_device_id_provider.h"
#include "remoting/signaling/ftl_signal_strategy.h"
#include "remoting/signaling/signal_strategy.h"
#include "remoting/signaling/signaling_id_util.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capture_types.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"
#include "third_party/webrtc/rtc_base/event_tracer.h"

#if BUILDFLAG(IS_POSIX)
#include <signal.h>
#include <sys/types.h>
#include <unistd.h>

#include "remoting/host/posix/signal_handler.h"
#include "remoting/host/security_key/security_key_auth_handler_posix.h"
#endif  // BUILDFLAG(IS_POSIX)

#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_CHROMEOS)
#include "remoting/host/pam_authorization_factory_posix.h"
#endif  // BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_APPLE)
#include "remoting/host/mac/agent_process_broker_client.h"
#if BUILDFLAG(IS_MAC) && defined(OFFICIAL_BUILD)
#include "remoting/host/mac/constants_mac.h"
#endif  // BUILDFLAG(IS_MAC) && defined(OFFICIAL_BUILD)
#endif  // BUILDFLAG(IS_APPLE)

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#if defined(REMOTING_USE_X11)
#include <gtk/gtk.h>

#include "remoting/host/linux/gnome_remote_desktop_session.h"
#include "remoting/host/linux/portal_remote_desktop_session.h"
#include "remoting/host/linux/thread_bound_x11_event_source.h"
#include "ui/gfx/x/xlib_support.h"
#endif  // defined(REMOTING_USE_X11)
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#include "base/linux_util.h"
#include "remoting/host/linux/certificate_watcher.h"
#include "remoting/host/linux/pulse_audio_capturer.h"
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_WIN)
#include <commctrl.h>

#include "base/win/registry.h"
#include "base/win/scoped_handle.h"
#include "base/win/windows_version.h"
#include "remoting/host/pairing_registry_delegate_win.h"
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_LINUX)
#include "remoting/host/host_wtmpdb_logger.h"
#endif  // BUILDFLAG(IS_LINUX)

using remoting::protocol::PairingRegistry;

namespace remoting {

namespace {

#if BUILDFLAG(REMOTING_MULTI_PROCESS)
class DesktopSessionManagerClient
    : public base::RefCountedDeleteOnSequence<DesktopSessionManagerClient> {
 public:
  DesktopSessionManagerClient(
      scoped_refptr<base::SingleThreadTaskRunner> network_task_runner,
      mojo::PendingAssociatedRemote<mojom::DesktopSessionManager>
          pending_remote)
      : base::RefCountedDeleteOnSequence<DesktopSessionManagerClient>(
            network_task_runner),
        network_task_runner_(network_task_runner),
        pending_remote_(std::move(pending_remote)) {}

  DesktopSessionManagerClient(const DesktopSessionManagerClient&) = delete;
  DesktopSessionManagerClient& operator=(const DesktopSessionManagerClient&) =
      delete;

  void GetDesktopSession(
      mojo::PendingReceiver<mojom::DesktopSession> control_receiver,
      mojo::PendingRemote<mojom::DesktopSessionEvents> events_remote,
      mojom::DesktopSessionOptionsPtr options) {
    DCHECK(network_task_runner_->BelongsToCurrentThread());
    if (!remote_.is_bound() && pending_remote_.is_valid()) {
      remote_.Bind(std::move(pending_remote_), network_task_runner_);
    }
    if (remote_.is_bound()) {
      remote_->GetDesktopSession(std::move(control_receiver),
                                 std::move(events_remote), std::move(options));
    }
  }

 private:
  friend class base::RefCountedThreadSafe<DesktopSessionManagerClient>;
  friend class base::RefCountedDeleteOnSequence<DesktopSessionManagerClient>;
  friend class base::DeleteHelper<DesktopSessionManagerClient>;
  ~DesktopSessionManagerClient() = default;

  scoped_refptr<base::SingleThreadTaskRunner> network_task_runner_;
  mojo::PendingAssociatedRemote<mojom::DesktopSessionManager> pending_remote_;
  mojo::AssociatedRemote<mojom::DesktopSessionManager> remote_;
};
#endif  // BUILDFLAG(REMOTING_MULTI_PROCESS)

// Sentinel offline reason used to restart the host without reporting an offline
// reason to the directory when OAuth credentials change.
constexpr char kHostOfflineReasonOAuthCredentialsChanged[] =
    "OAUTH_CREDENTIALS_CHANGED";

}  // namespace

// This is used for tagging system event logs.
const char kApplicationName[] = "chromoting";

// Value used for --host-config option to indicate that the path must be read
// from stdin.
constexpr base::FilePath::CharType kStdinConfigPath[] = FILE_PATH_LITERAL("-");

#if BUILDFLAG(IS_POSIX)
// The command line switch used to pass name of the unix domain socket used to
// listen for security key requests.
const char kAuthSocknameSwitchName[] = "ssh-auth-sockname";
#endif  // BUILDFLAG(IS_POSIX)

// The command line switch used by the parent to request the host to signal it
// when it is successfully started.
const char kSignalParentSwitchName[] = "signal-parent";

// Command line switch used to send a custom offline reason and exit.
const char kReportOfflineReasonSwitchName[] = "report-offline-reason";

// Maximum time to wait for clean shutdown to occur, before forcing termination
// of the process.
const int kShutdownTimeoutSeconds = 15;

// Maximum time to wait for reporting host-offline-reason to the service,
// before continuing normal process shutdown.
const int kHostOfflineReasonTimeoutSeconds = 10;

// Host offline reasons not associated with shutting down the host process
// and therefore not expressible through HostExitCodes enum.
const char kHostOfflineReasonPolicyReadError[] = "POLICY_READ_ERROR";
const char kHostOfflineReasonPolicyChangeRequiresRestart[] =
    "POLICY_CHANGE_REQUIRES_RESTART";
const char kHostOfflineReasonZombieStateDetected[] = "ZOMBIE_STATE_DETECTED";
const char kHostOfflineReasonSuspended[] = "SUSPENDED";

// File to write webrtc trace events to. If not specified, webrtc trace events
// will not be enabled.
const char kWebRtcTraceEventFile[] = "webrtc-trace-event-file";

// Helper to check if a string value is in a Policy allowlist.
bool IsInAllowlist(std::string_view value,
                   const std::vector<std::string>& allowlist) {
  return std::find_if(allowlist.begin(), allowlist.end(),
                      [&value](const std::string& allowed_value) {
                        return base::EqualsCaseInsensitiveASCII(value,
                                                                allowed_value);
                      }) != allowlist.end();
}

}  // namespace remoting

namespace remoting {

class HostProcess : public ConfigWatcher::Delegate,
                    public FtlHostChangeNotificationListener::Listener,
                    public HeartbeatSender::Delegate,
                    public IPC::Listener,
                    public base::RefCountedThreadSafe<HostProcess>,
#if BUILDFLAG(IS_MAC)
                    public mojom::AgentProcess,
#endif
                    public mojom::RemotingHostControl
#if BUILDFLAG(REMOTING_MULTI_PROCESS)
    ,
                    public mojom::WorkerProcessControl
#endif
{
 public:
  // |shutdown_watchdog| is armed when shutdown is started, and should be kept
  // alive as long as possible until the process exits (since destroying the
  // watchdog disarms it).
  HostProcess(std::unique_ptr<ChromotingHostContext> context,
              bool multi_process,
              int* exit_code_out,
              ShutdownWatchdog* shutdown_watchdog);

  HostProcess(const HostProcess&) = delete;
  HostProcess& operator=(const HostProcess&) = delete;

  // ConfigWatcher::Delegate interface.
  void OnConfigUpdated(const std::string& serialized_config) override;
  void OnConfigWatcherError() override;

  // IPC::Listener implementation.
  void OnChannelError() override;
  void OnAssociatedInterfaceRequest(
      const std::string& interface_name,
      mojo::ScopedInterfaceEndpointHandle handle) override;

  // FtlHostChangeNotificationListener::Listener overrides.
  void OnHostDeleted() override;

#if BUILDFLAG(IS_MAC)
  // mojom::AgentProcess overrides.
  void ResumeProcess() override;
  void SuspendProcess() override;
  void BindRemotingHostControl(
      mojo::PendingReceiver<mojom::RemotingHostControl> receiver) override;
#endif

 private:
  // See SetState method for a list of allowed state transitions.
  enum HostState {
    // Waiting for valid config and policies to be read from the disk.
    // Either the host process has just been started, or it is trying to start
    // again after temporarily going offline due to policy change or error.
    HOST_STARTING,

    // Host is started and running.
    HOST_STARTED,

    // Host is sending offline reason, before trying to restart.
    HOST_GOING_OFFLINE_TO_RESTART,

    // Host is sending offline reason, before shutting down.
    HOST_GOING_OFFLINE_TO_STOP,

    // Host has been stopped (host process will end soon).
    HOST_STOPPED,

    // Host has been suspended. Meaning it cannot send heartbeats or connect to
    // signaling. In this state, it may either resume (transition to
    // HOST_STARTING) or shut down (transition to HOST_GOING_OFFLINE_TO_STOP).
    HOST_SUSPENDED,
  };

  enum PolicyState {
    // Cannot start the host, because a valid policy has not been read yet.
    POLICY_INITIALIZING,

    // Policy was loaded successfully.
    POLICY_LOADED,

    // Policy error was detected, and we haven't yet sent out a
    // host-offline-reason (i.e. because we haven't yet read the config).
    POLICY_ERROR_REPORT_PENDING,

    // Policy error was detected, and we have sent out a host-offline-reason.
    POLICY_ERROR_REPORTED,
  };

  friend class base::RefCountedThreadSafe<HostProcess>;
  ~HostProcess() override;

  void SetState(HostState target_state);

  void StartOnNetworkThread();

  void ShutdownOnNetworkThread();

#if BUILDFLAG(IS_POSIX)
  // Callbacks passed to RegisterSignalHandler().
  void SigTermHandler(int signal_number);
  void SigUsr2Handler(int signal_number);
#endif

  // Called to initialize resources on the UI thread.
  void StartOnUiThread();

  // Initializes IPC control channel and config file path from |cmd_line|.
  // Called on the UI thread.
  bool InitWithCommandLine(const base::CommandLine* cmd_line);

  // Called on the UI thread to start monitoring the configuration file.
  void StartWatchingConfigChanges();

  // Indicates whether |user_email| is allowed to access this machine based on
  // |host_owner_emails_| and the client domain policies that are set.
  // Provided as a Callback to Me2MeHostAuthenticatorFactory and is called for
  // every connection attempt.
  bool CheckAccessPermission(std::string_view user_email);

  // Called on the network thread to set the host's Authenticator factory.
  void CreateAuthenticatorFactory();

  void RequestPairing(
      const std::string& client_name,
      PeerSessionFactory::RequestPairingResponseCallback response_cb);

  // Tear down resources that run on the UI thread.
  void ShutdownOnUiThread();

  // Determines whether a new config should be applied and handles starting or
  // restarting the host process as necessary.
  void OnConfigParsed(base::DictValue config);

  // Applies the host config, returning true if successful.
  bool ApplyConfig(const base::DictValue& config);

  // Handles policy updates, by calling On*PolicyUpdate methods.
  void OnPolicyUpdate(base::DictValue policies);
  void OnPolicyError();
  void ReportPolicyErrorAndRestartHost();
  void ApplyHostDomainListPolicy();
  void ApplyAllowRemoteAccessConnections();
  bool OnClientDomainListPolicyUpdate(const base::DictValue& policies);
  bool OnHostDomainListPolicyUpdate(const base::DictValue& policies);
  bool OnPairingPolicyUpdate(const base::DictValue& policies);
  bool OnEnableUserInterfacePolicyUpdate(const base::DictValue& policies);
  bool OnAllowRemoteAccessConnections(const base::DictValue& policies);
  bool OnAllowPinAuthenticationUpdate(const base::DictValue& policies);

  std::optional<ErrorCode> OnSessionPoliciesReceived(
      const SessionPolicies& session_policies);

  void InitializeSignaling();

  void StartHostIfReady();
  void StartHost();

  // HeartbeatSender::Delegate implementation.
  void OnFirstHeartbeatSuccessful() override;
  void OnUpdateHostOwner(std::string_view host_owner) override;
  void OnUpdateRequireSessionAuthorization(bool require_session_auth) override;
  void OnHostNotFound() override;
  void OnAuthFailed() override;

  void OnZombieStateDetected();

  void RestartHost(const std::string& host_offline_reason);
  void ShutdownHost(HostExitCodes exit_code);

  // Helper methods doing the work needed by RestartHost and ShutdownHost.
  void GoOffline(const std::string& host_offline_reason);
  void OnHostOfflineReasonAck(bool success);

#if BUILDFLAG(REMOTING_MULTI_PROCESS)
  // mojom::WorkerProcessControl implementation.
  void CrashProcess(const std::string& function_name,
                    const std::string& file_name,
                    int line_number) override;
#endif

  // mojom::RemotingHostControl implementation.
#if BUILDFLAG(REMOTING_MULTI_PROCESS)
  void ApplyHostConfig(base::DictValue serialized_config) override;
#endif
#if BUILDFLAG(IS_WIN)
  void InitializePairingRegistry(
      ::mojo::PlatformHandle privileged_handle,
      ::mojo::PlatformHandle unprivileged_handle) override;
#endif
#if BUILDFLAG(IS_MAC)
  void BindChromotingHostServices(
      mojo::PendingReceiver<mojom::ChromotingHostServices> receiver) override;
#endif

#if BUILDFLAG(IS_MAC)
  void ConnectAgentProcessBroker();
  void OnAgentProcessTerminationRequested();
  void OnAgentProcessBrokerDisconnected();
#endif

#if BUILDFLAG(REMOTING_MULTI_PROCESS)
  // Sets the required username on the daemon process based on
  // `require_host_username_match_` and `current_host_owner_email_`. Must be
  // called when `multi_process_` is true.
  void SetRequiredUsernameOnDaemonProcess();
#endif

#if BUILDFLAG(IS_WIN)
  std::unique_ptr<net::ClientCertStore> CreateRemoteClientCertStore();
#endif

  std::unique_ptr<ChromotingHostContext> context_;

#if BUILDFLAG(IS_MAC)
  // Created and used on the network thread.
  std::unique_ptr<AgentProcessBrokerClient> agent_process_broker_client_;
#endif

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  // Watch for certificate changes and kill the host when changes occur
  std::unique_ptr<CertificateWatcher> cert_watcher_;
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

  // Created on the UI thread but used from the network thread.
  base::FilePath host_config_path_;
  std::string host_config_;
  std::unique_ptr<DesktopEnvironmentFactory> desktop_environment_factory_;

  // Accessed on the network thread.
  HostState state_ = HOST_STARTING;

  std::unique_ptr<ConfigWatcher> config_watcher_;

  std::string host_id_;
  std::string pin_hash_;
  scoped_refptr<RsaKeyPair> key_pair_;
  std::string oauth_refresh_token_;
  std::string service_account_email_;
  base::DictValue config_;
  std::set<std::string> host_owner_emails_;
  std::string current_host_owner_email_;

  std::unique_ptr<PolicyWatcher> policy_watcher_;
  PolicyState policy_state_ = POLICY_INITIALIZING;
  std::vector<std::string> client_domain_list_;
  std::vector<std::string> host_domain_list_;
  bool allow_pairing_ = true;
  bool enable_user_interface_ = true;
  bool allow_remote_access_connections_ = true;
  std::optional<bool> allow_pin_auth_;
  bool is_cloud_host_ = false;
  bool is_corp_host_ = false;
  bool require_session_authorization_ = false;
  bool require_host_username_match_ = false;
  LocalSessionPoliciesProvider local_session_policies_provider_;

  DesktopEnvironmentOptions desktop_environment_options_;

  // Used to specify which window to stream, if enabled.
  webrtc::WindowId window_id_ = 0;

  // Kept alive across `oauth_token_getter_`, `corp_oauth_token_getter_`,
  // `ftl_signal_strategy_`, `heartbeat_sender_`, `corp_host_status_logger_`,
  // and `host_` so their scoped views do not drop token requests (views hold a
  // WeakPtr to the manager for memory safety).
  std::unique_ptr<OAuthTokenManager> oauth_token_manager_;

  // Must outlive `heartbeat_sender_` and `host_`.
  std::unique_ptr<OAuthTokenGetter> oauth_token_getter_;

  // Corp-scoped OAuthTokenGetter used for Corp API requests (e.g.
  // CorpSessionAuthzServiceClientFactory, CorpHostStatusLogger, and
  // IceConfigFetcherCorp). Must outlive `corp_host_status_logger_` and `host_`.
  std::unique_ptr<OAuthTokenGetter> corp_oauth_token_getter_;

  // Must outlive |heartbeat_sender_| and |host_|.
  std::unique_ptr<InstanceIdentityTokenGetter> instance_identity_token_getter_;

  // Must outlive |ftl_signal_strategy_| and |heartbeat_sender_|.
  std::unique_ptr<ZombieHostDetector> zombie_host_detector_;

  // |ftl_signal_strategy_| must outlive |ftl_signaling_connector_|.
  std::unique_ptr<FtlSignalStrategy> ftl_signal_strategy_;
  std::unique_ptr<FtlSignalingConnector> ftl_signaling_connector_;

  // |corp_signal_strategy_| must outlive |corp_signaling_connector_|.
  std::unique_ptr<SignalStrategy> corp_signal_strategy_;
  std::unique_ptr<CorpSignalingConnector> corp_signaling_connector_;

  std::unique_ptr<HeartbeatSender> heartbeat_sender_;
  std::unique_ptr<FtlHostChangeNotificationListener>
      ftl_host_change_notification_listener_;
  std::unique_ptr<FtlEchoMessageListener> ftl_echo_message_listener_;

  std::unique_ptr<HostEventLogger> host_event_logger_;
#if BUILDFLAG(IS_LINUX)
  std::unique_ptr<HostWtmpdbLogger> host_wtmpdb_logger_;
#endif
  std::unique_ptr<HostPowerSaveBlocker> power_save_blocker_;

  // Only set if `is_corp_host_` is true.
  std::unique_ptr<CorpHostStatusLogger> corp_host_status_logger_;

  std::unique_ptr<ChromotingHost> host_;
  raw_ptr<PeerSessionFactory> peer_session_factory_ = nullptr;

  // Used to keep this HostProcess alive until it is shutdown.
  scoped_refptr<HostProcess> self_;

  std::unique_ptr<mojo::core::ScopedIPCSupport> ipc_support_;

  // These members are only initialized when `multi_process_` is true.

  // Initialized and destroyed on the UI thread, but accessed on both UI and
  // Network threads (IPC::ChannelProxy is thread-safe).
  std::unique_ptr<IPC::ChannelProxy> daemon_channel_;

#if BUILDFLAG(REMOTING_MULTI_PROCESS)
  // Callback used to update the required host login username on the
  // session or desktop environment factory in multi-process mode.
  base::RepeatingCallback<void(std::string_view)>
      set_required_username_callback_;
  bool enable_peer_connection_process_ = false;
#if BUILDFLAG(IS_WIN)
  std::optional<bool> use_peer_connection_process_override_;
#endif
#endif

  // End of multi-process-only members.

  bool multi_process_;
  raw_ptr<int> exit_code_out_;
  bool signal_parent_ = false;
  std::string report_offline_reason_;

  scoped_refptr<PairingRegistry> pairing_registry_;

  raw_ptr<ShutdownWatchdog> shutdown_watchdog_;

#if BUILDFLAG(IS_MAC)
  // On Mac in single-process mode, `legacy_remoting_host_control_` is bound by
  // BindRemotingHostControl(), so it uses a regular mojo receiver.
  mojo::Receiver<mojom::RemotingHostControl> legacy_remoting_host_control_{
      this};
#endif
#if BUILDFLAG(REMOTING_MULTI_PROCESS)
  mojo::AssociatedReceiver<mojom::RemotingHostControl> remoting_host_control_{
      this};
  mojo::AssociatedReceiver<mojom::WorkerProcessControl> worker_process_control_{
      this};
#endif
};

HostProcess::HostProcess(std::unique_ptr<ChromotingHostContext> context,
                         bool multi_process,
                         int* exit_code_out,
                         ShutdownWatchdog* shutdown_watchdog)
    : context_(std::move(context)),
      desktop_environment_options_(DesktopEnvironmentOptions::CreateDefault()),
      self_(this),
      multi_process_(multi_process),
      exit_code_out_(exit_code_out),
      shutdown_watchdog_(shutdown_watchdog) {
#if BUILDFLAG(REMOTING_MULTI_PROCESS)
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)
  enable_peer_connection_process_ = multi_process_;
#elif BUILDFLAG(IS_WIN)
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          kUsePeerConnectionProcessSwitch)) {
    std::string switch_value =
        base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
            kUsePeerConnectionProcessSwitch);
    use_peer_connection_process_override_ =
        (switch_value == "true" || switch_value == "1");
  }
#endif
#endif

  // TODO(zijiehe):
  // desktop_environment_options_.desktop_capture_options()
  //     ->set_use_update_notifications(true);
  // And remove the same line from me2me_desktop_environment.cc.

  StartOnUiThread();
}

HostProcess::~HostProcess() {
  // Verify that UI components have been torn down.
  DCHECK(!config_watcher_);
  DCHECK(!desktop_environment_factory_);

  // We might be getting deleted on one of the threads the |host_context| owns,
  // so we need to post it back to the caller thread to safely join & delete the
  // threads it contains.  This will go away when we move to AutoThread.
  // |context_.release()| will null |context_| before the method is invoked, so
  // we need to pull out the task-runner on which to call DeleteSoon first.
  scoped_refptr<base::SingleThreadTaskRunner> task_runner =
      context_->ui_task_runner();
  task_runner->DeleteSoon(FROM_HERE, context_.release());
}

bool HostProcess::InitWithCommandLine(const base::CommandLine* cmd_line) {
  // Mojo keeps the task runner passed to it alive forever, so an
  // AutoThreadTaskRunner should not be passed to it. Otherwise, the process may
  // never shut down cleanly.
  ipc_support_ = std::make_unique<mojo::core::ScopedIPCSupport>(
      context_->network_task_runner()->task_runner(),
      mojo::core::ScopedIPCSupport::ShutdownPolicy::FAST);

  if (multi_process_) {
    auto endpoint =
        mojo::PlatformChannel::RecoverPassedEndpointFromCommandLine(*cmd_line);
    if (!endpoint.is_valid()) {
      LOG(ERROR) << "IPC channel endpoint provided via command line param was "
                 << "missing or invalid";
      return false;
    }
    auto invitation = mojo::IncomingInvitation::Accept(std::move(endpoint));

    // Connect to the daemon process.
    daemon_channel_ = IPC::ChannelProxy::Create(
        invitation.ExtractMessagePipe(
            cmd_line->GetSwitchValueASCII(kMojoPipeToken)),
        IPC::Channel::MODE_CLIENT, this, context_->network_task_runner(),
        base::SingleThreadTaskRunner::GetCurrentDefault());
#if BUILDFLAG(IS_WIN)
    context_->set_create_client_cert_store_callback(base::BindRepeating(
        &HostProcess::CreateRemoteClientCertStore, base::Unretained(this)));
#endif
  } else {  // Single-process
#if BUILDFLAG(IS_MAC) && defined(OFFICIAL_BUILD)
    std::optional<base::FilePath> resolved_config_path =
        ResolveRestrictedHostConfigPath(*cmd_line,
                                        base::FilePath(kHostConfigFilePath));
    if (!resolved_config_path.has_value()) {
      *exit_code_out_ = kInvalidHostConfigurationExitCode;
      return false;
    }
    host_config_path_ = std::move(*resolved_config_path);
#else
    if (cmd_line->HasSwitch(kHostConfigSwitchName)) {
      host_config_path_ = cmd_line->GetSwitchValuePath(kHostConfigSwitchName);

      // Read config from stdin if necessary.
      if (host_config_path_ == base::FilePath(kStdinConfigPath)) {
        base::ReadStreamToString(stdin, &host_config_);
      }
    } else {
      base::FilePath default_config_dir = remoting::GetConfigDir();
      host_config_path_ = default_config_dir.Append(kDefaultHostConfigFile);
    }
#endif

    if (host_config_path_ != base::FilePath(kStdinConfigPath) &&
        !base::PathExists(host_config_path_)) {
      LOG(ERROR) << "Can't find host config at " << host_config_path_.value();
#if BUILDFLAG(IS_MAC) && defined(OFFICIAL_BUILD)
      *exit_code_out_ = kInvalidHostConfigurationExitCode;
#endif
      return false;
    }
  }

  signal_parent_ = cmd_line->HasSwitch(kSignalParentSwitchName);

  if (cmd_line->HasSwitch(kReportOfflineReasonSwitchName)) {
    report_offline_reason_ =
        cmd_line->GetSwitchValueASCII(kReportOfflineReasonSwitchName);
    if (report_offline_reason_.empty()) {
      LOG(ERROR) << "--" << kReportOfflineReasonSwitchName
                 << " requires an argument.";
      return false;
    }
  }

#if BUILDFLAG(IS_MAC) && defined(OFFICIAL_BUILD)
  if (!multi_process_ && report_offline_reason_.empty() &&
      !base::PathExists(base::FilePath(kHostEnabledPath))) {
    LOG(ERROR) << "Me2Me host is disabled (" << kHostEnabledPath
               << " does not exist).";
    *exit_code_out_ = kInvalidHostConfigurationExitCode;
    return false;
  }
#endif

  return true;
}

void HostProcess::OnConfigUpdated(const std::string& serialized_config) {
  HOST_LOG << "Parsing new host configuration.";

  std::optional<base::DictValue> config(HostConfigFromJson(serialized_config));
  if (!config.has_value()) {
    LOG(ERROR) << "Invalid configuration.";
    ShutdownHost(kInvalidHostConfigurationExitCode);
    return;
  }

  OnConfigParsed(std::move(*config));
}

void HostProcess::OnConfigParsed(base::DictValue config) {
  if (!context_->network_task_runner()->BelongsToCurrentThread()) {
    context_->network_task_runner()->PostTask(
        FROM_HERE,
        base::BindOnce(&HostProcess::OnConfigParsed, this, std::move(config)));
    return;
  }

  // Filter out duplicates.
  if (config_ == config) {
    return;
  }

  HOST_LOG << "Applying new host configuration.";

  const std::string previous_service_account_email = service_account_email_;
  const std::string previous_oauth_refresh_token = oauth_refresh_token_;

  if (!ApplyConfig(config)) {
    LOG(ERROR) << "Failed to apply the configuration.";
    ShutdownHost(kInvalidHostConfigurationExitCode);
    return;
  }
  config_ = std::move(config);

  if (state_ == HOST_STARTING) {
    StartHostIfReady();
  } else if (state_ == HOST_STARTED) {
    // Reapply policies that could be affected by a new config.
    DCHECK_EQ(policy_state_, POLICY_LOADED);
    ApplyHostDomainListPolicy();
    ApplyAllowRemoteAccessConnections();
    if (state_ != HOST_STARTED) {
      return;
    }

    // TODO(crbug.com/595716990): When the host persists rotated refresh tokens
    // to its own config file, distinguish self-writes from external credential
    // updates so rotation does not restart the host and drop active sessions.
    if (service_account_email_ != previous_service_account_email ||
        oauth_refresh_token_ != previous_oauth_refresh_token) {
      HOST_LOG << "OAuth credentials changed; restarting host.";
      // Restart synchronously without reporting an offline reason because the
      // previous OAuth token may already be revoked.
      RestartHost(kHostOfflineReasonOAuthCredentialsChanged);
      return;
    }

    // TODO(sergeyu): Here we assume that PIN is the only part of the config
    // that may change while the service is running. Change ApplyConfig() to
    // detect other changes in the config and restart host if necessary here.
    CreateAuthenticatorFactory();
  }
}

void HostProcess::OnConfigWatcherError() {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  ShutdownHost(kInvalidHostConfigurationExitCode);
}

// Allowed state transitions (enforced via DCHECKs in SetState method):
//   STARTING->STARTED (once we have valid config + policy)
//   STARTING->SUSPENDED (on Mac where host processes need to be brokered)
//   STARTING->GOING_OFFLINE_TO_STOP
//   STARTING->GOING_OFFLINE_TO_RESTART
//   STARTED->GOING_OFFLINE_TO_STOP
//   STARTED->GOING_OFFLINE_TO_RESTART
//   STARTED->SUSPENDED (informed by broker process to give way to process with
//                       higher priority)
//   SUSPENDED->STARTING (resumed by broker process)
//   SUSPENDED->GOING_OFFLINE_TO_STOP
//   GOING_OFFLINE_TO_RESTART->GOING_OFFLINE_TO_STOP
//   GOING_OFFLINE_TO_RESTART->STARTING (after OnHostOfflineReasonAck)
//   GOING_OFFLINE_TO_STOP->STOPPED (after OnHostOfflineReasonAck)
//
// |host_| must be not-null in STARTED state and nullptr in all other states
// (although this invariant can be temporarily violated when doing
// synchronous processing on the networking thread).
void HostProcess::SetState(HostState target_state) {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());

  // DCHECKs below enforce state allowed transitions listed in HostState.
  switch (state_) {
    case HOST_STARTING:
      DCHECK((target_state == HOST_STARTED) ||
             (target_state == HOST_GOING_OFFLINE_TO_STOP) ||
             (target_state == HOST_GOING_OFFLINE_TO_RESTART) ||
             (target_state == HOST_SUSPENDED))
          << state_ << " -> " << target_state;
      break;
    case HOST_STARTED:
      DCHECK((target_state == HOST_GOING_OFFLINE_TO_STOP) ||
             (target_state == HOST_GOING_OFFLINE_TO_RESTART) ||
             (target_state == HOST_SUSPENDED))
          << state_ << " -> " << target_state;
      break;
    case HOST_GOING_OFFLINE_TO_RESTART:
      DCHECK((target_state == HOST_GOING_OFFLINE_TO_STOP) ||
             (target_state == HOST_STARTING) ||
             (target_state == HOST_SUSPENDED))
          << state_ << " -> " << target_state;
      break;
    case HOST_GOING_OFFLINE_TO_STOP:
      DCHECK_EQ(target_state, HOST_STOPPED);
      break;
    case HOST_SUSPENDED:
      DCHECK((target_state == HOST_GOING_OFFLINE_TO_STOP) ||
             (target_state == HOST_STARTING))
          << state_ << " -> " << target_state;
      break;
    case HOST_STOPPED:  // HOST_STOPPED is a terminal state.
    default:
      NOTREACHED() << state_ << " -> " << target_state;
  }
  state_ = target_state;
}

void HostProcess::StartOnNetworkThread() {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());

  if (state_ != HOST_STARTING) {
    // Host was shutdown before the task had a chance to run.
    return;
  }

  ProtobufHttpClient::SetCreateClientCertStoreCallback(
      context_->create_client_cert_store_callback());

  if (!multi_process_) {
    if (host_config_path_ == base::FilePath(kStdinConfigPath)) {
      // Process config we've read from stdin.
      OnConfigUpdated(host_config_);
    } else {
      // Start watching the host configuration file.
      config_watcher_ = std::make_unique<ConfigFileWatcher>(
          context_->network_task_runner(), context_->file_task_runner(),
          host_config_path_);
      config_watcher_->Watch(this);
    }
  }

#if BUILDFLAG(IS_POSIX)
  remoting::RegisterSignalHandler(
      SIGTERM, base::BindRepeating(&HostProcess::SigTermHandler,
                                   base::Unretained(this)));
  remoting::RegisterSignalHandler(
      SIGUSR2, base::BindRepeating(&HostProcess::SigUsr2Handler,
                                   base::Unretained(this)));
#endif  // BUILDFLAG(IS_POSIX)
}

void HostProcess::ShutdownOnNetworkThread() {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  ProtobufHttpClient::SetCreateClientCertStoreCallback({});
  config_watcher_.reset();
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  cert_watcher_.reset();
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
}

#if BUILDFLAG(IS_POSIX)
void HostProcess::SigTermHandler(int signal_number) {
  DCHECK_EQ(signal_number, SIGTERM);
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  HOST_LOG << "Caught SIGTERM: Shutting down...";
  ShutdownHost(kSuccessExitCode);
}

void HostProcess::SigUsr2Handler(int signal_number) {
  DCHECK_EQ(signal_number, SIGUSR2);
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  if (host_) {
    host_->DisconnectAllClients(ErrorCode::SOFTWARE_UPGRADED);
  }

  // Delay the shutdown to ensure the disconnect reason is sent to the client.
  context_->network_task_runner()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&HostProcess::ShutdownHost, this, kSuccessExitCode),
      base::Seconds(1));
}
#endif  // BUILDFLAG(IS_POSIX)

bool HostProcess::CheckAccessPermission(std::string_view user_email_view) {
  // |user_email_view| may already be in a canonical form but we transform it
  // just in case so that it matches the format we use in |host_owner_emails_|.
  auto canonical_email = GetCanonicalEmail(user_email_view);
  auto email_parts = base::SplitStringOnce(canonical_email, '@');
  if (!email_parts) {
    LOG(ERROR) << "Unexpected email address format: " << user_email_view;
    return false;
  }

  auto [username, domain] = *email_parts;
  if (domain == kCorpSignalingDomain) {
    // Corp signaling does not rely on enterprise policies for authz and does
    // not use real email addresses anyway so skip the policy checks.
    LOG(INFO) << "Corp signaling user detected: " << username;
    return true;
  }

  if (!host_owner_emails_.contains(canonical_email)) {
    LOG(ERROR) << canonical_email << " does not have access to this machine.";
    return false;
  }

  // Verify the remote user is not disallowed based on the client domain policy.
  if (client_domain_list_.empty()) {
    return true;
  }

  bool allowed_by_policy = IsInAllowlist(domain, client_domain_list_);
  LOG_IF(ERROR, !allowed_by_policy) << canonical_email << " has a domain which "
                                    << "is not in the client domain allowlist.";
  return allowed_by_policy;
}

void HostProcess::CreateAuthenticatorFactory() {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());

  if (state_ != HOST_STARTED) {
    return;
  }

  std::string local_certificate = key_pair_->GenerateCertificate();
  if (local_certificate.empty()) {
    LOG(ERROR) << "Failed to generate host certificate.";
    ShutdownHost(kInitializationFailed);
    return;
  }

  if (peer_session_factory_) {
    // `CreateAuthenticatorFactory()` is called dynamically upon configuration
    // or policy changes (such as when the user updates their PIN in
    // `OnConfigParsed()`). We clear the pairing callback here before re-wiring
    // authentication to ensure we do not retain a stale or invalid callback if
    // pairing is no longer enabled under the new configuration.
    peer_session_factory_->set_request_pairing_callback(base::NullCallback());
  }

  auto auth_config = std::make_unique<protocol::HostAuthenticationConfig>(
      local_certificate, key_pair_);
  if (is_cloud_host_) {
    CHECK(require_session_authorization_);
    // |instance_identity_token_getter_| is initialized when we configured the
    // heartbeat sender to target Cloud APIs, the expectation is that it will
    // be initialized well before the point we need it for session authz.
    CHECK(instance_identity_token_getter_);
    auth_config->AddSessionAuthzAuth(
        base::MakeRefCounted<CloudSessionAuthzServiceClientFactory>(
            oauth_token_getter_.get(), instance_identity_token_getter_.get(),
            context_->url_loader_factory()));
  } else if (require_session_authorization_ ||
             (is_corp_host_ && !allow_pin_auth_.value_or(false))) {
    auth_config->AddSessionAuthzAuth(
        base::MakeRefCounted<CorpSessionAuthzServiceClientFactory>(
            context_->url_loader_factory(),
            corp_oauth_token_getter_->GetWeakPtr()));

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
    if (!cert_watcher_) {
      cert_watcher_ = std::make_unique<CertificateWatcher>(
          base::BindRepeating(&HostProcess::ShutdownHost,
                              base::Unretained(this), kSuccessExitCode),
          context_->file_task_runner());
      cert_watcher_->Start();
    }
    cert_watcher_->SetMonitor(host_->status_monitor());
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  } else {
    scoped_refptr<PairingRegistry> pairing_registry;
    if (allow_pairing_) {
      // On Windows |pairing_registry_| is initialized in
      // InitializePairingRegistry().
#if !BUILDFLAG(IS_WIN)
      if (!pairing_registry_) {
        std::unique_ptr<PairingRegistry::Delegate> delegate =
            CreatePairingRegistryDelegate();

        if (delegate) {
          pairing_registry_ = new PairingRegistry(context_->file_task_runner(),
                                                  std::move(delegate));
        }
      }
#endif  // BUILDFLAG(IS_WIN)

      pairing_registry = pairing_registry_;
    }

    auth_config->AddPairingAuth(pairing_registry);
    auth_config->AddSharedSecretAuth(pin_hash_);
    if (peer_session_factory_ && allow_pairing_) {
      peer_session_factory_->set_request_pairing_callback(base::BindRepeating(
          &HostProcess::RequestPairing, base::Unretained(this)));
    }
  }
  HOST_LOG << "Host's supported authentication methods: ";
  for (const auto& method : auth_config->GetSupportedMethods()) {
    HOST_LOG << "  " << AuthenticationMethodToString(method);
  }
  std::unique_ptr<protocol::AuthenticatorFactory> factory =
      std::make_unique<protocol::Me2MeHostAuthenticatorFactory>(
          base::BindRepeating(&HostProcess::CheckAccessPermission, this),
          std::move(auth_config));

#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_CHROMEOS)
  // For Linux and Mac single-process hosts, perform a PAM authorization step
  // after authentication. For multi-process hosts, the check will be done by
  // the daemon process.
  if (!multi_process_) {
    factory = std::make_unique<PamAuthorizationFactory>(std::move(factory));
  }
#endif  // BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_CHROMEOS)
  host_->SetAuthenticatorFactory(std::move(factory));
}

void HostProcess::RequestPairing(
    const std::string& client_name,
    PeerSessionFactory::RequestPairingResponseCallback response_cb) {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  if (!allow_pairing_ || !pairing_registry_ || client_name.empty() ||
      client_name.size() > PeerSessionImpl::kMaxClientNameLength ||
      !base::IsStringUTF8(client_name)) {
    std::move(response_cb).Run(std::nullopt);
    return;
  }
  protocol::PairingRegistry::Pairing pairing =
      pairing_registry_->CreatePairing(client_name);
  if (!pairing.is_valid() || pairing.client_id().empty() ||
      pairing.shared_secret().empty()) {
    std::move(response_cb).Run(std::nullopt);
    return;
  }
  protocol::PairingResponse pairing_response;
  pairing_response.set_client_id(pairing.client_id());
  pairing_response.set_shared_secret(pairing.shared_secret());
  std::move(response_cb).Run(std::move(pairing_response));
}

// IPC::Listener implementation.
void HostProcess::OnChannelError() {
  DCHECK(context_->ui_task_runner()->BelongsToCurrentThread());

  // Shutdown the host if the daemon process disconnects the IPC channel.
  context_->network_task_runner()->PostTask(
      FROM_HERE,
      base::BindOnce(&HostProcess::ShutdownHost, this, kSuccessExitCode));
}

void HostProcess::OnAssociatedInterfaceRequest(
    const std::string& interface_name,
    mojo::ScopedInterfaceEndpointHandle handle) {
#if BUILDFLAG(REMOTING_MULTI_PROCESS)
  DCHECK(context_->ui_task_runner()->BelongsToCurrentThread());

  if (!multi_process_) {
    LOG(ERROR) << "Unexpected call requesting an associated interface: "
               << interface_name << ", crashing the network process";
    CrashProcess(__FUNCTION__, __FILE__, __LINE__);
    return;
  }

  if (interface_name == mojom::RemotingHostControl::Name_) {
    if (remoting_host_control_.is_bound()) {
      LOG(ERROR) << "Receiver already bound for associated interface: "
                 << mojom::RemotingHostControl::Name_;
      CrashProcess(__FUNCTION__, __FILE__, __LINE__);
    }

    mojo::PendingAssociatedReceiver<mojom::RemotingHostControl>
        pending_receiver(std::move(handle));
    remoting_host_control_.Bind(std::move(pending_receiver));
  } else if (interface_name == mojom::WorkerProcessControl::Name_) {
    if (worker_process_control_.is_bound()) {
      LOG(ERROR) << "Receiver already bound for associated interface: "
                 << mojom::WorkerProcessControl::Name_;
      CrashProcess(__FUNCTION__, __FILE__, __LINE__);
    }

    mojo::PendingAssociatedReceiver<mojom::WorkerProcessControl>
        pending_receiver(std::move(handle));
    worker_process_control_.Bind(std::move(pending_receiver));
  } else {
    LOG(ERROR) << "Unknown associated interface requested: " << interface_name
               << ", crashing the network process";
    CrashProcess(__FUNCTION__, __FILE__, __LINE__);
  }
#else
  NOTREACHED();
#endif
}

void HostProcess::StartOnUiThread() {
  DCHECK(context_->ui_task_runner()->BelongsToCurrentThread());

  if (!InitWithCommandLine(base::CommandLine::ForCurrentProcess())) {
    // Shutdown the host if the command line is invalid.
    ShutdownOnUiThread();
    return;
  }

  // Determine if the CPU this host is running on meets a set of minimum
  // requirements. Note that this isn't a perfect solution as it is possible
  // that the host will have crashed prior to reaching this point in the code,
  // however this is the earliest time we can log an offline reason to the
  // directory if it is unsupported.
  if (!IsCpuSupported()) {
    report_offline_reason_ = ExitCodeToString(kCpuNotSupported);
  }

  if (!report_offline_reason_.empty()) {
    // Don't need to do any UI initialization.
    context_->network_task_runner()->PostTask(
        FROM_HERE, base::BindOnce(&HostProcess::StartOnNetworkThread, this));
    return;
  }

  HostSettings::Initialize();

  policy_watcher_ = PolicyWatcher::CreateWithTaskRunner(
      context_->file_task_runner(), context_->management_service());
  policy_watcher_->StartWatching(
      base::BindRepeating(&HostProcess::OnPolicyUpdate, base::Unretained(this)),
      base::BindRepeating(&HostProcess::OnPolicyError, base::Unretained(this)));

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  // For multi-process hosts, `PulseAudioCapturer` will be initialized by the
  // desktop process.
  if (!multi_process_) {
    // Wayland sessions do not set `CHROME_REMOTE_DESKTOP_AUDIO_PIPE`, in which
    // case this will fail and `PipewireAudioCapturer` will be used instead.
    remoting::PulseAudioCapturer::InitializePipeReader(
        context_->file_task_runner());
  }
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_POSIX)
  base::FilePath security_key_socket_name =
      base::CommandLine::ForCurrentProcess()->GetSwitchValuePath(
          kAuthSocknameSwitchName);
  if (!security_key_socket_name.empty()) {
    remoting::SecurityKeyAuthHandlerPosix::SetSecurityKeySocketName(
        security_key_socket_name);
    desktop_environment_options_.set_enable_security_key(true);
  }
#if BUILDFLAG(IS_LINUX)
  else if (multi_process_) {
    desktop_environment_options_.set_enable_security_key(true);
  }
#endif  // BUILDFLAG(IS_LINUX)
#elif BUILDFLAG(IS_WIN)
  desktop_environment_options_.set_enable_security_key(true);
#endif

  // Create a desktop environment factory appropriate to the build type &
  // platform. Single-process hosts require UI-thread initialization for
  // Me2MeDesktopEnvironmentFactory. Multi-process hosts create their session
  // and desktop environment factories on the network thread in StartHost().
#if BUILDFLAG(REMOTING_MULTI_PROCESS)
  if (!multi_process_)
#endif
  {
    desktop_environment_factory_ =
        std::make_unique<Me2MeDesktopEnvironmentFactory>(
            context_->network_task_runner(), context_->ui_task_runner(),
            CreateDesktopInteractionStrategyFactory(
                context_->network_task_runner(), context_->ui_task_runner(),
                context_->video_capture_task_runner(),
                context_->input_task_runner()));
  }

  context_->network_task_runner()->PostTask(
      FROM_HERE, base::BindOnce(&HostProcess::StartOnNetworkThread, this));
}

void HostProcess::ShutdownOnUiThread() {
  DCHECK(context_->ui_task_runner()->BelongsToCurrentThread());

  context_->network_task_runner()->PostTask(
      FROM_HERE, base::BindOnce(&HostProcess::ShutdownOnNetworkThread, this));


  // Tear down resources that need to be torn down on the UI thread.
  desktop_environment_factory_.reset();
  policy_watcher_.reset();
  daemon_channel_.reset();

  // Release the remotes after the daemon channel has been closed.
#if BUILDFLAG(IS_MAC)
  legacy_remoting_host_control_.reset();
#endif
#if BUILDFLAG(REMOTING_MULTI_PROCESS)
  remoting_host_control_.reset();
  worker_process_control_.reset();
#endif

  // It is now safe for the HostProcess to be deleted.
  self_ = nullptr;

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  // Cause the global AudioPipeReader to be freed, otherwise the audio
  // thread will remain in-use and prevent the process from exiting.
  // TODO(wez): DesktopEnvironmentFactory should own the pipe reader.
  // See crbug.com/161373 and crbug.com/104544.
  PulseAudioCapturer::InitializePipeReader(nullptr);
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
}

void HostProcess::OnHostNotFound() {
  LOG(ERROR) << "Host ID not found.";
  ShutdownHost(kInvalidHostIdExitCode);
}

void HostProcess::OnFirstHeartbeatSuccessful() {
  if (state_ != HOST_STARTED) {
    return;
  }
  HOST_LOG << "Host ready to receive connections.";
#if BUILDFLAG(IS_POSIX)
  if (signal_parent_) {
    kill(getppid(), SIGUSR1);
    signal_parent_ = false;
  }
#endif
}

void HostProcess::OnUpdateHostOwner(std::string_view owner_email) {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  DCHECK(!owner_email.empty());

  // Use a canonical email form here for matching against FTL signaling IDs.
  current_host_owner_email_ = GetCanonicalEmail(owner_email);
#if BUILDFLAG(REMOTING_MULTI_PROCESS)
  if (multi_process_) {
    SetRequiredUsernameOnDaemonProcess();
  }
#endif
  if (host_owner_emails_.contains(current_host_owner_email_)) {
    return;
  }

  LOG(INFO) << "Adding '" << current_host_owner_email_
            << "' to host owner emails.";
  host_owner_emails_.emplace(current_host_owner_email_);

  ApplyHostDomainListPolicy();
}

void HostProcess::OnUpdateRequireSessionAuthorization(bool require) {
  if (require == require_session_authorization_) {
    return;
  }

  LOG(INFO) << "Updating require_session_authorization from "
            << require_session_authorization_ << " to " << require;
  require_session_authorization_ = require;
}

void HostProcess::OnHostDeleted() {
  LOG(ERROR) << "Host was deleted from the directory.";
  ShutdownHost(kHostDeletedExitCode);
}

#if BUILDFLAG(IS_MAC)

void HostProcess::ResumeProcess() {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  if (state_ == HOST_GOING_OFFLINE_TO_STOP) {
    return;
  }
  HOST_LOG << "Resuming process";
  SetState(HOST_STARTING);
  StartHostIfReady();
}

void HostProcess::SuspendProcess() {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  if (state_ == HOST_SUSPENDED || state_ == HOST_GOING_OFFLINE_TO_STOP) {
    return;
  }
  HOST_LOG << "Suspending process";
  SetState(HOST_SUSPENDED);
  GoOffline(kHostOfflineReasonSuspended);
}

void HostProcess::BindRemotingHostControl(
    mojo::PendingReceiver<mojom::RemotingHostControl> receiver) {
  if (!context_->ui_task_runner()->BelongsToCurrentThread()) {
    context_->ui_task_runner()->PostTask(
        FROM_HERE, base::BindOnce(&HostProcess::BindRemotingHostControl, this,
                                  std::move(receiver)));
    return;
  }
  DCHECK(!multi_process_);
  DCHECK(!legacy_remoting_host_control_.is_bound());
  legacy_remoting_host_control_.Bind(std::move(receiver));
}

#endif

#if BUILDFLAG(REMOTING_MULTI_PROCESS)
void HostProcess::ApplyHostConfig(base::DictValue config) {
  DCHECK(context_->ui_task_runner()->BelongsToCurrentThread());
  OnConfigParsed(std::move(config));
}
#endif

#if BUILDFLAG(IS_WIN)
void HostProcess::InitializePairingRegistry(
    ::mojo::PlatformHandle privileged_handle,
    ::mojo::PlatformHandle unprivileged_handle) {
  // This IPC is handled on the UI thread and bounced over to the network thread
  // so being called on any other thread is unexpected.
  DCHECK(context_->ui_task_runner()->BelongsToCurrentThread() ||
         context_->network_task_runner()->BelongsToCurrentThread());

  if (context_->ui_task_runner()->BelongsToCurrentThread()) {
    context_->network_task_runner()->PostTask(
        FROM_HERE, base::BindOnce(&HostProcess::InitializePairingRegistry, this,
                                  std::move(privileged_handle),
                                  std::move(unprivileged_handle)));
    return;
  }
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());

  // |pairing_registry_| must only be initialized once.
  DCHECK(!pairing_registry_) << "Received multiple calls to initialize the "
                             << "pairing registry";

  std::unique_ptr<PairingRegistryDelegateWin> delegate(
      new PairingRegistryDelegateWin());
  delegate->SetRootKeys(static_cast<HKEY>(privileged_handle.ReleaseHandle()),
                        static_cast<HKEY>(unprivileged_handle.ReleaseHandle()));

  pairing_registry_ =
      new PairingRegistry(context_->file_task_runner(), std::move(delegate));

  // (Re)Create the authenticator factory now that |pairing_registry_| has been
  // initialized.
  CreateAuthenticatorFactory();
}

#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_MAC)
void HostProcess::BindChromotingHostServices(
    mojo::PendingReceiver<mojom::ChromotingHostServices> receiver) {
  if (context_->ui_task_runner()->BelongsToCurrentThread()) {
    context_->network_task_runner()->PostTask(
        FROM_HERE, base::BindOnce(&HostProcess::BindChromotingHostServices,
                                  this, std::move(receiver)));
    return;
  }
  // This IPC is handled on the UI thread and bounced over to the network thread
  // so being called on any other thread is unexpected.
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  if (!host_) {
    LOG(ERROR) << "Binding rejected. Host has not started.";
    return;
  }
  host_->BindChromotingHostServices(std::move(receiver));
}
#endif

#if BUILDFLAG(IS_MAC)

void HostProcess::ConnectAgentProcessBroker() {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  agent_process_broker_client_ = std::make_unique<AgentProcessBrokerClient>(
      base::BindOnce(&HostProcess::OnAgentProcessTerminationRequested,
                     base::Unretained(this)),
      base::BindOnce(&HostProcess::OnAgentProcessBrokerDisconnected,
                     base::Unretained(this)));
  if (!agent_process_broker_client_->ConnectToServer()) {
    LOG(ERROR) << "Failed to connect to agent process broker.";
    ShutdownHost(kInitializationFailed);
    return;
  }
  agent_process_broker_client_->OnAgentProcessLaunched(this);
}

void HostProcess::OnAgentProcessTerminationRequested() {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  HOST_LOG << "Host terminated by agent process broker.";
  ShutdownHost(kTerminatedByAgentProcessBroker);
}

void HostProcess::OnAgentProcessBrokerDisconnected() {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  HOST_LOG << "Agent process broker disconnected.";
  ShutdownHost(kAgentProcessBrokerDisconnected);
}

#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(REMOTING_MULTI_PROCESS)
void HostProcess::SetRequiredUsernameOnDaemonProcess() {
  DCHECK(multi_process_);

  if (!set_required_username_callback_) {
    // SetRequiredUsernameOnDaemonProcess() will be called again in
    // StartHost() once `set_required_username_callback_` is set.
    return;
  }
  if (current_host_owner_email_.empty()) {
    // SetRequiredUsernameOnDaemonProcess() will be called again once
    // `current_host_owner_email_` is set.
    return;
  }
  if (!require_host_username_match_) {
    set_required_username_callback_.Run({});
    return;
  }
  auto email_parts = base::SplitStringOnce(current_host_owner_email_, '@');
  if (!email_parts.has_value()) {
    LOG(ERROR) << current_host_owner_email_ << " is not a valid email address";
    return;
  }
  set_required_username_callback_.Run(email_parts->first);
}
#endif

// Applies the host config, returning true if successful.
bool HostProcess::ApplyConfig(const base::DictValue& config) {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());

  ASSIGN_OR_RETURN(std::string_view host_id, config.FindStr(kHostIdConfigPath),
                   [] {
                     LOG(ERROR) << "Host config is missing a required path: `"
                                << kHostIdConfigPath << "`";
                     return false;
                   });
  host_id_ = host_id;

  ASSIGN_OR_RETURN(std::string_view key_base64,
                   config.FindStr(kPrivateKeyConfigPath), [] {
                     LOG(ERROR) << "Host config is missing a required path: `"
                                << kPrivateKeyConfigPath << "`";
                     return false;
                   });

  bool generate_private_key = key_base64 == "generate";
  if (generate_private_key) {
    HOST_LOG << "private_key is set to 'generate', generating a new key pair.";
    key_pair_ = RsaKeyPair::Generate();
  } else {
    key_pair_ = RsaKeyPair::FromString(key_base64);
  }
  if (!key_pair_.get()) {
    LOG(ERROR) << "Host config has an invalid value for path: `"
               << kPrivateKeyConfigPath << "`";
    return false;
  }

  // Retrieve the service account used for signaling and backend requests.
  ASSIGN_OR_RETURN(std::string_view service_account_email,
                   config.FindStr(kServiceAccountConfigPath), [] {
                     LOG(ERROR) << "Host config is missing a required path: `"
                                << kServiceAccountConfigPath << "`";
                     return false;
                   });
  if (service_account_email.empty()) {
    LOG(ERROR) << "Host config has an empty value for path: `"
               << kServiceAccountConfigPath << "`";
    return false;
  }
  service_account_email_ = service_account_email;

  // Retrieve robot account credentials for session signaling.
  ASSIGN_OR_RETURN(std::string_view oauth_refresh_token,
                   config.FindStr(kOAuthRefreshTokenConfigPath), [] {
                     LOG(ERROR) << "Host config is missing a required path: `"
                                << kOAuthRefreshTokenConfigPath << "`";
                     return false;
                   });
  if (oauth_refresh_token.empty()) {
    LOG(ERROR) << "Host config has an empty value for path: `"
               << kOAuthRefreshTokenConfigPath << "`";
    return false;
  }
  oauth_refresh_token_ = oauth_refresh_token;

  // Retrieve the host_owner field value.
  ASSIGN_OR_RETURN(std::string_view host_owner,
                   config.FindStr(kHostOwnerConfigPath), [] {
                     LOG(ERROR) << "Host config is missing a required path: `"
                                << kHostOwnerConfigPath << "`";
                     return false;
                   });
  OnUpdateHostOwner(host_owner);

  is_cloud_host_ = config.FindStr(kHostTypeHintPath) == kCloudHostTypeHint;
  is_corp_host_ = IsCorpHostConfig(config);

  require_session_authorization_ =
      config.FindBool(kRequireSessionAuthorizationPath).value_or(false);

  std::optional<std::string_view> host_secret_hash =
      config.FindStr(kHostSecretHashConfigPath);
  if (require_session_authorization_) {
    HOST_LOG << "Host config specifies that Session Authorization is required.";
    HOST_LOG << "PIN authentication is disabled.";
  } else if (host_secret_hash) {
    if (generate_private_key) {
      // Allowing PIN auth, based on the existence of `host_secret_hash`,
      // requires a stable private_key to validate incoming connection requests.
      // We should not allow both modes, otherwise PIN connections will fail for
      // a non-obvious reason (to the client).
      LOG(ERROR) << "Host config cannot define a host_secret_hash value when "
                 << "using a dynamically generated KeyPair.";
      return false;
    }
    if (!ParsePinHashFromConfig(*host_secret_hash, host_id_, &pin_hash_)) {
      LOG(ERROR) << "Host config has an invalid value for path: `"
                 << kHostSecretHashConfigPath << "`";
      return false;
    }
  } else if (is_corp_host_) {
    // TODO: joedow - Remove this codepath once all Corp host configs include
    // the kRequireSessionAuthorizationPath attribute.
    HOST_LOG << "No value store for: " << kHostSecretHashConfigPath << ". PIN "
             << "authentication is disabled.";
  } else {
    LOG(ERROR) << "Host config is missing a required path: `"
               << kHostSecretHashConfigPath << "`";
    return false;
  }

  return true;
}

void HostProcess::OnPolicyUpdate(base::DictValue policies) {
  if (!context_->network_task_runner()->BelongsToCurrentThread()) {
    context_->network_task_runner()->PostTask(
        FROM_HERE, base::BindOnce(&HostProcess::OnPolicyUpdate, this,
                                  std::move(policies)));
    return;
  }

  // Update the local policies held by `local_session_policies_provider_`. This
  // will notify any active client sessions of the updated local session
  // policies. Those sessions will terminate themselves if their effective
  // session policies come from `local_session_policies_provider_`.
  // Use the platform policies instead of `policies`, since the latter only has
  // incremental changes.
  std::optional<SessionPolicies> local_session_policies =
      SessionPoliciesFromDict(policy_watcher_->GetPlatformPolicies());
  if (!local_session_policies) {
    LOG(ERROR) << "Invalid local session policies.";
    OnPolicyError();
    return;
  }
  local_session_policies_provider_.set_local_policies(*local_session_policies);

  bool restart_required = false;
  restart_required |= OnClientDomainListPolicyUpdate(policies);
  restart_required |= OnHostDomainListPolicyUpdate(policies);
  restart_required |= OnPairingPolicyUpdate(policies);
  restart_required |= OnEnableUserInterfacePolicyUpdate(policies);
  restart_required |= OnAllowRemoteAccessConnections(policies);
  restart_required |= OnAllowPinAuthenticationUpdate(policies);

  policy_state_ = POLICY_LOADED;

  if (state_ == HOST_STARTING) {
    DCHECK(!host_);
    StartHostIfReady();
  } else if (state_ == HOST_STARTED) {
    if (restart_required) {
      RestartHost(kHostOfflineReasonPolicyChangeRequiresRestart);
    }
  }
}

void HostProcess::OnPolicyError() {
  if (!context_->network_task_runner()->BelongsToCurrentThread()) {
    context_->network_task_runner()->PostTask(
        FROM_HERE, base::BindOnce(&HostProcess::OnPolicyError, this));
    return;
  }

  if (policy_state_ != POLICY_ERROR_REPORTED) {
    policy_state_ = POLICY_ERROR_REPORT_PENDING;
    if ((state_ == HOST_STARTED) ||
        (state_ == HOST_STARTING && !config_.empty())) {
      ReportPolicyErrorAndRestartHost();
    }
  }
}

void HostProcess::ReportPolicyErrorAndRestartHost() {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  DCHECK(!config_.empty());

  DCHECK_EQ(policy_state_, POLICY_ERROR_REPORT_PENDING);
  policy_state_ = POLICY_ERROR_REPORTED;

  HOST_LOG << "Restarting the host due to policy errors.";
  RestartHost(kHostOfflineReasonPolicyReadError);
}

void HostProcess::ApplyHostDomainListPolicy() {
  if (state_ != HOST_STARTED) {
    return;
  }

  HOST_LOG << "Policy sets host domains: "
           << base::JoinString(host_domain_list_, ", ");
  if (host_domain_list_.empty()) {
    return;
  }

  std::set<std::string> allowed_emails;
  for (const std::string& owner_email : host_owner_emails_) {
    auto email_parts = base::SplitStringOnce(owner_email, '@');
    if (!email_parts.has_value()) {
      LOG(WARNING) << owner_email << " is not a valid email address";
      continue;
    }
    auto domain = email_parts->second;
    bool allowed_by_policy = IsInAllowlist(domain, host_domain_list_);
    if (allowed_by_policy) {
      allowed_emails.emplace(owner_email);
    } else {
      LOG(WARNING) << owner_email << " is not allowed by host domain policy";
    }
  }
  host_owner_emails_.swap(allowed_emails);
  if (host_owner_emails_.empty()) {
    LOG(ERROR) << "No owner emails are allowed based on host domain policy.";
    ShutdownHost(kInvalidHostDomainExitCode);
  }
}

void HostProcess::ApplyAllowRemoteAccessConnections() {
  if (state_ != HOST_STARTED) {
    return;
  }

  HOST_LOG << "Policy allows remote access connections: "
           << allow_remote_access_connections_;

  if (!allow_remote_access_connections_) {
    ShutdownHost(kRemoteAccessDisallowedExitCode);
  }
}

bool HostProcess::OnHostDomainListPolicyUpdate(
    const base::DictValue& policies) {
  // Returns false: never restart the host after this policy update.
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());

  const base::ListValue* list =
      policies.FindList(policy::key::kRemoteAccessHostDomainList);
  if (!list) {
    return false;
  }

  host_domain_list_.clear();
  for (const auto& value : *list) {
    host_domain_list_.emplace_back(value.GetStr());
  }

  ApplyHostDomainListPolicy();
  return false;
}

bool HostProcess::OnClientDomainListPolicyUpdate(
    const base::DictValue& policies) {
  // Returns true if the host has to be restarted after this policy update.
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  const base::ListValue* list =
      policies.FindList(policy::key::kRemoteAccessHostClientDomainList);
  if (!list) {
    return false;
  }

  client_domain_list_.clear();
  for (const auto& value : *list) {
    client_domain_list_.emplace_back(value.GetStr());
  }

  return true;
}

bool HostProcess::OnPairingPolicyUpdate(const base::DictValue& policies) {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());

  std::optional<bool> allow_pairing =
      policies.FindBool(policy::key::kRemoteAccessHostAllowClientPairing);
  if (!allow_pairing.has_value()) {
    return false;
  }

  allow_pairing_ = *allow_pairing;
  if (allow_pairing_) {
    HOST_LOG << "Policy enables client pairing.";
  } else {
    HOST_LOG << "Policy disables client pairing.";
  }
  return true;
}


bool HostProcess::OnAllowPinAuthenticationUpdate(
    const base::DictValue& policies) {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());

  const base::Value* allow_pin_auth =
      policies.Find(policy::key::kRemoteAccessHostAllowPinAuthentication);
  if (!allow_pin_auth) {
    return false;
  }

  // Save the value until we have parsed the host config since the default
  // behavior depends on whether the user is a googler.
  if (allow_pin_auth->is_none()) {
    // The policy has been unset.
    allow_pin_auth_.reset();
  } else {
    allow_pin_auth_ = allow_pin_auth->GetIfBool();
    DCHECK(allow_pin_auth_.has_value());
    if (*allow_pin_auth_) {
      HOST_LOG << "Policy allows PIN and pairing authentication methods.";
    } else {
      HOST_LOG << "Policy disallows PIN or pairing authentication methods.";
    }
  }

  // Restart required.
  return true;
}

bool HostProcess::OnEnableUserInterfacePolicyUpdate(
    const base::DictValue& policies) {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());

  std::optional<bool> enable_user_interface =
      policies.FindBool(policy::key::kRemoteAccessHostEnableUserInterface);
  if (!enable_user_interface) {
    return false;
  }

  // Save the value until we have parsed the host config since we only want the
  // policy to be applied to machines owned by a Googler.
  enable_user_interface_ = *enable_user_interface;
  if (enable_user_interface_) {
    HOST_LOG << "Policy enables user interface for non-curtained sessions.";
  } else {
    HOST_LOG << "Policy disables user interface for non-curtained sessions.";
  }

  // Restart required.
  return true;
}

bool HostProcess::OnAllowRemoteAccessConnections(
    const base::DictValue& policies) {
  // Returns false: never restart the host after this policy update.
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());

  std::optional<bool> allow_remote_access_connections = policies.FindBool(
      policy::key::kRemoteAccessHostAllowRemoteAccessConnections);
  if (!allow_remote_access_connections.has_value()) {
    return false;
  }

  // Update the value if the policy was set and retrieval was successful.
  allow_remote_access_connections_ = *allow_remote_access_connections;
  ApplyAllowRemoteAccessConnections();
  return false;
}

std::optional<ErrorCode> HostProcess::OnSessionPoliciesReceived(
    const SessionPolicies& session_policies) {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());

  // We currently only validate the host_username_match_required policy here.
  // Other policies are validated by ClientSession.

  require_host_username_match_ =
      session_policies.host_username_match_required.value_or(false);
#if BUILDFLAG(REMOTING_MULTI_PROCESS)
  if (multi_process_) {
    // For multi-process hosts, the host username match policy will be enforced
    // by the daemon process.
    SetRequiredUsernameOnDaemonProcess();
    return std::nullopt;
  }
#endif
  if (!require_host_username_match_) {
    return std::nullopt;
  }

#if BUILDFLAG(IS_WIN)
  // The Windows host is always multi-process.
  NOTREACHED();
#else  // BUILDFLAG(IS_WIN) #else

#if BUILDFLAG(IS_APPLE)
  // On Mac, we run as root at the login screen, so the username won't match.
  // However, there's no need to enforce the policy at the login screen, as
  // the client will have to reconnect if a login occurs.
  if (getuid() == 0) {
    return std::nullopt;
  }
#endif

  std::string username = GetUsername();
  LOG(INFO) << "Current local username is '" << username << "'";
  for (const std::string& owner_email : host_owner_emails_) {
    auto email_parts = base::SplitStringOnce(owner_email, '@');
    if (!email_parts.has_value()) {
      LOG(WARNING) << owner_email << " is not a valid email address";
      continue;
    }
    auto owner_username = email_parts->first;
    if (base::EqualsCaseInsensitiveASCII(username, owner_username)) {
      LOG(INFO) << owner_email << " matches the local username";
      return std::nullopt;
    }
    LOG(WARNING) << owner_email << " does not match the local username";
  }

  LOG(ERROR) << "No owner emails are allowed based on match username policy.";
  // TODO: crbug.com/359977809 - Add a new error code for mismatched username.
  return ErrorCode::DISALLOWED_BY_POLICY;

#endif  // BUILDFLAG(IS_WIN) #else
}

void HostProcess::InitializeSignaling() {
  DCHECK(!host_id_.empty());  // ApplyConfig() should already have been run.
  DCHECK(!ftl_signal_strategy_);
  DCHECK(!corp_signal_strategy_);
  CHECK(!oauth_token_manager_);
  DCHECK(!oauth_token_getter_);
  CHECK(!corp_oauth_token_getter_);
  DCHECK(!ftl_signaling_connector_);
  DCHECK(!heartbeat_sender_);

  oauth_token_manager_ = std::make_unique<OAuthTokenManager>(
      OAuthTokenManager::Credentials(service_account_email_,
                                     oauth_refresh_token_,
                                     /*is_service_account=*/true),
      context_->url_loader_factory());
  oauth_token_getter_ = oauth_token_manager_->CreateTokenGetter();
  corp_oauth_token_getter_ =
      oauth_token_manager_->CreateTokenGetter({kCorpOAuthScope});

  zombie_host_detector_ = std::make_unique<ZombieHostDetector>(base::BindOnce(
      &HostProcess::OnZombieStateDetected, base::Unretained(this)));

#if BUILDFLAG(IS_LINUX)
  // TODO: joedow - Remove Linux scope after this codepath has been stabilized.
  const base::CommandLine* cmd_line = base::CommandLine::ForCurrentProcess();
  if (cmd_line->HasSwitch(kEnableCorpMessaging)) {
    corp_signal_strategy_ = std::make_unique<CorpSignalStrategy>(
        context_->url_loader_factory(), GetUsername(), key_pair_);
    corp_signaling_connector_ =
        std::make_unique<CorpSignalingConnector>(corp_signal_strategy_.get());
    corp_signaling_connector_->Start();
  }
#endif

  ftl_signal_strategy_ = std::make_unique<FtlSignalStrategy>(
      oauth_token_manager_->CreateTokenGetter(), context_->url_loader_factory(),
      std::make_unique<FtlHostDeviceIdProvider>(host_id_),
      zombie_host_detector_.get());
  ftl_signaling_connector_ = std::make_unique<FtlSignalingConnector>(
      ftl_signal_strategy_.get(),
      base::BindOnce(&HostProcess::OnAuthFailed, base::Unretained(this)));
  ftl_signaling_connector_->Start();

  // Create the appropriate API service client (corp, cloud, or me2me) for the
  // HeartbeatSender.
  std::unique_ptr<HeartbeatServiceClient> service_client;
  if (is_cloud_host_) {
    // Initialize |instance_identity_token_getter_| so it can be used to
    // generate tokens for calling the private Remoting Cloud API.
    instance_identity_token_getter_ =
        std::make_unique<InstanceIdentityTokenGetterImpl>(
            base::StringPrintf(
                "https://%s",
                ServiceUrls::GetInstance()->remoting_cloud_private_endpoint()),
            context_->url_loader_factory());

    service_client = std::make_unique<CloudHeartbeatServiceClient>(
        host_id_, oauth_token_getter_.get(),
        instance_identity_token_getter_.get(), context_->url_loader_factory());
    // TODO: joedow - Implement CorpHeartbeatServiceClient.
    // } else if (is_corp_host_) {
    //   service_client = std::make_unique<CorpHeartbeatServiceClient>(
    //       host_id_, oauth_token_getter_.get(),
    //       context_->url_loader_factory());
  } else {
    service_client = std::make_unique<Me2MeHeartbeatServiceClient>(
        host_id_, is_corp_host_, oauth_token_getter_.get(),
        context_->url_loader_factory());
  }

  heartbeat_sender_ = std::make_unique<HeartbeatSender>(
      this, host_id_, ftl_signal_strategy_.get(), oauth_token_getter_.get(),
      std::move(service_client), zombie_host_detector_.get(),
      context_->url_loader_factory(), is_corp_host_);

  zombie_host_detector_->Start();
}

void HostProcess::StartHostIfReady() {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  DCHECK_EQ(state_, HOST_STARTING);

  // Start the host if both the config and the policies are loaded.
  if (!config_.empty()) {
    if (!report_offline_reason_.empty()) {
      SetState(HOST_GOING_OFFLINE_TO_STOP);
      GoOffline(report_offline_reason_);
    } else if (policy_state_ == POLICY_LOADED) {
      StartHost();
    } else if (policy_state_ == POLICY_ERROR_REPORT_PENDING) {
      ReportPolicyErrorAndRestartHost();
    }
  }
}

void HostProcess::StartHost() {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  DCHECK(!host_);

#if BUILDFLAG(IS_MAC)
  if (!multi_process_ && !agent_process_broker_client_) {
    HOST_LOG << "Suspending process to wait for broker outcome";
    SetState(HOST_SUSPENDED);
    ConnectAgentProcessBroker();
    return;
  }
#endif

  // This thread is used as a network thread in WebRTC.
  webrtc::ThreadWrapper::EnsureForCurrentMessageLoop();

  SetState(HOST_STARTED);

#if BUILDFLAG(IS_LINUX) && defined(REMOTING_USE_X11)
  if (webrtc::DesktopCapturer::IsRunningUnderWayland()) {
    if (GnomeRemoteDesktopSession::IsRunningUnderGnome()) {
      GnomeRemoteDesktopSession::GetInstance()->Init(
          base::BindOnce([](base::expected<void, std::string> result) {
            if (result.has_value()) {
              LOG(INFO)
                  << "Gnome remote desktop session initialization succeeded.";
            } else {
              LOG(ERROR)
                  << "Gnome remote desktop session initialization failed: "
                  << result.error();
            }
          }));
    } else {
      PortalRemoteDesktopSession::GetInstance()->Init(
          base::BindOnce([](base::expected<void, std::string> result) {
            if (result.has_value()) {
              LOG(INFO)
                  << "Portal remote desktop session initialization succeeded.";
            } else {
              LOG(ERROR)
                  << "Portal remote desktop session initialization failed: "
                  << result.error();
            }
          }));
    }
  }
#endif

  InitializeSignaling();

  // Create the appropriate API service client (corp, cloud, or me2me) for the
  // IceConfigFetcher.
  PeerSessionImplFactory::GetIceConfigFetcherCallback get_ice_config_fetcher_cb;
  if (is_cloud_host_) {
    get_ice_config_fetcher_cb = base::BindRepeating(
        [](scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
           OAuthTokenGetter* oauth_token_getter,
           InstanceIdentityTokenGetter* instance_identity_token_getter)
            -> std::unique_ptr<protocol::IceConfigFetcher> {
          return std::make_unique<protocol::IceConfigFetcherCloud>(
              url_loader_factory, oauth_token_getter,
              instance_identity_token_getter);
        },
        context_->url_loader_factory(), oauth_token_getter_.get(),
        instance_identity_token_getter_.get());
  } else if (is_corp_host_) {
    CHECK(corp_oauth_token_getter_);
    get_ice_config_fetcher_cb = base::BindRepeating(
        [](scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
           base::WeakPtr<OAuthTokenGetter> corp_oauth_token_getter,
           scoped_refptr<base::SequencedTaskRunner> token_getter_task_runner)
            -> std::unique_ptr<protocol::IceConfigFetcher> {
          return std::make_unique<protocol::IceConfigFetcherCorp>(
              url_loader_factory,
              std::make_unique<OAuthTokenGetterProxy>(
                  corp_oauth_token_getter, token_getter_task_runner));
        },
        context_->url_loader_factory(), corp_oauth_token_getter_->GetWeakPtr(),
        context_->network_task_runner());
  } else {
    get_ice_config_fetcher_cb = base::BindRepeating(
        [](scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
           OAuthTokenGetter* oauth_token_getter)
            -> std::unique_ptr<protocol::IceConfigFetcher> {
          return std::make_unique<protocol::IceConfigFetcherDefault>(
              url_loader_factory, oauth_token_getter);
        },
        context_->url_loader_factory(), oauth_token_getter_.get());
  }

  std::unique_ptr<protocol::SessionManager> session_manager(
      new protocol::JingleSessionManager(ftl_signal_strategy_.get()));
  std::unique_ptr<protocol::SessionManager> corp_session_manager;
  if (corp_signal_strategy_) {
    corp_session_manager = std::make_unique<protocol::JingleSessionManager>(
        corp_signal_strategy_.get());
  }

  if (is_corp_host_) {
    // Enabling this policy means that a local user sitting at a host would not
    // see any UI or indication that a remote user was connected.  We do have a
    // few use cases for this internally where we know for a fact that there
    // will not be a local user.  Since that isn't something we can control
    // externally, we don't want to apply this policy for non-Corp machines.
    desktop_environment_options_.set_enable_user_interface(
        enable_user_interface_);
    corp_host_status_logger_ = CorpHostStatusLogger::CreateForRemoteAccess(
        context_->url_loader_factory(), &local_session_policies_provider_,
        corp_oauth_token_getter_->GetWeakPtr());
    corp_host_status_logger_->StartObserving(*session_manager);
  }

  desktop_environment_options_.set_enable_remote_webauthn(true);

#if BUILDFLAG(IS_WIN)
  // Set a default value for whether to allow the dxgi capturer. This value can
  // be explicitly disallowed by the client when session options are applied.
  // The desktop process will check whether DXGI is supported in the session
  // it is capturing before attempting to use it.
  desktop_environment_options_.desktop_capture_options()
      ->set_allow_directx_capturer(true);
#endif

#if BUILDFLAG(REMOTING_MULTI_PROCESS) && BUILDFLAG(IS_WIN)
  CHECK(multi_process_);
  if (use_peer_connection_process_override_.has_value()) {
    enable_peer_connection_process_ = *use_peer_connection_process_override_;
    if (enable_peer_connection_process_) {
      HOST_LOG << "Enabling PeerConnection process (command-line/registry "
                  "override).";
    } else {
      HOST_LOG << "Disabling PeerConnection process (command-line/registry "
                  "override).";
    }
  } else {
    enable_peer_connection_process_ = is_corp_host_;
    if (enable_peer_connection_process_) {
      HOST_LOG << "Enabling PeerConnection process (corp host default).";
    }
  }
#endif

  std::unique_ptr<PeerSessionFactory> peer_session_factory;
#if BUILDFLAG(REMOTING_MULTI_PROCESS)
  if (enable_peer_connection_process_) {
    mojo::PendingAssociatedRemote<mojom::PeerSessionManager>
        peer_session_manager;
    daemon_channel_->GetRemoteAssociatedInterface(
        peer_session_manager.InitWithNewEndpointAndPassReceiver());
    mojo::PendingAssociatedRemote<mojom::DesktopSessionManager>
        desktop_session_manager;
    daemon_channel_->GetRemoteAssociatedInterface(
        desktop_session_manager.InitWithNewEndpointAndPassReceiver());
    auto factory = std::make_unique<IpcPeerSessionFactory>(
        std::move(peer_session_manager), std::move(desktop_session_manager),
        get_ice_config_fetcher_cb);
    set_required_username_callback_ =
        base::BindRepeating(&IpcPeerSessionFactory::SetRequiredUsername,
                            base::Unretained(factory.get()));
    SetRequiredUsernameOnDaemonProcess();
    peer_session_factory_ = factory.get();
    peer_session_factory = std::move(factory);
  } else if (multi_process_) {
    // When the PeerConnection process is disabled, DesktopEnvironmentFactory
    // is instantiated here in the network process for legacy multi-process
    // mode.
    // TODO(crbug.com/502281489): Remove this fallback once the legacy
    // non-PC-process multi-process code path is cleaned up.
    mojo::PendingAssociatedRemote<mojom::DesktopSessionManager>
        desktop_session_manager;
    daemon_channel_->GetRemoteAssociatedInterface(
        desktop_session_manager.InitWithNewEndpointAndPassReceiver());

    auto client = base::MakeRefCounted<DesktopSessionManagerClient>(
        context_->network_task_runner(), std::move(desktop_session_manager));

    auto desktop_environment_factory =
        std::make_unique<IpcDesktopEnvironmentFactory>(
            context_->network_task_runner(), context_->network_task_runner(),
            base::BindRepeating(&DesktopSessionManagerClient::GetDesktopSession,
                                client));
    set_required_username_callback_ = base::BindRepeating(
        &IpcDesktopEnvironmentFactory::SetRequiredUsername,
        base::Unretained(desktop_environment_factory.get()));
    SetRequiredUsernameOnDaemonProcess();

    auto session_factory = std::make_unique<PeerSessionImplFactory>(
        desktop_environment_factory.get(),
        std::move(get_ice_config_fetcher_cb));
    peer_session_factory_ = session_factory.get();
    peer_session_factory = std::move(session_factory);
    desktop_environment_factory_ = std::move(desktop_environment_factory);
  } else
#endif
  {
    auto session_factory = std::make_unique<PeerSessionImplFactory>(
        desktop_environment_factory_.get(),
        std::move(get_ice_config_fetcher_cb));
    peer_session_factory_ = session_factory.get();
    peer_session_factory = std::move(session_factory);
  }

  host_ = std::make_unique<ChromotingHost>(
      std::move(peer_session_factory), std::move(session_manager),
      std::move(corp_session_manager), desktop_environment_options_,
      base::BindRepeating(&HostProcess::OnSessionPoliciesReceived,
                          base::Unretained(this)),
      &local_session_policies_provider_);

#if BUILDFLAG(IS_LINUX)
  const base::CommandLine* cmd_line = base::CommandLine::ForCurrentProcess();
  if (cmd_line->HasSwitch(kEnableWtmpdb)) {
    host_wtmpdb_logger_ =
        std::make_unique<HostWtmpdbLogger>(host_->status_monitor());
  }
#endif

#if BUILDFLAG(IS_MAC)
  // TODO(crbug.com/499082867): Move HostPowerSaveBlocker to DaemonProcessMac
  // in multi-process mode since the Network process runs sandboxed.
  if (!multi_process_) {
    power_save_blocker_ = std::make_unique<HostPowerSaveBlocker>(
        host_->status_monitor(), context_->ui_task_runner());
  }
#else
  power_save_blocker_ = std::make_unique<HostPowerSaveBlocker>(
      host_->status_monitor(), context_->ui_task_runner());
#endif

  ftl_host_change_notification_listener_ =
      std::make_unique<FtlHostChangeNotificationListener>(
          this, ftl_signal_strategy_.get());

  ftl_echo_message_listener_ = std::make_unique<FtlEchoMessageListener>(
      base::BindRepeating(&HostProcess::CheckAccessPermission, this),
      ftl_signal_strategy_.get());

  // Set up reporting the host status notifications.
#if BUILDFLAG(REMOTING_MULTI_PROCESS)
  if (multi_process_) {
    mojo::AssociatedRemote<mojom::HostStatusObserver> remote;
    daemon_channel_->GetRemoteAssociatedInterface(&remote);
    host_event_logger_ = std::make_unique<IpcHostEventLogger>(
        host_->status_monitor(), std::move(remote));
  } else
#endif
  {
    host_event_logger_ =
        HostEventLogger::Create(host_->status_monitor(), kApplicationName);
  }

  // The email provided here is only used for logging via OnHostStarted().
  // TODO: joedow - Update host observer interface to handle multiple email
  // addresses.
  host_->Start(*host_owner_emails_.begin());

#if BUILDFLAG(IS_LINUX)
  // For Multi-process hosts and Mac, ChromotingHostServices connections are
  // handled by another process, then the message pipe is forwarded to the
  // network process.
  if (!multi_process_) {
    host_->StartChromotingHostServices();
  }
#endif

  CreateAuthenticatorFactory();

  ApplyHostDomainListPolicy();
  ApplyAllowRemoteAccessConnections();
}

void HostProcess::OnAuthFailed() {
  ShutdownHost(kInvalidOAuthCredentialsExitCode);
}

void HostProcess::OnZombieStateDetected() {
  RestartHost(kHostOfflineReasonZombieStateDetected);
}

void HostProcess::RestartHost(const std::string& host_offline_reason) {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  DCHECK(!host_offline_reason.empty());

  SetState(HOST_GOING_OFFLINE_TO_RESTART);
  GoOffline(host_offline_reason);
}

void HostProcess::ShutdownHost(HostExitCodes exit_code) {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  *exit_code_out_ = exit_code;

  switch (state_) {
    case HOST_SUSPENDED:
      // A suspended host is not the active host heartbeating to the directory,
      // so pass `kHostOfflineReasonSuspended` to skip reporting an offline
      // reason that would mark the active host offline.
      SetState(HOST_GOING_OFFLINE_TO_STOP);
      GoOffline(kHostOfflineReasonSuspended);
      break;

    case HOST_STARTING:
    case HOST_STARTED:
      SetState(HOST_GOING_OFFLINE_TO_STOP);
      GoOffline(ExitCodeToString(exit_code));
      break;

    case HOST_GOING_OFFLINE_TO_RESTART:
      SetState(HOST_GOING_OFFLINE_TO_STOP);
      break;

    case HOST_GOING_OFFLINE_TO_STOP:
    case HOST_STOPPED:
      // Host is already stopped or being stopped. No action is required.
      break;
  }
}

void HostProcess::GoOffline(const std::string& host_offline_reason) {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  DCHECK(!host_offline_reason.empty());
  DCHECK((state_ == HOST_GOING_OFFLINE_TO_STOP) ||
         (state_ == HOST_GOING_OFFLINE_TO_RESTART) ||
         (state_ == HOST_SUSPENDED));

  // Shut down everything except the HostSignalingManager.
  peer_session_factory_ = nullptr;
#if BUILDFLAG(REMOTING_MULTI_PROCESS)
  set_required_username_callback_.Reset();
#endif
  host_.reset();
  host_event_logger_.reset();
  power_save_blocker_.reset();
  corp_host_status_logger_.reset();
  ftl_host_change_notification_listener_.reset();

  // Before shutting down HostSignalingManager, send the |host_offline_reason|
  // if possible (i.e. if we have the config).
  if (
      // Host is deleted. There is no need to report the host offline reason
      // back to directory.
      host_offline_reason == ExitCodeToString(kHostDeletedExitCode) ||
      // kTerminatedByAgentProcessBroker and kHostOfflineReasonSuspended imply
      // that there is another host process heartbeating. Reporting the offline
      // reason will make the host appear to be offline.
      host_offline_reason ==
          ExitCodeToString(kTerminatedByAgentProcessBroker) ||
      host_offline_reason == kHostOfflineReasonSuspended ||
      // The previous OAuth token may already be revoked; restart immediately
      // with the new credentials rather than sending an offline reason that
      // could fail authentication and permanently stop the host.
      host_offline_reason == kHostOfflineReasonOAuthCredentialsChanged) {
    OnHostOfflineReasonAck(true);
    return;
  } else if (!config_.empty() && !host_id_.empty() &&
             !service_account_email_.empty() && !oauth_refresh_token_.empty()) {
    if (!ftl_signal_strategy_) {
      InitializeSignaling();
    }

    HOST_LOG << "SendHostOfflineReason: sending " << host_offline_reason << ".";
    heartbeat_sender_->SetHostOfflineReason(
        host_offline_reason, base::Seconds(kHostOfflineReasonTimeoutSeconds),
        base::BindOnce(&HostProcess::OnHostOfflineReasonAck, this));
    return;  // Shutdown will resume after OnHostOfflineReasonAck.
  }

  // Continue the shutdown without sending the host offline reason.
  HOST_LOG << "Can't send offline reason (" << host_offline_reason << ") "
           << "without a valid host config.";
  OnHostOfflineReasonAck(false);
}

void HostProcess::OnHostOfflineReasonAck(bool success) {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  DCHECK(!host_);  // Assert that the host is really offline at this point.

  HOST_LOG << "SendHostOfflineReason " << (success ? "succeeded." : "failed.");
  heartbeat_sender_.reset();
  ftl_signaling_connector_.reset();
  ftl_echo_message_listener_.reset();
  ftl_signal_strategy_.reset();
  corp_signaling_connector_.reset();
  corp_signal_strategy_.reset();
  zombie_host_detector_.reset();
  corp_oauth_token_getter_.reset();
  oauth_token_getter_.reset();
  oauth_token_manager_.reset();
  instance_identity_token_getter_.reset();

  if (state_ == HOST_GOING_OFFLINE_TO_RESTART) {
    SetState(HOST_STARTING);
    StartHostIfReady();
  } else if (state_ == HOST_GOING_OFFLINE_TO_STOP) {
    SetState(HOST_STOPPED);

    shutdown_watchdog_->SetExitCode(*exit_code_out_);
    shutdown_watchdog_->Arm();

    config_watcher_.reset();

#if BUILDFLAG(IS_MAC)
    agent_process_broker_client_.reset();
#endif

    // Complete the rest of shutdown on the main thread.
    context_->ui_task_runner()->PostTask(
        FROM_HERE, base::BindOnce(&HostProcess::ShutdownOnUiThread, this));
  } else if (state_ != HOST_SUSPENDED) {
    NOTREACHED();
  }
}

#if BUILDFLAG(REMOTING_MULTI_PROCESS)
void HostProcess::CrashProcess(const std::string& function_name,
                               const std::string& file_name,
                               int line_number) {
  // The daemon requested us to crash the process.
  ::remoting::CrashProcess(function_name, file_name, line_number);
}
#endif

#if BUILDFLAG(IS_WIN)
std::unique_ptr<net::ClientCertStore>
HostProcess::CreateRemoteClientCertStore() {
  DCHECK(context_->network_task_runner()->BelongsToCurrentThread());
  mojo::PendingAssociatedRemote<mojom::CertificateBroker> broker_remote;
  // `daemon_channel_` is initialized in multi-process mode on the UI thread and
  // accessed on the network thread (IPC::ChannelProxy is thread-safe). It will
  // be null in single-process mode or if the host is shutting down. In that
  // case, `broker_remote` remains invalid and RemoteClientCertStore will
  // return an empty list of certificates.
  if (daemon_channel_) {
    daemon_channel_->GetRemoteAssociatedInterface(
        broker_remote.InitWithNewEndpointAndPassReceiver());
  }
  return std::make_unique<RemoteClientCertStore>(std::move(broker_remote));
}
#endif

int HostProcessMain(bool multi_process) {
  HOST_LOG << "Starting host process: version "
           << STRINGIZE(VERSION) << (multi_process ? " (multi-process)"
                                                   : " (single-process)");
  const base::CommandLine* cmd_line = base::CommandLine::ForCurrentProcess();

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  // For the multi-process host, screen capturing and UI rendering should be
  // done by the desktop process.
  if (!multi_process) {
#if defined(REMOTING_USE_X11)
    // Initialize Xlib for multi-threaded use, allowing non-Chromium code to
    // use X11 safely (such as the WebRTC capturer, GTK ...)
    x11::InitXlib();
#endif  // defined(REMOTING_USE_X11)

#if defined(REMOTING_USE_X11)
    if (!cmd_line->HasSwitch(kReportOfflineReasonSwitchName)) {
      // Required for any calls into GTK functions, such as the Disconnect and
      // Continue windows, though these should not be used for the Me2Me case
      // (crbug.com/104377).
#if GTK_CHECK_VERSION(3, 90, 0)
      gtk_init();
#else
      gtk_init(nullptr, nullptr);
#endif
    }
#endif  // defined(REMOTING_USE_X11)
  }  // !multi_process

  // Need to prime the host OS version value for linux to prevent IO on the
  // network thread. base::GetLinuxDistro() caches the result.
  base::GetLinuxDistro();
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

  if (!cmd_line->HasSwitch(kReportOfflineReasonSwitchName)) {
    InitializeMe2MeHostAttributes(multi_process);
  }

  if (cmd_line->HasSwitch(kWebRtcTraceEventFile)) {
    webrtc::tracing::SetupInternalTracer();
    webrtc::tracing::StartInternalCapture(
        cmd_line->GetSwitchValuePath(kWebRtcTraceEventFile)
            .AsUTF8Unsafe()
            .c_str());
  }

  SecurityKeyAuthHandler::set_use_mojo_handler(multi_process);

  base::ThreadPoolInstance::CreateAndStartWithDefaultParams("Me2Me");

  // Create the main task executor and start helper threads.
  base::MessagePumpType message_pump_type = base::MessagePumpType::UI;
#if BUILDFLAG(IS_MAC)
  if (multi_process) {
    // Avoid initializing NSApplication in the headless multi-process network
    // worker.
    message_pump_type = base::MessagePumpType::NS_RUNLOOP;
  }
#endif
  base::SingleThreadTaskExecutor main_task_executor(message_pump_type,
                                                    /*is_main_thread=*/true);
  base::RunLoop run_loop;
  std::unique_ptr<ChromotingHostContext> context =
      ChromotingHostContext::Create(base::MakeRefCounted<AutoThreadTaskRunner>(
          main_task_executor.task_runner(), run_loop.QuitClosure()));
  if (!context) {
    return kInitializationFailed;
  }


  // NetworkChangeNotifier must be initialized after SingleThreadTaskExecutor.
  std::unique_ptr<net::NetworkChangeNotifier> network_change_notifier(
      net::NetworkChangeNotifier::CreateIfNeeded());

#if BUILDFLAG(IS_LINUX) && defined(REMOTING_USE_X11)
  // Create an X11EventSource on all UI threads, so X events on their
  // x11::Connection instances are dispatched. For the multi-process host, X11
  // is only used by the desktop process.
  if (!multi_process) {
    ThreadBoundX11EventSource::CreateForCurrentThread();
    context->input_task_runner()->PostTask(
        FROM_HERE,
        base::BindOnce(&ThreadBoundX11EventSource::CreateForCurrentThread));
  }
#endif  // BUILDFLAG(IS_LINUX) && defined(REMOTING_USE_X11)

  // Create & start the HostProcess using these threads.
  // TODO(wez): The HostProcess holds a reference to itself until Shutdown().
  // Remove this hack as part of the multi-process refactoring.
  int exit_code = kSuccessExitCode;
  ShutdownWatchdog shutdown_watchdog(base::Seconds(kShutdownTimeoutSeconds));
  new HostProcess(std::move(context), multi_process, &exit_code,
                  &shutdown_watchdog);

  // Run the main (also UI) task executor until the host no longer needs it.
  run_loop.Run();

  // Block until tasks blocking shutdown have completed their execution.
  base::ThreadPoolInstance::Get()->Shutdown();

  if (cmd_line->HasSwitch(kWebRtcTraceEventFile)) {
    webrtc::tracing::ShutdownInternalTracer();
  }

  return exit_code;
}

int SingleProcessHostProcessMain() {
  return HostProcessMain(false);
}

#if BUILDFLAG(REMOTING_MULTI_PROCESS)
int NetworkProcessMain() {
  // The network process is just the host process running in multi-process mode.
  return HostProcessMain(true);
}
#endif

}  // namespace remoting
