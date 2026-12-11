#!/bin/sh
# Pacchetto .deb del server 2.6.x, come build_server_debian.sh (CMake + vcpkg), ma con le
# librerie di Debian (URBACKUP_USE_SYSTEM_LIBS: da vcpkg solo miniz), la www2 compilata e il
# numero di versione da casa/versione.json. Il .deb finisce in output/.
set -e
git config --global --add safe.directory "$PWD"
python3 casa/versioni.py

# Nuova interfaccia web: vite la scrive in urbackupserver/www/www2, che CMake installa se c'è
(cd urbackupserver/www2 && pnpm install --frozen-lockfile && pnpm build)

wget -q http://buildserver.urbackup.org/urbackup-debian2.tar.gz -O urbackup-debian.tar.gz
echo "cdd3d90f95a8abfc9eb3453d663a7647b2a29d6b374cde5ae3d0c9fab9bde49d  urbackup-debian.tar.gz" | sha256sum -c -
tar xzf urbackup-debian.tar.gz

VERSION=`sed -n 's/^set(URBACKUP_SERVER_VERSION \(.*\))$/\1/p' CMakeLists.txt`
sed -i "0,/urbackup-server \(.*\)(.*)/s//urbackup-server \($VERSION\)\1/" debian/changelog

CMAKE_ARGS="-DURBACKUP_PACKAGING=ON -DURBACKUP_INSTALL_INITD=ON -DURBACKUP_WITH_MOUNTVHD=ON -DURBACKUP_USE_SYSTEM_LIBS=ON"
CMAKE_ARGS="$CMAKE_ARGS -DCMAKE_TOOLCHAIN_FILE=$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
CXX_FLAGS="-ggdb -O2"

# I file di packaging sono quelli del vecchio build con autotools: passarli a CMake
sed -i "s@^\tdh_auto_configure -- .*@\tdh_auto_configure -- $CMAKE_ARGS -DCMAKE_CXX_FLAGS=\"$CXX_FLAGS\"@" debian/rules
sed -i 's|^\tdh \$@ *$|\tdh $@ --buildsystem=cmake|' debian/rules
sed -i 's@^\(Build-Depends: .*\)$@\1, cmake (>= 3.18), pkg-config@' debian/control
grep -q -- '--buildsystem=cmake' debian/rules
grep -q -- 'URBACKUP_USE_SYSTEM_LIBS' debian/rules

export DEB_BUILD_OPTIONS="parallel=$(nproc)"
dh clean
fakeroot dh binary
mkdir -p output
mv ../*.deb output/
