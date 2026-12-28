#!/usr/bin/env bash
# Match the worker's within-expression fused multiply-adds on the replay host.
# Validate this compiler and CPU with check_projection.cpp before comparing CRCs.
exec "${REFERENCE_CXX:-clang++}" "$@" -O3 -march=native -fno-fast-math -ffp-contract=on
