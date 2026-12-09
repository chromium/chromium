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
        <use href="modules/widget_platform/icons/browse_art.svg#EXPORT_art">
        </use>
      </svg>
      <div id="copy">
        ${this.showHeading ? html`
          <div id="heading">${this.i18n('browseWidgetsTitle')}</div>
        ` : ''}
        <div id="description">${this.i18n('browseWidgetsDescription')}</div>
        <span id="browseButton">
          <svg id="browseIcon" viewBox="0 0 24 24" aria-hidden="true">
            <use href="modules/widget_platform/icons/browse.svg#EXPORT_browse">
            </use>
          </svg>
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
