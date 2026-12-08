// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {AiPlaybackHeaderElement} from './ai_playback_header.js';

export function getHtml(this: AiPlaybackHeaderElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
<cr-icon id="icon" icon="read-anything-20:spark" aria-hidden="true"></cr-icon>
<span id="title">$i18n{aiPlaybackHeaderTitle}</span>
<!-- TODO(crbug.com/519191153): Add the playback duration once it is
     available. -->
<!-- TODO(crbug.com/519192782): Gate feedback controls on
     UserFeedbackAllowed policy and non-OTR profiles. -->
<div class="separator" aria-hidden="true"></div>
<span id="feedbackActions" role="group" aria-labelledby="title">
  <cr-icon-button id="thumbsUp" class="feedback-button"
      iron-icon="${
          this.isThumbsUpSelected_() ? 'cr:thumb-up-filled' : 'cr:thumb-up'}"
      title="$i18n{aiPlaybackFeedbackUseful}"
      aria-label="$i18n{aiPlaybackFeedbackUseful}"
      @click="${this.onThumbsUpClick_}">
  </cr-icon-button>
  <cr-icon-button id="thumbsDown" class="feedback-button"
      iron-icon="${this.isThumbsDownSelected_() ? 'cr:thumb-down-filled' :
                                                  'cr:thumb-down'}"
      title="$i18n{aiPlaybackFeedbackNotUseful}"
      aria-label="$i18n{aiPlaybackFeedbackNotUseful}" aria-haspopup="dialog"
      @click="${this.onThumbsDownClick_}">
  </cr-icon-button>
</span>
<!--_html_template_end_-->`;
  // clang-format on
}
