// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/cr_elements/i18n_html.js';

import type {BookmarksAppElement} from './app.js';

export function getHtml(this: BookmarksAppElement) {
  return html`
<bookmarks-toolbar sidebar-width="${this.sidebarWidth_}" role="banner">
</bookmarks-toolbar>
<div id="main-container">
  <div
      class="cr-scrollable-top-shadow ${this.toolbarShadow_ ? 'force-on' : ''}">
  </div>
  <div id="sidebar">
    <div id="sidebar-folders" role="tree" aria-label="$i18n{sidebarAxLabel}">
      <bookmarks-folder-node item-id="0" depth="-1"></bookmarks-folder-node>
    </div>
    <managed-footnote></managed-footnote>
  </div>
  <cr-splitter id="splitter"></cr-splitter>
  <bookmarks-list @scroll="${this.onListScroll_}"></bookmarks-list>
</div>
<bookmarks-command-manager></bookmarks-command-manager>
<cr-toast-manager duration="10000">
  <cr-button @click="${this.onUndoClick_}" aria-label="$i18n{undoDescription}">
    $i18n{undo}
  </cr-button>
</cr-toast-manager>`;
}
