// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './viewer_thumbnail.js';

import {assert} from 'chrome://resources/js/assert.js';
import {EventTracker} from 'chrome://resources/js/event_tracker.js';
import {FocusOutlineManager} from 'chrome://resources/js/focus_outline_manager.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {debounceEnd} from 'chrome://resources/js/util.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {PluginController, PluginControllerEventType} from '../controller.js';

import type {ViewerThumbnailElement} from './viewer_thumbnail.js';
import {getCss} from './viewer_thumbnail_bar.css.js';
import {getHtml} from './viewer_thumbnail_bar.html.js';

// <if expr="enable_pdf_ink2">
export interface ThumbnailData {
  type: string;
  pageNumber: number;
  imageData: ArrayBuffer;
  width: number;
}
// </if>

const DEBOUNCE_DELAY_MS: number = 100;

export interface ViewerThumbnailBarElement {
  $: {
    thumbnails: HTMLElement,
  };
}

export class ViewerThumbnailBarElement extends CrLitElement {
  static get is() {
    return 'viewer-thumbnail-bar';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      activePage: {type: Number},
      clockwiseRotations: {type: Number},
      docLength: {type: Number},
      sidenavCollapsed: {type: Boolean},
      isPluginActive_: {type: Boolean},
    };
  }

  accessor activePage: number = 0;
  accessor clockwiseRotations: number = 0;
  accessor docLength: number = 0;
  accessor sidenavCollapsed: boolean = false;
  protected accessor isPluginActive_: boolean = false;
  private intersectionObserver_: IntersectionObserver|null = null;
  // A map of zero-based page indices to their corresponding thumbnail
  // elements waiting to be requested from the plugin.
  private pendingThumbnails_: Map<number, ViewerThumbnailElement> = new Map();
  private pluginController_: PluginController = PluginController.getInstance();
  private processPendingThumbnailsDebounced_: () => void =
      debounceEnd(() => this.processPendingThumbnails_(), DEBOUNCE_DELAY_MS);
  private tracker_: EventTracker = new EventTracker();

  constructor() {
    super();

    this.isPluginActive_ = this.pluginController_.isActive;

    // Listen to whether the plugin is active. Thumbnails should be hidden
    // when the plugin is inactive.
    this.tracker_.add(
        this.pluginController_.getEventTarget(),
        PluginControllerEventType.IS_ACTIVE_CHANGED,
        (e: CustomEvent<boolean>) => {
          this.isPluginActive_ = e.detail;
          if (!this.isPluginActive_) {
            this.pendingThumbnails_.clear();
          }
        });

    // <if expr="enable_pdf_ink2">
    this.tracker_.add(
        this.pluginController_.getEventTarget(),
        PluginControllerEventType.UPDATE_THUMBNAIL,
        this.handleUpdateThumbnail_.bind(this));
    // </if>
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.addEventListener('focus', this.onFocus_);
    this.addEventListener('keydown', this.onKeydown_);

    const thumbnailsDiv = this.$.thumbnails;

    this.intersectionObserver_ =
        new IntersectionObserver((entries: IntersectionObserverEntry[]) => {
          entries.forEach(entry => {
            const thumbnail = entry.target as ViewerThumbnailElement;
            const pageIndex = thumbnail.pageNumber - 1;

            if (!entry.isIntersecting) {
              this.pendingThumbnails_.delete(pageIndex);
              thumbnail.clearImage();
              return;
            }

            if (thumbnail.isPainted()) {
              return;
            }
            thumbnail.setPainted();

            if (!this.isPluginActive_ || this.sidenavCollapsed) {
              return;
            }

            this.pendingThumbnails_.set(pageIndex, thumbnail);
            this.processPendingThumbnailsDebounced_();
          });
        }, {
          root: thumbnailsDiv,
          // The root margin is set to 100% on the bottom to prepare thumbnails
          // that are one standard scroll finger swipe away. The root margin is
          // set to 500% on the top to discard thumbnails that are far from
          // view, but to avoid regenerating thumbnails that are close.
          rootMargin: '500% 0% 100%',
        });

    FocusOutlineManager.forDocument(document);
  }

  private clearPendingThumbnails_() {
    for (const thumbnail of this.pendingThumbnails_.values()) {
      thumbnail.clearImage();
    }
    this.pendingThumbnails_.clear();
  }

  private observeThumbnails_() {
    assert(this.intersectionObserver_);
    this.shadowRoot.querySelectorAll('viewer-thumbnail')
        .forEach(thumbnail => this.intersectionObserver_!.observe(thumbnail));
  }

  private processPendingThumbnails_() {
    if (!this.isPluginActive_ || this.sidenavCollapsed) {
      this.clearPendingThumbnails_();
      return;
    }

    // Skip thumbnails that were cleared (e.g., scrolled out or plugin
    // deactivated) before the debounce timer fired.
    const queue = Array.from(this.pendingThumbnails_.entries())
                      .filter(([_, thumbnail]) => thumbnail.isPainted());
    this.pendingThumbnails_.clear();

    for (const [pageIndex, thumbnail] of queue) {
      this.pluginController_.requestThumbnail(pageIndex).then(response => {
        // The thumbnail may have been scrolled out of view and cleared while
        // the asynchronous request was in flight.
        if (thumbnail.isPainted()) {
          const array = new Uint8ClampedArray(response.imageData);
          const imageData = new ImageData(array, response.width);
          thumbnail.image = imageData;
        }
      });
    }

    this.dispatchEvent(new CustomEvent('thumbnails-processed-for-testing'));
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    if (changedProperties.has('activePage')) {
      if (this.shadowRoot.activeElement) {
        // Changes the focus to the thumbnail of the new active page if the
        // focus was already on a thumbnail.
        this.getThumbnailForPage(this.activePage)!.focusAndScroll();
      }
    }

    if (changedProperties.has('sidenavCollapsed') && this.sidenavCollapsed) {
      assert(this.intersectionObserver_);
      this.intersectionObserver_.disconnect();
      this.clearPendingThumbnails_();
    } else if (
        !this.sidenavCollapsed &&
        (changedProperties.has('docLength') ||
         changedProperties.has('sidenavCollapsed'))) {
      this.observeThumbnails_();
    }
  }

  private clickThumbnailForPage(pageNumber: number) {
    const thumbnail = this.getThumbnailForPage(pageNumber);
    if (!thumbnail) {
      return;
    }

    thumbnail.getClickTarget().click();
  }

  getThumbnailForPage(pageNumber: number): ViewerThumbnailElement|null {
    return this.shadowRoot.querySelector(
        `viewer-thumbnail:nth-child(${pageNumber})`);
  }

  /** @return The array of page numbers. */
  protected computePageNumbers_(): number[] {
    return Array.from({length: this.docLength}, (_, i) => i + 1);
  }

  protected getAriaLabel_(pageNumber: number): string {
    return loadTimeData.getStringF('thumbnailPageAriaLabel', pageNumber);
  }

  /** @return Whether the page is the current page. */
  protected isActivePage_(page: number): boolean {
    return this.activePage === page;
  }

  /** Forwards focus to a thumbnail when tabbing. */
  private onFocus_() {
    // Ignore focus triggered by mouse to allow the focus to go straight to the
    // thumbnail being clicked.
    const focusOutlineManager = FocusOutlineManager.forDocument(document);
    if (!focusOutlineManager.visible) {
      return;
    }

    // Change focus to the thumbnail of the active page.
    const activeThumbnail =
        this.shadowRoot.querySelector<ViewerThumbnailElement>(
            'viewer-thumbnail[is-active]');
    if (activeThumbnail) {
      activeThumbnail.focus();
      return;
    }

    // Otherwise change to the first thumbnail, if there is one.
    const firstThumbnail = this.shadowRoot.querySelector('viewer-thumbnail');
    if (!firstThumbnail) {
      return;
    }
    firstThumbnail.focus();
  }

  private onKeydown_(e: KeyboardEvent) {
    switch (e.key) {
      case 'Tab':
        // On shift+tab, first redirect focus from the thumbnails to:
        // 1) Avoid focusing on the thumbnail bar.
        // 2) Focus to the element before the thumbnail bar from any thumbnail.
        if (e.shiftKey) {
          this.focus();
          return;
        }

        // On tab, first redirect focus to the last thumbnail to focus to the
        // element after the thumbnail bar from any thumbnail.
        const lastThumbnail =
            this.shadowRoot.querySelector<ViewerThumbnailElement>(
                'viewer-thumbnail:last-of-type');
        assert(lastThumbnail);
        lastThumbnail.focus({preventScroll: true});
        break;
      case 'ArrowRight':
      case 'ArrowDown':
        // Prevent default arrow scroll behavior.
        e.preventDefault();
        this.clickThumbnailForPage(this.activePage + 1);
        break;
      case 'ArrowLeft':
      case 'ArrowUp':
        // Prevent default arrow scroll behavior.
        e.preventDefault();
        this.clickThumbnailForPage(this.activePage - 1);
        break;
      default:
        break;
    }
  }

  // <if expr="enable_pdf_ink2">
  private handleUpdateThumbnail_(e: CustomEvent<ThumbnailData>) {
    const data = e.detail;
    const thumbnail = this.getThumbnailForPage(data.pageNumber);
    if (thumbnail && thumbnail.isPainted()) {
      const array = new Uint8ClampedArray(data.imageData);
      thumbnail.image = new ImageData(array, data.width);
    }
  }
  // </if>
}

declare global {
  interface HTMLElementTagNameMap {
    'viewer-thumbnail-bar': ViewerThumbnailBarElement;
  }
}

customElements.define(ViewerThumbnailBarElement.is, ViewerThumbnailBarElement);
