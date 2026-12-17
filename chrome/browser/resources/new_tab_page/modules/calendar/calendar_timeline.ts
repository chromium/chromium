// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {CalendarEvent} from '../../calendar_data.mojom-webui.js';
import {WindowProxy} from '../../window_proxy.js';

import {getCss} from './calendar_timeline.css.js';
import {getHtml} from './calendar_timeline.html.js';
import {computeTimelineLayout} from './calendar_timeline_utils.js';
import type {TimelineBlock, TimelineTick} from './calendar_timeline_utils.js';

export interface CalendarTimelineElement {
  $: {
    labels: HTMLElement,
    track: HTMLElement,
  };
}

export class CalendarTimelineElement extends CrLitElement {
  static get is() {
    return 'ntp-calendar-timeline';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      colSpan: {type: Number},
      doubleBookedIndices: {type: Array},
      events: {type: Array},
      expandedEventIndex: {type: Number},
      blocks_: {type: Array},
      dayBoundaryPercents_: {type: Array},
      nowPercent_: {type: Number},
      ticks_: {type: Array},
    };
  }

  accessor colSpan: number|null = null;
  accessor doubleBookedIndices: number[] = [];
  accessor events: CalendarEvent[] = [];
  accessor expandedEventIndex: number = -1;
  protected accessor blocks_: TimelineBlock[] = [];
  protected accessor dayBoundaryPercents_: number[] = [];
  protected accessor nowPercent_: number|null = null;
  protected accessor ticks_: TimelineTick[] = [];

  private observedColSpan_: number = 1;
  private resizeObserver_: ResizeObserver|null = null;

  override connectedCallback() {
    super.connectedCallback();
    this.syncObservedColSpan_();
    this.resizeObserver_ = new ResizeObserver(() => {
      this.syncObservedColSpan_();
    });
    this.resizeObserver_.observe(this);
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.resizeObserver_?.disconnect();
    this.resizeObserver_ = null;
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (!this.hasUpdated || changedProperties.has('colSpan') ||
        changedProperties.has('doubleBookedIndices') ||
        changedProperties.has('events') ||
        changedProperties.has('expandedEventIndex')) {
      this.updateTimeline_();
    }
  }

  private readObservedColSpan_(): number {
    const raw = getComputedStyle(this).getPropertyValue('--widget-col-span');
    const parsed = Number.parseInt(raw, 10);
    return Number.isInteger(parsed) && parsed >= 1 ? parsed : 1;
  }

  private syncObservedColSpan_() {
    const observed = this.readObservedColSpan_();
    if (observed === this.observedColSpan_) {
      return;
    }
    this.observedColSpan_ = observed;
    if (this.hasUpdated && this.colSpan === null) {
      this.updateTimeline_();
    }
  }

  private updateTimeline_() {
    const effectiveColSpan = this.colSpan ?? this.observedColSpan_;
    const {ticks, dayBoundaryPercents, nowPercent, blocks} =
        computeTimelineLayout(
            this.events, this.expandedEventIndex,
            WindowProxy.getInstance().currentTimeMs(),
            this.doubleBookedIndices, effectiveColSpan);
    this.ticks_ = ticks;
    this.dayBoundaryPercents_ = dayBoundaryPercents;
    this.nowPercent_ = nowPercent;
    this.blocks_ = blocks;
  }

  protected getBlockStyle_(block: TimelineBlock): string {
    return `--event-left: ${block.leftPercent}%; ` +
        `--event-width: ${block.widthPercent}%; ` +
        `--lane-index: ${block.laneIndex}; ` +
        `--lane-count: ${block.laneCount};`;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-calendar-timeline': CalendarTimelineElement;
  }
}

customElements.define(CalendarTimelineElement.is, CalendarTimelineElement);
