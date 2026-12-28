#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)"
installer="${repo_root}/scripts/install.sh"
tmp_dir="$(mktemp -d "${TMPDIR:-/tmp}/cognity-install-test.XXXXXX")"
trap 'rm -rf "${tmp_dir}"' EXIT

sha256_of() {
  local file="$1"
  if command -v sha256sum >/dev/null 2>&1; then
    sha256sum "${file}" | awk '{ print $1 }'
  else
    shasum -a 256 "${file}" | awk '{ print $1 }'
  fi
}

mkdir -p "${tmp_dir}/bin" "${tmp_dir}/assets" "${tmp_dir}/release/cognity"
cat > "${tmp_dir}/release/cognity/cognity" <<'SCRIPT'
#!/bin/sh
printf 'cognity 0.1.0\n'
SCRIPT
cat > "${tmp_dir}/release/cognity/cognity-lsp" <<'SCRIPT'
#!/bin/sh
printf 'cognity-lsp 0.1.0\n'
SCRIPT
chmod +x "${tmp_dir}/release/cognity/cognity" "${tmp_dir}/release/cognity/cognity-lsp"
for label in linux-x86_64 macos-aarch64; do
  archive="cognity-v0.1.0-${label}.tar.gz"
  tar -C "${tmp_dir}/release" -czf "${tmp_dir}/assets/${archive}" cognity
  printf '%s  %s\n' "$(sha256_of "${tmp_dir}/assets/${archive}")" "${archive}" \
    > "${tmp_dir}/assets/${archive}.sha256"
done

cat > "${tmp_dir}/bin/uname" <<'SCRIPT'
#!/usr/bin/env bash
case "${1:-}" in
  -s) printf '%s\n' "${FAKE_OS:-Linux}" ;;
  -m) printf '%s\n' "${FAKE_ARCH:-x86_64}" ;;
  *) /usr/bin/uname "$@" ;;
esac
SCRIPT
cat > "${tmp_dir}/bin/curl" <<'SCRIPT'
#!/usr/bin/env bash
url=""
output=""
prev=""
for arg in "$@"; do
  if [ "${arg}" = "%{url_effective}" ]; then
    printf '%s' "${FAKE_LATEST_URL:-https://github.com/rohaquinlop/cognity/releases/tag/v0.1.0}"
    exit 0
  fi
  if [ "${prev}" = "-o" ]; then
    output="${arg}"
  fi
  case "${arg}" in
    http://*|https://*) url="${arg}" ;;
  esac
  prev="${arg}"
done
base="${url##*/}"
src="${FAKE_ASSET_DIR}/${base}"
if [ -z "${url}" ] || [ -z "${output}" ] || [ ! -f "${src}" ]; then
  printf 'fake curl: missing %s\n' "${src}" >&2
  exit 22
fi
cp "${src}" "${output}"
SCRIPT
chmod +x "${tmp_dir}/bin/uname" "${tmp_dir}/bin/curl"

run_installer() {
  PATH="${tmp_dir}/bin:${PATH}" \
    FAKE_ASSET_DIR="${FAKE_ASSET_DIR:-${tmp_dir}/assets}" \
    "${installer}" "$@"
}

# Latest release with explicit prefix.
out="$(run_installer --prefix "${tmp_dir}/prefix-latest" 2>&1)"
test -x "${tmp_dir}/prefix-latest/bin/cognity"
test -x "${tmp_dir}/prefix-latest/bin/cognity-lsp"
grep -q "Installed cognity and cognity-lsp" <<< "${out}"
grep -q "export PATH=" <<< "${out}"
test "$("${tmp_dir}/prefix-latest/bin/cognity" --version)" = "cognity 0.1.0"

# Latest release with default prefix under HOME.
mkdir -p "${tmp_dir}/home-default"
out="$(HOME="${tmp_dir}/home-default" \
  PATH="${tmp_dir}/bin:${PATH}" FAKE_ASSET_DIR="${tmp_dir}/assets" \
  "${installer}" 2>&1)"
test -x "${tmp_dir}/home-default/.local/bin/cognity"
test -x "${tmp_dir}/home-default/.local/bin/cognity-lsp"

# Pinned version accepts both v and non-v tags.
out="$(run_installer --version 0.1.0 --prefix "${tmp_dir}/prefix-pinned" 2>&1)"
test -x "${tmp_dir}/prefix-pinned/bin/cognity-lsp"
grep -q "cognity 0.1.0" <<< "${out}"

