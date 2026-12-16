// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {getInstance as getAnnouncerInstance} from 'chrome://resources/cr_elements/cr_a11y_announcer/cr_a11y_announcer.js';
import {assert} from 'chrome://resources/js/assert.js';
import {EventTracker} from 'chrome://resources/js/event_tracker.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {CrLitElement, render} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from '../i18n_setup.js';
import {recordDuration, recordOccurrence, recordPerdecage, recordSparseValueWithPersistentHash} from '../metrics_utils.js';
import {browserProxyFactory} from '../new_tab_page.mojom-webui.js';
import {WindowProxy} from '../window_proxy.js';

import type {ModuleDescriptor} from './module_descriptor.js';
import type {WidgetResizeOption, WidgetResizeRequestEvent, WidgetResizeStateRequestEvent} from './module_header.js';
import {getCss} from './module_wrapper.css.js';
import {getHtml} from './module_wrapper.html.js';
import type {WidgetSpan} from './widget_resize_controller.js';
import {clampWidgetColSpan, clampWidgetRowSpan, MAX_WIDGET_COL_SPAN, MAX_WIDGET_ROW_SPAN, WidgetResizeController} from './widget_resize_controller.js';

/** @fileoverview Element that implements the common module UI. */

const WIDGET_MENU_SIZE_OPTIONS: readonly WidgetSpan[] = [
  {colSpan: 1, rowSpan: 1},
  {colSpan: 2, rowSpan: 1},
  {colSpan: 1, rowSpan: 2},
  {colSpan: 2, rowSpan: 2},
];

export interface ModuleInstance {
  element: HTMLElement;
  descriptor: ModuleDescriptor;
  initialized: boolean;
  impressed: boolean;
  colSpan?: number;
  rowSpan?: number;
}

export type WidgetSpanChangedEvent = CustomEvent<WidgetSpan>;
export type WidgetResizeCommittedEvent = CustomEvent<WidgetSpan>;

export interface ModuleWrapperElement {
  $: {
    moduleElement: HTMLElement,
    impressionProbe: HTMLElement,
  };
}

