FROM debian:bookworm-slim AS builder
RUN apt-get update && apt-get install -y --no-install-recommends build-essential pkg-config libwebsockets-dev libjson-c-dev libpq-dev libmicrohttpd-dev ca-certificates && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY Makefile ./
COPY include ./include
COPY src ./src
COPY tests ./tests
RUN make all test test-feed test-persistence bench

FROM debian:bookworm-slim AS runtime
RUN apt-get update && apt-get install -y --no-install-recommends libwebsockets17 libjson-c5 libpq5 libmicrohttpd12 ca-certificates curl && rm -rf /var/lib/apt/lists/* && useradd --system --uid 10001 trader
WORKDIR /app
COPY --from=builder /app/build/cryptod ./cryptod
COPY db ./db
COPY web ./web
USER trader
EXPOSE 8080
HEALTHCHECK --interval=15s --timeout=3s --start-period=10s CMD curl -fsS http://127.0.0.1:8080/healthz || exit 1
ENTRYPOINT ["./cryptod"]
