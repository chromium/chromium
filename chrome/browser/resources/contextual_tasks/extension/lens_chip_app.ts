// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/icons.html.js';

import type {ExtensionPageHandlerInterface} from 'chrome://contextual-tasks/contextual_tasks.mojom-webui.js';
import {ExtensionBrowserProxyImpl} from 'chrome://contextual-tasks/contextual_tasks_browser_proxy.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {CSSResultGroup, PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {Url} from 'chrome://resources/mojo/url/mojom/url.mojom-webui.js';

import {applyDebugUiBorders} from './debug_ui_borders.js';
import {getCss} from './lens_chip_app.css.js';
import {getHtml} from './lens_chip_app.html.js';

// Thresholds matching Search Web's image_aspect_ratio.ts:
// portrait (< 0.833), square ([0.833, 1.167]), landscape (> 1.167).
export const PORTRAIT_ASPECT_RATIO_THRESHOLD = 0.833;
export const LANDSCAPE_ASPECT_RATIO_THRESHOLD = 1.167;

// Rendered tile geometry per bucket under `?aspect_ratio=bucketed`:
// - 'portrait' (< 0.833): 60x80px tile with 16px corner radius.
// - 'square' ([0.833, 1.167]): 80x80px tile with 20px corner radius.
// - 'landscape' (> 1.167): 120x80px tile with 20px corner radius.
export type AspectRatioBucket = 'portrait'|'square'|'landscape';

export function getAspectRatioBucket(
    width: number, height: number): AspectRatioBucket {
  if (width <= 0 || height <= 0) {
    return 'square';
  }
  const ratio = width / height;
  if (ratio < PORTRAIT_ASPECT_RATIO_THRESHOLD) {
    return 'portrait';
  }
  if (ratio > LANDSCAPE_ASPECT_RATIO_THRESHOLD) {
    return 'landscape';
  }
  return 'square';
}

let activeBucketedRootCount = 0;

export class LensChipAppElement extends CrLitElement {
  static get is() {
    return 'lens-chip-app';
  }

