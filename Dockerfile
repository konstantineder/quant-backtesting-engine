# Stufe 1: C++ kompilieren und Python-Wheels erzeugen.
FROM python:3.13-slim-bookworm AS builder

RUN apt-get update \
    && apt-get install -y --no-install-recommends \
       build-essential \
       ca-certificates \
       cmake \
       git \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src

COPY . .

ENV CMAKE_BUILD_PARALLEL_LEVEL=2

RUN python -m pip wheel \
    --no-cache-dir \
    --wheel-dir /wheels \
    ".[plot]"


# Stufe 2: Ausführbare Anwendung ohne Compiler.
FROM python:3.13-slim-bookworm AS runtime

RUN apt-get update \
    && apt-get install -y --no-install-recommends libstdc++6 \
    && rm -rf /var/lib/apt/lists/* \
    && useradd --create-home --uid 10001 runner

COPY --from=builder /wheels /wheels

RUN python -m pip install \
    --no-cache-dir \
    --no-index \
    --find-links=/wheels \
    "quant-backtesting-engine[plot]" \
    && rm -rf /wheels

WORKDIR /app

COPY examples/ ./examples/
COPY test/docker/smoke.py ./smoke_test.py

RUN mkdir /output \
    && chown runner:runner /output

ENV MPLBACKEND=Agg \
    MPLCONFIGDIR=/tmp/matplotlib \
    PYTHONUNBUFFERED=1 \
    PYTHONDONTWRITEBYTECODE=1

USER runner

ENTRYPOINT ["python", "examples/plot_backtest.py"]
CMD ["--output", "/output/backtest-overview.svg"]
