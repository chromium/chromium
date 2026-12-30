// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';

import {I18nMixinLit} from '//resources/cr_elements/i18n_mixin_lit.js';
import {assert} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {recordBoolean, recordEnumerationValue} from './common.js';
import {getCss} from './threads_rail.css.js';
import {getHtml} from './threads_rail.html.js';
import {WindowProxy} from './window_proxy.js';

// LINT.IfChange(NTPThreadsRailAction)
/**
 * User actions on the threads rail. This enum must match the numbering for
 * NTPThreadsRailAction in enums.xml. These values are persisted to logs.
 * Entries should not be renumbered, removed or reused.
 */
export enum ThreadsRailAction {
  // 0 was legacy "Show history clicked" (obsolete).
  EXPAND_RAIL_ITEM_CLICKED = 1,
  FOCUS_REALBOX_AIM_ITEM_CLICKED = 2,
  NAVIGATE_ITEM_CLICKED = 3,
  LOGO_CLICKED = 4,
  RAIL_BACKGROUND_CLICKED = 5,
  UNSPECIFIED_NAVIGATE_ITEM_CLICKED = 6,
  FALLBACK_NAVIGATE_ITEM_CLICKED = 7,
  MAX_VALUE = FALLBACK_NAVIGATE_ITEM_CLICKED,
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/new_tab_page/enums.xml:NTPThreadsRailAction)

export function recordThreadsRailAction(action: ThreadsRailAction) {
  recordEnumerationValue(
      'NewTabPage.ThreadsRail.Action', action, ThreadsRailAction.MAX_VALUE + 1);
}

/**
 * Enum matching `omnibox::LhsRailConfig::ClickAction::ClientAction` in
 * `third_party/omnibox_proto/lhs_rail_config.proto`.
 */
export enum LhsClientAction {
  UNSPECIFIED = 0,
  NAVIGATE = 1,
  EXPAND_RAIL = 2,
  FOCUS_REALBOX_AIM = 3,
}

/**
 * Enum matching `omnibox::LhsRailConfig::LhsItem::IconRenderMode` in
 * `third_party/omnibox_proto/lhs_rail_config.proto`.
 */
export enum LhsIconRenderMode {
  UNSPECIFIED = 0,
  MONOCHROME = 1,
  MULTICOLOR = 2,
}

/**
 * Enum matching `omnibox::LhsRailConfig::LhsItem::Placement` in
 * `third_party/omnibox_proto/lhs_rail_config.proto`.
 */
export enum LhsItemPlacement {
  UNSPECIFIED = 0,
  RAIL = 1,
  BRANDMARK_HOVER = 2,
}

export interface LhsRailItem {
  iconSvg: string;
  darkIconSvg?: string;
  // May hold an unrecognized future server proto value beyond
  // `LhsIconRenderMode`. Omitted or unrecognized values default to
  // `MONOCHROME`.
  iconRenderMode?: LhsIconRenderMode|number;
  name: string;
  // May hold an unrecognized future server proto value beyond
  // `LhsClientAction`.
  clientAction: LhsClientAction|number;
  targetUrl?: string;
  // May hold an unrecognized future server proto value beyond
  // `LhsItemPlacement`. Omitted or unrecognized values default to `RAIL`.
  placement?: LhsItemPlacement|number;
}

export interface LhsRailConfig {
  items?: LhsRailItem[];
  // Number of placeholder menu item rows in the expanded LHS ghost loader.
  // Always set and sanitized (positive and clamped) by ntp_load_time_data.cc.
  ghostLoaderMenuItemCount: number;
}

export function isMulticolorLhsRailItem(item: LhsRailItem): boolean {
  return item.iconRenderMode === LhsIconRenderMode.MULTICOLOR;
}

/**
 * Returns the inline CSS declaration for `item`'s icon:
 * - `background-image: ...;` when `isMulticolorLhsRailItem(item)` is true
 *   (caller must size/center the background and suppress monochrome masking),
 * - `--cr-icon-image: ...;` otherwise (for mask-based monochrome rendering).
 * Selects `darkIconSvg` when `isDark` is true and falls back to `iconSvg`.
 */
export function getLhsRailItemIconStyle(
    item: LhsRailItem, isDark: boolean = false): string {
  const svg = (isDark && item.darkIconSvg) ? item.darkIconSvg : item.iconSvg;
  if (!svg) {
    return '';
  }
  const url =
      `url("data:image/svg+xml;charset=utf-8,${encodeURIComponent(svg)}")`;
  return isMulticolorLhsRailItem(item) ? `background-image: ${url};` :
                                         `--cr-icon-image: ${url};`;
}

