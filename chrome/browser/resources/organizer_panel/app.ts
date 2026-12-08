// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import '//resources/cr_elements/cr_toolbar/cr_toolbar_search_field.js';
import './organizer_list.js';
import '/strings.m.js';

import {ColorChangeUpdater} from '//resources/cr_components/color_change_listener/colors_css_updater.js';
import type {CrToolbarSearchFieldElement} from '//resources/cr_elements/cr_toolbar/cr_toolbar_search_field.js';
import {assert} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';
import {ForeignTabsDelegate} from './delegates/foreign_tabs_delegate.js';
import {OpenTabsDelegate} from './delegates/open_tabs_delegate.js';
import {RecentTabsDelegate} from './delegates/recent_tabs_delegate.js';
import {TabGroupsDelegate} from './delegates/tab_groups_delegate.js';
import {KeyArrowNavigationService} from './keyboard_arrow_navigation_service.js';
import type {OrganizerListElement} from './organizer_list.js';
import type {OrganizerListSectionDelegate} from './organizer_list_section_delegate.js';
import type {BrowserProxy} from './organizer_panel.mojom-webui.js';
import {browserProxyFactory} from './organizer_panel.mojom-webui.js';

export interface OrganizerPanelAppElement {
  $: {
    dragRegion: HTMLElement,
    list: OrganizerListElement,
    searchField: CrToolbarSearchFieldElement,
    shortcut: HTMLElement,
  };
}

