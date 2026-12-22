Tests DevTools Network lifecycle events built in the browser process with
--enable-features=DevToolsNetworkEventsInBrowser (crbug.com/590592171).

Virtual baseline status (all intended improvements or accepted differences):
- lifecycle-events-network-load-expected.txt (redirect chain metadata)
- lifecycle-events-late-enable-and-service-worker-expected.txt (late enable)
- lifecycle-events-worker-main-script-expected.txt (worker security metadata)
- lifecycle-events-workers-extended-expected.txt (worker security metadata)
- lifecycle-events-fetch-fulfilled-response-expected.txt (no protocol on synthetic response)
- lifecycle-events-service-worker-race-expected.txt (no protocol on synthetic response)
