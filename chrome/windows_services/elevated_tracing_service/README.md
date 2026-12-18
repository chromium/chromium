# Elevated Tracing Service

[TOC]

## About

The elevated tracing service is a Windows service that consumes system-wide ETW
events and produces corresponding perfetto trace events.

## Installation

The tracing service is not registered for use by default. It is supported only
on per-machine (system-level) installs of Chrome. The service can be installed
manually by running one of the following commands (depending on which channel of
Chrome is installed) from an elevated cmd prompt:

- `"%ProgramFiles%\Google\Chrome Dev\Application\W.X.Y.Z\Installer\setup.exe" --chrome-dev --system-level --enable-system-tracing`
- `"%ProgramFiles%\Google\Chrome Beta\Application\W.X.Y.Z\Installer\setup.exe" --chrome-beta --system-level --enable-system-tracing`
- `"%ProgramFiles%\Google\Chrome\Application\W.X.Y.Z\Installer\setup.exe" --system-level --enable-system-tracing`

In each case, replace `W.X.Y.Z` with the true version installed. Installation
persists across Chrome browser updates, so this command need only be run once on
a given computer. The service can be uninstalled by running the same command,
but with `--disable-system-tracing` in place of `--enable-system-tracing`.

When the service is registered and the `WindowsSystemTracing` feature is enabled
(e.g., via `--enable-features=WindowsSystemTracing` on the command line), Chrome
will start the elevated tracing service alongside the browser's tracing service
utility process (e.g., the first time a trace is recorded via
https://ui.perfetto.dev). The service will remain running until either the
browser process or the browser's tracing service utility process terminates.

### For developers

Developers can enable the tracing service for a local build by running the
following command from an elevated cmd prompt: `out\Default\setup.exe
--developer --enable-system-tracing`. As above, use `--developer
--disable-system-tracing` to uninstall the service.

*** note
**Caution:** This will likely break tracing for a normal installation of the
same browser (e.g., stable Google Chrome if running a branded build), and may be
overwritten by an update of the same browser.
***

## Process lifecycle

The service process is started automatically when Chrome creates an instance of
the `SystemTracingSession` COM class. The class factory creates at most one
instance over the lifetime of a service process (refusing additional activations
with `kErrorSessionInProgress`, even before `AcceptInvitation()` is called), and
at most one session may be activated on it; once shutdown begins, further class
activations and invitations return `CO_E_SERVER_STOPPING`. The service
terminates when no session is activated within 30 seconds of class registration,
the active session is destroyed (on account of its client releasing all
references), the last COM reference to the process is released, the client
process terminates, or the service receives `SERVICE_CONTROL_STOP`. Chrome is
expected to hold a reference to the session instance for as long as ETW trace
events are desired.

## Session activation

A session becomes active via a multi-step negotiation.

1. Chrome creates an instance of `SystemTracingSession`.
2. Chrome creates a mojo channel to establish a connection with the service and
   passes its platform handle to the session's `AcceptInvitation()` method.
3. The service begins monitoring the client (Chrome) for termination, duplicates
   the channel handle into its process to accept the invitation from it, and
   returns its PID to the client.
4. Chrome sends a mojo invitation with an initial message pipe (named `0`) over
   the channel to the service.
5. The service takes its end of the message pipe from the invitation and binds
   an `elevated_tracing_service::mojom::ElevatedTracingService` receiver scoped
   to the lifetime of the `SystemTracingSession` COM object.
6. Chrome binds its end of the initial message pipe to a
   `mojo::Remote<elevated_tracing_service::mojom::ElevatedTracingService>`
   owned by `WindowsSystemTracingClient`, and calls `BindTracedProcess()` to
   establish a `tracing::mojom::TracedProcess` pipe that it hands to the
   tracing service running in a utility process.
