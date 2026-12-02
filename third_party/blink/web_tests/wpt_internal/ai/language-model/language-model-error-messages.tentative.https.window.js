// META: title=LanguageModel error messages
// META: script=/resources/testdriver.js
// META: script=/resources/testdriver-vendor.js
// META: script=/ai/resources/util.js
// META: timeout=long

'use strict';

promise_test(async t => {
  await ensureLanguageModel();
  const session = await createLanguageModel();
  const oversizedPrompt = kTestPrompt.repeat(session.contextWindow);
  const error = await session.prompt(oversizedPrompt)
                    .then(() => assert_unreached(
                              'Should have rejected with QuotaExceededError'),
                          e => e);
  assert_equals(error.name, 'QuotaExceededError');
  assert_equals(
      error.message,
      `The input (${error.requested} tokens) exceeds the model's context ` +
          `window quota (${error.quota} tokens).`);
}, 'Oversized prompt rejects with the requested and quota token counts');
