FROM python:3.13-slim-bookworm

RUN apt-get update \
    && apt-get install -y --no-install-recommends \
       build-essential \
       cmake \
       git \
       gdb \
       ca-certificates \
    && rm -rf /var/lib/apt/lists/*

ENV MPLBACKEND=Agg
