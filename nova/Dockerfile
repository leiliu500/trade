FROM debian:bookworm-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends gcc make pkg-config libcurl4-openssl-dev libjson-c-dev libpq-dev libwebsockets-dev libmsgpack-dev ca-certificates && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY nova nova
RUN make -f nova/Makefile -j2 && make -f nova/Makefile test codec-test stream-test ai-test && make -f nova/Makefile sanitize
FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends libcurl4 libjson-c5 libpq5 libwebsockets17 libmsgpackc2 curl ca-certificates && rm -rf /var/lib/apt/lists/* && useradd --uid 10001 --create-home trader
WORKDIR /app
COPY --from=build /app/build/nova /app/build/nova
COPY --from=build /app/build/test-nova-pg /app/build/test-nova-pg
COPY nova/dashboard nova/dashboard
COPY nova/skills nova/skills
COPY nova/knowledge nova/knowledge
USER trader
ENTRYPOINT ["/app/build/nova"]
CMD ["paper"]
