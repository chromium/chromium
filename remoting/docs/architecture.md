# Chrome Remote Desktop Architecture

## Overview

### ME2ME and IT2ME

Remote access (ME2ME) refers to a feature/mode of CRD where:

*   The user sets up Me2Me once on the host machine. After that it continues to
    run as a daemon process, surviving logouts and reboots.
*   Chrome need not be running in order for the host process to be active.
    Specifically, it is possible to connect as soon as the computer has booted
    up, before anyone is logged on.

Remote support (IT2ME) refers to a feature/mode of CRD where:

*   A user is required at the Host computer to "invite" the Viewer computer to
    connect. This is done via a short-lived numerical code displayed at the Host
    and relayed over the phone to the Viewer.
*   Sessions are paused after 30 minutes, at which point the Host user must
    explicitly approve continuation. The Host process runs as a Native Messaging
    binary, with no privileged access to the system.

### Host and client

The `host` is either the machine that is sharing out its screen, or the process
or software that allows for such functionality, depending on the context. Use
terms like `host machine` and `host process` to disambiguate if necessary.

The `client` is the website used to connect to (and remotely control) the host,
or the machine that does that, depending on the context. Use terms like `client
machine` and `client website` to disambiguate if necessary. Note that the code
for the client website **is not in this repo**.

### WebRTC and Chromotocol

CRD currently uses WebRTC for communication between the host and the client.
There is obsolete code in our code base for a communication protocol called
Chromotocol, which was used by deprecated non-website clients, which will soon
be deleted.

### Multi-process architecture

The CRD Windows host has a multi-process architecture (see `//remoting/SECURITY.md`
for detailed trust boundaries), where we run a privileged daemon process as SYSTEM
at MIC SYSTEM level (`//remoting/host/daemon_process.h`), which also acts as a
Mojo IPC broker (`remoting_host.exe`). A trusted control-plane network process
(`//remoting/host/remoting_me2me_host.cc`) runs as LOCAL_SERVICE at MIC LOW
level (`remoting_network.exe`) for host signaling, heartbeat, authentication, and
session orchestration. A sandboxed peer connection process
(`//remoting/host/peer_connection_process_main.cc`) runs per session as
LOCAL_SERVICE in an AppContainer with Untrusted integrity
(`remoting_peer_connection.exe`) to isolate the untrusted WebRTC stack, data
channels, media codecs, and session services (enabled by default on Corp Windows
hosts, with non-Corp Windows hosts transitioning from the legacy 3-process path
under crbug.com/502281489). A desktop process (`//remoting/host/desktop_process.h`)
runs as SYSTEM at MIC SYSTEM level with `uiAccess="true"` (`remoting_desktop.exe`),
responsible for capturing screen/audio data, injecting input, and handling file
transfers in the user session. In curtain mode, an RDP loopback session process
(`remoting_curtain.exe`) hosts the ActiveX RDP client as LOCAL_SERVICE. There are
also user processes such as the remote-open-url process and remote-webauthn
process, which run as the logged-in user with MIC MEDIUM level within the CRD
session, talking to CRD via Mojo IPC brokered by the daemon process.

The Mac host has an agent process broker process
(`//remoting/host/mac/agent_process_broker_main.cc`), which is used to make sure
only one host process (i.e. network process, but with screen capturing and all
other logic in it) is run at a time. The agent process broker process also acts
as the mojo broker for user processes. It doesn't have a real multi-process
architecture. Network request handling and screen capturing are done in the same
process.

The Linux multi-process host uses `remoting_me2me_host --type=...` in a 4-process
architecture: running the daemon (`--type=daemon`) as `root`, the trusted
control-plane network process (`--type=network`) as the dedicated `_crd_network`
user, the untrusted per-session peer connection process (`--type=peer_connection`)
under `_crd_peer_connection` with Landlock and Seccomp-BPF sandboxing, and the
desktop process (`--type=desktop`) as the target user in their X11 or Wayland
session. (Most Linux hosts currently still use `single_process_host` running as
the local user while multi-process mode is not yet enabled by default.)

When necessary, read the following files:

*   remoting/host/host_main.cc: Logic to select which routine should be run,
    based on the `--type` switch.
    *   This file defines all entry points for processes without a standalone
        binary. The implementations of the entry points live in other files, so
        you will need to look them up if necessary.
    *   This file also has the logic to determine whether the current process is
        a mojo broker.
*   remoting/host/remoting_me2me_host.cc: Entry point of the network process.
*   remoting/host/peer_connection_process_main.cc: Entry point of the peer connection process.
*   remoting/host/daemon_process.h: Class that holds the daemon process logic.
    Note that different platforms have different entry points for the daemon
    process:
    *   remoting/host/win/host_service.cc: The entry point of the daemon process
        on Windows.
    *   remoting/host/linux/daemon_process_main.cc: The entry point of the
        daemon process on Linux.
*   remoting/host/desktop_process_main.cc: Entry point of the desktop process.
*   remoting/host/mojom/peer_session.mojom: Defines interfaces for
    communications between the network process, daemon process, and peer connection process.
*   remoting/host/mojom/desktop_session.mojom: Defines interfaces for
    communications between the daemon process, session owner (peer connection
    process), and desktop process.
*   remoting/host/mojom/remoting_host.mojom: Defines interfaces for
    communications between the network process and the daemon process.
