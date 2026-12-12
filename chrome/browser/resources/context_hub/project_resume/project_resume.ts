// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import '//resources/cr_elements/icons.html.js';
import '../icons.html.js';
import './project_resume_card.js';

import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import type {Time} from '//resources/mojo/mojo/public/mojom/base/time.mojom-webui.js';

import {browserProxyFactory, ProjectCardKind} from '../context_hub.mojom-webui.js';
import type {ProjectCard} from '../context_hub.mojom-webui.js';

import {getCss} from './project_resume.css.js';
import {getHtml} from './project_resume.html.js';

export type ProjectResumeLoadState = 'idle'|'loading'|'loaded'|'error';

function convertMojoTimeToDate(mojoTime: Time|null|undefined): Date|null {
  if (!mojoTime || mojoTime.internalValue <= 0n) {
    return null;
  }
  const unixEpochUs = mojoTime.internalValue - 11644473600000000n;
  const date = new Date(Number(unixEpochUs / 1000n));
  return Number.isNaN(date.getTime()) ? null : date;
}

export class ProjectResumeElement extends CrLitElement {
  static get is() {
    return 'project-resume';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      cards_: {type: Array},
      projects_: {type: Array},
      areas_: {type: Array},
      loadState_: {type: String},
      lastUpdatedTime_: {type: Object},
      statusText_: {type: String},
    };
  }

  protected accessor cards_: ProjectCard[] = [];
  protected accessor projects_: ProjectCard[] = [];
  protected accessor areas_: ProjectCard[] = [];
  protected accessor loadState_: ProjectResumeLoadState = 'idle';
  private accessor lastUpdatedTime_: Date|null = null;
  protected accessor statusText_: string = '';
  protected readonly projectResumeEnabled_: boolean =
      loadTimeData.valueExists('kProjectResume') &&
      loadTimeData.getBoolean('kProjectResume');

  private loadEpoch_: number = 0;
  private updateTimerId_: number|null = null;

  override connectedCallback() {
    super.connectedCallback();
    if (!this.projectResumeEnabled_) {
      return;
    }
    if (this.updateTimerId_ === null) {
      this.updateTimerId_ = window.setInterval(() => {
        this.statusText_ = this.computeStatusText_();
      }, 60000);
    }
    void this.loadProjectResume_(/*forceRefresh=*/ false);
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.loadEpoch_++;
    if (this.loadState_ === 'loading') {
      this.loadState_ = this.cards_.length > 0 ? 'loaded' : 'idle';
    }
    if (this.updateTimerId_ !== null) {
      window.clearInterval(this.updateTimerId_);
      this.updateTimerId_ = null;
    }
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    const changedPrivate = changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivate.has('cards_')) {
      this.projects_ =
          this.cards_.filter(card => card.kind !== ProjectCardKind.kArea)
              .sort((a, b) => b.score - a.score);
      this.areas_ =
          this.cards_.filter(card => card.kind === ProjectCardKind.kArea)
              .sort((a, b) => b.score - a.score);
    }
    if (changedPrivate.has('loadState_') ||
        changedPrivate.has('lastUpdatedTime_')) {
      this.statusText_ = this.computeStatusText_();
    }
  }

  protected onRefreshClick_() {
    void this.loadProjectResume_(/*forceRefresh=*/ true);
  }

  private async loadProjectResume_(forceRefresh: boolean) {
    if (!this.projectResumeEnabled_ || !this.isConnected ||
        this.loadState_ === 'loading') {
      return;
    }

    const loadEpoch = ++this.loadEpoch_;
    this.loadState_ = 'loading';

    try {
      const {result} =
          await browserProxyFactory.getInstance().handler.getProjectResume(
              forceRefresh);
      if (!this.isConnected || loadEpoch !== this.loadEpoch_) {
        return;
      }
      this.cards_ = result.cards || [];
      this.lastUpdatedTime_ = convertMojoTimeToDate(result.lastUpdatedTime);
      this.loadState_ = result.hasError ? 'error' : 'loaded';
    } catch (e) {
      if (!this.isConnected || loadEpoch !== this.loadEpoch_) {
        return;
      }
      console.error('Failed to fetch Project Resume:', e);
      this.loadState_ = 'error';
    }
  }

  private computeStatusText_(): string {
    if (this.loadState_ === 'loading') {
      return 'Synthesizing...';
    }
    if (!this.lastUpdatedTime_) {
      return '';
    }
    const diffMs = Date.now() - this.lastUpdatedTime_.getTime();
    const diffMinutes = Math.max(0, Math.floor(diffMs / 60000));
    if (diffMinutes < 1) {
      return 'Updated just now';
    }
    if (diffMinutes < 60) {
      return `Updated ${diffMinutes}m ago`;
    }
    const diffHours = Math.floor(diffMinutes / 60);
    if (diffHours < 24) {
      return `Updated ${diffHours}h ago`;
    }
    return `Updated ${this.lastUpdatedTime_.toLocaleDateString()}`;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'project-resume': ProjectResumeElement;
  }
}

customElements.define(ProjectResumeElement.is, ProjectResumeElement);
