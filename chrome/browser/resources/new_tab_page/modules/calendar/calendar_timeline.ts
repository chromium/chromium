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
import type {TimelineBlock} from './calendar_timeline_utils.js';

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
      doubleBookedIndices: {type: Array},
      events: {type: Array},
      expandedEventIndex: {type: Number},
      blocks_: {type: Array},
      labels_: {type: Array},
      nowPercent_: {type: Number},
    };
  }

  accessor doubleBookedIndices: number[] = [];
  accessor events: CalendarEvent[] = [];
  accessor expandedEventIndex: number = -1;
  protected accessor blocks_: TimelineBlock[] = [];
  protected accessor labels_: string[] = [];
  protected accessor nowPercent_: number|null = null;

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (!this.hasUpdated || changedProperties.has('doubleBookedIndices') ||
        changedProperties.has('events') ||
        changedProperties.has('expandedEventIndex')) {
      this.updateTimeline_();
    }
  }

  private updateTimeline_() {
    const {labels, nowPercent, blocks} = computeTimelineLayout(
        this.events, this.expandedEventIndex,
        WindowProxy.getInstance().currentTimeMs(), this.doubleBookedIndices);
    this.labels_ = labels;
    this.nowPercent_ = nowPercent;
    this.blocks_ = blocks;
  }

  protected getBlockStyle_(block: TimelineBlock): string {
    return `--event-left: ${block.leftPercent}%; ` +
        `--event-width: ${block.widthPercent}%; ` +
        `--lane-index: ${block.laneIndex}; ` +
        `--lane-count: ${block.laneCount};`;
  }

  protected getLabelPosition_(index: number): number {
    return this.labels_.length > 1 ?
        (index / (this.labels_.length - 1)) * 100 :
        0;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-calendar-timeline': CalendarTimelineElement;
  }
}

customElements.define(CalendarTimelineElement.is, CalendarTimelineElement);
