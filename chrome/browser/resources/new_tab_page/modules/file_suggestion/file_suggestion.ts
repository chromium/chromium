// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '../widget_platform/widget_sign_in_prompt.js';

import {assert, assertNotReachedCase} from 'chrome://resources/js/assert.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {File} from '../../file_suggestion.mojom-webui.js';
import {RecommendationType, TimeBucket} from '../../file_suggestion.mojom-webui.js';
import {I18nMixinLit, loadTimeData} from '../../i18n_setup.js';
import {recordEnumeration, recordSmallCount} from '../../metrics_utils.js';

import {getCss} from './file_suggestion.css.js';
import {getHtml} from './file_suggestion.html.js';

/**
 * Actions the user can perform within a file suggestion module (Drive,
 * MicrosoftFiles). This enum must match the numbering for NTPFileAction in
 * histogram/enums.xml. These values are persisted to logs. Entries should not
 * be renumbered, removed or reused.
 */
// LINT.IfChange(FileAction)
export enum FileAction {
  FILE_SUGGESTION_CLICKED = 0,
  SEE_MORE_CLICKED = 1,
  MAX_VALUE = SEE_MORE_CLICKED,
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/new_tab_page/enums.xml:NTPFileAction)

type FileType = 'sheet'|'doc'|'slide'|'pdf'|'other';

interface WidgetFileItem {
  file: File;
  originalIndex: number;
}

interface WidgetSection {
  bucket: TimeBucket;
  label: string;
  items: WidgetFileItem[];
}

export interface FileSuggestionElement {
  $: {
    files: HTMLElement,
  };
}

const FileSuggestionElementBase = I18nMixinLit(CrLitElement);

/**
 * Shared component for file modules, which serve as an inside look to recent
 * activity within a user's Google Drive or Microsoft Sharepoint.
 */
