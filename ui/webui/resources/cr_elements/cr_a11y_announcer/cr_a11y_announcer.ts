// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {assert} from '//resources/js/assert.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {getCss} from './cr_a11y_announcer.css.js';
import {getHtml} from './cr_a11y_announcer.html.js';

/**
 * The CrA11yAnnouncerElement is a visually hidden element that reads out
 * messages to a screen reader. Messages are announced with ariaNotify() where
 * available, falling back to a live region otherwise. This is preferred over
 * IronA11yAnnouncer.
 * @fileoverview
 */

export type CrA11yAnnouncerMessagesSentEvent = CustomEvent<{
  messages: string[],
}>;



/**
 * 150ms seems to be around the minimum time required for screen readers to
 * read out consecutively queued messages.
 */
export const TIMEOUT_MS: number = 150;

/**
 * A map of an HTML element to its corresponding CrA11yAnnouncerElement. There
 * may be multiple CrA11yAnnouncerElements on a page, especially for cases in
 * which the DocumentElement's CrA11yAnnouncerElement becomes hidden or
 * deactivated (eg. when a modal dialog causes the CrA11yAnnouncerElement to
 * become inaccessible).
 */
const instances: Map<HTMLElement, CrA11yAnnouncerElement> = new Map();

export function getInstance(container: HTMLElement = document.body):
    CrA11yAnnouncerElement {
  if (instances.has(container)) {
    return instances.get(container)!;
  }
  assert(container.isConnected);
  const instance = document.createElement('cr-a11y-announcer');
  container.appendChild(instance);
  instances.set(container, instance);
  return instance;
}

export interface CrA11yAnnouncerElement {
  $: {
    messages: HTMLDivElement,
  };
}

export class CrA11yAnnouncerElement extends CrLitElement {
  static get is() {
    return 'cr-a11y-announcer';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  private currentTimeout_: number|null = null;
  private messages_: string[] = [];

  override disconnectedCallback() {
    super.disconnectedCallback();
    if (this.currentTimeout_ !== null) {
      clearTimeout(this.currentTimeout_);
      this.currentTimeout_ = null;
    }

    for (const [parent, instance] of instances) {
      if (instance === this) {
        instances.delete(parent);
        break;
      }
    }
  }

  announce(message: string, timeout: number = TIMEOUT_MS) {
    if (this.currentTimeout_ !== null) {
      clearTimeout(this.currentTimeout_);
      this.currentTimeout_ = null;
    }

    this.messages_.push(message);

    this.currentTimeout_ = setTimeout(() => {
      // <if expr="is_android">
      // TODO(crbug.com/326277796): Remove once
      // BrowserAccessibilityManagerAndroid handles ARIA_NOTIFICATIONS_POSTED.
      this.updateLiveRegion_();
      // </if>
      // <if expr="not is_android">
      const messagesDiv = this.$.messages;

      // Prefer ariaNotify(), which reliably announces every message, including
      // consecutive identical ones, without relying on live region heuristics.
      // ariaNotify() is gated by the Blink AriaNotify runtime feature, which is
      // not enabled on ChromeOS yet, so fall back to updating the live region
      // where it is unavailable. The notification is posted on #messages since
      // its explicit role guarantees it is included in the accessibility tree;
      // notifications posted on nodes outside of the tree are dropped.
      if (messagesDiv.ariaNotify) {
        for (const message of this.messages_) {
          messagesDiv.ariaNotify(message);
        }
      } else {
        this.updateLiveRegion_();
      }
      // </if>

      // Dispatch a custom event to allow consumers to know when certain alerts
      // have been sent to the screen reader.
      this.dispatchEvent(new CustomEvent(
          'cr-a11y-announcer-messages-sent',
          {bubbles: true, detail: {messages: this.messages_.slice()}}));

      this.messages_.length = 0;
      this.currentTimeout_ = null;
    }, timeout);
  }

  private updateLiveRegion_() {
    const messagesDiv = this.$.messages;
    messagesDiv.innerHTML = window.trustedTypes!.emptyHTML;

    // <if expr="is_macosx">
    // VoiceOver on Mac does not seem to consistently read out the contents of
    // a static alert element. Toggling the role of alert seems to force VO
    // to consistently read out the messages.
    messagesDiv.removeAttribute('role');
    messagesDiv.setAttribute('role', 'alert');
    // </if>

    for (const message of this.messages_) {
      const div = document.createElement('div');
      div.textContent = message;
      messagesDiv.appendChild(div);
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'cr-a11y-announcer': CrA11yAnnouncerElement;
  }
  interface HTMLElementEventMap {
    'cr-a11y-announcer-messages-sent': CrA11yAnnouncerMessagesSentEvent;
  }
}

customElements.define(CrA11yAnnouncerElement.is, CrA11yAnnouncerElement);
