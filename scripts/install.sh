#!/bin/sh
set -eu

usage() {
  cat <<'USAGE'
Install cognity and cognity-lsp from GitHub release archives.

Usage:
  install.sh [--version <tag>] [--prefix <dir>]

Options:
  --version <tag>   Install a specific release tag, for example v0.1.0.
  --prefix <dir>    Install into <dir>/bin. Default: $HOME/.local.
  -h, --help        Show this help and exit.

Environment:
  COGNITY_INSTALL_PREFIX  Default install prefix when --prefix is omitted.

Re-run the same command to update an existing install.
USAGE
}

die() {
  printf 'install.sh: %s\n' "$*" >&2
  exit 1
}

version=""
prefix=""

while [ "$#" -gt 0 ]; do
  case "$1" in
    --version)
      [ "$#" -ge 2 ] || die "--version requires a value"
      version="$2"
      shift 2
      ;;
    --version=*)
      version="${1#*=}"
      shift
      ;;
    --prefix)
      [ "$#" -ge 2 ] || die "--prefix requires a value"
      prefix="$2"
      shift 2
      ;;
    --prefix=*)
      prefix="${1#*=}"
      shift
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      die "unknown option: $1 (use --help)"
      ;;
  esac
done

if [ -z "$prefix" ]; then
  if [ -n "${COGNITY_INSTALL_PREFIX:-}" ]; then
    prefix="$COGNITY_INSTALL_PREFIX"
  else
    [ -n "${HOME:-}" ] || die "HOME is not set; use --prefix"
    prefix="${HOME}/.local"
  fi
fi

os_name="$(uname -s)"
arch_name="$(uname -m)"
case "$os_name" in
  Linux) os_label="linux" ;;
  Darwin) os_label="macos" ;;
  *) die "unsupported operating system: $os_name" ;;
esac
case "$arch_name" in
  x86_64|amd64) arch_label="x86_64" ;;
  arm64|aarch64) arch_label="aarch64" ;;
  *) die "unsupported architecture: $arch_name" ;;
esac
label="${os_label}-${arch_label}"

if [ -z "$version" ]; then
  latest_url="https://github.com/rohaquinlop/cognity/releases/latest"
  tag="$(curl -fsSLI -o /dev/null -w '%{url_effective}' "$latest_url" |
    sed -n 's#.*/tag/##p')"
  [ -n "$tag" ] || die "could not resolve the latest release tag"
else
  version="${version#v}"
  tag="v${version}"
fi
archive_name="cognity-${tag}-${label}.tar.gz"
download_base="https://github.com/rohaquinlop/cognity/releases/download/${tag}"
tmp_dir="$(mktemp -d "${TMPDIR:-/tmp}/cognity-install.XXXXXX")"
bin_dir=""
staged_cognity=""
staged_lsp=""
cleanup() {
  rm -rf "$tmp_dir"
  if [ -n "$bin_dir" ]; then
    [ -z "$staged_cognity" ] || rm -f "$staged_cognity"
    [ -z "$staged_lsp" ] || rm -f "$staged_lsp"
  fi
}
trap cleanup 0 HUP INT TERM

fail_download() {
  die "failed to download ${1}; check that release ${tag} has a ${label} archive"
}

curl -fsSL --proto '=https' --tlsv1.2 \
  "${download_base}/${archive_name}" \
  -o "${tmp_dir}/${archive_name}" || fail_download "$archive_name"
curl -fsSL --proto '=https' --tlsv1.2 \
  "${download_base}/${archive_name}.sha256" \
  -o "${tmp_dir}/${archive_name}.sha256" ||
  fail_download "${archive_name}.sha256"

expected="$(awk 'NR == 1 { print $1 }' "${tmp_dir}/${archive_name}.sha256")"
[ -n "$expected" ] || die "checksum file is empty"
if command -v sha256sum >/dev/null 2>&1; then
  actual="$(sha256sum "${tmp_dir}/${archive_name}" | awk '{ print $1 }')"
elif command -v shasum >/dev/null 2>&1; then
  actual="$(shasum -a 256 "${tmp_dir}/${archive_name}" | awk '{ print $1 }')"
else
  die "sha256sum or shasum is required"
fi
[ "$actual" = "$expected" ] || die "checksum mismatch for ${archive_name}"

tar -xzf "${tmp_dir}/${archive_name}" -C "$tmp_dir"
for binary in cognity cognity-lsp; do
  [ -f "${tmp_dir}/cognity/${binary}" ] ||
    die "archive is missing cognity/${binary}"
done

bin_dir="${prefix%/}/bin"
mkdir -p "$bin_dir"
staged_cognity="${bin_dir}/.cognity.tmp.$$"
staged_lsp="${bin_dir}/.cognity-lsp.tmp.$$"
cp "${tmp_dir}/cognity/cognity" "$staged_cognity"
chmod 0755 "$staged_cognity"
mv -f "$staged_cognity" "${bin_dir}/cognity"
cp "${tmp_dir}/cognity/cognity-lsp" "$staged_lsp"
chmod 0755 "$staged_lsp"
mv -f "$staged_lsp" "${bin_dir}/cognity-lsp"

printf 'Installed cognity and cognity-lsp in %s\n' "$bin_dir"
case ":${PATH:-}:" in
  *":${bin_dir}:"*) ;;
  *)
    printf 'Add %s to your PATH:\n' "$bin_dir"
    # Print a literal $PATH for the user's profile.
    # shellcheck disable=SC2016
    printf '  export PATH="%s:$PATH"\n' "$bin_dir"
    ;;
esac
"${bin_dir}/cognity" --version
