// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// The dialog's size in DIPs. Keep in sync with GetWebViewMinSize() and
// GetWebViewMaxSize() in chrome/browser/skills/skills_ui_tab_controller.cc.
const DIALOG_WIDTH = 512;
const DIALOG_MIN_HEIGHT = 200;
const DIALOG_MAX_HEIGHT = 710;

/**
 * Sets the autosize limits of the dialog's <webview> so that the guest is as
 * wide as the dialog, and no taller than it, at any zoom level.
 *
 * The limits are in this page's CSS pixels, and Chrome multiplies them by the
 * page zoom to size the guest in DIPs. The dialog is a fixed DIALOG_WIDTH DIPs
 * wide, so this page's width, `viewportWidth`, is DIALOG_WIDTH / zoom CSS
 * pixels, which can be fractional. Fixed limits of DIALOG_WIDTH would make the
 * guest wider than the dialog at any zoom above 100%, and the dialog would cut
 * it off.
 */
export function setAutosizeLimits(webview: HTMLElement, viewportWidth: number) {
  // Without a viewport width, fall back to the limits for 100% zoom.
  const width = viewportWidth > 0 ? viewportWidth : DIALOG_WIDTH;
  const scale = width / DIALOG_WIDTH;
  // The limits are whole CSS pixels. Round them down so that the guest never
  // grows past the dialog.
  const limits: Array<[string, number]> = [
    ['minwidth', Math.floor(width)],
    ['maxwidth', Math.floor(width)],
    ['minheight', Math.floor(DIALOG_MIN_HEIGHT * scale)],
    ['maxheight', Math.floor(DIALOG_MAX_HEIGHT * scale)],
  ];
  for (const [name, value] of limits) {
    // Setting a limit makes the guest apply its size again, even when the value
    // doesn't change, so only set the limits that change.
    if (webview.getAttribute(name) !== String(value)) {
      webview.setAttribute(name, String(value));
    }
  }
}
