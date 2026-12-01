// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {getFaviconForPageURL, getUrlForCss} from '//resources/js/icon.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {getCss} from './organizer_favicon.css.js';
import {getHtml} from './organizer_favicon.html.js';

const NTP_HOSTS = new Set<string>([
  'new-tab-page',
  'newtab',
  // Used for the split view NTP.
  'tab-search.top-chrome',
]);

export function isNtpUrl(url: string): boolean {
  if (!url) {
    return false;
  }
  try {
    const parsed = new URL(url);
    return parsed.protocol === 'chrome:' && NTP_HOSTS.has(parsed.hostname);
  } catch {
    return false;
  }
}

export interface OrganizerFaviconElement {
  $: {
    favicons: HTMLElement,
    firstFavicon: HTMLElement,
  };
}

export class OrganizerFaviconElement extends CrLitElement {
  static get is() {
    return 'organizer-favicon';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      url: {type: String},
      secondaryUrl: {type: String},
      stackVertically: {
        type: Boolean,
        reflect: true,
      },
    };
  }

  // Page URL to look up the favicon for, or a data:image/ URL of the favicon
  // image to render directly. Data image URLs are the only supported form of
  // favicon image.
  accessor url: string = '';
  // Same as `url`, for the second favicon.
  accessor secondaryUrl: string = '';
  accessor stackVertically: boolean = false;

  protected isNtpUrl_(url: string): boolean {
    return isNtpUrl(url);
  }

  protected getFaviconStyle_(url: string): string {
    if (!url) {
      return '';
    }
    if (url.startsWith('data:image/')) {
      return `background-image: ${getUrlForCss(url)};`;
    }
    const favicon = getFaviconForPageURL(url, false);
    const property = isNtpUrl(url) ? 'mask-image' : 'background-image';
    return `${property}: ${favicon};`;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'organizer-favicon': OrganizerFaviconElement;
  }
}

customElements.define(OrganizerFaviconElement.is, OrganizerFaviconElement);
