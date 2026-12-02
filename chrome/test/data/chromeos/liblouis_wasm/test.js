// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

const pass = chrome.test.callbackPass;

const TABLE_NAME = 'en-us-comp8.ctb';
const CONTRACTED_TABLE_NAME = 'en-ueb-g2.ctb';
const TEXT = 'hello';
// Translation of the above string as a hexadecimal sequence of cells.
const CELLS = '1311070715';

let pendingCallback = null;
let pendingMessageId = -1;
let nextMessageId = 0;
let worker = null;

function loadLibrary(callback) {
  worker = new Worker('liblouis_wrapper.js');
  worker.addEventListener('message', function(e) {
    const reply = JSON.parse(e.data);
    console.log('Message from liblouis: ' + e.data);
    pendingCallback(reply);
  }, false /* useCapture */);

  rpc('load', {}, callback);
}

function rpc(command, args, callback) {
  const messageId = '' + nextMessageId++;
  args['command'] = command;
  args['message_id'] = messageId;
  const json = JSON.stringify(args);
  console.log('Message to liblouis: ' + json);
  worker.postMessage(json);
  pendingCallback = callback;
  pendingMessageId = messageId;
}


function expectSuccessReply(callback) {
  return function(reply) {
    chrome.test.assertEq(pendingMessageId, reply['in_reply_to']);
    chrome.test.assertTrue(reply['error'] === undefined);
    chrome.test.assertTrue(reply['success']);
    if (callback) {
      callback(reply);
    }
  };
}


loadLibrary(function() {
  function runTranslateCases(cases) {
    function runNext(index) {
      if (index >= cases.length) {
        return;
      }
      const tc = cases[index];
      rpc('Translate', {
        'table_names': tc.tableNames,
        'text': tc.text,
        'form_type_map': tc.formTypeMap,
      },
          pass(expectSuccessReply(function(reply) {
            chrome.test.assertEq(tc.cells, reply['cells']);
            runNext(index + 1);
          })));
    }
    runNext(0);
  }

  chrome.test.runTests([
    function testGetTranslator() {
      rpc('CheckTable', {'table_names': TABLE_NAME},
          pass(expectSuccessReply()));
    },

    function testTranslateString() {
      rpc('Translate',
          {'table_names': TABLE_NAME, 'text': TEXT, form_type_map: []},
          pass(expectSuccessReply(function(reply) {
            chrome.test.assertEq(CELLS, reply['cells']);
          })));
    },

    // Regression test for the case where the translated result is more than
    // the double size of the input.  In this particular case, a single capital
    // letter 'T' should be translated to 3 cells in US English grade 2
    // braille (dots 56, 6, 2345).
    function testTranslateGrade2SingleCapital() {
      rpc('Translate',
          {'table_names': 'en-us-g2.ctb', 'text': 'T', form_type_map: []},
          pass(expectSuccessReply(function(reply) {
            chrome.test.assertEq('30201e', reply['cells']);
          })));
    },

    function testBackTranslateString() {
      rpc('BackTranslate', {'table_names': TABLE_NAME, 'cells': CELLS},
          pass(expectSuccessReply(function(reply) {
            chrome.test.assertEq(TEXT, reply['text']);
          })));
    },

    // Backtranslate a one-letter contraction that expands to a much larger
    // string (k->knowledge).
    function testBackTranslateContracted() {
      rpc('BackTranslate', {
        'table_names': CONTRACTED_TABLE_NAME,
        'cells': '05'
      },  // dots 1 and 3
          pass(expectSuccessReply(function(reply) {
            chrome.test.assertEq('knowledge', reply['text']);
          })));
    },

    function testTranslateGrade2FormTypes() {
      runTranslateCases([
        // PLAIN_TEXT (0)
        {
          tableNames: CONTRACTED_TABLE_NAME,
          text: 'hello',
          formTypeMap: [0, 0, 0, 0, 0],
          cells: '1311070715',
        },
        // ITALIC (1)
        {
          tableNames: CONTRACTED_TABLE_NAME,
          text: 'hello',
          formTypeMap: [1, 1, 1, 1, 1],
          cells: '28021311070715',
        },
        // UNDERLINE (2)
        {
          tableNames: CONTRACTED_TABLE_NAME,
          text: 'hello',
          formTypeMap: [2, 2, 2, 2, 2],
          cells: '38021311070715',
        },
        // BOLD (4)
        {
          tableNames: CONTRACTED_TABLE_NAME,
          text: 'hello',
          formTypeMap: [4, 4, 4, 4, 4],
          cells: '18021311070715',
        },
        // COMPUTER_BRAILLE (0x0400) exercises full 16-bit uint16 marshaling.
        {
          tableNames: CONTRACTED_TABLE_NAME,
          text: 'hello',
          formTypeMap: [0x0400, 0x0400, 0x0400, 0x0400, 0x0400],
          cells: '1311070715',
        },
        // Mixed inline emphasis across words.
        {
          tableNames: CONTRACTED_TABLE_NAME,
          text: 'bold italic under',
          formTypeMap: [4, 4, 4, 4, 0, 1, 1, 1, 1, 1, 1, 0, 2, 2, 2, 2, 2],
          cells: '1802031507190028020a1e01070a090038021025',
        },
        // Multi-word bold passage emits UEB passage opener and terminator.
        {
          tableNames: CONTRACTED_TABLE_NAME,
          text: 'a b c d e',
          formTypeMap: [4, 4, 4, 4, 4, 4, 4, 4, 4],
          cells: '1836010030030030090030190030111804',
        },
      ]);
    },

    function testTranslateComputerBrailleFormTypes() {
      const compTable = 'en-us-comp8.ctb';
      runTranslateCases([
        ...[0, 1, 2, 4, 0x0400].map(
            formType => ({
              tableNames: compTable,
              text: 'hello',
              formTypeMap: [formType, formType, formType, formType, formType],
              cells: '1311070715',
            })),
        {
          tableNames: compTable,
          text: 'bold italic under',
          formTypeMap: [4, 4, 4, 4, 0, 1, 1, 1, 1, 1, 1, 0, 2, 2, 2, 2, 2],
          cells: '03150719000a1e01070a0900251d191117',
        },
      ]);
    },
  ]);
});
