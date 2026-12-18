// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import 'chrome://resources/cr_elements/cr_auto_img/cr_auto_img.js';
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_dialog/cr_dialog.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/cr_input/cr_input.js';
import '/strings.m.js';
import '../info_dialog.js';
import '../module_header.js';
import './icons.html.js';
import './icon_container.js';

import {MojoPluralStringProxy} from 'chrome://resources/cr_components/search/mojo_plural_string_proxy.js';
import {getInstance as getAnnouncerInstance} from 'chrome://resources/cr_elements/cr_a11y_announcer/cr_a11y_announcer.js';
import type {CrActionMenuElement} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrDialogElement} from 'chrome://resources/cr_elements/cr_dialog/cr_dialog.js';
import {assert} from 'chrome://resources/js/assert.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {I18nMixinLit} from '../../i18n_setup.js';
import {recordOccurrence, recordSmallCount} from '../../metrics_utils.js';
import {Color} from '../../tab_group_types.mojom-webui.js';
import type {PageHandlerRemote, TabGroup} from '../../tab_groups.mojom-webui.js';
import {ModuleDescriptor} from '../module_descriptor.js';
import type {MenuItem} from '../module_header.js';

import {getCss} from './module.css.js';
import {getHtml} from './module.html.js';
import {TabGroupsProxyImpl} from './tab_groups_proxy.js';

export const MAX_TAB_GROUPS = 4;
export const COLOR_NEW_TAB_PAGE_MODULE_TAB_GROUPS_PREFIX =
    '--color-new-tab-page-module-tab-groups-';
export const COLOR_NEW_TAB_PAGE_MODULE_TAB_GROUPS_DOT_PREFIX =
    '--color-new-tab-page-module-tab-groups-dot-';

const WIDGET_ROW_HEIGHT_PX = 46;
const WIDGET_ROW_GAP_PX = 2;
// Matches kMaxTabGroupTitleLength in tab_groups_page_handler.cc.
const MAX_GROUP_TITLE_LENGTH = 256;

interface UndoClosedState {
  id: string;
  title: string;
  tabCountLabel: string;
}

// Mirrors base::CollapseWhitespace() used by the backend when renaming.
function normalizeGroupTitle(title: string): string {
  return title.trim().replace(/\s+/g, ' ');
}

const UUID_REGEX =
    /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/i;

// Converts a saved tab group id to a mojo_base.mojom.Uuid. Returns null for
// ids that are not valid UUIDs (e.g. "Fake Data" groups), since sending them
// would fail Mojo deserialization and terminate the renderer.
function toMojoUuid(id: string): {value: string}|null {
  return UUID_REGEX.test(id) ? {value: id.toLowerCase()} : null;
}

const TabGroupsModuleElementBase = I18nMixinLit(CrLitElement);

export function colorIdToString(colorPrefix: string, id: Color): string {
  const colorMap = new Map<Color, string>([
    [Color.kGrey, 'grey'],
    [Color.kBlue, 'blue'],
    [Color.kRed, 'red'],
    [Color.kYellow, 'yellow'],
    [Color.kGreen, 'green'],
    [Color.kPink, 'pink'],
    [Color.kPurple, 'purple'],
    [Color.kCyan, 'cyan'],
    [Color.kOrange, 'orange'],
  ]);

  assert(colorMap.has(id));
  return colorPrefix + colorMap.get(id)!;
}

/**
 * The Tab Groups module, which helps users resume journey and discover tab
 * groups.
 */