export class OrganizerPanelAppElement extends CrLitElement {
  static get is() {
    return 'organizer-panel-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      shortcut_: {type: String},
      sectionDelegates_: {type: Array},
      searchQuery_: {type: String},
      showEscHint_: {type: Boolean},
      inTrayView: {
        type: Boolean,
        reflect: true,
      },
    };
  }

  accessor inTrayView: boolean = true;
  protected accessor shortcut_: string = loadTimeData.getString('shortcutText');
  protected accessor searchQuery_: string = '';
  protected accessor sectionDelegates_:
      Array<OrganizerListSectionDelegate<unknown>> =
          this.getSectionDelegates_();

  // VoiceOver ignores aria-description on the dialog host when focus jumps to
  // the search input, so attach the Escape hint to the input until it blurs and
  // reset it when the panel hides.
  protected accessor showEscHint_: boolean = true;

  private browserProxy_: BrowserProxy = browserProxyFactory.getInstance();
  private inTrayViewChangedListenerId_: number|null = null;
  private hasRecordedSearch_: boolean = false;
  private hasBeenHidden_: boolean = false;
  // Generation identifier used to associate showUI() callbacks with the current
  // show/hide cycle.
  private loadGeneration_: number = 0;
  private keyArrowNavigationService_: KeyArrowNavigationService =
      new KeyArrowNavigationService(this, () => this.getNavigableElements_());
  private onKeydown_: (e: KeyboardEvent) => void = (e: KeyboardEvent) => {
    if (e.key === 'Tab') {
      const path = e.composedPath();
      const closeButton = this.getCloseButton_();
      if (closeButton && path.includes(closeButton)) {
        if (!e.shiftKey) {
          this.$.searchField.getSearchInput().focus();
        } else {
          if (!this.$.list.focusLastSection(true)) {
            this.$.searchField.getSearchInput().focus();
          }
        }
        e.preventDefault();
        e.stopPropagation();
      } else if (
          !e.shiftKey && path.includes(this.$.searchField) &&
          this.$.list.focusFirstSection()) {
        e.preventDefault();
        e.stopPropagation();
      }
    }
  };
  private onWindowFocused_: () => void = () => {
    // Autofocus only works when the window is initially shown; for subsequent
    // focus events, focus the search field unless an element inside the panel
    // already received focus (e.g. reverse tab traversal from native Views).
    if (!this.shadowRoot.activeElement) {
      this.$.searchField.getSearchInput().focus();
    }
  };
  private onContextMenu_: (e: MouseEvent) => void = (e: MouseEvent) => {
    e.preventDefault();
  };
  private onVisibilityChange_: () => void = () => {
    if (document.visibilityState === 'hidden') {
      this.hasBeenHidden_ = true;
      this.loadGeneration_++;
      this.$.searchField.setValue('');
      this.searchQuery_ = '';
      this.hasRecordedSearch_ = false;
      this.showEscHint_ = true;
      this.$.list.scrollTop = 0;
      if (this.shadowRoot.activeElement instanceof HTMLElement) {
        this.shadowRoot.activeElement.blur();
      }
    } else if (document.visibilityState === 'visible' && this.hasBeenHidden_) {
      this.hasBeenHidden_ = false;
      this.notifyShowUiWhenReady_(() => this.$.list.reloadSections());
    }
  };

  override connectedCallback() {
    super.connectedCallback();
    ColorChangeUpdater.forDocument().start();
    this.keyArrowNavigationService_.startListening();
    this.addEventListener('keydown', this.onKeydown_);
    window.addEventListener('focus', this.onWindowFocused_);
    window.addEventListener('contextmenu', this.onContextMenu_);
    document.addEventListener('visibilitychange', this.onVisibilityChange_);
    this.inTrayViewChangedListenerId_ =
        this.browserProxy_.callbackRouter.onIsInTrayViewChanged.addListener(
            (inTrayView: boolean) => {
              this.inTrayView = inTrayView;
            });
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.keyArrowNavigationService_.stopListening();
    this.removeEventListener('keydown', this.onKeydown_);
    window.removeEventListener('focus', this.onWindowFocused_);
    window.removeEventListener('contextmenu', this.onContextMenu_);
    document.removeEventListener('visibilitychange', this.onVisibilityChange_);
    assert(this.inTrayViewChangedListenerId_ !== null);
    this.browserProxy_.callbackRouter.removeListener(
        this.inTrayViewChangedListenerId_);
    this.inTrayViewChangedListenerId_ = null;
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.notifyShowUiWhenReady_(() => this.$.list.waitForSectionsLoaded());
  }

  private getNavigableElements_(): HTMLElement[] {
    const listElements = this.$.list.getNavigableElements();
    if (listElements.length === 0) {
      return [];
    }
    return [this.$.searchField.getSearchInput(), ...listElements];
  }

  private getCloseButton_(): HTMLElement|null {
    return this.shadowRoot.querySelector<HTMLElement>('#closeButton');
  }

  private async notifyShowUiWhenReady_(waitForLoad: () => Promise<void>) {
    const generation = ++this.loadGeneration_;
    try {
      await waitForLoad();
    } finally {
      if (generation === this.loadGeneration_ && this.isConnected) {
        this.browserProxy_.handler.showUI();
      }
    }
  }

  protected onCloseButtonClick_() {
    this.browserProxy_.handler.closePanel();
  }

  protected onFocusAfterList_(e: CustomEvent<{sourceEvent?: KeyboardEvent}>) {
    const closeButton = this.getCloseButton_();
    if (closeButton) {
      closeButton.focus();
      e.detail?.sourceEvent?.preventDefault();
      e.detail?.sourceEvent?.stopPropagation();
    }
  }

  protected onFocusBeforeList_(e: CustomEvent<{sourceEvent?: KeyboardEvent}>) {
    this.$.searchField.getSearchInput().focus();
    e.detail?.sourceEvent?.preventDefault();
    e.detail?.sourceEvent?.stopPropagation();
  }

  private getSectionDelegates_(): Array<OrganizerListSectionDelegate<unknown>> {
    const delegates: Array<OrganizerListSectionDelegate<unknown>> = [
      new OpenTabsDelegate(),
      ...(!loadTimeData.getBoolean('isIncognitoMode') ?
              [new RecentTabsDelegate()] :
              []),
      new TabGroupsDelegate(),
    ];
    if (loadTimeData.getBoolean('foreignTabsEnabled')) {
      delegates.push(new ForeignTabsDelegate());
    }
    return delegates;
  }

  protected onSearchChanged_(e: CustomEvent<string>) {
    if (!this.hasRecordedSearch_ && e.detail.length > 0) {
      chrome.metricsPrivate.recordUserAction('OrganizerPanel.StartSearch');
      this.hasRecordedSearch_ = true;
    }
    this.searchQuery_ = e.detail;
  }

  protected onSearchFieldClick_() {
    this.$.searchField.getSearchInput().focus();
  }

  protected onSearchFieldFocusout_() {
    if (document.visibilityState !== 'hidden') {
      this.showEscHint_ = false;
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'organizer-panel-app': OrganizerPanelAppElement;
  }
}

customElements.define(OrganizerPanelAppElement.is, OrganizerPanelAppElement);
