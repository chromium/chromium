// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_components/composebox/composebox_lens_search.js';
import '//resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import '//resources/cr_components/composebox/current_tab_chip.js';
import './omnibox_popup_contextual_entrypoint_button.js';

import {getLoadTimeBoolean, hasAllowedInputs, TabSuggestionsState} from '//resources/cr_components/composebox/common.js';
import type {ComposeboxLensSearchElement} from '//resources/cr_components/composebox/composebox_lens_search.js';
import {ContextualEntrypointAndMenuElement} from '//resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import type {CurrentTabChipElement} from '//resources/cr_components/composebox/current_tab_chip.js';
import {HelpBubbleMixinLit} from '//resources/cr_components/help_bubble/help_bubble_mixin_lit.js';
import {SearchboxBrowserProxy} from '//resources/cr_components/searchbox/searchbox_browser_proxy.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {TabAttachmentSource} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {TabInfo} from '//resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {InputType} from '//resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import type {InputState} from '//resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';

import {ContextMenuExpander} from './context_menu_expander.js';
import {browserProxyFactory} from './omnibox_popup.mojom-webui.js';
import type {BrowserProxy, ContextMenuAction} from './omnibox_popup.mojom-webui.js';
import {getCss} from './omnibox_popup_contextual_entrypoint.css.js';
import {getHtml} from './omnibox_popup_contextual_entrypoint.html.js';
import type {OmniboxPopupContextualEntrypointButtonElement} from './omnibox_popup_contextual_entrypoint_button.js';

// Name of the native `ui::ElementIdentifier` that anchors the AskG Lens icon
// IPH.
const LENS_ICON_ELEMENT_ID = 'kOmniboxPopupLensIconElementId';

const OmniboxPopupContextualEntrypointElementBase =
    HelpBubbleMixinLit(CrLitElement);

