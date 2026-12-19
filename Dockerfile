FROM debian:bookworm-slim AS toolchain
RUN apt-get update && apt-get install -y --no-install-recommends build-essential pkg-config libcurl4-openssl-dev libjson-c-dev libpq-dev libwebsockets-dev libmicrohttpd-dev zlib1g-dev ca-certificates && rm -rf /var/lib/apt/lists/*
WORKDIR /desk
FROM toolchain AS compile
COPY Makefile .
COPY core core
COPY checks checks
RUN make all check
FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates curl libjson-c5 libpq5 libwebsockets17 libmicrohttpd12 zlib1g && rm -rf /var/lib/apt/lists/*
WORKDIR /desk
COPY --from=compile /desk/meridian .
COPY ui ui
COPY ledger.sql .
COPY research research
RUN mkdir /run/meridian && chown 10027:10027 /run/meridian
USER 10027:10027
EXPOSE 3001
HEALTHCHECK --interval=15s --timeout=4s --start-period=20s CMD curl -fsS http://127.0.0.1:3001/healthz || exit 1
ENTRYPOINT ["/desk/meridian"]
