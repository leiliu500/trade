FROM debian:bookworm-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends gcc make pkg-config libcurl4-openssl-dev libjson-c-dev libpq-dev libwebsockets-dev libmsgpack-dev libsqlite3-dev ca-certificates && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY nova nova
RUN make -f nova/Makefile -j2 && make -f nova/Makefile test codec-test stream-test ai-test research-test && make -f nova/Makefile sanitize research-sanitize lottery-sanitize
FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends libcurl4 libjson-c5 libpq5 libwebsockets17 libmsgpackc2 curl ca-certificates libsqlite3-0 && rm -rf /var/lib/apt/lists/* && useradd --uid 10001 --create-home trader
WORKDIR /app
COPY --from=build /app/build/nova /app/build/nova
COPY --from=build /app/build/test-nova-pg /app/build/test-nova-pg
COPY nova/dashboard nova/dashboard
COPY nova/skills nova/skills
COPY nova/knowledge nova/knowledge
COPY --from=build /app/build/nova-research /app/build/nova-research
COPY --from=build /app/build/nova-lottery /app/build/nova-lottery
RUN mkdir research-data research-status && chown trader:trader research-data research-status
USER trader
ENTRYPOINT ["/app/build/nova"]
CMD ["paper"]
