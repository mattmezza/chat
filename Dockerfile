FROM alpine:3.23 AS build
RUN apk add --no-cache build-base binutils cmake patch pkgconf python3 nodejs npm git ca-certificates \
    sqlite-dev openssl-dev openssl-libs-static json-c-dev curl-dev curl zlib-dev zlib-static tzdata
RUN git init /bare && git -C /bare fetch --depth 1 https://github.com/mattmezza/bare.git e19a30915ee937e39eaf66e78021f151d43d9514 && \
    git -C /bare checkout --detach FETCH_HEAD && \
    test "$(git -C /bare rev-parse HEAD)" = e19a30915ee937e39eaf66e78021f151d43d9514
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
WORKDIR /src
COPY . .
ARG CHAT_VERSION=dev
RUN make -j4 BARE_HOME=/bare BUILD=/work PROFILE=static VERSION="$CHAT_VERSION" LDFLAGS=-static CFLAGS="-O2 -g0" test && \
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
