// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_collapse/cr_collapse.js';
import './organizer_list_section_header.js';
import './organizer_list_section_item.js';

import {assert, assertNotReachedCase} from '//resources/js/assert.js';
import type {PropertyValues, TemplateResult} from '//resources/lit/v3_0/lit.rollup.js';
import {CrLitElement, nothing} from '//resources/lit/v3_0/lit.rollup.js';

import {getCss} from './organizer_list_section.css.js';
import {getHtml} from './organizer_list_section.html.js';
import type {OrganizerListSectionClient, OrganizerListSectionDelegate} from './organizer_list_section_delegate.js';
import type {OrganizerListSectionHeaderElement} from './organizer_list_section_header.js';
import {OrganizerSectionMenuOption} from './organizer_list_section_header.js';
import type {HighlightableOrganizerListSectionItem, OrganizerListSectionItem, OrganizerListSectionItemElement} from './organizer_list_section_item.js';
import type {BrowserProxy, SectionState} from './organizer_panel.mojom-webui.js';
import {Action, browserProxyFactory, SectionId} from './organizer_panel.mojom-webui.js';
import type {SearchOptions} from './search_utils.js';
import {search} from './search_utils.js';

export const INITIAL_ITEM_COUNT = 3;

// LINT.IfChange(OrganizerSection)
function getHistogramSectionName(sectionId: SectionId): string {
  switch (sectionId) {
    case SectionId.kCrossDeviceTabs:
      return 'CrossDeviceTabs';
    case SectionId.kOpenTabs:
      return 'OpenTabs';
    case SectionId.kRecentlyClosed:
      return 'RecentlyClosed';
    case SectionId.kTabGroups:
      return 'TabGroups';
    default:
      assertNotReachedCase(sectionId);
  }
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/tab/histograms.xml:OrganizerSection)

// LINT.IfChange(OrganizerAction)
function getActionName(action: Action): string {
  switch (action) {
    case Action.kCloseTab:
      return 'CloseTab';
    case Action.kOpenCrossDeviceTab:
      return 'OpenCrossDeviceTab';
    case Action.kOpenRecentlyClosedEntry:
      return 'OpenRecentlyClosedEntry';
    case Action.kOpenTabGroup:
      return 'OpenTabGroup';
    case Action.kSwitchTab:
      return 'SwitchTab';
    default:
      assertNotReachedCase(action);
  }
}
// LINT.ThenChange(//chrome/browser/ui/webui/organizer_panel/organizer_panel.mojom:OrganizerAction)

// LINT.IfChange(OrganizerSectionToggleAction)
/**
 * These values are persisted to logs and should not be renumbered or reused.
 * See tools/metrics/histograms/metadata/tab/enums.xml.
 */
export enum OrganizerSectionToggleAction {
  EXPAND = 0,
  COLLAPSE = 1,
  COUNT = COLLAPSE + 1,
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/tab/enums.xml:OrganizerSectionToggleAction)

export interface OrganizerListSectionElement {
  $: {
    header: OrganizerListSectionHeaderElement,
  };
}

