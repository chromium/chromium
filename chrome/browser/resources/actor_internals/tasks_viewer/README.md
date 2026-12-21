# Actor Task Viewer

Internal debug WebUI at `chrome://actor-internals/tasks-viewer`.

## How to Verify

1. Launch with `--enable-features=ActorTaskViewerDebugUI` (or enable
   `chrome://flags/#actor-task-viewer-debug` and restart; `#glic-actor` is
   enabled by default). On non-official builds (`!is_official_build`), add
   `--actor-task-ui-fake-scenario=multi-task` to populate sample tasks without
   running a live task.
2. Open `chrome://chrome-urls` and click **Enable internal debugging pages**.
3. Open `chrome://actor-internals/tasks-viewer` (no external hardware needed)
   and confirm the Now and History views, search bar, and task detail view
   render and respond with no console errors.
