// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {assertEquals, assertFalse, assertThrows, assertTrue} from 'chrome://webui-test/chai_assert.js';

const TestDummyElementBase = I18nMixinLit(CrLitElement);
class TestDummyElement extends TestDummyElementBase {
  static get is() {
    return 'test-dummy';
  }
}
customElements.define(TestDummyElement.is, TestDummyElement);

suite('I18nMixinTestLit', function() {
  const allowedByDefault = '<a href="https://google.com">Google!</a>';
  const customAttr = '<a is="action-link">Take action!</a>';
  const optionalTag = '<img>';
  const javascriptHref = '<a href="javascript:alert(1)">teh hax</a>';
  const script = '<script>alert(/xss/)</scr' +
      'ipt>';
  const text = 'I\'m just text, nobody should have a problem with me!';
  const nonBreakingSpace = 'A\u00a0B\u00a0C';  // \u00a0 is a unicode nbsp.
  const dollarSign = 'Cost: $5';
  const withSubstitution = 'Hello $1!';

  let testElement: TestDummyElement;

  suiteSetup(function() {
    loadTimeData.data = {
      'allowedByDefault': allowedByDefault,
      'customAttr': customAttr,
      'optionalTag': optionalTag,
      'javascriptHref': javascriptHref,
      'script': script,
      'text': text,
      'nonBreakingSpace': nonBreakingSpace,
      'dollarSign': dollarSign,
      'withSubstitution': withSubstitution,
    };
  });

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testElement = document.createElement('test-dummy') as TestDummyElement;
    document.body.appendChild(testElement);
  });

  test('i18n', function() {
    assertEquals(text, testElement.i18n('text'));
    assertEquals(nonBreakingSpace, testElement.i18n('nonBreakingSpace'));
    assertEquals(dollarSign, testElement.i18n('dollarSign'));
    assertEquals(
        'Hello <user> & friends!',
        testElement.i18n('withSubstitution', '<user> & friends'));

    // i18n() returns raw plain text without parsing or throwing on HTML tags.
    assertEquals(allowedByDefault, testElement.i18n('allowedByDefault'));
    assertEquals(customAttr, testElement.i18n('customAttr'));
    assertEquals(optionalTag, testElement.i18n('optionalTag'));
    assertEquals(javascriptHref, testElement.i18n('javascriptHref'));
    assertEquals(script, testElement.i18n('script'));
  });

  test('i18n advanced', function() {
    assertEquals(
        allowedByDefault,
        testElement.i18nAdvanced('allowedByDefault').toString());
    testElement.i18nAdvanced('customAttr', {attrs: ['is']});
    testElement.i18nAdvanced('optionalTag', {tags: ['img']});

    assertThrows(function() {
      testElement.i18nAdvanced('customAttr');
    });
    assertThrows(function() {
      testElement.i18nAdvanced('optionalTag');
    });
    assertThrows(function() {
      testElement.i18nAdvanced('javascriptHref');
    });
    assertThrows(function() {
      testElement.i18nAdvanced('script');
    });
  });

  test('i18n dynamic', function() {
    assertEquals(text, testElement.i18nDynamic('en', 'text'));
  });

  test('i18n exists', function() {
    assertTrue(testElement.i18nExists('text'));
    assertFalse(testElement.i18nExists('missingText'));
  });
});
