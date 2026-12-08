// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './contextual_action_menu.js';
import './contextual_entrypoint_button.js';

import {I18nMixinLit} from '//resources/cr_elements/i18n_mixin_lit.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {TabInfo} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {InputState} from '//resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import type {UnguessableToken} from '//resources/mojo/mojo/public/mojom/base/unguessable_token.mojom-webui.js';

import {getLoadTimeBoolean, GlifAnimationState, TabSuggestionsState} from './common.js';
import type {ContextualActionMenuElement} from './contextual_action_menu.js';
import {getCss} from './contextual_entrypoint_and_menu.css.js';
import {getHtml} from './contextual_entrypoint_and_menu.html.js';
import type {ContextualEntrypointButtonElement} from './contextual_entrypoint_button.js';

export interface ContextualEntrypointAndMenuElement {
  $: {
    menu: ContextualActionMenuElement,
  };
}

interface EntrypointElements {
  entrypointButton?: ContextualEntrypointButtonElement|null;
  entrypoint?: HTMLElement|null;
}

const ContextualEntrypointAndMenuElementBase = I18nMixinLit(CrLitElement);

export class ContextualEntrypointAndMenuElement extends
    ContextualEntrypointAndMenuElementBase {
  static get is() {
    return 'cr-composebox-contextual-entrypoint-and-menu';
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
      fileNum: {type: Number},
      nonTabFileNum: {type: Number},
      showContextMenuDescription: {type: Boolean},
      smartTabSharingActive: {type: Boolean},
      smartTabSharingVisible: {type: Boolean},
      contextManagementInComposeboxEnabled: {type: Boolean},
      composeboxContextMenuTooltipsEnabled: {type: Boolean},
      hasImageFiles: {
        reflect: true,
        type: Boolean,
      },
      selectedTabIds: {type: Object},
      aimThreadRestoredTabs: {type: Array},
      tabSuggestions: {type: Array},
      inputState: {type: Object},
      tabSuggestionsState: {type: Number},
      glifAnimationState: {type: String},
      searchboxLayoutMode: {type: String},
      disableAutoReposition: {type: Boolean},
      isSidePanel: {type: Boolean},
      energyEffectAnimationEnabled: {type: Boolean, reflect: true},
      disableFallbackGlifAnimation: {type: Boolean},
      recentTabId: {type: Number},
      shareTabsFlyoutOpen: {type: Boolean},
      unboundedMenuEnabled: {
        reflect: true,
        type: Boolean,
        attribute: 'unbounded-menu-enabled',
      },
      // Forwarded to the entrypoint button. Reflected so that hosts can style
      // this element the same way they style a bare entrypoint button.
      applyContextButtonBackground: {type: Boolean, reflect: true},
      isOblongShape: {type: Boolean, reflect: true},
      sharedTabs: {type: Array},
      // Forwarded to the entrypoint button, for hosts that move focus
      // virtually, e.g. with the arrow keys in the omnibox popup. Reflected so
      // that hosts can style this element like a bare entrypoint button.
      hasVirtualFocus: {type: Boolean, reflect: true},
    };
  }

  accessor fileNum: number = 0;
  accessor nonTabFileNum: number = 0;
  accessor showContextMenuDescription: boolean = false;
  accessor smartTabSharingActive: boolean = false;
  accessor smartTabSharingVisible: boolean = false;
  accessor contextManagementInComposeboxEnabled: boolean = false;
  accessor composeboxContextMenuTooltipsEnabled: boolean =
      getLoadTimeBoolean('composeboxContextMenuTooltipsEnabled', false);
  accessor selectedTabIds: Map<number, UnguessableToken> = new Map();
  accessor aimThreadRestoredTabs: TabInfo[] = [];
  accessor tabSuggestions: TabInfo[] = [];
  accessor inputState: InputState|null = null;
  accessor glifAnimationState: GlifAnimationState =
      GlifAnimationState.INELIGIBLE;
  accessor sharedTabs: TabInfo[] = [];
  accessor recentTabId: number|null = null;
  accessor shareTabsFlyoutOpen: boolean = false;
  accessor unboundedMenuEnabled: boolean = false;
  accessor applyContextButtonBackground: boolean = false;
  accessor isOblongShape: boolean = false;
  accessor hasVirtualFocus: boolean = false;
  accessor tabSuggestionsState: TabSuggestionsState =
      TabSuggestionsState.NOT_STARTED;
  menuOpenDelayMs: number = 200;

  private openTimeoutId_: number|null = null;

  accessor hasImageFiles: boolean = false;
  accessor searchboxLayoutMode: string = '';
  accessor disableAutoReposition: boolean = false;
  accessor energyEffectAnimationEnabled: boolean = false;
  accessor isSidePanel: boolean = false;
  accessor disableFallbackGlifAnimation: boolean = false;

  // TODO(crbug.com/499310611): Explore avoiding/removing this local property.
  private shouldOpenMenuForMultiSelection_: boolean = false;

  openMenuForMultiSelection() {
    this.shouldOpenMenuForMultiSelection_ = true;
    this.requestUpdate();
  }

  // Lets hosts reach the "+" without depending on this element's private ids.
  async getEntrypoint(): Promise<HTMLElement|null> {
    await this.updateComplete;
    const {entrypointButton} = this.getEntrypointElements_();
    if (!entrypointButton) {
      return null;
    }
    await entrypointButton.updateComplete;
    return this.getEntrypointElements_().entrypoint ?? null;
  }

  private getEntrypointElements_(): EntrypointElements {
    const entrypointButton =
        this.shadowRoot?.querySelector<ContextualEntrypointButtonElement>(
            '#entrypointButton');
    const entrypoint =
        entrypointButton?.shadowRoot?.querySelector<HTMLElement>('#entrypoint');
    return {entrypointButton, entrypoint};
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    if (this.openTimeoutId_ !== null) {
      window.clearTimeout(this.openTimeoutId_);
      this.openTimeoutId_ = null;
    }
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    if (changedProperties.has('tabSuggestionsState')) {
      if (this.tabSuggestionsState !== TabSuggestionsState.LOADING &&
          this.openTimeoutId_ !== null) {
        window.clearTimeout(this.openTimeoutId_);
        this.openTimeoutId_ = null;
        this.$.menu.updateComplete.then(() => {
          this.showMenuAtEntrypoint_();
        });
      }
    }

    if (this.shouldOpenMenuForMultiSelection_) {
      const {entrypointButton, entrypoint} = this.getEntrypointElements_();
      // Clear the flag if the entrypoint is fully or partially rendered, or if
      // inputState is truthy (valid) but the entrypoint is not rendered
      // (ex: because `hasAllowedInputs()` returned false due to disabled
      // inputs) to prevent a delayed pop open.
      if (entrypoint || entrypointButton || this.inputState) {
        this.shouldOpenMenuForMultiSelection_ = false;
      }

      if (entrypoint) {
        this.showMenuAtEntrypoint_();
      } else if (entrypointButton) {
        // Button is in the DOM but hasn't finished rendering its own shadow
        // root.
        entrypointButton.updateComplete.then(() => {
          this.showMenuAtEntrypoint_();
        });
      }
    }
  }

  closeMenu() {
    if (this.openTimeoutId_ !== null) {
      window.clearTimeout(this.openTimeoutId_);
      this.openTimeoutId_ = null;
      this.onMenuClose_();
    }
    this.$.menu.close();
  }

  openMenu() {
    this.onContextMenuEntrypointClick_();
  }

  protected onMenuClose_() {
    const {entrypointButton} = this.getEntrypointElements_();
    if (entrypointButton) {
      entrypointButton.classList.remove('menu-open');
    }
    this.fire('context-menu-closed');
  }

  protected onContextMenuEntrypointClick_() {
    if (this.openTimeoutId_ !== null) {
      return;
    }
    if (this.tabSuggestionsState === TabSuggestionsState.NOT_STARTED) {
      this.tabSuggestionsState = TabSuggestionsState.LOADING;
      this.fire('request-tab-suggestions-load');
    }
    if (this.tabSuggestionsState === TabSuggestionsState.LOADING) {
      this.openTimeoutId_ = window.setTimeout(() => {
        this.openTimeoutId_ = null;
        this.showMenuAtEntrypoint_();
      }, this.menuOpenDelayMs);
    } else {
      this.showMenuAtEntrypoint_();
    }
  }

  protected onContextMenuEntrypointHover_() {
    this.fire('context-menu-entrypoint-hover');
  }

  private async showMenuAtEntrypoint_() {
    const {entrypointButton, entrypoint} = this.getEntrypointElements_();
    if (entrypointButton && entrypoint) {
      entrypointButton.classList.add('menu-open');
      await this.updateComplete;
      await this.$.menu.updateComplete;
      if (!this.$.menu.open) {
        this.$.menu.showAt(entrypoint);
        this.fire('context-menu-opened');
      }
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'cr-composebox-contextual-entrypoint-and-menu':
        ContextualEntrypointAndMenuElement;
  }
}

customElements.define(
    ContextualEntrypointAndMenuElement.is,
    ContextualEntrypointAndMenuElement);
