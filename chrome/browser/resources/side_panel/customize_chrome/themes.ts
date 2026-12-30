// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://customize-chrome-side-panel.top-chrome/shared/sp_heading.js';
import 'chrome://resources/cr_elements/cr_auto_img/cr_auto_img.js';
import 'chrome://resources/cr_elements/cr_grid/cr_grid.js';
import 'chrome://resources/cr_elements/cr_toggle/cr_toggle.js';
import 'chrome://resources/cr_elements/cr_tooltip/cr_tooltip.js';
import './check_mark_wrapper.js';
import '/strings.m.js';

import type {SpHeadingElement} from 'chrome://customize-chrome-side-panel.top-chrome/shared/sp_heading.js';
import {HelpBubbleMixinLit} from 'chrome://resources/cr_components/help_bubble/help_bubble_mixin_lit.js';
import type {CrToggleElement} from 'chrome://resources/cr_elements/cr_toggle/cr_toggle.js';
import type {CrTooltipElement} from 'chrome://resources/cr_elements/cr_tooltip/cr_tooltip.js';
import {assert} from 'chrome://resources/js/assert.js';
import {FocusOutlineManager} from 'chrome://resources/js/focus_outline_manager.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {CustomizeChromeAction, NtpImageType, recordCustomizeChromeAction, recordCustomizeChromeImageError} from './common.js';
import type {BackgroundCollection, BrowserProxy, CollectionImage, Theme} from './customize_chrome.mojom-webui.js';
import {browserProxyFactory} from './customize_chrome.mojom-webui.js';
import {getCss} from './themes.css.js';
import {getHtml} from './themes.html.js';
import {WindowProxy} from './window_proxy.js';

export const CHROME_THEME_ELEMENT_ID =
    'CustomizeChromeUI::kChromeThemeElementId';
export const CHROME_THEME_BACK_ELEMENT_ID =
    'CustomizeChromeUI::kChromeThemeBackElementId';

const ThemesElementBase = HelpBubbleMixinLit(CrLitElement);

export interface ThemesElement {
  $: {
    refreshDailyToggle: CrToggleElement,
    heading: SpHeadingElement,
    themeTooltip: CrTooltipElement,
  };
}

