// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_RENDERER_HOST_CHROME_RENDER_WIDGET_HOST_VIEW_MAC_DELEGATE_OPTIONS_H_
#define CHROME_BROWSER_RENDERER_HOST_CHROME_RENDER_WIDGET_HOST_VIEW_MAC_DELEGATE_OPTIONS_H_

namespace content {
class WebContents;
}

// Per-WebContents configuration for `ChromeRenderWidgetHostViewMacDelegate` on
// macOS. Embedders hosting browser UI WebContents (e.g. Top Chrome WebUIs,
// overlays, and bubbles) attach these options to configure inactive-window
// mouse/tooltip event acceptance, right-click focus, and key-view eligibility
// without inspecting WebUI URLs.
//
// Options persist for the lifetime of the WebContents and should only be
// attached to fixed browser UI WebContents (not navigable tabs).
struct ChromeRenderWidgetHostViewMacDelegateOptions {
  // Allows inactive windows to accept mouse events as long as the application
  // is active, mimicking native Views UI.
  bool accept_mouse_events_in_inactive_window = false;
  // Allows non-key windows to accept tooltip events.
  bool accept_tooltip_events_in_non_key_window = false;
  // Allows right clicks to make the `RenderWidgetHostView` first responder.
  bool become_first_responder_on_right_click = false;
  // Refuses key view status on macOS (e.g. for the WebUI toolbar).
  bool refuse_becoming_key_view = false;

  friend bool operator==(const ChromeRenderWidgetHostViewMacDelegateOptions&,
                         const ChromeRenderWidgetHostViewMacDelegateOptions&) =
      default;

  // Returns a preset for browser UI surfaces (e.g. Top Chrome WebUIs,
  // overlays, and bubbles) that mimic native Views UI behavior on macOS.
  static constexpr ChromeRenderWidgetHostViewMacDelegateOptions
  BrowserUIDefaults() {
    return {
        .accept_mouse_events_in_inactive_window = true,
        .accept_tooltip_events_in_non_key_window = true,
        .become_first_responder_on_right_click = true,
    };
  }

  // Sets the delegate options for `web_contents`, overwriting any previously
  // attached options (or removing them when `options` equals default options).
  // `web_contents` must be non-null.
  static void Set(content::WebContents* web_contents,
                  ChromeRenderWidgetHostViewMacDelegateOptions options);

  // Returns the delegate options attached to `web_contents`, or default
  // options if `web_contents` is null or has no options attached.
  static ChromeRenderWidgetHostViewMacDelegateOptions Get(
      content::WebContents* web_contents);
};

#endif  // CHROME_BROWSER_RENDERER_HOST_CHROME_RENDER_WIDGET_HOST_VIEW_MAC_DELEGATE_OPTIONS_H_
