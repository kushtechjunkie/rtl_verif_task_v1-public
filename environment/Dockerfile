FROM debian:bookworm-slim@sha256:e67eeead736ff7bbe258ef088bff683635c561b1fcfefad0806c1df4ab49ce0e

# Verilator 5.006 (the simulators in tests/*/bin are Verilator builds of tests/visible/tb.cpp),
# g++ and make (Verilator builds and the simulators' C++ runtime), python3 (the solver's own scripts)
RUN apt-get update \
    && apt-get install -y --no-install-recommends \
       verilator=5.006-3 g++=4:12.2.0-3 make=4.3-4.1 \
       python3=3.11.2-1+b1 \
    && rm -rf /var/lib/apt/lists/*