  static override get styles(): CSSResultGroup {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      dataUri: {type: String},
      darkMode: {
        type: Boolean,
        reflect: true,
        attribute: 'dark-mode',
      },
      closeStyle: {
        type: String,
        reflect: true,
        attribute: 'close-style',
      },
      aspectRatio: {
        type: String,
        reflect: true,
        attribute: 'aspect-ratio',
      },
      aspectRatioBucket_: {
        type: String,
        reflect: true,
        attribute: 'aspect-ratio-bucket',
      },
      label_: {type: String},
      dismissLabel_: {type: String},
    };
  }

  protected accessor dataUri: string = '';
  protected accessor darkMode: boolean = false;
  protected accessor closeStyle: string = '';
  protected accessor aspectRatio: string = '';
  protected accessor aspectRatioBucket_: AspectRatioBucket = 'square';

  protected accessor label_: string =
      loadTimeData.getString('lensRegionChipLabel');

  protected accessor dismissLabel_: string =
      loadTimeData.getString('lensRegionChipDismissA11yLabel');

  private pageHandler_: ExtensionPageHandlerInterface|null = null;
  private listenerIds_: number[] = [];
  private resizeObserver_: ResizeObserver|null = null;
  private appliedRootAspectRatio_: boolean = false;
  private cropUpdateVersion_: number = 0;
  private stopObservingDebugUiBorders_: (() => void)|null = null;

  override connectedCallback() {
    super.connectedCallback();

    const params = new URLSearchParams(window.location.search);
    this.darkMode = params.get('cs') === '1';
    this.closeStyle = params.get('close_style') === 'corner' ? 'corner' : '';
    this.aspectRatio =
        params.get('aspect_ratio') === 'bucketed' ? 'bucketed' : '';
    this.syncDocumentAspectRatio_();

    this.resizeObserver_ = new ResizeObserver(() => {
      this.requestResize_();
    });
    this.resizeObserver_.observe(this);

    this.fetchPreview_();

    const callbackRouter =
        ExtensionBrowserProxyImpl.getInstance().callbackRouter;
    this.listenerIds_.push(
        callbackRouter.onLensCropUpdated.addListener((dataUri: Url) => {
          this.cropUpdateVersion_++;
          this.dataUri = dataUri;
        }));
    this.stopObservingDebugUiBorders_ = applyDebugUiBorders({
      borderRadius: '12px',
      largeBorderRadius: '20px',
    });
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.cropUpdateVersion_++;
    this.syncDocumentAspectRatio_();
    this.resizeObserver_?.disconnect();
    this.resizeObserver_ = null;
    const callbackRouter =
        ExtensionBrowserProxyImpl.getInstance().callbackRouter;
    for (const id of this.listenerIds_) {
      callbackRouter.removeListener(id);
    }
    this.listenerIds_ = [];
    this.stopObservingDebugUiBorders_?.();
    this.stopObservingDebugUiBorders_ = null;
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('dataUri') && !this.dataUri) {
      this.aspectRatioBucket_ = 'square';
    }
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('aspectRatio')) {
      this.syncDocumentAspectRatio_();
      this.requestResize_();
    } else if (
        changedPrivateProperties.has('aspectRatioBucket_') ||
        changedPrivateProperties.has('closeStyle')) {
      this.requestResize_();
    }
  }

  setPageHandlerForTesting(handler: ExtensionPageHandlerInterface|null) {
    this.pageHandler_ = handler;
  }

  setDataUriForTesting(dataUri: string) {
    this.cropUpdateVersion_++;
    this.dataUri = dataUri;
  }

  getDataUriForTesting(): string {
    return this.dataUri;
  }

  setDarkModeForTesting(darkMode: boolean) {
    this.darkMode = darkMode;
  }

  getDarkModeForTesting(): boolean {
    return this.darkMode;
  }

  setCloseStyleForTesting(closeStyle: string) {
    this.closeStyle = closeStyle;
  }

  getCloseStyleForTesting(): string {
    return this.closeStyle;
  }

  setAspectRatioForTesting(aspectRatio: string) {
    this.aspectRatio = aspectRatio;
  }

  getAspectRatioForTesting(): string {
    return this.aspectRatio;
  }

  getAspectRatioBucketForTesting(): AspectRatioBucket {
    return this.aspectRatioBucket_;
  }

  private getPageHandler_(): ExtensionPageHandlerInterface {
    return this.pageHandler_ || ExtensionBrowserProxyImpl.getInstance().handler;
  }

  private syncDocumentAspectRatio_() {
    const shouldApply = this.isConnected && this.aspectRatio === 'bucketed';
    if (shouldApply && !this.appliedRootAspectRatio_) {
      this.appliedRootAspectRatio_ = true;
      activeBucketedRootCount++;
      document.documentElement.setAttribute('aspect-ratio', 'bucketed');
    } else if (!shouldApply && this.appliedRootAspectRatio_) {
      this.appliedRootAspectRatio_ = false;
      activeBucketedRootCount = Math.max(0, activeBucketedRootCount - 1);
      if (activeBucketedRootCount === 0) {
        document.documentElement.removeAttribute('aspect-ratio');
      }
    }
  }

  private requestResize_() {
    if (this.aspectRatio !== 'bucketed') {
      return;
    }
    try {
      window.requestResize?.();
    } catch {
      // Ignore NotAllowedError when loaded outside a responsive iframe (e.g.,
      // direct extension URL or WebUI Mocha tests).
    }
  }

  private async fetchPreview_() {
    // Capture a revision token so a late initial fetch cannot overwrite a newer
    // crop from onLensCropUpdated, onCloseClick_, or tests.
    const version = ++this.cropUpdateVersion_;
    const startTime = performance.now();
    try {
      const response = await this.getPageHandler_().getLensCropPreview();
      if (version !== this.cropUpdateVersion_) {
        return;
      }
      this.dataUri = response?.dataUri ?? '';
      if (response?.dataUri) {
        chrome.metricsPrivate?.recordTime(
            'ContextualTasks.LensRegionChip.PreviewLoadLatency',
            Math.round(performance.now() - startTime));
      }
    } catch (e) {
      if (version === this.cropUpdateVersion_) {
        this.dataUri = '';
      }
    }
  }

  protected onCropImageLoad_(e: Event) {
    const img = e.currentTarget as HTMLImageElement;
    if (!img.isConnected || !this.dataUri) {
      return;
    }
    this.aspectRatioBucket_ =
        getAspectRatioBucket(img.naturalWidth, img.naturalHeight);
  }

  protected onCropImageError_(e: Event) {
    const img = e.currentTarget as HTMLImageElement;
    if (!img.isConnected) {
      return;
    }
    this.aspectRatioBucket_ = 'square';
  }

  protected async onCloseClick_() {
    this.fire('close-chip');
    if (this.dataUri) {
      this.cropUpdateVersion_++;
      this.dataUri = '';
      try {
        await this.getPageHandler_().removeLensCrop();
      } catch (e) {
        // Ignore
      }
    }
  }
}

declare global {
  interface Window {
    requestResize?: () => void;
  }

  interface HTMLElementTagNameMap {
    'lens-chip-app': LensChipAppElement;
  }
}

customElements.define(LensChipAppElement.is, LensChipAppElement);
