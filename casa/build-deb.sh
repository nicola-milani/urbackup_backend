#!/bin/sh
# Pacchetto .deb del server, come build_server_debian.sh (cryptopp e zstd incorporati),
# con il numero di versione da casa/versione.json. Il .deb finisce in output/.
set -e
git config --global --add safe.directory "$PWD"
python3 casa/versioni.py

wget -q http://buildserver.urbackup.org/urbackup-debian2.tar.gz -O urbackup-debian.tar.gz
echo "cdd3d90f95a8abfc9eb3453d663a7647b2a29d6b374cde5ae3d0c9fab9bde49d  urbackup-debian.tar.gz" | sha256sum -c -
tar xzf urbackup-debian.tar.gz

./switch_build.sh server
./download_cryptopp.sh
autoreconf --install
./configure --enable-packaging --enable-install_initd --with-mountvhd --enable-embedded-cryptopp --enable-embedded-zstd

./switch_build.sh server
make dist > tmp
BASENAME=`awk -F'"' '{ for(i=1; i<NF; i++) if($i ~/urbackup-server-(.*)/) {print $i; exit;} }' tmp`
VERSION=`echo $BASENAME | cut -d "-" -f 3`
sed -i "0,/urbackup-server \(.*\)(.*)/s//urbackup-server \($VERSION\)\1/" debian/changelog
sed -i 's/--enable-packaging/--enable-packaging --enable-embedded-cryptopp --enable-embedded-zstd/g' debian/rules

dh clean
fakeroot dh binary
mkdir -p output
mv ../*.deb output/
