FROM ubuntu:22.04

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y \
    build-essential \
    cmake \
    libpq-dev \
    libssl-dev \
    nlohmann-json3-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app

COPY CMakeLists.txt ./
COPY src ./src
COPY external ./external
COPY public ./public

RUN mkdir -p build && cd build && cmake .. && cmake --build . --config Release

EXPOSE 8080

CMD ["/app/build/autosalon"]


