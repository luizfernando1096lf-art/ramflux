# Versioning Reference

All version strings must be updated together on each release.

## Files to Update

| File | Field | Example (v2.57.0) |
|------|-------|-------------------|
| `src/shared/Constants.h:9` | `APP_VERSION` | `"2.57.0"` |
| `CMakeLists.txt:2` | `project(VERSION ...)` | `2.57.0` |
| `installer.wxs:4` | `Package Version` | `"2.57.0"` |
| `resources/app.rc:4-5` | `FILEVERSION` / `PRODUCTVERSION` | `2,57,0,0` |
| `resources/app.rc:18,23` | `FileVersion` / `ProductVersion` | `"2.57.0.0"` |
| `resources/helper.rc:4-5` | `FILEVERSION` / `PRODUCTVERSION` | `2,57,0,0` |
| `resources/helper.rc:18,23` | `FileVersion` / `ProductVersion` | `"2.57.0.0"` |
| `resources/app.manifest:6` | `assemblyIdentity version` | `"2.57.0.0"` |
| `resources/helper.manifest:6` | `assemblyIdentity version` | `"2.57.0.0"` |
| `resources/manual_pt.txt:4` | Version text | `Versão 2.57.0` (+ changelog entry) |
| `resources/manual_en.txt:4` | Version text | `Version 2.57.0` (+ changelog entry) |
| `README.md:5` | version badge | `version-2.57.0` |
| `CHANGELOG.md:3` | release section | `## [2.57.0] - YYYY-MM-DD` |
| `scripts/package_portable.ps1:2` | default `$Version` | `"2.57.0"` |
| `.github/workflows/ci.yml` | portable step version | `2.57.0` |
| `Docs/ROADMAP.md` | sync with root `ROADMAP.md` | copy after edits |
...
- `FILEVERSION`/`PRODUCTVERSION` string uses dots: `"2.57.0.0"`
- `APP_VERSION` uses dots: `"2.57.0"`
- Manifest version uses dots: `"2.57.0.0"`

## Tests and nightly benchmark

- `ctest --test-dir build2 --output-on-failure` (target `RAMFluxTests`) runs in both `.github/workflows/ci.yml` and `.github/workflows/nightly-benchmark.yml`.
- New in v2.57.0: `src/core/TransactionJournal.h/.cpp`, `src/cleaner/ColdPagePolicy.h/.cpp` and the new tests (`TestTransactionJournal`, `TestColdPagePolicy`, `TestQosRollback`) with `tests/TestFakePlatform.h` must stay in the CMake build; `translations/translations.qrc`, `RamFluxExamplePlugin` and the v2.56.0 tests remain required. `translations/*.qm` are ignored while `.ts` sources are versioned.
- `installer.wxs` must only use relative `build2\deploy\...` paths so the MSI can be built in CI and on any machine.
- The nightly workflow installs the MSI silently on a clean `windows-latest` runner and runs the installed `RAMFlux.exe` with `--status --json` and `--benchmark 5 5 --bench-no-pressure --json --bench-output <dir>`, asserting `hardFaultsDelta` and `standbyReclaimedBytes` are present in the JSON output.

## Critical: every deployed runtime file must be listed in installer.wxs
`windeployqt6` may pull new DLLs (e.g. `Qt6Concurrent.dll`) **and new plugin
subdirectories**. The check is recursive: **every file** under
`build2/deploy/` (root *and* `platforms/`, `imageformats/`, `styles/`, `tls/`,
`networkinformation/`, `generic/`, `iconengines/`) must have a `<File>` entry in
`installer.wxs`, or the MSI ships without it.

Past incidents: `libbrotlidec.dll` (v2.51.0) and the image-format/network
plugins `qicns/qjp2/qmng/qtga/qtiff/qwbmp/qwebp/qglib` (v2.54.0 - the old
checklist only compared the deploy root).

Verification (must print `OK` before packaging):
```powershell
$tmp = "$env:TEMP\msi_check"; Remove-Item $tmp -Recurse -Force -ErrorAction SilentlyContinue
Start-Process msiexec -ArgumentList '/a',"`"$PWD\RAMFlux-$v.msi`"",'/qn',"TARGETDIR=`"$tmp`"" -Wait
$deploy = Get-ChildItem build2\deploy -Recurse -File | % Name
$msi    = Get-ChildItem $tmp -Recurse -File | % Name
$missing = $deploy | ? { $msi -notcontains $_ }
if ($missing) { $missing } else { 'OK' }
```

Related: `scripts/package_portable.ps1` stages the deploy tree and drops
`.log/.dmp/.ini/.pdb`, so runtime logs from local test runs never reach the
portable ZIP.

## Critical: MSI Source Directory
The `installer.wxs` references files from `build/deploy/`. After rebuilding with `cmake --build`, always run:
```
copy build\RAMFlux.exe build\deploy\RAMFlux.exe
copy build\RAMFluxHelper.exe build\deploy\RAMFluxHelper.exe
```
before generating the MSI, or the installer will package stale binaries.
Note: this project deploys to `build2/deploy/` (which contains the Qt plugin/asset subdirectories); copy the same two binaries there:
```
copy build\RAMFlux.exe build2\deploy\RAMFlux.exe
copy build\RAMFluxHelper.exe build2\deploy\RAMFluxHelper.exe
```



