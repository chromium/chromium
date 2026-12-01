// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {getFaviconForPageURL} from '//resources/js/icon.js';
import {html} from '//resources/lit/v3_0/lit.rollup.js';

import {EntryType} from '../context_hub.mojom-webui.js';
import type {MemoryBankEntry} from '../context_hub.mojom-webui.js';

import type {MemoryBanksElement} from './memory_banks.js';
import {getHtml as getMatchBadgesHtml} from './memory_banks_match_badges.html.js';

export function getHtml(
    this: MemoryBanksElement, entry: MemoryBankEntry, index: number) {
  return html`
<a class="card ${this.isSelected(entry.id) ? 'selected' : ''}"
    href="${entry.url}" target="_blank">
  <cr-checkbox class="card-checkbox no-label" data-id="${entry.id}"
      ?checked="${this.isSelected(entry.id)}" @change="${this.onCheckboxChange}"
      @click="${this.onCheckboxClick}">
  </cr-checkbox>
  ${getMatchBadgesHtml(
      this.isKeywordMatch_(entry.id), this.isSemanticMatch_(entry.id),
      'card-match-badges')}
  ${entry.type === EntryType.kImage && entry.imageUrl ? html`
    <div class="card-body image-type">
      <img is="cr-auto-img" class="card-image-preview"
          auto-src="${entry.imageUrl}" alt="">
    </div>
  ` : ''}
  ${entry.type === EntryType.kTextSelection ? html`
    <div class="card-body">
      <p class="text-preview">"${entry.selectedText || ''}"</p>
    </div>
  ` : ''}
  ${entry.type === EntryType.kTab ? html`
    <div class="card-body tab-type">
      <cr-icon icon="cr:draft-filled"></cr-icon>
    </div>
  ` : ''}
  <div class="card-footer">
    <div class="footer-main">
      <div class="favicon"
          style="background-image: ${getFaviconForPageURL(entry.url, true)}">
      </div>
      <div class="meta-text">
        <span class="card-title" title="${entry.tabTitle}">
          ${entry.tabTitle}
        </span>
        <span class="card-date">${this.formatDate_(entry.timestamp)}</span>
      </div>
    </div>
    ${entry.tags && entry.tags.length > 0 ? html`
      <div class="card-tags">
        ${entry.tags.slice(0, 4).map(item => html`
          <span class="tag-pill" title="${item}">${item}</span>
        `)}
      </div>
    ` : ''}
    <cr-icon-button class="card-more-btn" iron-icon="cr:more-vert"
        title="More actions" data-index="${index}"
        @click="${this.onMoreActionsClick_}">
    </cr-icon-button>
  </div>
</a>`;
}
