// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {HistorySearchedLabelElement} from 'chrome/browser/resources/history/searched_label.js';
import {html} from 'ui/webui/resources/cr_elements/i18n_html.js';

export function getHtml(this: HistorySearchedLabelElement) {
  return html`<slot></slot>`;
}
