// META: title=Language Model Thoughts - Input Rejections
// META: script=/resources/testdriver.js
// META: script=/resources/testdriver-vendor.js
// META: script=../../../resources/util.js
// META: timeout=long

'use strict';

promise_test(async t => {
  await ensureLanguageModel();
  const session = await createLanguageModel();
  t.add_cleanup(() => session.destroy());
  const input =
      [{role: 'assistant', content: [{type: 'thought', value: 'hmm'}]}];
  await promise_rejects_js(t, TypeError,
                           createLanguageModel({initialPrompts: input}));
  await promise_rejects_js(t, TypeError, session.prompt(input));
  await promise_rejects_js(t, TypeError,
                           readStream(session.promptStreaming(input)));
  await promise_rejects_js(t, TypeError, session.append(input));
  await promise_rejects_js(t, TypeError, session.measureContextUsage(input));
}, 'Thoughts are rejected as input');
