// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {ActorTaskViewerAppElement} from './app.js';

export function getHtml(this: ActorTaskViewerAppElement) {
  return html`<h1>Actor Task Viewer (debug)</h1>`;
}
