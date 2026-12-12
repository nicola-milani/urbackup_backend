# Immagine del server (ramo 2.6.x, solo laboratorio) come uroni/urbackup-server (stesso entrypoint e stessa installazione),
# ma con il pacchetto costruito da questo ramo invece di quello scaricato da urbackup.org.
ARG DEBIAN=trixie

FROM debian:${DEBIAN} AS build
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      build-essential cmake ninja-build pkg-config debhelper fakeroot \
      libfuse-dev libcurl4-openssl-dev zlib1g-dev libcrypto++-dev libzstd-dev liblua5.4-dev \
      libtclap-dev libutfcpp-dev libssl-dev libjsoncpp-dev \
      wget curl ca-certificates zip unzip tar perl python3 git nodejs npm
# vcpkg (solo per miniz) e pnpm per la www2
ENV VCPKG_ROOT=/opt/vcpkg VCPKG_FORCE_SYSTEM_BINARIES=1 VCPKG_DISABLE_METRICS=1
RUN git clone --filter=blob:none https://github.com/microsoft/vcpkg $VCPKG_ROOT && \
    $VCPKG_ROOT/bootstrap-vcpkg.sh -disableMetrics && \
    npm install -g pnpm@10.24.0
WORKDIR /src/urbackup
COPY . .
RUN casa/build-deb.sh

FROM debian:${DEBIAN}
ARG DEBIAN
ARG BTRFS=1
ARG ZFS
LABEL org.opencontainers.image.source=https://github.com/nicola-milani/urbackup_backend
COPY casa/entrypoint.sh /usr/bin/
COPY --from=build /src/urbackup/output/urbackup-server_*.deb /root/urbackup-server.deb
RUN dry="http://deb.debian.org/debian ${DEBIAN} contrib" && \
    echo "deb $dry\ndeb-src $dry" >/etc/apt/sources.list.d/${DEBIAN}-contrib.list && \
    export DEBIAN_FRONTEND=noninteractive && \
    apt-get update && apt-get install -y adduser && \
    echo "urbackup-server urbackup/backuppath string /backups" | debconf-set-selections && \
    apt-get install -y --no-install-recommends /root/urbackup-server.deb ca-certificates ${BTRFS:+btrfs-progs} ${ZFS:+zfsutils-linux} && \
    apt-get clean && rm -rf /var/lib/apt/lists/* /etc/apt/sources.list.d/${DEBIAN}-contrib.list /root/urbackup-server.deb && \
    cp -R /usr/share/urbackup /web-backup && chmod +x /usr/bin/entrypoint.sh
EXPOSE 55413 55414 55415 35623/udp
VOLUME ["/var/urbackup", "/var/log", "/backups"]
ENTRYPOINT ["/usr/bin/entrypoint.sh"]
CMD ["run"]
