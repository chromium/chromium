// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// <if expr="_google_chrome">
import './internal/icons.html.js';
// </if>
import './searched_label.js';
import './shared_icons.html.js';
import '/strings.m.js';
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_checkbox/cr_checkbox.js';
import 'chrome://resources/cr_elements/cr_collapse/cr_collapse.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/icons.html.js';
import 'chrome://resources/cr_elements/policy/cr_tooltip_icon.js';

import {HistoryResultType} from 'chrome://resources/cr_components/history/constants.js';
import {browserProxyFactory, CriticalActionType} from 'chrome://resources/cr_components/history/history.mojom-webui.js';
import type {CriticalAction, HistoryEntry} from 'chrome://resources/cr_components/history/history.mojom-webui.js';
import type {CrCheckboxElement} from 'chrome://resources/cr_elements/cr_checkbox/cr_checkbox.js';
import type {CrIconButtonElement} from 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import {FocusRowMixinLit} from 'chrome://resources/cr_elements/focus_row_mixin_lit.js';
import {EventTracker} from 'chrome://resources/js/event_tracker.js';
import {focusWithoutInk} from 'chrome://resources/js/focus_without_ink.js';
import {getFaviconForPageURL} from 'chrome://resources/js/icon.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {BrowserProxyImpl} from './browser_proxy.js';
import {getCss} from './history_item.css.js';
import {getHtml} from './history_item.html.js';
import {eventToClickModifiers} from './mouse_event_util.js';

// TODO(crbug.com/595528329): Remove the visit groups (this interface,
// getCriticalActionGroups_() and their template and styles) once separate
// visits are no longer merged into one entry.
interface CriticalActionVisitGroup {
  visitTime: Date;
  actions: Array<{action: CriticalAction, flatIndex: number}>;
}

export interface HistoryItemElement {
  $: {
    checkbox: CrCheckboxElement,
    icon: HTMLElement,
    link: HTMLElement,
    menuButton: CrIconButtonElement,
    timeAccessed: HTMLElement,
  };
}

const HistoryItemElementBase = FocusRowMixinLit(CrLitElement);

