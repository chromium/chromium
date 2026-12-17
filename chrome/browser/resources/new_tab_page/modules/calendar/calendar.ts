// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import '../icons.html.js';
import '../widget_platform/widget_sign_in_prompt.js';
import './calendar_event.js';
import './calendar_timeline.js';

import {assert} from 'chrome://resources/js/assert.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {CalendarEvent} from '../../calendar_data.mojom-webui.js';
import {I18nMixinLit, loadTimeData} from '../../i18n_setup.js';
import {recordSmallCount} from '../../metrics_utils.js';
import {WindowProxy} from '../../window_proxy.js';

import {getCss} from './calendar.css.js';
import {getHtml} from './calendar.html.js';
import type {CalendarEventElement} from './calendar_event.js';
import {CalendarAction, recordCalendarAction, toJsTimestamp} from './common.js';

interface VisibleCalendarEvent {
  event: CalendarEvent;
  index: number;
  additionalEventsCount: number;
}

interface ZeroStateContent {
  title: string;
  description: string;
}

function formatZeroStateStartTime(date: Date): string {
  return Intl.DateTimeFormat(undefined, {timeStyle: 'short'})
      .formatToParts(date)
      .filter(part => part.type !== 'dayPeriod')
      .map(part => part.value)
      .join('')
      .trim();
}

const CalendarElementBase = I18nMixinLit(CrLitElement);

/**
 * The calendar element for displaying the user's list of events. .
 */
