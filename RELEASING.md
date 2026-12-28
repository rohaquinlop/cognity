# Releasing

## PyPI platform wheels

Pushing a version tag such as `v0.1.0` runs
`.github/workflows/wheels.yml`. The workflow builds platform wheels for Linux
x86_64/aarch64, macOS x86_64/arm64, and Windows x86_64. It also builds npm
platform packages for the same targets. The `release` job
publishes to PyPI only when the tag matches the `project(cognity VERSION ...)`
value in `CMakeLists.txt`. Cognity does not publish an sdist.

One-time setup:

1. Under Settings, Environments, create `pypi` with a required reviewer and a
   deployment tag rule for version tags.
2. On PyPI, set the trusted publisher of `cognity` to workflow `wheels.yml`
   with environment `pypi`. Do not store a PyPI token in GitHub secrets.
3. Confirm that `lint` and the wheel jobs pass on `main`.

Each release:

1. Update the project version in `CMakeLists.txt` and the version references in
   `README.md` and `docs/cli-parity.md`.
2. Run a dry run on the branch you will tag:
   `gh workflow run wheels.yml --ref <branch>`. It builds and smoke-tests the
   wheels. It skips the publish job. Wait until all jobs pass.
3. Tag the same commit and push the tag:
   `git tag vX.Y.Z && git push origin vX.Y.Z`.
4. Verify the `Release Packages` workflow publishes all five wheels. The PyPI
   job checks the built set against `.github/expected-wheels.txt` before
   upload.

## npm platform packages

The `publish-npm` job in `.github/workflows/wheels.yml` publishes six packages
from the same binaries:

- `cognity` (main package with `cognity` and `cognity-lsp` bin entries)
- `cognity-linux-x64`
- `cognity-linux-arm64`
- `cognity-darwin-x64`
- `cognity-darwin-arm64`
- `cognity-win32-x64`

The main package lists the platform packages in `optionalDependencies`. npm
installs only the package that matches the OS and CPU.

One-time setup:

1. Under Settings, Environments, create `npm` with a required reviewer and a
   deployment tag rule for `v*`.
2. Configure npm trusted publishing for all six package names. Use these
   values:
   - Organization or user: `rohaquinlop`
   - Repository: `cognity`
   - Workflow filename: `wheels.yml`
   - Environment name: `npm`
   - Allowed actions: enable `npm publish`
3. If npm lets you add a pending trusted publisher before the package exists,
   configure it before the first release. Otherwise publish the first release
   with a traditional npm method, then configure trusted publishing for each
   package. A new trusted publisher configuration must complete its first
   trusted publish within two days.

Each release:

1. The workflow builds one npm tarball per platform and one main tarball.
2. The `publish-npm` job verifies the tarball set against
   `.github/expected-npm-packages.txt` and smoke-tests the main and Linux
   packages.
3. The job publishes the five platform packages first, then the main package.
   It skips a package version that already exists on npm.

## GitHub release archives and curl installer

`.github/workflows/release.yml` runs when a GitHub release is published. It
builds and uploads standalone binary archives and checksums for Linux
x86_64/aarch64, macOS x86_64/arm64, and Windows x86_64. Each archive contains
both `cognity` and `cognity-lsp`.

`scripts/install.sh` downloads those archives, verifies the `.sha256` file,
and installs both binaries. The installer supports Linux and macOS only. Run
its local test before changing the archive layout or script:

```bash
bash tests/install_sh.sh
```
