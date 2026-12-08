// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SiteEntryElement} from './site_entry.js';

export function getHtml(this: SiteEntryElement) {
  return html`<!--_html_template_start_-->
<div id="collapseParent" focus-row-container>
  <div class="list-item ${this.getClassForIndex_()}">
    <div id="toggleButton" class="start row-aligned two-line text-elide"
        @click="${this.onSiteEntryClick_}" actionable
        aria-expanded="${this.expanded_}">
      <site-favicon .url="${this.getSiteGroupIcon_()}"></site-favicon>
      <div class="middle text-elide" id="displayName">
        <div class="site-representation">
          <span class="url-directionality text-elide">
            ${this.siteGroup?.displayName || ''}
          </span>
          <span class="secondary" ?hidden="${!this.getSiteGroupScheme_()}">
            &nbsp;$i18n{siteSettingsSiteRepresentationSeparator}&nbsp;
          </span>
          <span class="secondary" ?hidden="${!this.getSiteGroupScheme_()}">
            ${this.getSiteGroupScheme_()}
          </span>
        </div>
        <div class="second-line secondary">
          <span class="data-unit">${this.overallUsageString_}</span>
          <span id="cookies" ?hidden="${!this.siteGroup?.numCookies}">
            &middot; ${this.cookieString_}
          </span>
          <span id="extensionIdDescription" ?hidden="${!this.isExtension_()}">
            &middot; ${this.getExtensionIdDescription_()}
          </span>
        </div>
      </div>
      <cr-icon-button id="expandIcon"
          class="${this.expanded_ ? 'icon-expand-less' : 'icon-expand-more'}"
          ?hidden="${!this.isGrouped_()}"
          aria-label="${this.siteGroup?.displayName || ''}"
          aria-describedby="displayName" aria-expanded="${this.expanded_}"
          focus-row-control focus-type="expand">
      </cr-icon-button>
      <cr-icon-button class="subpage-arrow" ?hidden="${this.isGrouped_()}"
          aria-label="${this.getSubpageLabel_()}"
          aria-roledescription="$i18n{subpageArrowRoleDescription}"
          focus-row-control focus-type="show-detail">
      </cr-icon-button>
    </div>
    <div class="row-aligned">
      <div class="separator"></div>
      <cr-icon-button class="icon-delete-gray" id="removeSiteButton"
          title="${this.i18n(
              'siteSettingsCookieRemoveSite',
              this.siteGroup?.displayName || '')}"
          @click="${this.onRemoveClick_}" focus-row-control focus-type="remove">
      </cr-icon-button>
    </div>
  </div>

  <cr-lazy-render-lit id="originList"
      .template="${() => html`
        <cr-collapse id="collapseChild" ?opened="${this.expanded_}"
            no-animation>
          <div class="list-frame">
            ${this.sortedOrigins_.map((item, index) => html`
              <div class="list-item hr">
                <div class="start row-aligned list-item origin-link"
                    data-index="${index}" @click="${this.onOriginClick_}"
                    ?actionable="${!item.isPartitioned}">
                  <site-favicon .url="${item.origin}"></site-favicon>
                  <div class="site-representation middle text-elide">
                    <span id="originSiteRepresentation"
                        class="url-directionality text-elide">
                      ${this.originRepresentation(item.origin)}
                    </span>
                    <span class="secondary"
                        ?hidden="${!this.getOriginScheme_(item)}">
                      &nbsp;
                          $i18n{siteSettingsSiteRepresentationSeparator}
                          &nbsp;
                    </span>
                    <span class="secondary"
                        ?hidden="${!this.getOriginScheme_(item)}">
                      ${this.getOriginScheme_(item)}
                    </span>
                    <!--Define a spacing span so that when the direction is
                           rtl, the spacing is still showing correctly. This is
                           because the data-unit class is set to be ltr so the
                           padding will be in wrong place if we put padding in
                           that span.-->
                    <span class="spacing" ?hidden="${!item.usage}"></span>
                    <span class="secondary data-unit" ?hidden="${!item.usage}">
                      ${this.originUsages_[index] || ''}
                    </span>
                    <span class="secondary" ?hidden="${!item.numCookies}">
                      &nbsp;&middot;
                          ${this.cookiesNum_[index] || ''}
                    </span>
                    <span class="secondary" ?hidden="${!item.isPartitioned}">
                      &nbsp;&middot;
                          $i18n{siteSettingsSiteEntryPartitionedLabel}
                    </span>
                  </div>
                  <cr-icon-button class="subpage-arrow"
                      ?hidden="${item.isPartitioned}"
                      aria-label="${this.getOriginSubpageLabel_(item.origin)}"
                      aria-roledescription="$i18n{subpageArrowRoleDescription}"
                      focus-row-control focus-type="detailed-sites">
                  </cr-icon-button>
                </div>
                <div class="row-aligned">
                  <div class="separator"></div>
                  <cr-icon-button class="icon-delete-gray"
                      id="removeOriginButton"
                      title="${this.getRemoveOriginButtonTitle_(item.origin)}"
                      data-origin="${item.origin}" data-context="origin"
                      ?data-partitioned="${item.isPartitioned}"
                      @click="${this.onRemoveClick_}" focus-row-control
                      focus-type="remove">
                  </cr-icon-button>
                </div>
              </div>
            `)}
          </div>
        </cr-collapse>
      `}">
  </cr-lazy-render-lit>
</div>
<!--_html_template_end_-->`;
}
