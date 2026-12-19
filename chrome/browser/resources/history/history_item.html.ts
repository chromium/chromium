// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {HistoryItemElement} from './history_item.js';

export function getHtml(this: HistoryItemElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
<div id="main-container">
  <div id="background-clip" aria-hidden="true">
    <div id="background"></div>
  </div>
  <div id="date-accessed" class="card-title" role="row"
      aria-expanded="${
          this.isCollapsibleDayCardsEnabled_ ? !this.isCardCollapsed : ''}"
      aria-controls="${
          this.isCollapsibleDayCardsEnabled_ ? 'card-collapse' : ''}"
      @click="${this.onCardHeadingClick_}">
    <div role="rowheader">
      <div role="heading" aria-level="2">
        ${this.cardTitle_()}
      </div>
    </div>
    ${this.isCollapsibleDayCardsEnabled_ ? html`
      <cr-icon-button id="cardCollapseButton"
          iron-icon="${this.getCardCollapseIcon_()}"
          title="${this.getCardCollapseTitle_()}"
          aria-label="${this.getCardCollapseTitle_()}"
          aria-expanded="${!this.isCardCollapsed}">
      </cr-icon-button>
    ` : ''}
  </div>
  <cr-collapse id="card-collapse" ?opened="${!this.isCardCollapsed}"
      no-animation>
    <div role="row" @mousedown="${this.onRowMousedown_}"
        @click="${this.onRowClick_}">
      <div id="item-container" focus-row-container>
        <div role="gridcell" id="checkbox-cell">
          <cr-checkbox id="checkbox" .checked="${this.selected}"
              focus-row-control focus-type="cr-checkbox"
              @mousedown="${this.onCheckboxMousedown_}"
              @keydown="${this.onCheckboxSelectKeydown_}"
              @change="${this.onCheckboxChange_}" class="no-label"
              ?hidden="${this.selectionNotAllowed_}"
              .disabled="${this.selectionNotAllowed_}">
            ${this.getEntrySummary_()}
          </cr-checkbox>
        </div>
        <!-- ARIA hidden to avoid redundancy since timestamp is already part of
          |getEntrySummary_|. -->
        <span id="timeAccessed" aria-hidden="true">
          ${this.item?.readableTimestamp}
        </span>
        <div role="gridcell" id="item-info">
          <div id="item-info-row">
            <div id="title-and-domain">
              <a href="${this.item?.url}" id="link" class="website-link"
                  focus-row-control focus-type="link"
                  title="${this.item?.title}" @click="${this.onLinkClick_}"
                  @auxclick="${this.onLinkAuxclick_}"
                  @contextmenu="${this.onLinkContextmenu_}"
                  aria-describedby="${this.getAriaDescribedByForHeading_()}">
                <div class="website-icon" id="icon"></div>
                ${this.shouldShowActorIconNextToFavicon_() ? html`
                  <cr-icon id="actor-icon" icon="${this.actorIconClass_()}">
                  </cr-icon>
                ` : ''}
                <history-searched-label class="website-title"
                    title="${this.item?.title}"
                    search-term="${this.searchTerm}">
                </history-searched-label>
<if expr="is_android">
                <span id="domain">${this.item?.domain}</span>
</if>
              </a>
<if expr="not is_android">
              <span id="domain">${this.item?.domain}</span>
