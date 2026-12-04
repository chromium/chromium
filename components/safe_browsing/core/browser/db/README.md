This directory contains the `SafeBrowsingDatabaseManager` base class, shared
database and protocol utilities (including get-hash/search-hashes clients), and
the local Safe Browsing database, store, and update implementations (used on
desktop and iOS; Android instead uses
`//components/safe_browsing/android/remote_database_manager.*` for most checks).

Protocol-agnostic files/classes use the `sb_*`/`SB*` prefix (e.g.,
`SBLocalDatabaseManager`, `SBDatabase`, `SBStore`, `SBUpdateProtocolManager`),
alongside protocol-specific PVer4 (`v4_*`/`V4*`) and PVer5 (`v5_*`/`V5*`)
implementations. The PVer4 (`v4_*`/`V4*`) implementations will be removed once
`kLocalListsUseSBv5` is launched (crbug.com/372395685).

Active local stores are configured in `GetListInfos()` in
`sb_local_database_manager.cc`. Each store persists a `.store` metadata file
(`<name>.store` for PVer4, `<name>_v5.store` for PVer5) along with associated
memory-mapped hash-prefix file(s) (`<store_path>.<extension>`).

* **Deleting a store:** Remove it from `GetListInfos()` and clean up its list
  identifier, callers, and store-specific histograms. No manual per-store file
  deletion code is needed: `SBDatabase::DeleteUnusedStoreFiles()` automatically
  deletes unused `*.store*` files on startup.
* **Renaming a store:** To avoid forcing clients to re-download a full list,
  post a startup rename on `SBLocalDatabaseManager`'s sequenced DB
  `task_runner_` before `SBDatabase::Create()` reads the stores from disk (see
  the removed V4-era `V4LocalDatabaseManager` example in
  [crrev.com/c/4336517](https://crrev.com/c/4336517)). Both the `.store`
  metadata file and its associated hash-prefix file(s) must be renamed so
  `ReadFromDisk()` succeeds. Also update any store-specific histograms.
