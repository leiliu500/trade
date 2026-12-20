FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends python3 python3-psycopg2 ca-certificates && rm -rf /var/lib/apt/lists/* && useradd --uid 10002 --create-home dashboard
WORKDIR /app
COPY dashboard/server.py ./server.py
COPY dashboard/static ./static
COPY tests/test_dashboard.py ./test_dashboard.py
RUN python3 -m unittest -v test_dashboard
USER dashboard
EXPOSE 8080
HEALTHCHECK --interval=15s --timeout=5s --start-period=15s CMD python3 -c "import urllib.request; urllib.request.urlopen('http://127.0.0.1:8080/healthz', timeout=3)"
CMD ["python3", "-u", "server.py"]
