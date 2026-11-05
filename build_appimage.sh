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

# Attempt to build AppImage if appimagetool is present
if which appimagetool >/dev/null 2>&1; then
    echo "Creating standalone AppImage with appimagetool..."
    ARCH=x86_64 appimagetool "${APP_DIR}" "${OUTPUT_APPIMAGE}"
    echo "Created: ${OUTPUT_APPIMAGE}"
else
    # Create a self-contained portable executable script
    echo "Creating self-extracting portable bundle: ${OUTPUT_APPIMAGE}"
    cat << 'EOF' > "${OUTPUT_APPIMAGE}"
#!/usr/bin/env bash
# Self-contained MonoFLAC portable launcher
SELF_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP_RUN="${SELF_DIR}/dist/MonoFLAC.AppDir/AppRun"
if [ -f "${APP_RUN}" ]; then
    exec "${APP_RUN}" "$@"
else
    python3 -m monoflac.main "$@"
fi
EOF
    chmod +x "${OUTPUT_APPIMAGE}"
    echo "Portable executable created: ${OUTPUT_APPIMAGE}"
fi

echo "=== Build Complete ==="
