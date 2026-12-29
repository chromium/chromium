// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * JavaScript hooks into the native WebUI handler.
 */
export const WebUI = {
  getLogMessages(): void {
    chrome.send('getLogMessages');
  },

  clearLogs(): void {
    chrome.send('clearLogBuffer');
  },

  forceDeviceSync(): void {
    chrome.send('forceDeviceSync');
  },

  forceEnrollment(): void {
    chrome.send('forceEnrollment');
  },

  generateChallenge(): void {
    chrome.send('generateChallenge');
  },

  getAssertion(): void {
    chrome.send('getAssertion');
  },

  getLocalState(): void {
    chrome.send('getLocalState');
  },

  onWebContentsInitialized(): void {
    chrome.send('onWebContentsInitialized');
  },
};
