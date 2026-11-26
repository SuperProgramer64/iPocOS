# Batch-scoped widget forecast reuse

This is an experimental dasd adapter, not enabled by default in the image
builder. It forwards native `_DKKnowledgeStore` calls and reuses successful
native forecasts only inside one `_DASBudgetModulator` modulation invocation.
It does not skip budget calculations, delete history, fabricate forecasts or
cache a failure. Available and unavailable native timeline objects are eligible.

The key includes the batch identity, retained store identity and the complete
secure archive of the query. Only the single `/dasd/widgetView` stream qualifies.
Entries expire after five seconds, are limited to 32, and are discarded when
the batch ends. Clock/calendar and delivered storage notifications invalidate
entries, including results of requests already in flight. Outside a batch,
queries forward directly. There is no background sampler or expiry timer.

Fourteen host Foundation cases pass with ASan/UBSan. The first physical batch
processed 400 historical intervals across nine budgets in 9,332 ms and reported
450 hits and nine misses. Subsequent scans sampled CoreDuet at 0.1–0.32% of one
CPU core, versus roughly 66–70% during the previous unfinished catch-up.
This is not evidence of sustained 60 FPS: widget presentation pacing did not
improve clearly. Native budget progress may persist across boots; compare a
cache-free control before attributing all subsequent idle CPU to this adapter.

The earlier negative-only experiment had zero entries/hits: native results
were available `_DKPredictionTimeline` objects. Its hypothesis was rejected.
The kernel and Metal binary remain unchanged in these experiments.

Artifacts and live status: `private/poco-prediction-2026-11-13/STATUS.md` in the
workspace. The user-facing previous report remains
`docs/poco-performance-2026-11-13.md`.
