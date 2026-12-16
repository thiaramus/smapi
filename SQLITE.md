# Husky SQLite (`.sq3` / `MSGTYPE_SQLITE`) Support

`smapi` supports native per-area JAM-compatible SQLite3 messagebase storage (`MSGTYPE_SQLITE`, `.sq3` file extension) using SQLite WAL mode.

---

## 1. Prerequisites

Install SQLite3 development headers and library (`sqlite3.h` and `libsqlite3`):

- **macOS (Homebrew)**:
  ```sh
  brew install sqlite
  ```
- **Debian / Ubuntu**:
  ```sh
  sudo apt-get install libsqlite3-dev
  ```
- **RHEL / Fedora**:
  ```sh
  sudo dnf install sqlite-devel
  ```

---

## 2. Compiling with SQLite Support

`smapi` enables `WITH_SQLITE=ON` by default in `CMakeLists.txt`:
- When SQLite3 headers and library are found, `smapi` defines `-DHAS_SQLITE` and links against `SQLite3`.
- If SQLite3 is not found, `smapi` prints a warning and builds without `.sq3` support.
- To explicitly disable `.sq3` support, pass `-DWITH_SQLITE=OFF` to CMake.

### Full Husky Build Order

Build and install the Husky modules in dependency order into your target prefix (e.g. `/usr/local` or an isolated `$PREFIX`):

```sh
PREFIX="/path/to/install"   # e.g. /usr/local or $PWD/local
```

Order: **`huskylib` -> `smapi` -> `fidoconf` -> `areafix` -> `hpt` -> `sqpack` -> `hptutil` -> `hptconv`**

For each module `<m>`:

```sh
cd src/<m>
cmake -B ../../build/<m> -S . \
  -DCMAKE_INSTALL_PREFIX="$PREFIX" \
  -DCMAKE_PREFIX_PATH="$PREFIX" \
  -DCMAKE_C_FLAGS="-I$PREFIX/include" \
  -DCMAKE_INSTALL_LIBDIR=lib \
  -DCMAKE_INSTALL_RPATH="$PREFIX/lib" \
  -DCMAKE_BUILD_WITH_INSTALL_RPATH=ON \
  -DCMAKE_MACOSX_RPATH=ON \
  -DCMAKE_BUILD_TYPE=Release
cmake --build ../../build/<m> --parallel 4
cmake --install ../../build/<m>
```

> **Note**: Run `cmake` with `-S .` from inside `src/<m>` so Husky's `CMakeLists.txt` can run `git log` to generate `cvsdate.h`.

---

## 3. Adding `.sq3` Areas to Husky (`fidoconfig`)

In your `fidoconfig` (`config`), set the area messagebase type to `-b Sqlite` or `-b Sq3`:

```text
NetmailArea  NETMAIL   /path/to/msgbase/netmail   -b Sq3
EchoArea     FIDOSOFT.HUSKY  /path/to/msgbase/fidosoft.husky  -b Sqlite
LocalArea    LOCAL.TEST      /path/to/msgbase/local.test      -b Sq3
```

Each area is stored as a single SQLite WAL database file at `<basePath>.sq3` (with transient `.sq3-wal` / `.sq3-shm` sidecars while open).

### Verifying Support

- Run `tparser` against your `fidoconfig` — `.sq3` areas are reported with type `SQLite` (or an explicit error if `smapi` was built without `HAS_SQLITE`).
- Run `hptconv --help` — if `smapi` was built without SQLite support, `sq3 | sqlite` will indicate `(disabled in this build)`.

### Migrating Existing Areas to `.sq3`

Use `hptconv` to convert existing `Msg`/`SDM`, `Squish`, or `Jam` areas into `.sq3` losslessly (preserving attributes, kludges, reply chains, and highwater marks):

```sh
# Standalone single-area conversion
hptconv --from jam:/path/to/area --to sq3:/path/to/area_sq3 --echo

# Bulk fidoconfig conversion (dry-run first)
hptconv -c /path/to/config -t sq3 --dry-run "*"
hptconv -c /path/to/config -t sq3 --emit-config "*"
```