export function dispatchLhsRailItemClick(
    host: CrLitElement,
    item: LhsRailItem,
    e: MouseEvent,
    navigate: (url: string) => void = url =>
        WindowProxy.getInstance().navigate(url),
    ): void {
  switch (item.clientAction) {
    case LhsClientAction.EXPAND_RAIL:
      recordThreadsRailAction(ThreadsRailAction.EXPAND_RAIL_ITEM_CLICKED);
      host.fire('expand-rail', e);
      return;
    case LhsClientAction.FOCUS_REALBOX_AIM:
      recordThreadsRailAction(ThreadsRailAction.FOCUS_REALBOX_AIM_ITEM_CLICKED);
      host.fire('open-composebox');
      return;
    case LhsClientAction.NAVIGATE:
      if (item.targetUrl) {
        recordThreadsRailAction(ThreadsRailAction.NAVIGATE_ITEM_CLICKED);
        navigate(item.targetUrl);
      }
      return;
    case LhsClientAction.UNSPECIFIED:
      if (item.targetUrl) {
        recordThreadsRailAction(
            ThreadsRailAction.UNSPECIFIED_NAVIGATE_ITEM_CLICKED);
        navigate(item.targetUrl);
      }
      return;
    default:
      if (item.targetUrl) {
        recordThreadsRailAction(
            ThreadsRailAction.FALLBACK_NAVIGATE_ITEM_CLICKED);
        navigate(item.targetUrl);
      }
      return;
  }
}

const ThreadsRailElementBase = I18nMixinLit(CrLitElement);

/**
 * The element for displaying the AI Mode threads rail.
 */
export class ThreadsRailElement extends ThreadsRailElementBase {
  static get is() {
    return 'cr-threads-rail';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      hideLogo: {type: Boolean},
      isDark: {type: Boolean},
    };
  }

  accessor hideLogo: boolean = false;
  accessor isDark: boolean = false;

  private readonly config_: LhsRailConfig =
      loadTimeData.getValue('lhsRailConfig');

  override connectedCallback() {
    super.connectedCallback();
    recordBoolean('NewTabPage.ThreadsRail.Shown', true);
  }

  focusItemWithAction(clientAction: LhsClientAction, focusVisible?: boolean):
      void {
    const index =
        this.getItems_().findIndex(item => item.clientAction === clientAction);
    this.shadowRoot
        .querySelector<HTMLElement>(`#iconsContainer [data-index="${index}"]`)
        ?.focus({preventScroll: true, focusVisible});
  }

  // When `hideLogo` is set, the persistent brandmark overlay owns the first
  // `BRANDMARK_HOVER` item so omit it from `#iconsContainer`.
  protected getItems_(): LhsRailItem[] {
    const items = this.config_.items ?? [];
    if (!this.hideLogo) {
      return items;
    }
    const hoverIndex = items.findIndex(
        item => item.placement === LhsItemPlacement.BRANDMARK_HOVER);
    return hoverIndex >= 0 ? items.filter((_, index) => index !== hoverIndex) :
                             items;
  }

  protected isMulticolorItem_(item: LhsRailItem): boolean {
    return isMulticolorLhsRailItem(item);
  }

  protected getIconStyle_(item: LhsRailItem): string {
    return getLhsRailItemIconStyle(item, this.isDark);
  }

  protected onRailClick_(e: Event): void {
    if (e.target !== e.currentTarget) {
      e.stopPropagation();
      return;
    }
    recordThreadsRailAction(ThreadsRailAction.RAIL_BACKGROUND_CLICKED);
  }

  protected onItemClick_(e: MouseEvent): void {
    const index = Number((e.currentTarget as HTMLElement).dataset['index']);
    const item = this.getItems_()[index];
    if (!item) {
      return;
    }
    dispatchLhsRailItemClick(this, item, e);
  }

  protected onLogoClick_(): void {
    const googleBaseUrl = loadTimeData.getString('googleBaseUrl');
    assert(googleBaseUrl);
    recordThreadsRailAction(ThreadsRailAction.LOGO_CLICKED);
    WindowProxy.getInstance().navigate(googleBaseUrl);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'cr-threads-rail': ThreadsRailElement;
  }
}

customElements.define(ThreadsRailElement.is, ThreadsRailElement);
