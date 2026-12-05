# Maintainer: Christian Kühn (damachin3 at proton dot me)

# This PKGBUILD is for building the coolerdash package from local source.
# It assumes the source code is already present in the current directory.

pkgname=coolerdash
pkgver=$(cat VERSION)
pkgrel=1
provides=('coolerdash-git')
replaces=('coolerdash-git')
conflicts=('coolerdash-git')
pkgdesc="Plug-in for CoolerControl that extends the LCD functionality with additional features"
arch=('x86_64')
url="https://github.com/damachine/coolerdash"
license=('MIT')
depends=('cairo' 'coolercontrold' 'curl' 'fontconfig' 'gdk-pixbuf2' 'glibc' 'hidapi' 'jansson' 'libusb' 'ttf-roboto')
optdepends=()
backup=('var/lib/coolercontrol/plugins/coolerdash/config.json')
install=coolerdash.install
source=()
sha256sums=()

build() {
    local stage="${srcdir}/coolerdash-stage"
    local build_dir="${srcdir}/coolerdash-build" bin_dir="${srcdir}/coolerdash-bin"

    # Stage from the source checkout before makepkg enters fakeroot.
    rm -rf -- "${stage}"
    make -C "${startdir}" clean OBJDIR="${build_dir}" BINDIR="${bin_dir}"
    make -C "${startdir}" install REALOS=no DESTDIR="${stage}" \
        OBJDIR="${build_dir}" BINDIR="${bin_dir}"
}

package() {
    cp -a --no-preserve=ownership -- "${srcdir}/coolerdash-stage/." "${pkgdir}/"
    chmod 711 "${pkgdir}/var/lib/coolercontrol"
}
