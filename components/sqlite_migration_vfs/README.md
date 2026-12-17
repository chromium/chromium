# SQLite Migration VFS (`components/sqlite_migration_vfs`)

This component will provide a Virtual File System (VFS) and supporting
primitives for SQLite database migration in Chromium.

## Design Goals

### Inline Upfront Migration
- Initial database migration runs **inline upfront** on the database's sequence
  before normal foreground database I/O begins, rather than concurrently in the
  background.
- Because migration does not overlap with foreground `xRead`, `xWrite`, or
  `xTruncate` (`VACUUM`) operations, per-block locking and concurrent worker
  coordination are not needed for now.

### Double Writes & Double Reads
- Once the upfront migration finishes, the VFS performs **double writes**
  (propagating mutations to both the source and destination databases) and
  **double reads** (reading from both databases and comparing results) to verify
  parity in production before final cutover.
- TODO(crbug.com/476343961): Define final cutover / promotion and fallback
  behavior once parity verification is complete.
