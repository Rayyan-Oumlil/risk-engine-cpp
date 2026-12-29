FROM debian:trixie-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends g++ cmake make git ca-certificates
COPY . /src
# The dashboard server only listens on loopback; inside a container the proxy needs to reach it.
RUN sed -i 's/listen("127.0.0.1", 8080)/listen("0.0.0.0", 8080)/' /src/server/server_main.cpp \
 && grep -q 'listen("0.0.0.0", 8080)' /src/server/server_main.cpp
RUN cmake -S /src -B /build -DCMAKE_BUILD_TYPE=Release -DRISKENGINE_BUILD_SERVER=ON \
      -DRISKENGINE_BUILD_TESTS=OFF -DRISKENGINE_BUILD_EXPERIMENTS=OFF -DRISKENGINE_BUILD_EXAMPLES=OFF \
 && cmake --build /build --target riskengine_server -j 3

FROM debian:trixie-slim
COPY --from=build /build/server/riskengine_server /usr/local/bin/
COPY --from=build /src/server/static /src/server/static
USER nobody
CMD ["riskengine_server"]
