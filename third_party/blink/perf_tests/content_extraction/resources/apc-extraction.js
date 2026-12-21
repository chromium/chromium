// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Spreadsheet-like fixture generator (20k rows x 20 columns, 400k cells) for
// benchmarking annotated page content (APC) extraction and in-renderer
// accessibility (AX) tree snapshot extraction. The rows are split into 100
// tables; all tables but the first are wrapped in a `div.waffle-chunk`. Tests
// can style `.waffle-chunk` with `content-visibility: auto` so that off-screen
// chunks skip style and layout during rendering.
//
// Requires extraction-benchmark.js and content_shell with
// --expose-internals-for-testing.

(function() {

const kTables = 100;
const kRowsPerTable = 200;
const kColumns = 20;

const kLoremWords = [
  'lorem',      'ipsum',        'dolor',
  'sit',        'amet',         'consectetur',
  'adipiscing', 'elit',         'sed',
  'do',         'eiusmod',      'tempor',
  'incididunt', 'ut',           'labore',
  'et',         'dolore',       'magna',
  'aliqua',     'enim',         'ad',
  'minim',      'veniam',       'quis',
  'nostrud',    'exercitation', 'ullamco',
  'laboris',    'nisi',         'aliquip',
  'ex',         'ea',           'commodo',
  'consequat',  'duis',         'aute',
  'irure',      'in',           'reprehenderit',
  'voluptate',  'velit',        'esse',
  'cillum',     'fugiat',       'nulla',
  'pariatur',   'excepteur',    'sint',
  'occaecat',   'cupidatat'
];

function word(i) {
  return kLoremWords[i % kLoremWords.length];
}

function cellText(row, column) {
  const index = row * 7 + column * 13;
  return word(index) + ' ' + word(index + 1);
}

function rowHtml(row) {
  let html = '<tr><th><div>' + (row + 1) + '</div></th>';
  for (let column = 0; column < kColumns; ++column) {
    const text = row == 0 ? word(column) : cellText(row, column);
    html += '<td class="' + (row == 0 ? 's0' : 's1') + '">' + text + '</td>';
  }
  return html + '</tr>';
}

function tableHtml(table) {
  let html = '<table class="waffle grid-minimized" cellspacing="0" ' +
      'cellpadding="0">';
  if (table == 0) {
    html += '<thead><tr><th class="row-header"></th>';
    for (let column = 0; column < kColumns; ++column) {
      html += '<th style="width:120px;">' + String.fromCharCode(65 + column) +
          '</th>';
    }
    html += '</tr></thead>';
  } else {
    html += '<colgroup><col class="row-header">';
    for (let column = 0; column < kColumns; ++column)
      html += '<col style="width:121px;">';
    html += '</colgroup>';
  }
  html += '<tbody>';
  for (let row = table * kRowsPerTable; row < (table + 1) * kRowsPerTable;
       ++row) {
    html += rowHtml(row);
  }
  return html + '</tbody></table>';
}

function sheetHtml() {
  let html = '<div class="ritz grid-container" dir="ltr">' + tableHtml(0);
  for (let table = 1; table < kTables; ++table)
    html += '<div class="waffle-chunk">' + tableHtml(table) + '</div>';
  return html + '</div>';
}

window.runAPCExtractionTest = function(description) {
  ExtractionBenchmark.runAPCTest({
    rootId: 'sheets-viewport',
    buildHtml: sheetHtml,
    description,
  });
};

window.runAXSnapshotExtractionTest = function(description, options = {}) {
  ExtractionBenchmark.runAXSnapshotTest({
    rootId: 'sheets-viewport',
    buildHtml: sheetHtml,
    description,
    warm: Boolean(options.warm),
  });
};
})();
