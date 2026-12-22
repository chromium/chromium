// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {LhsBrandmarkElement} from './lhs_brandmark.js';
import {getHtml as getGoogleWordmarkHtml} from './lhs_google_wordmark.html.js';

export function getHtml(this: LhsBrandmarkElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
<div id="container">
  ${this.hoverItem_ ? html`
    <!-- Search: lhs_panel.sfc.tsx OpenSidebarButton (centered behind
         #logoButton, revealed on hover/focus while collapsed). -->
    <button id="hoverButton" type="button" ?inert="${this.expanded}"
        title="${this.hoverItem_.name || nothing}"
        @click="${this.onHoverItemClick_}"
        @pointerenter="${this.onHoverPointerenter_}"
        @pointerleave="${this.onHoverPointerleave_}"
        @focusin="${this.onHoverFocusin_}"
        @focusout="${this.onHoverFocusout_}">
      <span id="hoverIcon" aria-hidden="true"
          style="${this.getHoverIconStyle_() || nothing}">
      </span>
    </button>
  ` : nothing}
  <!-- Search: aim_header_brandmark.html .lhs-brandmark-superg /
       #DesktopSuperGLogo (tooltip matches #GoogleSearchTooltip and
       #DoodleAriaLabel).
       NTP: uses cr-icon-button to match the folded rail's #logoButton
       (see cr_components/composebox/threads_rail.html.ts). -->
  <cr-icon-button id="logoButton"
      ?data-is-doodle="${Boolean(this.doodleSuperGUrl_)}"
      style="${this.getSuperGStyle_() || nothing}" suppress-rtl-flip
      ?inert="${this.expanded || this.hasHoverToggle_}"
      title="${this.doodleSuperGUrl_ ?
          this.getDoodleLabel_() :
          this.i18n('aimThreadsGoogleSearchLabel')}"
      @click="${this.onLogoClick_}">
  </cr-icon-button>
  <!-- Search: aim_header_brandmark.html .lhs-brandmark-wordmark -->
  <a id="wordmark" ?data-is-doodle="${Boolean(this.doodleWordmark_)}"
      href="${this.getGoogleBaseUrl_() || nothing}"
      aria-label="${this.doodleWordmark_ ?
          this.getDoodleLabel_() :
          this.i18n('aimThreadsGoogleSearchLabel')}"
      ?inert="${!this.expanded}" @click="${this.onLogoClick_}">
    ${this.doodleWordmark_ ? html`
      <img id="doodleWordmark" aria-hidden="true" alt=""
          src="${this.doodleWordmark_.src}"
          width="${this.doodleWordmark_.width}"
          height="${this.doodleWordmark_.height}">
    ` : html`
      ${getGoogleWordmarkHtml.bind(this)()}
    `}
  </a>
</div>
<!--_html_template_end_-->`;
  // clang-format on
}
