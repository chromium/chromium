// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TABS_PUBLIC_TAB_ALERT_H_
#define COMPONENTS_TABS_PUBLIC_TAB_ALERT_H_

namespace tabs {
// Alert states for a tab. Any number of these (or none) may apply at once.
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.components.tabs
// LINT.IfChange(TabAlert)
enum class TabAlert {
  kNone = -1,
  kMinValue = kNone,
  kMediaRecording = 0,   // Audio/Video [both] being recorded, consumed by tab.
  kTabCapturing,         // Tab contents being captured.
  kAudioPlaying,         // Audible audio is playing from the tab.
  kAudioMuting,          // Tab audio is being muted.
  kBluetoothConnected,   // Tab is connected to a BT Device.
  kBluetoothScanActive,  // Tab is actively scanning for BT devices.
  kUsbConnected,         // Tab is connected to a USB device.
  kHidConnected,         // Tab is connected to a HID device.
  kSerialConnected,      // Tab is connected to a serial device.
  kPipPlaying,           // Tab contains a video in Picture-in-Picture mode.
  kDesktopCapturing,     // Desktop contents being recorded, consumed by tab.
  kVrPresentingInHeadset,  // VR content is being presented in a headset.
  kAudioRecording,         // Audio [only] being recorded, consumed by tab.
  kVideoRecording,         // Video [only] being recorded, consumed by tab.
  kGlicAccessing,          // Glic is accessing the tab's contents.
  kGlicSharing,            // The tab's contents are shared with glic.
  kAiModeSharing,          // The tab's contents are shared with AI Mode.
  kActorAccessing,         // Actor is accessing the tab's contents.
  kActorWaitingOnUser,     // Actor is waiting on user to respond.
  kAgentWorking,           // Agent is reading/working on the tab.
  kAgentNeedsAttention,    // Agent needs human input or is paused by user.
  kAgentDone,              // Agent finished working on the tab.
  kMaxValue = kAgentDone,
};
// Any changes to the TabAlert enum needs to be updated in kTabAlertPriority
// in tab_alert_controller.cc as well.
// LINT.ThenChange(/chrome/browser/ui/tabs/alert/tab_alert_controller.cc,/chrome/android/features/tab_ui/java/src/org/chromium/chrome/browser/tasks/tab_management/TabAlertUtils.java:TabAlert)
}  // namespace tabs

#endif  // COMPONENTS_TABS_PUBLIC_TAB_ALERT_H_