export class FileSuggestionElement extends FileSuggestionElementBase {
  static get is() {
    return 'ntp-file-suggestion';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      files: {type: Array},
      moduleName: {type: String},
      seeMoreUrl: {type: String},
      seeMoreText: {type: String},
      seeMoreAriaLabel: {type: String},
      showSignInPrompt: {type: Boolean},
      zeroStateIconUrl: {type: String},
      widgetPlatformEnabled_: {
        type: Boolean,
        reflect: true,
        attribute: 'widget-platform-enabled',
      },
      visibleSections_: {type: Array},
    };
  }

  accessor files: File[] = [];
  accessor moduleName: string = '';
  accessor seeMoreUrl: string = '';
  accessor seeMoreText: string = '';
  accessor seeMoreAriaLabel: string = '';
  accessor showSignInPrompt: boolean = false;
  accessor zeroStateIconUrl: string = '';
  protected accessor widgetPlatformEnabled_: boolean =
      loadTimeData.getBoolean('widgetPlatformEnabled');
  protected accessor visibleSections_: WidgetSection[] = [];
  private resizeObserver_: ResizeObserver|null = null;

  override connectedCallback() {
    super.connectedCallback();
    this.observeContainer_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    if (this.resizeObserver_) {
      this.resizeObserver_.disconnect();
      this.resizeObserver_ = null;
    }
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (this.widgetPlatformEnabled_ && changedProperties.has('files')) {
      this.visibleSections_ = this.computeSections_(this.files);
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.observeContainer_();
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (this.widgetPlatformEnabled_ &&
        (changedProperties.has('files') ||
         changedProperties.has('showSignInPrompt'))) {
      this.updateVisibleItems_();
    }
  }

  private observeContainer_() {
    if (!this.isConnected || !this.widgetPlatformEnabled_ ||
        this.resizeObserver_) {
      return;
    }
    const container = this.shadowRoot.querySelector<HTMLElement>('#filesList');
    if (container) {
      this.resizeObserver_ = new ResizeObserver(() => {
        this.updateVisibleItems_();
      });
      this.resizeObserver_.observe(container);
    }
  }

  private updateVisibleItems_() {
    const container = this.shadowRoot.querySelector<HTMLElement>('#filesList');
    if (!container) {
      return;
    }
    this.removeAttribute('compact-hero');
    const sections =
        Array.from(container.querySelectorAll<HTMLElement>('.section-group'));
    if (sections.length === 0) {
      return;
    }

    // Unhide all candidate sections and rows before measuring so growing the
    // widget reveals previously hidden items.
    for (const section of sections) {
      section.hidden = false;
      for (const row of section.querySelectorAll<HTMLElement>('.widget-file')) {
        row.hidden = false;
      }
    }

    const containerRect = container.getBoundingClientRect();
    if (containerRect.height <= 0) {
      return;
    }

    // Fall back to a compact first row if the container is shorter than the
    // hero card.
    const firstRow = sections[0]!.querySelector<HTMLElement>('.widget-file');
    if (firstRow &&
        firstRow.getBoundingClientRect().height > containerRect.height + 0.5) {
      this.setAttribute('compact-hero', '');
    }

    // Hide any row extending past the list bottom and hide any section left
    // without visible rows so section headers are never orphaned.
    const maxBottom = containerRect.bottom + 0.5;
    let overflowed = false;
    for (const section of sections) {
      let visibleRows = 0;
      for (const row of section.querySelectorAll<HTMLElement>('.widget-file')) {
        if (overflowed || row.getBoundingClientRect().bottom > maxBottom) {
          row.hidden = true;
          overflowed = true;
        } else {
          visibleRows++;
        }
      }
      section.hidden = visibleRows === 0;
    }
  }

  private getBucketLabel_(bucket: TimeBucket): string {
    switch (bucket) {
      case TimeBucket.kToday:
        return '';
      case TimeBucket.kYesterday:
        return this.i18n('modulesDriveYesterday');
      case TimeBucket.kEarlierThisWeek:
        return this.i18n('modulesDriveEarlierThisWeek');
      case TimeBucket.kLastWeek:
        return this.i18n('modulesDriveLastWeek');
      case TimeBucket.kEarlierThisMonth:
        return this.i18n('modulesDriveEarlierThisMonth');
      case TimeBucket.kEarlier:
        return this.i18n('modulesDriveEarlier');
      default:
        assertNotReachedCase(bucket);
    }
  }

  private computeSections_(files: File[]): WidgetSection[] {
    if (files.length === 0) {
      return [];
    }

    const bucketOrder: TimeBucket[] = [
      TimeBucket.kToday,
      TimeBucket.kYesterday,
      TimeBucket.kEarlierThisWeek,
      TimeBucket.kLastWeek,
      TimeBucket.kEarlierThisMonth,
      TimeBucket.kEarlier,
    ];
    const grouped = new Map<TimeBucket, WidgetFileItem[]>();
    for (const bucket of bucketOrder) {
      grouped.set(bucket, []);
    }

    files.forEach((file, index) => {
      const bucket = file.timeBucket ?? TimeBucket.kToday;
      const list = grouped.get(bucket) ?? grouped.get(TimeBucket.kToday)!;
      list.push({file, originalIndex: index});
    });

    const sections: WidgetSection[] = [];
    for (const bucket of bucketOrder) {
      const items = grouped.get(bucket)!;
      if (items.length === 0) {
        continue;
      }
      // The first non-empty bucket holds the hero row and has no section
      // header.
      const label = sections.length === 0 ? '' : this.getBucketLabel_(bucket);
      sections.push({bucket, label, items});
    }
    return sections;
  }

  protected getFileType_(iconUrl: string): FileType {
    if (iconUrl.includes('spreadsheet')) {
      return 'sheet';
    }
    if (iconUrl.includes('application/vnd.google-apps.document') ||
        iconUrl.includes('wordprocessingml')) {
      return 'doc';
    }
    if (iconUrl.includes('presentation')) {
      return 'slide';
    }
    if (iconUrl.includes('application/pdf')) {
      return 'pdf';
    }
    return 'other';
  }

  private recordFileAction_(action: FileAction) {
    recordEnumeration(
        `NewTabPage.${this.moduleName}.UserAction`, action,
        FileAction.MAX_VALUE + 1);
  }

  protected onFileClick_(e: Event) {
    const clickFileEvent = new Event('usage', {composed: true, bubbles: true});
    this.dispatchEvent(clickFileEvent);
    const currentTarget = e.currentTarget as HTMLElement;
    const index = Number(currentTarget.dataset['index']);
    recordSmallCount(`NewTabPage.${this.moduleName}.FileClick`, index);
    const file = this.files[index];
    assert(file);
    if (file.recommendationType !== null) {
      recordEnumeration(
          `NewTabPage.${this.moduleName}.RecommendationTypeClick`,
          file.recommendationType, RecommendationType.MAX_VALUE + 1);
    }
    this.recordFileAction_(FileAction.FILE_SUGGESTION_CLICKED);
  }

  protected onSeeMoreClick_() {
    this.dispatchEvent(new Event('usage', {composed: true, bubbles: true}));
    this.recordFileAction_(FileAction.SEE_MORE_CLICKED);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-file-suggestion': FileSuggestionElement;
  }
}

customElements.define(FileSuggestionElement.is, FileSuggestionElement);
