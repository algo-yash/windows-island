# Releasing

## One-time setup (repository owner)

Quick start for a first release: create an empty repository on GitHub, then
```
git remote add origin https://github.com/<you>/<repo>.git
git push -u origin main
```
and follow *Each release* below. Anyone can then download `DynamicIsland-Setup-x64.exe` from the repository's Releases page; it installs without admin rights and starts the island at every sign-in.

1. Push this repository to GitHub (the release workflow uses whatever repository it runs in; update checks point there automatically via `DI_UPDATE_REPO=${{ github.repository }}`).
2. *Settings → Actions → General → Workflow permissions*: allow **Read and write** (needed to create Releases).
3. Optional code signing: add repository secrets `SIGN_CERT_PFX_BASE64` (base64 of a real code-signing `.pfx`) and `SIGN_CERT_PASSWORD`. Without them releases are published unsigned and say so in the notes. Never commit certificates.

## Each release

1. Update `version.h` (`DI_VERSION_MAJOR/MINOR/PATCH` and `DI_VERSION_STRING`/`DI_VERSION_WSTRING`).
2. Add a `## [x.y.z] — YYYY-MM-DD` section to `CHANGELOG.md` (its bullets become the update dialog summary and the Release body).
3. Commit, then tag and push:
   ```
   git tag v1.5.0
   git push origin main v1.5.0
   ```
   Beta: tag `v1.5.0-beta.1` (keep `version.h` at `1.5.0`); it is published as a GitHub pre-release and only the beta channel sees it.
4. The workflow builds and tests (Release + Debug), signs if configured, builds the installer, creates `DynamicIsland-Setup-x64.exe`, `DynamicIsland-Portable-x64.zip`, `release-manifest.json` (validated by the app's own parser), `SHA256SUMS.txt`, `CHANGELOG.md`, and publishes the Release. A failing step publishes nothing.
5. Check the Release page, then install the previous version on a test PC and use *Check for updates* to confirm the update path.

Optional manifest field: pass `-MinimumSupported x.y.z` to `scripts/make-release.ps1` (edit the workflow step) when users on older versions must update manually.

## winget

The release job uploads generated manifests (`build/dist/winget/…`, schema 1.6.0) as an artifact. To publish: validate with `winget validate --manifest <folder>` and open a PR to [microsoft/winget-pkgs](https://github.com/microsoft/winget-pkgs) from your account. Don't announce winget availability until that PR is merged.

## Local dry run

```
set DI_UPDATE_REPO=owner/name
build.bat release test
powershell -File scripts\build-installer.ps1
powershell -File scripts\make-release.ps1 -Version 1.5.0 -Repo owner/name
```
Then rebuild without `DI_UPDATE_REPO` before installing anything locally.
