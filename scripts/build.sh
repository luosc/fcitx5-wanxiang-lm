#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${ROOT_DIR}"

PRESETS="standard"
EXTRA_1G="${ROOT_DIR}/dicts/extra_1g_ai.txt"
DATA_DIR="${ROOT_DIR}/data"
OUT_DIR="${ROOT_DIR}/out/release"
LM_TAR=""
GRAM_URL="https://github.com/amzxyz/rime-wanxiang-data/releases/download/LTS/wanxiang-lts-zh-hans.gram"
CLEANUP_INTERMEDIATE=0

usage() {
  cat <<'EOF'
Usage: scripts/build.sh [options]

Options:
  --presets "<list>"        Space-separated presets: balanced, standard, xl (default: "standard")
  --extra-1g <path>         Extra unigram word list file (default: dicts/extra_1g_ai.txt)
  --no-extra-1g             Disable extra unigram list
  --data-dir <dir>          Directory for downloaded/intermediate data (default: data)
  --out-dir <dir>           Output directory for compiled models (default: out/release)
  --lm-tar <filename>       Override upstream lm_sc.arpa archive name (e.g. lm_sc.arpa-20260629.tar.zst)
  --gram-url <url>          Override upstream Wanxiang .gram URL
  --cleanup-intermediate    Delete downloaded archives, TSV dump, and intermediate .arpa/.bin files
  -h, --help                Show this help message
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --presets)
      PRESETS="$2"
      shift 2
      ;;
    --extra-1g)
      EXTRA_1G="$2"
      shift 2
      ;;
    --no-extra-1g)
      EXTRA_1G=""
      shift
      ;;
    --data-dir)
      DATA_DIR="$2"
      shift 2
      ;;
    --out-dir)
      OUT_DIR="$2"
      shift 2
      ;;
    --lm-tar)
      LM_TAR="$2"
      shift 2
      ;;
    --gram-url)
      GRAM_URL="$2"
      shift 2
      ;;
    --cleanup-intermediate)
      CLEANUP_INTERMEDIATE=1
      shift
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      echo "Unknown option: $1" >&2
      usage >&2
      exit 1
      ;;
  esac
done

find_tool() {
  local name="$1"
  local candidate
  if command -v "${name}" >/dev/null 2>&1; then
    command -v "${name}"
    return 0
  fi
  for candidate in \
    "${HOME}/Library/fcitx5/bin/${name}" \
    "/Library/Input Methods/Fcitx5.app/Contents/bin/${name}" \
    "/usr/bin/${name}" \
    "/usr/local/bin/${name}"; do
    if [[ -x "${candidate}" ]]; then
      echo "${candidate}"
      return 0
    fi
  done
  return 1
}

sha256_file() {
  local f="$1"
  if command -v sha256sum >/dev/null 2>&1; then
    sha256sum "$f" | awk '{print $1}'
  else
    shasum -a 256 "$f" | awk '{print $1}'
  fi
}

LIBIME_BUILD="$(find_tool libime_slm_build_binary || true)"
LIBIME_PREDICT="$(find_tool libime_prediction || true)"
if [[ -z "${LIBIME_BUILD}" || -z "${LIBIME_PREDICT}" ]]; then
  echo "Error: libime_slm_build_binary and libime_prediction not found in PATH or standard Fcitx5 paths." >&2
  echo "  Ubuntu/Debian: sudo apt-get install libime-bin" >&2
  echo "  Arch Linux:    sudo pacman -S libime" >&2
  echo "  macOS:         install Fcitx5.app (or ~/Library/fcitx5/bin)" >&2
  exit 1
fi

mkdir -p "${DATA_DIR}" "${OUT_DIR}"

echo "==> Building C++ pipeline tools..."
make