</if>
            </div>
            <div id="icons">
              ${this.shouldShowActorTooltip_() ? html`
                <cr-tooltip-icon id="actor-icon"
                    icon-class="${this.actorIconClass_()}"
                    tooltip-text="$i18n{actorTaskTooltip}"
                    icon-aria-label="$i18n{actorTaskTooltip}">
                </cr-tooltip-icon>
              ` : ''}
              ${this.item?.starred ? html`
                <cr-icon-button id="bookmark-star" iron-icon="cr:star-filled"
                    @click="${this.onRemoveBookmarkClick_}"
                    title="$i18n{removeBookmark}" aria-hidden="true">
                </cr-icon-button>
              ` : ''}
              ${this.isExpandable_() ? html`
                <cr-icon-button id="expand-button"
                    iron-icon="${this.getExpandIcon_()}"
                    title="$i18n{geminiKeyBrowsingActionsTitle}"
                    aria-controls="collapse" focus-row-control
                    focus-type="expand-button" @click="${this.onExpandClick_}"
                    aria-expanded="${this.isExpanded_}"
                    aria-describedby="${this.getAriaDescribedByForActions_()}">
                </cr-icon-button>
              ` : ''}
            </div>
          </div>
          ${this.isExpandable_() ? html`
            <cr-collapse id="collapse" ?opened="${this.isExpanded_}"
                @click="${this.onCollapseClick_}">
              <div id="expanded-container">
                <div class="critical-actions-title">
                  $i18n{geminiKeyBrowsingActionsTitle}
                </div>
                <div class="critical-actions-list" role="list"
                    aria-label="$i18n{geminiKeyBrowsingActionsTitle}">
                  ${this.getCriticalActionGroups_().map(
                      (group, groupIndex) => html`
                    <div class="critical-action-group" role="presentation">
                      <span class="critical-action-time"
                          id="critical-action-time-${groupIndex}"
                          aria-hidden="true">
                        ${this.getVisitTimeText_(group.visitTime)}
                      </span>
                      ${group.actions.length === 0 ? html`
                        <div class="critical-action-no-actions" role="listitem"
                            aria-describedby="critical-action-time-${
                                groupIndex}">
                          $i18n{criticalActionNoActionsLogged}
                        </div>
                      ` : ''}
                      ${group.actions.map(({action, flatIndex}) => html`
                        <div
                            class="critical-action-row ${
                                     this.hasLinkout_(action) ?
                                'with-linkout' :
                                ''}"
                            role="listitem" data-index="${flatIndex}"
                            focus-row-control focus-type="critical-action"
                            tabindex="0" aria-label="${action.label}"
                            aria-describedby="${
                                this.getCriticalActionAriaDescribedBy_(
                                    action, flatIndex, groupIndex)}"
                            @click="${this.onCriticalActionClick_}"
                            @keydown="${this.onCriticalActionKeydown_}">
                          <span class="critical-action-label">
                            ${action.label}
                          </span>
                          ${this.hasLinkout_(action) ? html`
                            <cr-icon id="critical-action-icon-${flatIndex}"
                                class="critical-action-button"
                                icon="cr:open-in-new" role="img"
                                title="${action.tooltip}" aria-label="${
                                    this.getCriticalActionAriaLabel_(action)}">
                            </cr-icon>
                          ` : ''}
                        </div>
                      `)}
                    </div>
                  `)}
                </div>
              </div>
            </cr-collapse>
          ` : ''}
        </div>
        <div role="gridcell" id="options">
          <cr-icon-button id="menuButton" iron-icon="cr:more-vert"
              focus-row-control focus-type="cr-menu-button"
              title="$i18n{actionMenuDescription}"
              @click="${this.onMenuButtonClick_}"
              @keydown="${this.onMenuButtonKeydown_}" aria-haspopup="menu"
              aria-describedby="${this.getAriaDescribedByForActions_()}">
          </cr-icon-button>
        </div>
      </div>
      ${this.item?.debug ? html`
        <div id="debug-container" aria-hidden="true">
          <div class="debug-info">DEBUG</div>
          <div class="debug-info"
              ?hidden="${!this.item?.debug.isUrlInLocalDatabase}">
            in local data
          </div>
          <div class="debug-info"
              ?hidden="${!this.item?.isUrlInRemoteUserData}">
            in remote data
          </div>
          <div class="debug-info"
              ?hidden="${!this.item?.debug.isUrlInLocalDatabase}">
            typed count: ${this.item?.debug.typedCount}
          </div>
          <div class="debug-info"
              ?hidden="${!this.item?.debug.isUrlInLocalDatabase}">
            visit count: ${this.item?.debug.visitCount}
          </div>
        </div>
      ` : ''}
      <div id="time-gap-separator"
          ?hidden="${!this.hasTimeGap || this.isExpanded_}">
      </div>
    </div>
  </cr-collapse>
</div>
<!--_html_template_end_-->`;
  // clang-format on
}
