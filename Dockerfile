FROM debian:bookworm-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends gcc make pkg-config libcurl4-openssl-dev libjson-c-dev libsqlite3-dev libpq-dev libwebsockets-dev python3 ca-certificates && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY Makefile ./
COPY include include
COPY src src
COPY tests tests
COPY config config
COPY knowledge knowledge
COPY skills skills
RUN make -j2 && make test && make sanitize

FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends libcurl4 libjson-c5 libsqlite3-0 libpq5 libwebsockets17 ca-certificates && rm -rf /var/lib/apt/lists/* && useradd --uid 10001 --create-home trader
WORKDIR /app
COPY --from=build /app/build/perp /app/build/perp
COPY --from=build /app/build/schedule-test /app/build/schedule-test
COPY config config
COPY knowledge knowledge
COPY skills skills
RUN mkdir data && chown trader:trader data
USER trader
ENTRYPOINT ["/app/build/perp"]
CMD ["paper", "--ai", "on", "--quiet"]
