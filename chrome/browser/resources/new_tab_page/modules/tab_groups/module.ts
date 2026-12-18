// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_auto_img/cr_auto_img.js';
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import '/strings.m.js';
import '../info_dialog.js';
import '../module_header.js';
import './icons.html.js';
import './icon_container.js';

import {MojoPluralStringProxy} from 'chrome://resources/cr_components/search/mojo_plural_string_proxy.js';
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
  }

  override async updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    if (this.widgetPlatformEnabled_ &&
        (!this.observedListEl_ || changedProperties.has('tabGroups') ||
         changedProperties.has('showZeroState'))) {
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
    this.fire('usage');
    recordSmallCount('NewTabPage.TabGroups.ClickTabGroupIndex', index);
    this.handler_.openTabGroup(id);

    if (this.widgetPlatformEnabled_) {
      const group = this.tabGroups.find(item => item.id === id);
      if (group && !group.isOpen) {
        const updated = this.tabGroups.map(
            item => item.id === id ? {
              ...item,
              isOpen: true,
              isOpenInCurrentWindow: true,
              updateTime: this.i18n('modulesTabGroupsRecentlyUsed'),
            } :
                                     item);
        const target = updated.find(item => item.id === id)!;
        const openHere = [
          target,
          ...updated.filter(
              item => item.isOpenInCurrentWindow && item.id !== id),
        ];
        const openOther =
            updated.filter(item => item.isOpen && !item.isOpenInCurrentWindow);
        const closed = updated.filter(item => !item.isOpen);
        this.tabGroups = [...openHere, ...openOther, ...closed];
      }
    }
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
