// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';

import {recordThreadsRailAction, ThreadsRailAction} from 'chrome://resources/cr_components/composebox/threads_rail.js';
import type {CrIconButtonElement} from 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import {getUrlForCss} from 'chrome://resources/js/icon.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {I18nMixinLit, loadTimeData} from './i18n_setup.js';
import {getCss} from './lhs_brandmark.css.js';
import {getHtml} from './lhs_brandmark.html.js';
import {recordThreadsRailExpandedAction, ThreadsRailExpandedAction} from './metrics_utils.js';
import type {Doodle} from './new_tab_page.mojom-webui.js';
import {WindowProxy} from './window_proxy.js';

/**
 * @fileoverview Persistent Google brandmark overlay for <cr-left-hand-side>
 * that transitions between the folded Super G button and the expanded wordmark
 * (Google SVG or Doodle image) across the rail's expand/collapse cross-fade.
 * The wordmark markup, styles, Doodle sizing and motion timings are copied from
 * Search. Keep in sync. Mapping doc: go/ntp-lhs-brandmark.
 */

// Search: google3/java/com/google/gws/plugins/magi/jslayout/ghosttaco/
// aim_header_brandmark.html (clamps Doodle wordmark width and scales height
// proportionally; NTP also clamps height to #wordmark's slot so square/tall
// assets cannot overflow).
const MAX_DOODLE_WORDMARK_WIDTH_PX = 92;
const MAX_DOODLE_WORDMARK_HEIGHT_PX = 44;

interface DoodleWordmark {
  src: string;
  width: number;
  height: number;
}

const LhsBrandmarkElementBase = I18nMixinLit(CrLitElement);

export interface LhsBrandmarkElement {
  $: {
    logoButton: CrIconButtonElement,
    wordmark: HTMLAnchorElement,
  };
}

export class LhsBrandmarkElement extends LhsBrandmarkElementBase {
  static get is() {
    return 'ntp-lhs-brandmark';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      doodle: {type: Object},
      doodleSuperGUrl_: {type: String},
      doodleWordmark_: {type: Object},
      expanded: {
        type: Boolean,
        reflect: true,
      },
      googleBaseUrl_: {type: String},
      isDark: {
        type: Boolean,
        reflect: true,
      },
    };
  }

  accessor doodle: Doodle|null = null;
  // Mirrors Search's data-lhsx attribute on .lhs-brandmark.
  accessor expanded: boolean = false;
  // Selects the dark-mode wordmark fill and dark Doodle assets.
  accessor isDark: boolean = false;
  protected accessor doodleSuperGUrl_: string = '';
  protected accessor doodleWordmark_: DoodleWordmark|null = null;
  private accessor googleBaseUrl_: string =
      loadTimeData.valueExists('googleBaseUrl') ?
      loadTimeData.getString('googleBaseUrl') :
      '';

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (changedProperties.has('doodle') || changedProperties.has('isDark')) {
      this.doodleSuperGUrl_ = this.computeDoodleSuperG_();
      this.doodleWordmark_ = this.computeDoodleWordmark_();
    }
  }

  protected getGoogleBaseUrl_(): string {
    return this.parseHttpUrl_(this.googleBaseUrl_) ? this.googleBaseUrl_ : '';
  }

  protected getSuperGStyle_(): string {
    return this.doodleSuperGUrl_ ?
        `background-image: ${getUrlForCss(this.doodleSuperGUrl_)};` :
        '';
  }

  protected getDoodleLabel_(): string {
    return this.doodle?.description || this.i18n('aimThreadsGoogleSearchLabel');
  }

  // NTP: stopPropagation prevents folded logo clicks from bubbling up to expand
  // the rail; modified <a> clicks fall through to native new-tab/window
  // navigation.
  protected onLogoClick_(e: MouseEvent) {
    if (e.button !== 0) {
      return;
    }
    e.stopPropagation();
    const googleBaseUrl = this.getGoogleBaseUrl_();
    if (!googleBaseUrl) {
      e.preventDefault();
      return;
    }
    if (this.expanded) {
      recordThreadsRailExpandedAction(ThreadsRailExpandedAction.LOGO_CLICKED);
    } else {
      recordThreadsRailAction(ThreadsRailAction.LOGO_CLICKED);
    }
    // Let native <a> handling open modified clicks (e.g. Ctrl/Cmd+Click for a
    // new tab) without overriding them via WindowProxy.navigate().
    if (e.currentTarget instanceof HTMLAnchorElement &&
        (e.altKey || e.ctrlKey || e.metaKey || e.shiftKey)) {
      return;
    }
    e.preventDefault();
    WindowProxy.getInstance().navigate(googleBaseUrl);
  }

  private parseHttpUrl_(rawUrl: string|null): URL|null {
    if (!rawUrl) {
      return null;
    }
    try {
      const url = new URL(rawUrl);
      return url.protocol === 'https:' || url.protocol === 'http:' ? url : null;
    } catch {
      return null;
    }
  }

  private computeDoodleSuperG_(): string {
    if (!this.doodle) {
      return '';
    }
    return this.getSanitizedImageUrl_(
        this.isDark ? this.doodle.darkSuperGUrl : this.doodle.superGUrl);
  }

  private computeDoodleWordmark_(): DoodleWordmark|null {
    if (!this.doodle) {
      return null;
    }
    const candidate =
        this.isDark ? this.doodle.darkSmallDoodle : this.doodle.smallDoodle;
    if (!candidate || candidate.width <= 0 || candidate.height <= 0) {
      return null;
    }
    const src = this.getSanitizedImageUrl_(candidate.imageUrl);
    if (!src) {
      return null;
    }
    const scale = Math.min(
        1, MAX_DOODLE_WORDMARK_WIDTH_PX / candidate.width,
        MAX_DOODLE_WORDMARK_HEIGHT_PX / candidate.height);
    return {
      src,
      width: Math.max(1, Math.round(candidate.width * scale)),
      height: Math.max(1, Math.round(candidate.height * scale)),
    };
  }

  // SanitizedImageSource rejects non-HTTPS URLs (including http://).
  private getSanitizedImageUrl_(rawUrl: string|null): string {
    const url = this.parseHttpUrl_(rawUrl);
    return url?.protocol === 'https:' ?
        `chrome://image?url=${encodeURIComponent(url.href)}` :
        '';
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-lhs-brandmark': LhsBrandmarkElement;
  }
}

customElements.define(LhsBrandmarkElement.is, LhsBrandmarkElement);