if [[ -z "${LM_TAR}" ]]; then
  echo "==> Detecting latest upstream lm_sc.arpa archive from fcitx/libime..."
  LM_TAR="$(curl -fsSL --retry 3 https://raw.githubusercontent.com/fcitx/libime/master/data/CMakeLists.txt \
    | sed -n 's/.*set(LM_TAR "\([^"]*\)").*/\1/p' | head -n 1 || true)"
  if [[ -z "${LM_TAR}" ]]; then
    LM_TAR="lm_sc.arpa-20260629.tar.zst"
    echo "    (Fallback to ${LM_TAR})"
  else
    echo "    Detected ${LM_TAR}"
  fi
fi

LM_URL="https://download.fcitx-im.org/data/${LM_TAR}"
LM_TAR_PATH="${DATA_DIR}/${LM_TAR}"
LM_ARPA="${DATA_DIR}/lm_sc.arpa"
GRAM_PATH="${DATA_DIR}/wanxiang-lts-zh-hans.gram"
DUMP_TSV="${DATA_DIR}/wanxiang_dump.tsv"
WX2_BIN="${DATA_DIR}/wx_2g.bin"
WX3_BIN="${DATA_DIR}/wx_3g.bin"

if [[ ! -s "${LM_ARPA}" ]]; then
  if [[ ! -s "${LM_TAR_PATH}" ]]; then
    echo "==> Downloading ${LM_URL}..."
    curl -fL --retry 3 -o "${LM_TAR_PATH}.tmp" "${LM_URL}"
    mv -f "${LM_TAR_PATH}.tmp" "${LM_TAR_PATH}"
  fi
  echo "==> Extracting ${LM_TAR}..."
  zstd -dc "${LM_TAR_PATH}" | tar -xf - -C "${DATA_DIR}"
fi
if [[ "${CLEANUP_INTERMEDIATE}" -eq 1 ]]; then
  rm -f "${LM_TAR_PATH}"
fi

if [[ ! -s "${GRAM_PATH}" ]]; then
  echo "==> Downloading ${GRAM_URL}..."
  curl -fL --retry 3 -o "${GRAM_PATH}.tmp" "${GRAM_URL}"
  mv -f "${GRAM_PATH}.tmp" "${GRAM_PATH}"
fi

LM_ARPA_SHA256="$(sha256_file "${LM_ARPA}")"
GRAM_SHA256="$(sha256_file "${GRAM_PATH}")"

cat > "${OUT_DIR}/UPSTREAM_INFO.txt" <<EOF
lm_sc_url=${LM_URL}
lm_sc_arpa_sha256=${LM_ARPA_SHA256}
wanxiang_gram_url=${GRAM_URL}
wanxiang_gram_sha256=${GRAM_SHA256}
EOF
echo "==> Recorded upstream checksums in ${OUT_DIR}/UPSTREAM_INFO.txt"

if [[ ! -s "${WX2_BIN}" || ! -s "${WX3_BIN}" || "${GRAM_PATH}" -nt "${WX2_BIN}" || "${LM_ARPA}" -nt "${WX2_BIN}" ]]; then
  echo "==> [1/3] Unpacking Wanxiang .gram Darts Double-Array Trie..."
  ./build/dump_gram "${GRAM_PATH}" "${DUMP_TSV}"
  if [[ "${CLEANUP_INTERMEDIATE}" -eq 1 ]]; then
    rm -f "${GRAM_PATH}"
  fi

  echo "==> [2/3] Projecting character spans onto LibIME vocabulary (Top-K multi-segmentation)..."
  ./build/project_wanxiang "${LM_ARPA}" "${DUMP_TSV}" "${WX2_BIN}" "${WX3_BIN}"
  if [[ "${CLEANUP_INTERMEDIATE}" -eq 1 ]]; then
    rm -f "${DUMP_TSV}"
  fi
else
  echo "==> Reusing up-to-date ${WX2_BIN} and ${WX3_BIN}"
  if [[ "${CLEANUP_INTERMEDIATE}" -eq 1 ]]; then
    rm -f "${GRAM_PATH}" "${DUMP_TSV}"
  fi
fi

EXTRA_ARGS=()
if [[ -n "${EXTRA_1G}" ]]; then
  if [[ ! -f "${EXTRA_1G}" ]]; then
    echo "Error: --extra-1g file not found: ${EXTRA_1G}" >&2
    exit 1
  fi
  EXTRA_ARGS=(--extra-1g "${EXTRA_1G}")
fi

for preset in ${PRESETS}; do
  case "${preset}" in
    balanced)
      ALPHA="0.16"
      MAX_2G="6000000"
      MAX_3G="6000000"
      ;;
    standard)
      ALPHA="0.18"
      MAX_2G="9000000"
      MAX_3G="9000000"
      ;;
    xl)
      ALPHA="0.18"
      MAX_2G="15000000"
      MAX_3G="15000000"
      ;;
    *)
      echo "Error: Unknown preset '${preset}'. Expected one of: balanced, standard, xl" >&2
      exit 1
      ;;
  esac

  P_DIR="${OUT_DIR}/${preset}"
  mkdir -p "${P_DIR}"
  ARPA_OUT="${P_DIR}/zh_CN.arpa"
  LM_OUT="${P_DIR}/zh_CN.lm"
  PRED_OUT="${P_DIR}/zh_CN.lm.predict"

  echo "==> [3/3] Blending and compiling preset '${preset}' (alpha=${ALPHA}, max_new=${MAX_2G}/${MAX_3G})..."
  ./build/blend_arpa \
    --arpa "${LM_ARPA}" \
    --wx2 "${WX2_BIN}" \
    --wx3 "${WX3_BIN}" \
    "${EXTRA_ARGS[@]}" \
    --alpha "${ALPHA}" --k2 15 --k3 8 --max-wx-p 0.40 \
    --max-new-2g "${MAX_2G}" --max-new-3g "${MAX_3G}" \
    --out "${ARPA_OUT}"

  "${LIBIME_BUILD}" -s -a 22 -q 4 trie "${ARPA_OUT}" "${LM_OUT}"
  "${LIBIME_PREDICT}" "${LM_OUT}" "${ARPA_OUT}" "${PRED_OUT}"

  if [[ "${CLEANUP_INTERMEDIATE}" -eq 1 ]]; then
    rm -f "${ARPA_OUT}"
  fi

  ls -lh "${LM_OUT}" "${PRED_OUT}"
done

if [[ "${CLEANUP_INTERMEDIATE}" -eq 1 ]]; then
  rm -f "${WX2_BIN}" "${WX3_BIN}" "${LM_ARPA}"
fi

echo "==> All requested presets built successfully under ${OUT_DIR}"