export class HistoryItemElement extends HistoryItemElementBase {
  static get is() {
    return 'history-item';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      // Underlying HistoryEntry data for this.item. Contains read-only fields
      // from the history backend, as well as fields computed by history-list.
      item: {type: Object},

      selected: {
        type: Boolean,
        reflect: true,
      },

      isCardStart: {
        type: Boolean,
        reflect: true,
      },

      isCardEnd: {
        type: Boolean,
        reflect: true,
      },

      isSessionStart: {
        type: Boolean,
        reflect: true,
      },

      isSessionEnd: {
        type: Boolean,
        reflect: true,
      },

      isCardCollapsed: {
        type: Boolean,
        reflect: true,
      },

      isCollapsibleDayCardsEnabled_: {
        type: Boolean,
        reflect: true,
      },

      hasTimeGap: {type: Boolean},

      index: {type: Number},

      numberOfItems: {type: Number},

      // Search term used to obtain this history-item.
      searchTerm: {type: String},

      isExpanded_: {
        type: Boolean,
        reflect: true,
      },

      isCriticalActionsEnabled_: {
        type: Boolean,
        reflect: true,
      },
    };
  }

  private isShiftKeyDown_: boolean = false;
  protected accessor isCollapsibleDayCardsEnabled_: boolean =
      loadTimeData.valueExists('isBrowsingHistoryCollapsibleDayCardsEnabled') &&
      loadTimeData.getBoolean('isBrowsingHistoryCollapsibleDayCardsEnabled');
  protected accessor isCriticalActionsEnabled_: boolean =
      loadTimeData.getBoolean('isCriticalActionsEnabled');
  private readonly isActionLevelChatLinkoutsEnabled_: boolean =
      loadTimeData.getBoolean(
          'isCriticalActionsActionLevelChatLinkoutsEnabled');
  private eventTracker_: EventTracker = new EventTracker();
  accessor item: HistoryEntry|undefined;
  accessor hasTimeGap: boolean = false;
  accessor index: number = -1;
  accessor searchTerm: string = '';
  accessor isCardStart: boolean = false;
  accessor isCardEnd: boolean = false;
  accessor isSessionStart: boolean = false;
  accessor isSessionEnd: boolean = false;
  accessor isCardCollapsed: boolean = false;
  accessor numberOfItems: number = 0;
  accessor selected: boolean = false;
  accessor isExpanded_: boolean = false;

  protected readonly selectionNotAllowed_: boolean =
      !loadTimeData.getBoolean('allowDeletingHistory');

  override connectedCallback() {
    super.connectedCallback();

    this.updateComplete.then(() => {
      // Adding listeners asynchronously to reduce blocking time, since these
      // history items are items in a potentially long list.
      this.eventTracker_.add(
          this.$.checkbox, 'keydown',
          (e: Event) => this.onCheckboxKeydown_(e as KeyboardEvent));
    });
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.eventTracker_.remove(this.$.checkbox, 'keydown');
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (changedProperties.has('item')) {
      this.isExpanded_ = false;
      this.itemChanged_();
    }
  }

  focusOnMenuButton() {
    focusWithoutInk(this.$.menuButton);
  }

  private onCheckboxKeydown_(e: KeyboardEvent) {
    if (e.shiftKey && e.key === 'Tab') {
      this.focus();
    }
  }

  /**
   * Toggle item selection whenever the checkbox or any non-interactive part
   * of the item is clicked.
   */
  protected onRowClick_(e: MouseEvent) {
    const path = e.composedPath();
    // VoiceOver has issues with click events within elements that have a role
    // of row, so this event listeners has to be on the row itself.
    // (See crbug.com/40753378.)
    let inItemContainer = false;
    for (let i = 0; i < path.length; i++) {
      const elem = path[i] as HTMLElement;
      if (elem.id !== 'checkbox' &&
          (elem.nodeName === 'A' || elem.nodeName === 'CR-ICON-BUTTON' ||
           elem.id === 'collapse')) {
        return;
      }

      if (!inItemContainer && elem.id === 'item-container') {
        inItemContainer = true;
      }
    }

    if (this.selectionNotAllowed_ || !inItemContainer) {
      return;
    }

    this.$.checkbox.focus();
    this.fire('history-checkbox-select', {
      index: this.index,
      shiftKey: e.shiftKey,
    });
  }

  protected onCollapseClick_(e: Event) {
    e.stopPropagation();
  }

  /**
   * This is bound to mouse/keydown instead of click/press because this
   * has to fire before onCheckboxChange_. If we bind it to click/press,
   * it might trigger out of desired order.
   */
  protected onCheckboxMousedown_(e: MouseEvent) {
    this.isShiftKeyDown_ = e.shiftKey;
  }

  protected onCheckboxSelectKeydown_(e: KeyboardEvent) {
    this.isShiftKeyDown_ = e.shiftKey;
  }

  protected onCheckboxChange_() {
    this.fire('history-checkbox-select', {
      index: this.index,
      // If the user clicks or press enter/space key, oncheckboxClick_ will
      // trigger before this function, so a shift-key might be recorded.
      shiftKey: this.isShiftKeyDown_,
    });

    this.isShiftKeyDown_ = false;
  }

  protected onRowMousedown_(e: MouseEvent) {
    // Prevent shift clicking a checkbox from selecting text.
    if (e.shiftKey) {
      e.preventDefault();
    }
  }

  protected getEntrySummary_(): string {
    const item = this.item;
    if (!item) {
      return '';
    }
    return loadTimeData.getStringF(
        'entrySummary',
        this.isCardStart || this.isCardEnd ? this.cardTitle_() : '',
        item.dateTimeOfDay,
        item.starred ? loadTimeData.getString('bookmarked') : '', item.title,
        item.domain);
  }

  /**
   * The first and last rows of a card have a described-by field pointing to
   * the date header, to make sure users know if they have jumped between cards
   * when navigating up or down with the keyboard.
   */
  protected getAriaDescribedByForHeading_(): string {
    return this.isCardStart || this.isCardEnd ? 'date-accessed' : '';
  }

  /**
   * Actions menu and critical actions expand button are described by the title
   * and domain of the row and may include the date to make sure users know if
   * they have jumped between dates.
   */
  protected getAriaDescribedByForActions_(): string {
    return this.isCardStart || this.isCardEnd ?
        'title-and-domain date-accessed' :
        'title-and-domain';
  }

  protected shouldShowActorTooltip_(): boolean {
    if (this.isCriticalActionsEnabled_) {
      return false;
    }
    return !!this.item?.isActorVisit;
  }

  protected shouldShowActorIconNextToFavicon_(): boolean {
    if (!this.isCriticalActionsEnabled_) {
      return false;
    }
    return !!this.item?.isActorVisit;
  }

  protected onCardHeadingClick_(e: Event) {
    if (!this.isCollapsibleDayCardsEnabled_) {
      return;
    }
    e.stopPropagation();
    this.fire('toggle-card-collapse', {
      index: this.index,
    });
  }

  protected getCardCollapseIcon_(): string {
    return this.isCardCollapsed ? 'cr:keyboard-arrow-down' :
                                  'cr:keyboard-arrow-up';
  }

  protected getCardCollapseTitle_(): string {
    return loadTimeData.getString(
        this.isCardCollapsed ? 'expandSessionButton' :
                               'collapseSessionButton');
  }

  protected isExpandable_(): boolean {
    return this.isCriticalActionsEnabled_ &&
        (this.item?.criticalActions?.length ?? 0) > 0;
  }

  protected getExpandIcon_(): string {
    return this.isExpanded_ ? 'cr:keyboard-arrow-up' : 'cr:keyboard-arrow-down';
  }

  protected onExpandClick_(e: Event) {
    e.stopPropagation();
    this.isExpanded_ = !this.isExpanded_;
    BrowserProxyImpl.getInstance().recordAction(
        this.isExpanded_ ? 'HistoryPage_CriticalActionsExpanded' :
                           'HistoryPage_CriticalActionsCollapsed');
  }

  private getCriticalActions_(): CriticalAction[] {
    return this.item?.criticalActions || [];
  }

  /**
   * Groups `item.criticalActions` by visit boundaries (`isFirstInVisit`) while
   * preserving each action's flat index for click handlers and element IDs.
   * In browse view, if the entry's latest visit had no critical actions, it's
   * listed first, with no actions, since the row's time is hidden while
   * expanded.
   */
  protected getCriticalActionGroups_(): CriticalActionVisitGroup[] {
    const actions = this.getCriticalActions_();
    const groups: CriticalActionVisitGroup[] = [];
    for (let i = 0; i < actions.length; i++) {
      const action = actions[i]!;
      if (groups.length === 0 || action.isFirstInVisit) {
        groups.push({
          visitTime: action.visitTime,
          actions: [],
        });
      }
      groups[groups.length - 1]!.actions.push({action, flatIndex: i});
    }
    // Search results keep their date on the row, so they don't need it. The
    // entry's `time` is its latest visit's exact time, so visits in the same
    // minute aren't mistaken for one.
    if (this.item && !this.searchTerm && groups.length > 0) {
      const latestVisitTime = new Date(this.item.time);
      if (groups[0]!.visitTime.getTime() !== latestVisitTime.getTime()) {
        groups.unshift({visitTime: latestVisitTime, actions: []});
      }
    }
    return groups;
  }

  /**
   * Formats a visit's time as hours and minutes, in the user's locale and its
   * 12- or 24-hour clock.
   */
  protected getVisitTimeText_(visitTime: Date): string {
    return visitTime.toLocaleTimeString(
        undefined, {hour: 'numeric', minute: '2-digit'});
  }

  // Whether the action has a service linkout (e.g. chrome://settings or
  // chrome://downloads), as opposed to a chat linkout that opens the Gemini
  // conversation.
  protected hasServiceLinkout_(action: CriticalAction): boolean {
    return !!action.serviceLinkoutUrl;
  }

  // Whether the action has a chat linkout ("Open chat") to reopen the Gemini
  // conversation at the action's turn.
  protected hasChatLinkout_(action: CriticalAction): boolean {
    return this.isActionLevelChatLinkoutsEnabled_ && action.canOpenChat;
  }

  // Whether the action's label should be a non-actionable FocusRow stop. This
  // is the case when the row has no actionable control, so that keyboard and
  // screen reader users can still reach and hear the action.
  protected isLabelFocusStop_(action: CriticalAction): boolean {
    return !this.hasServiceLinkout_(action) && !this.hasChatLinkout_(action);
  }

  protected getServiceLinkoutAriaLabel_(action: CriticalAction): string {
    return loadTimeData.getStringF(
        'criticalActionServiceLinkoutA11yLabel', action.tooltip);
  }

  protected getChatLinkoutAriaLabel_(action: CriticalAction): string {
    return loadTimeData.getStringF(
        'criticalActionOpenChatA11yLabel', action.label);
  }

  protected onChatLinkoutClick_(e: Event) {
    // Defensive: #collapse already stops click propagation, so this click
    // can't select the history row. Mirrors onServiceLinkoutClick_.
    e.stopPropagation();
    const index = Number((e.currentTarget as HTMLElement).dataset['index']);
    const action = this.getCriticalActions_()[index];
    if (!action) {
      return;
    }
    const browserProxy = BrowserProxyImpl.getInstance();
    browserProxy.recordAction('HistoryPage_CriticalActionOpenChat');
    browserProxy.recordHistogram(
        'HistoryPage.CriticalAction.OpenChatClick', action.actionType,
        CriticalActionType.MAX_VALUE + 1);
    this.fire('open-critical-action-chat', {actionId: action.id});
  }

  protected onServiceLinkoutClick_(e: MouseEvent) {
    e.stopPropagation();
    const index = Number((e.currentTarget as HTMLElement).dataset['index']);
    const action = this.getCriticalActions_()[index];
    if (action?.serviceLinkoutUrl) {
      if (action.actionType !== undefined) {
        BrowserProxyImpl.getInstance().recordHistogram(
            'HistoryPage.CriticalAction.Click', action.actionType,
            CriticalActionType.MAX_VALUE + 1);
      }
      browserProxyFactory.getInstance().handler.navigateToUrl(
          action.serviceLinkoutUrl, /*openInNewTab=*/ true,
          eventToClickModifiers(e));
    }
  }

  /**
   * Remove bookmark of current item when bookmark-star is clicked.
   */
  protected onRemoveBookmarkClick_() {
    if (!this.item?.starred) {
      return;
    }

    if (this.shadowRoot.querySelector('#bookmark-star') ===
        this.shadowRoot.activeElement) {
      focusWithoutInk(this.$.menuButton);
    }

    browserProxyFactory.getInstance().handler.removeBookmark(this.item.url);
    BrowserProxyImpl.getInstance().recordAction('BookmarkStarClicked');

    this.fire('remove-bookmark-stars', this.item.url);
  }

  /**
   * Fires a custom event when the menu button is clicked. Sends the details
   * of the history item and where the menu should appear.
   */
  protected onMenuButtonClick_(e: Event) {
    this.fire('open-menu', {
      target: e.target,
      index: this.index,
      item: this.item,
    });

    // Stops the 'click' event from closing the menu when it opens.
    e.stopPropagation();
  }

  protected onMenuButtonKeydown_(e: KeyboardEvent) {
    if (this.item?.starred && e.shiftKey && e.key === 'Tab') {
      // If this item has a bookmark star, pressing shift + Tab from the more
      // actions menu should move focus to the star. FocusRow will try to
      // instead move focus to the previous focus row control, and since the
      // star is not a focus row control, stop immediate propagation here to
      // instead allow default browser behavior.
      e.stopImmediatePropagation();
    }
  }

  /**
   * Record metrics when a result is clicked.
   */
  protected onLinkClick_(_e: MouseEvent) {
    const browserProxy = BrowserProxyImpl.getInstance();
    browserProxy.recordAction('EntryLinkClick');

    if (this.searchTerm) {
      browserProxy.recordAction('SearchResultClick');
    }

    // <if expr="not is_android">
    // Route non-privileged desktop entry clicks through the browser so Pick Up
    // revisit tracking starts synchronously with navigation (supporting
    // foreground modifiers like Shift+Click without racing WebUI teardown).
    // Privileged file:/about: links continue to be handled by app.ts's
    // document listener.
    if (!_e.defaultPrevented && (_e.button === 0 || _e.button === 1) &&
        this.item?.url) {
      const anchor = _e.currentTarget as HTMLAnchorElement;
      if (anchor.protocol !== 'file:' && anchor.protocol !== 'about:') {
        _e.preventDefault();
        browserProxyFactory.getInstance().handler.openHistoryEntry(
            this.item.url, eventToClickModifiers(_e));
      }
    }
    // </if>

    this.fire('record-history-link-click', {
      resultType: HistoryResultType.TRADITIONAL,
      index: this.index,
    });
  }

  protected onLinkAuxclick_(e: MouseEvent) {
    this.onLinkClick_(e);
  }

  protected onLinkContextmenu_() {
    BrowserProxyImpl.getInstance().recordAction('EntryLinkRightClick');
  }

  /**
   * Set the favicon image, based on the URL of the history item.
   */
  private itemChanged_() {
    if (!this.item) {
      return;
    }
    this.$.icon.style.backgroundImage = getFaviconForPageURL(
        this.item.url, this.item.isUrlInRemoteUserData,
        this.item.remoteIconUrlForUma);
    this.eventTracker_.add(
        this.$.timeAccessed, 'mouseover', () => this.addTimeTitle_());
  }

  protected cardTitle_(): string {
    if (this.item === undefined) {
      return '';
    }

    if (!this.searchTerm) {
      return this.item.dateRelativeDay;
    }
    return searchResultsTitle(this.numberOfItems, this.searchTerm);
  }

  private addTimeTitle_() {
    if (!this.item) {
      return;
    }
    const el = this.$.timeAccessed;
    el.setAttribute('title', new Date(this.item.time).toString());
    this.eventTracker_.remove(el, 'mouseover');
  }

  protected actorIconClass_(): string {
    // <if expr="_google_chrome">
    return 'history-internal:arrow-selector-spark-new';
    // </if>
    // <if expr="not _google_chrome">
    return loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'history20:arrow-selector-tool' :
        'history20:arrow-selector-tool-old';
    // </if>
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'history-item': HistoryItemElement;
  }
}

customElements.define(HistoryItemElement.is, HistoryItemElement);

/**
 * @return The title for a page of search results.
 */
export function searchResultsTitle(
    numberOfResults: number, searchTerm: string): string {
  const resultId = numberOfResults === 1 ? 'searchResult' : 'searchResults';
  return loadTimeData.getStringF(
      'foundSearchResults', numberOfResults, loadTimeData.getString(resultId),
      searchTerm);
}
