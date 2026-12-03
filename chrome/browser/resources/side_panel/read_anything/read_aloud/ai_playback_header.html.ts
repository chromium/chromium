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
<!--_html_template_end_-->`;
  // clang-format on
}
