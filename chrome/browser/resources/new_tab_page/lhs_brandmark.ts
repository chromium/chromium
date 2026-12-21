// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';

import type {LhsRailConfig, LhsRailItem} from 'chrome://resources/cr_components/composebox/threads_rail.js';
import {dispatchLhsRailItemClick, getLhsRailItemIconStyle, LhsItemPlacement, recordThreadsRailAction, ThreadsRailAction} from 'chrome://resources/cr_components/composebox/threads_rail.js';
import type {CrIconButtonElement} from 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import {assert} from 'chrome://resources/js/assert.js';
import {EventTracker} from 'chrome://resources/js/event_tracker.js';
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
 * that transitions between the folded Super G button (with optional hover
 * expand affordance) and the expanded wordmark (Google SVG or Doodle image)
 * across the rail's expand/collapse cross-fade. The wordmark markup, styles,
 * Doodle sizing and motion timings are copied from Search. Keep in sync.
 * Mapping doc: go/ntp-lhs-brandmark.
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

// The element currently shown by <ntp-lhs-brandmark>. All three elements stay
// mounted so CSS can cross-fade/scale between them (see lhs_brandmark.css).
enum BrandmarkView {
  // Folded Super G button (standard or Doodle).
  SUPER_G = 'superG',
  // Folded hover/focus expand button revealed in place of Super G.
  HOVER_BUTTON = 'hoverButton',
  // Expanded wordmark (Google SVG or Doodle wordmark).
  WORDMARK = 'wordmark',
}