export class CalendarElement extends CalendarElementBase {
  static get is() {
    return 'ntp-calendar';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      calendarLink: {type: String},
      events: {type: Array},
      moduleName: {type: String},
      showSignInPrompt: {type: Boolean},
      doubleBookedIndices_: {type: Array},
      expandedEventIndex_: {type: Number},
      zeroState_: {type: Object},
    };
  }

  accessor calendarLink: string = '';
  accessor events: CalendarEvent[] = [];
  accessor moduleName: string = '';
  accessor showSignInPrompt: boolean = false;

  protected readonly widgetPlatformEnabled_: boolean =
      loadTimeData.getBoolean('widgetPlatformEnabled');
  protected accessor doubleBookedIndices_: number[] = [];
  protected accessor expandedEventIndex_: number = -1;
  private lastUpdatedMs_: number = 0;
  private observedEventsList_: HTMLElement|null = null;
  private resizeObserver_: ResizeObserver|null = null;
  protected accessor zeroState_: ZeroStateContent|null = null;

  override connectedCallback() {
    super.connectedCallback();
    this.observeEventsList_();
    if (this.widgetPlatformEnabled_ && this.hasUpdated) {
      void this.updateVisibleRowsAfterRender_();
    }
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.resizeObserver_?.disconnect();
    this.resizeObserver_ = null;
    this.observedEventsList_ = null;
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (this.showSignInPrompt) {
      this.zeroState_ = null;
      this.expandedEventIndex_ = -1;
      this.doubleBookedIndices_ = [];
      return;
    }

    const signInChanged = changedProperties.has('showSignInPrompt');
    if (this.widgetPlatformEnabled_ &&
        (!this.hasUpdated || changedProperties.has('events') ||
         signInChanged)) {
      this.zeroState_ = this.computeZeroState_();
    }

    if (changedProperties.has('events') || signInChanged) {
      this.lastUpdatedMs_ = WindowProxy.getInstance().currentTimeMs();
      if (this.zeroState_) {
        this.expandedEventIndex_ = -1;
        this.doubleBookedIndices_ = [];
      } else {
        recordSmallCount(
            `NewTabPage.${this.moduleName}.ShownEvents`, this.events.length);
        this.expandedEventIndex_ = this.computeExpandedEventIndex_();
        if (this.expandedEventIndex_ !== -1) {
          this.sortEvents_();
          this.doubleBookedIndices_ = this.computeDoubleBookedIndices_();
        } else {
          this.doubleBookedIndices_ = [];
        }
      }
    }
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (this.widgetPlatformEnabled_) {
      this.observeEventsList_();
      void this.updateVisibleRowsAfterRender_();
    }
  }

  private observeEventsList_() {
    if (!this.isConnected || !this.widgetPlatformEnabled_) {
      return;
    }
    const list = this.shadowRoot.querySelector<HTMLElement>('#eventsList');
    if (list === this.observedEventsList_) {
      return;
    }
    this.resizeObserver_?.disconnect();
    this.resizeObserver_ = null;
    this.observedEventsList_ = list;
    if (list) {
      this.resizeObserver_ = new ResizeObserver(() => {
        this.updateVisibleRows_();
      });
      this.resizeObserver_.observe(list);
    }
  }

  private async updateVisibleRowsAfterRender_() {
    if (!this.isConnected || !this.widgetPlatformEnabled_) {
      return;
    }
    const list = this.shadowRoot.querySelector<HTMLElement>('#eventsList');
    if (!list) {
      return;
    }
    const rows = Array.from(
        list.querySelectorAll<CalendarEventElement>('ntp-calendar-event'));
    await Promise.all(rows.map(row => row.updateComplete));
    if (this.isConnected) {
      this.updateVisibleRows_();
    }
  }

  private updateVisibleRows_() {
    const list = this.shadowRoot.querySelector<HTMLElement>('#eventsList');
    if (!list) {
      return;
    }
    const rows =
        Array.from(list.querySelectorAll<HTMLElement>(':scope > .row'));
    if (rows.length === 0) {
      return;
    }

    // Unhide all candidate rows before measuring so growing the widget reveals
    // previously hidden events.
    for (const row of rows) {
      row.hidden = false;
    }

    const listRect = list.getBoundingClientRect();
    if (listRect.height <= 0) {
      return;
    }

    // Hide any row extending past the list bottom so events are never clipped
    // mid-row, while always keeping the first row visible.
    const maxBottom = listRect.bottom + 0.5;
    let overflowed = false;
    for (let i = 0; i < rows.length; i++) {
      const row = rows[i]!;
      if (i > 0 &&
          (overflowed || row.getBoundingClientRect().bottom > maxBottom)) {
        row.hidden = true;
        overflowed = true;
      }
    }
  }

  private computeDoubleBookedIndices_(): number[] {
    const results: number[] = [];
    const expandedEvent = this.events[this.expandedEventIndex_];
    assert(expandedEvent);
    for (let i = this.expandedEventIndex_ + 1; i < this.events.length; i++) {
      if (this.events[i]!.startTime.internalValue ===
          expandedEvent.startTime.internalValue) {
        if (!this.widgetPlatformEnabled_ ||
            toJsTimestamp(this.events[i]!.endTime) > this.lastUpdatedMs_) {
          results.push(i);
        }
      } else {
        break;
      }
    }
    return results;
  }

  private compareEventPriority_(
      eventAIndex: number, eventBIndex: number, soon: number): number {
    const eventA = this.events[eventAIndex];
    assert(eventA);
    const eventB = this.events[eventBIndex];
    assert(eventB);
    const eventAStartTime = toJsTimestamp(eventA.startTime);
    const eventBStartTime = toJsTimestamp(eventB.startTime);
    const eventAInProgress = eventAStartTime <= soon;
    const eventBInProgress = eventBStartTime <= soon;

    // Check if either is in progress or starting soon and the other isn't.
    if (eventAInProgress !== eventBInProgress) {
      return +eventBInProgress - +eventAInProgress;
    }

    const eventAEndsSoon = toJsTimestamp(eventA.endTime) <= soon;
    const eventBEndsSoon = toJsTimestamp(eventB.endTime) <= soon;
    // Check if either is ending soon and the other isn't.
    if (eventAEndsSoon !== eventBEndsSoon) {
      return +eventAEndsSoon - +eventBEndsSoon;
    }

    // Check for startTime. But only prioritize by this if both are not in
    // progress or soon.
    if (!eventAInProgress && !eventBInProgress &&
        eventAStartTime !== eventBStartTime) {
      return eventAStartTime - eventBStartTime;
    }

    // Check if event is accepted.
    if (eventA.isAccepted !== eventB.isAccepted) {
      return +eventB.isAccepted - +eventA.isAccepted;
    }

    // Check if there are other attendees.
    if (eventA.hasOtherAttendee !== eventB.hasOtherAttendee) {
      return +eventB.hasOtherAttendee - +eventA.hasOtherAttendee;
    }

    // If there is still a tie, return in the order they will show in the
    // list, which is what is returned by the API (startTime with
    // unspecified tie breaker).
    return eventAIndex - eventBIndex;
  }

  private computeExpandedEventIndex_(): number {
    // Find the indices of all meetings that are not over.
    let expandableEventIndices: number[] = this.events.map((_, i) => i);
    expandableEventIndices = expandableEventIndices.filter((eventIndex) => {
      const expandableEvent = this.events[eventIndex]!;
      return toJsTimestamp(expandableEvent.endTime) > this.lastUpdatedMs_;
    });

    if (expandableEventIndices.length === 0) {
      return -1;
    }

    const in5Minutes = this.lastUpdatedMs_ + (5 * 60 * 1000);
    expandableEventIndices.sort(
        (a, b) => this.compareEventPriority_(a, b, in5Minutes));

    return expandableEventIndices[0]!;
  }

  private computeZeroState_(): ZeroStateContent|null {
    const now = new Date(WindowProxy.getInstance().currentTimeMs());
    const startOfTodayMs =
        new Date(now.getFullYear(), now.getMonth(), now.getDate()).getTime();
    const startOfTomorrowMs =
        new Date(now.getFullYear(), now.getMonth(), now.getDate() + 1)
            .getTime();
    let nextFutureStartMs = Infinity;
    for (const event of this.events) {
      const startMs = toJsTimestamp(event.startTime);
      const endMs = toJsTimestamp(event.endTime);
      if (startMs < startOfTomorrowMs &&
          (endMs > startOfTodayMs || startMs >= startOfTodayMs)) {
        return null;
      }
      if (startMs >= startOfTomorrowMs && startMs < nextFutureStartMs) {
        nextFutureStartMs = startMs;
      }
    }

    if (nextFutureStartMs === Infinity) {
      return {
        title: this.i18n('modulesCalendarZeroStateTitle'),
        description: this.i18n('modulesCalendarZeroStateText'),
      };
    }

    const startDate = new Date(nextFutureStartMs);
    const formattedTime = formatZeroStateStartTime(startDate);
    const startOfDayAfterTomorrowMs =
        new Date(now.getFullYear(), now.getMonth(), now.getDate() + 2)
            .getTime();
    const description = nextFutureStartMs < startOfDayAfterTomorrowMs ?
        this.i18n('modulesCalendarZeroStateNextTomorrowText', formattedTime) :
        this.i18n(
            'modulesCalendarZeroStateNextDayText',
            Intl.DateTimeFormat(undefined, {weekday: 'long'}).format(startDate),
            formattedTime);
    return {
      title: this.i18n('modulesCalendarZeroStateTodayTitle'),
      description,
    };
  }

  protected hasDoubleBooked_() {
    return this.doubleBookedIndices_.length > 0;
  }

  protected isDoubleBooked_(index: number) {
    return this.doubleBookedIndices_.includes(index);
  }

  protected isExpanded_(index: number) {
    return index === this.expandedEventIndex_;
  }

  protected getVisibleEvents_(): VisibleCalendarEvent[] {
    if (!this.widgetPlatformEnabled_) {
      return this.events.map(
          (event, index) => ({event, index, additionalEventsCount: 0}));
    }

    const visible: VisibleCalendarEvent[] = [];
    const upcomingByStartTime = new Map<bigint, VisibleCalendarEvent>();
    for (let index = 0; index < this.events.length; index++) {
      const event = this.events[index]!;
      if (toJsTimestamp(event.endTime) <= this.lastUpdatedMs_) {
        continue;
      }
      if (this.isExpanded_(index) || this.isDoubleBooked_(index)) {
        visible.push({event, index, additionalEventsCount: 0});
        continue;
      }
      const startKey = event.startTime.internalValue;
      const existing = upcomingByStartTime.get(startKey);
      if (existing) {
        existing.additionalEventsCount++;
      } else {
        const entry: VisibleCalendarEvent = {
          event,
          index,
          additionalEventsCount: 0,
        };
        upcomingByStartTime.set(startKey, entry);
        visible.push(entry);
      }
    }
    return visible;
  }

  protected onSeeMoreClick_() {
    this.dispatchEvent(new Event('usage', {composed: true, bubbles: true}));
    recordCalendarAction(CalendarAction.SEE_MORE_CLICKED, this.moduleName);
  }

  // Sort events to move expanded events before any of its double booked
  // events.
  private sortEvents_() {
    const expandedEvent = this.events[this.expandedEventIndex_];
    assert(expandedEvent);
    const firstDoubleBookedEventIndex =
        this.events.findIndex((calendarEvent: CalendarEvent) => {
          return calendarEvent.startTime.internalValue ===
              expandedEvent.startTime.internalValue;
        });

    if (firstDoubleBookedEventIndex < this.expandedEventIndex_) {
      this.events.splice(this.expandedEventIndex_, 1);
      this.expandedEventIndex_ = firstDoubleBookedEventIndex;
      this.events.splice(this.expandedEventIndex_, 0, expandedEvent);
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-calendar': CalendarElement;
  }
}

customElements.define(CalendarElement.is, CalendarElement);