export class ModuleWrapperElement extends CrLitElement {
  static get is() {
    return 'ntp-module-wrapper';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    // Update the light DOM element(s) and allow Lit to handle the shadow DOM
    // with a slotted module's UI element.
    if (this.module) {
      render(this.module.element, this, {host: this});
    }
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      module: {
        type: Object,
      },
      widgetPlatformEnabled: {
        type: Boolean,
        reflect: true,
        attribute: 'widget-platform-enabled',
      },
      colSpan: {type: Number},
      rowSpan: {type: Number},
      maxColSpan: {type: Number},
      resizing_: {
        type: Boolean,
        reflect: true,
        attribute: 'resizing',
      },
      atMax_: {
        type: Boolean,
        reflect: true,
        attribute: 'resize-at-max',
      },
    };
  }

  accessor module: ModuleInstance|null = null;
  accessor widgetPlatformEnabled: boolean = false;
  accessor colSpan: number = 1;
  accessor rowSpan: number = 1;
  accessor maxColSpan: number = 5;
  protected accessor resizing_: boolean = false;
  protected accessor atMax_: boolean = false;
  private eventTracker_: EventTracker = new EventTracker();
  private resizeStartSpan_: WidgetSpan|null = null;
  private resizeController_: WidgetResizeController =
      new WidgetResizeController({
        element: this,
        getColSpan: () => this.getEffectiveColSpan_(),
        getRowSpan: () => this.getEffectiveRowSpan_(),
        getMaxColSpan: () => this.maxColSpan,
        onResizingChanged: (resizing: boolean) =>
            this.onResizingChanged_(resizing),
        onSpanChanged: (span: WidgetSpan) => this.applySpan_(span),
        onAtMaxChanged:
            (atMax: boolean) => {
              this.atMax_ = atMax;
            },
      });

  protected isResizable_(): boolean {
    return this.module?.descriptor.resizable ?? true;
  }

  private getEffectiveColSpan_(): number {
    return clampWidgetColSpan(this.colSpan, this.maxColSpan);
  }

  private getEffectiveRowSpan_(): number {
    return clampWidgetRowSpan(this.rowSpan);
  }

  // TODO(b/584875883): Localize resize handle title before launch.
  protected getResizeTitle_(): string {
    return `Drag corner to resize (${this.getEffectiveColSpan_()} × ${
        this.getEffectiveRowSpan_()})`;
  }

  // TODO(crbug.com/584875883): Localize before launch.
  protected getResizeDescription_(): string {
    return 'Use arrow keys to resize, or Home to reset';
  }

  // TODO(crbug.com/584875883): Localize before launch.
  protected getResizeBadgeText_(): string {
    return `${this.getEffectiveColSpan_()} × ${this.getEffectiveRowSpan_()}${
        this.atMax_ ? ' · Max' : ''}`;
  }

  override connectedCallback() {
    super.connectedCallback();
    this.eventTracker_.add(
        this, 'widget-resize-state-request',
        (e: WidgetResizeStateRequestEvent) =>
            this.onWidgetResizeStateRequest_(e));
    this.eventTracker_.add(
        this, 'widget-resize-request',
        (e: WidgetResizeRequestEvent) => this.onWidgetResizeRequest_(e));
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.resizeStartSpan_ = null;
    this.resizeController_.destroy();
    this.eventTracker_.removeAll();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (changedProperties.has('widgetPlatformEnabled') ||
        changedProperties.has('colSpan') || changedProperties.has('rowSpan') ||
        changedProperties.has('maxColSpan') ||
        changedProperties.has('module')) {
      this.updateGridSpanStyles_();
    }
  }

  protected onResizeHandlePointerdown_(e: PointerEvent) {
    if (!this.widgetPlatformEnabled || !this.isResizable_()) {
      return;
    }
    this.resizeController_.onPointerDown(e);
  }

  protected onResizeHandlePointermove_(e: PointerEvent) {
    this.resizeController_.onPointerMove(e);
  }

  protected onResizeHandlePointerup_(e: PointerEvent) {
    this.resizeController_.onPointerEnd(e);
  }

  protected onResizeHandlePointercancel_(e: PointerEvent) {
    this.resizeController_.onPointerEnd(e);
  }

  protected onResizeHandleLostpointercapture_(e: PointerEvent) {
    this.resizeController_.onPointerEnd(e);
  }

  protected onResizeHandleDblclick_(e: MouseEvent) {
    if (!this.widgetPlatformEnabled || !this.isResizable_()) {
      return;
    }
    e.stopPropagation();
    this.resetSpan_();
  }

  private announceResized_(colSpan: number, rowSpan: number) {
    getAnnouncerInstance().announce(
        loadTimeData.getStringF('moduleResizedAnnouncement', colSpan, rowSpan));
  }

  private getResizeMenuOptions_(): WidgetResizeOption[] {
    if (!this.widgetPlatformEnabled || !this.isResizable_()) {
      return [];
    }
    const maxColSpan = clampWidgetColSpan(this.maxColSpan, MAX_WIDGET_COL_SPAN);
    const currentColSpan = this.getEffectiveColSpan_();
    const currentRowSpan = this.getEffectiveRowSpan_();
    return WIDGET_MENU_SIZE_OPTIONS.map(({colSpan, rowSpan}) => {
      const disabled = colSpan > maxColSpan || rowSpan > MAX_WIDGET_ROW_SPAN;
      return {
        colSpan,
        rowSpan,
        disabled,
        selected: !disabled && colSpan === currentColSpan &&
            rowSpan === currentRowSpan,
      };
    });
  }

  private onWidgetResizeStateRequest_(e: WidgetResizeStateRequestEvent) {
    e.stopPropagation();
    e.detail.setState({options: this.getResizeMenuOptions_()});
  }

  private onWidgetResizeRequest_(e: WidgetResizeRequestEvent) {
    e.stopPropagation();
    if (!this.widgetPlatformEnabled || !this.isResizable_() || this.resizing_) {
      return;
    }
    const {colSpan: requestedColSpan, rowSpan: requestedRowSpan} = e.detail;
    if (!Number.isInteger(requestedColSpan) ||
        !Number.isInteger(requestedRowSpan)) {
      return;
    }
    const colSpan = clampWidgetColSpan(requestedColSpan, this.maxColSpan);
    const rowSpan = clampWidgetRowSpan(requestedRowSpan);
    if (colSpan === this.getEffectiveColSpan_() &&
        rowSpan === this.getEffectiveRowSpan_()) {
      return;
    }
    this.applySpan_({colSpan, rowSpan});
    this.announceResized_(colSpan, rowSpan);
  }

  private resetSpan_() {
    if (this.getEffectiveColSpan_() !== 1 ||
        this.getEffectiveRowSpan_() !== 1) {
      this.applySpan_({colSpan: 1, rowSpan: 1});
      this.announceResized_(1, 1);
    }
  }

  protected onResizeHandleKeydown_(e: KeyboardEvent) {
    if (!this.widgetPlatformEnabled || !this.isResizable_() || this.resizing_ ||
        e.altKey || e.ctrlKey || e.metaKey || e.shiftKey) {
      return;
    }
    if (e.key === 'Home') {
      e.preventDefault();
      e.stopPropagation();
      this.resetSpan_();
      return;
    }
    const isRtl = getComputedStyle(this).direction === 'rtl';
    let colDelta = 0;
    let rowDelta = 0;
    switch (e.key) {
      case 'ArrowRight':
        colDelta = isRtl ? -1 : 1;
        break;
      case 'ArrowLeft':
        colDelta = isRtl ? 1 : -1;
        break;
      case 'ArrowDown':
        rowDelta = 1;
        break;
      case 'ArrowUp':
        rowDelta = -1;
        break;
      default:
        return;
    }
    e.preventDefault();
    e.stopPropagation();

    const currentColSpan = this.getEffectiveColSpan_();
    const currentRowSpan = this.getEffectiveRowSpan_();
    const colSpan =
        clampWidgetColSpan(currentColSpan + colDelta, this.maxColSpan);
    const rowSpan = clampWidgetRowSpan(currentRowSpan + rowDelta);
    if (colSpan === currentColSpan && rowSpan === currentRowSpan) {
      // TODO(crbug.com/584875883): Localize before launch.
      getAnnouncerInstance().announce(
          colDelta > 0 || rowDelta > 0 ? 'Maximum size' : 'Minimum size');
      return;
    }
    this.applySpan_({colSpan, rowSpan});
    this.announceResized_(colSpan, rowSpan);
  }

  private onResizingChanged_(resizing: boolean) {
    if (resizing === this.resizing_) {
      return;
    }
    this.resizing_ = resizing;
    if (resizing) {
      this.resizeStartSpan_ = {
        colSpan: this.getEffectiveColSpan_(),
        rowSpan: this.getEffectiveRowSpan_(),
      };
      return;
    }
    const startSpan = this.resizeStartSpan_;
    this.resizeStartSpan_ = null;
    const endColSpan = this.getEffectiveColSpan_();
    const endRowSpan = this.getEffectiveRowSpan_();
    if (startSpan &&
        (startSpan.colSpan !== endColSpan ||
         startSpan.rowSpan !== endRowSpan)) {
      this.announceResized_(endColSpan, endRowSpan);
      this.fire(
          'widget-resize-committed',
          {colSpan: endColSpan, rowSpan: endRowSpan});
    }
  }

  private applySpan_(span: WidgetSpan) {
    if (span.colSpan === this.colSpan && span.rowSpan === this.rowSpan) {
      return;
    }
    this.colSpan = span.colSpan;
    this.rowSpan = span.rowSpan;
    if (this.module) {
      this.module.colSpan = span.colSpan;
      this.module.rowSpan = span.rowSpan;
    }
    // Fired before the new span is rendered, so that listeners can still
    // measure the layout of the previous span.
    this.fire(
        'widget-span-changed', {colSpan: span.colSpan, rowSpan: span.rowSpan});
    if (!this.resizing_) {
      this.fire(
          'widget-resize-committed',
          {colSpan: span.colSpan, rowSpan: span.rowSpan});
    }
  }

  private updateGridSpanStyles_() {
    if (!this.widgetPlatformEnabled) {
      this.style.removeProperty('--widget-col-span');
      this.style.removeProperty('--widget-row-span');
      return;
    }

    const effectiveColSpan = this.getEffectiveColSpan_();
    const effectiveRowSpan = this.getEffectiveRowSpan_();
    this.style.setProperty('--widget-col-span', `${effectiveColSpan}`);
    this.style.setProperty('--widget-row-span', `${effectiveRowSpan}`);

    if (this.module) {
      this.module.element.setAttribute(
          'format', effectiveColSpan > 1 ? 'wide' : 'narrow');
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    assert(this.module);

    if (!this.module.initialized) {
      this.module.initialized = true;
      this.initModuleInstance_();
    }

    if (!this.module.impressed) {
      // Install observer to log module header impression.
      const headerObserver = new IntersectionObserver((entries) => {
        assert(entries.length > 0);
        const observerEntry = entries[0]!;
        if (observerEntry.intersectionRatio >= 1.0) {
          headerObserver.disconnect();

          assert(this.module);
          const duration = WindowProxy.getInstance().now();
          recordDuration('NewTabPage.Modules.Impression', duration);
          recordDuration(
              `NewTabPage.Modules.Impression.${this.module.descriptor.id}`,
              duration);
          this.module.impressed = true;
          this.dispatchEvent(new Event('detect-impression'));
          this.module.element.dispatchEvent(new Event('detect-impression'));
        }
      }, {threshold: 1.0});
      headerObserver.observe(this.$.impressionProbe);
    }
  }

  private initModuleInstance_() {
    assert(this.module);

    // Log at most one usage per module per NTP page load. This is possible,
    // if a user opens a link in a new tab.
    this.module.element.addEventListener('usage', (e: Event) => {
      e.stopPropagation();
      assert(this.module);
      browserProxyFactory.getInstance().handler.onModuleUsed(
          this.module.descriptor.id);

      recordOccurrence('NewTabPage.Modules.Usage');
      recordOccurrence(`NewTabPage.Modules.Usage.${this.module.descriptor.id}`);
    }, {once: true});

    // Dispatch at most one interaction event for a module's `More Actions` menu
    // button clicks.
    this.module.element.addEventListener('menu-button-click', (e: Event) => {
      e.stopPropagation();
      assert(this.module);
      browserProxyFactory.getInstance().handler.onModuleUsed(
          this.module.descriptor.id);
    }, {once: true});

    // Log module's id when module's info button is clicked.
    this.module.element.addEventListener('info-button-click', () => {
      assert(this.module);
      recordSparseValueWithPersistentHash(
          'NewTabPage.Modules.InfoButtonClicked', this.module.descriptor.id);
    }, {once: true});

    // Track whether the user hovered on the module.
    this.module.element.addEventListener('mouseover', () => {
      assert(this.module);
      recordSparseValueWithPersistentHash(
          'NewTabPage.Modules.Hover', this.module.descriptor.id);
    }, {
      capture: true,  // So that modules cannot swallow event.
      once: true,     // Only one log per NTP load.
    });

    // Install observer to track max perdecage (x/10th) of the module visible
    // on the page.
    let intersectionPerdecage = 0;
    const moduleObserver = new IntersectionObserver((entries) => {
      assert(entries.length > 0);
      const observerEntry = entries[0]!;
      intersectionPerdecage = Math.floor(Math.max(
          intersectionPerdecage, observerEntry.intersectionRatio * 10));
    }, {threshold: [0.1, 0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8, 0.9, 1]});
    // Use `pagehide` rather than `unload` because unload is being deprecated.
    // `pagehide` fires with the same timing and is safe to use since NTP never
    // enters back/forward-cache.
    this.eventTracker_.add(window, 'pagehide', () => {
      assert(this.module);
      recordPerdecage(
          'NewTabPage.Modules.ImpressionRatio', intersectionPerdecage);
      recordPerdecage(
          `NewTabPage.Modules.ImpressionRatio.${this.module.descriptor.id}`,
          intersectionPerdecage);
    });
    moduleObserver.observe(this);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-module-wrapper': ModuleWrapperElement;
  }
  interface HTMLElementEventMap {
    'widget-span-changed': WidgetSpanChangedEvent;
    'widget-resize-committed': WidgetResizeCommittedEvent;
  }
}

customElements.define(ModuleWrapperElement.is, ModuleWrapperElement);
