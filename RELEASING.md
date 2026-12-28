# Releasing

## PyPI platform wheels

Pushing a version tag such as `v0.1.0` runs
`.github/workflows/wheels.yml`. The workflow builds platform wheels for Linux
x86_64/aarch64, macOS x86_64/arm64, and Windows x86_64. The `release` job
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
4. Verify the `Python Wheels` workflow publishes all five wheels. The job
   checks the built set against `.github/expected-wheels.txt` before upload.

## GitHub release archives

`.github/workflows/release.yml` runs when a GitHub release is published. It
builds and uploads the standalone binary archives and checksums for Linux,
macOS, and Windows.
