# Actor Task Viewer

Internal debug WebUI at `chrome://actor-internals/tasks-viewer`.

## How to Verify

1. Launch with `--enable-features=ActorTaskViewerDebugUI` (or enable
   `chrome://flags/#actor-task-viewer-debug` and restart; `#glic-actor` is
   enabled by default).
2. Open `chrome://chrome-urls` and click **Enable internal debugging pages**.
3. Open `chrome://actor-internals/tasks-viewer` (no external hardware needed)
   and confirm the "Actor Task Viewer (debug)" heading renders with no console
   errors.
