#!/usr/bin/env bash
set -e

PROJECT_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP_DIR="${PROJECT_ROOT}/dist/MonoFLAC.AppDir"
OUTPUT_APPIMAGE="${PROJECT_ROOT}/MonoFLAC-x86_64.AppImage"

echo "=== Building MonoFLAC AppDir ==="
rm -rf "${APP_DIR}"
mkdir -p "${APP_DIR}/usr/bin"
mkdir -p "${APP_DIR}/usr/share/monoflac"
mkdir -p "${APP_DIR}/usr/share/icons/hicolor/scalable/apps"
mkdir -p "${APP_DIR}/usr/share/applications"

# Copy code
cp -r "${PROJECT_ROOT}/monoflac" "${APP_DIR}/usr/share/monoflac/"

# Bundle mutagen if available so external machines don't need pip install mutagen
if [ -d "/usr/lib/python3/dist-packages/mutagen" ]; then
    cp -r "/usr/lib/python3/dist-packages/mutagen" "${APP_DIR}/usr/share/monoflac/"
fi

# Copy desktop and icon
cp "${PROJECT_ROOT}/monoflac.desktop" "${APP_DIR}/"
cp "${PROJECT_ROOT}/monoflac.desktop" "${APP_DIR}/usr/share/applications/"
cp "${PROJECT_ROOT}/monoflac.svg" "${APP_DIR}/"
cp "${PROJECT_ROOT}/monoflac.svg" "${APP_DIR}/monoflac.png" || true
cp "${PROJECT_ROOT}/monoflac.svg" "${APP_DIR}/usr/share/icons/hicolor/scalable/apps/monoflac.svg"

# Create AppRun launcher
cat << 'EOF' > "${APP_DIR}/AppRun"
#!/usr/bin/env bash
HERE="$(dirname "$(readlink -f "${0}")")"
export PYTHONPATH="${HERE}/usr/share/monoflac:${PYTHONPATH}"
export PATH="${HERE}/usr/bin:${PATH}"
exec python3 -m monoflac.main "$@"
EOF
chmod +x "${APP_DIR}/AppRun"

# Create helper runner in usr/bin
cat << 'EOF' > "${APP_DIR}/usr/bin/monoflac"
#!/usr/bin/env bash
HERE="$(dirname "$(dirname "$(dirname "$(readlink -f "${0}")")")")"
exec "${HERE}/AppRun" "$@"
EOF
chmod +x "${APP_DIR}/usr/bin/monoflac"

echo "AppDir successfully assembled at: ${APP_DIR}"
echo "You can launch the portable app anytime with: ${APP_DIR}/AppRun"

# Package into a self-contained portable AppImage
echo "Creating self-contained portable bundle: ${OUTPUT_APPIMAGE}"
cat << 'HEADER' > "${OUTPUT_APPIMAGE}"
#!/usr/bin/env bash
set -e
# Self-contained MonoFLAC Portable AppImage
TMPDIR="${TMPDIR:-/tmp}"
APP_CACHE="${TMPDIR}/.monoflac_app_${USER}"

EXTRACT=0
if [ ! -d "${APP_CACHE}" ] || [ "${0}" -nt "${APP_CACHE}/.extracted" ]; then
    EXTRACT=1
fi

if [ "${EXTRACT}" -eq 1 ]; then
    rm -rf "${APP_CACHE}"
    mkdir -p "${APP_CACHE}"
    SKIP=$(awk '/^__ARCHIVE_FOLLOWS__/ { print NR + 1; exit 0; }' "${0}")
    tail -n +${SKIP} "${0}" | tar -xz -C "${APP_CACHE}"
    touch "${APP_CACHE}/.extracted"
fi

exec "${APP_CACHE}/AppRun" "$@"
exit 0
__ARCHIVE_FOLLOWS__
HEADER

tar -cz -C "${APP_DIR}" . >> "${OUTPUT_APPIMAGE}"
chmod +x "${OUTPUT_APPIMAGE}"
echo "Portable standalone executable created: ${OUTPUT_APPIMAGE} ($(du -h "${OUTPUT_APPIMAGE}" | cut -f1))"

echo "=== Build Complete ==="
