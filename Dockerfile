FROM debian:bookworm-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends gcc make pkg-config libcurl4-openssl-dev libjson-c-dev libpq-dev libwebsockets-dev ca-certificates && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY Makefile ./
COPY include include
COPY src src
COPY tests tests
COPY config config
COPY skills skills
COPY knowledge knowledge
RUN make -j2 && make test && make sanitize
FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends libcurl4 libjson-c5 libpq5 libwebsockets17 curl ca-certificates && rm -rf /var/lib/apt/lists/* && useradd --uid 10001 --create-home trader
WORKDIR /app
COPY --from=build /app/build/flux /app/build/flux
COPY --from=build /app/build/test-pg /app/build/test-pg
COPY dashboard dashboard
COPY config config
COPY skills skills
COPY knowledge knowledge
RUN mkdir data && chown trader:trader data
USER trader
ENTRYPOINT ["/app/build/flux"]
CMD ["paper"]
