// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './icons.html.js';
import './composebox_tab_favicon.js';
import './composebox_favicon_group.js';
import './contextual_action_menu.js';
import '//resources/cr_elements/icons.html.js';
import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';

import {MojoPluralStringProxy} from '//resources/cr_components/search/mojo_plural_string_proxy.js';
import {I18nMixinLit} from '//resources/cr_elements/i18n_mixin_lit.js';
import {assert} from '//resources/js/assert.js';
import {EventTracker} from '//resources/js/event_tracker.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {TabInfo} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {InputState} from '//resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import {ToolMode} from '//resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';

import {getLoadTimeBoolean, GlifAnimationState, recordBoolean} from './common.js';
import {getCss} from './contextual_entrypoint_button.css.js';
import {getHtml} from './contextual_entrypoint_button.html.js';
import {WindowProxy} from './window_proxy.js';

const ContextualEntrypointButtonElementBase = I18nMixinLit(CrLitElement);

export class ContextualEntrypointButtonElement extends
    ContextualEntrypointButtonElementBase {
  static get is() {
    return 'cr-composebox-contextual-entrypoint-button';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      // =========================================================================
      // Public properties
      // =========================================================================
      showContextMenuDescription: {type: Boolean},
      inputState: {type: Object},
      glifAnimationState: {type: String, reflect: true},
      hasVirtualFocus: {type: Boolean, reflect: true},
      // Whether the menu this button opens is showing, exposed to assistive
      // technology through aria-expanded and reflected for styling. Null when
      // the host doesn't track it, in which case aria-expanded is omitted.
      menuOpen: {type: Boolean, reflect: true},
      applyContextButtonBackground: {type: Boolean, reflect: true},
      isOblongShape: {type: Boolean, reflect: true},
      windowWidthBelowThreshold_: {type: Boolean},
      sharedTabs: {type: Array},
      restoredTabs: {type: Array},
      energyEffectAnimationEnabled: {type: Boolean, reflect: true},
      disableFallbackGlifAnimation: {type: Boolean},
      smartTabSharingActive: {type: Boolean},
      entrypointAriaLabel_: {type: String},
      isLensSearchbox_: {
        type: Boolean,
        reflect: true,
      },
    };
  }

  accessor showContextMenuDescription: boolean = false;
  accessor inputState: InputState|null = null;
  accessor sharedTabs: TabInfo[] = [];
  accessor restoredTabs: TabInfo[] = [];
  accessor glifAnimationState: GlifAnimationState =
      GlifAnimationState.INELIGIBLE;
  accessor hasVirtualFocus: boolean = false;
  accessor menuOpen: boolean|null = null;
  accessor applyContextButtonBackground: boolean = false;
  accessor isOblongShape: boolean = false;
  accessor energyEffectAnimationEnabled: boolean = false;
  accessor disableFallbackGlifAnimation: boolean = false;
  accessor smartTabSharingActive: boolean = false;
  protected accessor windowWidthBelowThreshold_: boolean = false;
  protected accessor isLensSearchbox_: boolean =
      loadTimeData.valueExists('isLensSearchbox') &&
      loadTimeData.getBoolean('isLensSearchbox');
  private accessor entrypointAriaLabel_: string = '';

  protected readonly tabFaviconChipsToCoinsEnabled_: boolean =
      loadTimeData.getBoolean('tabFaviconChipsToCoinsEnabled');
  private readonly showContextMenuDescriptionEnabled_: boolean =
      getLoadTimeBoolean('composeboxShowContextMenuDescription', false);
  private readonly metricsSource_: string =
      loadTimeData.getString('composeboxSource');
  private readonly eventTracker_: EventTracker = new EventTracker();
  // The Smart Tab Sharing icon last reported to the host.
  private smartTabSharingIcon_: HTMLElement|null = null;

  override connectedCallback() {
    // CrLitElement renders for the first time inside super.connectedCallback(),
    // so read this before calling it.
    const reconnected = this.hasUpdated;
    super.connectedCallback();
    this.eventTracker_.add(
        WindowProxy.getInstance().matchMedia('(width <= 264px)'), 'change',
        (e: MediaQueryListEvent) => {
          this.windowWidthBelowThreshold_ = e.matches;
        });
    // Hosts were told the Smart Tab Sharing icon went away when this element
    // was disconnected, so check for it again.
    if (reconnected && this.smartTabSharingActive) {
      this.requestUpdate();
    }
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.eventTracker_.removeAll();
    // Removing this element doesn't trigger updated(), so report the icon gone
    // here.
    if (this.smartTabSharingIcon_) {
      this.smartTabSharingIcon_ = null;
      this.fire('smart-tab-sharing-icon-changed', null);
    }
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('inputState') && this.inputState) {
      const inToolMode = this.inputState.activeTool !== ToolMode.kUnspecified;

      if (this.showContextMenuDescriptionEnabled_) {
        this.showContextMenuDescription = !inToolMode;
      }
    }

    if (changedProperties.has('sharedTabs') ||
        changedProperties.has('restoredTabs') ||
        changedProperties.has('smartTabSharingActive')) {
      this.updateAriaLabel_();
    }
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    // Hosts point the Smart Tab Sharing toast at this icon. Layout changes
    // re-create the icon, so compare elements rather than watching
    // `smartTabSharingActive` alone. A detached element can still update, but
    // its icon isn't on the page.
    const icon = this.isConnected ?
        this.shadowRoot.querySelector<HTMLElement>('.sts-active-coin') :
        null;
    if (icon !== this.smartTabSharingIcon_) {
      this.smartTabSharingIcon_ = icon;
      this.fire('smart-tab-sharing-icon-changed', icon);
    }
  }

  // Return reversed lists of restored (historical) and
  // shared tabs (selected tabs).
  protected getTabs_(): TabInfo[] {
    if (this.smartTabSharingActive) {
      return [];
    }
    const reversedShared = [...this.sharedTabs].reverse();
    const reversedRestored = [...(this.restoredTabs || [])].reverse();
    return reversedShared.concat(reversedRestored);
  }

  protected getSubmittedTabIds_(): Set<number> {
    return new Set((this.restoredTabs || []).map(t => t.tabId));
  }

  private async updateAriaLabel_() {
    const baseLabel = this.i18n('addContextTitle');
    const tabCount = this.getTabs_().length;
    if (tabCount === 0) {
      this.entrypointAriaLabel_ = baseLabel;
      return;
    }

    const sharingTabsStr =
        await MojoPluralStringProxy.getInstance().getPluralString(
            'sharingTabs', tabCount);
    this.entrypointAriaLabel_ = `${baseLabel}, ${sharingTabsStr}`;
  }

  protected getAriaExpanded_(): string|undefined {
    return this.menuOpen === null ? undefined : String(this.menuOpen);
  }

  protected getEntrypointAriaLabel_(): string {
    return this.entrypointAriaLabel_ || this.i18n('addContextTitle');
  }

  getAnchorPoint(): {x: number, y: number} {
    const entrypoint =
        this.shadowRoot.querySelector<HTMLElement>('#entrypoint');
    assert(entrypoint);
    const rect = entrypoint.getBoundingClientRect();
    return {
      x: Math.round(rect.left),
      y: Math.round(rect.bottom),
    };
  }

  protected onEntrypointClick_(e: Event) {
    e.stopPropagation();

    // When a non-modal menu is already open, clicking the entrypoint toggles
    // it closed rather than opening it.
    if (!this.menuOpen) {
      const metricName =
          'ContextualSearch.ContextMenuEntry.Clicked.' + this.metricsSource_;
      recordBoolean(metricName, true);
    }
    this.fire('context-menu-entrypoint-click', this.getAnchorPoint());
  }

  protected onEntrypointPointerenter_() {
    this.fire('context-menu-entrypoint-hover');
  }

  protected onIconAnimationend_(e: AnimationEvent) {
    this.onAnimationEnd_(e, 'icon-rotate');
  }

  protected onDescriptionAnimationend_(e: AnimationEvent) {
    this.onAnimationEnd_(e, 'slide-in');
  }

  protected onAimBackgroundAnimationend_(e: AnimationEvent) {
    if (this.showContextMenuDescription) {
      return;
    }

    this.onAnimationEnd_(e, 'background-fade');
  }

  private onAnimationEnd_(e: AnimationEvent, animationName: string) {
    if (e.animationName === animationName) {
      this.glifAnimationState = GlifAnimationState.FINISHED;
    }
  }

  protected getWrapperId_(): string {
    return this.glifAnimationState !== GlifAnimationState.INELIGIBLE ?
        'glowWrapper' :
        '';
  }

  protected getWrapperCssClass_(): string {
    return this.glifAnimationState !== GlifAnimationState.INELIGIBLE ?
        'glow-container' :
        '';
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'cr-composebox-contextual-entrypoint-button':
        ContextualEntrypointButtonElement;
  }
}

customElements.define(
    ContextualEntrypointButtonElement.is, ContextualEntrypointButtonElement);
