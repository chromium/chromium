// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_icon/cr_icon.js';
import '../app/icons.html.js';

import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {getCss} from './ai_playback_header.css.js';
import {getHtml} from './ai_playback_header.html.js';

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
}

declare global {
  interface HTMLElementTagNameMap {
    'ai-playback-header': AiPlaybackHeaderElement;
  }
}

customElements.define(AiPlaybackHeaderElement.is, AiPlaybackHeaderElement);
