# shmtester

Tests POSIX shared memory by writing 1 GiB of deterministic data from one process and reading/verifying it from another.

## What it does

- **Writer** creates a named shared memory segment (`/shmtester`) and fills it with 16,777,215 entries of 64 bytes each
- **Reader** maps the same segment and verifies every entry against the expected deterministic pattern, reporting PASS/FAIL
- **Cleanup** does the same as reader, then unlinks the segment

### Shared memory layout

```
Offset    Size     Content
------    ----     -------
0         64 B     Header: magic (0xDEADBEEF), version, entry count, padding
64        1 GiB-64 Entries array: 16,777,215 × 64 bytes
```

Each entry contains:
- `index`   — position in the array (u64)
- `value`   — deterministic LCG function of index (u64)
- `fill[48]`— per-index byte pattern (`(index ^ j) & 0xFF`)

## Build

```sh
make
```

Requires `gcc` and `librt` (standard on Linux).

## Usage

```sh
./shmtester write    # create segment, write 1 GiB of data
./shmtester read     # read, print sample, verify all entries
./shmtester cleanup  # read + verify, then unlink segment
```

## Docker

```sh
docker build -t blufor/shmtester .

# default — sleeps indefinitely
docker run --rm blufor/shmtester

# pass a command
docker run --rm blufor/shmtester write
docker run --rm blufor/shmtester read
```

For two containers to share the same `/dev/shm`, they must use a shared IPC namespace:

```sh
docker run -d --name writer --ipc=host blufor/shmtester sleep infinity
docker run --rm --ipc=host blufor/shmtester write
docker run --rm --ipc=host blufor/shmtester read
```

## Kubernetes

```sh
kubectl apply -f deployment.yaml
```

The deployment runs 2 replicas in `namespace: default`, pinned to nodes with label `k8s.madfinger.games/role: testing-b` (tolerates `madfinger.games/purpose=testing:NoSchedule`). Both pods use `hostIPC: true` so they share the node's IPC namespace and can access each other's shared memory segment.

```sh
# exec into the writer pod
kubectl exec -it <pod-writer> -- shmtester write

# exec into the reader pod
kubectl exec -it <pod-reader> -- shmtester read
```
