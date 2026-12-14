// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './grouped_action_menu.js';

import {WebUiListenerMixinLit} from '//resources/cr_elements/web_ui_listener_mixin_lit.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';

import type {VisualBrowserProxy} from '../app/visual_browser_proxy.js';
import {VisualBrowserProxyImpl} from '../app/visual_browser_proxy.js';
import {LineFocusMovement, LineFocusStyle, ToolbarEvent} from '../content/read_anything_types.js';
import type {ShowAtConfigPrefs} from '../content/read_anything_types.js';

import type {GroupedActionMenuElement} from './grouped_action_menu.js';
import {getHtml} from './line_focus_menu.html.js';
import {SettingsItemType} from './menu_util.js';
import type {MenuGroup, MenuStateItem, ToolbarMenu} from './menu_util.js';

export const LINE_FOCUS_FEATURE_NAME = 'ReadAnythingLineFocus';

export interface LineFocusMenuElement {
  $: {
    menu: GroupedActionMenuElement,
  };
}

const LineFocusMenuElementBase = WebUiListenerMixinLit(CrLitElement);

// Stores and propagates the data for the tools menu (line focus and translate).
// TODO(crbug.com/596132896): Rename this file and class from line focus to
// tools.
export class LineFocusMenuElement extends LineFocusMenuElementBase implements
    ToolbarMenu {
  static get is() {
    return 'line-focus-menu';
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      nonModal: {type: Boolean},
      lineFocusStyle: {type: Object},
      lineFocusEnabled: {type: Boolean},
      lineFocusMovement: {type: Number},
      canTranslate: {type: Boolean},
      groups_: {type: Array},
    };
  }

  accessor nonModal: boolean = false;
  accessor lineFocusStyle: LineFocusStyle|null = null;
  accessor lineFocusEnabled: boolean = false;
  accessor lineFocusMovement: LineFocusMovement|null = null;
  accessor canTranslate: boolean = false;

  proxy: Object|undefined;

  private visualBrowserProxy_: VisualBrowserProxy =
      VisualBrowserProxyImpl.getInstance();

  private toggleOptions_: Array<MenuStateItem<boolean>> = [
    {
      title: loadTimeData.getString('lineFocusOffTitle'),
      data: false,
    },
    {
      title: loadTimeData.getString('lineFocusOnTitle'),
      data: true,
    },
  ];

  private styleOptions_: Array<MenuStateItem<LineFocusStyle>> = [
    {
      title: loadTimeData.getString('lineFocusUnderlineTitle'),
      data: LineFocusStyle.UNDERLINE,
    },
    {
      title: loadTimeData.getString('lineFocusOneLineTitle'),
      data: LineFocusStyle.SMALL_WINDOW,
    },
    {
      title: loadTimeData.getString('lineFocusThreeLineTitle'),
      data: LineFocusStyle.MEDIUM_WINDOW,
    },
    {
      title: loadTimeData.getString('lineFocusFiveLineTitle'),
      data: LineFocusStyle.LARGE_WINDOW,
    },
  ];

  private movementOptions_: Array<MenuStateItem<LineFocusMovement>> = [
    {
      title: loadTimeData.getString('lineFocusStaticTitle'),
      data: LineFocusMovement.STATIC,
    },
    {
      title: loadTimeData.getString('lineFocusCursorLineTitle'),
      data: LineFocusMovement.CURSOR,
    },
  ];

  private get translateGroup_(): MenuGroup<undefined> {
    return {
      items: [
        {
          title: loadTimeData.getString('translateLabel'),
          icon: 'read-anything:g-translate',
          data: undefined,
          itemType: SettingsItemType.ACTION,
          eventName: ToolbarEvent.TRANSLATION_REQUESTED,
          disabled: !this.canTranslate,
        },
      ],
    };
  }

  private get toggleGroup_(): MenuGroup<boolean> {
    return {
      header: {
        title: loadTimeData.getString('lineFocusLabel'),
        shortcut: loadTimeData.getString('lineFocusShortcutLabel'),
        separator: this.isTranslateVisible_(),
      },
      items: this.toggleOptions_,
      eventName: ToolbarEvent.LINE_FOCUS_TOGGLE,
      selectedValue: this.lineFocusEnabled,
    };
  }

  private get styleGroup_(): MenuGroup<LineFocusStyle> {
    return {
      header: {
        title: loadTimeData.getString('lineFocusStyleHeading'),
        separator: true,
      },
      items: this.styleOptions_,
      eventName: ToolbarEvent.LINE_FOCUS_STYLE,
      selectedValue: this.lineFocusStyle ?? undefined,
    };
  }

  private get movementGroup_(): MenuGroup<LineFocusMovement> {
    return {
      header: {
        title: loadTimeData.getString('lineFocusMovementHeading'),
        separator: true,
      },
      items: this.movementOptions_,
      eventName: ToolbarEvent.LINE_FOCUS_MOVEMENT,
      selectedValue: this.lineFocusMovement ?? undefined,
    };
  }

  protected accessor groups_:
      Array<MenuGroup<LineFocusStyle|LineFocusMovement|boolean|undefined>> = [];

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('lineFocusEnabled') ||
        changedProperties.has('lineFocusStyle') ||
        changedProperties.has('lineFocusMovement') ||
        changedProperties.has('canTranslate')) {
      this.computeGroups_();
    }
  }

  private isTranslateVisible_(): boolean {
    return this.visualBrowserProxy_.isReadAnythingImprovedUiEnabled() &&
        this.visualBrowserProxy_.isReadAnythingTranslationEnabled();
  }

  private computeGroups_() {
    const groups:
        Array<MenuGroup<LineFocusStyle|LineFocusMovement|boolean|undefined>> =
            [];

    if (this.isTranslateVisible_()) {
      groups.push(this.translateGroup_);
    }

    groups.push(this.toggleGroup_);

    if (!this.visualBrowserProxy_.isReadAnythingImprovedUiEnabled() ||
        this.lineFocusEnabled) {
      groups.push(this.styleGroup_, this.movementGroup_);
    }

    this.groups_ = groups;
  }

  protected onTranslationRequested_() {
    this.close();
    this.fire(ToolbarEvent.CLOSE_ALL_MENUS);
  }

  protected getMenuLabel_(): string {
    return loadTimeData.getString(
        this.visualBrowserProxy_.isReadAnythingImprovedUiEnabled() ?
            'toolsLabel' :
            'lineFocusLabel');
  }

  open(anchor: HTMLElement, showAtConfig?: ShowAtConfigPrefs) {
    this.$.menu.open(anchor, showAtConfig);
  }

  close() {
    this.$.menu.close();
  }

}

declare global {
  interface HTMLElementTagNameMap {
    'line-focus-menu': LineFocusMenuElement;
  }
}

customElements.define(LineFocusMenuElement.is, LineFocusMenuElement);