export class ThemesElement extends ThemesElementBase {
  static get is() {
    return 'customize-chrome-themes';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      hideHeading: {type: Boolean},
      selectedCollection: {type: Object},
      header_: {type: String},
      isRefreshToggleChecked_: {type: Boolean},
      theme_: {type: Object},
      themes_: {type: Array},
    };
  }

  // Whether the side panel header shows the heading and the back button of
  // this page instead. The heading is hidden, not removed, because
  // `firstUpdated()` registers a help bubble on its back button.
  accessor hideHeading: boolean = false;
  accessor selectedCollection: BackgroundCollection|null = null;

  protected accessor header_: string = '';
  private readonly imageErrorDetectionEnabled_: boolean =
      loadTimeData.getBoolean('imageErrorDetectionEnabled');
  // Whether clicking anywhere in the "Refresh daily" row toggles it. Screen
  // readers then skip its title, which is also the name of the toggle.
  protected readonly refreshDailyRowClickable_: boolean =
      loadTimeData.getBoolean('themeToggleRowsClickable');
  protected accessor isRefreshToggleChecked_: boolean = false;
  private accessor theme_: Theme|undefined;
  protected accessor themes_: CollectionImage[] = [];

  private apiProxy_: BrowserProxy = browserProxyFactory.getInstance();
  private previewImageLoadStartEpoch_: number = -1;
  private setThemeListenerId_: number|null = null;

  override connectedCallback() {
    super.connectedCallback();
    this.setThemeListenerId_ =
        this.apiProxy_.callbackRouter.setTheme.addListener(theme => {
          this.theme_ = theme;
        });
    this.apiProxy_.handler.updateTheme();
    FocusOutlineManager.forDocument(document);
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    assert(this.setThemeListenerId_);
    this.apiProxy_.callbackRouter.removeListener(this.setThemeListenerId_);
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('selectedCollection')) {
      this.onCollectionChange_();
    }

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;

    if (changedPrivateProperties.has('theme_') ||
        changedProperties.has('selectedCollection')) {
      this.isRefreshToggleChecked_ = this.computeIsRefreshToggleChecked_();
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.registerHelpBubble(
        CHROME_THEME_BACK_ELEMENT_ID, this.$.heading.getBackButton());
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;

    if (changedPrivateProperties.has('themes_') && this.themes_.length > 0) {
      this.onThemesRendered_();
    }
  }

  focusOnBackButton() {
    this.$.heading.getBackButton().focus();
  }

  private onThemesRendered_() {
    const firstTile = this.shadowRoot.querySelector('.tile.theme');
    if (firstTile) {
      this.registerHelpBubble(CHROME_THEME_ELEMENT_ID, firstTile);
    }
  }

  protected shouldShowTheme_(itemLoaded: boolean) {
    return !this.imageErrorDetectionEnabled_ || itemLoaded;
  }

  protected onPreviewImageLoad_(e: Event) {
    if (!(e.currentTarget as HTMLElement).isConnected) {
      return;
    }
    if (this.imageErrorDetectionEnabled_) {
      const index = Number((e.currentTarget as HTMLElement).dataset['index']);
      assert(this.themes_[index]);
      this.themes_[index].imageVerified = true;
      this.requestUpdate();
    }

    chrome.metricsPrivate.recordValue(
        {
          metricName: 'NewTabPage.Images.ShownTime.ThemePreviewImage',
          type: chrome.metricsPrivate.MetricTypeType.HISTOGRAM_LOG,
          min: 1,
          max: 60000,  // 60 seconds.
          buckets: 100,
        },
        Math.floor(
            WindowProxy.getInstance().now() -
            this.previewImageLoadStartEpoch_));
  }

  protected onPreviewImageError_(e: Event) {
    if (!(e.currentTarget as HTMLElement).isConnected) {
      return;
    }
    if (this.imageErrorDetectionEnabled_) {
      recordCustomizeChromeImageError(NtpImageType.BACKGROUND_IMAGE);
    }
  }

  private onCollectionChange_() {
    this.header_ = '';
    this.themes_ = [];
    if (this.selectedCollection) {
      this.previewImageLoadStartEpoch_ = WindowProxy.getInstance().now();
      this.apiProxy_.handler.getBackgroundImages(this.selectedCollection.id)
          .then(({images}) => {
            this.themes_ = images;
          });
      this.header_ = this.selectedCollection.label;
    }
  }

  protected onBackButtonClick_() {
    this.dispatchEvent(new Event('back-click'));
  }

  protected onThemeClick_(e: Event) {
    const index = Number((e.currentTarget as HTMLElement).dataset['index']);
    const theme = this.themes_[index]!;

    recordCustomizeChromeAction(
        CustomizeChromeAction.FIRST_PARTY_COLLECTION_THEME_SELECTED);
    const {
      attribution1,
      attribution2,
      attributionUrl,
      imageUrl,
      previewImageUrl,
      collectionId,
    } = theme;
    this.apiProxy_.handler.setBackgroundImage(
        attribution1, attribution2, attributionUrl, imageUrl, previewImageUrl,
        collectionId);
  }

  private computeIsRefreshToggleChecked_(): boolean {
    if (!this.selectedCollection) {
      return false;
    }
    return !!this.theme_ && !!this.theme_.backgroundImage &&
        this.theme_.backgroundImage.dailyRefreshEnabled &&
        this.selectedCollection.id === this.theme_.backgroundImage.collectionId;
  }

  private setRefreshDaily_(enabled: boolean) {
    this.apiProxy_.handler.setDailyRefreshCollectionId(
        enabled ? this.selectedCollection!.id : '');
  }

  protected onRefreshDailyToggleChange_(e: CustomEvent<boolean>) {
    this.setRefreshDaily_(e.detail);
  }

  // Does not call click() on the toggle, which ignores it after a drag.
  protected onRefreshDailyToggleContainerClick_() {
    const toggle = this.$.refreshDailyToggle;
    toggle.checked = !toggle.checked;
    this.setRefreshDaily_(toggle.checked);
  }

  protected isThemeSelected_(url: string): boolean {
    return !!this.theme_ && !this.theme_.thirdPartyThemeInfo &&
        !!this.theme_.backgroundImage &&
        this.theme_?.backgroundImage.url === url &&
        !this.isRefreshToggleChecked_;
  }

  protected onThemeFocus_(e: Event) {
    if (!(e.target as HTMLElement).matches(':focus-visible')) {
      return;
    }
    const tile = e.currentTarget as HTMLElement;
    const index = Number(tile.dataset['index']);
    const theme = this.themes_[index];
    if (!theme) {
      return;
    }
    this.$.themeTooltip.textContent = theme.attribution1;
    this.$.themeTooltip.target = tile;
    this.$.themeTooltip.show();
  }

  protected onThemeBlur_() {
    this.$.themeTooltip.hide();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'customize-chrome-themes': ThemesElement;
  }
}

customElements.define(ThemesElement.is, ThemesElement);