export class OrganizerListSectionElement extends CrLitElement implements
    OrganizerListSectionClient {
  static get is() {
    return 'organizer-list-section';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      delegate: {type: Object},
      items: {type: Array},
      expanded: {
        type: Boolean,
        notify: true,
      },
      noAnimation_: {type: Boolean},
      showAll_: {type: Boolean},
      searchQuery: {type: String},
      filteredItems_: {type: Array},
      filteredSearchQuery_: {type: String},
      hidden: {
        type: Boolean,
        reflect: true,
        notify: true,
      },
    };
  }

  accessor delegate: OrganizerListSectionDelegate<unknown>|null = null;
  accessor items: Array<OrganizerListSectionItem<unknown>> = [];
  accessor expanded: boolean = true;
  protected accessor noAnimation_: boolean = false;
  protected accessor showAll_: boolean = false;
  accessor searchQuery: string = '';
  private accessor filteredItems_:
      Array<HighlightableOrganizerListSectionItem<unknown>> = [];
  // This is the search query that `filteredItems_` currently matches. This
  // ensures that we don't show the full list of elements until after the search
  // has been applied and the list of items has been filtered.
  private accessor filteredSearchQuery_: string = '';
  override accessor hidden: boolean = false;

  private activeDelegate_: OrganizerListSectionDelegate<unknown>|null = null;
  private browserProxy_: BrowserProxy = browserProxyFactory.getInstance();
  private sectionStateChangedListenerId_: number|null = null;
  private loadPromise_: Promise<unknown> = Promise.resolve();
  // Generation identifier used to associate async reload results with the
  // current show/hide cycle.
  private loadGeneration_: number = 0;
  // Generation identifier used to drop the results of outdated searches.
  private filterGeneration_: number = 0;
  private isClickPending_: boolean = false;

  private searchOptions_:
      SearchOptions<HighlightableOrganizerListSectionItem<unknown>> = {
        distance: 200,
        keys:
            [
              {
                name: 'title',
                getter: item => item.title,
                weight: 2,
              },
              {
                name: 'description',
                // Map non-matchable parts to empty strings instead of filtering
                // them out so highlight range indices stay aligned with
                // `item.description`.
                getter:
                    item => {
                      return item.description?.map(
                          d => (d.matchable ?? true) ? d.text : '');
                    },
                weight: 1,
              },
              {
                name: 'extraSearchTerms',
                getter: item => item.extraSearchTerms,
                weight: 1,
              },
            ],
      };

  override connectedCallback() {
    super.connectedCallback();
    this.sectionStateChangedListenerId_ =
        this.browserProxy_.callbackRouter.onSectionsStateChanged.addListener(
            (sectionsState: Partial<Record<SectionId, SectionState>>) => {
              this.onSectionsStateChanged_(sectionsState);
            });
    this.syncDelegate_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    ++this.loadGeneration_;
    assert(this.sectionStateChangedListenerId_ !== null);
    this.browserProxy_.callbackRouter.removeListener(
        this.sectionStateChangedListenerId_);
    this.sectionStateChangedListenerId_ = null;
    this.destroyActiveDelegate_();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('delegate')) {
      if (!this.delegate) {
        this.items = [];
      }
      this.syncDelegate_();
    }

    if (changedProperties.has('searchQuery') ||
        (changedProperties.has('items') &&
         (!this.isSearching_() ||
          this.hasAddedOrRemovedItems_(changedProperties.get('items'))))) {
      this.updateFilteredItems_();
    }

    this.hidden = !this.delegate || this.hasNoSearchResults_() ||
        (this.delegate.shouldHide?.() ?? false);
  }

  private destroyActiveDelegate_() {
    this.activeDelegate_?.destroy?.();
    this.activeDelegate_ = null;
  }

  private syncDelegate_() {
    if (!this.isConnected || this.activeDelegate_ === this.delegate) {
      return;
    }
    this.destroyActiveDelegate_();
    if (this.delegate) {
      this.activeDelegate_ = this.delegate;
      this.delegate.init(this);
    }
    this.loadSection_();
  }

  onItemsChanged(items: Array<OrganizerListSectionItem<unknown>>) {
    this.items = items;
  }

  async waitForLoadComplete(): Promise<void> {
    await this.updateComplete;
    await this.loadPromise_;
    await this.updateComplete;
  }

  // Called by the parent list when the panel is reshown to reload stale section
  // data.
  reload(): Promise<void> {
    this.loadSection_();
    return this.waitForLoadComplete();
  }

  private loadSection_(): void {
    const generation = ++this.loadGeneration_;
    this.loadPromise_ = Promise.allSettled([
      this.updateItems_(generation),
      this.updateSectionState_(generation),
    ]);
  }

  private async updateItems_(generation: number) {
    const delegate = this.delegate;
    if (!delegate) {
      this.items = [];
      return;
    }
    const items = await delegate.getItems();
    if (this.delegate !== delegate || generation !== this.loadGeneration_) {
      return;
    }
    this.items = items;
  }

  private async updateSectionState_(generation: number) {
    const delegate = this.delegate;
    if (!delegate) {
      return;
    }
    const {state} =
        await this.browserProxy_.handler.getSectionState(delegate.getId());
    if (this.delegate !== delegate || generation !== this.loadGeneration_) {
      return;
    }
    // Disable the transition when the expanded state is loaded from prefs.
    this.noAnimation_ = true;
    this.expanded = state.expanded;
    this.showAll_ = state.showAll;
    await this.updateComplete;
    await this.$.header.updateComplete;
    await this.$.header.$.expandButton.updateComplete;
    this.noAnimation_ = false;
  }

  private onSectionsStateChanged_(
      sectionsState: Partial<Record<SectionId, SectionState>>) {
    assert(this.delegate);
    const state = sectionsState[this.delegate.getId()];
    assert(state);
    this.expanded = state.expanded;
    this.showAll_ = state.showAll;
  }

  // Items updated in place keep their ID, so only a change in the count or the
  // set of IDs means that items were added or removed. Items without an ID
  // are treated as added.
  // TODO(crbug.com/590490417): Make the ID required.
  private hasAddedOrRemovedItems_(
      previousItems?: Array<OrganizerListSectionItem<unknown>>): boolean {
    if (previousItems?.length !== this.items.length) {
      return true;
    }
    const previousIds = new Set(previousItems.map(item => item.id));
    return this.items.some(
        item => item.id === undefined || !previousIds.has(item.id));
  }

  private async updateFilteredItems_() {
    const generation = ++this.filterGeneration_;
    const query = this.searchQuery;
    if (query.length === 0) {
      this.filteredSearchQuery_ = '';
      this.filteredItems_ = [...this.items];
      return;
    }
    const filteredItems = await search(query, this.items, this.searchOptions_);
    // Drop the results if a newer search has started.
    if (generation === this.filterGeneration_) {
      this.filteredSearchQuery_ = query;
      this.filteredItems_ = filteredItems;
    }
  }

  protected hasContextMenu_(): boolean {
    return !!this.delegate?.onItemContextMenuClicked;
  }

  protected isSearching_(): boolean {
    return this.filteredSearchQuery_.length > 0;
  }

  protected isExpanded_(): boolean {
    return this.expanded || this.isSearching_();
  }

  private hasNoSearchResults_(): boolean {
    return this.isSearching_() && this.filteredItems_.length === 0;
  }

  protected onExpandedChanged_(e: CustomEvent<{value: boolean}>) {
    if (this.isSearching_() || this.expanded === e.detail.value) {
      return;
    }
    this.expanded = e.detail.value;
    assert(this.delegate);
    this.browserProxy_.handler.setSectionExpanded(
        this.delegate.getId(), this.expanded);
  }

  protected onToggleAction_(e: CustomEvent<{expanded: boolean}>) {
    assert(this.delegate);
    chrome.metricsPrivate.recordEnumerationValue(
        `Tabs.Organizer.Section.${
            getHistogramSectionName(this.delegate.getId())}.ToggleAction`,
        e.detail.expanded ? OrganizerSectionToggleAction.EXPAND :
                            OrganizerSectionToggleAction.COLLAPSE,
        OrganizerSectionToggleAction.COUNT);
  }

  protected onMenuAction_(
      e: CustomEvent<{option: OrganizerSectionMenuOption}>) {
    assert(this.delegate);
    const showAll = e.detail.option === OrganizerSectionMenuOption.SHOW_ALL;
    if (this.showAll_ === showAll) {
      return;
    }
    this.showAll_ = showAll;
    chrome.metricsPrivate.recordEnumerationValue(
        `Tabs.Organizer.Section.${
            getHistogramSectionName(this.delegate.getId())}.MenuAction`,
        e.detail.option, OrganizerSectionMenuOption.COUNT);
    this.browserProxy_.handler.setSectionShowAll(
        this.delegate.getId(), this.showAll_);
  }

  protected getZeroState_(): TemplateResult|typeof nothing {
    if (this.isSearching_() ||
        (this.filteredItems_.length > 0 &&
         !this.delegate?.shouldAlwaysShowZeroState?.())) {
      return nothing;
    }
    return this.delegate?.getZeroState?.() ?? nothing;
  }

  private recordActionMetrics_(action: Action, index: number) {
    const isFiltered = this.isSearching_();
    const state = isFiltered ? 'Filtered' : 'Unfiltered';
    chrome.metricsPrivate.recordSmallCount(
        `Tabs.Organizer.WebUI.IndexOf${getActionName(action)}In${state}List`,
        index);
    this.browserProxy_.handler.recordTimeToAction(action, isFiltered);
  }

  protected async onItemClick_(e: Event) {
    if (this.isClickPending_) {
      return;
    }
    const target = e.currentTarget as OrganizerListSectionItemElement;
    assert(target.item);
    assert(this.delegate);
    const generation = this.loadGeneration_;
    this.isClickPending_ = true;
    try {
      this.recordActionMetrics_(
          this.delegate.getItemClickAction(), Number(target.dataset['index']));
      const clickPromise = this.delegate.onItemClick(target.item);
      if (clickPromise) {
        try {
          await clickPromise;
        } catch {
          // Do not close the panel if the action RPC fails or disconnects.
          return;
        }
      }
      if (this.isConnected && generation === this.loadGeneration_) {
        this.browserProxy_.handler.closePanel();
      }
    } finally {
      this.isClickPending_ = false;
    }
  }

  protected async onItemActionButtonClick_(e: CustomEvent<{
    item: HighlightableOrganizerListSectionItem<unknown>,
    buttonElement: HTMLElement,
  }>) {
    assert(e.detail.item);
    assert(e.detail.buttonElement);
    assert(this.delegate);
    const itemElement = e.currentTarget as OrganizerListSectionItemElement;
    const action = this.delegate.getActionButtonClickAction?.();
    if (action !== undefined) {
      this.recordActionMetrics_(action, Number(itemElement.dataset['index']));
    }
    await this.delegate.onItemActionButtonClicked?.(
        e.detail.item, e.detail.buttonElement);
    itemElement.resetActionButtonStateIfNeeded();
  }

  protected async onItemContextMenuClick_(e: CustomEvent<{
    item: HighlightableOrganizerListSectionItem<unknown>,
    x: number,
    y: number,
  }>) {
    assert(e.detail.item);
    assert(this.delegate);
    await this.delegate.onItemContextMenuClicked?.(
        e.detail.item, e.detail.x, e.detail.y);
  }

  protected getFilteredItems_():
      Array<HighlightableOrganizerListSectionItem<unknown>> {
    if (this.showAll_ || this.isSearching_() ||
        this.filteredItems_.length <= INITIAL_ITEM_COUNT) {
      return this.filteredItems_;
    }

    let alwaysShowCount = 0;
    for (const item of this.filteredItems_) {
      if (item.alwaysShow && ++alwaysShowCount > INITIAL_ITEM_COUNT) {
        break;
      }
    }

    if (alwaysShowCount === 0) {
      return this.filteredItems_.slice(0, INITIAL_ITEM_COUNT);
    }

    const maxItems = INITIAL_ITEM_COUNT + 1;
    if (this.filteredItems_.length <= maxItems) {
      return this.filteredItems_;
    }

    let alwaysShowBudget = alwaysShowCount;
    let regularBudget = maxItems - alwaysShowCount;
    const result: Array<HighlightableOrganizerListSectionItem<unknown>> = [];
    for (const item of this.filteredItems_) {
      if (item.alwaysShow && alwaysShowBudget > 0) {
        result.push(item);
        alwaysShowBudget--;
      } else if (!item.alwaysShow && regularBudget > 0) {
        result.push(item);
        regularBudget--;
      }
      if (result.length === maxItems) {
        break;
      }
    }
    return result;
  }

  override focus() {
    this.$.header.focus();
  }

  focusLast(focusMenuButtonIfVisible: boolean = false) {
    if (this.isSearching_()) {
      this.getVisibleItems().at(-1)?.focusLast();
      return;
    }
    if (focusMenuButtonIfVisible && this.$.header.isMenuButtonVisible()) {
      this.$.header.focusMenuButton();
    } else {
      this.focus();
    }
  }

  getNavigableElements(): HTMLElement[] {
    if (this.hidden) {
      return [];
    }
    const elements: HTMLElement[] = [this.$.header];
    if (this.isExpanded_()) {
      elements.push(
          ...this.shadowRoot.querySelectorAll<OrganizerListSectionItemElement>(
              'organizer-list-section-item'));
    }
    return elements;
  }

  getVisibleItems(): OrganizerListSectionItemElement[] {
    return Array.from(
        this.shadowRoot.querySelectorAll<OrganizerListSectionItemElement>(
            'organizer-list-section-item'));
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'organizer-list-section': OrganizerListSectionElement;
  }
}

customElements.define(
    OrganizerListSectionElement.is, OrganizerListSectionElement);
