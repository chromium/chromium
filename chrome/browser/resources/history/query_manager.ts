// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {BrowserProxyImpl} from 'chrome/browser/resources/history/browser_proxy.js';
import {RESULTS_PER_PAGE} from 'chrome/browser/resources/history/constants.js';
import type {Time} from 'mojo/public/mojom/base/time.mojom-webui.js';
import {CrLitElement} from 'third_party/lit/v3_0/lit.rollup.js';
import type {QueryResult, QueryState, TimePeriodOption} from 'ui/webui/resources/cr_components/history/history.mojom-webui.js';
import {browserProxyFactory, TimePeriodOptionId} from 'ui/webui/resources/cr_components/history/history.mojom-webui.js';
import {EventTracker} from 'ui/webui/resources/js/event_tracker.js';

export type ChangeQueryEvent = CustomEvent<{
  search: string | null,
  after?: string | null,
  includeUserVisits?: boolean,
  includeActorVisits?: boolean,
  clientIds?: string[],
  // The selected predefined time period. kAllTime means no time period
  // filtering is applied.
  timePeriodOptionId?: TimePeriodOptionId,
  domain?: string,
}>;

declare global {
  interface HTMLElementEventMap {
    'change-query': ChangeQueryEvent;
  }
}

export class HistoryQueryManagerElement extends CrLitElement {
  static get is() {
    return 'history-query-manager';
  }

  static override get properties() {
    return {
      queryState: {
        type: Object,
        notify: true,
      },

      queryResult: {
        type: Object,
      },

      timePeriodOptions: {
        type: Array,
      },
    };
  }

  accessor queryState: QueryState = {
    incremental: false,
    querying: false,
    searchTerm: '',
    after: null,
    includeUserVisits: true,
    includeActorVisits: true,
    clientIds: [],
    timePeriodOptionId: TimePeriodOptionId.kAllTime,
    domain: '',
  };
  accessor queryResult: QueryResult = {
    info: null,
    value: [],
  };
  // The available predefined time periods, used to resolve
  // `queryState.timePeriodOptionId` into concrete query bounds.
  accessor timePeriodOptions: TimePeriodOption[] = [];
  private eventTracker_: EventTracker = new EventTracker();
  // Incremented for every query, so a result can tell whether a newer query
  // has superseded it.
  private queryGeneration_: number = 0;

  override connectedCallback() {
    super.connectedCallback();
    this.eventTracker_.add(
        document, 'change-query', this.onChangeQuery_.bind(this));
    this.eventTracker_.add(
        document, 'query-history', this.onQueryHistory_.bind(this));
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.eventTracker_.removeAll();
  }

  initialize() {
    this.queryHistory_(false /* incremental */);
  }

  private queryHistory_(incremental: boolean) {
    const generation = ++this.queryGeneration_;
    this.queryState = {
      ...this.queryState,
      querying: true,
      incremental: incremental,
    };

    // Resolve the selected time period into concrete bounds. An unknown id
    // (e.g. options not loaded yet) is treated as "all time".
    const timePeriodOption = this.timePeriodOptions.find(
        option => option.id === this.queryState.timePeriodOptionId);
    const beginTime: Time|null = timePeriodOption?.beginTime ?? null;
    const endTime: Time|null = timePeriodOption?.endTime ?? null;

    const handler = browserProxyFactory.getInstance().handler;
    const promise = incremental ?
        handler.queryHistoryContinuation() :
        handler.queryHistory(
            this.queryState.searchTerm, RESULTS_PER_PAGE, beginTime, endTime,
            this.queryState.includeUserVisits,
            this.queryState.includeActorVisits, this.queryState.clientIds,
            this.queryState.domain);
    // Ignore rejected (cancelled) queries.
    promise.then(
        (result) => this.onQueryResult_(generation, result.results), () => {});
  }

  private onChangeQuery_(e: ChangeQueryEvent) {
    const changes = e.detail;
    let needsUpdate = false;

    if (changes.search !== null &&
        changes.search !== this.queryState.searchTerm) {
      this.queryState = {...this.queryState, searchTerm: changes.search};
      this.searchTermChanged_();
      needsUpdate = true;
    }

    if (changes.includeUserVisits !== undefined &&
        changes.includeUserVisits !== this.queryState.includeUserVisits) {
      this.queryState = {
        ...this.queryState,
        includeUserVisits: changes.includeUserVisits,
      };
      needsUpdate = true;
    }

    if (changes.includeActorVisits !== undefined &&
        changes.includeActorVisits !== this.queryState.includeActorVisits) {
      this.queryState = {
        ...this.queryState,
        includeActorVisits: changes.includeActorVisits,
      };
      needsUpdate = true;
    }

    if (changes.clientIds !== undefined) {
      const newClientIds = changes.clientIds;
      const oldClientIds = this.queryState.clientIds;
      const changed = newClientIds.length !== oldClientIds.length ||
          newClientIds.some((id, i) => id !== oldClientIds[i]);
      if (changed) {
        this.queryState = {
          ...this.queryState,
          clientIds: newClientIds,
        };
        needsUpdate = true;
      }
    }

    if (changes.timePeriodOptionId !== undefined &&
        changes.timePeriodOptionId !== this.queryState.timePeriodOptionId) {
      this.queryState = {
        ...this.queryState,
        timePeriodOptionId: changes.timePeriodOptionId,
      };
      needsUpdate = true;
    }

    if (changes.domain !== undefined &&
        changes.domain !== this.queryState.domain) {
      this.queryState = {
        ...this.queryState,
        domain: changes.domain,
      };
      needsUpdate = true;
    }

    if (needsUpdate) {
      this.queryHistory_(false);
    }
  }

  private onQueryHistory_(e: CustomEvent<boolean>): boolean {
    this.queryHistory_(e.detail);
    return false;
  }

  /**
   * @param generation The query's `queryGeneration_`.
   * @param results List of results with information about the query.
   */
  private onQueryResult_(generation: number, results: QueryResult) {
    // The handler resolves a superseded call with null `info`. Applying it
    // would stop the spinner, clear the searched term and could reveal an
    // empty page while the newer query is still running.
    if (generation !== this.queryGeneration_) {
      return;
    }
    this.queryState = {...this.queryState, querying: false};
    this.queryResult = {
      ...this.queryResult,
      info: results.info,
      value: results.value,
    };
    this.fire('query-finished', {result: this.queryResult});
  }

  private searchTermChanged_() {
    // TODO(tsergeant): Ignore incremental searches in this metric.
    if (this.queryState.searchTerm) {
      BrowserProxyImpl.getInstance().recordAction('Search');
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'history-query-manager': HistoryQueryManagerElement;
  }
}

customElements.define(
    HistoryQueryManagerElement.is, HistoryQueryManagerElement);
