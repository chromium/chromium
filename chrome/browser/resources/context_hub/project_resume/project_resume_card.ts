// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_icon/cr_icon.js';
import '//resources/cr_elements/icons.html.js';
import '../icons.html.js';

import {assertNotReachedCase} from '//resources/js/assert.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';

import {ProjectCardStatus, ProjectPendingActionType} from '../context_hub.mojom-webui.js';
import type {CalendarDate, ProjectCard, SourceReference} from '../context_hub.mojom-webui.js';
import {isWebUrl} from '../topics/topic_utils.js';

import {getCss} from './project_resume_card.css.js';
import {getHtml} from './project_resume_card.html.js';

export interface ResolvedSourceReference {
  url: string;
  title: string;
  icon: string;
  badgeLabel: string;
}

export interface ResolvedPendingAction {
  text: string;
  typeLabel: string;
  citations: ResolvedSourceReference[];
}

export interface ResolvedHighlight {
  text: string;
  citations: ResolvedSourceReference[];
}

export interface ResolvedResource {
  reason: string;
  source: ResolvedSourceReference;
}

function resolveSourceReference(ref: SourceReference|null|undefined):
    ResolvedSourceReference|null {
  if (!ref) {
    return null;
  }
  if (ref.gmail) {
    if (!isWebUrl(ref.gmail.messageUrl)) {
      return null;
    }
    return {
      url: ref.gmail.messageUrl,
      title: ref.gmail.subject.trim() || 'Gmail',
      icon: 'context-hub:mail',
      badgeLabel: 'Gmail',
    };
  }
  if (ref.drive) {
    if (!isWebUrl(ref.drive.url)) {
      return null;
    }
    return {
      url: ref.drive.url,
      title: ref.drive.name.trim() || 'Drive',
      icon: 'context-hub:description',
      badgeLabel: 'Drive',
    };
  }
  if (ref.chromeHistoryEntry) {
    if (!isWebUrl(ref.chromeHistoryEntry.url)) {
      return null;
    }
    return {
      url: ref.chromeHistoryEntry.url,
      title: ref.chromeHistoryEntry.title.trim() || ref.chromeHistoryEntry.url,
      icon: 'cr:open-in-new',
      badgeLabel: 'Web',
    };
  }
  if (ref.photos) {
    if (!isWebUrl(ref.photos.photosUrl)) {
      return null;
    }
    return {
      url: ref.photos.photosUrl,
      title: 'Google Photos',
      icon: 'cr:open-in-new',
      badgeLabel: 'Photos',
    };
  }
  if (ref.searchQuery) {
    if (!isWebUrl(ref.searchQuery.searchUrl)) {
      return null;
    }
    return {
      url: ref.searchQuery.searchUrl,
      title: ref.searchQuery.query.trim() || 'Search',
      icon: 'cr:search',
      badgeLabel: 'Search',
    };
  }
  return null;
}

function resolveSourceReferences(refs: SourceReference[]|undefined):
    ResolvedSourceReference[] {
  if (!refs) {
    return [];
  }
  const resolved: ResolvedSourceReference[] = [];
  for (const ref of refs) {
    const item = resolveSourceReference(ref);
    if (item) {
      resolved.push(item);
    }
  }
  return resolved;
}

function getStatusLabel(status: ProjectCardStatus): string {
  switch (status) {
    case ProjectCardStatus.kActive:
      return 'Active';
    case ProjectCardStatus.kWaiting:
      return 'Waiting';
    case ProjectCardStatus.kWindingDown:
      return 'Winding down';
    case ProjectCardStatus.kUnspecified:
      return '';
    default:
      assertNotReachedCase(status);
  }
}

function getStatusClass(status: ProjectCardStatus): string {
  switch (status) {
    case ProjectCardStatus.kActive:
      return 'status-active';
    case ProjectCardStatus.kWaiting:
      return 'status-waiting';
    case ProjectCardStatus.kWindingDown:
      return 'status-winding-down';
    case ProjectCardStatus.kUnspecified:
      return '';
    default:
      assertNotReachedCase(status);
  }
}

