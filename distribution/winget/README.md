# winget

Manifests are generated per release (schema 1.6.0) by `scripts/make-winget.ps1`, which the release workflow runs; the output is attached to the workflow run as an artifact (`build/dist/winget/<Identifier>/<Version>/`).

- Package identifier: `<GitHubOwner>.DynamicIslandForWindows` (override with `-Identifier`).
- Installer type `inno`, scope `user`, x64, `ProductCode` = the Inno AppId (`{59B0E1DC-3ECB-445B-9978-96E000852F17}_is1`), `UpgradeBehavior: install`.
- Verified locally with `winget validate` ("Manifest validation succeeded", 2026-12-10, example values).

Submission is manual (a PR to microsoft/winget-pkgs from the maintainer's account). **The package is not published on winget yet.**