*   remoting/host/mojom/chromoting_host_services.mojom: Defines interfaces to
    allow user processes to communicate with the host.
*   Other files in remoting/host/mojom: Interfaces for other purposes. Read when
    necessary.

## Adding/removing processes

There are two types of processes in CRD, namely, processes with a standalone
binary and processes without a standalone binary. If the developer asks you to
add a new process, ask them which type of process they want to add.

### Processes with a standalone binary

These are processes such as remote-open-url and remote-webauthn. To add a new
process with a standalone binary:

1.  Ask if the developer wants to add everything to a new subdirectory or to an
    existing directory (e.g., `remoting/host/linux/`).
1.  Ask which platform(s) the binary should be added to (e.g., Linux only, or
    both Linux and Windows). This ensures you don't add unnecessary
    platform-specific code or configuration for a binary that only runs on a
    subset of platforms.
1.  Create a main function header for the new binary. Make sure the function has
    `REMOTING_EXPORT`. See remoting/host/linux/migrate_host_main.h or
    remoting/host/remote_open_url/remote_open_url_main.h as examples.
1.  Implement the main function. See
    remoting/host/linux/migrate_host_main.cc or
    remoting/host/remote_open_url/remote_open_url_main.cc as examples. On
    Windows, always read the program name and arguments from
    `base::CommandLine` instead of raw `argc`/`argv` (since CRT-free
    `RunHostMainAndExit()` passes `(0, nullptr)`). Exit-time C/C++ stdio
    flushing is handled centrally by `RunHostMainAndExit()`; only interactive
    prompts before blocking on `stdin` need explicit mid-process
    `fflush(stdout)`.
1.  Create an entry point file calling the function in the main function header.
    For Windows binaries, guard a CRT-free `HostEntryPoint()` calling
    `remoting::RunHostMainAndExit(&remoting::*Main)` behind
    `#if BUILDFLAG(REMOTING_USE_HOST_ENTRY_POINT)` with a standard `main()`
    fallback in `#else` (for non-Windows platforms and Windows sanitizer or
    Clang profiling builds). See
    remoting/host/linux/migrate_host_entry_point.cc or
    remoting/host/remote_open_url/remote_open_url_entry_point.cc as examples.
1.  Create a `source_set` in a BUILD.gn file for the main header with
    `public_deps = [ "//remoting/host:host_main_headers" ]` (using `public_deps`
    rather than `deps` so buildflag headers such as
    `host_entry_point_buildflags.h` are forwarded for `gn check`), and update
    the `host_main_headers` target in `remoting/host/BUILD.gn` so that it is
    visible to the new target. See remoting/host/linux/BUILD.gn or
    remoting/host/remote_open_url/BUILD.gn as examples.
1.  The main function implementation may be added to either a new target
    (usually when it is in a new directory), or an existing target (e.g.,
    `platform_impls` in `remoting/host/linux/BUILD.gn`). If it is a new target,
    make sure it has `configs += [
    "//remoting/build/config:host_implementation" ]`. The target should depend
    on the main header target created in the step above. Otherwise the symbol
    won't be exposed. See remoting/host/remote_open_url/BUILD.gn as an example.
1.  Add the executable target, which depends on the main header target and
    remoting_core. See remoting/host/linux/BUILD.gn or
    remoting/host/remote_open_url/BUILD.gn as examples.
1.  If the binary is for Linux, also add it to:
    *   The `deps` list of `group("remoting_dev_me2me_host")` in
        `remoting/host/linux/BUILD.gn`.
    *   The `inputs` and `deps` lists of `action("remoting_me2me_host_deb_installer")`
        in `remoting/host/installer/linux/BUILD.gn`.
    *   The `PROGNAME` variable definition and `install` sections in
        `remoting/host/installer/linux/Makefile`.
1.  If the process needs to be run on Windows, pay attention to the `if
    (is_win) {...}` section of the example in the step above: set
    `no_default_deps = true` and `ldflags = [ "/ENTRY:HostEntryPoint" ]` under
    `if (remoting_use_host_entry_point)` so the thin wrapper does not bundle a
    duplicate CRT, and update `remoting/host/win/version.rc.jinja2` (and
    `remoting/host/win/core.rc.jinja2` if embedded resources are needed),
    `remoting/host/predefines_win.gni`, and
    `remoting/host/installer/win/host_payload_files.gni`. If it is never run on
    Windows, then you can ignore this step.

### Processes without a standalone binary

These are processes like the daemon process and the network process. They are
run with `$MAIN_HOST_BINARY --type=$PROCESS_TYPE`. For example, you can run the
dev daemon process with `remoting_me2me_host --type=daemon`. To add a new
process without a standalone binary:

1.  Add a new entry point to remoting/host/host_main.cc
1.  Update SelectMainRoutine in remoting/host/host_main.cc
1.  Implement the the entry point in another file that is built into
    remoting_core.

## AI Development Guidance

When working within the `//remoting/host` directory, always refer to the local
`GEMINI.md` files for process-specific navigation and "landmine" warnings:

*   **Main Routing:** `//remoting/host/GEMINI.md`
*   **Windows Implementation:** `//remoting/host/win/GEMINI.md`
*   **Mojo IPC Interfaces:** `//remoting/host/mojom/GEMINI.md`

Use these files to map the `--type` flags to implementation files and to
understand the security constraints of the multi-process architecture.
