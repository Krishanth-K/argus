# Local Arch package recipe. Run makepkg from the project's checkout.
pkgname=faceid
pkgver=0.1.0
pkgrel=8
pkgdesc='IR face authentication for Linux (development build)'
arch=('x86_64')
license=('GPL-3.0-or-later')
depends=('curl' 'libsodium' 'opencv' 'pam' 'systemd-libs')
makedepends=('cmake' 'ninja' 'pkgconf' 'tomlplusplus')
optdepends=("python-dbus: optional Plasma wake monitor" "python-gobject: optional Plasma wake monitor")
checkdepends=('gtest' 'python')
backup=('etc/faceid/config.toml')

build() {
    cmake -S "$startdir" -B "$srcdir/build" -G Ninja \
        -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_SYSCONFDIR=/etc \
        -DFACEID_BUILD_TESTS=ON
    cmake --build "$srcdir/build"
}

check() {
    ctest --test-dir "$srcdir/build" --output-on-failure
    python -B "$startdir/tests/integration/test_pam.py" "$srcdir/build/pam/pam_faceid.so"
    if [[ -f $startdir/models/face_detection_yunet_2023mar.onnx &&
          -f $startdir/models/face_recognition_sface_2021dec.onnx ]]; then
        python -B "$startdir/tests/integration/test_daemon.py" \
            "$srcdir/build/src/faceidd/faceidd" "$srcdir/build/src/cli/faceid" "$startdir/models"
    fi
}

package() {
    DESTDIR="$pkgdir" cmake --install "$srcdir/build"
}