export class OmniboxPopupContextualEntrypointElement extends
    OmniboxPopupContextualEntrypointElementBase {
  static get is() {
    return 'omnibox-popup-contextual-entrypoint';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      dropdownIsVisible: {type: Boolean},
      inputState: {type: Object},
      isLensSearchEligible: {type: Boolean},
      isLensIconEligible: {type: Boolean},
      isContentSharingEnabled: {type: Boolean},
      isAimPopupEligible: {type: Boolean},
      // True when the popup draws its own shadow in WebUI, so the body is
      // transparent and growing it to fit the WebUI menu stays seamless.
      webuiShadowEnabled: {type: Boolean},
      searchboxLayoutMode_: {
        type: String,
        reflect: true,
      },
      showContextEntrypoint_: {
        type: Boolean,
        reflect: true,
      },
      isLensChipShown_: {type: Boolean},
      isLensIconShown_: {type: Boolean},
      currentTabForChip_: {type: Object},
      isCurrentTabChipShown_: {type: Boolean},
      tabSuggestions_: {type: Array},
      tabSuggestionsState_: {type: Number},
      recentTabId_: {type: Number},
      inUnboundedHost_: {type: Boolean},
      screenOrigin_: {type: Object},
    };
  }

  accessor dropdownIsVisible: boolean = true;
  accessor inputState: InputState|null = null;
  accessor isLensSearchEligible: boolean = false;
  accessor isLensIconEligible: boolean = false;
  accessor isContentSharingEnabled: boolean = false;
  accessor isAimPopupEligible: boolean = false;
  accessor webuiShadowEnabled: boolean = false;

  protected accessor searchboxLayoutMode_: string =
      loadTimeData.getString('searchboxLayoutMode');
  protected accessor showContextEntrypoint_: boolean = false;
  protected accessor isLensChipShown_: boolean = false;
  protected accessor isLensIconShown_: boolean = false;
  protected accessor currentTabForChip_: TabInfo|null = null;
  protected accessor isCurrentTabChipShown_: boolean = false;
  protected accessor tabSuggestions_: TabInfo[] = [];
  protected accessor tabSuggestionsState_: TabSuggestionsState =
      TabSuggestionsState.NOT_STARTED;
  protected accessor recentTabId_: number|null = null;

  private readonly webuiContextMenuEnabled_: boolean =
      getLoadTimeBoolean('webuiContextMenuEnabled', false);
  protected accessor inUnboundedHost_: boolean = false;
  // The page's origin in screen coordinates, if the browser sent it, e.g.
  // when the page is hosted in the location bar. See
  // `ContextualActionMenuElement.screenOrigin`.
  protected accessor screenOrigin_: {x: number, y: number}|null = null;

  private menuExpander_: ContextMenuExpander = new ContextMenuExpander();
  // The unbounded element that hosts the omnibox, if any, e.g. when the
  // omnibox is hosted in the location bar. See `ContextMenuExpander`.
  private unboundedHost_: HTMLElement|null = null;
  // Identifies the latest tab suggestions request, to drop stale responses.
  private tabSuggestionsRequest_: number = 0;

  private isComposeboxChipEnabled_: boolean =
      loadTimeData.getBoolean('composeboxShowChip');
  private isLensIconEnabled_: boolean =
      loadTimeData.getBoolean('composeboxShowLensIcon');
  private isCurrentTabChipEnabled_: boolean =
      loadTimeData.getBoolean('composeboxShowCurrentTabChip');
  private isLensIconIphEnabled_: boolean =
      getLoadTimeBoolean('askGLensIconIphEnabled', false);

  private browserProxy_: BrowserProxy;
  private searchboxBrowserProxy_: SearchboxBrowserProxy;
  private popupListenerIds_: number[] = [];
  private searchboxListenerIds_: number[] = [];
  private inputStateVersion_: number = 0;

  get showContextEntrypoint(): boolean {
    return this.showContextEntrypoint_ && !this.shouldHideEntrypointButton_();
  }

  get showContextualChip(): boolean {
    return this.showContextEntrypoint_ &&
        (this.isCurrentTabChipShown_ || this.isLensChipShown_);
  }

  get showLensSearchIcon(): boolean {
    return this.showContextEntrypoint_ && this.isLensIconShown_;
  }

  constructor() {
    super();
    this.searchboxBrowserProxy_ = SearchboxBrowserProxy.getInstance();
    this.browserProxy_ = browserProxyFactory.getInstance();
  }

  override connectedCallback() {
    super.connectedCallback();

    this.unboundedHost_ = this.closest<HTMLElement>('[unbounded]');
    this.inUnboundedHost_ = this.unboundedHost_ !== null;

    this.popupListenerIds_ = [
      this.browserProxy_.callbackRouter.onShow.addListener(
          this.onShow_.bind(this)),
      this.browserProxy_.callbackRouter.setScreenOrigin.addListener(
          (origin: {x: number, y: number}) => {
            if (this.screenOrigin_?.x === origin.x &&
                this.screenOrigin_.y === origin.y) {
              return;
            }
            this.screenOrigin_ = {x: origin.x, y: origin.y};
          }),
    ];

    const callbackRouter = this.searchboxBrowserProxy_.callbackRouter;
    this.searchboxListenerIds_ = [
      callbackRouter.updateLensSearchEligibility.addListener(
          (eligible: boolean) => {
            this.isLensSearchEligible =
                this.isComposeboxChipEnabled_ && eligible;
            this.isLensIconEligible = this.isLensIconEnabled_ && eligible;
          }),
      callbackRouter.updateContentSharingPolicy.addListener(
          (enabled: boolean) => {
            this.isContentSharingEnabled = enabled;
          }),
      callbackRouter.onInputStateChanged.addListener(
          (inputState: InputState) => {
            this.inputStateVersion_++;
            this.inputState = inputState;
          }),
      callbackRouter.updateAimPopupEligibility.addListener(
          (eligible: boolean) => {
            this.isAimPopupEligible = eligible;
          }),
    ];

    // Fetch the initial input state async, but only apply it if no newer
    // `onInputStateChanged` push, property assignment, or disconnect/reconnect
    // has invalidated this pull.
    const inputStateVersion = ++this.inputStateVersion_;
    this.searchboxBrowserProxy_.handler.getInputState().then(({state}) => {
      if (this.isConnected && inputStateVersion === this.inputStateVersion_ &&
          this.inputState === null) {
        this.inputState = state;
      }
    });

    if (this.isLensIconIphEnabled_) {
      document.addEventListener('visibilitychange', this.onVisibilityChange_);
    }
    if (this.webuiContextMenuEnabled_) {
      document.addEventListener(
          'visibilitychange', this.onVisibilityChangeForMenu_);
    }
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.inputStateVersion_++;
    this.inputState = null;
    document.removeEventListener('visibilitychange', this.onVisibilityChange_);
    document.removeEventListener(
        'visibilitychange', this.onVisibilityChangeForMenu_);
    this.menuExpander_.dispose();
    for (const listenerId of this.popupListenerIds_) {
      this.browserProxy_.callbackRouter.removeListener(listenerId);
    }
    this.popupListenerIds_ = [];
    for (const listenerId of this.searchboxListenerIds_) {
      this.searchboxBrowserProxy_.callbackRouter.removeListener(listenerId);
    }
    this.searchboxListenerIds_ = [];
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    const changedProps = changedProperties as Map<PropertyKey, unknown>;
    if (changedProps.has('isAimPopupEligible') ||
        changedProps.has('searchboxLayoutMode_') ||
        changedProps.has('isLensSearchEligible') ||
        changedProps.has('dropdownIsVisible')) {
      this.showContextEntrypoint_ = this.computeShowContextEntrypoint_();
    }

    if (changedProps.has('isContentSharingEnabled') ||
        changedProps.has('isLensSearchEligible') ||
        changedProps.has('isLensIconEligible') ||
        changedProps.has('currentTabForChip_') ||
        changedProps.has('inputState')) {
      this.isCurrentTabChipShown_ = this.isContentSharingEnabled &&
          this.isLensSearchEligible && this.computeShowCurrentTabChip_();
      this.isLensChipShown_ = this.isContentSharingEnabled &&
          this.isLensSearchEligible && !this.isCurrentTabChipShown_;
      this.isLensIconShown_ = this.isContentSharingEnabled &&
          this.isLensIconEligible && !this.isLensChipShown_;
    }
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('showContextEntrypoint_') ||
        changedPrivateProperties.has('isLensIconShown_')) {
      this.updateLensIconIphAnchor_();
    }
    // Removing the menu, e.g. when the entrypoint or the allowed inputs
    // change, doesn't report that it closed. In an unbounded host, the page
    // also stays visible when the dropdown closes.
    if (this.webuiContextMenuEnabled_ &&
        (!this.dropdownIsVisible || !this.showContextEntrypoint_ ||
         !this.showWebUIContextMenu_())) {
      this.menuExpander_.dispose();
    }
    if (changedPrivateProperties.has('screenOrigin_') &&
        this.inUnboundedHost_) {
      this.repositionOpenMenuForScreenOrigin_();
    }
  }

  // The popup's page is hidden, not destroyed, when the popup closes, so the
  // Lens icon stays in the DOM.
  private onVisibilityChange_ = () => {
    this.updateLensIconIphAnchor_();
  };

  // Registers the Lens icon as the IPH anchor only while it is rendered and the
  // popup is visible. Unregistering reports the anchor as hidden, which closes
  // the IPH without counting as a dismissal.
  private updateLensIconIphAnchor_() {
    if (!this.isLensIconIphEnabled_) {
      return;
    }
    const lensIcon = document.visibilityState === 'visible' ?
        this.getLensSearchIconElement() :
        null;
    if (lensIcon) {
      this.registerHelpBubble(
          LENS_ICON_ELEMENT_ID, lensIcon.getIconButtonElement() ?? lensIcon);
    } else {
      this.unregisterHelpBubble(LENS_ICON_ELEMENT_ID);
    }
  }

  getContextEntrypointElement(): OmniboxPopupContextualEntrypointButtonElement
      |ContextualEntrypointAndMenuElement|null {
    if (this.showContextEntrypoint) {
      return this.shadowRoot
          .querySelector<OmniboxPopupContextualEntrypointButtonElement|
                         ContextualEntrypointAndMenuElement>('#context');
    }
    return null;
  }

  /** Opens the context menu from the entrypoint, e.g. with the keyboard. */
  openContextMenu() {
    const entrypoint = this.getContextEntrypointElement();
    if (entrypoint instanceof ContextualEntrypointAndMenuElement) {
      entrypoint.openMenu();
    } else {
      entrypoint?.showContextMenu();
    }
  }

  getContextualChipElement(): (CurrentTabChipElement|
                               ComposeboxLensSearchElement)|null {
    if (this.showContextualChip) {
      // Search for class instead of ID since the contextual chip is either a
      // CurrentTabChipElement or ComposeboxLensSearchElement.
      return this.shadowRoot
          .querySelector<CurrentTabChipElement|ComposeboxLensSearchElement>(
              '.contextual-chip');
    }
    return null;
  }

  getLensSearchIconElement(): ComposeboxLensSearchElement|null {
    if (this.showLensSearchIcon) {
      return this.shadowRoot.querySelector<ComposeboxLensSearchElement>(
          '#lensSearchIcon');
    }
    return null;
  }

  // The WebUI menu replaces the button that opens the native menu when the
  // feature is enabled and either the host draws its shadow in WebUI (so
  // growing the document stays transparent) or the host is inside an
  // unbounded element (which draws its own shadow and grows in place). Either
  // renders only when the button isn't hidden and inputs are allowed.
  private isWebuiContextMenuActive_(): boolean {
    return this.webuiContextMenuEnabled_ &&
        (this.webuiShadowEnabled || this.inUnboundedHost_);
  }

  private showEntrypointButton_(): boolean {
    return !this.shouldHideEntrypointButton_() &&
        hasAllowedInputs(this.inputState);
  }

  protected showWebUIContextMenu_(): boolean {
    return this.isWebuiContextMenuActive_() && this.showEntrypointButton_();
  }

  protected showNativeContextMenuEntrypoint_(): boolean {
    return !this.isWebuiContextMenuActive_() && this.showEntrypointButton_();
  }

  private shouldHideEntrypointButton_(): boolean {
    return this.searchboxLayoutMode_ === 'Compact';
  }

  private computeShowContextEntrypoint_(): boolean {
    if (!this.dropdownIsVisible || !this.isAimPopupEligible) {
      return false;
    }

    if (this.searchboxLayoutMode_.startsWith('Tall')) {
      return true;
    }

    if (this.searchboxLayoutMode_ === 'Compact') {
      return this.isLensSearchEligible;
    }

    return false;
  }

  onContextualChipClick() {
    if (!this.showContextualChip) {
      return;
    }
    if (this.isCurrentTabChipShown_) {
      this.onAddTabContext_();
    } else if (this.isLensChipShown_) {
      this.onLensSearchClick_();
    }
  }

  protected onLensSearchClick_() {
    this.searchboxBrowserProxy_.handler.openLensSearch();
  }

  private async refreshCurrentTabForChip_() {
    // TODO (b/537859769) - Replace getRecentTabs with a dedicated handler for
    // current tab chip.
    const {tabs} = await this.searchboxBrowserProxy_.handler.getRecentTabs();
    this.currentTabForChip_ =
        tabs.find(tab => tab.showInCurrentTabChip) || null;
  }

  protected async onAddTabContext_() {
    if (!this.currentTabForChip_) {
      return;
    }
    try {
      await this.searchboxBrowserProxy_.handler.addTabContext(
          this.currentTabForChip_.tabId, /*delayUpload=*/ false,
          TabAttachmentSource.kCurrentTabChip);
    } catch {
      // TODO (b/563357265) - Surface addTabContext failures for the current-tab
      // chip so they are visible to the user in the omnibox popup.
    }
  }

  private computeShowCurrentTabChip_() {
    const browserTabsAllowedByPecApi = !!this.inputState &&
        this.inputState.allowedInputTypes.includes(InputType.kBrowserTab);
    return this.isCurrentTabChipEnabled_ && !!this.currentTabForChip_ &&
        browserTabsAllowedByPecApi;
  }

  private onShow_() {
    this.refreshCurrentTabForChip_();
    // Make the menu fetch fresh tab suggestions the next time it opens, and
    // drop any request still in flight.
    ++this.tabSuggestionsRequest_;
    // Skip the assignment when there's nothing to clear, since it would
    // re-render the menu on every popup show.
    if (this.tabSuggestions_.length > 0) {
      this.tabSuggestions_ = [];
    }
    this.recentTabId_ = null;
    this.tabSuggestionsState_ = TabSuggestionsState.NOT_STARTED;
  }

  // ===========================================================================
  // WebUI context menu (`kWebUIOmniboxPopupWebUIContextMenu`)
  // ===========================================================================

  private onVisibilityChangeForMenu_ = () => {
    // The popup's page is hidden, not destroyed, when the popup closes. Close
    // the menu so it doesn't keep the popup grown. The menu element also
    // cancels an open that's still waiting for tab suggestions, which the
    // expander doesn't know about yet.
    if (document.visibilityState === 'hidden') {
      const entrypoint = this.getContextEntrypointElement();
      if (entrypoint instanceof ContextualEntrypointAndMenuElement) {
        entrypoint.closeMenu();
      }
      this.menuExpander_.dispose();
    }
  };

  protected onWebUIContextMenuEntrypointClick_(e: Event) {
    // The menu element opens itself; don't let the event reach hosts that
    // would open the native menu too.
    e.stopPropagation();
  }

  protected async onWebUIMenuRequestTabSuggestionsLoad_() {
    const request = ++this.tabSuggestionsRequest_;
    this.tabSuggestionsState_ = TabSuggestionsState.LOADING;
    let tabs: TabInfo[] = [];
    try {
      ({tabs} = await this.searchboxBrowserProxy_.handler.getRecentTabs());
    } catch {
      // Show the menu without tabs rather than keep it waiting.
    }
    if (request !== this.tabSuggestionsRequest_) {
      return;
    }
    this.recentTabId_ = tabs.find(t => t.recentTab)?.tabId ?? null;
    this.tabSuggestions_ = tabs;
    this.tabSuggestionsState_ = TabSuggestionsState.LOADED;
  }

  protected onWebUIContextMenuOpened_(e: Event) {
    const target = e.currentTarget as ContextualEntrypointAndMenuElement;
    // The menu can finish opening after the popup was hidden, since it waits
    // for its own updates first. Don't grow the hidden popup.
    if (document.visibilityState !== 'visible') {
      target.closeMenu();
      return;
    }
    this.menuExpander_.onMenuOpened(target, this.unboundedHost_);
  }

  protected onWebUIContextMenuClosed_() {
    this.menuExpander_.onMenuClosed();
  }

  private repositionOpenMenuForScreenOrigin_() {
    const entrypoint = this.getContextEntrypointElement();
    if (!(entrypoint instanceof ContextualEntrypointAndMenuElement) ||
        !entrypoint.$.menu.open) {
      return;
    }
    // `ContextualActionMenuElement.screenOrigin` isn't reactive, so updating it
    // doesn't move an already-open menu. Wait for `entrypoint` to push the new
    // origin down to `entrypoint.$.menu` before repositioning.
    const screenOrigin = this.screenOrigin_;
    void entrypoint.updateComplete.then(() => {
      if (this.isConnected && this.screenOrigin_ === screenOrigin &&
          entrypoint.isConnected) {
        entrypoint.repositionMenu();
      }
    });
  }

  protected onWebUIMenuAddTabContext_(e: CustomEvent<{id: number}>) {
    // Adding a tab opens the AI Mode popup, which reports upload errors.
    this.searchboxBrowserProxy_.handler
        .addTabContext(
            e.detail.id, /*delayUpload=*/ false,
            TabAttachmentSource.kContextMenu)
        .catch(() => {});
  }

  protected async onWebUIMenuGetTabPreview_(e: CustomEvent<{
    tabId: number,
    onPreviewFetched: (previewDataUrl: string) => void,
  }>) {
    let previewDataUrl: string|null = null;
    try {
      ({previewDataUrl} =
           await this.searchboxBrowserProxy_.handler.getTabPreview(
               e.detail.tabId));
    } catch {
      // Show the tab without a preview.
    }
    e.detail.onPreviewFetched(previewDataUrl || '');
  }

  protected async onWebUIMenuWaitForTabLoad_(e: CustomEvent<{
    tabId: number,
    onTabLoaded: (faviconDataUrl?: string) => void,
  }>) {
    e.stopPropagation();
    let faviconUrl: string|undefined;
    try {
      const {faviconDataUrl} =
          await this.searchboxBrowserProxy_.handler.waitForTabFaviconLoad(
              e.detail.tabId);
      faviconUrl = faviconDataUrl || undefined;
    } catch {
      // Keep the default favicon.
    }
    e.detail.onTabLoaded(faviconUrl);
  }

  private executeMenuAction_(action: ContextMenuAction) {
    this.browserProxy_.handler.executeContextMenuAction(action);
  }

  protected onWebUIMenuOpenImageUpload_() {
    this.executeMenuAction_({inputType: InputType.kLensImage});
  }

  protected onWebUIMenuOpenFileUpload_() {
    this.executeMenuAction_({inputType: InputType.kLensFile});
  }

  protected onWebUIMenuOpenDriveUpload_() {
    this.executeMenuAction_({inputType: InputType.kDrive});
  }

  protected onWebUIMenuToolClick_(e: CustomEvent<{toolMode: number}>) {
    this.executeMenuAction_({tool: e.detail.toolMode});
  }

  protected onWebUIMenuModelClick_(e: CustomEvent<{model: number}>) {
    this.executeMenuAction_({model: e.detail.model});
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'omnibox-popup-contextual-entrypoint':
        OmniboxPopupContextualEntrypointElement;
  }
}

customElements.define(
    OmniboxPopupContextualEntrypointElement.is,
    OmniboxPopupContextualEntrypointElement);
