// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview
 * 'page-content-page' is the Page content section of the
 * accessibility settings page when SettingsRefresh2026 is enabled.
 */
import 'chrome://resources/cr_elements/cr_link_row/cr_link_row.js';
import '../controls/settings_dropdown_menu.js';
// <if expr="not is_chromeos">
import '../controls/settings_toggle_button.js';
// </if>
import '../settings_page/settings_section.js';

import {PrefService} from '/shared/settings/prefs2/pref_service.js';
import {PrefServiceObserverMixinLit} from '/shared/settings/prefs2/pref_service_observer_mixin_lit.js';
import type {CrLinkRowElement} from 'chrome://resources/cr_elements/cr_link_row/cr_link_row.js';
import {focusWithoutInk} from 'chrome://resources/js/focus_without_ink.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {AppearanceBrowserProxy} from '../appearance_page/appearance_browser_proxy.js';
import {AppearanceBrowserProxyImpl} from '../appearance_page/appearance_browser_proxy.js';
import type {DropdownMenuOptionList, SettingsDropdownMenuElement} from '../controls/settings_dropdown_menu.js';
import {loadTimeData} from '../i18n_setup.js';
// <if expr="not is_chromeos">
import {PageColors} from '../page_colors.mojom-webui.js';
// </if>
import {pageVisibility} from '../page_visibility.js';
import {routes} from '../route.js';
import {Router} from '../router.js';

import {getCss} from './page_content_page.css.js';
import {getHtml} from './page_content_page.html.js';

/**
 * This is the absolute difference maintained between standard and
 * fixed-width font sizes. http://crbug.com/40608310.
 */
const SIZE_DIFFERENCE_FIXED_STANDARD: number = 3;

// <if expr="not is_chromeos">
/**
 * The values that actually force a theme onto web content. For the other
 * values the web theme follows the operating system, so the "only on increased
 * contrast" toggle has nothing to act on.
 */
const PAGE_COLORS_THEMES: PageColors[] = [
  PageColors.kDusk,
  PageColors.kDesert,
  PageColors.kNightSky,
  PageColors.kAquatic,
  PageColors.kWhite,
];
// </if>

const PageContentPageElementBase = PrefServiceObserverMixinLit(CrLitElement);

export interface PageContentPageElement {
  $: {
    customizeFonts: CrLinkRowElement,
    defaultFontSize: SettingsDropdownMenuElement,
    zoomLevel: HTMLSelectElement,
  };
}

export class PageContentPageElement extends PageContentPageElementBase {
  static get is() {
    return 'page-content-page';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      defaultZoom_: {type: Number},
      // <if expr="not is_chromeos">
      isPageColorsThemeSelected_: {type: Boolean},
      // </if>
    };
  }

  protected accessor defaultZoom_: number = 1.0;
  // <if expr="not is_chromeos">
  protected accessor isPageColorsThemeSelected_: boolean = false;
  // </if>

  protected readonly fontSizeOptions_: DropdownMenuOptionList = [
    {value: 9, name: loadTimeData.getString('verySmall')},
    {value: 12, name: loadTimeData.getString('small')},
    {value: 16, name: loadTimeData.getString('medium')},
    {value: 20, name: loadTimeData.getString('large')},
    {value: 24, name: loadTimeData.getString('veryLarge')},
  ];
  protected readonly pageZoomLevels_: number[] =
      JSON.parse(loadTimeData.getString('presetZoomFactors'));
  protected readonly showPageZoom_: boolean =
      pageVisibility?.appearance !== false &&
      (typeof pageVisibility?.appearance !== 'object' ||
       pageVisibility.appearance.pageZoom !== false);
  // <if expr="not is_chromeos">
  protected readonly pageColorsOptions_: DropdownMenuOptionList = [
    {
      value: PageColors.kNoPreference,
      name: loadTimeData.getString('pageColorsOptionNoPreference'),
    },
    {
      value: PageColors.kOff,
      name: loadTimeData.getString('pageColorsOptionOff'),
    },
    {
      value: PageColors.kDusk,
      name: loadTimeData.getString('pageColorsOptionDusk'),
    },
    {
      value: PageColors.kDesert,
      name: loadTimeData.getString('pageColorsOptionDesert'),
    },
    {
      value: PageColors.kNightSky,
      name: loadTimeData.getString('pageColorsOptionNightSky'),
    },
    {
      value: PageColors.kAquatic,
      name: loadTimeData.getString('pageColorsOptionAquatic'),
    },
    {
      value: PageColors.kWhite,
      name: loadTimeData.getString('pageColorsOptionWhite'),
    },
  ];
  protected readonly showPageColors_: boolean =
      loadTimeData.getBoolean('pageColorsSettingsEnabled');
  // </if>

  private appearanceBrowserProxy_: AppearanceBrowserProxy =
      AppearanceBrowserProxyImpl.getInstance();

  override connectedCallback() {
    super.connectedCallback();

    this.appearanceBrowserProxy_.getDefaultZoom().then(zoom => {
      this.defaultZoom_ = zoom;
    });

    // <if expr="not is_chromeos">
    if (this.showPageColors_) {
      this.addPrefObserver<PageColors>(
          'settings.a11y.requested_page_colors', pref => {
            this.isPageColorsThemeSelected_ =
                PAGE_COLORS_THEMES.includes(pref.value);
          });
    }
    // </if>
  }

  focusCustomizeFonts() {
    focusWithoutInk(this.$.customizeFonts);
  }

  protected formatZoom_(zoom: number): number {
    return Math.round(zoom * 100);
  }

  protected onCustomizeFontsClick_() {
    Router.getInstance().navigateTo(routes.FONTS);
  }

  protected onDefaultFontSizeSettingsControlChange_() {
    const fontSize = Number(this.$.defaultFontSize.getSelectedValue());
    PrefService.getInstance().setPrefValue(
        'webkit.webprefs.default_fixed_font_size',
        fontSize - SIZE_DIFFERENCE_FIXED_STANDARD);
  }

  protected onZoomLevelChange_() {
    chrome.settingsPrivate.setDefaultZoom(parseFloat(this.$.zoomLevel.value));
  }

  protected zoomValuesEqual_(zoom1: number, zoom2: number): boolean {
    return Math.abs(zoom1 - zoom2) <= 0.001;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'page-content-page': PageContentPageElement;
  }
}

customElements.define(PageContentPageElement.is, PageContentPageElement);
