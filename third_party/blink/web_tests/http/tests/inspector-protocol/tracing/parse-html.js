(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} =
      await testRunner.startBlank('Tests the ParseHTML trace events and the line numbers');
  const TracingHelper =
      await testRunner.loadScript('../resources/tracing-test.js');
  const tracingHelper = new TracingHelper(testRunner, session);
  await dp.Page.enable();
  await tracingHelper.startTracing('devtools.timeline');
  dp.Page.navigate({
    url:
        'http://127.0.0.1:8000/inspector-protocol/resources/parse-html.html'
  });
  await dp.Page.onceLoadEventFired();
  const timelineEvents = await tracingHelper.stopTracing(/devtools.timeline/);
  const parseHTMLEvents = timelineEvents.filter(e => e.name === 'ParseHTML');
  const eventAssertions = [];
  for (const event of parseHTMLEvents) {
    eventAssertions.push({
      startLine: event.args.beginData.startLine,
      startColumn: event.args.beginData.startColumn,
      endLine: event.args.endData.endLine,
      endColumn: event.args.endData.endColumn,
    });
  }
  // Sometimes we can get more than 2 parseHTML events; but we only care about the first two for this test.
  eventAssertions.splice(2);
  eventAssertions.forEach((data, index) => {
    testRunner.log(`ParseHTML Number ${index}: startLine=${
        data.startLine}, startColumn=${data.startColumn}, endLine=${
        data.endLine}, endColumn=${data.endColumn}.`);
  });

  // Verify non-zero startColumn/endColumn on a single-line response split by
  // a stylesheet-blocked inline <script>.
  const singleLineUrl =
      'http://127.0.0.1:8000/inspector-protocol/resources/empty.html';
  const prefix =
      '<!DOCTYPE html><head><link rel="stylesheet" href="empty.css"><script>window.x=1;</script>';
  const suffix = '</head><div>after</div>';
  await dp.Fetch.enable(
      {patterns: [{urlPattern: '*empty.html'}, {urlPattern: '*empty.css'}]});
  await tracingHelper.startTracing('-*,devtools.timeline');
  const loadPromise = dp.Page.onceLoadEventFired();
  dp.Page.navigate({url: singleLineUrl});

  const {params: htmlReq} = await dp.Fetch.onceRequestPaused();
  await dp.Fetch.fulfillRequest({
    requestId: htmlReq.requestId,
    responseCode: 200,
    responseHeaders:
        [{name: 'Content-Type', value: 'text/html; charset=utf-8'}],
    body: btoa(prefix + suffix),
  });
  const {params: cssReq} = await dp.Fetch.onceRequestPaused();
  await session.evaluateAsync(`new Promise(resolve => {
    const check = () => document.querySelector('link') ? resolve() : setTimeout(check, 0);
    check();
  })`);
  await dp.Fetch.continueRequest({requestId: cssReq.requestId});
  await loadPromise;
  await dp.Fetch.disable();

  const singleLineEvents =
      (await tracingHelper.stopTracing(/devtools.timeline/))
          .filter(e => e.name === 'ParseHTML' && e.ph === 'X' &&
                      e.args.beginData.url === singleLineUrl &&
                      e.args.beginData.startColumn !==
                          e.args.endData.endColumn);
  singleLineEvents.forEach((e, index) => {
    const b = e.args.beginData;
    const end = e.args.endData;
    testRunner.log(`SingleLine ${index}: ${b.startLine}:${b.startColumn}->${
        end.endLine}:${end.endColumn}`);
  });
  testRunner.completeTest();
});