function getPendingActionTypeLabel(type: ProjectPendingActionType): string {
  switch (type) {
    case ProjectPendingActionType.kReply:
      return 'Reply';
    case ProjectPendingActionType.kReview:
      return 'Review';
    case ProjectPendingActionType.kComment:
      return 'Comment';
    case ProjectPendingActionType.kDecision:
      return 'Decision';
    case ProjectPendingActionType.kOther:
    case ProjectPendingActionType.kUnspecified:
      return 'Ask';
    default:
      assertNotReachedCase(type);
  }
}

function formatActivityDate(date: CalendarDate|null|undefined): string {
  if (!date || date.year < 1 || date.month < 1 || date.month > 12 ||
      date.day < 1 || date.day > 31) {
    return '';
  }
  const localDate = new Date(0);
  localDate.setFullYear(date.year, date.month - 1, date.day);
  if (Number.isNaN(localDate.getTime()) ||
      localDate.getFullYear() !== date.year ||
      localDate.getMonth() !== date.month - 1 ||
      localDate.getDate() !== date.day) {
    return '';
  }
  return localDate.toLocaleDateString(undefined, {
    month: 'short',
    day: 'numeric',
    year: 'numeric',
  });
}

export class ProjectResumeCardElement extends CrLitElement {
  static get is() {
    return 'project-resume-card';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      card: {type: Object},
      statusLabel_: {type: String},
      statusClass_: {type: String},
      formattedActivityDate_: {type: String},
      resolvedPendingActions_: {type: Array},
      resolvedHighlights_: {type: Array},
      validResources_: {type: Array},
      fallbackSources_: {type: Array},
    };
  }

  accessor card: ProjectCard|null = null;
  protected accessor statusLabel_: string = '';
  protected accessor statusClass_: string = '';
  protected accessor formattedActivityDate_: string = '';
  protected accessor resolvedPendingActions_: ResolvedPendingAction[] = [];
  protected accessor resolvedHighlights_: ResolvedHighlight[] = [];
  protected accessor validResources_: ResolvedResource[] = [];
  protected accessor fallbackSources_: ResolvedSourceReference[] = [];

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (!changedProperties.has('card')) {
      return;
    }

    if (!this.card) {
      this.statusLabel_ = '';
      this.statusClass_ = '';
      this.formattedActivityDate_ = '';
      this.resolvedPendingActions_ = [];
      this.resolvedHighlights_ = [];
      this.validResources_ = [];
      this.fallbackSources_ = [];
      return;
    }

    this.statusLabel_ = getStatusLabel(this.card.status);
    this.statusClass_ = getStatusClass(this.card.status);
    this.formattedActivityDate_ =
        formatActivityDate(this.card.lastActivityDate);
    this.resolvedPendingActions_ =
        (this.card.pendingActions ||
         []).map(action => ({
                   text: action.text,
                   typeLabel: getPendingActionTypeLabel(action.type),
                   citations: resolveSourceReferences(action.sourceReferences),
                 }));
    this.resolvedHighlights_ =
        (this.card.highlights || []).map(highlight => ({
                                           text: highlight.text,
                                           citations: resolveSourceReferences(
                                               highlight.sourceReferences),
                                         }));

    const resources: ResolvedResource[] = [];
    for (const resource of this.card.resources || []) {
      const source = resolveSourceReference(resource.sourceReference);
      if (source) {
        resources.push({reason: resource.reason, source});
      }
    }
    this.validResources_ = resources;
    this.fallbackSources_ = resources.length === 0 ?
        resolveSourceReferences(this.card.sourceReferences) :
        [];
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'project-resume-card': ProjectResumeCardElement;
  }
}

customElements.define(ProjectResumeCardElement.is, ProjectResumeCardElement);
