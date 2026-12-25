FROM debian:bookworm-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends g++ cmake make libpq-dev libsodium-dev pkg-config libcpp-httplib-dev nlohmann-json3-dev && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY CMakeLists.txt .
COPY src src
COPY tests tests
COPY web web
RUN cmake -S . -B /build -DCMAKE_BUILD_TYPE=Release -DBUILD_WEB=ON && cmake --build /build --parallel 2

FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends libpq5 libsodium23 libcpp-httplib0.11 qrencode && rm -rf /var/lib/apt/lists/*
COPY --from=build /build/rental /build/acceptance /build/rental-web /usr/local/bin/
COPY --from=build /src/web /opt/rental/web

USER 65534:65534
CMD ["rental"]
