// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {BrowseWidgetsElement} from './browse_widgets.js';

export function getHtml(this: BrowseWidgetsElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
<div id="wrapper">
  <div id="container" role="button" tabindex="0"
      aria-label="${this.i18n('browseWidgetsButtonLabel')}"
      @click="${this.onContainerClick_}" @keydown="${this.onContainerKeydown_}">
    <div id="inner">
      <svg id="art" viewBox="0 0 230 150" aria-hidden="true">
        <circle cx="16" cy="44" r="5" fill="#4285f4"></circle>
        <circle cx="214" cy="118" r="5" fill="#fbbc04"></circle>
        <g transform="rotate(-8 60 86)">
          <rect x="22" y="44" width="84" height="88" rx="12"
              fill="var(--color-sys-surface)"
              stroke="var(--color-sys-neutral-outline)" stroke-width="1.5">
          </rect>
          <rect x="36" y="62" width="40" height="7" rx="3.5"
              fill="var(--color-sys-base-container)">
          </rect>
          <rect x="36" y="80" width="11" height="11" rx="3"
              fill="var(--color-sys-primary)">
          </rect>
          <rect x="36" y="97" width="11" height="11" rx="3"
              fill="var(--color-sys-primary)">
          </rect>
          <rect x="36" y="114" width="11" height="11" rx="3" fill="none"
              stroke="var(--color-sys-outline)" stroke-width="1.5">
          </rect>
          <rect x="53" y="83" width="38" height="6" rx="3"
              fill="var(--color-sys-base-container)">
          </rect>
          <rect x="53" y="100" width="38" height="6" rx="3"
              fill="var(--color-sys-base-container)">
          </rect>
        </g>
        <g transform="rotate(8 170 86)">
          <rect x="128" y="44" width="84" height="88" rx="12"
              fill="var(--color-sys-surface)"
              stroke="var(--color-sys-neutral-outline)" stroke-width="1.5">
          </rect>
          <circle cx="178" cy="96" r="18" fill="none"
              stroke="var(--color-sys-base-container)" stroke-width="7">
          </circle>
          <circle cx="178" cy="96" r="18" fill="none"
              stroke="var(--color-sys-primary)" stroke-width="7"
              stroke-dasharray="80 200" transform="rotate(-90 178 96)">
          </circle>
        </g>
        <rect x="70" y="24" width="92" height="110" rx="12"
            fill="var(--color-sys-surface)"
            stroke="var(--color-sys-neutral-outline)" stroke-width="1.5">
        </rect>
        <rect x="84" y="40" width="34" height="7" rx="3.5"
            fill="var(--color-sys-on-surface-subtle)">
        </rect>
        <rect x="128" y="40" width="20" height="7" rx="3.5"
            fill="var(--color-sys-tonal-container)">
        </rect>
        <circle cx="90" cy="68" r="6" fill="var(--color-sys-primary)"></circle>
        <rect x="102" y="65" width="44" height="6" rx="3"
            fill="var(--color-sys-base-container)">
        </rect>
        <circle cx="90" cy="90" r="6" fill="#fbbc04"></circle>
        <rect x="102" y="87" width="38" height="6" rx="3"
            fill="var(--color-sys-base-container)">
        </rect>
        <circle cx="90" cy="112" r="6" fill="var(--color-sys-neutral-outline)">
        </circle>
        <rect x="102" y="109" width="32" height="6" rx="3"
            fill="var(--color-sys-base-container)">
        </rect>
        <circle cx="160" cy="24" r="15" fill="var(--color-sys-primary)">
        </circle>
        <path d="M160 17.5v13M153.5 24h13" stroke="var(--color-sys-on-primary)"
            stroke-width="2" stroke-linecap="round">
        </path>
      </svg>
      <div id="copy">
        ${this.showHeading ? html`
          <div id="heading">${this.i18n('browseWidgetsTitle')}</div>
        ` : ''}
        <div id="description">${this.i18n('browseWidgetsDescription')}</div>
        <span id="browseButton">
          <cr-icon id="browseIcon" icon="ntp-browse-widgets:browse"
              aria-hidden="true">
          </cr-icon>
          ${this.i18n('browseWidgetsButtonLabel')}
        </span>
      </div>
    </div>
  </div>
  <cr-icon-button id="closeButton" class="icon-clear no-overlap"
      aria-label="${this.i18n('browseWidgetsDismissAriaLabel')}"
      title="${this.i18n('browseWidgetsDismissAriaLabel')}"
      @click="${this.onCloseClick_}">
  </cr-icon-button>
</div>
<!--_html_template_end_-->`;
  // clang-format on
}
