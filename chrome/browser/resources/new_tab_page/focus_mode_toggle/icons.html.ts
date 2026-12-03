// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon/cr_iconset.js';

import {getTrustedHTML} from 'chrome://resources/js/static_types.js';

const div = document.createElement('div');
div.innerHTML = getTrustedHTML`
<cr-iconset name="ntp-focus-mode-toggle" size="24">
  <svg>
    <defs>
      <g id="focus" viewBox="0 0 24 24" fill="none" stroke="currentColor"
          stroke-width="1.7">
        <circle cx="12" cy="12" r="8.5"></circle>
        <circle cx="12" cy="12" r="3.3"></circle>
        <path d="M12 8.7h7.8M9.1 13.7L5.2 6.9M14.9 13.7l-3.9 6.8"></path>
      </g>
      <g id="start" viewBox="0 0 24 24" fill="none" stroke="currentColor"
          stroke-width="1.7">
        <rect x="4" y="4" width="6.5" height="6.5" rx="2"></rect>
        <rect x="13.5" y="4" width="6.5" height="6.5" rx="2"></rect>
        <rect x="4" y="13.5" width="6.5" height="6.5" rx="2"></rect>
        <rect x="13.5" y="13.5" width="6.5" height="6.5" rx="2"></rect>
      </g>
    </defs>
  </svg>
</cr-iconset>`;

const iconsets = div.querySelectorAll('cr-iconset');
for (const iconset of iconsets) {
  document.head.appendChild(iconset);
}
