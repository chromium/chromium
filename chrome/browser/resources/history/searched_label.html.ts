// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/cr_elements/i18n_html.js';

import type {HistorySearchedLabelElement} from './searched_label.js';

export function getHtml(this: HistorySearchedLabelElement) {
  return html`<slot></slot>`;
}
