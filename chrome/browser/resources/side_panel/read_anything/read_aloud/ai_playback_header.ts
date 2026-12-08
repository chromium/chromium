// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_icon/cr_icon.js';
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import '//resources/cr_elements/icons.html.js';
import '../app/icons.html.js';

import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {ToolbarEvent} from '../content/read_anything_types.js';

import {getCss} from './ai_playback_header.css.js';
import {getHtml} from './ai_playback_header.html.js';
import {AiFeedbackState} from './ai_playback_types.js';

export class AiPlaybackHeaderElement extends CrLitElement {
  static get is() {
    return 'ai-playback-header';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      feedbackState: {type: String},
    };
  }

  accessor feedbackState: AiFeedbackState = AiFeedbackState.NONE;
  protected readonly isFeedbackAllowed_: boolean =
      loadTimeData.getBoolean('aiPlaybackFeedbackAllowed');

  protected isThumbsUpSelected_(): boolean {
    return this.feedbackState === AiFeedbackState.THUMBS_UP;
  }

  protected isThumbsDownSelected_(): boolean {
    return this.feedbackState === AiFeedbackState.THUMBS_DOWN;
  }

  protected onThumbsUpClick_() {
    this.fire(ToolbarEvent.AI_THUMBS_UP);
  }

  protected onThumbsDownClick_() {
    this.fire(ToolbarEvent.AI_THUMBS_DOWN);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ai-playback-header': AiPlaybackHeaderElement;
  }
}

customElements.define(AiPlaybackHeaderElement.is, AiPlaybackHeaderElement);
