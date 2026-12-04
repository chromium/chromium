// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_PROTOCOL_CAPABILITY_NAMES_H_
#define REMOTING_PROTOCOL_CAPABILITY_NAMES_H_

namespace remoting::protocol {

// Used for negotiating client-host capabilities for touch events.
inline constexpr char kTouchEventsCapability[] = "touchEvents";

inline constexpr char kSendInitialResolution[] = "sendInitialResolution";
inline constexpr char kRateLimitResizeRequests[] = "rateLimitResizeRequests";

inline constexpr char kFileTransferCapability[] = "fileTransfer";
inline constexpr char kRtcLogTransferCapability[] = "rtcLogTransfer";

inline constexpr char kRemoteOpenUrlCapability[] = "remoteOpenUrl";
inline constexpr char kRemoteWebAuthnCapability[] = "remoteWebAuthn";

// TODO(joedow): Ideally these would be dynamically created via the
// DataChannelManager, we should consider moving them there if we begin using
// WebRTC data channels for individual features more frequently.
inline constexpr char kLockWorkstationAction[] = "lockWorkstationAction";
inline constexpr char kSendAttentionSequenceAction[] =
    "sendAttentionSequenceAction";

// Host supports ICE or SDP restart request from control message. Only used for
// WebRTC clients.
inline constexpr char kWebrtcIceSdpRestartAction[] =
    "webrtcIceSdpRestartAction";

// Host supports creating one video-stream per monitor.
inline constexpr char kMultiStreamCapability[] = "multiStream";

// Host supports display layouts controlled by the client.
inline constexpr char kClientControlledLayoutCapability[] =
    "clientControlledLayout";

// Host supports injection of events with fractional coordinates.
inline constexpr char kFractionalCoordinatesCapability[] =
    "fractionalCoordinates";

// Host supports automatic setting of UI scale when resizing.
inline constexpr char kHighDpiCapability[] = "highDpi";

// Host supports resize sufficiently well for it to be enabled by default.
inline constexpr char kDefaultResizeCapability[] = "defaultResize";

// Host supports remoting of microphone audio.
inline constexpr char kMicrophoneRemotingCapability[] = "microphoneRemoting";

// Host supports remoting of terminal control.
inline constexpr char kTerminalModeCapability[] = "terminalMode_beta";

// Host supports enabling and disabling coding agent integration.
inline constexpr char kAgentIntegrationCapability[] = "agentIntegration";

// Host supports security key forwarding via a WebRTC data channel.
inline constexpr char kSecurityKeyV2Capability[] = "securityKeyV2";

// Host OS/environment supports excluding host-owned windows from the desktop
// capture stream, allowing it to show the privacy overlay when requested via
// the `Enable-Privacy-Overlay-Alpha` session option. This indicates static host
// support rather than current session state or policy (for example, it is still
// advertised on login screens or when curtain mode is enabled). The client /
// website may still choose not to use the privacy overlay when advertised (for
// instance, when the remote user wants the local user to see the screen for a
// demo or paired work).
inline constexpr char kPrivacyOverlayCapability[] = "privacyOverlay_alpha";

}  // namespace remoting::protocol

#endif  // REMOTING_PROTOCOL_CAPABILITY_NAMES_H_
