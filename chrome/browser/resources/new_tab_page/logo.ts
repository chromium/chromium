// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import './doodle_icons.html.js';

import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {assert} from 'chrome://resources/js/assert.js';
import {skColorToRgba} from 'chrome://resources/js/color_utils.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {SkColor} from 'chrome://resources/mojo/skia/public/mojom/skcolor.mojom-webui.js';
import type {Url} from 'chrome://resources/mojo/url/mojom/url.mojom-webui.js';

import {getCss} from './logo.css.js';
import {getHtml} from './logo.html.js';
import type {Doodle, DoodleShareChannel, ImageDoodle, PageHandlerInterface, Theme} from './new_tab_page.mojom-webui.js';
import {browserProxyFactory, DoodleImageType} from './new_tab_page.mojom-webui.js';
import {$$} from './utils.js';
import {WindowProxy} from './window_proxy.js';

const LogoElementBase = I18nMixinLit(CrLitElement);

// Shows the Google logo or a doodle if available.
export class LogoElement extends LogoElementBase {
  static get is() {
    return 'ntp-logo';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      /**
       * If true displays the Google logo single-colored.
       */
      singleColored: {
        reflect: true,
        type: Boolean,
      },

      /**
       * Used to determine if we should display a dark mode doodle.
       */
      theme: {type: Object},

      loaded_: {type: Boolean},
      doodle_: {type: Object},
      imageDoodle_: {type: Object},
      showLogo_: {type: Boolean},
      showDoodle_: {type: Boolean},
      showShareButton_: {type: Boolean},

      doodleBoxed_: {
        reflect: true,
        type: Boolean,
      },

      showTightDoodleBoxing_: {
        reflect: true,
        type: Boolean,
      },

      useGoogleLogo26_: {
        reflect: true,
        type: Boolean,
      },

      imageUrl_: {type: String},
      showAnimation_: {type: Boolean},
      showShareDialog_: {type: Boolean},
      imageDoodleTabIndex_: {type: Number},
    };
  }

  accessor singleColored: boolean = false;
  accessor theme: Theme|null = null;
  private accessor loaded_: boolean = false;
  protected accessor doodle_: Doodle|null = null;
  protected accessor imageDoodle_: ImageDoodle|null = null;
  protected accessor showLogo_: boolean = false;
  protected accessor showDoodle_: boolean = false;
  protected accessor showShareButton_: boolean = false;
  private accessor doodleBoxed_: boolean = false;
  protected accessor showTightDoodleBoxing_: boolean =
      loadTimeData.getBoolean('animatedDoodlesEnabled');
  protected accessor useGoogleLogo26_: boolean =
      loadTimeData.getBoolean('useGoogleLogo26');
  protected accessor imageUrl_: string = '';
  private accessor showAnimation_: boolean = false;
  protected accessor showShareDialog_: boolean = false;
  protected accessor imageDoodleTabIndex_: number = -1;
  protected readonly webuiRoundedIconsEnabled_: boolean =
      loadTimeData.getBoolean('webuiRoundedIconsEnabled');

  private pageHandler_: PageHandlerInterface;
  private imageClickParams_: string|null = null;
  private interactionLogUrl_: Url|null = null;
  private shareId_: string|null = null;

  constructor() {
    performance.mark('logo-creation-start');
    super();

    this.pageHandler_ = browserProxyFactory.getInstance().handler;
    this.pageHandler_.getDoodle().then(({doodle}) => {
      this.doodle_ = doodle;
      this.loaded_ = true;
      this.fire('doodle-loaded', doodle);
    });
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    this.imageDoodle_ = this.computeImageDoodle_();
    this.imageUrl_ = this.computeImageUrl_();
    this.showAnimation_ = this.computeShowAnimation_();
    this.showDoodle_ = this.computeShowDoodle_();
    this.showShareButton_ = this.computeShowShareButton_();
    if (!this.showShareButton_) {
      this.showShareDialog_ = false;
    }
    this.showLogo_ = this.computeShowLogo_();
    this.doodleBoxed_ = this.computeDoodleBoxed_();
    this.imageDoodleTabIndex_ = this.computeImageDoodleTabIndex_();
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    performance.measure('logo-creation', 'logo-creation-start');
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;

    if (changedPrivateProperties.has('imageDoodle_')) {
      this.onImageDoodleChange_();
    }
  }

  private onImageDoodleChange_() {
    if (this.imageDoodle_) {
      this.style.setProperty(
          '--ntp-logo-box-color',
          skColorToRgba(this.imageDoodle_.backgroundColor));
    } else {
      this.style.removeProperty('--ntp-logo-box-color');
    }
    // Users can enable/disable animated Doodles through accessibility settings,
    // therefore we need to keep the showAnimation_ property in sync.
    this.showAnimation_ = this.computeShowAnimation_();
    this.imageClickParams_ = null;
    this.interactionLogUrl_ = null;
    this.shareId_ = null;
  }

  private computeImageDoodle_(): ImageDoodle|null {
    return this.doodle_ && this.doodle_.image && this.theme &&
        (this.theme.isDark ? this.doodle_.image.dark :
                             this.doodle_.image.light) ||
        null;
  }

  private computeShowLogo_(): boolean {
    return this.loaded_ && !this.showDoodle_;
  }

  private computeShowDoodle_(): boolean {
    return !!this.imageDoodle_;
  }

  private computeShowShareButton_(): boolean {
    return !!this.imageDoodle_ && !!this.doodle_?.image?.shareUrl;
  }

  /**
   * @returns The NTP's background color or null if the NTP does not have
   * a single background color, e.g. when a background image is set.
   */
  private computeBackgroundColor_(): SkColor|null {
    if (!this.theme || !!this.theme.backgroundImage) {
      return null;
    }

    return this.theme.backgroundColor;
  }

  private computeDoodleBoxed_(): boolean {
    if (!this.imageDoodle_) {
      return false;
    }

    const backgroundColor = this.computeBackgroundColor_();
    return !backgroundColor ||
        this.imageDoodle_.backgroundColor.value !== backgroundColor.value;
  }

  /**
   * Called when a simple or animated doodle was clicked. Starts animation if
   * clicking preview image of animated doodle. Otherwise, opens
   * doodle-associated URL in new tab/window.
   */
  protected onImageClick_() {
    if ($$<HTMLElement>(this, '#imageContainer')!.tabIndex < 0) {
      return;
    }

    assert(this.doodle_!.image!.onClickUrl);
    this.pageHandler_.onDoodleImageClicked(
        this.showAnimation_ ? DoodleImageType.kAnimation :
                              DoodleImageType.kStatic,
        this.interactionLogUrl_);
    const onClickUrl = new URL(this.doodle_!.image!.onClickUrl);
    if (this.imageClickParams_) {
      for (const param of new URLSearchParams(this.imageClickParams_)) {
        onClickUrl.searchParams.append(param[0], param[1]);
      }
    }
    WindowProxy.getInstance().open(onClickUrl.toString());
  }

  protected onImageLoad_() {
    this.logImageRendered_(
        this.showAnimation_ ? DoodleImageType.kAnimation :
                              DoodleImageType.kStatic,
        this.imageDoodle_!.imageImpressionLogUrl);
  }

  private async logImageRendered_(type: DoodleImageType, logUrl: Url) {
    const {imageClickParams, interactionLogUrl, shareId} =
        await this.pageHandler_.onDoodleImageRendered(
            type, WindowProxy.getInstance().now(), logUrl);
    this.imageClickParams_ = imageClickParams;
    this.interactionLogUrl_ = interactionLogUrl;
    this.shareId_ = shareId;
  }

  protected onImageKeydown_(e: KeyboardEvent) {
    if ([' ', 'Enter'].includes(e.key)) {
      this.onImageClick_();
    }
  }

  protected onShare_(e: CustomEvent<DoodleShareChannel>) {
    const onClickUrl = this.doodle_?.image?.onClickUrl;
    if (!onClickUrl) {
      return;
    }
    const doodleId = new URL(onClickUrl).searchParams.get('ct');
    if (!doodleId) {
      return;
    }
    this.pageHandler_.onDoodleShared(e.detail, doodleId, this.shareId_);
  }

  private computeImageUrl_(): string {
    return this.imageDoodle_ ? this.imageDoodle_.imageUrl : '';
  }

  private computeShowAnimation_(): boolean {
    return !!this.imageDoodle_?.animationUrl;
  }

  protected async onShareButtonClick_(e: Event) {
    e.stopPropagation();
    // <ntp-doodle-share-dialog> may be defined in lazy_load.js, which may not
    // have been loaded yet if the share button is clicked right after the NTP
    // loads. Wait for it to load before stamping the dialog.
    await WindowProxy.getInstance().ensureLazyLoaded();
    if (!this.showShareButton_) {
      return;
    }
    this.showShareDialog_ = true;
  }

  protected onShareDialogClose_() {
    this.showShareDialog_ = false;
  }

  private computeImageDoodleTabIndex_(): number {
    return (this.doodle_?.image?.onClickUrl) ? 0 : -1;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-logo': LogoElement;
  }
}

customElements.define(LogoElement.is, LogoElement);
