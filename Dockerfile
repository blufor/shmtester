FROM gcc:14-bookworm AS builder

WORKDIR /src
COPY shmtester.c Makefile ./
RUN make

FROM debian:bookworm-slim

COPY --from=builder /src/shmtester /usr/local/bin/shmtester
COPY entrypoint.sh /entrypoint.sh
RUN chmod +x /entrypoint.sh

ENTRYPOINT ["/entrypoint.sh"]
