# rtl_verif_task_v1

An RTL verification task built around a streaming DEFLATE decompressor.

This is the public version. The hidden tests, the design source and the reference solution are not included.

## What we built

- A hardware decompressor that handles raw DEFLATE, zlib and gzip.
- 88 broken versions of it, each with one small bug (one to three lines).
- A full spec, a Verilator test harness and a grader.

## What it does

You get the spec, the correct design and 6 broken versions, all as compiled simulators with no source. You write test cases. The suite has to pass on the correct design and catch all 88 bugs. The other 82 broken versions are held back for grading.

## How it works

- Each case file lists input streams and the exact result expected: status, output bytes, length and position.
- The harness drives the design with random timing and checks every byte and handshake.
- The grader runs the suite on the correct design first, then on each broken version.

## Why it is hard

- You can't see most of the bugs, so you have to work out from the spec what could go wrong.
- Random testing alone is not enough.
- The spec differs from zlib in places, so zlib can't be trusted for the expected results.
- One wrong expectation fails the whole suite.

Estimated effort for an expert: about 24 hours.

## Running it

Needs Docker on an x86-64 machine.

```bash
docker build -t rtl-verif environment
docker run --rm -it -v "$PWD":/task -w /task rtl-verif bash
```

Inside the container:

```bash
./tests/run.sh visible ./starter
```

The 6 kill checks fail until you add cases to `starter/cases/`. Only `visible` works here, since `all` needs the hidden tests.

## Layout

| Folder | Contents |
| --- | --- |
| `instruction.md` | the task and the full spec |
| `starter/` | starting point with one example case |
| `tests/` | grader, harness and the visible simulators |
| `environment/` | Dockerfile and tool notes |