# Darwin arm64 maps to the macos-aarch64 archive.
out="$(FAKE_OS=Darwin FAKE_ARCH=arm64 \
  run_installer --version v0.1.0 --prefix "${tmp_dir}/prefix-darwin" 2>&1)"
test -x "${tmp_dir}/prefix-darwin/bin/cognity"
test -x "${tmp_dir}/prefix-darwin/bin/cognity-lsp"
grep -q "cognity 0.1.0" <<< "${out}"

# PATH instruction is omitted when the bin directory is already on PATH.
out="$(PATH="${tmp_dir}/prefix-pinned/bin:${tmp_dir}/bin:${PATH}" \
  FAKE_ASSET_DIR="${tmp_dir}/assets" \
  "${installer}" --version v0.1.0 --prefix "${tmp_dir}/prefix-pinned" 2>&1)"
if grep -q "export PATH=" <<< "${out}"; then
  printf 'install_sh: unexpected PATH instruction\n' >&2
  exit 1
fi

# --prefix works when HOME is unset.
out="$(env -u HOME PATH="${tmp_dir}/bin:${PATH}" \
  FAKE_ASSET_DIR="${tmp_dir}/assets" \
  "${installer}" --version v0.1.0 --prefix "${tmp_dir}/prefix-no-home" 2>&1)"
test -x "${tmp_dir}/prefix-no-home/bin/cognity"
grep -q "cognity 0.1.0" <<< "${out}"

# Checksum mismatch must fail and leave no binary or staged file.
mkdir -p "${tmp_dir}/bad-assets"
cp "${tmp_dir}/assets/cognity-v0.1.0-linux-x86_64.tar.gz" "${tmp_dir}/bad-assets/"
printf '%064d  cognity-v0.1.0-linux-x86_64.tar.gz\n' 0 \
  > "${tmp_dir}/bad-assets/cognity-v0.1.0-linux-x86_64.tar.gz.sha256"
if FAKE_ASSET_DIR="${tmp_dir}/bad-assets" \
  run_installer --version v0.1.0 --prefix "${tmp_dir}/prefix-bad" >/dev/null 2>&1; then
  printf 'install_sh: expected checksum failure\n' >&2
  exit 1
fi
test ! -e "${tmp_dir}/prefix-bad/bin/cognity"
test -z "$(find "${tmp_dir}/prefix-bad" -name '.*.tmp.*' 2>/dev/null || true)"

# Archive without cognity-lsp must fail.
mkdir -p "${tmp_dir}/partial/release/cognity" "${tmp_dir}/partial/assets"
cp "${tmp_dir}/release/cognity/cognity" "${tmp_dir}/partial/release/cognity/"
tar -C "${tmp_dir}/partial/release" -czf \
  "${tmp_dir}/partial/assets/cognity-v0.1.0-linux-x86_64.tar.gz" cognity
partial_archive="${tmp_dir}/partial/assets/cognity-v0.1.0-linux-x86_64.tar.gz"
printf '%s  %s\n' "$(sha256_of "${partial_archive}")" \
  "cognity-v0.1.0-linux-x86_64.tar.gz" > "${partial_archive}.sha256"
if FAKE_ASSET_DIR="${tmp_dir}/partial/assets" \
  run_installer --version v0.1.0 --prefix "${tmp_dir}/prefix-partial" >/dev/null 2>&1; then
  printf 'install_sh: expected missing binary failure\n' >&2
  exit 1
fi
test ! -e "${tmp_dir}/prefix-partial/bin/cognity"

# Unsupported platform and architecture must fail.
if FAKE_OS=SunOS run_installer --prefix "${tmp_dir}/prefix-bad-os" >/dev/null 2>&1; then
  printf 'install_sh: expected unsupported OS failure\n' >&2
  exit 1
fi
if FAKE_ARCH=sparc run_installer --prefix "${tmp_dir}/prefix-bad-arch" >/dev/null 2>&1; then
  printf 'install_sh: expected unsupported architecture failure\n' >&2
  exit 1
fi

# Latest-tag resolution failure must fail.
if FAKE_LATEST_URL="https://github.com/rohaquinlop/cognity/releases/latest" \
  run_installer --prefix "${tmp_dir}/prefix-bad-latest" >/dev/null 2>&1; then
  printf 'install_sh: expected latest-tag failure\n' >&2
  exit 1
fi

grep -q "Usage:" <<< "$(run_installer --help)"
printf 'install_sh tests passed\n'
