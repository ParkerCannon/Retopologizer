# Installing, launching and updating

Retopologizer is a local Windows application. Nothing about remeshing talks to the
network. The only network use is the **Check for updates** button, which checks the
project's GitHub releases (or a configured manifest) when you click it.

## One-click install (from source)

Double-click **`install.cmd`** (or run `scripts/setup.ps1`). Setup is idempotent
and installs everything per-user under `%LOCALAPPDATA%\Retopologizer`, without
polluting system Python or other projects:

1. **Git** and **Visual Studio 2022 Build Tools** with the C++ workload, via
   `winget`, if they are missing. (These two need elevation; everything else does
   not.)
2. **CMake, Ninja, Python** into `%LOCALAPPDATA%\Retopologizer\toolchain`.
3. **Qt 6.5.3** into the same toolchain folder, via `aqtinstall`.
4. **AutoRemesher 1.2.0** sources into `third_party\`.
5. A Release build, deployment of the Qt/MSVC runtime, and a clean copy in
   `%LOCALAPPDATA%\Retopologizer\app`.
6. Desktop and Start-menu shortcuts, then launches the app.

Useful switches:

```powershell
# Skip pieces that are already installed
powershell -ExecutionPolicy Bypass -File scripts\setup.ps1 -SkipPrerequisites -SkipToolchain

# Reinstall the built app without rebuilding or launching
powershell -ExecutionPolicy Bypass -File scripts\setup.ps1 -SkipBuild -NoLaunch

# Install to a portable location instead
powershell -ExecutionPolicy Bypass -File scripts\setup.ps1 -InstallDir D:\Tools\Retopologizer
```

The app is self-contained: Qt and the MSVC runtime are deployed next to the exe,
so the installed folder can be copied to another Windows machine and run without
installing anything.

## Everyday launch

Double-click **`Retopologizer.cmd`** or the desktop shortcut. The launcher prefers
the installed copy, falls back to `build\bin`, and offers to run setup if nothing
has been built yet.

```powershell
# Pass a mesh (relative paths are resolved before launch)
Retopologizer.cmd tests\assets\corpus\sphere.obj

# Build first if needed
powershell -ExecutionPolicy Bypass -File scripts\launch.ps1 -Build
```

## The update button

The latest version label is shown at the bottom of the side panel, next to
**Check for updates**. Clicking it:

1. checks the GitHub releases page (`ParkerCannon/Retopologizer`) by default, or a configured release manifest;
2. compares its version with the running build using SemVer rules
   (`0.2.0-rc1 < 0.2.0`, build metadata is ignored);
3. if a newer version exists, automatically downloads the release archive to `%LOCALAPPDATA%\Retopologizer\updates`;
4. verifies the SHA-256 checksum and size;
5. hands the archive to `update.ps1`, closes the app, and restarts into the new
   version.

The updater waits for the app to exit, backs up the install to
`%LOCALAPPDATA%\Retopologizer\backup-<timestamp>`, extracts the archive, copies it
over the install directory, and restarts the app. If anything fails it restores
the backup and restarts the previous build. The whole run is logged to
`%LOCALAPPDATA%\Retopologizer\update.log`. The three most recent backups are kept.

Updates are never checked automatically; the app makes no network request unless
you click the button.

### Configuring the feed

By default the app checks:

`https://api.github.com/repos/ParkerCannon/Retopologizer/releases/latest`

To override it, the manifest location is resolved in this order:

1. `RETOPOLOGIZER_UPDATE_URL` environment variable;
2. `manifest` in `%LOCALAPPDATA%\Retopologizer\update-config.json`;
3. `manifest` in `update-config.json` next to the exe.

The value may be an `https://` URL, a `file://` URL, or a plain filesystem path.
Setup writes a commented config file on first install; set it to your release
manifest, for example:

```json
{ "manifest": "https://example.com/retopologizer/update.json" }
```

```powershell
$env:RETOPOLOGIZER_UPDATE_URL = 'D:\releases\update.json'
```

### Manifest format

```json
{
  "version": "0.2.0",
  "url": "https://example.com/retopologizer/Retopologizer-0.2.0-win64.zip",
  "sha256": "324cf149f00c7306519243cc17dc377d45964dc14dc1b827010c56ce938c5bfa",
  "size": 12419445,
  "notes": "What changed in this release."
}
```

- `version` (required) — SemVer string; a leading `v` is accepted.
- `url` (required) — absolute URL, or a path relative to the manifest.
- `sha256` — **required for remote downloads.** The app refuses to install a
  remote archive without it. Optional for `file://` archives.
- `size` — optional byte count, verified when present.
- `notes` — optional release notes shown in the dialog.

GitHub's `/releases/latest` JSON is also accepted: `tag_name` supplies the
version, `body` the notes, and the first `.zip` asset supplies the URL. For
GitHub releases, Retopologizer prefers an `update.json` asset (produced by
`scripts/package-release.ps1`, containing the SHA-256) and otherwise uses the
zip asset's GitHub-provided `digest`/size when available. A verifiable SHA-256
is required before a remote archive is installed.

SHA-256 protects against truncated or tampered downloads, but because it lives
in the same manifest, it is not a signature. Host manifests over HTTPS from a
location you control. A signing scheme can be added later without changing the
archive format.

### Publishing a release

```powershell
# Build, zip the app + Qt runtime + updater, and write dist\update.json
powershell -ExecutionPolicy Bypass -File scripts\package-release.ps1

# Publish under a different version / URL
powershell -ExecutionPolicy Bypass -File scripts\package-release.ps1 `
  -Version 0.2.0 `
  -DownloadUrl https://example.com/retopologizer/Retopologizer-0.2.0-win64.zip
```

Upload `dist\Retopologizer-<version>-win64.zip` and `dist\update.json` together,
then point the installed app at the manifest. Bump `project(... VERSION ...)` in
`CMakeLists.txt` for a real release so the app's own version advances.

### Testing the update loop without a server

`package-release.ps1` points the manifest at the local zip with a `file://` URL.
To see the update dialog, package a higher version than the running build:

```powershell
powershell -ExecutionPolicy Bypass -File scripts\package-release.ps1 -Version 0.2.0 -SkipBuild
$env:RETOPOLOGIZER_UPDATE_URL = (Resolve-Path dist\update.json).Path
build\bin\Retopologizer.exe
```

Headless check (writes JSON and exits):

```powershell
build\bin\Retopologizer.exe `
  --update-url (Resolve-Path dist\update.json).Path `
  --check-updates tests\out\update-status.json
```

The status file contains `status` (`update_available`, `up_to_date`, `error`, or
`timeout`), the current and advertised versions, the resolved download URL,
checksum and size.

## Troubleshooting

- **“No update feed is configured”** — set the environment variable or
  `update-config.json` as above.
- **Update check fails offline** — expected; there is no automatic retry.
- **Update download refused (missing checksum)** — add `sha256` to the manifest.
- **The app did not restart after updating** — read
  `%LOCALAPPDATA%\Retopologizer\update.log`; the previous build is in the newest
  `backup-*` folder.
- **Setup cannot install Visual Studio** — install “Visual Studio 2022 Build
  Tools” with “Desktop development with C++” manually, then re-run setup with
  `-SkipPrerequisites`.
