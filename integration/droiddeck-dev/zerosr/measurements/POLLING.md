# ZeroSR RPC polling

ZeroSR leaves FastRPC polling to the HTP driver. The service still requests
the same performance corners and 100 µs control latency. The previous worker
also requested 9,999 µs of polling. On Thor, that setting kept the caller
busy through most of a typical inference.

## CPU time across the service

We ran the 540p and 720p symmetric graphs on an AYN Thor with Hexagon v73,
QAIRT 2.52.0.261104 and Turnip 1.7.0. The standard replay used ZeroSR alone
and paired with Neuron+ mode 70. Output was 1080p. Each row combines both
run orders and reports milliseconds per call. Every row used 184/184
corrections.

| Input and route | Poll setting | Calls | Graph elapsed | Graph CPU | Whole service CPU |
|---|---|---:|---:|---:|---:|
| 720p paired | 9,999 µs | 197 | 1.374 | 1.281 | 1.426 |
| 720p paired | Driver default | 196 | 1.497 | 0.368 | 0.473 |
| 720p ZeroSR alone | 9,999 µs | 192 | 1.068 | 0.983 | 1.109 |
| 720p ZeroSR alone | Driver default | 192 | 1.123 | 0.231 | 0.313 |
| 540p paired | 9,999 µs | 197 | 1.037 | 0.923 | 1.057 |
| 540p paired | Driver default | 197 | 1.084 | 0.265 | 0.352 |
| 540p ZeroSR alone | 9,999 µs | 188 | 0.767 | 0.687 | 0.821 |
| 540p ZeroSR alone | Driver default | 187 | 0.793 | 0.223 | 0.308 |

Whole service CPU counts all ZeroSR threads from immediately after reply 24
through the final measured reply. It includes work between calls, so the
lower CPU time during inference also holds across the session. Paired 720p
inference took 0.123 ms longer on average and saved 0.953 ms of service CPU.
At 60 calls per second that CPU saving equals about 5.7% of one core.

## Same-source experiment

A separate 720p paired replay used early submission and a 6.2 ms deadline for
the incoming source. It ran spatial and temporal profiles on the same
128-source F1 clip. The temporal fixture exercises code paths on video
without real camera jitter.

| Poll setting | Calls | Elapsed ms | Caller CPU ms | Service CPU ms | Corrections used |
|---|---:|---:|---:|---:|---:|
| 9,999 µs | 390 | 1.277 | 1.150 | 1.169 | 366/368 |
| Driver default | 392 | 1.308 | 0.206 | 0.213 | 367/368 |

These CPU times cover only the call. The time used by other threads in the
service during that call fell from 0.019 to 0.008 ms. Neither comparison
measures battery life, display timing or CPU time in other processes.

## Measurement

Within each comparison the two profiling builds differed only in the polling
request. The driver accepted both configurations. We used the original,
default, default, original order and weighted the means by call count.
The retained real and midpoint frame hashes matched within each profile.

The probe sampled `CLOCK_MONOTONIC`, `CLOCK_THREAD_CPUTIME_ID` and
`CLOCK_PROCESS_CPUTIME_ID` around `graphExecute`. It skipped the first 24
calls per client. The RPC sample count and the count of corrections used
have different windows. The replay drops its first 32 source submissions
before counting corrections. A late reply cannot correct another frame.

The [aggregated measurements](evidence/turnip/polling.json) include worker,
input and output hashes. Run `python native_tests/polling_test.py` from the
`jitter_trial` source tree to check the figures. The production worker
does not collect these counters.
