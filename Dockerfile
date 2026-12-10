FROM alpine:3.23 AS build
RUN apk add --no-cache build-base binutils cmake patch pkgconf python3 nodejs npm git ca-certificates \
    sqlite-dev openssl-dev openssl-libs-static curl-dev curl zlib-dev zlib-static \
    libpng-dev libpng-static libjpeg-turbo-dev libjpeg-turbo-static tzdata
RUN git init /bare && git -C /bare fetch --depth 1 https://github.com/mattmezza/bare.git 267b967e2d47db87bfa619eba5ffbf6098b8b74e && \
    git -C /bare checkout --detach FETCH_HEAD && \
    test "$(git -C /bare rev-parse HEAD)" = 267b967e2d47db87bfa619eba5ffbf6098b8b74e
RUN curl --fail --silent --show-error --location --retry 3 \
    https://github.com/libarchive/libarchive/releases/download/v3.8.11/libarchive-3.8.11.tar.gz \
    -o /tmp/libarchive.tar.gz && \
    echo "900fe9fc7237c2b04f090f3c3648de8fe597525771f5035016537ce2d667d12b  /tmp/libarchive.tar.gz" | sha256sum -c && \
    mkdir /archive && tar -xzf /tmp/libarchive.tar.gz -C /archive --strip-components=1 && \
    cmake -S /archive -B /archive/build -DCMAKE_INSTALL_PREFIX=/usr/local -DCMAKE_BUILD_TYPE=Release \
      -DENABLE_ACL=OFF -DENABLE_XATTR=OFF -DENABLE_BZip2=OFF -DENABLE_LZMA=OFF -DENABLE_LZ4=OFF \
      -DENABLE_ZSTD=OFF -DENABLE_LIBXML2=OFF -DENABLE_EXPAT=OFF -DENABLE_PCRE2=OFF -DENABLE_OPENSSL=OFF \
      -DENABLE_ICONV=OFF -DENABLE_TEST=OFF -DENABLE_TAR=OFF -DENABLE_CPIO=OFF -DENABLE_CAT=OFF -DENABLE_UNZIP=OFF && \
    cmake --build /archive/build --parallel 4 && cmake --install /archive/build
# The Alpine 3.23 package rejects valid non-ASCII JSON in strict mode.
# Backport container cleanup for release builds of the pinned replacement.
COPY deploy/patches/json-c-release-free.patch tests/json_c_release.c /tmp/
RUN curl --fail --silent --show-error --location --retry 3 \
    https://s3.amazonaws.com/json-c_releases/releases/json-c-0.19-nodoc.tar.gz \
    -o /tmp/json-c.tar.gz && \
    echo "704927172443309a8efeb162060bb215548e1286e5568514007dd2cc35a0a164  /tmp/json-c.tar.gz" | sha256sum -c && \
    mkdir /json-c && tar -xzf /tmp/json-c.tar.gz -C /json-c --strip-components=1 && \
    patch --directory=/json-c --strip=1 < /tmp/json-c-release-free.patch && \
    cmake -S /json-c -B /json-c/build -DCMAKE_INSTALL_PREFIX=/usr/local -DCMAKE_BUILD_TYPE=Release \
      -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTING=OFF && \
    cmake --build /json-c/build --parallel 4 && cmake --install /json-c/build && \
    cc -Wall -Wextra -Werror -static -I/usr/local/include /tmp/json_c_release.c \
      /usr/local/lib/libjson-c.a -Wl,--wrap=free -o /tmp/json-c-release-check && \
    /tmp/json-c-release-check
WORKDIR /src
COPY . .
ARG CHAT_VERSION=dev-source
RUN PKG_CONFIG_PATH=/usr/local/lib/pkgconfig \
    make -j4 BARE_HOME=/bare BUILD=/work PROFILE=static VERSION="$CHAT_VERSION" LDFLAGS=-static CFLAGS="-O2 -g0" test && \
    ! readelf -l /work/supersimplechat | grep -q INTERP && ! readelf -d /work/supersimplechat | grep -q NEEDED && \
    mkdir -p /out /data && chown 65532:65532 /data && \
    strip -o /out/supersimplechat /work/supersimplechat && /out/supersimplechat version --json

FROM scratch
LABEL org.opencontainers.image.title="Super Simple Chat" \
      org.opencontainers.image.url="https://supersimple.chat" \
      org.opencontainers.image.source="https://github.com/mattmezza/supersimple.chat"
COPY --from=build /out/supersimplechat /supersimplechat
COPY --from=build /src/LICENSE /licenses/SuperSimpleChat.txt
COPY --from=build /src/licenses /licenses
COPY --from=build /etc/ssl/certs/ca-certificates.crt /etc/ssl/certs/ca-certificates.crt
COPY --from=build /usr/share/zoneinfo /usr/share/zoneinfo
COPY --from=build --chown=65532:65532 /data /data
ENV BARE_STANDALONE=1 BARE_LISTEN=0.0.0.0:8080 \
    BARE_HOST=localhost:8080 BARE_ORIGIN=http://localhost:8080
WORKDIR /data
EXPOSE 8080
USER 65532:65532
ENTRYPOINT ["/supersimplechat"]
CMD ["start"]
