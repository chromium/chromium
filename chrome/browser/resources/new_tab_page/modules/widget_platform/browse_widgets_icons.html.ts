// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon/cr_iconset.js';

import {getTrustedHTML} from 'chrome://resources/js/static_types.js';

const div = document.createElement('div');
div.innerHTML = getTrustedHTML`
<cr-iconset name="ntp-browse-widgets" size="24">
  <svg>
    <defs>
      <g id="browse" viewBox="0 0 24 24" fill="none" stroke="currentColor"
          stroke-width="1.8">
        <rect x="4" y="4" width="6.5" height="6.5" rx="1.5"></rect>
        <rect x="13.5" y="4" width="6.5" height="6.5" rx="1.5"></rect>
        <rect x="4" y="13.5" width="6.5" height="6.5" rx="1.5"></rect>
        <path d="M16.75 13.5v6.5M13.5 16.75H20" stroke-linecap="round"></path>
      </g>
    </defs>
  </svg>
</cr-iconset>`;

const iconsets = div.querySelectorAll('cr-iconset');
for (const iconset of iconsets) {
  document.head.appendChild(iconset);
}