function readHoverItem(): LhsRailItem|undefined {
  if (!loadTimeData.valueExists('lhsRailConfig')) {
    return undefined;
  }
  const config: LhsRailConfig|null|undefined =
      loadTimeData.getValue('lhsRailConfig');
  return (config?.items ?? [])
      .find(item => item.placement === LhsItemPlacement.BRANDMARK_HOVER);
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
      expanded: {type: Boolean},
      hasHoverToggle_: {
        type: Boolean,
        reflect: true,
      },
      isDark: {
        type: Boolean,
        reflect: true,
      },
      view_: {
        type: String,
        reflect: true,
      },
    };
  }

  accessor doodle: Doodle|null = null;
  accessor expanded: boolean = false;
  // Selects the dark-mode wordmark fill and dark Doodle assets.
  accessor isDark: boolean = false;
  protected accessor doodleSuperGUrl_: string = '';
  protected accessor doodleWordmark_: DoodleWordmark|null = null;
  protected readonly hoverItem_: LhsRailItem|undefined = readHoverItem();
  // When true, pointer and keyboard interactions pass through the folded Super
  // G (standard or Doodle) to #hoverButton behind it (mirrors
  // AimLhs__enable_lhs_collapsed_super_g_hover).
  protected accessor hasHoverToggle_: boolean = this.hoverItem_ !== undefined;
  protected accessor view_: BrandmarkView = BrandmarkView.SUPER_G;
  private readonly googleBaseUrl_: string =
      loadTimeData.valueExists('googleBaseUrl') ?
      loadTimeData.getString('googleBaseUrl') :
      '';
  private eventTracker_: EventTracker = new EventTracker();
  private isFocused_: boolean = false;
  private isHovered_: boolean = false;

  override connectedCallback() {
    super.connectedCallback();
    if (this.hasHoverToggle_) {
      this.eventTracker_.add(window, 'blur', this.resetHover_);
      this.eventTracker_.add(
          document, 'visibilitychange', this.onVisibilityChange_);
    }
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.eventTracker_.removeAll();
    this.resetHover_();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (changedProperties.has('doodle') || changedProperties.has('isDark')) {
      this.doodleSuperGUrl_ = this.computeDoodleSuperG_();
      this.doodleWordmark_ = this.computeDoodleWordmark_();
    }
    if (changedProperties.has('expanded')) {
      if (this.expanded) {
        this.isFocused_ = false;
        this.isHovered_ = false;
      }
      this.updateView_();
    }
  }

  // Focuses #hoverButton if present and returns true. Passes `focusVisible` to
  // Element.focus() so keyboard-triggered closes reveal #hoverButton with its
  // focus ring while pointer-triggered closes keep Super G shown without
  // revealing #hoverButton.
  focusHoverItem(focusVisible: boolean = false): boolean {
    if (!this.hoverItem_) {
      return false;
    }
    // Flush synchronously so #hoverButton is no longer inert before focusing.
    if (this.isUpdatePending) {
      this.performUpdate();
    }
    const button =
        this.shadowRoot.querySelector<HTMLButtonElement>('#hoverButton');
    if (!button) {
      return false;
    }
    // Element.focus() early-returns when already focused, skipping the new
    // focusVisible option; blur first if the visibility state needs to flip.
    if (this.shadowRoot.activeElement === button &&
        button.matches(':focus-visible') !== focusVisible) {
      button.blur();
    }
    button.focus({preventScroll: true, focusVisible});
    this.isFocused_ = this.shadowRoot.activeElement === button &&
        button.matches(':focus-visible');
    this.updateView_();
    return true;
  }

  protected getGoogleBaseUrl_(): string {
    return this.parseHttpUrl_(this.googleBaseUrl_) ? this.googleBaseUrl_ : '';
  }

  protected getSuperGStyle_(): string {
    return this.doodleSuperGUrl_ ?
        `background-image: ${getUrlForCss(this.doodleSuperGUrl_)};` :
        '';
  }

  // BRANDMARK_HOVER items are monochrome (e.g. the "Open sidebar" icon) and
  // render via #hoverIcon's --cr-icon-image mask in lhs_brandmark.css.
  protected getHoverIconStyle_(): string {
    assert(this.hoverItem_);
    return getLhsRailItemIconStyle(this.hoverItem_, this.isDark);
  }

  protected getDoodleLabel_(): string {
    return this.doodle?.description || this.i18n('aimThreadsGoogleSearchLabel');
  }

  protected onHoverItemClick_(e: MouseEvent): void {
    assert(this.hoverItem_);
    e.stopPropagation();
    dispatchLhsRailItemClick(
        this, this.hoverItem_, e,
        url => WindowProxy.getInstance().navigate(url));
  }

  // Ignore expanded state, touch pointers, and non-hover viewports so Super G
  // is never hidden when hover is inapplicable.
  protected onHoverPointerenter_(e: PointerEvent): void {
    if (this.expanded || e.pointerType === 'touch' ||
        !WindowProxy.getInstance().matchMedia('(hover: hover)').matches) {
      return;
    }
    this.isHovered_ = true;
    this.updateView_();
  }

  protected onHoverPointerleave_(): void {
    this.isHovered_ = false;
    this.updateView_();
  }

  protected onHoverFocusin_(e: FocusEvent): void {
    this.isFocused_ =
        (e.currentTarget as HTMLElement).matches(':focus-visible');
    this.updateView_();
  }

  protected onHoverFocusout_(): void {
    this.isFocused_ = false;
    this.updateView_();
  }

  private resetHover_ = () => {
    this.isFocused_ = false;
    this.isHovered_ = false;
    this.updateView_();
  };

  private onVisibilityChange_ = () => {
    if (document.hidden) {
      // Only clear hover; `focusin` does not re-fire on visibility restore
      // without a window blur/focus cycle, so keep `isFocused_` intact.
      this.isHovered_ = false;
      this.updateView_();
    }
  };

  private updateView_(): void {
    if (this.expanded) {
      this.view_ = BrandmarkView.WORDMARK;
    } else {
      this.view_ = this.isHovered_ || this.isFocused_ ?
          BrandmarkView.HOVER_BUTTON :
          BrandmarkView.SUPER_G;
    }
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

  // Browser-cached PNG data URLs are already sanitized via ImageDecoder and
  // pass through directly; HTTPS URLs route through chrome://image
  // (SanitizedImageSource rejects non-HTTPS URLs).
  private getSanitizedImageUrl_(rawUrl: string|null): string {
    if (rawUrl?.startsWith('data:image/png;base64,')) {
      return rawUrl;
    }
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
