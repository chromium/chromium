// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_chip/cr_chip.js';

import {assert} from 'chrome://resources/js/assert.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {Time} from 'chrome://resources/mojo/mojo/public/mojom/base/time.mojom-webui.js';

import type {CalendarEvent} from '../../calendar_data.mojom-webui.js';
import {I18nMixinLit, loadTimeData} from '../../i18n_setup.js';
import {recordSmallCount} from '../../metrics_utils.js';
import {WindowProxy} from '../../window_proxy.js';

import {getCss} from './calendar_event.css.js';
import {getHtml} from './calendar_event.html.js';
import {CalendarAction, recordCalendarAction, toJsTimestamp} from './common.js';

const kAttachmentScrollFadeBuffer: number = 4;
const kMillisecondsInMinute: number = 60000;
const kMinutesInHour: number = 60;

export interface CalendarEventElement {
  $: {
    header: HTMLAnchorElement,
    startTime: HTMLElement,
    timeStatus: HTMLElement,
    title: HTMLElement,
  };
}

const CalendarEventElementBase = I18nMixinLit(CrLitElement);

/**
 * The calendar event element for displaying a single event.
 */
export class CalendarEventElement extends CalendarEventElementBase {
  static get is() {
    return 'ntp-calendar-event';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      additionalEventsCount: {type: Number},

      doubleBooked: {
        type: Boolean,
        reflect: true,
      },

      event: {type: Object},

      expanded: {
        type: Boolean,
        reflect: true,
      },

      index: {type: Number},
      moduleName: {type: String},
      attachmentListClass_: {type: String},
      conferenceLabel_: {type: String},
      formattedEndTime_: {type: String},
      formattedStartTime_: {type: String},
      timeStatus_: {type: String},
    };
  }

  accessor additionalEventsCount: number = 0;
  accessor doubleBooked: boolean = false;
  accessor event: CalendarEvent = {
    title: '',
    startTime: {internalValue: BigInt(0)},
    endTime: {internalValue: BigInt(0)},
    url: '',
    attachments: [],
    location: null,
    conferenceUrl: null,
    isAccepted: false,
    hasOtherAttendee: false,
  };
  accessor expanded: boolean = false;
  accessor index: number = -1;
  accessor moduleName: string = '';

  protected readonly widgetPlatformEnabled_: boolean =
      loadTimeData.getBoolean('widgetPlatformEnabled');
  protected accessor attachmentListClass_: string = '';
  protected accessor conferenceLabel_: string = '';
  protected accessor formattedEndTime_: string = '';
  protected accessor formattedStartTime_: string = '';
  private intersectionObserver_: IntersectionObserver|null = null;
  protected accessor timeStatus_: string = '';

  override connectedCallback() {
    super.connectedCallback();
    this.toggleAttribute(
        'widget-platform-enabled', this.widgetPlatformEnabled_);
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('event')) {
      this.formattedStartTime_ =
          this.computeFormattedTime_(this.event.startTime);
      if (this.widgetPlatformEnabled_) {
        this.formattedEndTime_ = this.event.endTime.internalValue ?
            this.computeFormattedTime_(this.event.endTime) :
            '';
        this.conferenceLabel_ = this.computeConferenceLabel_();
      }
    }

    if (changedProperties.has('event') || changedProperties.has('expanded')) {
      this.timeStatus_ = this.computeTimeStatus_();
    }
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    if (!this.widgetPlatformEnabled_ &&
        (changedProperties.has('event') || changedProperties.has('expanded')) &&
        (this.expanded && this.showAttachments_())) {
      const attachmentList = this.renderRoot.querySelector('#attachmentList');
      if (attachmentList && attachmentList.children.length > 1) {
        const attachments = attachmentList.children;
        this.intersectionObserver_ =
            new IntersectionObserver(() => this.updateAttachmentListClass_(), {
              root: attachmentList,
              threshold: 1.0,
            });
        const firstAttachment = attachments[0]!;
        assert(firstAttachment);
        this.intersectionObserver_.observe(firstAttachment);
        const lastAttachment = attachments[attachments.length - 1];
        assert(lastAttachment);
        this.intersectionObserver_.observe(lastAttachment);
      }
    }
  }

  private computeFormattedTime_(time: Time): string {
    const offsetDate = toJsTimestamp(time);
    const dateObj = new Date(offsetDate);
    const formatter = Intl.DateTimeFormat(undefined, {timeStyle: 'short'});
    if (this.widgetPlatformEnabled_) {
      return formatter.formatToParts(dateObj)
          .filter(part => part.type !== 'dayPeriod')
          .map(part => part.value)
          .join('')
          .trim();
    }
    // Remove extra spacing and make AM/PM lower case.
    return formatter.format(dateObj).replace(' AM', 'am').replace(' PM', 'pm');
  }

  private computeConferenceLabel_(): string {
    if (!this.event.conferenceUrl) {
      return '';
    }
    try {
      const hostname = new URL(this.event.conferenceUrl).hostname;
      if (hostname === 'meet.google.com') {
        return this.i18n('modulesCalendarConferenceMeet');
      }
      if (hostname === 'teams.microsoft.com' || hostname === 'teams.live.com') {
        return this.i18n('modulesCalendarConferenceTeams');
      }
      if (hostname === 'zoom.us' || hostname.endsWith('.zoom.us')) {
        return this.i18n('modulesCalendarConferenceZoom');
      }
    } catch {
      return '';
    }
    return '';
  }

  protected showRightMeta_(): boolean {
    if (!this.expanded &&
        (this.additionalEventsCount > 0 || this.doubleBooked)) {
      return true;
    }
    return !!(this.event.location || this.conferenceLabel_);
  }

  protected showJoinButton_(): boolean {
    return this.widgetPlatformEnabled_ &&
        (this.expanded || this.doubleBooked) && this.showConferenceButton_();
  }

  protected getAlsoAtText_(): string {
    return this.i18n('modulesCalendarAlsoAt', this.formattedStartTime_);
  }

  protected getAdditionalEventsText_(): string {
    return this.i18n(
        'modulesCalendarMoreAtTime', this.additionalEventsCount.toString(),
        this.formattedStartTime_);
  }

  protected getEndTimeText_(): string {
    return this.i18n('modulesCalendarUntilTime', this.formattedEndTime_);
  }

  private computeTimeStatus_(): string {
    if (!this.expanded) {
      return '';
    }

    // Start time of event in milliseconds since Windows epoch.
    const startTime = toJsTimestamp(this.event.startTime);
    // Current time in milliseconds since Windows epoch.
    const now = WindowProxy.getInstance().currentTimeMs();

    const minutesUntilMeeting =
        Math.round((startTime - now) / kMillisecondsInMinute);
    if (minutesUntilMeeting <= 0) {
      return this.i18n('modulesCalendarInProgress');
    }

    if (minutesUntilMeeting < kMinutesInHour) {
      return this.i18n('modulesCalendarInXMin', minutesUntilMeeting.toString());
    }

    const hoursUntilMeeting = minutesUntilMeeting / kMinutesInHour;
    return this.i18n(
        'modulesCalendarInXHr', Math.round(hoursUntilMeeting).toString());
  }

  protected isAttachmentDisabled_(index: number): boolean {
    const attachment = this.event.attachments[index];
    assert(attachment);
    return !attachment.resourceUrl;
  }

  protected onAttachmentClick_(e: Event) {
    this.dispatchEvent(new Event('usage', {composed: true, bubbles: true}));
    recordCalendarAction(CalendarAction.ATTACHMENT_CLICKED, this.moduleName);
    const currentTarget = e.currentTarget as HTMLElement;
    const index = Number(currentTarget.dataset['index']);
    assert(this.event.attachments[index]);
    const resourceUrl = this.event.attachments[index].resourceUrl;
    if (resourceUrl) {
      WindowProxy.getInstance().navigate(resourceUrl);
    }
  }

  protected onVideoConferenceClick_() {
    this.dispatchEvent(new Event('usage', {composed: true, bubbles: true}));
    recordCalendarAction(
        CalendarAction.CONFERENCE_CALL_CLICKED, this.moduleName);
    WindowProxy.getInstance().navigate(this.event.conferenceUrl!);
  }

  protected onHeaderClick_() {
    this.dispatchEvent(new Event('usage', {composed: true, bubbles: true}));
    let action = CalendarAction.BASIC_EVENT_HEADER_CLICKED;
    if (this.expanded) {
      action = CalendarAction.EXPANDED_EVENT_HEADER_CLICKED;
    } else if (this.doubleBooked) {
      action = CalendarAction.DOUBLE_BOOKED_EVENT_HEADER_CLICKED;
    }
    recordCalendarAction(action, this.moduleName);
    recordSmallCount(
        `NewTabPage.${this.moduleName}.EventClickIndex`, this.index);
  }

  protected getConferenceButtonAriaLabel_(): string {
    return this.i18n('modulesCalendarJoinMeetingButtonAcc', this.event.title);
  }

  protected showConferenceButton_(): boolean {
    return !!this.event.conferenceUrl;
  }

  protected showAttachments_(): boolean {
    return this.event.attachments.length > 0;
  }

  protected showLocation_(): boolean {
    return !!this.event.location;
  }

  private updateAttachmentListClass_() {
    const attachmentList = this.renderRoot.querySelector('#attachmentList');
    if (!attachmentList) {
      this.attachmentListClass_ = '';
      return;
    }
    const scrollableRight =
        (attachmentList.scrollWidth - attachmentList.scrollLeft -
         kAttachmentScrollFadeBuffer) > attachmentList.clientWidth;
    const scrollableLeft =
        attachmentList.scrollLeft - kAttachmentScrollFadeBuffer > 0;

    if (scrollableRight && scrollableLeft) {
      this.attachmentListClass_ = 'scrollable';
    } else if (scrollableRight) {
      this.attachmentListClass_ = 'scrollable-right';
    } else if (scrollableLeft) {
      this.attachmentListClass_ = 'scrollable-left';
    } else {
      this.attachmentListClass_ = '';
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-calendar-event': CalendarEventElement;
  }
}

customElements.define(CalendarEventElement.is, CalendarEventElement);
