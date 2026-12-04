// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '/strings.m.js';
import '//resources/cr_elements/cr_toast/cr_toast.js';

import type {CrToastElement} from '//resources/cr_elements/cr_toast/cr_toast.js';
import {assertNotReachedCase} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';
import {browserProxyFactory, DownstreamDeliveryStatus, MessageDirection} from './browser_actuator_internals.mojom-webui.js';
import type {RecordedEvent, SessionSummary} from './browser_actuator_internals.mojom-webui.js';

// TODO(crbug.com/567639192): Truncate only individual `proto_payload` values in
// the backend so transport envelope metadata (sequence numbers, capabilities,
// and subsequent typed_payloads) is always preserved.
const TRUNCATION_SIZE = '8 KB';
export const TRUNCATED_LABEL = `(truncated at ${TRUNCATION_SIZE})`;
export const TRUNCATED_NOTE =
    `Message truncated by the browser at ${TRUNCATION_SIZE}. ` +
    'The text above is incomplete.';

export interface BrowserActuatorInternalsAppElement {
  $: {
    copyToast: CrToastElement,
  };
}

export class BrowserActuatorInternalsAppElement extends CrLitElement {
  static get is() {
    return 'browser-actuator-internals-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      sessions_: {type: Array},
    };
  }

  protected readonly actorTaskUiSupported_: boolean =
      loadTimeData.getBoolean('actorTaskUiSupported');
  protected accessor sessions_: SessionSummary[] = [];

  override connectedCallback() {
    super.connectedCallback();
    browserProxyFactory.getInstance().handler.getSessionHistory().then(
        ({sessions}) => {
          this.sessions_ = sessions;
        });
  }

  protected onShowActorTaskUiClick_() {
    browserProxyFactory.getInstance().handler.showActorTaskUi();
  }

  protected onHideActorTaskUiClick_() {
    browserProxyFactory.getInstance().handler.hideActorTaskUi();
  }

  protected getEventsSummary_(session: SessionSummary): string {
    if (session.events.length < session.totalEvents) {
      return `Events (showing ${session.events.length} of ${
          session.totalEvents})`;
    }
    return `Events (${session.events.length})`;
  }

  protected getDirectionLabel_(direction: MessageDirection): string {
    return direction === MessageDirection.kDownstream ? 'Downstream' :
                                                        'Upstream';
  }

  protected getDirectionClass_(direction: MessageDirection): string {
    return direction === MessageDirection.kDownstream ? 'downstream' :
                                                        'upstream';
  }

  protected getStatusLabel_(event: RecordedEvent): string {
    if (event.direction === MessageDirection.kUpstream) {
      if (event.httpResponseCode === 0) {
        return 'Pending/Unknown';
      }
      if (event.httpResponseCode < 0) {
        return `Error (${event.httpResponseCode})`;
      }
      return `HTTP ${event.httpResponseCode}`;
    }

    switch (event.downstreamStatus) {
      case DownstreamDeliveryStatus.kSuccess:
        return 'Success';
      case DownstreamDeliveryStatus.kFailure:
        return 'Failure';
      case DownstreamDeliveryStatus.kUnknown:
        return 'Unknown';
      default:
        assertNotReachedCase(event.downstreamStatus);
    }
  }

  protected formatTime_(time: Date|null): string {
    if (!time || Number.isNaN(time.getTime())) {
      return 'N/A';
    }
    return time.toISOString();
  }

  protected async onExportClick_() {
    const sessionIds = this.sessions_.map(session => session.sessionId);
    const {json} =
        await browserProxyFactory.getInstance().handler.exportSessionHistory(
            sessionIds);
    if (!json) {
      return;
    }
    const timestamp = new Date().toISOString().replace(/[:.]/g, '-');
    this.downloadJson_(json, `browser-actuator-sessions-${timestamp}.json`);
  }

  protected async onCopyClick_() {
    const sessionIds = this.sessions_.map(session => session.sessionId);
    const {json} =
        await browserProxyFactory.getInstance().handler.exportSessionHistory(
            sessionIds);
    if (!json) {
      return;
    }
    await navigator.clipboard.writeText(json);
    await this.$.copyToast.show();
  }

  private downloadJson_(json: string, filename: string) {
    const blob = new Blob([json], {type: 'application/json'});
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = filename;
    a.click();
    URL.revokeObjectURL(url);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'browser-actuator-internals-app': BrowserActuatorInternalsAppElement;
  }
}

customElements.define(
    BrowserActuatorInternalsAppElement.is, BrowserActuatorInternalsAppElement);
