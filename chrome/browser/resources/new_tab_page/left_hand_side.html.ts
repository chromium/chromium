// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {LeftHandSideElement} from './left_hand_side.js';
import {LhsView} from './left_hand_side.js';

export function getHtml(this: LeftHandSideElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
${this.enableThreadsRailBrandmarkOverlay_ ? html`
  <!-- Defer forwarding doodle (and hide #brandmark + #folded via CSS) until
       both isDark and getDoodle() resolve so NTP does not flash regular Super G
       on Doodle days or request light-mode Doodle assets in dark mode, while
       keeping #logoButton mounted so google_g_gradient.svg pre-fetches. -->
  <ntp-lhs-brandmark id="brandmark"
      .doodle="${this.brandmarkPending_ ? null : (this.doodle ?? null)}"
      ?expanded="${this.isExpanded_}" ?is-dark="${!!this.isDark}"
      ?inert="${(this.brandmarkPending_ && this.view_ === LhsView.FOLDED) ||
          this.isNavigating_}"
      @expand-rail="${this.onExpandRail_}"
      @pointerenter="${this.onFoldedPointerenter_}"
      @pointerleave="${this.onFoldedPointerleave_}"
      @focusin="${this.onFoldedFocusin_}" @focusout="${this.onFoldedFocusout_}">
  </ntp-lhs-brandmark>
` : ''}
<cr-threads-rail id="folded"
    ?hide-logo="${this.enableThreadsRailBrandmarkOverlay_}"
    ?is-dark="${!!this.isDark}"
    ?inert="${this.view_ !== LhsView.FOLDED || this.brandmarkPending_}"
    @expand-rail="${this.onExpandRail_}" @click="${this.onFoldedClick_}"
    @pointerenter="${this.onFoldedPointerenter_}"
    @pointerleave="${this.onFoldedPointerleave_}"
    @focusin="${this.onFoldedFocusin_}" @focusout="${this.onFoldedFocusout_}">
</cr-threads-rail>
${this.isExpanded_ && !this.loadError_ ? html`
  <!-- Setting tabindex="-1" on <ntp-lhs-ghost-loader> would remove its close
       button from the tab order, so put it on a wrapper div instead. -->
  <div id="ghostLoader" role="region" aria-label="${this.lhsLabel_}"
      aria-busy="true" tabindex="-1"
      ?inert="${this.view_ !== LhsView.GHOST_LOADER}"
      style="width: ${this.expandedWidth_}px;">
    <ntp-lhs-ghost-loader
        ?hide-logo="${this.enableThreadsRailBrandmarkOverlay_}"
        .menuItemCount="${this.ghostLoaderMenuItemCount_}"
        @close-rail="${this.onCloseRail_}">
    </ntp-lhs-ghost-loader>
  </div>
` : ''}
${this.isExpanded_ && this.loadError_ ? html`
  <!-- Setting tabindex="-1" on <ntp-lhs-error-view> would remove its buttons
       from the tab order, so put it on a wrapper div instead. -->
  <div id="errorView" role="region" aria-label="${this.lhsLabel_}" tabindex="-1"
      ?inert="${this.view_ !== LhsView.ERROR}"
      style="width: ${this.expandedWidth_}px;">
    <ntp-lhs-error-view @close-rail="${this.onCloseRail_}"
        @retry-load="${this.onRetryLoad_}">
    </ntp-lhs-error-view>
  </div>
` : ''}
${this.preloadStartTime_ !== null ? html`
  <ntp-iframe id="expanded" allow="clipboard-write; unbounded-element"
      .a11yLabel="${this.lhsLabel_}" style="width: ${this.expandedWidth_}px;"
      src="${this.expandedLhsUrl_}"
      ?inert="${this.view_ !== LhsView.EXPANDED || this.isNavigating_}">
  </ntp-iframe>
` : ''}
<!--_html_template_end_-->`;
  // clang-format on
}
