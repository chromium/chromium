// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import {EXACT_MATCH_TOOLTIP, SEMANTIC_MATCH_TOOLTIP} from './memory_banks_search.js';

/**
 * Returns pills showing how an entry matched the search query: "Exact" for a
 * keyword match, "Semantic" for a semantic match, or both. Returns nothing if
 * the entry matched neither way, e.g. when there is no search query.
 *
 * @param containerClass Extra class for the pills container, used to position
 *     it differently in the table and card views.
 */
export function getHtml(
    isKeywordMatch: boolean, isSemanticMatch: boolean,
    containerClass: string = '') {
  // clang-format off
  return html`
${isKeywordMatch || isSemanticMatch ? html`
  <span class="match-badges ${containerClass}">
    ${isKeywordMatch ? html`
      <span class="match-badge exact-match-badge"
          title="${EXACT_MATCH_TOOLTIP}">
        Exact
      </span>
    ` : ''}
    ${isSemanticMatch ? html`
      <span class="match-badge semantic-match-badge"
          title="${SEMANTIC_MATCH_TOOLTIP}">
        Semantic
      </span>
    ` : ''}
  </span>
` : ''}`;
  // clang-format on
}
