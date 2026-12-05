// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './simple_action_menu.js';

import {WebUiListenerMixinLit} from '//resources/cr_elements/web_ui_listener_mixin_lit.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {ToolbarEvent} from '../content/read_anything_types.js';
import type {ShowAtConfigPrefs} from '../content/read_anything_types.js';
import {Colors} from '../read_anything_webui_enums.mojom-webui.js';

import {getHtml} from './color_menu.html.js';
import type {MenuStateItem, ToolbarMenu} from './menu_util.js';
import type {SimpleActionMenuElement} from './simple_action_menu.js';

export interface ColorMenuElement {
  $: {
    menu: SimpleActionMenuElement,
  };
}

const ColorMenuElementBase = WebUiListenerMixinLit(CrLitElement);

// Stores and propagates the data for the color theme menu.
export class ColorMenuElement extends ColorMenuElementBase implements
    ToolbarMenu {
  static get is() {
    return 'color-menu';
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      theme: {type: Number},
      nonModal: {type: Boolean},
      options_: {type: Array},
    };
  }

  accessor theme: Colors = Colors.kDefault;
  accessor nonModal: boolean = false;

  protected accessor options_: Array<MenuStateItem<Colors>> = [
    {
      title: loadTimeData.getString('defaultColorTitle'),
      icon: 'read-anything-20:default-theme-custom',
      data: Colors.kDefault,
    },
    {
      title: loadTimeData.getString('lightColorTitle'),
      icon: 'read-anything-20:light-theme-custom',
      data: Colors.kLight,
    },
    {
      title: loadTimeData.getString('darkColorTitle'),
      icon: 'read-anything-20:dark-theme-custom',
      data: Colors.kDark,
    },
    {
      title: loadTimeData.getString('yellowColorTitle'),
      icon: 'read-anything-20:yellow-theme-custom',
      data: Colors.kYellow,
    },
    {
      title: loadTimeData.getString('blueColorTitle'),
      icon: 'read-anything-20:blue-theme-custom',
      data: Colors.kBlue,
    },
    {
      title: loadTimeData.getString('highContrastColorTitle'),
      icon: 'read-anything-20:high-contrast-theme-custom',
      data: Colors.kHighContrast,
    },
    {
      title: loadTimeData.getString('lowContrastLightColorTitle'),
      icon: 'read-anything-20:low-contrast-light-theme-custom',
      data: Colors.kLowContrastLight,
    },
    {
      title: loadTimeData.getString('lowContrastDarkColorTitle'),
      icon: 'read-anything-20:low-contrast-dark-theme-custom',
      data: Colors.kLowContrastDark,
    },
  ];

  open(anchor: HTMLElement, showAtConfig?: ShowAtConfigPrefs) {
    this.$.menu.open(anchor, showAtConfig);
  }

  close() {
    this.$.menu.close();
  }

  protected onThemeChange_() {
    this.fire(ToolbarEvent.CLOSE_ALL_MENUS);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'color-menu': ColorMenuElement;
  }
}

customElements.define(ColorMenuElement.is, ColorMenuElement);