export class TabGroupsModuleElement extends TabGroupsModuleElementBase {
  static get is() {
    return 'ntp-tab-groups-module';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      ariaLabels: {type: Object},
      tabGroups: {type: Array},
      showInfoDialog: {type: Boolean},
      showZeroState: {type: Boolean},
      menuGroupId_: {type: String},
      renameGroup_: {type: Object},
      renameValue_: {type: String},
      undoClosed_: {type: Object},
      maxVisibleWidgetRows_: {type: Number},
      widgetTabCounts_: {type: Object},
      widgetGroupCount_: {type: String},
      widgetTabTitlesMore_: {type: Object},
    };
  }

  accessor ariaLabels: Map<string, string> = new Map();
  accessor tabGroups: TabGroup[] = [];
  accessor showInfoDialog: boolean = false;
  accessor showZeroState: boolean = false;
  protected accessor menuGroupId_: string|null = null;
  protected accessor renameGroup_: TabGroup|null = null;
  protected accessor renameValue_: string = '';
  protected accessor undoClosed_: UndoClosedState|null = null;
  private accessor maxVisibleWidgetRows_: number|null = null;
  private accessor widgetTabCounts_: Record<string, string> = {};
  protected accessor widgetGroupCount_: string = '';
  private accessor widgetTabTitlesMore_: Record<string, string> = {};

  protected readonly widgetPlatformEnabled_: boolean =
      loadTimeData.getBoolean('widgetPlatformEnabled');

  private handler_: PageHandlerRemote;
  private listResizeObserver_: ResizeObserver|null = null;
  private observedListEl_: HTMLElement|null = null;
  private measureRafId_: number|null = null;
  private widgetPluralSeq_: number = 0;
  private refreshSeq_: number = 0;
  private pendingDeleteRefreshListener_: (() => void)|null = null;

  constructor() {
    super();
    this.handler_ = TabGroupsProxyImpl.getInstance().handler;
  }

  override connectedCallback() {
    super.connectedCallback();
    if (this.widgetPlatformEnabled_ && this.hasUpdated) {
      this.syncListObserver_();
    }
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.disconnectListObserver_();
    this.clearPendingDeleteRefreshListener_();
  }

  override async updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (this.widgetPlatformEnabled_ &&
        (!this.observedListEl_ || changedProperties.has('tabGroups') ||
         changedProperties.has('showZeroState') ||
         changedPrivateProperties.has('undoClosed_'))) {
      this.syncListObserver_();
    }

    if (changedProperties.has('tabGroups') && this.widgetPlatformEnabled_) {
      await this.updateWidgetPluralStrings_();
    }

    if (changedProperties.has('tabGroups') && !this.widgetPlatformEnabled_) {
      const entries = await Promise.all(this.tabGroups.map(async group => {
        const label = await this.computeTabGroupButtonAriaLabel_(group);
        return [group.id, label] as const;
      }));
      this.ariaLabels = new Map(entries);
    }
  }

  protected computeDescription_(time: string, device: string|null): string {
    return (device && device.length > 0) ? `${time} • ${device.trim()}` : time;
  }

  protected computeTabGroupColor_(color: Color): string {
    return colorIdToString(COLOR_NEW_TAB_PAGE_MODULE_TAB_GROUPS_PREFIX, color);
  }

  protected computeTabGroupDotColor_(color: Color): string {
    return colorIdToString(
        COLOR_NEW_TAB_PAGE_MODULE_TAB_GROUPS_DOT_PREFIX, color);
  }

  protected computeWidgetDotStyle_(group: TabGroup): string {
    const prop = group.isOpen ? 'background-color' : 'border-color';
    return `${prop}: var(${this.computeTabGroupDotColor_(group.color)})`;
  }

  private async computeTabGroupButtonAriaLabel_(group: TabGroup):
      Promise<string> {
    const totalTabsStr =
        await MojoPluralStringProxy.getInstance().getPluralString(
            'modulesTabGroupsTabsText', group.totalTabCount);
    const description =
        this.computeDescription_(group.updateTime, group.deviceName);
    const sharedStr = group.isSharedTabGroup ? 'shared' : '';
    return [totalTabsStr, group.title, description, sharedStr]
        .filter(Boolean)
        .join(' ');
  }

  protected getMenuItems_(): MenuItem[] {
    return [
      {
        action: 'disable',
        icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
            'modules:block' :
            'modules:block-old',
        text: this.i18nRecursive(
            '', 'modulesDisableButtonTextV2', 'modulesTabGroupsTitle'),
      },
      {
        action: 'info',
        icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
            'modules:info' :
            'modules:info-old',
        text: this.i18n('moduleInfoButtonTitle'),
      },
    ];
  }

  protected getTabGroups_(): TabGroup[] {
    return this.tabGroups.slice(0, MAX_TAB_GROUPS);
  }

  protected getWidgetTabGroups_(): TabGroup[] {
    if (this.maxVisibleWidgetRows_ !== null) {
      return this.tabGroups.slice(0, this.maxVisibleWidgetRows_);
    }
    return this.tabGroups;
  }

  protected isWidgetZeroState_(): boolean {
    return this.showZeroState || this.tabGroups.length === 0;
  }

  protected getMenuGroup_(): TabGroup|null {
    if (!this.menuGroupId_) {
      return null;
    }
    return this.tabGroups.find(group => group.id === this.menuGroupId_) ?? null;
  }

  private async updateWidgetPluralStrings_() {
    const seq = ++this.widgetPluralSeq_;
    const proxy = MojoPluralStringProxy.getInstance();
    const groups = this.tabGroups;
    const [tabCounts, groupCount, tabTitlesMore] = await Promise.all([
      Promise.all(groups.map(async group => {
        const count = await proxy.getPluralString(
            'modulesTabGroupsTabsText', group.totalTabCount);
        return [group.id, count] as const;
      })),
      proxy.getPluralString('modulesTabGroupsWidgetGroupCount', groups.length),
      Promise.all(groups.map(async group => {
        if (!group.tabTitles || group.tabTitles.length === 0) {
          return null;
        }
        const remaining =
            Math.max(0, group.totalTabCount - group.tabTitles.length);
        if (remaining === 0) {
          return null;
        }
        const template = await proxy.getPluralString(
            'modulesTabGroupsWidgetTabsMore', remaining);
        return [
          group.id,
          loadTimeData.substituteString(template, group.tabTitles.join(', ')),
        ] as const;
      })),
    ]);
    if (seq !== this.widgetPluralSeq_) {
      // A newer tabGroups update superseded this one; drop stale results.
      return;
    }
    this.widgetTabCounts_ = Object.fromEntries(tabCounts);
    this.widgetGroupCount_ = groupCount;
    this.widgetTabTitlesMore_ = Object.fromEntries(tabTitlesMore.filter(
        (entry): entry is readonly[string, string] => entry !== null));
  }

  private computeWidgetStatus_(group: TabGroup): string {
    if (group.isOpenInCurrentWindow) {
      return this.i18n('modulesTabGroupsWidgetOpenHere');
    }
    if (group.isOpen) {
      return this.i18n('modulesTabGroupsWidgetOpenElsewhere');
    }
    return group.updateTime;
  }

  protected computeWidgetMeta_(group: TabGroup): string {
    const count = this.widgetTabCounts_[group.id] ?? '';
    const status = this.computeWidgetStatus_(group);
    if (!count) {
      return status;
    }
    return status ? this.i18n('modulesTabGroupsWidgetRowMeta', count, status) :
                    count;
  }

  protected computeWidgetTabTitles_(group: TabGroup): string {
    if (!group.tabTitles || group.tabTitles.length === 0) {
      return '';
    }
    const joined = group.tabTitles.join(', ');
    const remaining = Math.max(0, group.totalTabCount - group.tabTitles.length);
    return remaining > 0 ? (this.widgetTabTitlesMore_[group.id] ?? joined) :
                           joined;
  }

  protected computeWidgetDevice_(group: TabGroup): string {
    return group.deviceName && group.deviceName.trim().length > 0 ?
        group.deviceName.trim() :
        this.i18n('modulesTabGroupsWidgetThisComputer');
  }

  protected computeWidgetRowAriaLabel_(group: TabGroup): string {
    const action = this.i18n(
        group.isOpen ? 'modulesTabGroupsWidgetGoToAction' :
                       'modulesTabGroupsWidgetReopenAction');
    return this.i18n(
        'modulesTabGroupsWidgetRowAriaLabel', group.title,
        this.computeWidgetMeta_(group), action);
  }

  protected computeWidgetMoreAriaLabel_(group: TabGroup): string {
    return this.i18n('modulesMoreActions', group.title);
  }

  protected computeDeleteMenuItemText_(group: TabGroup): string {
    // Deleting a shared group the user does not own leaves it instead.
    return this.i18n(
        group.isSharedTabGroup && !group.isOwner ?
            'modulesTabGroupsWidgetLeaveGroup' :
            'modulesTabGroupsWidgetDeleteGroup');
  }

  protected computeUndoText_(): string {
    if (!this.undoClosed_) {
      return '';
    }
    return this.i18n(
        'modulesTabGroupsWidgetClosedSummary', this.undoClosed_.title,
        this.undoClosed_.tabCountLabel);
  }

  protected onDisableButtonClick_() {
    this.fire('disable-module', {
      message: this.i18n('modulesTabGroupsDisableToastMessage'),
    });
  }

  protected onInfoButtonClick_() {
    this.showInfoDialog = true;
  }

  protected onInfoDialogClose_() {
    this.showInfoDialog = false;
  }

  protected onCreateNewTabGroupFromZeroStateClick_() {
    this.onCreateNewTabGroupClick_(true);
  }

  protected onCreateNewTabGroupFromSteadyStateClick_() {
    this.onCreateNewTabGroupClick_(false);
  }

  protected onCreateNewTabGroupFromWidgetClick_(e: Event) {
    e.stopPropagation();
    this.undoClosed_ = null;
    this.onCreateNewTabGroupClick_(this.isWidgetZeroState_());
  }

  private onCreateNewTabGroupClick_(fromZeroStateCard: boolean) {
    this.fire('usage');
    const histogram = 'NewTabPage.TabGroups.CreateNewTabGroup';
    recordOccurrence(histogram);
    recordOccurrence(
        `${histogram}.${fromZeroStateCard ? 'ZeroState' : 'SteadyState'}`);

    this.handler_.createNewTabGroup();
  }

  protected onTabGroupClick_(e: Event) {
    const target = e.currentTarget as HTMLElement;
    const id = target.dataset['id']!;
    const index = Number(target.dataset['index']);
    this.openTabGroup_(id, index);
  }

  protected onWidgetRowActionClick_(e: Event) {
    e.stopPropagation();
    this.onTabGroupClick_(e);
  }

  private openTabGroup_(id: string, index: number) {
    this.undoClosed_ = null;
    this.fire('usage');
    recordSmallCount('NewTabPage.TabGroups.ClickTabGroupIndex', index);
    this.handler_.openTabGroup(id);

    if (this.widgetPlatformEnabled_) {
      ++this.refreshSeq_;
      const group = this.tabGroups.find(item => item.id === id);
      if (group && !group.isOpen) {
        this.updateGroupOpenState_(
            id, /*isOpen=*/ true, /*isOpenInCurrentWindow=*/ true,
            this.i18n('modulesTabGroupsRecentlyUsed'));
      }
    }
  }

  protected async onRowMoreClick_(e: Event) {
    e.stopPropagation();
    const target = e.currentTarget as HTMLElement;
    const id = target.dataset['id']!;
    this.menuGroupId_ = id;
    await this.updateComplete;
    const menu =
        this.shadowRoot.querySelector<CrActionMenuElement>('#rowActionMenu');
    menu?.showAt(target);
  }

  protected onRowActionMenuClose_(e: Event) {
    // Native <dialog> queues 'close' for the next animation frame, so a stale
    // 'close' event can arrive after the menu has already been reopened.
    if (!(e.currentTarget as CrActionMenuElement).open) {
      this.menuGroupId_ = null;
    }
  }

  protected onRowMenuActionClick_(e: Event) {
    e.stopPropagation();
    const action = (e.currentTarget as HTMLElement).dataset['action'];
    const group = this.getMenuGroup_();
    const menu =
        this.shadowRoot.querySelector<CrActionMenuElement>('#rowActionMenu');
    menu?.close();
    this.menuGroupId_ = null;

    if (!group || !action) {
      return;
    }

    switch (action) {
      case 'close':
        void this.closeTabGroup_(group);
        break;
      case 'rename':
        this.undoClosed_ = null;
        this.renameGroup_ = group;
        this.renameValue_ = group.title;
        break;
      case 'reopen': {
        const index = this.tabGroups.findIndex(item => item.id === group.id);
        this.openTabGroup_(group.id, Math.max(0, index));
        break;
      }
      case 'delete':
        this.deleteTabGroup_(group);
        break;
      default:
        break;
    }
  }

  private async closeTabGroup_(group: TabGroup) {
    this.fire('usage');
    ++this.refreshSeq_;
    this.undoClosed_ = {
      id: group.id,
      title: group.title,
      tabCountLabel: this.widgetTabCounts_[group.id] ?? '',
    };
    const uuid = toMojoUuid(group.id);
    if (uuid) {
      this.handler_.closeTabGroup(uuid);
    }
    this.updateGroupOpenState_(
        group.id, /*isOpen=*/ false, /*isOpenInCurrentWindow=*/ false,
        this.i18n('modulesTabGroupsWidgetClosedJustNow'),
        /*moveToTopOfClosed=*/ true);
    getAnnouncerInstance().announce(
        this.i18n('modulesTabGroupsWidgetClosedAnnouncement', group.title));

    // Land keyboard focus on Undo rather than on a row that just moved.
    await this.updateComplete;
    this.shadowRoot.querySelector<HTMLElement>('#undoCloseButton')?.focus();
  }

  protected async onUndoCloseClick_(e: Event) {
    e.stopPropagation();
    const undo = this.undoClosed_;
    if (!undo) {
      return;
    }
    this.undoClosed_ = null;
    this.fire('usage');
    ++this.refreshSeq_;
    this.handler_.openTabGroup(undo.id);
    this.updateGroupOpenState_(
        undo.id, /*isOpen=*/ true, /*isOpenInCurrentWindow=*/ true,
        this.i18n('modulesTabGroupsRecentlyUsed'));
    getAnnouncerInstance().announce(
        this.i18n('modulesTabGroupsWidgetReopenedAnnouncement', undo.title));

    // The focused Undo button is removed; move focus to the reopened row.
    await this.updateComplete;
    this.focusWidgetRow_(undo.id);
  }

  /**
   * Focuses the row button for `id`, falling back to the first row, or to the
   * New tab group button when no rows are rendered. Skips focusing if the
   * element was disconnected or another element already took focus.
   */
  private focusWidgetRow_(id: string|null) {
    if (!this.isConnected ||
        (document.activeElement && document.activeElement !== document.body)) {
      return;
    }
    const rows = Array.from(
        this.shadowRoot.querySelectorAll<HTMLElement>('.widget-row-button'));
    const target = rows.find(row => row.dataset['id'] === id) ?? rows[0] ??
        this.shadowRoot.querySelector<HTMLElement>('#widgetCreateNewButton');
    target?.focus();
  }

  private isFocusInUndoBanner_(): boolean {
    const banner = this.shadowRoot.querySelector('#undoBanner');
    return !!banner && banner.contains(this.shadowRoot.activeElement);
  }

  protected onRenameValueChanged_(e: CustomEvent<{value: string}>) {
    this.renameValue_ = e.detail.value;
  }

  protected isRenameConfirmDisabled_(): boolean {
    const title = normalizeGroupTitle(this.renameValue_);
    if (!title || title.length > MAX_GROUP_TITLE_LENGTH) {
      return true;
    }
    for (let i = 0; i < title.length; i++) {
      const code = title.charCodeAt(i);
      if (code < 0x20 || (code >= 0x7F && code <= 0x9F)) {
        return true;
      }
    }
    return false;
  }

  protected onRenameInputKeydown_(e: KeyboardEvent) {
    if (e.isComposing || e.key !== 'Enter' || this.isRenameConfirmDisabled_()) {
      return;
    }
    e.preventDefault();
    e.stopPropagation();
    this.onRenameConfirmClick_();
  }

  protected onRenameCancelClick_() {
    const dialog =
        this.shadowRoot.querySelector<CrDialogElement>('#renameDialog');
    dialog?.cancel();
    this.renameGroup_ = null;
  }

  protected onRenameConfirmClick_() {
    const group = this.renameGroup_;
    if (!group || this.isRenameConfirmDisabled_()) {
      return;
    }
    const title = normalizeGroupTitle(this.renameValue_);

    this.fire('usage');
    ++this.refreshSeq_;
    const uuid = toMojoUuid(group.id);
    if (uuid) {
      this.handler_.renameTabGroup(uuid, title);
    }
    this.tabGroups = this.tabGroups.map(
        item => item.id === group.id ? {...item, title} : item);
    getAnnouncerInstance().announce(
        this.i18n('modulesTabGroupsWidgetRenamedAnnouncement', title));

    const dialog =
        this.shadowRoot.querySelector<CrDialogElement>('#renameDialog');
    dialog?.close();
    this.renameGroup_ = null;
  }

  protected onRenameDialogClose_(e: Event) {
    if (!(e.currentTarget as CrDialogElement).open) {
      this.renameGroup_ = null;
    }
  }

  private deleteTabGroup_(group: TabGroup) {
    this.undoClosed_ = null;
    this.fire('usage');
    const uuid = toMojoUuid(group.id);
    if (uuid) {
      this.handler_.deleteTabGroup(uuid);
    }
    // Refresh immediately for synchronous deletions; if the group is still
    // present (a native confirmation dialog is open), refresh once on focus
    // return.
    void this.refreshTabGroups_().then(tabGroups => {
      if (tabGroups && this.isConnected &&
          tabGroups.some(item => item.id === group.id)) {
        this.scheduleDeleteFocusRefresh_();
      }
    });
  }

  // TODO(crbug.com/594405637): Replace window focus polling with a backend
  // SavedTabGroupModelObserver push.
  private scheduleDeleteFocusRefresh_() {
    this.clearPendingDeleteRefreshListener_();
    this.pendingDeleteRefreshListener_ = () => {
      this.clearPendingDeleteRefreshListener_();
      void this.refreshTabGroups_();
    };
    window.addEventListener('focus', this.pendingDeleteRefreshListener_);
  }

  private clearPendingDeleteRefreshListener_() {
    if (this.pendingDeleteRefreshListener_) {
      window.removeEventListener('focus', this.pendingDeleteRefreshListener_);
      this.pendingDeleteRefreshListener_ = null;
    }
  }

  /**
   * Fetches the latest groups and applies them. Resolves to the applied list,
   * or null if the response was empty or superseded by a newer refresh or an
   * optimistic local mutation.
   */
  private async refreshTabGroups_(): Promise<TabGroup[]|null> {
    const seq = ++this.refreshSeq_;
    const response = await this.handler_.getTabGroups();
    if (seq !== this.refreshSeq_ || !response || !response.tabGroups) {
      return null;
    }
    const tabGroups = response.tabGroups;
    this.tabGroups = tabGroups;
    this.showZeroState = response.showZeroState ||
        (this.widgetPlatformEnabled_ && tabGroups.length === 0);

    if (this.undoClosed_) {
      const undoId = this.undoClosed_.id;
      const closed = tabGroups.find(item => item.id === undoId);
      if (!closed || closed.isOpen) {
        const undoHadFocus = this.isFocusInUndoBanner_();
        this.undoClosed_ = null;
        if (undoHadFocus) {
          // Don't strand keyboard focus on the removed Undo banner.
          void this.updateComplete.then(() => this.focusWidgetRow_(undoId));
        }
      }
    }
    if (this.menuGroupId_ &&
        !tabGroups.some(item => item.id === this.menuGroupId_)) {
      this.shadowRoot.querySelector<CrActionMenuElement>('#rowActionMenu')
          ?.close();
      this.menuGroupId_ = null;
    }
    return tabGroups;
  }

  private updateGroupOpenState_(
      id: string, isOpen: boolean, isOpenInCurrentWindow: boolean,
      updateTime: string, moveToTopOfClosed: boolean = false) {
    const updated = this.tabGroups.map(item => {
      return item.id === id ? {
        ...item,
        isOpen,
        isOpenInCurrentWindow,
        updateTime,
      } :
                              item;
    });

    let openHere = updated.filter(item => item.isOpenInCurrentWindow);
    const openOther =
        updated.filter(item => item.isOpen && !item.isOpenInCurrentWindow);
    let closed = updated.filter(item => !item.isOpen);
    if (isOpenInCurrentWindow) {
      const target = openHere.find(item => item.id === id);
      if (target) {
        openHere = [target, ...openHere.filter(item => item.id !== id)];
      }
    }
    if (moveToTopOfClosed) {
      const target = closed.find(item => item.id === id);
      if (target) {
        closed = [target, ...closed.filter(item => item.id !== id)];
      }
    }
    this.tabGroups = [...openHere, ...openOther, ...closed];
  }

  private syncListObserver_() {
    const list = this.shadowRoot.querySelector<HTMLElement>('#widgetList');
    if (list === this.observedListEl_) {
      if (list) {
        this.scheduleRowFitMeasurement_();
      }
      return;
    }
    this.disconnectListObserver_();
    if (!list) {
      if (this.maxVisibleWidgetRows_ !== null) {
        this.scheduleRowFitMeasurement_();
      }
      return;
    }
    this.observedListEl_ = list;
    this.listResizeObserver_ = new ResizeObserver(() => {
      if (this.observedListEl_) {
        this.updateMaxVisibleWidgetRows_(this.observedListEl_);
      }
    });
    this.listResizeObserver_.observe(list);
  }

  private scheduleRowFitMeasurement_() {
    if (this.measureRafId_ !== null) {
      return;
    }
    this.measureRafId_ = requestAnimationFrame(() => {
      this.measureRafId_ = null;
      if (this.observedListEl_) {
        this.updateMaxVisibleWidgetRows_(this.observedListEl_);
      } else {
        this.maxVisibleWidgetRows_ = null;
      }
    });
  }

  private disconnectListObserver_() {
    if (this.measureRafId_ !== null) {
      cancelAnimationFrame(this.measureRafId_);
      this.measureRafId_ = null;
    }
    if (this.listResizeObserver_) {
      this.listResizeObserver_.disconnect();
      this.listResizeObserver_ = null;
    }
    this.observedListEl_ = null;
  }

  private updateMaxVisibleWidgetRows_(list: HTMLElement) {
    const availableHeight = list.clientHeight;
    if (availableHeight <= 0) {
      return;
    }
    const fitCount = Math.max(
        1,
        Math.floor(
            (availableHeight + WIDGET_ROW_GAP_PX) /
            (WIDGET_ROW_HEIGHT_PX + WIDGET_ROW_GAP_PX)));
    if (list.scrollHeight > availableHeight) {
      this.maxVisibleWidgetRows_ = fitCount;
    } else if (this.maxVisibleWidgetRows_ !== null) {
      this.maxVisibleWidgetRows_ =
          fitCount >= this.tabGroups.length ? null : fitCount;
    }
  }

  protected getLibraryAddIcon_(): string {
    return loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'tab_groups:library-add' :
        'tab_groups:create_new_tab_group-old';
  }

  protected getGroupIcon_(): string {
    return loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
        'tab_groups:group' :
        'tab_groups:shared_tab_group-old';
  }
}

export type ModuleElement = TabGroupsModuleElement;

declare global {
  interface HTMLElementTagNameMap {
    'ntp-tab-groups-module': TabGroupsModuleElement;
  }
}

customElements.define(TabGroupsModuleElement.is, TabGroupsModuleElement);

async function createElement(): Promise<TabGroupsModuleElement|null> {
  const {tabGroups, showZeroState} =
      await TabGroupsProxyImpl.getInstance().handler.getTabGroups();

  if (!tabGroups) {
    // Still within the dismissal time window--skip rendering module.
    return null;
  }

  const widgetPlatformEnabled =
      loadTimeData.getBoolean('widgetPlatformEnabled');
  if (!showZeroState && !widgetPlatformEnabled && tabGroups.length === 0) {
    // If zero-state is disabled and there are no groups, skip rendering module.
    return null;
  }

  const element = document.createElement('ntp-tab-groups-module');
  element.tabGroups = tabGroups;
  element.showZeroState =
      showZeroState || (widgetPlatformEnabled && tabGroups.length === 0);
  return element;
}

export const tabGroupsDescriptor: ModuleDescriptor = new ModuleDescriptor(
    /*id=*/ 'tab_groups', createElement);
